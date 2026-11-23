#include "orbduel/match/Match.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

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

// 血管（ADR-042）：连接后把两球收拢到贴住的收拢速度（px/s）。
constexpr float kVesselReelSpeed = 900.0f;

// 血包的拾取半径（再叠加球的半径）。
constexpr float kPackPickRadius = 14.0f;

// 贯穿光束出手后，折线还留在画面上多久（秒）。纯表现：逻辑结算在出手那一步就做完了。
constexpr float kBeamFlashSeconds = 0.18f;

// ---- 环境伤害（接力的 sudden death / 全图毒物共用同一条曲线）----
// 每秒伤害：起点 2，每 10 秒 +2，封顶 20。两个模式只差开始时间。
constexpr float kSuddenDpsStart = 2.0f;
constexpr float kSuddenDpsStep = 2.0f;
constexpr float kSuddenDpsEvery = 10.0f;
constexpr float kSuddenDpsMax = 20.0f;
// 接力：每场多少秒还没死人就开始双方环境伤害（这个模式不缩圈，只当防拖死兜底）。
constexpr float kRelaySuddenDeathAt = 90.0f;
// 全图毒物：整局第 30 秒开始，全场一起掉血（不缩圈）。
constexpr float kPoisonSuddenDeathAt = 30.0f;

// elapsed 时刻的环境伤害（每秒）；没到 startAt 就是 0。
float suddenDpsAt(float elapsed, float startAt) {
    if (elapsed <= startAt) {
        return 0.0f;
    }
    const float steps = std::floor((elapsed - startAt) / kSuddenDpsEvery);
    return std::min(kSuddenDpsMax, kSuddenDpsStart + steps * kSuddenDpsStep);
}
// 一方死了到下一个上场之间停多久（秒）。
constexpr float kRelayEntryDelay = 1.0f;
// 新球入场无敌时间（秒）与击杀后回血比例。
constexpr float kRelayEntryGuard = 0.5f;
constexpr float kRelayHealRatio = 0.12f;
// 没上场的球停在这个点：Body 停用，不参与物理也不画。
const Vec2 kRelayParkPos{-10000.0f, -10000.0f};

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
        case ModifierOp::WallGain: return "wall_gain";
    }
    return "?";
}

// 点到线段的距离：光束命中判定用（宽 36 的矩形按「线段 + 半宽」判，别真去建多边形）。
float pointSegmentDist(Vec2 p, Vec2 a, Vec2 b) {
    const Vec2 ab = b - a;
    const float len2 = ab.x * ab.x + ab.y * ab.y;
    if (len2 < 1e-4f) {
        return lengthOf(p - a);
    }
    float t = ((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / len2;
    t = clampf(t, 0.0f, 1.0f);
    return lengthOf(p - (a + ab * t));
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

void Match::setRelayPlan(const std::vector<std::vector<int>>& rosters) {
    relay_.rosters = rosters;
    relay_.enabled = !rosters.empty();
    if (!relay_.enabled) {
        relay_.teamCount = 0;
        relay_.next.clear();
        relay_.onField.clear();
        relay_.remaining.clear();
        relay_.entryLeft.clear();
        relay_.round = 0;
        relay_.duelElapsed = 0.0f;
        relay_.suddenDps = 0.0f;
        relay_.duelLive = false;
    }
}

bool Match::relayEnabled() const { return relay_.enabled; }

int Match::relayRemaining(int team) const {
    if (!relay_.enabled || team < 0 || team >= relay_.teamCount) {
        return 0;
    }
    return relay_.remaining[static_cast<std::size_t>(team)];
}

int Match::relayOnField(int team) const {
    if (!relay_.enabled || team < 0 || team >= relay_.teamCount) {
        return -1;
    }
    return relay_.onField[static_cast<std::size_t>(team)];
}

int Match::relayNext(int team) const {
    if (!relay_.enabled || team < 0 || team >= relay_.teamCount) {
        return -1;
    }
    const std::vector<int>& roster = relay_.rosters[static_cast<std::size_t>(team)];
    const int position = relay_.next[static_cast<std::size_t>(team)];
    if (position < 0 || position >= static_cast<int>(roster.size())) {
        return -1;
    }
    return roster[static_cast<std::size_t>(position)];
}

bool Match::relayEliminated(int index) const {
    return relay_.enabled && index >= 0 && index < kMaxFighters && eliminated_[index];
}

int Match::relayRound() const { return relay_.enabled ? relay_.round : 0; }

float Match::relayEntryCountdown() const {
    float best = 0.0f;
    for (std::size_t team = 0; team < relay_.entryLeft.size(); ++team) {
        best = std::max(best, relay_.entryLeft[team]);
    }
    return best;
}

float Match::relayEntryCountdown(int team) const {
    if (!relay_.enabled || team < 0 || team >= relay_.teamCount) {
        return 0.0f;
    }
    return relay_.entryLeft[static_cast<std::size_t>(team)];
}

float Match::relayDuelSeconds() const {
    return relay_.enabled ? relay_.duelElapsed : 0.0f;
}

float Match::relaySuddenDps() const {
    return relay_.enabled ? relay_.suddenDps : 0.0f;
}

void Match::setPoisonEndgame(bool on) {
    poisonEndgame_ = on;
    poisonDps_ = 0.0f;
}

float Match::endgameDps() const {
    if (relay_.enabled) {
        return relay_.suddenDps;
    }
    return poisonDps_;
}

bool Match::relayOnFieldAlive(int team) const {
    const int index = relayOnField(team);
    return index >= 0 && index < count_ && fighters_[index].alive;
}

void Match::setup(const std::vector<const CharacterDef*>& defs,
                  const MapDef& map,
                  const ContentPack& pack,
                  Rng& rng,
                  const std::vector<int>& teams) {
    world_.clear();
    pack_ = &pack;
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

    // ---- 接力（车轮战）名单校验 ----
    // 只支持 2 队；每个球必须恰好出现在一队里，否则退回普通对局（宁可不开，不要半套）。
    if (relay_.enabled) {
        bool ok = relay_.rosters.size() == 2;
        std::vector<char> seen(static_cast<std::size_t>(count_), 0);
        for (const std::vector<int>& roster : relay_.rosters) {
            if (roster.empty()) {
                ok = false;
            }
            for (int index : roster) {
                if (index < 0 || index >= count_ ||
                    seen[static_cast<std::size_t>(index)] != 0) {
                    ok = false;
                    break;
                }
                seen[static_cast<std::size_t>(index)] = 1;
            }
        }
        for (int i = 0; i < count_; ++i) {
            if (seen[static_cast<std::size_t>(i)] == 0) {
                ok = false;
            }
        }
        if (!ok) {
            log::warn("接力名单无效（2 队、每个球恰好属于一队），退回普通对局");
            relay_.enabled = false;
            relay_.teamCount = 0;
        }
    }

    // 接力：每个球属于哪队、哪些先停在存档位（每队第一个入场的球才真正上场）。
    std::vector<int> relayTeamOf(static_cast<std::size_t>(count_), -1);
    std::vector<char> relayParked(static_cast<std::size_t>(count_), 0);
    if (relay_.enabled) {
        for (int team = 0; team < static_cast<int>(relay_.rosters.size()); ++team) {
            const std::vector<int>& roster = relay_.rosters[static_cast<std::size_t>(team)];
            for (int index : roster) {
                relayTeamOf[static_cast<std::size_t>(index)] = team;
                relayParked[static_cast<std::size_t>(index)] = 1;
            }
            relayParked[static_cast<std::size_t>(roster[0])] = 0;
        }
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

    // 接力：只有每队第一个入场的球拿真出生点，其余先停到存档位（Body 停用，不开局就摆出来）。
    if (relay_.enabled) {
        for (int i = 0; i < count_; ++i) {
            spawnPos[static_cast<std::size_t>(i)] = kRelayParkPos;
        }
        const int firstA = relay_.rosters[0][0];
        const int firstB = relay_.rosters[1][0];
        spawnPos[static_cast<std::size_t>(firstA)] =
            pickEntryPos(defs[static_cast<std::size_t>(firstA)]->hitbox.radius, center);
        spawnPos[static_cast<std::size_t>(firstB)] =
            pickEntryPos(defs[static_cast<std::size_t>(firstB)]->hitbox.radius,
                         spawnPos[static_cast<std::size_t>(firstA)]);
    }

    for (int i = 0; i < count_; ++i) {
        const CharacterDef& def = *defs[static_cast<std::size_t>(i)];
        const Vec2 pos = spawnPos[static_cast<std::size_t>(i)];
        const bool parked = relay_.enabled && relayParked[static_cast<std::size_t>(i)] != 0;

        // 一律朝场地中心出发：多球没有「左右」可言，往外飞就开局撞墙。
        // 再偏 ±kSpawnDirJitterDeg —— 原来的 ±4° 防僵局抖动已被它覆盖。
        Vec2 direction = normalized(center - pos);
        if (lengthSq(direction) < 0.5f) {
            direction = Vec2{1.0f, 0.0f};
        }
        direction = rotated(direction, degToRad(spawnRng.range(-kSpawnDirJitterDeg, kSpawnDirJitterDeg)));
        if (parked) {
            log::info("relay: #" + std::to_string(i) + " (" + def.id + ") parked");
        } else {
            log::info("spawn #" + std::to_string(i) + " pos=(" +
                      std::to_string(static_cast<int>(pos.x)) + "," +
                      std::to_string(static_cast<int>(pos.y)) + ") dir=" +
                      std::to_string(static_cast<int>(radToDeg(angleOf(direction)))) + "deg");
        }

        Body body;
        body.pos = pos;
        body.vel = direction * def.stats.startSpeed;
        body.radius = def.hitbox.radius;
        body.mass = def.stats.mass;
        body.restitution = def.stats.restitution;
        body.ghost = def.hitbox.ghost;
        // 测试靶开局就站住（ADR-043）：Still 模式整局钉在这里
        if (def.testTarget) {
            body.vel = Vec2{0.0f, 0.0f};
        }
        if (parked) {
            body.pos = kRelayParkPos;
            body.vel = Vec2{0.0f, 0.0f};
            body.active = false;
        }

        const int bodyId = world_.addBody(body);

        Fighter& fighter = fighters_[i];
        fighter = Fighter{};
        fighter.bodyId = bodyId;
        fighter.team = relay_.enabled
                           ? relayTeamOf[static_cast<std::size_t>(i)]
                           : (i < static_cast<int>(teams.size())
                                  ? teams[static_cast<std::size_t>(i)]
                                  : i);
        fighter.def = &def;
        fighter.hp = def.stats.maxHp;
        fighter.maxHp = def.stats.maxHp;
        fighter.speedCap = def.stats.speedCap;
        fighter.alive = !parked;
        fighter.baseRadius = def.hitbox.radius;
        fighter.testTarget = def.testTarget;
        fighter.homePos = pos;
        fighter.stepHpStart = fighter.hp;

        bindSkills(i, def, pack, true);
    }

    // 接力状态初始化：每队第 0 个已经在场上，剩下的等轮换。
    if (relay_.enabled) {
        relay_.teamCount = static_cast<int>(relay_.rosters.size());
        relay_.next.assign(static_cast<std::size_t>(relay_.teamCount), 1);
        relay_.onField.assign(static_cast<std::size_t>(relay_.teamCount), -1);
        relay_.remaining.assign(static_cast<std::size_t>(relay_.teamCount), 0);
        relay_.entryLeft.assign(static_cast<std::size_t>(relay_.teamCount), 0.0f);
        for (int team = 0; team < relay_.teamCount; ++team) {
            relay_.remaining[static_cast<std::size_t>(team)] =
                static_cast<int>(relay_.rosters[static_cast<std::size_t>(team)].size());
            relay_.onField[static_cast<std::size_t>(team)] =
                relay_.rosters[static_cast<std::size_t>(team)][0];
        }
        relay_.round = 1;
        relay_.duelElapsed = 0.0f;
        relay_.suddenDps = 0.0f;
        relay_.duelLive = true;
        for (int i = 0; i < kMaxFighters; ++i) {
            eliminated_[i] = false;
            entryGuard_[i] = 0.0f;
        }
        log::info("relay: " + std::to_string(relay_.teamCount) + " teams, " +
                  std::to_string(count_) + " orbs (no shrink)");
    }

    elapsed_ = 0.0f;
    hitCount_ = 0;
    phase_ = MatchPhase::Idle;
    result_ = MatchResult{};
    fields_.clear();
    pillars_.clear();
    patches_.clear();
    if (rule_) {
        rule_->reset();
    }
}

void Match::bindSkills(int index, const CharacterDef& def, const ContentPack& pack,
                       bool attachTrails) {
    Fighter& fighter = fighters_[index];
    const int bodyId = fighter.bodyId;

    std::vector<const SkillDef*> skillDefs;
    for (const std::string& skillId : def.skills) {
        const SkillDef* skill = pack.findSkill(skillId);
        if (skill != nullptr) {
            skillDefs.push_back(skill);
        } else {
            log::warn("角色 '" + def.id + "' 引用了不存在的技能: " + skillId);
        }
    }
    skills_[index].attach(bodyId, skillDefs);

    // 铺痕技能（冰面这类）：主被动都先挂上，主动的块由 cast 时补
    for (const SkillDef* skill : skillDefs) {
        if (skill == nullptr) {
            continue;
        }
        if (skill->trail.enabled) {
                if (attachTrails) {
                    trails_.attachSource(index, skill);
                }
            // 被动写的 trail 优先给同角色的光束当余辉规格（ADR-046）：
            // 主动只管「几何」，被动只管「残留」。主动自己写了 trail 照样能用（老数据）。
            if (skill->trigger.kind == TriggerKind::Passive && fighter.beamTrailSkill == nullptr) {
                fighter.beamTrailSkill = skill;
            }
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
            fighter.launchTimer = skill->orbit.launchInterval;
            for (int slot = 0; slot < kMaxOrbitSlots; ++slot) {
                fighter.orbSpent[slot] = false;
                fighter.orbRespawn[slot] = 0.0f;
            }
        }
        // 钩锁：开局读一次参数；记下技能定义 —— 打空时要按比例缩短它的冷却
        if (skill->hook.enabled && !fighter.hookEnabled) {
            fighter.hook = skill->hook;
            fighter.hookEnabled = true;
            fighter.hookSkill = skill;
        }
        // 血管：开局读一次参数；记下技能定义 —— 打空时要按比例缩短它的冷却
        if (skill->vessel.enabled && !fighter.vesselEnabled) {
            fighter.vessel = skill->vessel;
            fighter.vesselEnabled = true;
            fighter.vesselSkill = skill;
        }
        // 血包（血债）：开局读一次参数，血管吸完时按它掉包
        if (skill->pack.enabled && !fighter.packEnabled) {
            fighter.pack = skill->pack;
            fighter.packEnabled = true;
        }
        // 腐蚀光环（被动）：开局读一次参数
        if (skill->aura.enabled && !fighter.auraEnabled) {
            fighter.aura = skill->aura;
            fighter.auraEnabled = true;
        }
        // 落雷：开局读一次参数。被动款第一发从 interval 之后开始；主动款只等冷却，
        // 预警由 castActiveBlock() 点着（ADR-045：审判把落雷改成主动）。
        if (skill->strike.enabled && !fighter.strikeEnabled) {
            fighter.strike = skill->strike;
            fighter.strikeEnabled = true;
            fighter.strikeSelfTimed = skill->trigger.kind != TriggerKind::Cooldown;
            fighter.strikeTimer =
                fighter.strikeSelfTimed ? skill->strike.interval : 0.0f;
            fighter.strikeWarnLeft = 0.0f;
        }
        // 定罪（被动款）：开局读一次参数，之后每步重挑最近的 targets 个对手
        if (skill->mark.enabled && skill->trigger.kind == TriggerKind::Passive &&
            !fighter.markEnabled) {
            fighter.markDef = skill->mark;
            fighter.markEnabled = true;
        }
        // 回旋镖：记下定义（接回来要按比例缩冷却）与参数
        if (skill->boomerang.enabled && fighter.boomerangSkill == nullptr) {
            fighter.boomerangSkill = skill;
            fighter.boomerangSpec = skill->boomerang;
        }
        // 状态层（ADR-047）：光环主人身上读一次参数，有效层数上限也在这里定。
        // 没写 status 时退回老行为：上限就是 aura.stackMax，没有 DoT / 增殖 / 溢出。
        if (skill->status.enabled && !fighter.statusEnabled) {
            fighter.status = skill->status;
            fighter.statusEnabled = true;
        }
        // 疫爆：门槛判定在 Match 做，先记下半径与每层伤害
        if (skill->detonate.enabled && !fighter.detonateEnabled) {
            fighter.detonateSpec = skill->detonate;
            fighter.detonateEnabled = true;
        }
        // 铺场（ADR-049）：定时钉刺
        if (skill->patch.enabled && !fighter.patchEnabled) {
            fighter.patch = skill->patch;
            fighter.patchEnabled = true;
            fighter.patchTimer = std::max(0.0f, skill->patch.interval);
        }
        // 形态（ADR-050）：距离驱动的贴身形态
        if (skill->stance.enabled && !fighter.stanceEnabled) {
            fighter.stance = skill->stance;
            fighter.stanceEnabled = true;
            fighter.stanceTick = 0.0f;
        }
        // 撞墙剥落（ADR-048）：记下带 hazardOnWall 的那个被动，撞墙事件里要用
        if (!skill->hazardOnWall.empty() && fighter.wallHazardSkill == nullptr) {
            fighter.wallHazardSkill = skill;
        }
    }

    // 毒层的有效上限：有 status 用它，没有就退回光环自己的 stackMax（老内容照旧）
    if (fighter.statusEnabled) {
        fighter.statusCap = std::max(1, fighter.status.stackMax);
    } else if (fighter.auraEnabled) {
        fighter.statusCap = std::max(1, fighter.aura.stackMax);
    } else {
        fighter.statusCap = 0;
    }

    // 被动技能在开局读一次：贯穿、引力井都靠这几个数，之后每步只看状态
    for (const SkillDef* skill : skillDefs) {
        if (skill == nullptr || skill->trigger.kind != TriggerKind::Passive) {
            continue;
        }
        for (const ModifierDef& modifier : skill->modifiers) {
            if (modifier.op == ModifierOp::WallGain) {
                // 撞墙增值：钳到 [-0.5, 0.5] —— 正数撞墙加速，负数撞墙掉速（巨像的硬壁）
                fighter.wallGain = clampf(modifier.value, -0.5f, 0.5f);
                continue;
            }
            if (modifier.op == ModifierOp::Lifesteal) {
                // 血债：常驻吸血，按窗口封顶（cap = 0 表示不封顶）
                fighter.lifestealPct = clampf(modifier.value, 0.0f, 1.0f);
                fighter.lifestealCap = clampf(modifier.cap, 0.0f, 1.0f);
                fighter.lifestealCapWindow = std::max(0.1f, modifier.capWindow);
                fighter.lifestealWindow = 0.0f;
                fighter.lifestealHealed = 0.0f;
                continue;
            }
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
        if (skill->chaos.enabled) {
            // 混沌碰撞：碰撞之后把自己的速度旋转 ±chaosDeg（ADR-044）
            fighter.chaosDeg = clampf(skill->chaos.jitterDeg, 0.0f, 45.0f);
            fighter.chaosWall = skill->chaos.affectWall && fighter.chaosDeg > 0.0f;
            fighter.chaosBall = skill->chaos.affectBall && fighter.chaosDeg > 0.0f;
        }
    }
}

void Match::start() {
    if (phase_ != MatchPhase::Fighting) {
        phase_ = MatchPhase::Fighting;
        elapsed_ = 0.0f;
    }
}

void Match::setDemoMode(bool on) { demoMode_ = on; }

bool Match::demoMode() const { return demoMode_; }

void Match::reset() {
    world_.clear();
    poisonDps_ = 0.0f;
    // 石柱是运行时障碍：重置时要逐条拆掉，不能 clearObstacles()（那会把地图障碍一起清了）
    for (const Pillar& pillar : pillars_) {
        arena_.removeObstacle(pillar.obstacleId);
    }
    fields_.clear();
    pillars_.clear();
    patches_.clear();
    for (SkillSystem& skills : skills_) {
        skills.reset();
    }
    stall_.reset();
    trails_.reset();
    meteors_.clear();
    plateShots_.clear();
    mines_.clear();
    missileZones_.clear();
    packs_.clear();
    pendingHits_.clear();
    pendingHeals_.clear();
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
    // 接力状态清空（名单本身保留，setup() 会重新排）。这里把 enabled 一起关掉：
    // 不清的话 reset() 之后若直接 update()，relayUpdate() 会去索引已经清空的数组。
    relay_.enabled = false;
    relay_.rosters.clear();
    relay_.next.clear();
    relay_.onField.clear();
    relay_.remaining.clear();
    relay_.entryLeft.clear();
    relay_.round = 0;
    relay_.duelElapsed = 0.0f;
    relay_.suddenDps = 0.0f;
    relay_.duelLive = false;
    for (int i = 0; i < kMaxFighters; ++i) {
        eliminated_[i] = false;
        entryGuard_[i] = 0.0f;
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

    // 接力入场无敌（0.5s）：只在这个模式里有值，普通对局全是 0。
    for (int i = 0; i < count_; ++i) {
        if (entryGuard_[i] > 0.0f) {
            entryGuard_[i] = std::max(0.0f, entryGuard_[i] - dt);
        }
    }

    // 光束折线的余亮时间（纯表现）：出手那一步刚写满，这里每步往下掉。
    for (Fighter& fighter : fighters_) {
        if (fighter.beamLeft > 0.0f) {
            fighter.beamLeft = std::max(0.0f, fighter.beamLeft - dt);
        }
    }

    Body* bodies[kMaxFighters] = {};
    for (int i = 0; i < count_; ++i) {
        bodies[i] = world_.body(fighters_[i].bodyId);
        if (bodies[i] == nullptr) {
            return;
        }
        // 测试靶 / 回血统计的每步基线（ADR-043）
        fighters_[i].stepHpStart = fighters_[i].hp;
        fighters_[i].stepDamage = 0.0f;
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
            // 眩晕期间不推进技能：既不能放，也不推进蓄力/冷却（被砸晕的人不该越被砸越准）
            const int foe = opponentOf(i);
            // 疫爆门槛（ADR-047）：范围内没有任何毒层就不放，冷却留在 0 等下一帧
            if (fighter.detonateEnabled) {
                bool ready = false;
                for (int j = 0; j < count_; ++j) {
                    if (j == i || fighters_[j].team == fighter.team || !fighters_[j].alive) {
                        continue;
                    }
                    if (fighters_[j].poisonStacks <= 0) {
                        continue;
                    }
                    if (lengthOf(bodies[j]->pos - bodies[i]->pos) >
                        fighter.detonateSpec.radius + bodies[j]->radius) {
                        continue;
                    }
                    ready = true;
                    break;
                }
                skills_[i].setDetonateReady(ready);
            }
            if (foe >= 0 && fighter.stunLeft <= 0.0f) {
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

    // 主动块（虹吸 / 崩地 / 光束 / 布雷 / 回旋镖 / 疫爆 / 定罪）：技能系统只负责「放出去」，
    // 世界效果在这里统一结算 —— 和 trail / meteor / hook 同一套分工。
    for (int i = 0; i < count_; ++i) {
        if (!fighters_[i].alive) {
            continue;
        }
        const SkillDef* castDef = nullptr;
        Vec2 castDir{1.0f, 0.0f};
        if (skills_[i].consumeCast(castDef, castDir) && castDef != nullptr) {
            castActiveBlock(i, *castDef, castDir, bodies);
        }
        const ModifierDef* shieldMod = nullptr;
        if (skills_[i].consumeShieldCast(shieldMod) && shieldMod != nullptr) {
            Fighter& fighter = fighters_[i];
            fighter.shield += std::max(0.0f, shieldMod->value);
            fighter.shieldLeft = std::max(0.0f, shieldMod->duration);
        }
    }

    // 状态计时：护膜（护盾到点消失）、血债窗口、定罪标记
    for (int i = 0; i < count_; ++i) {
        Fighter& fighter = fighters_[i];
        if (fighter.shieldLeft > 0.0f) {
            fighter.shieldLeft = std::max(0.0f, fighter.shieldLeft - dt);
            if (fighter.shieldLeft <= 0.0f) {
                fighter.shield = 0.0f;
            }
        }
        if (fighter.lifestealWindow > 0.0f) {
            fighter.lifestealWindow = std::max(0.0f, fighter.lifestealWindow - dt);
            if (fighter.lifestealWindow <= 0.0f) {
                fighter.lifestealHealed = 0.0f;
            }
        }
    }

    // 定罪（ADR-045）：被动款在这里重挑目标、限时款在这里倒计时，最后把减速写进 Body
    updateMarks(dt, bodies);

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
                    applyDamage(fighters_[foeIndex].bodyId, dps * dt, true,
                                DamageSource::Skill, fighters_[i].bodyId);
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
        // 撞墙增值是常驻被动：活着就写进 Body，死了清零（不给尸体加速）
        bodies[i]->wallGain = fighter.alive ? fighter.wallGain : 0.0f;
        // 角色速度上限：活着才生效；0 = 不限
        bodies[i]->speedCap = fighter.alive ? fighter.speedCap : 0.0f;
    }

    // 接力（车轮战）：不缩圈。这个模式的节奏靠「打死才算」+ 90s 后的环境伤害兜底，
    // 场地尺寸开局定死（ADR：缩圈会让每场一开始就处在压缩场地里，还会误触发 finishByHp）。
    // 菜单背景演示也不缩圈：缩到 0 就结算了，背景会突然停住。
    // 全图毒物：同样不缩圈，改由 30s 起的环境伤害收尾（和接力同一套曲线）。
    if (!relay_.enabled && !demoMode_) {
        if (poisonEndgame_) {
            poisonUpdate(dt);
        } else {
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
        }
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
        // 一次性事件（ADR-059）：没有受害者，生成 / 施放这一步就交给对应的系统。
        if (effect.kind == HazardKind::Block) {
            spawnHazardBlock(effect.defIndex, effect.to);
            continue;
        }
        if (effect.kind == HazardKind::Meteor) {
            castHazardMeteor(effect.defIndex);
            continue;
        }
        if (effect.kind == HazardKind::Swap) {
            swapFighterPositions();
            continue;
        }
        if (effect.target < 0 || effect.target >= count_) {
            continue;
        }
        // 测试靶（ADR-043）：随机事件对它完全无效（不挨打、不传送、不弹射、不拾取、不减速）
        if (fighters_[effect.target].testTarget) {
            continue;
        }
        if (effect.kind == HazardKind::ZoneDamage) {
            // 炮击区：一次性伤害 + 击退。速度增量不在这里限幅，
            // 下一步物理会统一按 physics.maxSpeed 收住。
            applyDamage(fighters_[effect.target].bodyId, effect.amount, false,
                        DamageSource::Environment);
            // 炮击也能把可破坏掩体炸掉（ADR-059）：半径内的中立柱按 damage 掉血。
            const std::vector<HazardDef>& defs = hazards_.defs();
            if (effect.defIndex >= 0 && effect.defIndex < static_cast<int>(defs.size())) {
                const HazardDef& shot = defs[static_cast<std::size_t>(effect.defIndex)];
                damageBlocksAt(effect.to, shot.radius, shot.value);
            }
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

        // 无主火球（随机事件的陨石雨，ADR-059）：owner < 0，没有队友 / 自伤豁免，
        // 砸到谁算谁。这里必须先分流，否则 fighters_[owner] 会越界读栈。
        if (owner < 0 || owner >= count_) {
            for (int j = 0; j < count_; ++j) {
                if (!fighters_[j].alive) {
                    continue;
                }
                if (lengthOf(bodies[j]->pos - rock.pos) > rock.radius + bodies[j]->radius) {
                    continue;
                }
                applyDamage(fighters_[j].bodyId, rock.damage, false,
                            DamageSource::Environment);
            }
            damageBlocksAt(rock.pos, rock.radius, rock.damage);
            Event event;
            event.type = EventType::SkillImpact;
            event.a = -1;
            event.pos = rock.pos;
            event.value = rock.radius;
            events_.publish(event);
            continue;
        }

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
            applyDamage(fighters_[j].bodyId, rock.damage, true, DamageSource::Skill,
                        fighters_[owner].bodyId);
        }

        // 砸中自己：回血（不扣血、不封顶；运气好一轮吃三四颗就是一大截）
        Fighter& self = fighters_[owner];
        const bool selfInside =
            lengthOf(bodies[owner]->pos - rock.pos) <= rock.radius + bodies[owner]->radius;
        if (self.alive && rock.selfHeal > 0.0f && selfInside) {
            self.hp = std::min(self.maxHp, self.hp + rock.selfHeal);
        }
        // 砸中自己还掉血（导弹弹幕，ADR-044）：算环境伤害 —— 不计连击、不吃冰冻倍率、
        // 也不给吸血供血（自伤拿去回血就成永动机了）。延迟到步末，和别的伤害同帧结算。
        if (self.alive && rock.selfDamage > 0.0f && selfInside) {
            deferDamage(self.bodyId, rock.selfDamage, false, DamageSource::Environment);
            log::info("missile self hit: fighter " + std::to_string(owner) + " dmg=" +
                      std::to_string(static_cast<int>(rock.selfDamage)));
        }

        // 火球也能把可破坏掩体砸碎（ADR-059）：不然掩体在天上掉火的时候是白给的。
        damageBlocksAt(rock.pos, rock.radius, rock.damage);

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

        // 补位：撞掉的槽位到点自动点亮；没撞掉的槽位也可能在接触冷却里
        for (int slot = 0; slot < kMaxOrbitSlots; ++slot) {
            if (me.orbSpent[slot]) {
                me.orbRespawn[slot] -= dt;
                if (me.orbRespawn[slot] <= 0.0f) {
                    me.orbSpent[slot] = false;
                    me.orbRespawn[slot] = 0.0f;
                }
                continue;
            }
            if (me.orbRespawn[slot] > 0.0f) {
                me.orbRespawn[slot] = std::max(0.0f, me.orbRespawn[slot] - dt);
            }
        }

        for (int slot = 0; slot < me.orbCap; ++slot) {
            if (me.orbSpent[slot] || me.orbRespawn[slot] > 0.0f) {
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

            applyDamage(fighters_[hitIndex].bodyId, me.orbit.damage, true, DamageSource::Skill,
                        me.bodyId);
            Vec2 away = normalized(foe.pos - orbPos);
            if (lengthSq(away) < 0.5f) {
                away = normalized(foe.pos - self.pos);
            }
            if (lengthSq(away) < 0.5f) {
                away = fromAngle(angle);
            }
            foe.vel += away * me.orbit.push;

            if (me.orbit.contactCooldown > 0.0f) {
                // 装甲板钉在身上：撞一下只是进冷却，不会消失（齐射时才真正射出去）
                me.orbSpent[slot] = false;
                me.orbRespawn[slot] = me.orbit.contactCooldown;
            } else {
                me.orbSpent[slot] = true;
                me.orbRespawn[slot] = std::max(0.0f, me.orbit.respawn);
            }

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

    // ---- 装甲板齐射（堡垒）：到点把亮着的板沿各自朝向射出去（ADR-039）----
    updatePlates(dt, bodies);

    // ---- 钩锁（堡垒）：甩出钩头 → 咬住 → 把对手拽向自己 → 撞上那一帧眩晕 + 伤害（ADR-038）----
    updateHooks(dt, bodies);

    // ---- 血管（血蛭）：甩出血管头 → 咬住 → 两球硬连在一起边连边吸 → 吸完掉血包（ADR-042）----
    updateVessels(dt, bodies);
    // ---- 血包：推进寿命 + 判拾取（同队可捡，生成者自己锁 2 秒）----
    updatePacks(dt, bodies);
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
            applyDamage(fighters_[j].bodyId, fighter.burst.damage, true, DamageSource::Skill,
                        fighter.bodyId);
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

    // ---- 新原语（ADR-040）：崩地的体型回弹 / 地雷 / 回旋镖 / 腐蚀光环 / 落雷 ----
    updateGrow(dt, bodies);
    updateMines(dt, bodies);
    updateMissileZones(dt, bodies);
    for (int i = 0; i < count_; ++i) {
        updateBoomerang(i, dt, bodies);
        updateStrike(i, dt, bodies);
    }
    updateAura(dt, bodies);
    // 四个新原语（ADR-047~050）：状态层的 DoT/增殖在 updateAura 里；
    // 危险物、铺场、形态各自一步。
    updateFields(dt, bodies);
    updatePillars(dt, bodies);
    updatePatches(dt, bodies);
    updateStance(dt, bodies);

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
            if (!fighter.alive || fighter.testTarget) {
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

    // ---- 眩晕：钩锁撞中之后。放在最后一步做，前面所有加力的逻辑（吸力、小球击退、
    //      泥沼、弹射板）都先算完，这里再把速度和外力清零，被晕的人这一步就不会被推走 ----
    updateStun(dt, bodies);

    // 本步攒下的伤害在这里统一结算：双方都基于步初状态，同一步互相打死就是平局。
    flushDeferred();
    // 吸血回血放在伤害全部落地之后：先挨打的人才有血可回。
    flushHeals();

    // 测试靶（ADR-043）：所有力都加完之后再定它的运动，物理那一步就不会把它推走
    updateTestDummies(dt, bodies);
    // 回血统计：步末 HP − 步初 HP + 这一步吃到的伤害 = 这步净回的血
    for (int i = 0; i < count_; ++i) {
        Fighter& fighter = fighters_[i];
        const float healed = fighter.hp - fighter.stepHpStart + fighter.stepDamage;
        if (healed > 0.0f) {
            fighter.healedTotal += healed;
        }
    }

    // 接力不走 HpRule：它只看「场上还活着几个」，会把「场上只剩一个、但替补还在等入场」
    // 误判成整局结束。接力的胜负由 relayUpdate() 按「名单是否耗尽」判。
    if (relay_.enabled) {
        relayUpdate(dt);
        return;
    }

    std::vector<FightStatus> status(static_cast<std::size_t>(count_));
    for (int i = 0; i < count_; ++i) {
        FightStatus& entry = status[static_cast<std::size_t>(i)];
        entry.id = fighters_[i].bodyId;
        entry.hp = fighters_[i].hp;
        entry.maxHp = fighters_[i].maxHp;
        entry.alive = fighters_[i].alive;
        entry.team = fighters_[i].team;
    }

    if (rule_) {
        const MatchResult result = rule_->evaluate(status, elapsed_);
        if (result.finished) {
            result_ = result;
            phase_ = MatchPhase::Finished;
            logTestSummary();

            Event event;
            event.type = EventType::RoundEnd;
            event.a = result.winnerId;
            event.value = elapsed_;
            events_.publish(event);
        }
    }
}

void Match::updateHooks(float dt, Body* bodies[]) {
    for (int i = 0; i < count_; ++i) {
        Fighter& me = fighters_[i];
        if (!me.alive) {
            me.hookFlying = false;
            me.hookTethered = false;
            me.hookTarget = -1;
            continue;
        }

        // 1) 冷却到点：SkillSystem 把钩锁定义挂起来；这里从自己身上甩出钩头。
        //    瞄准 = 对手当前位置 + 速度 × 0.12 的提前量；之后直线飞，不追踪（打空是正常结果）。
        const SkillDef* castDef = nullptr;
        if (me.hookEnabled && skills_[i].consumeHookCast(castDef) && castDef != nullptr) {
            const int foe = opponentOf(i);
            if (foe >= 0) {
                Body& self = *bodies[i];
                const Body& enemy = *bodies[foe];
                Vec2 aim = enemy.pos + enemy.vel * 0.12f - self.pos;
                if (lengthSq(aim) < 1.0f) {
                    aim = enemy.pos - self.pos;
                }
                const Vec2 dir = normalized(aim);
                me.hookPos = self.pos;
                me.hookVel = dir * me.hook.speed;
                me.hookFlightLeft = me.hook.range / std::max(1.0f, me.hook.speed);
                me.hookFlying = true;
                me.hookTethered = false;
                me.hookTarget = -1;
                log::info("hook cast: fighter " + std::to_string(i));
            }
        }

        // 2) 飞行：每步挪一段；碰到活着的对手就咬住。到点还没碰到 = 打空，冷却减半。
        if (me.hookFlying) {
            me.hookPos += me.hookVel * dt;
            me.hookFlightLeft -= dt;

            int hit = -1;
            for (int j = 0; j < count_; ++j) {
                if (j == i || fighters_[j].team == me.team || !fighters_[j].alive) {
                    continue;
                }
                if (lengthOf(bodies[j]->pos - me.hookPos) <= me.hook.radius + bodies[j]->radius) {
                    hit = j;
                    break;
                }
            }

            if (hit >= 0) {
                me.hookFlying = false;
                me.hookTethered = true;
                me.hookTarget = hit;
                me.hookTetherLeft = me.hook.pullSeconds;

                Event event;
                event.type = EventType::SkillImpact;
                event.a = me.bodyId;
                event.pos = me.hookPos;
                event.value = me.hook.radius;
                events_.publish(event);
                log::info("hook tether: fighter " + std::to_string(i) + " -> " +
                          std::to_string(hit));
            } else if (me.hookFlightLeft <= 0.0f) {
                me.hookFlying = false;
                // 空钩只付一半代价：否则一次打空就是 8 秒白板
                skills_[i].scaleCooldown(me.hookSkill, 0.5f);
                log::info("hook miss: fighter " + std::to_string(i));
            }
        }

        // 3) 拽：给对手一个恒定加速度（不按质量缩放，重球也拽得动）；拖太久或拖太远就断。
        if (me.hookTethered) {
            const int target = me.hookTarget;
            if (target < 0 || target >= count_ || !fighters_[target].alive) {
                me.hookTethered = false;
                me.hookTarget = -1;
                continue;
            }

            Fighter& foe = fighters_[target];
            Body& foeBody = *bodies[target];
            const Vec2 delta = bodies[i]->pos - foeBody.pos;
            const float dist = lengthOf(delta);
            me.hookTetherLeft -= dt;

            if (dist > me.hook.pullMaxDist || me.hookTetherLeft <= 0.0f) {
                me.hookTethered = false;
                me.hookTarget = -1;
                continue;
            }
            if (dist > 1e-3f) {
                foeBody.force += delta * (me.hook.pullAccel / dist);
            }

            // 撞到自己身上那一帧：伤害 + 眩晕，链子立刻松开（一次钩锁只打一下）
            if (dist <= bodies[i]->radius + foeBody.radius + 8.0f) {
                const float landed = static_cast<float>(me.hookLanded);
                const float damage = std::min(me.hook.damageMax, me.hook.damage + me.hook.damageStep * landed);
                const float stun = std::min(me.hook.stunMax, me.hook.stunSeconds + me.hook.stunStep * landed);
                me.hookLanded += 1;
                me.hookTethered = false;
                me.hookTarget = -1;

                // 撞一下就算「有接触」：清掉静默计时的吸力
                stall_.onHit();
                applyDamage(foe.bodyId, damage, true, DamageSource::Skill, me.bodyId);
                if (foe.alive) {
                    foe.stunLeft = std::max(foe.stunLeft, stun);
                    // 被拽住的人不该靠「低速脱困」白跑：先把累计清零
                    foe.escapeAccum = 0.0f;
                    log::info("hook stun: fighter " + std::to_string(target) + " at " +
                              std::to_string(static_cast<int>(elapsed_)) + "s dmg=" +
                              std::to_string(static_cast<int>(damage)) + " stun=" +
                              std::to_string(stun));
                } else {
                    log::info("hook kill: fighter " + std::to_string(target) + " at " +
                              std::to_string(static_cast<int>(elapsed_)) + "s dmg=" +
                              std::to_string(static_cast<int>(damage)));
                }

                Event event;
                event.type = EventType::SkillImpact;
                event.a = me.bodyId;
                event.pos = foeBody.pos;
                event.value = foeBody.radius + 10.0f;
                events_.publish(event);
            }
        }
    }
}

void Match::updateStun(float dt, Body* bodies[]) {
    for (int i = 0; i < count_; ++i) {
        Fighter& fighter = fighters_[i];
        if (fighter.stunLeft <= 0.0f) {
            continue;
        }
        fighter.stunLeft = std::max(0.0f, fighter.stunLeft - dt);

        Body& body = *bodies[i];
        body.vel = Vec2{0.0f, 0.0f};
        body.force = Vec2{0.0f, 0.0f};
        // 眩晕打断蓄力（和撞击同一条规则：放够次数就免打断）；
        // 前摇只被眩晕打断，球-球碰撞不再取消它（ADR-047：崩地修复）
        skills_[i].interruptCharge();
        skills_[i].interruptWinding();

        if (fighter.stunLeft > 0.0f) {
            continue;
        }

        // 眩晕结束：补一段向外的速度，否则会停在 0 速等「低速脱困」2 秒后白送一次弹射
        const int foe = opponentOf(i);
        Vec2 away{1.0f, 0.0f};
        if (foe >= 0) {
            away = normalized(bodies[i]->pos - bodies[foe]->pos);
        }
        if (lengthSq(away) < 0.5f) {
            away = Vec2{1.0f, 0.0f};
        }
        body.vel = away * 320.0f;
        log::info("stun end: fighter " + std::to_string(i));
    }
}

// ---- 血管（ADR-042）：飞行 → 咬住 → 刚性连接 + 逐段吸血 → 吸完掉血包 ----
void Match::updateVessels(float dt, Body* bodies[]) {
    for (int i = 0; i < count_; ++i) {
        Fighter& me = fighters_[i];
        if (!me.alive) {
            if (me.vesselFlying || me.vesselLinked) {
                endVessel(i, bodies);
            }
            me.vesselFlying = false;
            continue;
        }

        // 1) 飞行：每步挪一段；碰到活着的对手就咬住。飞完射程还没碰到 = 打空，冷却减半。
        if (me.vesselFlying) {
            me.vesselPos += me.vesselVel * dt;
            me.vesselFlightLeft -= dt;

            int hit = -1;
            for (int j = 0; j < count_; ++j) {
                if (j == i || fighters_[j].team == me.team || !fighters_[j].alive) {
                    continue;
                }
                if (lengthOf(bodies[j]->pos - me.vesselPos) <=
                    me.vessel.radius + bodies[j]->radius) {
                    hit = j;
                    break;
                }
            }

            if (hit >= 0) {
                me.vesselFlying = false;
                me.vesselLinked = true;
                me.vesselTarget = hit;
                me.vesselLeft = me.vessel.duration;
                me.vesselDamageLeft = me.vessel.damage;
                me.vesselHealLeft = me.vessel.selfHeal;
                me.vesselHpStart = fighters_[hit].hp;
                me.vesselLen = lengthOf(bodies[hit]->pos - bodies[i]->pos);
                // 连接期间两球互相透明：否则弹性碰撞每步把它们弹开，刚性约束每步拉回来，
                // 两边互相抵消就成了抖动，而且互撞还会持续吃撞击伤害。
                world_.ignorePair(bodies[i]->id, bodies[hit]->id, true);

                Event event;
                event.type = EventType::SkillImpact;
                event.a = me.bodyId;
                event.pos = me.vesselPos;
                event.value = me.vessel.radius;
                events_.publish(event);
                log::info("vessel link: fighter " + std::to_string(i) + " -> " +
                          std::to_string(hit));
            } else if (me.vesselFlightLeft <= 0.0f) {
                me.vesselFlying = false;
                // 和钩锁同一套：打空只付一半代价
                skills_[i].scaleCooldown(me.vesselSkill, 0.5f);
                log::info("vessel miss: fighter " + std::to_string(i));
            }
        }

        // 2) 连住：按步吸血（伤害延迟到步末结算，回血当场加）+ 每步解一次刚性约束
        if (me.vesselLinked) {
            const int target = me.vesselTarget;
            if (target < 0 || target >= count_ || !fighters_[target].alive) {
                endVessel(i, bodies);
                continue;
            }

            Fighter& foe = fighters_[target];
            Body& self = *bodies[i];
            Body& other = *bodies[target];

            me.vesselLeft -= dt;
            const float span = std::max(0.05f, me.vessel.duration);
            const float dmg = std::min(me.vesselDamageLeft, me.vessel.damage / span * dt);
            if (dmg > 0.0f) {
                me.vesselDamageLeft -= dmg;
                deferDamage(foe.bodyId, dmg, true, DamageSource::Skill, me.bodyId);
            }
            const float heal = std::min(me.vesselHealLeft, me.vessel.selfHeal / span * dt);
            if (heal > 0.0f) {
                me.vesselHealLeft -= heal;
                me.hp = std::min(me.maxHp, me.hp + heal);
            }

            // 刚性约束：目标长度从「连上那一刻的距离」按固定速度收拢到「两球贴住」，之后一直保持。
            // 修正量按质量倒数分配（轻的被拉得多，重的基本不动），相对速度的分离分量归零，
            // 于是两球共用同一个法向速度 —— 看起来就是被硬连在一起的一坨。
            const float targetLen = self.radius + other.radius;
            me.vesselLen = std::max(targetLen, me.vesselLen - kVesselReelSpeed * dt);

            Vec2 delta = other.pos - self.pos;
            float dist = lengthOf(delta);
            if (dist < 1e-3f) {
                delta = Vec2{1.0f, 0.0f};
                dist = 1e-3f;
            }
            const Vec2 axis = delta / dist;
            const float err = dist - me.vesselLen;
            const float wa = self.invMass;
            const float wb = other.invMass;
            const float wsum = wa + wb;
            if (wsum > 1e-6f) {
                self.pos += axis * (err * (wa / wsum));
                other.pos -= axis * (err * (wb / wsum));
                const float vn = dot(other.vel - self.vel, axis);
                self.vel += axis * (vn * (wa / wsum));
                other.vel -= axis * (vn * (wb / wsum));
            }

            // 位置修正贴墙时会把球推进墙里：这里按场地边界再拉回来一次。
            // 不用 arena_.resolveOverlaps() 是因为它会顺手反射速度，那是物理层下一步的活。
            const Rect bounds = arena_.bounds();
            Body* pair[2] = {&self, &other};
            for (Body* body : pair) {
                const float minX = bounds.x + body->radius;
                const float maxX = bounds.right() - body->radius;
                const float minY = bounds.y + body->radius;
                const float maxY = bounds.bottom() - body->radius;
                body->pos.x = minX <= maxX ? clampf(body->pos.x, minX, maxX)
                                           : bounds.x + bounds.w * 0.5f;
                body->pos.y = minY <= maxY ? clampf(body->pos.y, minY, maxY)
                                           : bounds.y + bounds.h * 0.5f;
            }

            // 连满 duration：吸完，掉包
            if (me.vesselLeft <= 0.0f) {
                endVessel(i, bodies);
            }
        }
    }
}

void Match::endVessel(int owner, Body* bodies[]) {
    if (owner < 0 || owner >= count_) {
        return;
    }
    Fighter& me = fighters_[owner];
    const int target = me.vesselTarget;
    const bool validTarget = target >= 0 && target < count_;

    // 「吸到多少」按对手真正掉的 HP 算（被护盾吃掉、被无敌吞掉的部分都不算），
    // 再钳到这一根血管的伤害上限，避免同期被第三方打掉的血也算进吸血。
    float drained = 0.0f;
    if (validTarget) {
        drained = clampf(me.vesselHpStart - fighters_[target].hp, 0.0f, me.vessel.damage);
    }

    if (validTarget && bodies[owner] != nullptr && bodies[target] != nullptr) {
        world_.ignorePair(bodies[owner]->id, bodies[target]->id, false);
    }

    if (me.packEnabled && validTarget && drained > 0.0f && bodies[target] != nullptr) {
        const float heal = drained * me.pack.ratio;
        if (heal > 0.0f) {
            BloodPack pack;
            pack.pos = bodies[target]->pos;
            pack.heal = heal;
            pack.left = me.pack.life > 0.0f ? me.pack.life : -1.0f;  // < 0 = 不消失
            pack.team = me.team;
            pack.owner = owner;
            pack.ownerLock = std::max(0.0f, me.pack.selfLock);
            packs_.push_back(pack);
            // 上限：超了拆最老的（和地雷同一套）
            const int cap = std::max(1, me.pack.maxAlive);
            while (static_cast<int>(packs_.size()) > cap) {
                packs_.erase(packs_.begin());
            }
            log::info("blood pack: fighter " + std::to_string(owner) + " dropped " +
                      std::to_string(static_cast<int>(heal)) + " hp");
        }
    }

    me.vesselLinked = false;
    me.vesselTarget = -1;
    me.vesselLeft = 0.0f;
    me.vesselDamageLeft = 0.0f;
    me.vesselHealLeft = 0.0f;
    me.vesselHpStart = 0.0f;
    me.vesselLen = 0.0f;
}

void Match::updatePacks(float dt, Body* bodies[]) {
    for (std::size_t p = 0; p < packs_.size();) {
        BloodPack& pack = packs_[p];
        if (pack.left >= 0.0f) {
            pack.left = std::max(0.0f, pack.left - dt);
        }
        if (pack.ownerLock > 0.0f) {
            pack.ownerLock = std::max(0.0f, pack.ownerLock - dt);
        }

        // 拾取：同队即可（队友能立刻捡）；生成它的那具身体要等 ownerLock 走完
        int picked = -1;
        for (int i = 0; i < count_; ++i) {
            const Fighter& fighter = fighters_[i];
            if (!fighter.alive || fighter.team != pack.team) {
                continue;
            }
            if (i == pack.owner && pack.ownerLock > 0.0f) {
                continue;
            }
            if (lengthOf(bodies[i]->pos - pack.pos) > kPackPickRadius + bodies[i]->radius) {
                continue;
            }
            picked = i;
            break;
        }

        if (picked >= 0) {
            Fighter& fox = fighters_[picked];
            fox.hp = std::min(fox.maxHp, fox.hp + pack.heal);
            Event event;
            event.type = EventType::SkillImpact;
            event.a = fox.bodyId;
            event.pos = pack.pos;
            event.value = kPackPickRadius;
            events_.publish(event);
            log::info("blood pack picked: fighter " + std::to_string(picked) + " +" +
                      std::to_string(static_cast<int>(pack.heal)) + " hp");
            packs_.erase(packs_.begin() + static_cast<std::ptrdiff_t>(p));
            continue;
        }

        if (pack.left == 0.0f) {
            packs_.erase(packs_.begin() + static_cast<std::ptrdiff_t>(p));
            continue;
        }
        ++p;
    }
}

void Match::updatePlates(float dt, Body* bodies[]) {
    // 到点齐射：把这一刻还亮着的板沿各自的绕身角度射出去，然后按 respawn 补位。
    // 射空也是节奏的一部分（对手不在射程内也照射），所以不检查位置。
    for (int i = 0; i < count_; ++i) {
        Fighter& me = fighters_[i];
        if (!me.alive || !me.orbitEnabled || me.orbit.launchInterval <= 0.0f) {
            continue;
        }
        me.launchTimer -= dt;
        if (me.launchTimer > 0.0f) {
            continue;
        }
        me.launchTimer += me.orbit.launchInterval;
        if (me.launchTimer <= 0.0f) {
            // 间隔被配得比一个物理步还短：兜底，别在同一帧连射
            me.launchTimer = me.orbit.launchInterval;
        }

        int fired = 0;
        for (int slot = 0; slot < me.orbCap; ++slot) {
            if (me.orbSpent[slot]) {
                continue;
            }
            const float angle = degToRad(me.orbitAngle + 360.0f * static_cast<float>(slot) /
                                                             static_cast<float>(me.orbCap));
            PlateShot shot;
            shot.owner = i;
            shot.pos = bodies[i]->pos + fromAngle(angle) * me.orbit.radius;
            shot.vel = fromAngle(angle) * me.orbit.launchSpeed;
            shot.left = me.orbit.launchRange / std::max(1.0f, me.orbit.launchSpeed);
            shot.damage = me.orbit.launchDamage;
            shot.radius = me.orbit.launchRadius;
            plateShots_.push_back(shot);

            me.orbSpent[slot] = true;
            me.orbRespawn[slot] = std::max(0.0f, me.orbit.respawn);
            ++fired;
        }
        if (fired > 0) {
            log::info("plate volley: fighter " + std::to_string(i) + " x" +
                      std::to_string(fired));
        }
    }

    // 飞行：命中对手结算一次伤害后消失；飞完射程也消失。板不进物理，不挡路、不反弹。
    for (std::size_t k = 0; k < plateShots_.size();) {
        PlateShot& shot = plateShots_[k];
        shot.pos += shot.vel * dt;
        shot.left -= dt;

        int hit = -1;
        for (int j = 0; j < count_; ++j) {
            if (j == shot.owner || fighters_[j].team == fighters_[shot.owner].team ||
                !fighters_[j].alive) {
                continue;
            }
            if (lengthOf(bodies[j]->pos - shot.pos) <= shot.radius + bodies[j]->radius) {
                hit = j;
                break;
            }
        }

        if (hit >= 0) {
            deferDamage(fighters_[hit].bodyId, shot.damage, true, DamageSource::Skill,
                        fighters_[shot.owner].bodyId);
            log::info("plate hit: fighter " + std::to_string(shot.owner) + " -> " +
                      std::to_string(hit) + " at " +
                      std::to_string(static_cast<int>(elapsed_)) + "s");
            Event event;
            event.type = EventType::SkillImpact;
            event.a = fighters_[shot.owner].bodyId;
            event.pos = shot.pos;
            event.value = shot.radius;
            events_.publish(event);
            plateShots_.erase(plateShots_.begin() + static_cast<std::ptrdiff_t>(k));
            continue;
        }
        if (shot.left <= 0.0f) {
            plateShots_.erase(plateShots_.begin() + static_cast<std::ptrdiff_t>(k));
            continue;
        }
        ++k;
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
    // 混沌碰撞（ADR-044）：撞墙反弹之后，把自己那一侧的速度再偏一点
    if (event.type == EventType::WallBounce) {
        applyChaos(event.a, true);
        // 撞墙剥落（ADR-048）：只认竞技场四面边界。撞障碍物 / 撞自己造的石柱不算
        // （否则一颗石柱会连锁生出更多石柱），所以按接触点是否贴着边界来判。
        // 注意事件里的 pos 是**球心**（World 对边界反弹就填球心），所以容差要算上半径。
        Body* bounced = world_.body(event.a);
        if (bounced == nullptr) {
            applyPillarHits(event.a, event.pos);
            return;
        }
        const Rect wallBounds = arena_.bounds();
        const float edgeEps = bounced->radius + 8.0f;
        const bool atBoundary = event.pos.x <= wallBounds.left() + edgeEps ||
                                event.pos.x >= wallBounds.right() - edgeEps ||
                                event.pos.y <= wallBounds.top() + edgeEps ||
                                event.pos.y >= wallBounds.bottom() - edgeEps;
        bool fromPillar = false;
        for (const Pillar& pillar : pillars_) {
            if (lengthOf(event.pos - pillar.pos) <= pillar.radius + bounced->radius + 6.0f) {
                fromPillar = true;
                break;
            }
        }
        if (atBoundary && !fromPillar) {
            for (int i = 0; i < count_; ++i) {
                if (fighters_[i].bodyId != event.a) {
                    continue;
                }
                const SkillDef* wallSkill = fighters_[i].wallHazardSkill;
                if (wallSkill != nullptr && fighters_[i].alive) {
                    spawnHazards(i, wallSkill->hazardOnWall, event.pos);
                }
                break;
            }
        }
        applyPillarHits(event.a, event.pos);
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

    // 事件驱动的被动（on_hit / on_hit_by）：护膜这类「挨打才开盾」的技能在这里触发
    if (Body* attackerBody = world_.body(fighters_[attackerIndex].bodyId)) {
        skills_[attackerIndex].onEvent(event, *attackerBody, events_);
    }
    if (Body* victimBody = world_.body(fighters_[victimIndex].bodyId)) {
        skills_[victimIndex].onEvent(event, *victimBody, events_);
    }

    // 冲刺撞击：冲出去的那一方只让**这次撞到的那个**吃一次额外伤害（与碰撞伤害的倍率无关）
    for (int i = 0; i < 2; ++i) {
        const int actor = i == 0 ? attackerIndex : victimIndex;
        const int other = i == 0 ? victimIndex : attackerIndex;
        float ramScale = 0.0f;
        if (skills_[actor].consumeRam(ramScale)) {
            applyDamage(fighters_[other].bodyId, ramScale * event.value, true,
                        DamageSource::Impact, fighters_[actor].bodyId);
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
        applyDamage(fighters_[other].bodyId, fighters_[actor].pierce.damage, true,
                    DamageSource::Impact, fighters_[actor].bodyId);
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
        // 归属：挨打的是 i，出手的是另一个 —— 定罪减伤要靠这个 id 找到「谁打的」
        applyDamage(fighter.bodyId, damage, true, DamageSource::Impact,
                    fighters_[k == 0 ? victimIndex : attackerIndex].bodyId);
    }

    // 混沌碰撞（ADR-044）：撞球那一下之后，两个球各自按自己的被动偏一下方向。
    // 放在最后：先把撞击伤害 / 连击 / 冲刺结清，再改速度，不会影响这一帧的结算。
    applyChaos(event.a, false);
    applyChaos(event.b, false);
}

// 延迟伤害：只记账，不动世界。结算在 flushDeferred()。
void Match::deferDamage(int victimBodyId, float amount, bool countsForCombo, DamageSource source,
                        int sourceBodyId) {
    if (victimBodyId < 0 || amount <= 0.0f) {
        return;
    }
    pendingHits_.push_back(PendingHit{victimBodyId, amount, countsForCombo, source, sourceBodyId});
}

void Match::flushDeferred() {
    // 先换出来再结算：applyDamage() 会发事件，事件里再改 fighters_ 也不会动到这份列表。
    std::vector<PendingHit> hits;
    hits.swap(pendingHits_);
    if (hits.empty()) {
        return;
    }
    batchingHits_ = true;
    for (const PendingHit& hit : hits) {
        applyDamage(hit.victimBodyId, hit.amount, hit.countsForCombo, hit.source,
                    hit.sourceBodyId);
    }
    batchingHits_ = false;
}

void Match::flushHeals() {
    std::vector<PendingHeal> heals;
    heals.swap(pendingHeals_);
    for (const PendingHeal& heal : heals) {
        if (heal.fighterIndex < 0 || heal.fighterIndex >= count_) {
            continue;
        }
        Fighter& fighter = fighters_[heal.fighterIndex];
        if (!fighter.alive) {
            continue;
        }
        fighter.hp = std::min(fighter.maxHp, fighter.hp + heal.amount);
    }
}

void Match::applyDamage(int victimBodyId, float amount, bool countsForCombo, DamageSource source,
                        int sourceBodyId) {
    if (phase_ != MatchPhase::Fighting || amount <= 0.0f) {
        return;
    }
    // 菜单背景演示：技能照放、物理照跑，但一滴血都不掉（本来也没有 HUD 显示血量）
    if (demoMode_) {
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
        // 接力入场无敌：刚上场的 0.5s 内不吃任何伤害（连环境伤害也不吃）
        if (entryGuard_[i] > 0.0f) {
            return;
        }
        // 测试靶（ADR-043）：不吃环境伤害（缩圈 / 随机事件 / 压碎），技能和撞击照打
        if (fighter.testTarget && source == DamageSource::Environment) {
            return;
        }

        // 冻住的目标：撞击和技能伤害翻倍；环境伤害（缩圈/事件/压碎）不翻，否则冰面 + 炮击无解
        if (source != DamageSource::Environment && fighter.frozenLeft > 0.0f) {
            amount *= std::max(0.0f, fighter.frozenDamageScale);
        }
        // 定罪：被标记的目标受到的非环境伤害放大
        if (source != DamageSource::Environment && fighter.markLeft > 0.0f) {
            amount *= std::max(0.0f, fighter.markScale);
        }
        // 定罪（ADR-045）：被标记的一方出手时，打「标记者这一方」（自己 + 队友）伤害打折。
        // 只看带归属的伤害：撞击 / 技能都传 sourceBodyId，缩圈 / 随机事件本来就没有归属。
        if (source != DamageSource::Environment && sourceBodyId >= 0) {
            for (int s = 0; s < count_; ++s) {
                if (fighters_[s].bodyId != sourceBodyId) {
                    continue;
                }
                const Fighter& attacker = fighters_[s];
                if (attacker.markLeft > 0.0f && attacker.markBy >= 0 &&
                    attacker.markBy < count_ &&
                    fighter.team == fighters_[attacker.markBy].team) {
                    amount *= clampf(attacker.markDealtScale, 0.0f, 1.0f);
                }
                break;
            }
        }

        float remaining = amount;
        if (fighter.shield > 0.0f) {
            const float absorbed = std::min(fighter.shield, remaining);
            fighter.shield -= absorbed;
            remaining -= absorbed;
            fighter.absorbed += absorbed;
        }
        if (remaining <= 0.0f) {
            return;
        }

        const float hpBefore = fighter.hp;
        fighter.hp = std::max(0.0f, fighter.hp - remaining);
        // 受击统计（ADR-062 阶段 0）：所有 Fighter 都记账，不再只限测试靶。
        // 只记真正从 HP 里扣掉的那部分（护盾吸收的不算）。
        // 「命中」按 ≥1 点算：光环 / 冰面这类按步结算的持续伤害每步都调一次 applyDamage，
        // 全算成命中会把数字刷成 900 次，没有参考价值。
        const float dealtNow = hpBefore - fighter.hp;
        fighter.takenDamage += dealtNow;
        fighter.stepDamage += dealtNow;
        fighter.damageBySource[static_cast<int>(source)] += dealtNow;
        if (dealtNow >= 1.0f) {
            fighter.takenHits += 1;
        }

        // 唯一扣血点的出口事件：护盾吃掉的部分不算，只报真正从 HP 里减掉的值。
        // b = 攻击者 bodyId（-1 = 无主）；tag = 伤害来源（DamageSource 的整数值）。
        Event damageEvent;
        damageEvent.type = EventType::Damage;
        damageEvent.a = victimBodyId;
        damageEvent.b = sourceBodyId;
        damageEvent.value = dealtNow;
        damageEvent.value2 = fighter.hp;
        damageEvent.tag = static_cast<int>(source);
        events_.publish(damageEvent);

        // 血债：攻击方按「实际扣掉的血」回血，每个窗口有上限（cap = 0 不封顶）
        if (dealtNow > 0.0f && sourceBodyId >= 0 && sourceBodyId != victimBodyId) {
            for (int k = 0; k < count_; ++k) {
                Fighter& attacker = fighters_[k];
                if (attacker.bodyId != sourceBodyId || !attacker.alive ||
                    attacker.lifestealPct <= 0.0f) {
                    continue;
                }
                float heal = dealtNow * attacker.lifestealPct;
                if (attacker.lifestealCap > 0.0f) {
                    if (attacker.lifestealWindow <= 0.0f) {
                        attacker.lifestealWindow = attacker.lifestealCapWindow;
                        attacker.lifestealHealed = 0.0f;
                    }
                    const float cap = attacker.lifestealCap * attacker.maxHp;
                    heal = std::min(heal, std::max(0.0f, cap - attacker.lifestealHealed));
                }
                if (heal <= 0.0f) {
                    break;
                }
                attacker.lifestealHealed += heal;
                if (batchingHits_) {
                    // 批量结算中：回血留到本步伤害全部落地之后再加（见 flushHeals）
                    pendingHeals_.push_back(PendingHeal{k, heal});
                } else {
                    attacker.hp = std::min(attacker.maxHp, attacker.hp + heal);
                }
                break;
            }
        }

        if (!countsForCombo && rule_) {
            rule_->onEnvironmentDamage(victimBodyId, remaining);
        }

        if (fighter.hp <= 0.0f) {
            // 测试靶（ADR-043）：死不了。回满血继续挨打，只记「本该死了几次」
            if (fighter.testTarget) {
                fighter.hp = fighter.maxHp;
                fighter.deathSaves += 1;
                return;
            }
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

            // 接力：退场记账，并安排该队下一个入场（1s 过场）。真正的清场/回血/判负
            // 在步末的 relayUpdate() 里做，避免同一步里两球互死时只结算一半。
            if (relay_.enabled) {
                relayOnDeath(i);
            }
        }
        return;
    }
}

void Match::teleportRandom(int victimIndex, Vec2 awayFrom, float minDist) {
    if (victimIndex < 0 || victimIndex >= count_) {
        return;
    }
    Fighter& victim = fighters_[victimIndex];
    // 测试靶（ADR-043）：钉在原地，不接受任何传送（黑洞核心 / 传送门都会走这里）
    if (victim.testTarget) {
        return;
    }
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
    if (relay_.enabled) {
        // 接力不缩圈，这条按 HP 判整局的路不该被走到；万一走了也不能让它结束整局。
        return;
    }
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
    logTestSummary();

    Event event;
    event.type = EventType::RoundEnd;
    event.a = result.winnerId;
    event.value = elapsed_;
    events_.publish(event);
}

void Match::setTestDummyMode(TestDummyMode mode) { dummyMode_ = mode; }

void Match::updateTestDummies(float dt, Body* bodies[]) {
    (void)dt;
    for (int i = 0; i < count_; ++i) {
        Fighter& fighter = fighters_[i];
        if (!fighter.testTarget || !fighter.alive) {
            continue;
        }
        Body& body = *bodies[i];
        // 不管哪种模式都先清掉这一步别人加的外力：测试靶不接受任何推力
        body.force = Vec2{0.0f, 0.0f};

        if (dummyMode_ == TestDummyMode::Still) {
            body.pos = fighter.homePos;
            body.vel = Vec2{0.0f, 0.0f};
            continue;
        }

        const float speed = std::max(60.0f, fighter.def != nullptr
                                                  ? fighter.def->stats.startSpeed
                                                  : 260.0f);
        if (dummyMode_ == TestDummyMode::Circle) {
            // 绕场地中心跑：速度沿切向，半径不变
            const Rect field = arena_.bounds();
            const Vec2 center{field.x + field.w * 0.5f, field.y + field.h * 0.5f};
            Vec2 offset = body.pos - center;
            float dist = lengthOf(offset);
            if (dist < 1.0f) {
                offset = Vec2{1.0f, 0.0f};
                dist = 1.0f;
            }
            const Vec2 tangent{-offset.y / dist, offset.x / dist};
            body.vel = tangent * speed;
            continue;
        }

        // Chase：朝最近的对手直线走（用于测跟踪类技能与命中率）
        const int foe = opponentOf(i);
        if (foe >= 0) {
            Vec2 dir = normalized(bodies[foe]->pos - body.pos);
            if (lengthSq(dir) < 0.5f) {
                dir = Vec2{1.0f, 0.0f};
            }
            body.vel = dir * speed;
        }
    }
}

void Match::logTestSummary() const {
    for (int i = 0; i < count_; ++i) {
        const Fighter& fighter = fighters_[i];
        if (!fighter.testTarget) {
            continue;
        }
        const float seconds = std::max(1.0f, elapsed_);
        log::info("dummy stats: fighter " + std::to_string(i) +
                  " taken=" + std::to_string(static_cast<int>(fighter.takenDamage)) +
                  " hits=" + std::to_string(fighter.takenHits) +
                  " absorbed=" + std::to_string(static_cast<int>(fighter.absorbed)) +
                  " healed=" + std::to_string(static_cast<int>(fighter.healedTotal)) +
                  " saves=" + std::to_string(fighter.deathSaves) +
                  " dps=" + std::to_string(static_cast<int>(fighter.takenDamage / seconds)) +
                  " over=" + std::to_string(static_cast<int>(elapsed_)) + "s");
    }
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

const std::vector<PlateShot>& Match::plateShots() const { return plateShots_; }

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

const std::vector<Mine>& Match::mines() const { return mines_; }
const std::vector<MissileZone>& Match::missileZones() const { return missileZones_; }

const std::vector<BloodPack>& Match::packs() const { return packs_; }

const std::vector<FieldZone>& Match::fields() const { return fields_; }

const std::vector<Pillar>& Match::pillars() const { return pillars_; }

const std::vector<GroundPatch>& Match::groundPatches() const { return patches_; }

bool Match::vesselView(int index, Vec2& head, int& target) const {
    if (index < 0 || index >= count_) {
        return false;
    }
    const Fighter& me = fighters_[index];
    if (me.vesselFlying) {
        head = me.vesselPos;
        target = -1;
        return true;
    }
    if (me.vesselLinked && me.vesselTarget >= 0 && me.vesselTarget < count_) {
        // 连住时血管的另一头是对方身体：渲染按 target 的位置画，head 只是血管头的最后位置
        head = me.vesselPos;
        target = me.vesselTarget;
        return true;
    }
    return false;
}

bool Match::strikeWarning(int index, Vec2& pos, float& radius, float& ratio) const {
    if (index < 0 || index >= count_) {
        return false;
    }
    const Fighter& fighter = fighters_[index];
    if (!fighter.alive || !fighter.strikeEnabled || fighter.strikeWarnLeft <= 0.0f) {
        return false;
    }
    pos = fighter.strikePos;
    radius = fighter.strike.radius;
    ratio = fighter.strike.warnTime > 0.01f
                ? clampf(fighter.strikeWarnLeft / fighter.strike.warnTime, 0.0f, 1.0f)
                : 0.0f;
    return true;
}

bool Match::boomerangView(int index, Vec2& pos, float& radius) const {
    if (index < 0 || index >= count_) {
        return false;
    }
    const Fighter& fighter = fighters_[index];
    if (!fighter.alive || !fighter.boomerangActive) {
        return false;
    }
    pos = fighter.boomerangPos;
    radius = fighter.boomerangSpec.radius;
    return true;
}

bool Match::beamView(int index, BeamTrailView& out) const {
    if (index < 0 || index >= count_) {
        return false;
    }
    const Fighter& fighter = fighters_[index];
    if (!fighter.alive || fighter.beamLeft <= 0.0f || fighter.beamPointCount < 2) {
        return false;
    }
    out.pointCount = fighter.beamPointCount;
    for (int i = 0; i < fighter.beamPointCount && i < kMaxBeamPoints; ++i) {
        out.points[i] = fighter.beamPoints[i];
    }
    out.left = fighter.beamLeft;
    out.life = kBeamFlashSeconds;
    out.width = fighter.beamWidth;
    return true;
}

float Match::auraRadius(int index) const {
    if (index < 0 || index >= count_) {
        return 0.0f;
    }
    const Fighter& fighter = fighters_[index];
    return fighter.auraEnabled && fighter.alive ? fighter.aura.radius : 0.0f;
}

void Match::castActiveBlock(int index, const SkillDef& def, Vec2 dir, Body* bodies[]) {
    Fighter& me = fighters_[index];
    Body& self = *bodies[index];
    if (lengthSq(dir) < 0.5f) {
        dir = Vec2{1.0f, 0.0f};
    }
    dir = normalized(dir);

    // 危险物（ADR-048）：这次施放要留下的产物先摆好（崩地的石柱 + 碎石带）。
    // 放在所有分支之前：不管这个主动块自己走哪条路，产物都照样生成。
    if (!def.hazardOnCast.empty()) {
        spawnHazards(index, def.hazardOnCast, self.pos);
    }

    // ---- 落雷：亮预警圈，warnTime 之后砸（主动款：冷却由 SkillSystem 管，ADR-045）----
    if (def.strike.enabled) {
        if (me.strikeWarnLeft > 0.0f) {
            return;
        }
        const int foe = opponentOf(index);
        if (foe >= 0) {
            me.strikePos = bodies[foe]->pos;
            me.strikeWarnLeft = std::max(0.05f, def.strike.warnTime);
            log::info("judgment warn: fighter " + std::to_string(index) + " at " +
                      std::to_string(static_cast<int>(elapsed_)) + "s");
        }
        return;
    }

    // ---- 导弹弹幕：以对手（/ 自己 / 中点）为圆心撒一圈巡航导弹（ADR-044）----
    if (def.missile.enabled) {
        castMissile(index, def, bodies);
        return;
    }

    // ---- 血管：朝最近的对手甩出一根血管头，咬住后两球硬连一段时间（ADR-042）----
    if (def.vessel.enabled) {
        // 已经连着一根时不再甩第二根：否则每来一发都会把剩余时间重置，永远吸不完
        if (me.vesselLinked || me.vesselFlying) {
            return;
        }
        const int foe = opponentOf(index);
        if (foe >= 0) {
            Body& self = *bodies[index];
            const Body& enemy = *bodies[foe];
            // 和钩锁同一套提前量：对手速度 × 0.12；之后直线飞，不追踪
            Vec2 aim = enemy.pos + enemy.vel * 0.12f - self.pos;
            if (lengthSq(aim) < 1.0f) {
                aim = enemy.pos - self.pos;
            }
            me.vesselPos = self.pos;
            me.vesselVel = normalized(aim) * def.vessel.speed;
            me.vesselFlightLeft = def.vessel.castRange / std::max(1.0f, def.vessel.speed);
            me.vesselFlying = true;
            me.vesselLinked = false;
            me.vesselTarget = -1;
            log::info("vessel cast: fighter " + std::to_string(index));
        }
        return;
    }

    // ---- 虹吸：范围内每个对手掉血，自己按目标数回血 ----
    if (def.siphon.enabled) {
        int hits = 0;
        for (int j = 0; j < count_; ++j) {
            if (j == index || fighters_[j].team == me.team || !fighters_[j].alive) {
                continue;
            }
            if (lengthOf(bodies[j]->pos - self.pos) > def.siphon.radius + bodies[j]->radius) {
                continue;
            }
            deferDamage(fighters_[j].bodyId, def.siphon.damage, true, DamageSource::Skill,
                        me.bodyId);
            me.hp = std::min(me.maxHp, me.hp + def.siphon.selfHeal);
            ++hits;
        }
        Event event;
        event.type = EventType::SkillImpact;
        event.a = me.bodyId;
        event.pos = self.pos;
        event.value = def.siphon.radius;
        events_.publish(event);
        log::info("siphon: fighter " + std::to_string(index) + " hits=" +
                  std::to_string(hits));
        return;
    }

    // ---- 崩地：以自己为圆心 AoE + 把自己放大一段时间 ----
    if (def.slam.enabled) {
        for (int j = 0; j < count_; ++j) {
            if (j == index || fighters_[j].team == me.team || !fighters_[j].alive) {
                continue;
            }
            Body& foe = *bodies[j];
            const float dist = lengthOf(foe.pos - self.pos);
            if (dist > def.slam.radius + foe.radius) {
                continue;
            }
            deferDamage(fighters_[j].bodyId, def.slam.damage, true, DamageSource::Skill,
                        me.bodyId);
            Vec2 away = normalized(foe.pos - self.pos);
            if (lengthSq(away) < 0.5f) {
                away = Vec2{1.0f, 0.0f};
            }
            foe.vel = foe.vel + away * def.slam.push;
        }
        me.growScale = clampf(def.slam.selfScale, 1.0f, 2.0f);
        me.growLeft = def.slam.selfScaleSeconds;
        self.radius = me.baseRadius * me.growScale;

        Event event;
        event.type = EventType::SkillImpact;
        event.a = me.bodyId;
        event.pos = self.pos;
        event.value = def.slam.radius;
        events_.publish(event);
        log::info("slam: fighter " + std::to_string(index) + " r=" +
                  std::to_string(static_cast<int>(def.slam.radius)));
        return;
    }

    // ---- 贯穿光束：分段折射 + 线段判定 + 沿路径铺灼烧带（ADR-046）----
    if (def.beam.enabled) {
        // 余辉规格：优先用同角色被动里写的 trail（主动只管几何、被动只管残留）；
        // 被动被压制时（万向天引这类）不铺 —— 语义上「被动没了，残留也就没了」。
        const TrailDef* trail = &def.trail;
        const SkillDef* trailSkill = &def;
        if (me.beamTrailSkill != nullptr && !skills_[index].suppressesPassive()) {
            trail = &me.beamTrailSkill->trail;
            trailSkill = me.beamTrailSkill;
        }
        const int maxSegments = std::max(1, std::min(def.beam.segments, kMaxBeamPoints - 1));
        const float half = def.beam.width * 0.5f;

        me.beamPoints[0] = self.pos;
        me.beamPointCount = 1;
        me.beamLeft = kBeamFlashSeconds;
        me.beamWidth = def.beam.width;

        Vec2 start = self.pos;
        Vec2 segDir = dir;
        float remaining = def.beam.length;
        int hits = 0;
        int pieces = 0;

        for (int piece = 0; piece < maxSegments && remaining > 0.5f; ++piece) {
            const RayHit ray = arena_.raycast(start, segDir, remaining);
            const float segLen = ray.hit ? ray.dist : remaining;
            const Vec2 end = start + segDir * segLen;
            const float pieceScale = std::pow(def.beam.falloff, static_cast<float>(piece));

            for (int j = 0; j < count_; ++j) {
                if (j == index || fighters_[j].team == me.team || !fighters_[j].alive) {
                    continue;
                }
                if (pointSegmentDist(bodies[j]->pos, start, end) > half + bodies[j]->radius) {
                    continue;
                }
                deferDamage(fighters_[j].bodyId, def.beam.damage * pieceScale, true,
                            DamageSource::Skill, me.bodyId);
                bodies[j]->vel = bodies[j]->vel + segDir * def.beam.push;
                ++hits;
            }

            if (trail->enabled) {
                const float spacing = std::max(8.0f, trail->radius * 1.5f);
                for (float d = 0.0f; d <= segLen; d += spacing) {
                    trails_.castPatch(index, start + segDir * d, elapsed_, trailSkill);
                }
            }

            ++pieces;
            if (me.beamPointCount < kMaxBeamPoints) {
                me.beamPoints[me.beamPointCount] = end;
                ++me.beamPointCount;
            }
            remaining -= segLen;

            if (!ray.hit || piece + 1 >= maxSegments) {
                break;
            }
            // 镜面反射：法线一律指向入射一侧，所以不需要分类讨论
            segDir = segDir - ray.normal * (2.0f * dot(segDir, ray.normal));
            segDir = normalized(segDir);
            start = ray.point + ray.normal * 0.5f;
        }

        Event event;
        event.type = EventType::SkillImpact;
        event.a = me.bodyId;
        event.pos = self.pos + dir * (def.beam.length * 0.5f);
        event.value = def.beam.width * 0.5f;
        events_.publish(event);
        log::info("beam: fighter " + std::to_string(index) + " hits=" +
                  std::to_string(hits) + " pieces=" + std::to_string(pieces));
        return;
    }

    // ---- 布雷：在脚下丢一颗，超过上限拆最老的 ----
    if (def.mine.enabled) {
        int owned = 0;
        for (const Mine& mine : mines_) {
            if (mine.owner == index) {
                ++owned;
            }
        }
        if (owned >= def.mine.maxAlive) {
            for (std::size_t k = 0; k < mines_.size(); ++k) {
                if (mines_[k].owner == index) {
                    mines_.erase(mines_.begin() + static_cast<std::ptrdiff_t>(k));
                    break;
                }
            }
        }
        Mine mine;
        mine.owner = index;
        mine.pos = self.pos;
        mine.fuse = -1.0f;
        mine.spec = def.mine;
        mines_.push_back(mine);
        log::info("mine placed: fighter " + std::to_string(index) + " total=" +
                  std::to_string(mines_.size()));
        return;
    }

    // ---- 回旋镖：朝对手方向甩出去 ----
    if (def.boomerang.enabled) {
        me.boomerangActive = true;
        me.boomerangOut = true;
        me.boomerangSpec = def.boomerang;
        me.boomerangSkill = &def;
        me.boomerangPos = self.pos;
        me.boomerangVel = dir * def.boomerang.speed;
        me.boomerangLeft = def.boomerang.range;
        me.boomerangHitOut = false;
        me.boomerangHitBack = false;
        me.boomerangShotBonus = me.boomerangBonus;
        me.boomerangBonus = 0.0f;
        log::info("boomerang throw: fighter " + std::to_string(index) + " bonus=" +
                  std::to_string(me.boomerangShotBonus));
        return;
    }

    // ---- 疫爆：引爆毒层 ----
    if (def.detonate.enabled) {
        int detonated = 0;
        for (int j = 0; j < count_; ++j) {
            if (j == index || fighters_[j].team == me.team || !fighters_[j].alive) {
                continue;
            }
            if (lengthOf(bodies[j]->pos - self.pos) > def.detonate.radius + bodies[j]->radius) {
                continue;
            }
            const int stacks = std::min(fighters_[j].poisonStacks, def.detonate.maxStacks);
            if (stacks <= 0) {
                continue;
            }
            fighters_[j].poisonStacks = 0;
            fighters_[j].poisonBy = -1;
            fighters_[j].poisonRegrow = 0.0f;
            fighters_[j].poisonLeft = 0.0f;
            deferDamage(fighters_[j].bodyId, static_cast<float>(stacks) * def.detonate.damagePerStack,
                        true, DamageSource::Skill, me.bodyId);
            // 满层收割（ADR-047）：层数顶到上限才给减速
            if (me.statusEnabled && me.status.slowSeconds > 0.0f) {
                const int cap = std::max(1, me.statusCap > 0 ? me.statusCap : me.status.stackMax);
                if (stacks >= cap) {
                    fighters_[j].statusSlowLeft =
                        std::max(fighters_[j].statusSlowLeft, me.status.slowSeconds);
                    fighters_[j].statusSlowScale =
                        std::min(fighters_[j].statusSlowScale, me.status.slowScale);
                }
            }
            ++detonated;
        }
        Event event;
        event.type = EventType::SkillImpact;
        event.a = me.bodyId;
        event.pos = self.pos;
        event.value = def.detonate.radius;
        events_.publish(event);
        log::info("detonate: fighter " + std::to_string(index) + " targets=" +
                  std::to_string(detonated));
        return;
    }

    // ---- 定罪（主动款）：标记最近的 targets 个对手 ----
    if (def.mark.enabled) {
        int chosen[kMaxFighters] = {};
        int chosenCount = 0;
        const int want = std::max(1, std::min(def.mark.targets, kMaxFighters));
        for (int round = 0; round < want; ++round) {
            int best = -1;
            float bestDist = 0.0f;
            for (int j = 0; j < count_; ++j) {
                if (j == index || !fighters_[j].alive || fighters_[j].team == me.team) {
                    continue;
                }
                bool taken = false;
                for (int c = 0; c < chosenCount; ++c) {
                    if (chosen[c] == j) {
                        taken = true;
                    }
                }
                if (taken) {
                    continue;
                }
                const float dist = lengthOf(bodies[j]->pos - self.pos);
                if (best < 0 || dist < bestDist) {
                    best = j;
                    bestDist = dist;
                }
            }
            if (best < 0) {
                break;
            }
            chosen[chosenCount] = best;
            ++chosenCount;
        }
        for (int c = 0; c < chosenCount; ++c) {
            Fighter& victim = fighters_[chosen[c]];
            victim.markLeft =
                def.mark.seconds > 0.0f ? def.mark.seconds : kMarkForever;
            victim.markScale = def.mark.damageScale;
            victim.markSlowScale = def.mark.slowScale;
            victim.markDealtScale = def.mark.dealtScale;
            victim.markBy = index;
        }
        log::info("condemn: fighter " + std::to_string(index) + " targets=" +
                  std::to_string(chosenCount));
        return;
    }
}

void Match::updateGrow(float dt, Body* bodies[]) {
    for (int i = 0; i < count_; ++i) {
        Fighter& fighter = fighters_[i];
        if (fighter.growLeft <= 0.0f) {
            continue;
        }
        fighter.growLeft = std::max(0.0f, fighter.growLeft - dt);
        if (fighter.growLeft > 0.0f) {
            continue;
        }
        fighter.growScale = 1.0f;
        if (bodies[i]->active) {
            bodies[i]->radius = fighter.baseRadius;
        }
    }
}

// ---- 导弹弹幕（ADR-044）：在圆心周围撒 count 枚，并把那一圈记进 missileZones_ ----
void Match::castMissile(int index, const SkillDef& def, Body* bodies[]) {
    if (index < 0 || index >= count_) {
        return;
    }
    const MissileDef& spec = def.missile;

    // 圆心：对手 / 自己 / 中点（没有对手时退回自己，免得整轮砸在空地）
    const int foe = opponentOf(index);
    Vec2 center = bodies[index]->pos;
    if (spec.center == MissileCenter::Foe && foe >= 0) {
        center = bodies[foe]->pos;
    } else if (spec.center == MissileCenter::Midpoint && foe >= 0) {
        center = (bodies[index]->pos + bodies[foe]->pos) * 0.5f;
    }

    // 圈半径不超过场地短边的一半：再大就有落点撒到墙外
    const Rect field = arena_.bounds();
    const float radius = clampf(spec.areaRadius, 20.0f, std::min(field.w, field.h) * 0.5f);
    const int shots = std::max(1, spec.count);
    const float spread = std::max(0.0f, spec.spread);
    const float step = shots > 1 ? spread / static_cast<float>(shots) : 0.0f;
    const float selfDamage = std::max(0.0f, spec.damage * spec.selfDamageScale);
    const float margin = std::min(spec.radius, std::min(field.w, field.h) * 0.5f);

    for (int i = 0; i < shots; ++i) {
        // 圆内均匀采样：半径要取 sqrt(u)，否则全堆在圆心
        const float rr = radius * std::sqrt(rngRef().range(0.0f, 1.0f));
        const float ang = rngRef().range(0.0f, 2.0f * kPi);
        Vec2 pos{center.x + std::cos(ang) * rr, center.y + std::sin(ang) * rr};
        pos.x = clampf(pos.x, field.left() + margin, field.right() - margin);
        pos.y = clampf(pos.y, field.top() + margin, field.bottom() - margin);
        const float jitter = step > 0.0f ? rngRef().range(0.0f, step) : 0.0f;
        meteors_.addRock(index, pos, spec.radius, spec.damage, selfDamage, 0.0f,
                         spec.fallTime, step * static_cast<float>(i) + jitter);
    }

    MissileZone zone;
    zone.owner = index;
    zone.center = center;
    zone.radius = radius;
    zone.left = spread + std::max(0.05f, spec.fallTime) + 0.1f;
    zone.once = spec.repelOnce;
    zone.repelled = false;
    zone.armed = true;
    zone.repelSpeed = std::max(0.0f, spec.repelSpeed);
    missileZones_.push_back(zone);

    // 圈亮起来的那一刻也算一次「到点效果」：走 SkillExpire，音效/震屏复用现成的那条
    Event event;
    event.type = EventType::SkillExpire;
    event.a = fighters_[index].bodyId;
    event.pos = center;
    event.value = radius;
    events_.publish(event);
    log::info("missile cast: fighter " + std::to_string(index) + " x" +
              std::to_string(shots) + " r=" + std::to_string(static_cast<int>(radius)));
}

void Match::updateMissileZones(float dt, Body* bodies[]) {
    for (std::size_t k = 0; k < missileZones_.size();) {
        MissileZone& zone = missileZones_[k];
        zone.left -= dt;
        if (zone.left <= 0.0f) {
            missileZones_.erase(missileZones_.begin() + static_cast<std::ptrdiff_t>(k));
            continue;
        }
        ++k;

        const int owner = zone.owner;
        if (owner < 0 || owner >= count_ || !fighters_[owner].alive ||
            bodies[owner] == nullptr) {
            continue;
        }
        const Vec2 delta = bodies[owner]->pos - zone.center;
        const float dist = lengthOf(delta);
        if (dist > zone.radius) {
            zone.armed = true;  // 已经在圈外：下次进圈才允许再弹（once = false 才用得上）
            continue;
        }
        if (!zone.armed || (zone.once && zone.repelled)) {
            continue;
        }
        Vec2 away = normalized(delta);
        if (lengthSq(away) < 0.5f) {
            away = Vec2{1.0f, 0.0f};
        }
        // 覆盖速度而不是叠加：叠 700 的话下一帧就被物理按 maxSpeed 收掉，弹不出去
        bodies[owner]->vel = away * zone.repelSpeed;
        zone.repelled = true;
        zone.armed = false;

        Event event;
        event.type = EventType::SkillImpact;
        event.a = fighters_[owner].bodyId;
        event.pos = bodies[owner]->pos;
        event.value = 0.0f;
        events_.publish(event);
        log::info("missile repel: fighter " + std::to_string(owner));
    }
}

// ---- 混沌碰撞（ADR-044）：碰撞之后把自己的速度旋转 ±chaosDeg ----
void Match::applyChaos(int bodyId, bool wall) {
    for (int i = 0; i < count_; ++i) {
        Fighter& fighter = fighters_[i];
        if (fighter.bodyId != bodyId || !fighter.alive) {
            continue;
        }
        const bool active = wall ? fighter.chaosWall : fighter.chaosBall;
        if (!active) {
            return;
        }
        Body* body = world_.body(bodyId);
        if (body == nullptr) {
            return;
        }
        const float deg = rngRef().range(-fighter.chaosDeg, fighter.chaosDeg);
        body->vel = rotated(body->vel, degToRad(deg));
        log::info("chaos: fighter " + std::to_string(i) + " deg=" +
                  std::to_string(static_cast<int>(deg)));
        return;
    }
}

void Match::updateMines(float dt, Body* bodies[]) {
    // 点火：只认对手；自己踩上去不炸
    for (Mine& mine : mines_) {
        if (mine.fuse >= 0.0f || mine.owner < 0 || mine.owner >= count_) {
            continue;
        }
        for (int j = 0; j < count_; ++j) {
            if (j == mine.owner || !fighters_[j].alive ||
                fighters_[j].team == fighters_[mine.owner].team) {
                continue;
            }
            if (lengthOf(bodies[j]->pos - mine.pos) <=
                mine.spec.triggerRadius + bodies[j]->radius) {
                mine.fuse = std::max(0.01f, mine.spec.fuse);
                log::info("mine armed: owner " + std::to_string(mine.owner) + " -> " +
                          std::to_string(j));
                break;
            }
        }
    }

    // 引信到点就炸；连锁把邻近的雷的引信改成很短
    for (std::size_t k = 0; k < mines_.size();) {
        if (mines_[k].fuse >= 0.0f) {
            mines_[k].fuse -= dt;
            if (mines_[k].fuse <= 0.0f) {
                explodeMine(mines_[k], bodies);
                mines_.erase(mines_.begin() + static_cast<std::ptrdiff_t>(k));
                continue;
            }
        }
        ++k;
    }
}

void Match::explodeMine(const Mine& mine, Body* bodies[]) {
    if (mine.owner < 0 || mine.owner >= count_) {
        return;
    }
    const int owner = mine.owner;
    for (int j = 0; j < count_; ++j) {
        if (j == owner || !fighters_[j].alive || fighters_[j].team == fighters_[owner].team) {
            continue;
        }
        const float dist = lengthOf(bodies[j]->pos - mine.pos);
        if (dist > mine.spec.blastRadius + bodies[j]->radius) {
            continue;
        }
        deferDamage(fighters_[j].bodyId, mine.spec.damage, true, DamageSource::Skill,
                    fighters_[owner].bodyId);
        Vec2 away = normalized(bodies[j]->pos - mine.pos);
        if (lengthSq(away) < 0.5f) {
            away = Vec2{1.0f, 0.0f};
        }
        bodies[j]->vel = bodies[j]->vel + away * mine.spec.push;
    }

    for (Mine& other : mines_) {
        if (&other == &mine || other.fuse >= 0.0f) {
            continue;
        }
        if (lengthOf(other.pos - mine.pos) <= mine.spec.chainRadius) {
            other.fuse = 0.05f;
        }
    }

    Event event;
    event.type = EventType::SkillImpact;
    event.a = fighters_[owner].bodyId;
    event.pos = mine.pos;
    event.value = mine.spec.blastRadius;
    events_.publish(event);
    log::info("mine blast: owner " + std::to_string(owner) + " at " +
              std::to_string(static_cast<int>(mine.pos.x)) + "," +
              std::to_string(static_cast<int>(mine.pos.y)));
}

bool Match::boomerangBlocked(Vec2 pos, float radius) const {
    const std::vector<Obstacle>& obstacles = arena_.obstacles();
    for (const Obstacle& obstacle : obstacles) {
        if (obstacle.shape == ObstacleShape::Circle) {
            if (lengthOf(pos - obstacle.pos) < radius + obstacle.radius) {
                return true;
            }
            continue;
        }
        const Rect rect{obstacle.pos.x - obstacle.size.x * 0.5f,
                        obstacle.pos.y - obstacle.size.y * 0.5f,
                        obstacle.size.x, obstacle.size.y};
        const Vec2 closest{clampf(pos.x, rect.left(), rect.right()),
                           clampf(pos.y, rect.top(), rect.bottom())};
        if (lengthOf(pos - closest) < radius) {
            return true;
        }
    }
    return false;
}

void Match::updateBoomerang(int index, float dt, Body* bodies[]) {
    Fighter& me = fighters_[index];
    if (!me.boomerangActive) {
        return;
    }
    if (!me.alive) {
        me.boomerangActive = false;
        return;
    }

    const BoomerangDef& spec = me.boomerangSpec;
    const Vec2 selfPos = bodies[index]->pos;
    const float speed = std::max(1.0f, spec.speed);
    float remain = speed * dt;

    while (remain > 0.0f && me.boomerangActive) {
        const float step = std::min(remain, 24.0f);
        remain -= step;
        me.boomerangPos += normalized(me.boomerangVel) * step;

        if (boomerangBlocked(me.boomerangPos, spec.radius)) {
            me.boomerangActive = false;
            log::info("boomerang blocked: fighter " + std::to_string(index));
            return;
        }

        if (me.boomerangOut) {
            me.boomerangLeft -= step;
            if (me.boomerangLeft <= 0.0f) {
                me.boomerangOut = false;
                Vec2 back = normalized(selfPos - me.boomerangPos);
                if (lengthSq(back) < 0.5f) {
                    back = Vec2{-1.0f, 0.0f};
                }
                me.boomerangVel = back * speed;
            }
        } else {
            Vec2 back = normalized(selfPos - me.boomerangPos);
            if (lengthSq(back) > 0.5f) {
                me.boomerangVel = back * speed;
            }
            if (lengthOf(selfPos - me.boomerangPos) <=
                bodies[index]->radius + spec.radius + 6.0f) {
                me.boomerangActive = false;
                me.boomerangBonus = clampf(spec.catchBonus, 0.0f, 4.0f);
                skills_[index].scaleCooldown(me.boomerangSkill,
                                             1.0f - clampf(spec.catchRefund, 0.0f, 1.0f));
                log::info("boomerang catch: fighter " + std::to_string(index));
                return;
            }
        }

        bool& hit = me.boomerangOut ? me.boomerangHitOut : me.boomerangHitBack;
        if (hit) {
            continue;
        }
        for (int j = 0; j < count_; ++j) {
            if (j == index || !fighters_[j].alive || fighters_[j].team == me.team) {
                continue;
            }
            if (lengthOf(bodies[j]->pos - me.boomerangPos) > spec.radius + bodies[j]->radius) {
                continue;
            }
            hit = true;
            const float damage = spec.damage * (1.0f + me.boomerangShotBonus);
            deferDamage(fighters_[j].bodyId, damage, true, DamageSource::Skill, me.bodyId);
            Event event;
            event.type = EventType::SkillImpact;
            event.a = me.bodyId;
            event.pos = me.boomerangPos;
            event.value = spec.radius;
            events_.publish(event);
            if (me.boomerangOut) {
                me.boomerangOut = false;
                Vec2 back = normalized(selfPos - me.boomerangPos);
                if (lengthSq(back) < 0.5f) {
                    back = Vec2{-1.0f, 0.0f};
                }
                me.boomerangVel = back * speed;
            }
            break;
        }
    }
}

void Match::updateAura(float dt, Body* bodies[]) {
    for (int i = 0; i < count_; ++i) {
        Fighter& me = fighters_[i];
        if (!me.alive || !me.auraEnabled) {
            continue;
        }
        bool tick = false;
        if (me.aura.stackInterval > 0.01f) {
            me.auraTick += dt;
            while (me.auraTick >= me.aura.stackInterval) {
                me.auraTick -= me.aura.stackInterval;
                tick = true;
            }
        }
        const int cap = std::max(1, me.statusCap > 0 ? me.statusCap : me.aura.stackMax);
        for (int j = 0; j < count_; ++j) {
            if (j == i || !fighters_[j].alive || fighters_[j].team == me.team) {
                continue;
            }
            if (lengthOf(bodies[j]->pos - bodies[i]->pos) > me.aura.radius + bodies[j]->radius) {
                continue;
            }
            if (me.aura.dps > 0.0f) {
                deferDamage(fighters_[j].bodyId, me.aura.dps * dt, false, DamageSource::Skill,
                            me.bodyId);
            }
            if (tick && fighters_[j].poisonStacks < cap) {
                ++fighters_[j].poisonStacks;
            }
            fighters_[j].poisonLeft = me.aura.stackClear;
            fighters_[j].poisonBy = i;
        }
    }

    updateStatus(dt, bodies);
}

// 状态层（ADR-047）：毒层不只是引爆的弹药。
// 1) 每层持续掉血；2) 中毒期间自己会再长层；3) 余毒结束时按层数溢出成一片毒雾；
// 4) 层数清零的那一刻把受害者身上的「毒主」关系也清掉。
void Match::updateStatus(float dt, Body* bodies[]) {
    for (int i = 0; i < count_; ++i) {
        Fighter& fighter = fighters_[i];
        if (fighter.poisonStacks <= 0 || !fighter.alive) {
            fighter.poisonRegrow = 0.0f;
            fighter.poisonBy = -1;
            continue;
        }
        // 毒主：谁上的毒，就按谁的状态层参数结算
        const int owner = fighter.poisonBy;
        const bool hasOwner = owner >= 0 && owner < count_ && fighters_[owner].statusEnabled;
        if (!hasOwner) {
            continue;
        }
        Fighter& source = fighters_[owner];
        const StatusDef& status = source.status;

        // 1) 每层 DoT：和光环 dps 叠加，不算连击（和光环同一条口径）
        if (status.stackDot > 0.0f) {
            const float damage =
                status.stackDot * static_cast<float>(fighter.poisonStacks) * dt;
            deferDamage(fighter.bodyId, damage, false, DamageSource::Skill, source.bodyId);
        }

        // 2) 自我增殖：中毒期间每 regrowSeconds 秒自己 +1 层（封顶仍是有效上限）
        if (status.regrowSeconds > 0.01f) {
            fighter.poisonRegrow += dt;
            while (fighter.poisonRegrow >= status.regrowSeconds) {
                fighter.poisonRegrow -= status.regrowSeconds;
                const int cap = std::max(1, source.statusCap > 0 ? source.statusCap : status.stackMax);
                if (fighter.poisonStacks < cap) {
                    ++fighter.poisonStacks;
                }
            }
        }
    }

    // 3) 余毒倒计时：离开光环 stackClear 秒后清零，清零那一刻按层数溢出毒雾
    bool inAura[kMaxFighters] = {};
    for (int i = 0; i < count_; ++i) {
        const Fighter& me = fighters_[i];
        if (!me.alive || !me.auraEnabled) {
            continue;
        }
        for (int j = 0; j < count_; ++j) {
            if (j == i || !fighters_[j].alive || fighters_[j].team == me.team) {
                continue;
            }
            if (lengthOf(bodies[j]->pos - bodies[i]->pos) > me.aura.radius + bodies[j]->radius) {
                continue;
            }
            inAura[j] = true;
        }
    }
    for (int i = 0; i < count_; ++i) {
        Fighter& fighter = fighters_[i];
        if (fighter.poisonStacks <= 0 || inAura[i]) {
            continue;
        }
        fighter.poisonLeft = std::max(0.0f, fighter.poisonLeft - dt);
        if (fighter.poisonLeft > 0.0f) {
            continue;
        }
        // 溢出：毒主配了 overflow 才留毒雾；半径随层数长
        const int owner = fighter.poisonBy;
        if (owner >= 0 && owner < count_ && fighters_[owner].statusEnabled) {
            const StatusDef& status = fighters_[owner].status;
            if (status.overflowLife > 0.0f) {
                FieldZone zone;
                zone.owner = owner;
                zone.team = fighters_[owner].team;
                zone.group = -1;   // 状态层溢出的毒雾不算 hazard 的 maxAlive 名额
                zone.pos = bodies[i]->pos;
                zone.radius = status.overflowBaseRadius +
                              status.overflowPerStack * static_cast<float>(fighter.poisonStacks);
                zone.dps = status.overflowDps;
                zone.slowScale = status.overflowSlowScale;
                zone.left = status.overflowLife;
                fields_.push_back(zone);
                log::info("status overflow: fighter " + std::to_string(i) + " stacks=" +
                          std::to_string(fighter.poisonStacks) + " r=" +
                          std::to_string(static_cast<int>(zone.radius)));
            }
        }
        fighter.poisonStacks = 0;
        fighter.poisonRegrow = 0.0f;
        fighter.poisonBy = -1;
    }
}

// 危险物（ADR-048）：区域形态。区域内每秒掉 dps、速度乘 slowScale；到寿命就消失。
void Match::updateFields(float dt, Body* bodies[]) {
    for (std::size_t k = 0; k < fields_.size();) {
        FieldZone& zone = fields_[k];
        if (zone.left > 0.0f) {
            zone.left -= dt;
            if (zone.left <= 0.0f) {
                fields_.erase(fields_.begin() + static_cast<std::ptrdiff_t>(k));
                continue;
            }
        }
        const Fighter& me = fighters_[zone.owner];
        for (int j = 0; j < count_; ++j) {
            Fighter& foe = fighters_[j];
            if (!foe.alive || foe.team == zone.team) {
                continue;
            }
            if (lengthOf(bodies[j]->pos - zone.pos) > zone.radius + bodies[j]->radius) {
                continue;
            }
            if (zone.dps > 0.0f) {
                deferDamage(foe.bodyId, zone.dps * dt, false, DamageSource::Skill, me.bodyId);
            }
            // 减速走统一的限时通道：只缩位移，取更狠的那个
            if (zone.slowScale < 1.0f) {
                foe.statusSlowLeft = std::max(foe.statusSlowLeft, 0.1f);
                foe.statusSlowScale = std::min(foe.statusSlowScale, zone.slowScale);
            }
        }
        ++k;
    }
}

// 危险物（ADR-048）：障碍形态。障碍本体在 Arena 里，这里只管寿命 / 缩圈清场。
// ADR-059 之后它还管「可破坏掩体」：owner = -1 且 hp > 0 的柱子按撞击速度掉血。
void Match::updatePillars(float dt, Body* bodies[]) {
    for (std::size_t k = 0; k < pillars_.size();) {
        Pillar& pillar = pillars_[k];
        // 缩圈把石柱压出场外：Arena 已经把它删了，这里跟着清，不发压碎事件（临时障碍不爆炸）
        if (!arena_.hasObstacle(pillar.obstacleId)) {
            pillars_.erase(pillars_.begin() + static_cast<std::ptrdiff_t>(k));
            continue;
        }
        if (pillar.hitCd > 0.0f) {
            pillar.hitCd = std::max(0.0f, pillar.hitCd - dt);
        }
        // 可破坏掩体：每步看有没有球贴着它，按撞击速度扣血。
        // 不放在撞墙事件里，是因为掩体是立在场地中间的 —— 撞它不会产生 WallBounce。
        if (pillar.hp > 0.0f && pillar.hitCd <= 0.0f) {
            for (int i = 0; i < count_; ++i) {
                if (bodies[i] == nullptr || !fighters_[i].alive) {
                    continue;
                }
                const float reach = pillar.radius + bodies[i]->radius + 6.0f;
                if (lengthOf(bodies[i]->pos - pillar.pos) > reach) {
                    continue;
                }
                const float speed = lengthOf(bodies[i]->vel);
                const float damage = speed * pillar.impactScale;
                // 贴着不动 / 轻轻蹭一下不算撞击：否则球卡在掩体边上会被白磨死。
                if (damage < 1.0f) {
                    continue;
                }
                pillar.hp = std::max(0.0f, pillar.hp - damage);
                pillar.hitCd = 0.12f;
                Event hit;
                hit.type = EventType::SkillImpact;
                hit.a = fighters_[i].bodyId;
                hit.pos = bodies[i]->pos;
                hit.value = 8.0f;
                events_.publish(hit);
                break;   // 一拍只扣一次，两颗球同时压着也不会双倍
            }
        }
        if (pillar.hpMax > 0.0f && pillar.hp <= 0.0f) {
            breakPillarAt(k);
            continue;
        }
        if (pillar.left > 0.0f) {
            pillar.left -= dt;
            if (pillar.left <= 0.0f) {
                arena_.removeObstacle(pillar.obstacleId);
                pillars_.erase(pillars_.begin() + static_cast<std::ptrdiff_t>(k));
                continue;
            }
        }
        ++k;
    }
}

// 拆掉一根柱子 / 一块掩体：拆障碍 + 发压碎事件（沿用石柱那套灰尘与音效）。
void Match::breakPillarAt(std::size_t index) {
    if (index >= pillars_.size()) {
        return;
    }
    const Pillar& pillar = pillars_[index];
    log::info("pillar broken: owner " + std::to_string(pillar.owner) + " at " +
              std::to_string(static_cast<int>(elapsed_)) + "s");
    Event event;
    event.type = EventType::ObstacleCrushed;
    event.a = pillar.obstacleId;
    event.pos = pillar.pos;
    events_.publish(event);
    arena_.removeObstacle(pillar.obstacleId);
    pillars_.erase(pillars_.begin() + static_cast<std::ptrdiff_t>(index));
}

void Match::applyPillarHits(int bodyId, Vec2 contactPos) {
    int victimIndex = -1;
    for (int i = 0; i < count_; ++i) {
        if (fighters_[i].bodyId == bodyId) {
            victimIndex = i;
            break;
        }
    }
    if (victimIndex < 0) {
        return;
    }
    Body* victimBody = world_.body(bodyId);
    if (victimBody == nullptr) {
        return;
    }
    Fighter& victim = fighters_[victimIndex];
    for (std::size_t k = 0; k < pillars_.size();) {
        Pillar& pillar = pillars_[k];
        // 中立掩体（owner < 0）走 updatePillars 那条按速度扣血的路，这里不重复算。
        if (pillar.owner < 0) {
            ++k;
            continue;
        }
        if (pillar.hitCd > 0.0f) {
            ++k;
            continue;
        }
        if (pillar.owner == victimIndex ||
            (pillar.owner >= 0 && fighters_[pillar.owner].team == victim.team)) {
            ++k;
            continue;
        }
        if (lengthOf(victimBody->pos - pillar.pos) > pillar.radius + victimBody->radius + 4.0f) {
            ++k;
            continue;
        }
        if (lengthOf(contactPos - pillar.pos) > pillar.radius + victimBody->radius + 12.0f) {
            ++k;
            continue;
        }
        pillar.hitCd = 0.2f;
        if (pillar.contactDamage > 0.0f) {
            deferDamage(victim.bodyId, pillar.contactDamage, true, DamageSource::Skill,
                        fighters_[pillar.owner].bodyId);
        }
        Event event;
        event.type = EventType::SkillImpact;
        event.a = victim.bodyId;
        event.pos = pillar.pos;
        event.value = pillar.radius;
        events_.publish(event);
        if (pillar.hitsLeft > 0) {
            --pillar.hitsLeft;
            if (pillar.hitsLeft <= 0) {
                breakPillarAt(k);
                continue;
            }
        }
        ++k;
    }
}

// 可破坏掩体（ADR-059）：一条 block 模板落成 Arena 里的动态障碍 + 一条中立 Pillar。
// owner = -1：不属于任何球，谁撞谁出力，没有队友豁免。寿命到了自己塌。
void Match::spawnHazardBlock(int defIndex, Vec2 pos) {
    const std::vector<HazardDef>& defs = hazards_.defs();
    if (defIndex < 0 || defIndex >= static_cast<int>(defs.size())) {
        return;
    }
    const HazardDef& def = defs[static_cast<std::size_t>(defIndex)];
    Obstacle obstacle;
    float footprint = def.radius;
    if (def.width > 0.0f) {
        obstacle.shape = ObstacleShape::Rect;
        obstacle.size = Vec2{std::max(24.0f, def.length), std::max(16.0f, def.width)};
        footprint = 0.5f * std::sqrt(obstacle.size.x * obstacle.size.x +
                                     obstacle.size.y * obstacle.size.y);
    } else {
        obstacle.shape = ObstacleShape::Circle;
        obstacle.radius = std::max(12.0f, def.radius);
        footprint = obstacle.radius;
    }
    obstacle.pos = pos;
    obstacle.restitution = 1.0f;
    const int obstacleId = arena_.addDynamicObstacle(obstacle);

    Pillar pillar;
    pillar.owner = -1;
    pillar.obstacleId = obstacleId;
    pillar.group = 0;
    pillar.pos = pos;
    pillar.radius = footprint;
    pillar.contactDamage = 0.0f;
    pillar.hitsLeft = 0;
    pillar.left = def.activeTime > 0.0f ? def.activeTime : -1.0f;
    pillar.hp = std::max(1.0f, def.hp);
    pillar.hpMax = pillar.hp;
    pillar.impactScale = def.impactScale > 0.0f ? def.impactScale : 0.06f;
    pillars_.push_back(pillar);
    log::info("hazard block: hp=" + std::to_string(static_cast<int>(pillar.hp)) + " at " +
              std::to_string(static_cast<int>(elapsed_)) + "s");
}

// 陨石雨（ADR-059）：一条 meteor 模板转成一轮无主火球。owner = -1 → 砸谁都算环境伤害。
void Match::castHazardMeteor(int defIndex) {
    const std::vector<HazardDef>& defs = hazards_.defs();
    if (defIndex < 0 || defIndex >= static_cast<int>(defs.size())) {
        return;
    }
    const HazardDef& def = defs[static_cast<std::size_t>(defIndex)];
    MeteorDef meteor;
    meteor.enabled = true;
    meteor.count = std::max(1, std::min(def.count, 40));
    // 摊开时间借用 activeTime：内容里写 0 就全部一起落地（看着像一次爆炸，也合法）。
    meteor.spread = std::max(0.0f, def.activeTime);
    meteor.fallTime = std::max(0.15f, def.fallTime);
    meteor.radius = std::max(20.0f, def.radius);
    meteor.damage = std::max(0.0f, def.value);
    meteor.selfHeal = 0.0f;
    meteors_.cast(-1, meteor, arena_.bounds(), rngRef());
    log::info("hazard meteor: rocks=" + std::to_string(meteor.count) + " at " +
              std::to_string(static_cast<int>(elapsed_)) + "s");
}

// 位置互换（ADR-059）：活着的球位置轮转一圈（0 拿 1 的位置，…，最后一个拿 0 的位置）。
// 只换位置不动速度 —— 换速度会立刻产生一堆「凭空出现的高速对撞」，观战看不懂。
void Match::swapFighterPositions() {
    Vec2 saved[kMaxFighters];
    int slots[kMaxFighters];
    int aliveCount = 0;
    for (int i = 0; i < count_; ++i) {
        Body* body = world_.body(fighters_[i].bodyId);
        if (!fighters_[i].alive || body == nullptr) {
            continue;
        }
        slots[aliveCount] = i;
        saved[aliveCount] = body->pos;
        ++aliveCount;
    }
    if (aliveCount < 2) {
        return;
    }
    const Rect field = arena_.bounds();
    for (int s = 0; s < aliveCount; ++s) {
        Body* body = world_.body(fighters_[slots[s]].bodyId);
        if (body == nullptr) {
            continue;
        }
        Vec2 target = saved[(s + 1) % aliveCount];
        // 落点可能被缩圈压到墙外：夹回场地内，宁可偏一点也不能塞进墙里。
        target.x = clampf(target.x, field.left() + body->radius, field.right() - body->radius);
        target.y = clampf(target.y, field.top() + body->radius, field.bottom() - body->radius);
        body->pos = target;
        body->force = Vec2{0.0f, 0.0f};
    }
    Event event;
    event.type = EventType::SkillImpact;
    event.a = -1;
    event.pos = field.center();
    event.value = 120.0f;
    events_.publish(event);
    log::info("hazard swap: " + std::to_string(aliveCount) + " orbs at " +
              std::to_string(static_cast<int>(elapsed_)) + "s");
}

// 范围伤害打掩体（ADR-059）：炮击 / 陨石共用。圆心落在掩体判定半径内就掉血。
void Match::damageBlocksAt(Vec2 at, float radius, float damage) {
    if (damage <= 0.0f) {
        return;
    }
    for (std::size_t k = 0; k < pillars_.size();) {
        Pillar& pillar = pillars_[k];
        if (pillar.hpMax <= 0.0f) {
            ++k;
            continue;
        }
        if (lengthOf(at - pillar.pos) > radius + pillar.radius) {
            ++k;
            continue;
        }
        pillar.hp = std::max(0.0f, pillar.hp - damage);
        if (pillar.hp <= 0.0f) {
            breakPillarAt(k);
            continue;
        }
        ++k;
    }
}

// 铺场（ADR-049）：定时在脚下钉一个地面物；对手踩上去掉血 + 减速，然后这一根被碾掉。
void Match::updatePatches(float dt, Body* bodies[]) {
    for (int i = 0; i < count_; ++i) {
        Fighter& me = fighters_[i];
        if (!me.alive || !me.patchEnabled) {
            continue;
        }
        const float interval = std::max(0.05f, me.patch.interval);
        me.patchTimer -= dt;
        while (me.patchTimer <= 0.0f) {
            me.patchTimer += interval;
            GroundPatch patch;
            patch.owner = i;
            patch.team = me.team;
            patch.pos = bodies[i]->pos;
            patch.radius = me.patch.radius;
            patch.damage = me.patch.damage;
            patch.slowScale = me.patch.slowScale;
            patch.slowSeconds = me.patch.slowSeconds;
            patches_.push_back(patch);
        }
    }

    for (std::size_t k = 0; k < patches_.size();) {
        GroundPatch& patch = patches_[k];
        int crushedBy = -1;
        for (int j = 0; j < count_; ++j) {
            const Fighter& foe = fighters_[j];
            if (!foe.alive || foe.team == patch.team) {
                continue;
            }
            if (lengthOf(bodies[j]->pos - patch.pos) > patch.radius + bodies[j]->radius) {
                continue;
            }
            crushedBy = j;
            break;
        }
        if (crushedBy < 0) {
            ++k;
            continue;
        }
        Fighter& foe = fighters_[crushedBy];
        if (patch.damage > 0.0f) {
            deferDamage(foe.bodyId, patch.damage, true, DamageSource::Skill,
                        fighters_[patch.owner].bodyId);
        }
        if (patch.slowScale < 1.0f) {
            foe.statusSlowLeft = std::max(foe.statusSlowLeft, patch.slowSeconds);
            foe.statusSlowScale = std::min(foe.statusSlowScale, patch.slowScale);
        }
        Event event;
        event.type = EventType::SkillImpact;
        event.a = foe.bodyId;
        event.pos = patch.pos;
        event.value = patch.radius;
        events_.publish(event);
        patches_.erase(patches_.begin() + static_cast<std::ptrdiff_t>(k));
    }
}

// 形态（ADR-050）：距离驱动。进范围就每 tick 打一次贴身伤害，出范围立即退出。
void Match::updateStance(float dt, Body* bodies[]) {
    for (int i = 0; i < count_; ++i) {
        Fighter& me = fighters_[i];
        if (!me.stanceEnabled) {
            continue;
        }
        const int foeIndex = me.alive ? opponentOf(i) : -1;
        if (foeIndex < 0) {
            me.stanceActive = false;
            me.stanceTick = 0.0f;
            continue;
        }
        const float dist = lengthOf(bodies[foeIndex]->pos - bodies[i]->pos);
        const bool active = dist <= me.stance.range;
        if (!active) {
            me.stanceActive = false;
            me.stanceTick = 0.0f;
            continue;
        }
        me.stanceActive = true;
        me.stanceTick -= dt;
        if (me.stanceTick > 0.0f) {
            continue;
        }
        me.stanceTick = std::max(0.1f, me.stance.tickSeconds);
        if (dist > bodies[i]->radius + bodies[foeIndex]->radius + me.stance.touchSlack) {
            continue;
        }
        deferDamage(fighters_[foeIndex].bodyId, me.stance.damage, true, DamageSource::Skill,
                    me.bodyId);
        Event event;
        event.type = EventType::SkillImpact;
        event.a = me.bodyId;
        event.pos = bodies[i]->pos;
        event.value = bodies[i]->radius + me.stance.touchSlack;
        events_.publish(event);
    }
}

// 生成一组 hazard（ADR-048）：solid 进 Arena 当障碍，其余进 fields 当区域。
// maxAlive 按「同一 owner + 同一组配置」计数，超了拆最老的。
void Match::spawnHazards(int index, const std::vector<HazardSpec>& specs, Vec2 at) {
    if (index < 0 || index >= count_) {
        return;
    }
    Fighter& me = fighters_[index];
    for (std::size_t s = 0; s < specs.size(); ++s) {
        const HazardSpec& spec = specs[s];
        const int group = spec.group > 0 ? spec.group : static_cast<int>(s) + 1;
        const int n = std::max(1, std::min(spec.count, 8));
        for (int c = 0; c < n; ++c) {
            Vec2 pos = at;
            if (n > 1 && spec.ringRadius > 0.0f) {
                const float angle = 2.0f * kPi * static_cast<float>(c) / static_cast<float>(n);
                pos = at + fromAngle(angle) * spec.ringRadius;
            }
            // 别把产物生成到墙外：按场地边界夹一下（半径留够）
            const Rect bounds = arena_.bounds();
            const float r = std::max(1.0f, spec.radius);
            pos.x = clampf(pos.x, bounds.left() + r, bounds.right() - r);
            pos.y = clampf(pos.y, bounds.top() + r, bounds.bottom() - r);

            if (spec.solid) {
                int alive = 0;
                int oldest = -1;
                for (std::size_t k = 0; k < pillars_.size(); ++k) {
                    if (pillars_[k].owner != index || pillars_[k].group != group) {
                        continue;
                    }
                    ++alive;
                    if (oldest < 0) {
                        oldest = static_cast<int>(k);
                    }
                }
                if (spec.maxAlive > 0 && alive >= spec.maxAlive && oldest >= 0) {
                    arena_.removeObstacle(pillars_[static_cast<std::size_t>(oldest)].obstacleId);
                    pillars_.erase(pillars_.begin() + oldest);
                }
                Obstacle obstacle;
                obstacle.shape = ObstacleShape::Circle;
                obstacle.pos = pos;
                obstacle.radius = r;
                obstacle.restitution = 0.9f;
                const int obstacleId = arena_.addDynamicObstacle(obstacle);
                Pillar pillar;
                pillar.owner = index;
                pillar.obstacleId = obstacleId;
                pillar.group = group;
                pillar.pos = pos;
                pillar.radius = r;
                pillar.contactDamage = spec.contactDamage;
                pillar.hitsLeft = std::max(0, spec.hitsToBreak);
                pillar.left = spec.life > 0.0f ? spec.life : -1.0f;
                pillars_.push_back(pillar);
                continue;
            }

            int alive = 0;
            int oldest = -1;
            for (std::size_t k = 0; k < fields_.size(); ++k) {
                if (fields_[k].owner != index || fields_[k].group != group) {
                    continue;
                }
                ++alive;
                if (oldest < 0) {
                    oldest = static_cast<int>(k);
                }
            }
            if (spec.maxAlive > 0 && alive >= spec.maxAlive && oldest >= 0) {
                fields_.erase(fields_.begin() + oldest);
            }
            FieldZone zone;
            zone.owner = index;
            zone.team = me.team;
            zone.group = group;
            zone.pos = pos;
            zone.radius = r;
            zone.dps = spec.dps;
            zone.slowScale = spec.slowScale;
            zone.left = spec.life > 0.0f ? spec.life : -1.0f;
            fields_.push_back(zone);
        }
    }

    Event event;
    event.type = EventType::SkillImpact;
    event.a = me.bodyId;
    event.pos = at;
    event.value = specs.empty() ? 0.0f : specs.front().radius;
    events_.publish(event);
    log::info("hazard spawn: fighter " + std::to_string(index) + " specs=" +
              std::to_string(specs.size()) + " pillars=" + std::to_string(pillars_.size()) +
              " zones=" + std::to_string(fields_.size()));
}


// 摘掉一个人身上的定罪标记（ADR-045）。标记是「挂在受害者身上」的，
// 清的时候三份倍率要一起还原，否则减速 / 减伤会残留。
static void clearCondemnMark(Fighter& fighter) {
    fighter.markLeft = 0.0f;
    fighter.markScale = 1.0f;
    fighter.markSlowScale = 1.0f;
    fighter.markDealtScale = 1.0f;
    fighter.markBy = -1;
}

void Match::updateMarks(float dt, Body* bodies[]) {
    // 1) 被动定罪：每步让「最近的 targets 个活着的对手」挂着标记。
    //    被标的人死了 / 被别人挤进前三时，这里会把旧标记摘掉 —— 所以不需要单独的「补位」逻辑。
    for (int i = 0; i < count_; ++i) {
        Fighter& me = fighters_[i];
        if (!me.alive || !me.markEnabled) {
            continue;
        }
        if (me.markLogCd > 0.0f) {
            me.markLogCd = std::max(0.0f, me.markLogCd - dt);
        }
        int chosen[kMaxFighters] = {};
        int chosenCount = 0;
        const int want = std::max(1, std::min(me.markDef.targets, kMaxFighters));
        for (int round = 0; round < want; ++round) {
            int best = -1;
            float bestDist = 0.0f;
            for (int j = 0; j < count_; ++j) {
                if (j == i || !fighters_[j].alive || fighters_[j].team == me.team) {
                    continue;
                }
                bool taken = false;
                for (int c = 0; c < chosenCount; ++c) {
                    if (chosen[c] == j) {
                        taken = true;
                    }
                }
                if (taken) {
                    continue;
                }
                const float dist = lengthOf(bodies[j]->pos - bodies[i]->pos);
                if (best < 0 || dist < bestDist) {
                    best = j;
                    bestDist = dist;
                }
            }
            if (best < 0) {
                break;
            }
            chosen[chosenCount] = best;
            ++chosenCount;
        }

        for (int j = 0; j < count_; ++j) {
            if (j == i || fighters_[j].team == me.team) {
                continue;
            }
            Fighter& victim = fighters_[j];
            bool keep = false;
            for (int c = 0; c < chosenCount; ++c) {
                if (chosen[c] == j) {
                    keep = true;
                }
            }
            if (keep) {
                // 只在「这个人原本没被任何人标」时打一行，并给每个标记者 1 秒节流：
                // FFA 里目标会随距离来回换，不节流会把日志刷爆（8 球实测 20 秒 45 行）。
                if (victim.markLeft <= 0.0f && me.markLogCd <= 0.0f) {
                    me.markLogCd = 1.0f;
                    log::info("condemn: fighter " + std::to_string(i) + " -> " +
                              std::to_string(j));
                }
                victim.markLeft =
                    me.markDef.seconds > 0.0f ? me.markDef.seconds : kMarkForever;
                victim.markScale = me.markDef.damageScale;
                victim.markSlowScale = me.markDef.slowScale;
                victim.markDealtScale = me.markDef.dealtScale;
                victim.markBy = i;
            } else if (victim.markBy == i) {
                clearCondemnMark(victim);
            }
        }
    }

    // 2) 限时款倒计时（kMarkForever 每步减 1/120 秒，永远减不完）
    for (int i = 0; i < count_; ++i) {
        Fighter& fighter = fighters_[i];
        if (fighter.markLeft <= 0.0f) {
            continue;
        }
        fighter.markLeft = std::max(0.0f, fighter.markLeft - dt);
        if (fighter.markLeft <= 0.0f) {
            clearCondemnMark(fighter);
        }
    }

    // 3) 减速：只缩位移（Body.speedScale），vel 本身不动 —— 撞人时按真实速度结算。
    //    两个来源取更狠的那个：定罪标记（常驻）和状态通道（毒雾 / 地面刺 / 满层引爆，限时）。
    for (int i = 0; i < count_; ++i) {
        Fighter& fighter = fighters_[i];
        Body* body = bodies[i];
        if (body == nullptr) {
            continue;
        }
        if (fighter.statusSlowLeft > 0.0f) {
            fighter.statusSlowLeft = std::max(0.0f, fighter.statusSlowLeft - dt);
            if (fighter.statusSlowLeft <= 0.0f) {
                fighter.statusSlowScale = 1.0f;
            }
        }
        float scale = 1.0f;
        if (fighter.markLeft > 0.0f) {
            scale = clampf(fighter.markSlowScale, 0.0f, 1.0f);
        }
        if (fighter.statusSlowLeft > 0.0f) {
            scale = std::min(scale, clampf(fighter.statusSlowScale, 0.0f, 1.0f));
        }
        body->speedScale = scale;
    }
}

void Match::updateStrike(int index, float dt, Body* bodies[]) {
    Fighter& me = fighters_[index];
    if (!me.alive || !me.strikeEnabled) {
        return;
    }
    const int foe = opponentOf(index);
    if (foe < 0) {
        return;
    }

    if (me.strikeWarnLeft > 0.0f) {
        // 跟进只在亮圈后的前 followSeconds 秒内有效（0 = 整段预警都跟着，必砸在落脚点）；
        // 之后预警圈钉在最后位置，对手能跑出去。用「已亮多久」判断，换人 / 连发都不用重置。
        const float followElapsed = std::max(0.0f, me.strike.warnTime - me.strikeWarnLeft);
        if (me.strike.follow && (me.strike.followSeconds <= 0.0f ||
                                 followElapsed < me.strike.followSeconds)) {
            me.strikePos = bodies[foe]->pos;
        }
        me.strikeWarnLeft = std::max(0.0f, me.strikeWarnLeft - dt);
        if (me.strikeWarnLeft <= 0.0f) {
            for (int j = 0; j < count_; ++j) {
                if (j == index || !fighters_[j].alive || fighters_[j].team == me.team) {
                    continue;
                }
                if (lengthOf(bodies[j]->pos - me.strikePos) >
                    me.strike.radius + bodies[j]->radius) {
                    continue;
                }
                deferDamage(fighters_[j].bodyId, me.strike.damage, true, DamageSource::Skill,
                            me.bodyId);
            }
            Event event;
            event.type = EventType::SkillImpact;
            event.a = me.bodyId;
            event.pos = me.strikePos;
            event.value = me.strike.radius;
            events_.publish(event);
            // 主动款由冷却驱动（SkillSystem 里已经进 CD），这里不再自己排下一发
            if (me.strikeSelfTimed) {
                me.strikeTimer = me.strike.interval;
            }
        }
        return;
    }

    // 主动款：预警结束就等下一次 cast，不自己倒数（ADR-045）
    if (!me.strikeSelfTimed) {
        return;
    }

    me.strikeTimer -= dt;
    if (me.strikeTimer > 0.0f) {
        return;
    }
    me.strikeTimer = 0.0f;
    me.strikePos = bodies[foe]->pos;
    me.strikeWarnLeft = me.strike.warnTime;
    log::info("judgment warn: fighter " + std::to_string(index) + " at " +
              std::to_string(static_cast<int>(elapsed_)) + "s");
}

// ---- 接力（车轮战）----

Vec2 Match::pickEntryPos(float radius, Vec2 awayFrom) {
    const Rect field = arena_.bounds();
    if (field.w <= radius * 2.0f || field.h <= radius * 2.0f) {
        return field.center();
    }
    const auto blocked = [this](Vec2 point, float r) {
        for (const Obstacle& obstacle : arena_.obstacles()) {
            if (obstacle.shape == ObstacleShape::Circle) {
                if (lengthOf(point - obstacle.pos) < r + obstacle.radius) {
                    return true;
                }
                continue;
            }
            const Rect rect = obstacle.rect();
            const Vec2 closest{clampf(point.x, rect.left(), rect.right()),
                               clampf(point.y, rect.top(), rect.bottom())};
            if (lengthOf(point - closest) < r) {
                return true;
            }
        }
        return false;
    };

    Rng& rng = rngRef();
    Vec2 best = field.center();
    float bestDist = -1.0f;
    // 拒绝采样 48 次，留「离对手最远」的那个合法点；全不合格就退回场地中心。
    for (int attempt = 0; attempt < 48; ++attempt) {
        const Vec2 point{rng.range(field.left() + radius, field.right() - radius),
                         rng.range(field.top() + radius, field.bottom() - radius)};
        if (!arena_.contains(point, radius) || blocked(point, radius)) {
            continue;
        }
        const float dist = lengthSq(point - awayFrom);
        if (dist > bestDist) {
            bestDist = dist;
            best = point;
        }
    }
    return best;
}

void Match::relayBeginEntry(int index) {
    if (!relay_.enabled || index < 0 || index >= count_ || pack_ == nullptr) {
        return;
    }
    Fighter& fighter = fighters_[index];
    const CharacterDef* def = fighter.def;
    if (def == nullptr) {
        return;
    }
    Body* body = world_.body(fighter.bodyId);
    if (body == nullptr) {
        return;
    }
    const int team = fighter.team;
    if (team < 0 || team >= relay_.teamCount) {
        return;
    }

    // 入场点：离对手最远的合法位置。对手不在场（过场 / 双方同时换人）就按场地中心找。
    Vec2 awayFrom = arena_.bounds().center();
    for (int other = 0; other < relay_.teamCount; ++other) {
        if (other == team || !relayOnFieldAlive(other)) {
            continue;
        }
        const Body* foeBody = world_.body(fighters_[relayOnField(other)].bodyId);
        if (foeBody != nullptr) {
            awayFrom = foeBody->pos;
        }
    }
    const Vec2 spawn = pickEntryPos(def->hitbox.radius, awayFrom);

    // 完整重置：上一场留下的护盾/毒/标记/冰冻/冷却/连击都不带进来（HP 由调用方决定）。
    const int bodyId = fighter.bodyId;
    fighter = Fighter{};
    fighter.bodyId = bodyId;
    fighter.team = team;
    fighter.def = def;
    fighter.hp = def->stats.maxHp;
    fighter.maxHp = def->stats.maxHp;
    fighter.alive = true;
    fighter.baseRadius = def->hitbox.radius;
    fighter.testTarget = def->testTarget;
    fighter.homePos = spawn;
    fighter.stepHpStart = fighter.hp;
    bindSkills(index, *def, *pack_, false);
    // 入场是从存档位瞬移过来的：铺痕来源必须忘掉旧位置，否则这一步会被当成走了 ~10000 px。
    trails_.reseed(index);

    const Vec2 center = arena_.bounds().center();
    Vec2 direction = normalized(center - spawn);
    if (lengthSq(direction) < 0.5f) {
        direction = Vec2{1.0f, 0.0f};
    }

    body->pos = spawn;
    body->vel = def->testTarget ? Vec2{0.0f, 0.0f} : direction * def->stats.startSpeed;
    body->force = Vec2{0.0f, 0.0f};
    body->radius = def->hitbox.radius;
    body->mass = def->stats.mass;
    body->invMass = body->mass > 0.0f ? 1.0f / body->mass : 0.0f;
    body->restitution = def->stats.restitution;
    body->ghost = def->hitbox.ghost;
    body->wallBounceBoost = 0.0f;
    body->wallGain = 0.0f;
    body->speedCap = def->stats.speedCap;
    body->speedScale = 1.0f;
    body->phasePush = 0.0f;
    body->active = true;

    entryGuard_[index] = kRelayEntryGuard;
    relay_.onField[static_cast<std::size_t>(team)] = index;
    relay_.entryLeft[static_cast<std::size_t>(team)] = 0.0f;
    log::info("relay: fighter " + std::to_string(index) + " enters (team " +
              std::to_string(team) + ", round " + std::to_string(relay_.round) + ")");
}

void Match::relayOnDeath(int index) {
    if (!relay_.enabled || index < 0 || index >= count_ || eliminated_[index]) {
        return;
    }
    eliminated_[index] = true;
    const int team = fighters_[index].team;
    if (team < 0 || team >= relay_.teamCount) {
        return;
    }
    if (relay_.remaining[static_cast<std::size_t>(team)] > 0) {
        relay_.remaining[static_cast<std::size_t>(team)] -= 1;
    }
    if (relay_.remaining[static_cast<std::size_t>(team)] > 0 &&
        relay_.next[static_cast<std::size_t>(team)] <
            static_cast<int>(relay_.rosters[static_cast<std::size_t>(team)].size())) {
        relay_.entryLeft[static_cast<std::size_t>(team)] = kRelayEntryDelay;
    }
    log::info("relay: fighter " + std::to_string(index) + " eliminated, team " +
              std::to_string(team) + " has " +
              std::to_string(relay_.remaining[static_cast<std::size_t>(team)]) + " left");
}

void Match::poisonUpdate(float dt) {
    if (phase_ != MatchPhase::Fighting) {
        return;
    }
    const float dps = suddenDpsAt(elapsed_, kPoisonSuddenDeathAt);
    if (dps <= 0.0f) {
        return;
    }
    if (dps > poisonDps_) {
        poisonDps_ = dps;
        log::info("poison: " + std::to_string(static_cast<int>(dps)) + " dps at " +
                  std::to_string(static_cast<int>(elapsed_)) + "s");
    }
    for (int i = 0; i < count_; ++i) {
        if (!fighters_[i].alive) {
            continue;
        }
        // 环境伤害：不计连击、不吃冰冻倍率，和随机事件 / 缩圈同一个来源。
        applyDamage(fighters_[i].bodyId, dps * dt, false, DamageSource::Environment);
    }
}

void Match::relayUpdate(float dt) {
    if (!relay_.enabled || phase_ != MatchPhase::Fighting) {
        return;
    }

    const bool alive0 = relayOnFieldAlive(0);
    const bool alive1 = relayOnFieldAlive(1);
    const bool both = alive0 && alive1;

    if (both) {
        if (!relay_.duelLive) {
            // 新的一场：场次 +1，90s 倒计时和突发伤害都重置。
            relay_.duelLive = true;
            relay_.round += 1;
            relay_.duelElapsed = 0.0f;
            relay_.suddenDps = 0.0f;
        }
        relay_.duelElapsed += dt;
        if (relay_.duelElapsed > kRelaySuddenDeathAt) {
            const float nextDps = suddenDpsAt(relay_.duelElapsed, kRelaySuddenDeathAt);
            if (relay_.suddenDps <= 0.0f) {
                log::info("relay: sudden death on (round " + std::to_string(relay_.round) + ", " +
                          std::to_string(static_cast<int>(nextDps)) + " dps)");
            }
            relay_.suddenDps = nextDps;
            for (int team = 0; team < relay_.teamCount; ++team) {
                const int index = relayOnField(team);
                if (index < 0) {
                    continue;
                }
                applyDamage(fighters_[index].bodyId, relay_.suddenDps * dt, false,
                            DamageSource::Environment);
            }
        }
    } else if (relay_.duelLive) {
        // 本场结束：只结算一次 —— 唯一存活者回 12%，然后清掉上一场双方技能留下的东西。
        relay_.duelLive = false;
        relay_.suddenDps = 0.0f;  // 过场里别继续报 SUDDEN DEATH
        int survivor = -1;
        int survivors = 0;
        for (int team = 0; team < relay_.teamCount; ++team) {
            if (relayOnFieldAlive(team)) {
                survivor = team;
                ++survivors;
            }
        }
        if (survivors == 1 && survivor >= 0) {
            const int index = relayOnField(survivor);
            Fighter& fighter = fighters_[index];
            const float heal = fighter.maxHp * kRelayHealRatio;
            fighter.hp = std::min(fighter.maxHp, fighter.hp + heal);
            log::info("relay: fighter " + std::to_string(index) + " survives with " +
                      std::to_string(static_cast<int>(fighter.hp)) + " hp (+" +
                      std::to_string(static_cast<int>(heal)) + ")");
        }
        relayClearField();
        for (int team = 0; team < relay_.teamCount; ++team) {
            const int dead = relayOnField(team);
            if (dead >= 0 && !fighters_[dead].alive) {
                relayClearDebuffsFrom(dead);
            }
        }
    }

    // 过场倒计时：到点把该队下一个放上场。
    for (int team = 0; team < relay_.teamCount; ++team) {
        float& left = relay_.entryLeft[static_cast<std::size_t>(team)];
        if (left <= 0.0f) {
            continue;
        }
        left -= dt;
        if (left > 0.0f) {
            continue;
        }
        left = 0.0f;
        if (relay_.next[static_cast<std::size_t>(team)] >=
            static_cast<int>(relay_.rosters[static_cast<std::size_t>(team)].size())) {
            continue;
        }
        const int index =
            relay_.rosters[static_cast<std::size_t>(team)]
                          [static_cast<std::size_t>(relay_.next[static_cast<std::size_t>(team)])];
        relay_.next[static_cast<std::size_t>(team)] += 1;
        relayBeginEntry(index);
    }

    // 判负：名单耗尽就算败。剩两队以上（正常只有两队）继续打。
    int liveTeams = 0;
    int winner = -1;
    for (int team = 0; team < relay_.teamCount; ++team) {
        if (relay_.remaining[static_cast<std::size_t>(team)] > 0) {
            ++liveTeams;
            winner = team;
        }
    }
    if (liveTeams <= 1) {
        relayFinish(liveTeams == 1 ? winner : -1);
    }
}

void Match::relayClearField() {
    // 石柱是 arena 里的动态障碍，要逐条拆（不能 clearObstacles，那会把地图障碍一起清了）。
    for (const Pillar& pillar : pillars_) {
        arena_.removeObstacle(pillar.obstacleId);
    }
    pillars_.clear();
    fields_.clear();
    patches_.clear();
    mines_.clear();
    packs_.clear();
    plateShots_.clear();
    missileZones_.clear();
    meteors_.clear();
    trails_.reset();  // 保留铺痕来源，只清掉地上的痕迹
    pendingHits_.clear();
    pendingHeals_.clear();

    // 还在飞的技能：钩锁 / 血管 / 回旋镖 / 落雷预警 / 光束。血管和钩锁可能给两个球
    // 开过「互相透明」，拆之前先恢复，否则下一场这两个 body 会直接穿过去。
    for (int i = 0; i < count_; ++i) {
        Fighter& fighter = fighters_[i];
        if (fighter.hookTethered && fighter.hookTarget >= 0 && fighter.hookTarget < count_ &&
            fighters_[fighter.hookTarget].bodyId >= 0) {
            world_.ignorePair(fighter.bodyId, fighters_[fighter.hookTarget].bodyId, false);
        }
        if (fighter.vesselLinked && fighter.vesselTarget >= 0 && fighter.vesselTarget < count_ &&
            fighters_[fighter.vesselTarget].bodyId >= 0) {
            world_.ignorePair(fighter.bodyId, fighters_[fighter.vesselTarget].bodyId, false);
        }
        fighter.hookFlying = false;
        fighter.hookTethered = false;
        fighter.hookTarget = -1;
        fighter.hookFlightLeft = 0.0f;
        fighter.vesselFlying = false;
        fighter.vesselLinked = false;
        fighter.vesselTarget = -1;
        fighter.vesselFlightLeft = 0.0f;
        fighter.boomerangActive = false;
        fighter.strikeWarnLeft = 0.0f;
        fighter.beamLeft = 0.0f;
        fighter.beamPointCount = 0;
    }
}

void Match::relayClearDebuffsFrom(int deadIndex) {
    if (deadIndex < 0) {
        return;
    }
    for (int i = 0; i < count_; ++i) {
        if (i == deadIndex) {
            continue;
        }
        Fighter& fighter = fighters_[i];
        if (fighter.poisonBy == deadIndex) {
            fighter.poisonStacks = 0;
            fighter.poisonBy = -1;
            fighter.poisonRegrow = 0.0f;
        }
        if (fighter.markBy == deadIndex) {
            fighter.markLeft = 0.0f;
            fighter.markBy = -1;
            fighter.markScale = 1.0f;
            fighter.markSlowScale = 1.0f;
            fighter.markDealtScale = 1.0f;
        }
        fighter.statusSlowLeft = 0.0f;
        fighter.statusSlowScale = 1.0f;
    }
}

void Match::relayFinish(int winnerTeam) {
    if (phase_ != MatchPhase::Fighting) {
        return;
    }
    MatchResult result;
    result.finished = true;
    result.reason = winnerTeam < 0 ? "relay_draw" : "relay";
    if (winnerTeam >= 0 && winnerTeam < relay_.teamCount) {
        int index = relay_.onField[static_cast<std::size_t>(winnerTeam)];
        if (index < 0) {
            const std::vector<int>& roster = relay_.rosters[static_cast<std::size_t>(winnerTeam)];
            index = roster.empty() ? -1 : roster.back();
        }
        if (index >= 0) {
            result.winnerId = fighters_[index].bodyId;
        }
    }
    result_ = result;
    phase_ = MatchPhase::Finished;
    logTestSummary();

    Event event;
    event.type = EventType::RoundEnd;
    event.a = result.winnerId;
    event.value = elapsed_;
    events_.publish(event);

    if (winnerTeam < 0) {
        log::info("relay: match over, draw, rounds " + std::to_string(relay_.round));
    } else {
        log::info("relay: match over, winner team " + std::to_string(winnerTeam) +
                  ", rounds " + std::to_string(relay_.round));
    }
}

} // namespace orbduel
