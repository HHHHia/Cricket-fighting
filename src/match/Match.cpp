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

void Match::setup(const std::vector<const CharacterDef*>& defs,
                  const MapDef& map,
                  const ContentPack& pack,
                  Rng& rng) {
    world_.clear();
    for (SkillSystem& skills : skills_) {
        skills.reset();
    }
    stall_.reset();
    zone_.configure(map.shrink);
    trails_.clear();
    meteors_.clear();

    count_ = static_cast<int>(defs.size());
    if (count_ > kMaxFighters) {
        log::warn("一局最多 " + std::to_string(kMaxFighters) + " 个球，多出来的被忽略");
        count_ = kMaxFighters;
    }
    if (count_ < 2) {
        log::error("对局至少要 2 个球");
        count_ = 0;
        return;
    }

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

    // 出生点：地图里不再写 spawns（2026-11-16 起），开局现场随机生成。
    // 抽样用独立 Rng（种子取自本局随机源）：--seed 决定出生位置，抽样本身
    // 不消耗物理/技能那条流（和 hazards 同一套口径，ADR-023）。
    Rng spawnRng(matchSeed ^ 0xA24BAED4963EE407ULL);

    const Vec2 center = bounds.center();

    // 可用区域 = 场地内缩「墙厚 + 最大球半径 + 余量」；再按障碍检查净空。
    float maxRadius = 18.0f;
    for (const CharacterDef* def : defs) {
        maxRadius = std::max(maxRadius, def->hitbox.radius);
    }
    const float spawnInset = map.theme.wallThickness + maxRadius + kSpawnWallMargin;
    Rect usable = bounds;
    usable.x += spawnInset;
    usable.y += spawnInset;
    usable.w -= spawnInset * 2.0f;
    usable.h -= spawnInset * 2.0f;
    if (usable.w < 1.0f) {
        usable.w = 1.0f;
    }
    if (usable.h < 1.0f) {
        usable.h = 1.0f;
    }
    const float shortSide = std::max(64.0f, std::min(bounds.w, bounds.h));
    const float minDistanceSq =
        shortSide * map.spawnMinDistanceRatio * shortSide * map.spawnMinDistanceRatio;

    const auto blocked = [&](Vec2 pos) -> bool {
        const float limit = maxRadius + kSpawnObstacleClearance;
        for (const ObstacleDef& obstacle : map.obstacles) {
            if (obstacle.shape == "circle") {
                const float reach = obstacle.radius + limit;
                if (lengthSq(pos - obstacle.pos) < reach * reach) {
                    return true;
                }
                continue;
            }
            // rect：先把点夹到矩形外沿，再看离最近点的距离够不够净空。
            const float halfW = obstacle.size.x * 0.5f;
            const float halfH = obstacle.size.y * 0.5f;
            const float dx = std::max(std::fabs(pos.x - obstacle.pos.x) - halfW, 0.0f);
            const float dy = std::max(std::fabs(pos.y - obstacle.pos.y) - halfH, 0.0f);
            if (dx * dx + dy * dy < limit * limit) {
                return true;
            }
        }
        return false;
    };

    std::vector<Vec2> spawnPos(static_cast<std::size_t>(count_));
    if (count_ == 2) {
        // 两点随机撒：拒绝采样，间距或净空不合格就重抽。
        bool placed = false;
        for (int attempt = 0; attempt < kSpawnPickRetries && !placed; ++attempt) {
            const Vec2 a{usable.x + spawnRng.nextFloat() * usable.w,
                         usable.y + spawnRng.nextFloat() * usable.h};
            const Vec2 b{usable.x + spawnRng.nextFloat() * usable.w,
                         usable.y + spawnRng.nextFloat() * usable.h};
            if (lengthSq(a - b) < minDistanceSq || blocked(a) || blocked(b)) {
                continue;
            }
            spawnPos[0] = a;
            spawnPos[1] = b;
            placed = true;
        }
        if (!placed) {
            // 回退：8×8 网格上找第一对同时满足「不压障碍 + 间距」的点。
            constexpr int kGrid = 8;
            for (int gx = 0; gx < kGrid && !placed; ++gx) {
                for (int gy = 0; gy < kGrid && !placed; ++gy) {
                    const Vec2 a{usable.x + usable.w * (static_cast<float>(gx) + 0.5f) /
                                                   static_cast<float>(kGrid),
                                 usable.y + usable.h * (static_cast<float>(gy) + 0.5f) /
                                                   static_cast<float>(kGrid)};
                    if (blocked(a)) {
                        continue;
                    }
                    for (int hx = 0; hx < kGrid && !placed; ++hx) {
                        for (int hy = 0; hy < kGrid; ++hy) {
                            const Vec2 b{usable.x + usable.w * (static_cast<float>(hx) + 0.5f) /
                                                       static_cast<float>(kGrid),
                                         usable.y + usable.h * (static_cast<float>(hy) + 0.5f) /
                                                       static_cast<float>(kGrid)};
                            if (blocked(b) || lengthSq(a - b) < minDistanceSq) {
                                continue;
                            }
                            spawnPos[0] = a;
                            spawnPos[1] = b;
                            placed = true;
                            break;
                        }
                    }
                }
            }
        }
        if (!placed) {
            // 最后一招：可用区域的对角两端。加载期已保证对角线够最小间距。
            log::warn("随机出生点找不到合法组合，退回可用区域的对角两端");
            spawnPos[0] = Vec2{usable.x, usable.y};
            spawnPos[1] = Vec2{usable.x + usable.w, usable.y + usable.h};
        }
    } else {
        // 3 球以上沿内圈均分（纯随机在小场地摆不下 8 个），起始角随机让每局不同。
        const float ringRadius = std::min(bounds.w, bounds.h) * 0.32f;
        const float startAngle = spawnRng.range(0.0f, 2.0f * kPi);
        for (int i = 0; i < count_; ++i) {
            const float angle = startAngle + 2.0f * kPi * static_cast<float>(i) /
                                              static_cast<float>(count_);
            spawnPos[static_cast<std::size_t>(i)] = center + fromAngle(angle) * ringRadius;
        }
    }

    for (int i = 0; i < count_; ++i) {
        const CharacterDef& def = *defs[static_cast<std::size_t>(i)];
        const Vec2 pos = spawnPos[static_cast<std::size_t>(i)];

        // 一律朝场地中心出发：多球没有「左右」可言，往外飞就开局撞墙。
        // 再偏 ±kSpawnDirJitterDeg —— 原来的 ±4° 防僵局抖动已被它覆盖。
        Vec2 direction = normalized(center - pos);
        if (lengthSq(direction) < 0.5f) {
            direction = Vec2{1.0f, 0.0f};
        }
        direction = rotated(direction, degToRad(spawnRng.range(-kSpawnDirJitterDeg, kSpawnDirJitterDeg)));
        log::info("spawn #" + std::to_string(i) + " pos=(" +
                  std::to_string(static_cast<int>(pos.x)) + "," +
                  std::to_string(static_cast<int>(pos.y)) + ") dir=" +
                  std::to_string(static_cast<int>(radToDeg(angleOf(direction)))) + "deg");

        Body body;
        body.pos = pos;
        body.vel = direction * def.stats.startSpeed;
        body.radius = def.hitbox.radius;
        body.mass = def.stats.mass;
        body.restitution = def.stats.restitution;
        body.ghost = def.hitbox.ghost;

        const int bodyId = world_.addBody(body);

        Fighter& fighter = fighters_[i];
        fighter = Fighter{};
        fighter.bodyId = bodyId;
        fighter.team = i;  // 自由混战：每个球自成一队（团队战在这里改成同一队号）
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
            // 环绕小球（熔火环）：开局读一次参数，槽位先全部点亮
            if (skill->orbit.enabled && !fighter.orbitEnabled) {
                fighter.orbit = skill->orbit;
                fighter.orbitEnabled = true;
                fighter.orbitAngle = 0.0f;
                fighter.orbCap = std::max(1, std::min(skill->orbit.count, kMaxOrbitSlots));
                for (int slot = 0; slot < kMaxOrbitSlots; ++slot) {
                    fighter.orbSpent[slot] = false;
                    fighter.orbRespawn[slot] = 0.0f;
                }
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
    for (SkillSystem& skills : skills_) {
        skills.reset();
    }
    stall_.reset();
    trails_.reset();
    meteors_.clear();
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

    Body* bodies[kMaxFighters] = {};
    for (int i = 0; i < count_; ++i) {
        bodies[i] = world_.body(fighters_[i].bodyId);
        if (bodies[i] == nullptr) {
            return;
        }
    }

    stall_.update(dt);

    if (stall_.lullSeconds() > stall_.params().lullStart) {
        // 两两互吸：N 个球时每个球被其余每个活着的球拉一次
        for (int i = 0; i < count_; ++i) {
            for (int j = i + 1; j < count_; ++j) {
                if (!fighters_[i].alive || !fighters_[j].alive) {
                    continue;
                }
                bodies[i]->force += stall_.attraction(*bodies[i], *bodies[j]);
                bodies[j]->force += stall_.attraction(*bodies[j], *bodies[i]);
            }
        }
    }

    // 质量随时间成长：黑洞会越吃越重，吸力也按 mass / 起始质量 放大
    for (int i = 0; i < count_; ++i) {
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

    for (int i = 0; i < count_; ++i) {
        Fighter& fighter = fighters_[i];
        if (fighter.alive) {
            const float ratio = fighter.maxHp > 0.0f ? fighter.hp / fighter.maxHp : 0.0f;
            // 技能只认「最近的对手」：把一个目标当敌人用，N 个球时也是这套逻辑
            const int foe = opponentOf(i);
            if (foe >= 0) {
                skills_[i].update(dt, ratio, *bodies[i], *bodies[foe], rngRef(), events_);
            }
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
    for (int i = 0; i < count_; ++i) {
        Body& self = *bodies[i];
        const int foeIndex = opponentOf(i);
        if (foeIndex < 0) {
            continue;
        }
        Body& enemy = *bodies[foeIndex];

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
                    applyDamage(fighters_[foeIndex].bodyId, dps * dt, true);
                }
            }
        }

        float blastRadius = 0.0f;
        float blastDamage = 0.0f;
        if (skills_[i].consumeBlast(blastRadius, blastDamage)) {
            // 爆炸是 AoE：范围内每个对手都吃一次，不是只打最近的那个
            for (int j = 0; j < count_; ++j) {
                if (j == i || fighters_[j].team == fighters_[i].team) {
                    continue;
                }
                if (!fighters_[j].alive) {
                    continue;
                }
                if (lengthOf(bodies[j]->pos - self.pos) > blastRadius) {
                    continue;
                }
                applyDamage(fighters_[j].bodyId, blastDamage, true);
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
    for (int i = 0; i < count_; ++i) {
        const int foeIndex = opponentOf(i);
        if (foeIndex < 0) {
            continue;
        }
        Fighter& me = fighters_[i];
        Fighter& foe = fighters_[foeIndex];
        if (!me.alive || !foe.alive || me.gravity.range <= 0.0f || skills_[i].suppressesPassive()) {
            continue;
        }

        Body& self = *bodies[i];
        Body& enemy = *bodies[foeIndex];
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
            teleportRandom(foeIndex, self.pos, me.gravity.teleportMinDist);
            Event event;
            event.type = EventType::SkillExpire;
            event.a = me.bodyId;
            event.pos = victimPos;
            event.value = 44.0f;
            events_.publish(event);
        }
    }

    // 贯穿是「被动」：速度够快才生效。原地蓄力时速度是 0，照常被弹开、照常被打断。
    for (int i = 0; i < count_; ++i) {
        const Fighter& fighter = fighters_[i];
        const bool phase = fighter.alive && fighter.pierce.push > 0.0f &&
                           lengthOf(bodies[i]->vel) >= fighter.pierce.minSpeed;
        bodies[i]->phasePush = phase ? fighter.pierce.push : 0.0f;
    }

    // 反弹糖：只在墙反弹里生效，所以每步把「还剩多少加成」写进 Body（World 读它）。
    for (int i = 0; i < count_; ++i) {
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
    // 场地缩到装不下最大的两个球：直接结算，HP 高者胜。到此为止不会再跑物理，
    // 所以不会出现「两个球被挤在同一条线上反复弹」的退化状态。
    const Rect field = arena_.bounds();
    float biggestRadius = 0.0f;
    float secondRadius = 0.0f;
    for (int i = 0; i < count_; ++i) {
        const float radius = bodies[i]->radius;
        if (radius > biggestRadius) {
            secondRadius = biggestRadius;
            biggestRadius = radius;
        } else if (radius > secondRadius) {
            secondRadius = radius;
        }
    }
    const float need = biggestRadius + secondRadius;
    if (field.w < need || field.h < need) {
        finishByHp();
        return;
    }

    // 地图随机事件：位置抽样和阶段推进都在 HazardSystem 里，效果在这里统一结算。
    // 伤害照样走 applyDamage()（环境伤害，不计连击），传送只改 Body.pos，拾取走修饰器。
    HazardTarget hazardTargets[kMaxFighters];
    for (int i = 0; i < count_; ++i) {
        hazardTargets[i].pos = bodies[i]->pos;
        hazardTargets[i].radius = bodies[i]->radius;
        hazardTargets[i].alive = fighters_[i].alive;
    }
    hazards_.update(dt, elapsed_, arena_, hazardTargets, count_);
    for (const HazardEffect& effect : hazards_.effects()) {
        if (effect.target < 0 || effect.target >= count_) {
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

    // ---- 陨火天降：施放那一步把一整轮火球排进场，之后每步推进（ADR-034）----
    // 落点在施放瞬间抽定，之后不追人；砸中对手走技能伤害，砸中自己只回血、不扣血。
    for (int i = 0; i < count_; ++i) {
        const SkillDef* castDef = nullptr;
        if (skills_[i].consumeMeteorCast(castDef) && castDef != nullptr) {
            meteors_.cast(i, castDef->meteor, arena_.bounds(), rngRef());
            log::info("meteor cast: " + castDef->id + " x" +
                      std::to_string(castDef->meteor.count));
        }
    }
    meteors_.update(dt);
    for (const MeteorRock& rock : meteors_.landed()) {
        const int owner = rock.owner;

        // 砸中对手：大量伤害（算技能伤害，冻住时照样翻倍）。落点范围内每个对手都吃
        for (int j = 0; j < count_; ++j) {
            if (j == owner || fighters_[j].team == fighters_[owner].team) {
                continue;
            }
            if (!fighters_[j].alive) {
                continue;
            }
            if (lengthOf(bodies[j]->pos - rock.pos) > rock.radius + bodies[j]->radius) {
                continue;
            }
            applyDamage(fighters_[j].bodyId, rock.damage, true, DamageSource::Skill);
        }

        // 砸中自己：回血（不扣血、不封顶；运气好一轮吃三四颗就是一大截）
        Fighter& self = fighters_[owner];
        if (self.alive && rock.selfHeal > 0.0f &&
            lengthOf(bodies[owner]->pos - rock.pos) <= rock.radius + bodies[owner]->radius) {
            self.hp = std::min(self.maxHp, self.hp + rock.selfHeal);
        }

        Event event;
        event.type = EventType::SkillImpact;
        event.a = self.bodyId;
        event.pos = rock.pos;
        event.value = rock.radius;
        events_.publish(event);
    }

    // ---- 地面痕迹（冰面）：铺块、踩上去的加速/减速、冰冻累积（ADR-031）----
    // 主动铺痕技能刚放出来的那一步，在脚下补一块大痕迹；被动的小痕迹由 TrailField 按距离铺。
    for (int i = 0; i < count_; ++i) {
        const SkillDef* castDef = nullptr;
        if (skills_[i].consumeTrailCast(castDef) && castDef != nullptr) {
            trails_.castPatch(i, bodies[i]->pos, elapsed_, castDef);
        }
    }

    trails_.update(dt, elapsed_, bodies, count_);

    for (int i = 0; i < count_; ++i) {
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

    // ---- 环绕小球（熔火环，ADR-034）：绕着自己转；碰到对手造成伤害 + 推开，然后消失、几秒后补回 ----
    // 小球只做判定，不进物理：不挡路、不产生撞击伤害，位置完全由「自己的身体中心 + 角度」决定。
    for (int i = 0; i < count_; ++i) {
        Fighter& me = fighters_[i];
        if (!me.alive || !me.orbitEnabled || me.orbCap <= 0) {
            continue;
        }
        Body& self = *bodies[i];

        me.orbitAngle += me.orbit.spinDeg * dt;
        while (me.orbitAngle >= 360.0f) {
            me.orbitAngle -= 360.0f;
        }
        while (me.orbitAngle < 0.0f) {
            me.orbitAngle += 360.0f;
        }

        // 槽位随对局时间变多：4 → 8
        const float growth = me.orbit.growthSeconds > 0.01f
                                 ? clampf(elapsed_ / me.orbit.growthSeconds, 0.0f, 1.0f)
                                 : 1.0f;
        const float grown = static_cast<float>(me.orbit.count) +
                            (static_cast<float>(me.orbit.countMax) -
                             static_cast<float>(me.orbit.count)) *
                                growth;
        me.orbCap = std::max(1, std::min(kMaxOrbitSlots, static_cast<int>(grown + 0.5f)));

        // 补位：撞掉的槽位到点自动点亮
        for (int slot = 0; slot < kMaxOrbitSlots; ++slot) {
            if (!me.orbSpent[slot]) {
                continue;
            }
            me.orbRespawn[slot] -= dt;
            if (me.orbRespawn[slot] <= 0.0f) {
                me.orbSpent[slot] = false;
                me.orbRespawn[slot] = 0.0f;
            }
        }

        for (int slot = 0; slot < me.orbCap; ++slot) {
            if (me.orbSpent[slot]) {
                continue;
            }
            const float angle = degToRad(me.orbitAngle + 360.0f * static_cast<float>(slot) /
                                                           static_cast<float>(me.orbCap));
            const Vec2 orbPos = self.pos + fromAngle(angle) * me.orbit.radius;

            // 这一颗小球撞到谁了：取第一个命中的对手（撞一次就消耗掉）
            int hitIndex = -1;
            for (int j = 0; j < count_; ++j) {
                if (j == i || fighters_[j].team == me.team || !fighters_[j].alive) {
                    continue;
                }
                if (lengthOf(bodies[j]->pos - orbPos) > me.orbit.orbRadius + bodies[j]->radius) {
                    continue;
                }
                hitIndex = j;
                break;
            }
            if (hitIndex < 0) {
                continue;
            }
            Body& foe = *bodies[hitIndex];

            applyDamage(fighters_[hitIndex].bodyId, me.orbit.damage, true, DamageSource::Skill);
            Vec2 away = normalized(foe.pos - orbPos);
            if (lengthSq(away) < 0.5f) {
                away = normalized(foe.pos - self.pos);
            }
            if (lengthSq(away) < 0.5f) {
                away = fromAngle(angle);
            }
            foe.vel += away * me.orbit.push;

            me.orbSpent[slot] = true;
            me.orbRespawn[slot] = std::max(0.0f, me.orbit.respawn);

            Event event;
            event.type = EventType::SkillImpact;
            event.a = me.bodyId;
            event.pos = orbPos;
            event.value = me.orbit.orbRadius;
            events_.publish(event);
            log::info("orb hit: fighter " + std::to_string(i) + " slot " +
                      std::to_string(slot) + " at " +
                      std::to_string(static_cast<int>(elapsed_)) + "s");
        }
    }

    // ---- 超速自爆（冰爆）：速度越过阈值就炸一次，回到 resetSpeed 并自扣血（ADR-032）----
    for (int i = 0; i < count_; ++i) {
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

        // 对周围对手造成一次伤害并推开（这一下算技能伤害）：AoE，范围内每个对手都吃
        for (int j = 0; j < count_; ++j) {
            if (j == i || fighters_[j].team == fighter.team || !fighters_[j].alive) {
                continue;
            }
            Body& foe = *bodies[j];
            const float dist = lengthOf(foe.pos - body.pos);
            if (dist > fighter.burst.radius + foe.radius) {
                continue;
            }
            applyDamage(fighters_[j].bodyId, fighter.burst.damage, true, DamageSource::Skill);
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

        for (int i = 0; i < count_; ++i) {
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

            // 方向：沿当前速度；几乎停住时朝「远离最近的对手」的方向弹开
            Vec2 dir = normalized(body.vel);
            if (lengthSq(dir) < 0.5f) {
                const int foeIndex = opponentOf(i);
                if (foeIndex >= 0) {
                    dir = normalized(body.pos - bodies[foeIndex]->pos);
                }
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

    std::vector<FightStatus> status(static_cast<std::size_t>(count_));
    for (int i = 0; i < count_; ++i) {
        FightStatus& entry = status[static_cast<std::size_t>(i)];
        entry.id = fighters_[i].bodyId;
        entry.hp = fighters_[i].hp;
        entry.maxHp = fighters_[i].maxHp;
        entry.alive = fighters_[i].alive;
    }

    if (rule_) {
        const MatchResult result = rule_->evaluate(status, elapsed_);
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
    for (int i = 0; i < count_; ++i) {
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
    // 队友之间撞上不掉血（自由混战时每个球各一队，所以永远不等）
    if (fighters_[attackerIndex].team == fighters_[victimIndex].team) {
        return;
    }

    Fighter& victim = fighters_[victimIndex];
    if (!victim.alive) {
        return;
    }

    stall_.onHit();
    hitCount_ += 1;

    // 冲刺撞击：冲出去的那一方只让**这次撞到的那个**吃一次额外伤害（与碰撞伤害的倍率无关）
    for (int i = 0; i < 2; ++i) {
        const int actor = i == 0 ? attackerIndex : victimIndex;
        const int other = i == 0 ? victimIndex : attackerIndex;
        float ramScale = 0.0f;
        if (skills_[actor].consumeRam(ramScale)) {
            applyDamage(fighters_[other].bodyId, ramScale * event.value, true);
        }
    }

    // 贯穿伤害：物理层保证「刚撞上」那一步只发一次 Hit，所以一次穿过只刮一次
    for (int i = 0; i < 2; ++i) {
        const int actor = i == 0 ? attackerIndex : victimIndex;
        const int other = i == 0 ? victimIndex : attackerIndex;
        const Body* body = world_.body(fighters_[actor].bodyId);
        if (body == nullptr || body->phasePush <= 0.0f || fighters_[actor].pierce.damage <= 0.0f) {
            continue;
        }
        applyDamage(fighters_[other].bodyId, fighters_[actor].pierce.damage, true);
    }

    // 撞上就算打断蓄力：不看这一下掉了多少血（碰撞伤害可能被数据关成 0）
    skills_[attackerIndex].interruptCharge();
    skills_[victimIndex].interruptCharge();

    const float refSpeed = map_ != nullptr ? std::max(1.0f, map_->physics.refSpeed) : 400.0f;
    // 万向天引期间整对不吃撞击伤害（黑洞自己还有无敌兜底）
    bool ultRunning = false;
    for (int i = 0; i < count_; ++i) {
        if (skills_[i].omnipullActive()) {
            ultRunning = true;
            break;
        }
    }

    // 撞一次各自结算：系数按**挨撞的人**算 —— hitbox.contact 是「我这具身体挨撞有多疼」，
    // 0 表示撞它不疼（也打不出反伤），地图的 damageScale 是全局底数。
    for (int k = 0; k < 2; ++k) {
        const int i = k == 0 ? attackerIndex : victimIndex;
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
            rule_->onHit(fighter.bodyId, fighters_[k == 0 ? victimIndex : attackerIndex].bodyId,
                         damage);
        }
        applyDamage(fighter.bodyId, damage, true);
    }
}

void Match::applyDamage(int victimBodyId, float amount, bool countsForCombo, DamageSource source) {
    if (phase_ != MatchPhase::Fighting || amount <= 0.0f) {
        return;
    }

    for (int i = 0; i < count_; ++i) {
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

        const float hpBefore = fighter.hp;
        fighter.hp = std::max(0.0f, fighter.hp - remaining);

        // 唯一扣血点的出口事件：护盾吃掉的部分不算，只报真正从 HP 里减掉的值
        Event damageEvent;
        damageEvent.type = EventType::Damage;
        damageEvent.a = victimBodyId;
        damageEvent.value = hpBefore - fighter.hp;
        damageEvent.value2 = fighter.hp;
        events_.publish(damageEvent);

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
    if (victimIndex < 0 || victimIndex >= count_) {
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
    int bestIndex = -1;
    for (int i = 0; i < count_; ++i) {
        if (bestIndex < 0 || fighters_[i].hp > fighters_[bestIndex].hp) {
            bestIndex = i;
        }
    }
    // 平手（最高 HP 一样）就不给赢家，和 2 球时的老规矩一致
    if (bestIndex >= 0) {
        bool tie = false;
        for (int i = 0; i < count_; ++i) {
            if (i != bestIndex && fighters_[i].hp == fighters_[bestIndex].hp) {
                tie = true;
                break;
            }
        }
        if (!tie) {
            result.winnerId = fighters_[bestIndex].bodyId;
        }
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
int Match::fighterCount() const { return count_; }

int Match::opponentOf(int index) const {
    if (index < 0 || index >= count_) {
        return -1;
    }
    const Fighter& self = fighters_[index];
    const Body* selfBody = world_.body(self.bodyId);
    int best = -1;
    float bestDist = 0.0f;
    for (int i = 0; i < count_; ++i) {
        if (i == index) {
            continue;
        }
        const Fighter& other = fighters_[i];
        // 死了的不追，队友不算对手
        if (!other.alive || other.team == self.team) {
            continue;
        }
        const Body* otherBody = world_.body(other.bodyId);
        float dist = 1.0e30f;
        if (selfBody != nullptr && otherBody != nullptr) {
            dist = lengthOf(otherBody->pos - selfBody->pos);
        }
        if (best < 0 || dist < bestDist) {
            best = i;
            bestDist = dist;
        }
    }
    return best;
}

const Fighter& Match::fighter(int index) const {
    static const Fighter kEmpty{};
    if (index < 0 || index >= count_) {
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
    if (index < 0 || index >= count_) {
        return kEmpty;
    }
    return skills_[index];
}

const HazardSystem& Match::hazards() const { return hazards_; }
HazardSystem& Match::hazards() { return hazards_; }

const TrailField& Match::trails() const { return trails_; }

const MeteorField& Match::meteors() const { return meteors_; }

bool Match::escapeReady(int index) const {
    if (index < 0 || index >= count_) {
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
    if (index < 0 || index >= count_) {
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
    for (int i = 0; i < count_; ++i) {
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
    if (effect.target < 0 || effect.target >= count_) {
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
                const int foeIndex = opponentOf(effect.target);
                const Body* foe =
                    foeIndex >= 0 ? world_.body(fighters_[foeIndex].bodyId) : nullptr;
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
