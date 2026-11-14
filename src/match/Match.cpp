#include "orbduel/match/Match.hpp"

#include <algorithm>
#include <cmath>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/core/Event.hpp"
#include "orbduel/core/Log.hpp"
#include "orbduel/core/Rng.hpp"
#include "orbduel/physics/Arena.hpp"
#include "orbduel/physics/World.hpp"

namespace orbduel {

namespace {

// 成长曲线：对局时间 / 时长，线性 0 → 1（和 SkillSystem 里的成长用同一套口径）
float growthOf(float elapsed, float seconds) {
    if (seconds <= 0.01f) {
        return 1.0f;
    }
    return clampf(elapsed / seconds, 0.0f, 1.0f);
}

// 泥沼的减速地板：低于这个速度就不再减，避免球被粘死在泥潭中央出不来。
constexpr float kSlowFloor = 80.0f;

// 日志用：拾取物吃到的 op 名字（内容调试时一眼能看出哪条事件在起作用）
const char* opName(ModifierOp op) {
    switch (op) {
        case ModifierOp::AddSpeed: return "add_speed";
        case ModifierOp::Shield: return "shield";
        case ModifierOp::Lifesteal: return "lifesteal";
        case ModifierOp::SlowField: return "slow_field";
        case ModifierOp::Teleport: return "teleport";
        case ModifierOp::Resize: return "resize";
        case ModifierOp::BounceBoost: return "bounce_boost";
        case ModifierOp::Heal: return "heal";
        case ModifierOp::Pierce: return "pierce";
        case ModifierOp::CooldownReset: return "cooldown_reset";
    }
    return "?";
}

} // namespace

Match::Match(EventBus& events, World& world, Arena& arena)
    : events_(events),
      world_(world),
      arena_(arena),
      rule_(std::make_unique<HpRule>()),
      zone_(arena, ShrinkDef{}) {}

Rng& Match::rngRef() {
    static Rng fallback;
    return rng_ != nullptr ? *rng_ : fallback;
}

void Match::setRule(std::unique_ptr<IMatchRule> rule) {
    if (rule) {
        rule_ = std::move(rule);
    }
    if (rule_) {
        rule_->reset();
    }
}

void Match::setup(const CharacterDef& left,
                  const CharacterDef& right,
                  const MapDef& map,
                  const ContentPack& pack,
                  Rng& rng) {
    world_.clear();
    skills_[0].reset();
    skills_[1].reset();
    stall_.reset();
    zone_.configure(map.shrink);
    trails_.clear();

    map_ = &map;

    // 地图随机事件：位置用独立 Rng 抽样，**种子取自本局随机源的状态** —— 这样 --seed
    // 也决定事件位置，而抽样本身不消耗那条流，物理/技能的随机序列不受影响（ADR-023）。
    const std::uint64_t matchSeed = rng.state();
    hazards_.configure(map.hazards);
    hazards_.reset(static_cast<std::uint32_t>(matchSeed ^ (matchSeed >> 32)));
    pickupOpWarned_.assign(map.hazards.size(), 0);
    if (!map.hazards.empty()) {
        log::info("hazards: " + std::to_string(map.hazards.size()) + " templates");
    }

    const float wall = map.theme.wallThickness;
    Rect bounds;
    bounds.x = wall;
    bounds.y = wall;
    bounds.w = map.size.x - wall * 2.0f;
    bounds.h = map.size.y - wall * 2.0f;
    if (bounds.w < 64.0f) { bounds.w = 64.0f; }
    if (bounds.h < 64.0f) { bounds.h = 64.0f; }

    arena_.configure(bounds, map.physics.maxSpeed);
    arena_.clearObstacles();

    int obstacleId = 0;
    for (const ObstacleDef& def : map.obstacles) {
        Obstacle obstacle;
        obstacle.id = obstacleId;
        ++obstacleId;
        obstacle.pos = def.pos;
        obstacle.restitution = def.restitution;
        if (def.shape == "circle") {
            obstacle.shape = ObstacleShape::Circle;
            obstacle.radius = def.radius;
        } else {
            obstacle.shape = ObstacleShape::Rect;
            obstacle.size = def.size;
        }
        arena_.addObstacle(obstacle);
    }

    world_.setRng(rng);
    world_.setWallParams(map.physics.wallRestitution, map.physics.bounceJitterDeg);
    rng_ = &rng;

    const CharacterDef* defs[2] = {&left, &right};

    for (int i = 0; i < 2; ++i) {
        const CharacterDef& def = *defs[i];
        const SpawnDef& spawn = map.spawns[static_cast<std::size_t>(i)];

        Vec2 direction = normalized(spawn.dir);
        if (lengthSq(direction) < 0.5f) {
            direction = Vec2{1.0f, 0.0f};
        }
        // 防僵局 L0：初始方向抖 ±4°，避免两球走平行线
        direction = rotated(direction, degToRad(rng.range(-4.0f, 4.0f)));

        Body body;
        body.pos = spawn.pos;
        body.vel = direction * def.stats.startSpeed;
        body.radius = def.hitbox.radius;
        body.mass = def.stats.mass;
        body.restitution = def.stats.restitution;
        body.ghost = def.hitbox.ghost;

        const int bodyId = world_.addBody(body);

        Fighter& fighter = fighters_[i];
        fighter = Fighter{};
        fighter.bodyId = bodyId;
        fighter.def = &def;
        fighter.hp = def.stats.maxHp;
        fighter.maxHp = def.stats.maxHp;
        fighter.alive = true;

        std::vector<const SkillDef*> skillDefs;
        for (const std::string& skillId : def.skills) {
            const SkillDef* skill = pack.findSkill(skillId);
            if (skill != nullptr) {
                skillDefs.push_back(skill);
            } else {
                log::warn("角色 '" + def.id + "' 引用了不存在的技能: " + skillId);
            }
        }
        skills_[i].attach(bodyId, skillDefs);

        // 铺痕技能（冰面这类）：主被动都先挂上，主动的块由 cast 时补
        for (const SkillDef* skill : skillDefs) {
            if (skill == nullptr) {
                continue;
            }
            if (skill->trail.enabled) {
                trails_.attachSource(i, skill);
            }
            // 超速自爆（冰爆）：开局读一次参数
            if (skill->burst.enabled) {
                fighter.burst = skill->burst;
                fighter.burstEnabled = true;
                fighter.burstNext = skill->burst.threshold;
                fighter.burstCd = 0.0f;
            }
        }

        // 被动技能在开局读一次：贯穿、引力井都靠这几个数，之后每步只看状态
        for (const SkillDef* skill : skillDefs) {
            if (skill == nullptr || skill->trigger.kind != TriggerKind::Passive) {
                continue;
            }
            for (const ModifierDef& modifier : skill->modifiers) {
                if (modifier.op != ModifierOp::Pierce) {
                    continue;
                }
                fighter.pierce.damage = modifier.value;
                fighter.pierce.minSpeed = modifier.minSpeed;
                fighter.pierce.push = modifier.push;
            }
            if (skill->gravity.enabled) {
                fighter.gravity.range = skill->gravity.range;
                fighter.gravity.rangeMax = skill->gravity.rangeMax;
                fighter.gravity.growthSeconds = skill->gravity.growthSeconds;
                fighter.gravity.accel = skill->gravity.accel;
                fighter.gravity.coreFactor = skill->gravity.coreFactor;
                fighter.gravity.damage = skill->gravity.damage;
                fighter.gravity.damageMax = skill->gravity.damageMax;
                fighter.gravity.dpsEdge = skill->gravity.dpsEdge;
                fighter.gravity.dpsCenter = skill->gravity.dpsCenter;
                fighter.gravity.tickInterval = skill->gravity.tickInterval;
                fighter.gravity.teleportGuard = skill->gravity.teleportGuard;
                fighter.gravity.teleportMinDist = skill->gravity.teleportMinDist;
            }
        }
    }

    elapsed_ = 0.0f;
    hitCount_ = 0;
    phase_ = MatchPhase::Idle;
    result_ = MatchResult{};
    if (rule_) {
        rule_->reset();
    }
}

void Match::start() {
    if (phase_ != MatchPhase::Fighting) {
        phase_ = MatchPhase::Fighting;
        elapsed_ = 0.0f;
    }
}

void Match::reset() {
    world_.clear();
    skills_[0].reset();
    skills_[1].reset();
    stall_.reset();
    trails_.reset();
    if (map_ != nullptr) {
        const std::uint64_t matchSeed = rngRef().state();
        hazards_.reset(static_cast<std::uint32_t>(matchSeed ^ (matchSeed >> 32)));
    }
    elapsed_ = 0.0f;
    phase_ = MatchPhase::Idle;
    result_ = MatchResult{};
    for (Fighter& fighter : fighters_) {
        fighter = Fighter{};
    }
    if (rule_) {
        rule_->reset();
    }
}

void Match::update(float dt) {
    if (phase_ != MatchPhase::Fighting) {
        return;
    }

    elapsed_ += dt;

    Body* bodies[2] = {world_.body(fighters_[0].bodyId), world_.body(fighters_[1].bodyId)};
    if (bodies[0] == nullptr || bodies[1] == nullptr) {
        return;
    }

    stall_.update(dt);

    if (stall_.lullSeconds() > stall_.params().lullStart) {
        bodies[0]->force += stall_.attraction(*bodies[0], *bodies[1]);
        bodies[1]->force += stall_.attraction(*bodies[1], *bodies[0]);
    }

    // 质量随时间成长：黑洞会越吃越重，吸力也按 mass / 起始质量 放大
    for (int i = 0; i < 2; ++i) {
        Fighter& fighter = fighters_[i];
        if (!fighter.alive || fighter.def == nullptr) {
            continue;
        }
        const StatsDef& stats = fighter.def->stats;
        if (stats.massMax <= stats.mass) {
            continue;
        }
        const float t = stats.massRamp > 0.01f ? clampf(elapsed_ / stats.massRamp, 0.0f, 1.0f) : 1.0f;
        Body& body = *bodies[i];
        body.mass = stats.mass + (stats.massMax - stats.mass) * t;
        body.invMass = body.mass > 0.0f ? 1.0f / body.mass : 0.0f;
    }

    for (int i = 0; i < 2; ++i) {
        Fighter& fighter = fighters_[i];
        if (fighter.alive) {
            const float ratio = fighter.maxHp > 0.0f ? fighter.hp / fighter.maxHp : 0.0f;
            skills_[i].update(dt, ratio, *bodies[i], *bodies[1 - i], rngRef(), events_);
        }
        if (fighter.comboTimer > 0.0f) {
            fighter.comboTimer -= dt;
            if (fighter.comboTimer <= 0.0f) {
                fighter.comboTimer = 0.0f;
                fighter.combo = 0;
            }
        }
        if (fighter.coreTick > 0.0f) {
            fighter.coreTick = std::max(0.0f, fighter.coreTick - dt);
        }
        if (fighter.coreGuard > 0.0f) {
            fighter.coreGuard = std::max(0.0f, fighter.coreGuard - dt);
        }
    }

    // 万向天引：范围内持续吸力 + 场内掉血 + 到点爆炸。爆炸之后才进冷却（冷却在 SkillSystem 里设）。
    for (int i = 0; i < 2; ++i) {
        Body& self = *bodies[i];
        Body& enemy = *bodies[1 - i];

        PullField field;
        if (fighters_[i].alive && skills_[i].pullField(field)) {
            const Vec2 delta = self.pos - enemy.pos;
            const float dist = lengthOf(delta);
            if (dist > 1e-3f && dist <= field.radius) {
                // 质量越大吸得越狠
                float massScale = 1.0f;
                if (fighters_[i].def != nullptr && fighters_[i].def->stats.mass > 0.0f) {
                    massScale = self.mass / fighters_[i].def->stats.mass;
                }
                enemy.force += delta * (field.accel * massScale / dist);

                const float ratio = 1.0f - dist / field.radius;
                const float dps = field.dpsEdge + (field.dpsCenter - field.dpsEdge) * ratio;
                if (dps > 0.0f) {
                    applyDamage(fighters_[1 - i].bodyId, dps * dt, true);
                }
            }
        }

        float blastRadius = 0.0f;
        float blastDamage = 0.0f;
        if (skills_[i].consumeBlast(blastRadius, blastDamage)) {
            if (fighters_[1 - i].alive && lengthOf(enemy.pos - self.pos) <= blastRadius) {
                applyDamage(fighters_[1 - i].bodyId, blastDamage, true);
            }
            Event event;
            event.type = EventType::SkillExpire;
            event.a = fighters_[i].bodyId;
            event.pos = self.pos;
            event.value = blastRadius;
            events_.publish(event);
        }
    }

    // 引力井（被动）：把范围内的敌人往中心拉（保留切向速度 → 会绕着转），
    // 进到核心圈就掉血并把对方随机传走。大招期间被动失效。
    for (int i = 0; i < 2; ++i) {
        Fighter& me = fighters_[i];
        Fighter& foe = fighters_[1 - i];
        if (!me.alive || !foe.alive || me.gravity.range <= 0.0f || skills_[i].suppressesPassive()) {
            continue;
        }

        Body& self = *bodies[i];
        Body& enemy = *bodies[1 - i];
        const Vec2 delta = self.pos - enemy.pos;
        const float dist = lengthOf(delta);
        if (dist <= 1e-3f) {
            continue;
        }

        // 范围和伤害都按对局时间成长（同一个 growthSeconds）
        const float growth = growthOf(elapsed_, me.gravity.growthSeconds);
        const float range = me.gravity.range + (me.gravity.rangeMax - me.gravity.range) * growth;
        if (dist > range) {
            continue;
        }

        // 质量越大吸得越狠（body.mass 每步已经按时间更新过）
        float massScale = 1.0f;
        if (me.def != nullptr && me.def->stats.mass > 0.0f) {
            massScale = self.mass / me.def->stats.mass;
        }
        enemy.force += delta * (me.gravity.accel * massScale / dist);

        // 吸力场持续伤害：边缘少、中心多，按距离线性插值
        const float fieldDps =
            me.gravity.dpsEdge + (me.gravity.dpsCenter - me.gravity.dpsEdge) * (1.0f - dist / range);
        if (fieldDps > 0.0f) {
            applyDamage(foe.bodyId, fieldDps * dt, true);
        }

        const float core = me.gravity.coreFactor * self.radius;
        if (dist > core || me.coreTick > 0.0f || foe.coreGuard > 0.0f) {
            continue;
        }

        const float damage = me.gravity.damage + (me.gravity.damageMax - me.gravity.damage) * growth;
        me.coreTick = me.gravity.tickInterval;
        foe.coreGuard = me.gravity.teleportGuard;

        const Vec2 victimPos = enemy.pos;
        applyDamage(foe.bodyId, damage, true);
        if (foe.alive) {
            teleportRandom(1 - i, self.pos, me.gravity.teleportMinDist);
            Event event;
            event.type = EventType::SkillExpire;
            event.a = me.bodyId;
            event.pos = victimPos;
            event.value = 44.0f;
            events_.publish(event);
        }
    }

    // 贯穿是「被动」：速度够快才生效。原地蓄力时速度是 0，照常被弹开、照常被打断。
    for (int i = 0; i < 2; ++i) {
        const Fighter& fighter = fighters_[i];
        const bool phase = fighter.alive && fighter.pierce.push > 0.0f &&
                           lengthOf(bodies[i]->vel) >= fighter.pierce.minSpeed;
        bodies[i]->phasePush = phase ? fighter.pierce.push : 0.0f;
    }

    // 反弹糖：只在墙反弹里生效，所以每步把「还剩多少加成」写进 Body（World 读它）。
    for (int i = 0; i < 2; ++i) {
        Fighter& fighter = fighters_[i];
        if (fighter.wallBounceLeft > 0.0f) {
            fighter.wallBounceLeft = std::max(0.0f, fighter.wallBounceLeft - dt);
            if (fighter.wallBounceLeft <= 0.0f) {
                fighter.wallBounceBoost = 0.0f;
            }
        }
        bodies[i]->wallBounceBoost = fighter.wallBounceLeft > 0.0f ? fighter.wallBounceBoost : 0.0f;
    }

    zone_.update(dt, stall_.lullSeconds());
    // 场地缩到装不下两个球：直接结算，HP 高者胜。到此为止不会再跑物理，
    // 所以不会出现「两个球被挤在同一条线上反复弹」的退化状态。
    const Rect field = arena_.bounds();
    const float need = bodies[0]->radius + bodies[1]->radius;
    if (field.w < need || field.h < need) {
        finishByHp();
        return;
    }

    // 地图随机事件：位置抽样和阶段推进都在 HazardSystem 里，效果在这里统一结算。
    // 伤害照样走 applyDamage()（环境伤害，不计连击），传送只改 Body.pos，拾取走修饰器。
    HazardTarget hazardTargets[2];
    for (int i = 0; i < 2; ++i) {
        hazardTargets[i].pos = bodies[i]->pos;
        hazardTargets[i].radius = bodies[i]->radius;
        hazardTargets[i].alive = fighters_[i].alive;
    }
    hazards_.update(dt, elapsed_, arena_, hazardTargets);
    for (const HazardEffect& effect : hazards_.effects()) {
        if (effect.target < 0 || effect.target > 1) {
            continue;
        }
        if (effect.kind == HazardKind::ZoneDamage) {
            // 炮击区：一次性伤害 + 击退。速度增量不在这里限幅，
            // 下一步物理会统一按 physics.maxSpeed 收住。
            applyDamage(fighters_[effect.target].bodyId, effect.amount, false,
                        DamageSource::Environment);
            if (Body* body = world_.body(fighters_[effect.target].bodyId)) {
                body->vel = body->vel + effect.vel;
            }
        } else if (effect.kind == HazardKind::Launcher) {
            // 弹射板：覆盖当前速度（不是叠加），落点由板面朝向决定，观战更好预测
            if (Body* body = world_.body(fighters_[effect.target].bodyId)) {
                body->vel = effect.vel;
            }
        } else if (effect.kind == HazardKind::ZoneSlow) {
            // 泥沼：每秒把速度缩到 factor 比例（按步积分），到底速度就不再减
            if (Body* body = world_.body(fighters_[effect.target].bodyId)) {
                if (lengthOf(body->vel) > kSlowFloor) {
                    const float keep = 1.0f - (1.0f - clampf(effect.amount, 0.0f, 1.0f)) * dt;
                    body->vel = body->vel * keep;
                }
            }
        } else if (effect.kind == HazardKind::Spike) {
            // 地刺：固定伤害。不吃 physics.damageScale，也不会被冰冻翻倍（环境伤害），
            // 所以内容里写多少就是多少。护盾照样能挡（applyDamage 内部处理）。
            applyDamage(fighters_[effect.target].bodyId, effect.amount, false,
                        DamageSource::Environment);
        } else if (effect.kind == HazardKind::Portal) {
            if (Body* body = world_.body(fighters_[effect.target].bodyId)) {
                body->pos = effect.to;
                body->force = Vec2{0.0f, 0.0f};
            }
        } else {
            applyPickup(effect);
        }
    }

    // ---- 地面痕迹（冰面）：铺块、踩上去的加速/减速、冰冻累积（ADR-031）----
    // 主动铺痕技能刚放出来的那一步，在脚下补一块大痕迹；被动的小痕迹由 TrailField 按距离铺。
    for (int i = 0; i < 2; ++i) {
        const SkillDef* castDef = nullptr;
        if (skills_[i].consumeTrailCast(castDef) && castDef != nullptr) {
            trails_.castPatch(i, bodies[i]->pos, elapsed_, castDef);
        }
    }

    const Body* trailBodies[2] = {bodies[0], bodies[1]};
    trails_.update(dt, elapsed_, trailBodies);

    for (int i = 0; i < 2; ++i) {
        Fighter& fighter = fighters_[i];
        Body& body = *bodies[i];
        if (!fighter.alive) {
            continue;
        }

        // 冻住：速度按 frozenScale 往下压，冻着的时候不算踩冰、也不继续累积
        if (fighter.frozenLeft > 0.0f) {
            fighter.frozenLeft = std::max(0.0f, fighter.frozenLeft - dt);
            const float keep = 1.0f - (1.0f - clampf(fighter.frozenScale, 0.0f, 1.0f)) * dt;
            if (lengthOf(body.vel) > kSlowFloor * 0.25f) {
                body.vel = body.vel * keep;
            }
            continue;
        }

        const TrailPatch* foeIce = trails_.covering(i, body.pos, body.radius, false);
        const TrailPatch* ownIce = trails_.covering(i, body.pos, body.radius, true);

        if (foeIce != nullptr) {
            // 对手的痕迹：减速。**减速有下限**（foeSpeedFloor）—— 只压一部分速度，
            // 不能把球拖到停住（否则被冻住的球再也跑不掉，观战很难看，ADR-032）。
            const float floorSpeed = std::max(kSlowFloor, foeIce->spec.foeSpeedFloor);
            const float speedNow = lengthOf(body.vel);
            if (speedNow > floorSpeed) {
                const float keep = 1.0f - (1.0f - clampf(foeIce->spec.foeScale, 0.0f, 1.0f)) * dt;
                body.vel = body.vel * keep;
                if (lengthOf(body.vel) < floorSpeed) {
                    body.vel = normalized(body.vel) * floorSpeed;
                }
            }
            fighter.chill += dt;
            fighter.chillDecay = foeIce->spec.chillDecay;
            // 冰面磨血：按步结算，不计连击（但算技能伤害，冻住时照样翻倍）
            if (foeIce->spec.dps > 0.0f) {
                applyDamage(fighters_[i].bodyId, foeIce->spec.dps * dt, false,
                            DamageSource::Skill);
            }
            if (foeIce->spec.chillSeconds > 0.0f && fighter.chill >= foeIce->spec.chillSeconds) {
                // 碎冰伤害**先**结算，再上冰冻状态：否则同一帧里这一下会被翻倍两次
                if (foeIce->spec.burstDamage > 0.0f) {
                    applyDamage(fighters_[i].bodyId, foeIce->spec.burstDamage, false,
                                DamageSource::Skill);
                }
                fighter.chill = 0.0f;
                fighter.frozenLeft = foeIce->spec.frozenSeconds;
                fighter.frozenScale = foeIce->spec.frozenScale;
                fighter.frozenDamageScale = foeIce->spec.frozenDamageScale;
                body.vel = body.vel * clampf(foeIce->spec.frozenScale, 0.0f, 1.0f);
                log::info("freeze: fighter " + std::to_string(i) + " at " +
                          std::to_string(static_cast<int>(elapsed_)) + "s");
            }
        } else if (fighter.chill > 0.0f) {
            // 离开痕迹后衰减（每秒掉 chillDecay 比例），不会一下子归零
            fighter.chill -=
                fighter.chill * clampf(fighter.chillDecay, 0.0f, 1.0f) * dt;
            if (fighter.chill < 0.01f) {
                fighter.chill = 0.0f;
            }
        }

        // 自己的痕迹：加速（按步积分，上限由物理层 maxSpeed 兜住）
        if (ownIce != nullptr) {
            const float boost = clampf(ownIce->spec.selfScale, 1.0f, 4.0f);
            if (boost > 1.0f) {
                body.vel = body.vel * (1.0f + (boost - 1.0f) * dt);
            }
        }
    }

    // ---- 超速自爆（冰爆）：速度越过阈值就炸一次，回到 resetSpeed 并自扣血（ADR-032）----
    for (int i = 0; i < 2; ++i) {
        Fighter& fighter = fighters_[i];
        Body& body = *bodies[i];
        if (!fighter.alive || !fighter.burstEnabled) {
            continue;
        }
        if (fighter.burstCd > 0.0f) {
            fighter.burstCd = std::max(0.0f, fighter.burstCd - dt);
        }
        const float speed = lengthOf(body.vel);
        if (speed <= fighter.burstNext || fighter.burstCd > 0.0f) {
            continue;
        }

        Vec2 dir = normalized(body.vel);
        if (lengthSq(dir) < 0.5f) {
            dir = Vec2{1.0f, 0.0f};
        }
        body.vel = dir * std::max(0.0f, fighter.burst.resetSpeed);

        // 对周围对手造成一次伤害并推开（这一下算技能伤害）
        Body& foe = *bodies[1 - i];
        const float dist = lengthOf(foe.pos - body.pos);
        if (fighters_[1 - i].alive && dist <= fighter.burst.radius + foe.radius) {
            applyDamage(fighters_[1 - i].bodyId, fighter.burst.damage, true,
                        DamageSource::Skill);
            const Vec2 away = normalized(foe.pos - body.pos);
            foe.vel = foe.vel + (lengthSq(away) > 0.5f ? away : dir) * fighter.burst.push;
        }
        // 自伤：不算连击，也不受自己的冰冻倍率影响
        if (fighter.burst.selfDamage > 0.0f) {
            applyDamage(fighters_[i].bodyId, fighter.burst.selfDamage, false,
                        DamageSource::Environment);
        }

        Event event;
        event.type = EventType::SkillExpire;
        event.a = fighter.bodyId;
        event.pos = body.pos;
        event.value = fighter.burst.radius;
        events_.publish(event);
        log::info("ice burst: fighter " + std::to_string(i) + " at " +
                  std::to_string(static_cast<int>(elapsed_)) + "s speed=" +
                  std::to_string(static_cast<int>(speed)) + " next=" +
                  std::to_string(static_cast<int>(fighter.burstNext)));

        // 越爆越难爆：阈值抬一档（封顶），并进内置 CD
        fighter.burstNext = std::min(fighter.burst.thresholdMax,
                                     fighter.burstNext + std::max(0.0f, fighter.burst.thresholdStep));
        fighter.burstCd = std::max(0.0f, fighter.burst.cooldown);
    }

    // ---- 低速脱困：所有球通用，速度连续低于阈值满 N 秒就爆一段速度（ADR-032）----
    {
        const float escSpeed = map_ != nullptr ? map_->physics.escapeSpeed : 120.0f;
        const float escSeconds = map_ != nullptr ? map_->physics.escapeSeconds : 2.0f;
        const float escBoost = map_ != nullptr ? map_->physics.escapeBoost : 500.0f;
        const float escCd = map_ != nullptr ? map_->physics.escapeCooldown : 5.0f;
        const bool escOn = escSeconds > 0.0f && escBoost > 0.0f;

        for (int i = 0; i < 2; ++i) {
            Fighter& fighter = fighters_[i];
            Body& body = *bodies[i];
            if (!fighter.alive) {
                continue;
            }
            if (fighter.escapeCd > 0.0f) {
                fighter.escapeCd = std::max(0.0f, fighter.escapeCd - dt);
            }
            if (!escOn) {
                continue;
            }
            if (lengthOf(body.vel) < escSpeed) {
                fighter.escapeAccum += dt;
            } else {
                fighter.escapeAccum = 0.0f;
            }
            if (fighter.escapeAccum < escSeconds || fighter.escapeCd > 0.0f) {
                continue;
            }

            // 方向：沿当前速度；几乎停住时朝「远离对手」的方向弹开
            Vec2 dir = normalized(body.vel);
            if (lengthSq(dir) < 0.5f) {
                dir = normalized(body.pos - (*bodies[1 - i]).pos);
            }
            if (lengthSq(dir) < 0.5f) {
                dir = Vec2{1.0f, 0.0f};
            }
            body.vel = dir * escBoost;
            fighter.escapeAccum = 0.0f;
            fighter.escapeCd = std::max(0.0f, escCd);
            log::info("escape burst: fighter " + std::to_string(i) + " at " +
                      std::to_string(static_cast<int>(elapsed_)) + "s");
        }
    }

    FightStatus status[2];
    for (int i = 0; i < 2; ++i) {
        status[i].id = fighters_[i].bodyId;
        status[i].hp = fighters_[i].hp;
        status[i].maxHp = fighters_[i].maxHp;
        status[i].alive = fighters_[i].alive;
    }

    if (rule_) {
        const MatchResult result = rule_->evaluate(status[0], status[1], elapsed_);
        if (result.finished) {
            result_ = result;
            phase_ = MatchPhase::Finished;

            Event event;
            event.type = EventType::RoundEnd;
            event.a = result.winnerId;
            event.value = elapsed_;
            events_.publish(event);
        }
    }
}

void Match::onEvent(const Event& event) {
    if (phase_ != MatchPhase::Fighting) {
        return;
    }
    if (event.type == EventType::ObstacleCrushed) {
        applyCrushBlast(event);
        return;
    }
    if (event.type != EventType::Hit) {
        return;
    }

    int attackerIndex = -1;
    int victimIndex = -1;
    for (int i = 0; i < 2; ++i) {
        if (fighters_[i].bodyId == event.a) {
            attackerIndex = i;
        }
        if (fighters_[i].bodyId == event.b) {
            victimIndex = i;
        }
    }
    if (attackerIndex < 0 || victimIndex < 0 || attackerIndex == victimIndex) {
        return;
    }

    Fighter& victim = fighters_[victimIndex];
    if (!victim.alive) {
        return;
    }

    stall_.onHit();
    hitCount_ += 1;

    // 冲刺撞击：冲出去的那一方只让对手吃一次额外伤害（与碰撞伤害的倍率无关）
    for (int i = 0; i < 2; ++i) {
        float ramScale = 0.0f;
        if (skills_[i].consumeRam(ramScale)) {
            applyDamage(fighters_[1 - i].bodyId, ramScale * event.value, true);
        }
    }

    // 贯穿伤害：物理层保证「刚撞上」那一步只发一次 Hit，所以一次穿过只刮一次
    for (int i = 0; i < 2; ++i) {
        const Body* body = world_.body(fighters_[i].bodyId);
        if (body == nullptr || body->phasePush <= 0.0f || fighters_[i].pierce.damage <= 0.0f) {
            continue;
        }
        applyDamage(fighters_[1 - i].bodyId, fighters_[i].pierce.damage, true);
    }

    // 撞上就算打断蓄力：不看这一下掉了多少血（碰撞伤害可能被数据关成 0）
    skills_[0].interruptCharge();
    skills_[1].interruptCharge();

    const float refSpeed = map_ != nullptr ? std::max(1.0f, map_->physics.refSpeed) : 400.0f;
    // 万向天引期间整对不吃撞击伤害（黑洞自己还有无敌兜底）
    const bool ultRunning = skills_[0].omnipullActive() || skills_[1].omnipullActive();

    // 撞一次各自结算：系数按**挨撞的人**算 —— hitbox.contact 是「我这具身体挨撞有多疼」，
    // 0 表示撞它不疼（也打不出反伤），地图的 damageScale 是全局底数。
    for (int i = 0; i < 2; ++i) {
        Fighter& fighter = fighters_[i];
        if (!fighter.alive) {
            continue;
        }
        if (fighter.comboTimer > 0.0f) {
            fighter.combo += 1;
        } else {
            fighter.combo = 1;
        }
        fighter.comboTimer = 3.0f;

        float multiplier = 1.0f + 0.15f * static_cast<float>(fighter.combo - 1);
        if (multiplier > 2.5f) {
            multiplier = 2.5f;
        }

        float contactScale = 0.0f;
        if (!ultRunning) {
            contactScale = map_ != nullptr ? map_->physics.damageScale : 1.0f;
            if (fighter.def != nullptr && fighter.def->hitbox.contact > contactScale) {
                contactScale = fighter.def->hitbox.contact;
            }
        }
        const float damage = 12.0f * contactScale * (event.value / refSpeed) * multiplier;

        if (rule_) {
            rule_->onHit(fighter.bodyId, fighters_[1 - i].bodyId, damage);
        }
        applyDamage(fighter.bodyId, damage, true);
    }
}

void Match::applyDamage(int victimBodyId, float amount, bool countsForCombo, DamageSource source) {
    if (phase_ != MatchPhase::Fighting || amount <= 0.0f) {
        return;
    }

    for (int i = 0; i < 2; ++i) {
        Fighter& fighter = fighters_[i];
        if (fighter.bodyId != victimBodyId || !fighter.alive) {
            continue;
        }
        // 万向天引期间自己无敌：连缩圈伤害也不吃
        if (skills_[i].invulnerable()) {
            return;
        }

        // 冻住的目标：撞击和技能伤害翻倍；环境伤害（缩圈/事件/压碎）不翻，否则冰面 + 炮击无解
        if (source != DamageSource::Environment && fighter.frozenLeft > 0.0f) {
            amount *= std::max(0.0f, fighter.frozenDamageScale);
        }

        float remaining = amount;
        if (fighter.shield > 0.0f) {
            const float absorbed = std::min(fighter.shield, remaining);
            fighter.shield -= absorbed;
            remaining -= absorbed;
        }
        if (remaining <= 0.0f) {
            return;
        }

        fighter.hp = std::max(0.0f, fighter.hp - remaining);
        if (!countsForCombo && rule_) {
            rule_->onEnvironmentDamage(victimBodyId, remaining);
        }

        if (fighter.hp <= 0.0f) {
            fighter.alive = false;
            if (Body* body = world_.body(fighter.bodyId)) {
                body->active = false;
            }

            Event event;
            event.type = EventType::Death;
            event.a = fighter.bodyId;
            event.value = elapsed_;
            events_.publish(event);

            log::info("fighter " + std::to_string(i) + " died at " +
                      std::to_string(static_cast<int>(elapsed_)) + "s");
        }
        return;
    }
}

void Match::teleportRandom(int victimIndex, Vec2 awayFrom, float minDist) {
    if (victimIndex < 0 || victimIndex > 1) {
        return;
    }
    Fighter& victim = fighters_[victimIndex];
    Body* body = world_.body(victim.bodyId);
    if (body == nullptr || !body->active) {
        return;
    }

    const Rect field = arena_.bounds();
    const std::vector<Obstacle>& obstacles = arena_.obstacles();
    Rng& rng = rngRef();

    // 拒绝采样：随机撒点，撞墙/压障碍/离黑洞太近就重撒。64 次都不行就原地不动。
    for (int attempt = 0; attempt < 64; ++attempt) {
        const Vec2 point{rng.range(field.left(), field.right()),
                         rng.range(field.top(), field.bottom())};
        if (!arena_.contains(point, body->radius)) {
            continue;
        }
        if (lengthOf(point - awayFrom) < minDist) {
            continue;
        }

        bool blocked = false;
        for (const Obstacle& obstacle : obstacles) {
            if (obstacle.shape == ObstacleShape::Circle) {
                blocked = lengthOf(point - obstacle.pos) < body->radius + obstacle.radius;
            } else {
                const Rect rect{obstacle.pos.x - obstacle.size.x * 0.5f,
                                obstacle.pos.y - obstacle.size.y * 0.5f,
                                obstacle.size.x,
                                obstacle.size.y};
                const Vec2 closest{clampf(point.x, rect.left(), rect.right()),
                                   clampf(point.y, rect.top(), rect.bottom())};
                blocked = lengthOf(point - closest) < body->radius;
            }
            if (blocked) {
                break;
            }
        }
        if (blocked) {
            continue;
        }

        body->pos = point;
        body->force = Vec2{0.0f, 0.0f};
        return;
    }
}

void Match::finishByHp() {
    if (phase_ != MatchPhase::Fighting) {
        return;
    }

    MatchResult result;
    result.finished = true;
    result.reason = "zone_zero";
    if (fighters_[0].hp > fighters_[1].hp) {
        result.winnerId = fighters_[0].bodyId;
    } else if (fighters_[1].hp > fighters_[0].hp) {
        result.winnerId = fighters_[1].bodyId;
    }

    result_ = result;
    phase_ = MatchPhase::Finished;

    Event event;
    event.type = EventType::RoundEnd;
    event.a = result.winnerId;
    event.value = elapsed_;
    events_.publish(event);
}

MatchPhase Match::phase() const { return phase_; }
int Match::hitCount() const { return hitCount_; }

const Fighter& Match::fighter(int index) const {
    static const Fighter kEmpty{};
    if (index < 0 || index > 1) {
        return kEmpty;
    }
    return fighters_[index];
}

const MatchResult& Match::result() const { return result_; }

float Match::elapsed() const { return elapsed_; }

StallGuard& Match::stallGuard() { return stall_; }
const StallGuard& Match::stallGuard() const { return stall_; }
ZoneController& Match::zone() { return zone_; }

const SkillSystem& Match::skills(int index) const {
    static const SkillSystem kEmpty{};
    if (index < 0 || index > 1) {
        return kEmpty;
    }
    return skills_[index];
}

const HazardSystem& Match::hazards() const { return hazards_; }
HazardSystem& Match::hazards() { return hazards_; }

const TrailField& Match::trails() const { return trails_; }

bool Match::escapeReady(int index) const {
    if (index < 0 || index > 1) {
        return false;
    }
    if (map_ != nullptr &&
        (map_->physics.escapeSeconds <= 0.0f || map_->physics.escapeBoost <= 0.0f)) {
        return false;
    }
    return fighters_[index].escapeCd <= 0.0f;
}

SkillSystem& Match::skills(int index) {
    static SkillSystem kEmpty{};
    if (index < 0 || index > 1) {
        return kEmpty;
    }
    return skills_[index];
}

void Match::applyCrushBlast(const Event& event) {
    if (map_ == nullptr || !map_->crush.enabled) {
        return;
    }
    const float radius = map_->crush.radius;
    const float damage = map_->crush.damage;
    if (radius <= 0.0f || damage <= 0.0f) {
        return;
    }

    // 以障碍原来的位置为圆心，按距离线性衰减。环境伤害：不计连击。
    log::info("obstacle crushed: blast r=" + std::to_string(static_cast<int>(radius)) +
              " at " + std::to_string(static_cast<int>(event.pos.x)) + "," +
              std::to_string(static_cast<int>(event.pos.y)));
    for (int i = 0; i < 2; ++i) {
        if (!fighters_[i].alive) {
            continue;
        }
        const Body* body = world_.body(fighters_[i].bodyId);
        if (body == nullptr) {
            continue;
        }
        const float dist = lengthOf(body->pos - event.pos);
        if (dist > radius) {
            continue;
        }
        const float falloff = 1.0f - dist / radius;
        applyDamage(fighters_[i].bodyId, damage * falloff, false, DamageSource::Environment);
    }
}

void Match::applyPickup(const HazardEffect& effect) {
    const std::vector<HazardDef>& defs = hazards_.defs();
    if (effect.defIndex < 0 || effect.defIndex >= static_cast<int>(defs.size())) {
        return;
    }
    if (effect.target < 0 || effect.target > 1) {
        return;
    }

    Fighter& fighter = fighters_[effect.target];
    Body* body = world_.body(fighter.bodyId);
    if (!fighter.alive || body == nullptr) {
        return;
    }

    const HazardDef& def = defs[static_cast<std::size_t>(effect.defIndex)];
    log::info("pickup: fighter " + std::to_string(effect.target) + " got " + opName(def.op) +
              " (" + std::to_string(static_cast<int>(effect.amount)) + ")");
    switch (def.op) {
        case ModifierOp::Heal:
            fighter.hp = std::min(fighter.maxHp, fighter.hp + effect.amount);
            break;
        case ModifierOp::Shield:
            fighter.shield += effect.amount;
            break;
        case ModifierOp::AddSpeed: {
            // 沿当前速度方向加脉冲；停住的时候朝对手冲，否则这个拾取白吃
            Vec2 dir = normalized(body->vel);
            if (lengthSq(dir) < 0.5f) {
                const Body* foe = world_.body(fighters_[1 - effect.target].bodyId);
                dir = foe != nullptr ? normalized(foe->pos - body->pos) : Vec2{1.0f, 0.0f};
            }
            body->vel += dir * effect.amount;
            break;
        }
        case ModifierOp::CooldownReset:
            // 减 CD 球：主动技能的冷却直接清零，下一帧就能放
            skills_[effect.target].resetCooldowns();
            break;
        case ModifierOp::BounceBoost: {
            // 反弹糖：墙恢复系数加这么多（钳到 1），持续 def.duration
            fighter.wallBounceBoost = clampf(effect.amount, 0.0f, 1.0f);
            if (def.duration > 0.0f) {
                fighter.wallBounceLeft = def.duration;
            } else {
                fighter.wallBounceLeft = 5.0f;
            }
            break;
        }
        default: {
            // 其余 op 需要「持续一段时间」的状态（lifesteal / slow_field / resize / teleport …），
            // 技能那边也还没实现；这里只提示一次，不假装生效。
            const std::size_t slot = static_cast<std::size_t>(effect.defIndex);
            if (slot < pickupOpWarned_.size() && pickupOpWarned_[slot] == 0) {
                pickupOpWarned_[slot] = 1;
                log::warn("hazards[" + std::to_string(effect.defIndex) +
                          "] 的 op 还没有「拾取即生效」的实现，本次未生效");
            }
            break;
        }
    }
}

} // namespace orbduel
