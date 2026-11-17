#include "orbduel/match/Hazard.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include "orbduel/core/Log.hpp"
#include "orbduel/physics/Arena.hpp"

namespace orbduel {

namespace {

// 拒绝采样次数：太少会经常放弃（等于事件不出），太多会每步白跑。
constexpr int kPlacementTries = 48;

// 名额模式下抽到「只出现一次」（interval = 0）的模板时的兜底间隔（秒）。
// 内容里几乎每条都有 interval，这里只是不让下一拍变成 0。
constexpr float kBudgetGap = 12.0f;

// 日志里用的 kind 名（和内容里写的字符串一致，方便和 content/*.json 对着看）。
const char* kindName(HazardKind kind) {
    switch (kind) {
    case HazardKind::ZoneDamage:
        return "zone_damage";
    case HazardKind::ZoneSlow:
        return "zone_slow";
    case HazardKind::Portal:
        return "portal";
    case HazardKind::Pickup:
        return "pickup";
    case HazardKind::Launcher:
        return "launcher";
    case HazardKind::Spike:
        return "spike";
    case HazardKind::Block:
        return "block";
    case HazardKind::Meteor:
        return "meteor";
    case HazardKind::Swap:
        return "swap";
    }
    return "unknown";
}

// 一次性事件：生成那一步就把效果交给 Match，不留在 instances_ 里（没有存续区要画）。
// block 的障碍由 Match 自己管寿命，meteor 交给 MeteorField，swap 立刻换位。
bool instantKind(HazardKind kind) {
    return kind == HazardKind::Block || kind == HazardKind::Meteor || kind == HazardKind::Swap;
}

// 摆放用的外接圆半径：长条按半对角线算，否则 event 可能一半压在墙里。
float footprintOf(const HazardDef& def) {
    if (def.kind != HazardKind::Block) {
        return def.radius;
    }
    const float halfLength = def.width > 0.0f ? def.length * 0.5f : def.radius;
    const float halfWidth = def.width > 0.0f ? def.width * 0.5f : def.radius;
    return std::sqrt(halfLength * halfLength + halfWidth * halfWidth);
}

// 生成位置是否压到障碍：用障碍自己的几何定义判断，和物理/绘制共用一套。
bool overlapsObstacle(const Arena& arena, Vec2 point, float radius) {
    for (const Obstacle& obstacle : arena.obstacles()) {
        if (obstacle.shape == ObstacleShape::Circle) {
            if (lengthOf(point - obstacle.pos) < radius + obstacle.radius) {
                return true;
            }
            continue;
        }
        const Rect rect = obstacle.rect();
        const Vec2 closest{clampf(point.x, rect.left(), rect.right()),
                           clampf(point.y, rect.top(), rect.bottom())};
        if (lengthOf(point - closest) < radius) {
            return true;
        }
    }
    return false;
}

// 合法生成点：完整落在当前场地内、不压障碍、和每个活着的球隔开 minPlayerDist。
bool spotFree(const Arena& arena, Vec2 point, float radius, const HazardTarget* targets,
              int targetCount, float minPlayerDist) {
    if (!arena.contains(point, radius)) {
        return false;
    }
    if (overlapsObstacle(arena, point, radius)) {
        return false;
    }
    for (int i = 0; i < targetCount; ++i) {
        if (!targets[i].alive) {
            continue;
        }
        if (lengthOf(point - targets[i].pos) < minPlayerDist + radius + targets[i].radius) {
            return false;
        }
    }
    return true;
}

} // namespace

void HazardSystem::configure(const std::vector<HazardDef>& defs) {
    defs_ = defs;
    nextAt_.assign(defs_.size(), 0.0f);
    instances_.clear();
    effects_.clear();
    resetBudget();
}

void HazardSystem::reset(std::uint32_t seed) {
    rng_.reseed(seed != 0 ? static_cast<std::uint64_t>(seed) : 20261124ULL);
    instances_.clear();
    effects_.clear();
    for (float& guard : portalGuard_) {
        guard = 0.0f;
    }
    // 顺序要紧：先决定这局关掉哪几类，再排时间轴（时间轴只排活着的模板）。
    rollKindsOff();
    nextAt_.assign(defs_.size(), 0.0f);
    for (std::size_t i = 0; i < defs_.size(); ++i) {
        nextAt_[i] = defs_[i].firstAt * jitterGap(1.0f);
    }
    resetBudget();
}

void HazardSystem::rollKindsOff() {
    for (std::size_t k = 0; k < kHazardKindCount; ++k) {
        liveKind_[k] = settings_.kindEnabled[k];
    }
    randomOffCount_ = 0;
    int live = 0;
    for (std::size_t k = 0; k < kHazardKindCount; ++k) {
        if (liveKind_[k]) {
            ++live;
        }
    }
    // 永远至少留 2 类：全关掉的话「随机事件」名存实亡，看着像功能坏了。
    int budget = std::max(0, std::min(settings_.randomOffKinds, live - 2));
    while (budget > 0) {
        const int pick = rng_.rangeInt(0, live);
        int seen = 0;
        for (std::size_t k = 0; k < kHazardKindCount; ++k) {
            if (!liveKind_[k]) {
                continue;
            }
            if (seen == pick) {
                liveKind_[k] = false;
                --live;
                --budget;
                ++randomOffCount_;
                log::info("hazard kind off this match: " + std::string(kindName(
                              static_cast<HazardKind>(k))));
                break;
            }
            ++seen;
        }
    }
}

float HazardSystem::jitterGap(float gap) {
    if (gap <= 0.0f) {
        return gap;
    }
    // ±25%：固定「第 10 秒整响一次」在观战里太假，抖开之后同一套内容每局节奏都不一样。
    return gap * rng_.range(0.75f, 1.25f);
}

bool HazardSystem::defAllowed(const HazardDef& def) const {
    if (!def.enabled) {
        return false;
    }
    const std::size_t index = static_cast<std::size_t>(def.kind);
    if (index >= kHazardKindCount || !liveKind_[index]) {
        return false;
    }
    if (def.kind == HazardKind::Pickup) {
        const int slot = pickupOpSlot(def.op);
        if (slot >= 0 && slot < static_cast<int>(kPickupOpCount) &&
            !settings_.pickupEnabled[static_cast<std::size_t>(slot)]) {
            return false;
        }
    }
    return true;
}

bool HazardSystem::kindLive(HazardKind kind) const {
    const std::size_t index = static_cast<std::size_t>(kind);
    return index < kHazardKindCount ? liveKind_[index] : false;
}

bool HazardSystem::pickSpot(const Arena& arena, float radius, const HazardTarget* targets,
                            int targetCount, float minPlayerDist, Vec2& out) {
    const Rect field = arena.bounds();
    // 场地已经被缩到放不下这个圆：直接放弃，别把事件塞到墙里。
    if (field.w < radius * 2.0f || field.h < radius * 2.0f) {
        return false;
    }
    for (int attempt = 0; attempt < kPlacementTries; ++attempt) {
        const Vec2 point{rng_.range(field.left(), field.right()),
                         rng_.range(field.top(), field.bottom())};
        if (!spotFree(arena, point, radius, targets, targetCount, minPlayerDist)) {
            continue;
        }
        out = point;
        return true;
    }
    return false;
}

bool HazardSystem::pickPortalPartner(const Arena& arena, const HazardDef& def,
                                     const HazardTarget* targets, int targetCount, Vec2 entrance,
                                     Vec2& out) {
    // 先按内容里的 pairDist 找；场地缩到放不下这么远时依次退到 70% / 45%，
    // 而不是直接放弃整对门 —— 否则缩圈之后传送门就再也不会出现了。
    const float minDist = def.radius * 2.5f;
    const float scales[3] = {1.0f, 0.7f, 0.45f};
    for (float scale : scales) {
        const float base = std::max(def.pairDist * scale, minDist);
        for (int attempt = 0; attempt < kPlacementTries; ++attempt) {
            const float angle = rng_.range(0.0f, 2.0f * kPi);
            const float dist = base * rng_.range(0.85f, 1.15f);
            const Vec2 point = entrance + fromAngle(angle) * dist;
            if (!spotFree(arena, point, def.radius, targets, targetCount, 0.0f)) {
                continue;
            }
            out = point;
            return true;
        }
    }
    return false;
}

bool HazardSystem::pickEdgeSpot(const Arena& arena, const HazardDef& def,
                                const HazardTarget* targets, int targetCount, Vec2& out,
                                Vec2& inward) {
    const Rect field = arena.bounds();
    const float radius = def.radius;
    // 场地缩到装不下一根刺的深度：放弃。
    if (field.w < radius * 2.5f || field.h < radius * 2.5f) {
        return false;
    }
    for (int attempt = 0; attempt < kPlacementTries; ++attempt) {
        // 0=上边 1=右边 2=下边 3=左边。刺尖朝向场地中心，位置贴墙往里缩进一个半径，
        // 这样判定圆正好和墙相切：贴着墙跑的球一定会蹭到。
        // 注意必须整圆在场地内（arena.contains 要求含半径），缩进不到一个半径会被判「出界」。
        const int side = rng_.rangeInt(0, 4);
        Vec2 point{};
        Vec2 dir{};
        const float inset = radius;
        if (side == 0) {
            point = Vec2{rng_.range(field.left() + radius, field.right() - radius),
                         field.top() + inset};
            dir = Vec2{0.0f, 1.0f};
        } else if (side == 1) {
            point = Vec2{field.right() - inset,
                         rng_.range(field.top() + radius, field.bottom() - radius)};
            dir = Vec2{-1.0f, 0.0f};
        } else if (side == 2) {
            point = Vec2{rng_.range(field.left() + radius, field.right() - radius),
                         field.bottom() - inset};
            dir = Vec2{0.0f, -1.0f};
        } else {
            point = Vec2{field.left() + inset,
                         rng_.range(field.top() + radius, field.bottom() - radius)};
            dir = Vec2{1.0f, 0.0f};
        }
        if (!arena.contains(point, radius) || overlapsObstacle(arena, point, radius)) {
            continue;
        }
        bool blocked = false;
        for (int i = 0; i < targetCount; ++i) {
            if (!targets[i].alive) {
                continue;
            }
            if (lengthOf(point - targets[i].pos) <
                def.minPlayerDist + radius + targets[i].radius) {
                blocked = true;
                break;
            }
        }
        if (blocked) {
            continue;
        }
        out = point;
        inward = dir;
        return true;
    }
    return false;
}

void HazardSystem::setSettings(const HazardSettings& settings) {
    settings_ = settings;
    if (settings_.maxPerMatch < 0) {
        settings_.maxPerMatch = 0;
    }
    resetBudget();
}

int HazardSystem::spawnsLeft() const {
    return settings_.maxPerMatch > 0 ? budgetLeft_ : -1;
}

void HazardSystem::resetBudget() {
    budgetLeft_ = settings_.maxPerMatch;
    nextBudgetAt_ = 0.0f;
    // AUTO（名额不限 + 间隔跟内容走）时不走这条拍子，直接按逐模板时间轴。
    if (settings_.maxPerMatch <= 0 && settings_.intervalSec <= 0) {
        return;
    }
    // 第一次出现沿用「启用模板里最早的那个 firstAt」，免得设置一开所有事件都 0 秒开始刷。
    bool found = false;
    for (const HazardDef& def : defs_) {
        if (!defAllowed(def)) {
            continue;
        }
        if (!found || def.firstAt < nextBudgetAt_) {
            nextBudgetAt_ = def.firstAt;
            found = true;
        }
    }
    if (!found) {
        budgetLeft_ = 0;
    }
}

int HazardSystem::pickBudgetDef() {
    // 先按 kind 均匀抽（否则同一种拾取物写三条，抽中它的概率就是别的三倍），
    // 再在该 kind 的模板里均匀抽一条。
    int kinds[kHazardKindCount];
    int kindCount = 0;
    for (std::size_t k = 0; k < kHazardKindCount; ++k) {
        if (!liveKind_[k]) {
            continue;
        }
        for (const HazardDef& def : defs_) {
            if (defAllowed(def) && static_cast<std::size_t>(def.kind) == k) {
                kinds[kindCount++] = static_cast<int>(k);
                break;
            }
        }
    }
    if (kindCount == 0) {
        return -1;
    }
    const int kind = kinds[rng_.rangeInt(0, kindCount)];

    int matches = 0;
    for (const HazardDef& def : defs_) {
        if (defAllowed(def) && static_cast<int>(def.kind) == kind) {
            ++matches;
        }
    }
    if (matches == 0) {
        return -1;
    }
    int pick = rng_.rangeInt(0, matches);
    for (std::size_t i = 0; i < defs_.size(); ++i) {
        if (!defAllowed(defs_[i]) || static_cast<int>(defs_[i].kind) != kind) {
            continue;
        }
        if (pick == 0) {
            return static_cast<int>(i);
        }
        --pick;
    }
    return -1;
}

void HazardSystem::setKindEnabled(HazardKind kind, bool enabled) {
    const std::size_t index = static_cast<std::size_t>(kind);
    if (index < kHazardKindCount) {
        settings_.kindEnabled[index] = enabled;
    }
}

bool HazardSystem::kindEnabled(HazardKind kind) const {
    const std::size_t index = static_cast<std::size_t>(kind);
    return index < kHazardKindCount ? settings_.kindEnabled[index] : false;
}

bool HazardSystem::spawn(int defIndex, const Arena& arena, const HazardTarget* targets,
                         int targetCount) {
    const HazardDef& def = defs_[static_cast<std::size_t>(defIndex)];
    if (!defAllowed(def)) {
        return false;
    }

    // 一次性事件：这一步就把效果交出去，不进 instances_（没有存续区，也不画预警）。
    // block 的警告交给 Match 生成的障碍本身（它会挡路就是最好的警告）；meteor 自己有下落预警；
    // swap 是瞬发，铺预警反而让「换位」变得可躲。
    if (instantKind(def.kind)) {
        if (def.kind == HazardKind::Swap) {
            int alive = 0;
            for (int t = 0; t < targetCount; ++t) {
                if (targets[t].alive) {
                    ++alive;
                }
            }
            if (alive < 2) {
                return false;
            }
        }
        Vec2 point = arena.bounds().center();
        if (def.kind != HazardKind::Swap &&
            !pickSpot(arena, footprintOf(def), targets, targetCount, def.minPlayerDist, point)) {
            return false;
        }
        HazardEffect effect;
        effect.kind = def.kind;
        effect.defIndex = defIndex;
        effect.target = -1;
        effect.to = point;
        effect.amount = def.radius;
        effects_.push_back(effect);
        return true;
    }

    HazardInstance instance;
    instance.defIndex = defIndex;
    instance.phase = HazardPhase::Warning;
    instance.timer = def.warnTime;

    if (def.kind == HazardKind::Spike) {
        if (!pickEdgeSpot(arena, def, targets, targetCount, instance.pos, instance.inward)) {
            return false;
        }
        instances_.push_back(instance);
        return true;
    }

    if (!pickSpot(arena, def.radius, targets, targetCount, def.minPlayerDist, instance.pos)) {
        // 抽不到就跳过这一拍，不硬塞。缩圈缩到一定程度以后这是常态。
        return false;
    }

    if (def.kind == HazardKind::Portal) {
        Vec2 partner{};
        if (!pickPortalPartner(arena, def, targets, targetCount, instance.pos, partner)) {
            // 成对的门缺一半没有意义，两个一起放弃。
            return false;
        }
        instance.partner = partner;
        instance.hasPartner = true;
    }

    if (def.kind == HazardKind::Launcher) {
        if (def.hasAngle) {
            instance.angle = degToRad(def.angle);
        } else {
            // 没写角度：朝场地中心弹，把球从角落推回中场
            const Vec2 toward = arena.bounds().center() - instance.pos;
            instance.angle = lengthOf(toward) > 1.0f ? angleOf(toward) : 0.0f;
        }
    }

    instances_.push_back(instance);
    return true;
}

void HazardSystem::update(float dt, float elapsed, const Arena& arena,
                          const HazardTarget* targets, int targetCount) {
    effects_.clear();
    // 定长表按 kMaxFighters 开，多传的忽略
    const int count = std::min(targetCount, kMaxFighters);
    for (float& guard : portalGuard_) {
        if (guard > 0.0f) {
            guard = std::max(0.0f, guard - dt);
        }
    }
    if (defs_.empty()) {
        return;
    }

    // 1) 到点生成。
    // 「整局一条拍子」有两个来源：名额（maxPerMatch > 0）和手动间隔（intervalSec > 0）。
    // 两个都没设才是逐模板时间轴（AUTO，老行为）。
    const bool beatMode = settings_.intervalSec > 0;
    if (beatMode || settings_.maxPerMatch > 0) {
        // 名额 + 间隔同时设时：间隔决定快慢，名额用完就停；名额 = 0 就是只受间隔限制。
        const bool unlimited = settings_.maxPerMatch <= 0;
        // 抽到哪条由 Rng 决定（kind 间均匀，同 kind 的模板内均匀）。
        // 抽不到合法位置时不占名额，1 秒后再试 —— 否则缩圈后期一个抽不到的拍子会白白吃掉名额。
        if ((unlimited || budgetLeft_ > 0) && elapsed + 1e-4f >= nextBudgetAt_) {
            const int pick = pickBudgetDef();
            if (pick < 0) {
                // 所有 kind 都关了（或内容里一条模板都没有）：别每步重抽，隔一会儿再看。
                budgetLeft_ = 0;
                nextBudgetAt_ = elapsed + kBudgetGap;
            } else {
                const HazardDef& def = defs_[static_cast<std::size_t>(pick)];
                int aliveCount = 0;
                for (const HazardInstance& instance : instances_) {
                    if (instance.defIndex == pick) {
                        ++aliveCount;
                    }
                }
                const bool placed =
                    aliveCount < def.maxAlive && spawn(pick, arena, targets, count);
                if (placed) {
                    if (!unlimited) {
                        --budgetLeft_;
                    }
                    // 下一拍：手动间隔优先，否则用抽到的那条模板自己的 interval。
                    // 两种都抖 ±25%，否则「每 10 秒整一个事件」在观战里听着像节拍器。
                    const float gap = beatMode ? static_cast<float>(settings_.intervalSec)
                                               : (def.interval > 0.0f ? def.interval : kBudgetGap);
                    nextBudgetAt_ = elapsed + jitterGap(gap);
                    const std::string left = unlimited
                                                 ? std::string("unlimited")
                                                 : std::to_string(budgetLeft_) + " left";
                    log::info("hazard spawn: " + std::string(kindName(def.kind)) + " at " +
                              std::to_string(static_cast<int>(elapsed)) + "s (" + left + ")");
                } else {
                    nextBudgetAt_ = elapsed + 1.0f;
                }
            }
        }
    } else {
        // 时间轴模式：每条模板各走各的 firstAt / interval。
        // 抽不到位置也算「这一拍用掉了」，等下一个 interval。
        for (std::size_t i = 0; i < defs_.size(); ++i) {
            const HazardDef& def = defs_[i];
            if (elapsed + 1e-4f < nextAt_[i]) {
                continue;
            }
            // 这局被关掉的 kind / 被关掉的拾取物细分：不生成，但时间轴照样往前走，
            // 否则「关掉一条」会让别的模板一直卡在它前面不刷新。
            if (!defAllowed(def)) {
                nextAt_[i] = def.interval > 0.0f ? elapsed + jitterGap(def.interval) : 1.0e9f;
                continue;
            }

            int aliveCount = 0;
            for (const HazardInstance& instance : instances_) {
                if (instance.defIndex == static_cast<int>(i)) {
                    ++aliveCount;
                }
            }
            if (aliveCount < def.maxAlive) {
                spawn(static_cast<int>(i), arena, targets, count);
            }

            // 按时间轴推进，不累积：8x 倍速下一帧跨过好几拍也只补一个。
            nextAt_[i] = def.interval > 0.0f ? elapsed + jitterGap(def.interval) : 1.0e9f;
        }
    }

    // 2) 推进阶段 + 结算 + 回收。
    for (std::size_t index = 0; index < instances_.size();) {
        HazardInstance& instance = instances_[index];
        const int defIndex = instance.defIndex;
        if (defIndex < 0 || defIndex >= static_cast<int>(defs_.size())) {
            instances_.erase(instances_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }
        const HazardDef& def = defs_[static_cast<std::size_t>(defIndex)];

        instance.age += dt;
        instance.timer -= dt;

        if (instance.phase == HazardPhase::Warning) {
            if (instance.timer <= 0.0f) {
                instance.phase = HazardPhase::Active;
                instance.timer = def.activeTime;
            }
            ++index;
            continue;
        }

        bool consumed = false;

        if (def.kind == HazardKind::ZoneDamage) {
            // 炮击：落地这一帧结算一次，剩下的 activeTime 只留给画面演冲击波。
            // 用 fired 而不是「在 Active 首帧判断」，是因为 8x 倍速下一帧可能跨好几步。
            if (!instance.fired) {
                instance.fired = true;
                for (int t = 0; t < count; ++t) {
                    if (!targets[t].alive) {
                        continue;
                    }
                    const Vec2 delta = targets[t].pos - instance.pos;
                    if (lengthOf(delta) > def.radius + targets[t].radius) {
                        continue;
                    }
                    HazardEffect effect;
                    effect.kind = HazardKind::ZoneDamage;
                    effect.defIndex = defIndex;
                    effect.target = t;
                    effect.amount = def.value;
                    if (def.push > 0.0f) {
                        // 击退方向：远离落点。正好在落点上时给随机方向，别给零向量。
                        const Vec2 dir = lengthOf(delta) > 1.0f
                                             ? normalized(delta)
                                             : fromAngle(rng_.range(0.0f, 2.0f * kPi));
                        effect.vel = dir * def.push;
                    }
                    effects_.push_back(effect);
                }
            }
        } else if (def.kind == HazardKind::ZoneSlow) {
            for (int t = 0; t < count; ++t) {
                if (!targets[t].alive) {
                    continue;
                }
                if (lengthOf(targets[t].pos - instance.pos) > def.radius) {
                    continue;
                }
                HazardEffect effect;
                effect.kind = HazardKind::ZoneSlow;
                effect.defIndex = defIndex;
                effect.target = t;
                // 泥沼：amount 换成减速比例，减速的积分在 Match 那边做
                effect.amount = clampf(def.factor, 0.0f, 1.0f);
                effects_.push_back(effect);
            }
        } else if (def.kind == HazardKind::Portal) {
            for (int t = 0; t < count; ++t) {
                if (!targets[t].alive) {
                    continue;
                }
                // 两个门都算入口：踩哪个都会从另一个出来
                const float touch = def.radius + targets[t].radius;
                const bool inEntrance = lengthOf(targets[t].pos - instance.pos) <= touch;
                const bool inExit = instance.hasPartner &&
                                    lengthOf(targets[t].pos - instance.partner) <= touch;
                const bool inside = inEntrance || inExit;
                const bool wasInside = instance.inside[t];
                instance.inside[t] = inside;
                // 只处理「从外面刚进来」那一下：停在门口不动的球不该被反复传送。
                if (!instance.hasPartner || !inside || wasInside || portalGuard_[t] > 0.0f) {
                    continue;
                }
                Vec2 exitPos = inEntrance ? instance.partner : instance.pos;

                // 出口可能已经被缩圈压到场地外：夹回场地内。宁可偏一点，也不能把球塞进墙里。
                const Rect field = arena.bounds();
                exitPos.x = clampf(exitPos.x, field.left() + targets[t].radius,
                                   field.right() - targets[t].radius);
                exitPos.y = clampf(exitPos.y, field.top() + targets[t].radius,
                                   field.bottom() - targets[t].radius);

                HazardEffect effect;
                effect.kind = HazardKind::Portal;
                effect.defIndex = defIndex;
                effect.target = t;
                effect.to = exitPos;
                effects_.push_back(effect);
                portalGuard_[t] = std::max(0.0f, def.portalGuard);
            }
        } else if (def.kind == HazardKind::Launcher) {
            // 弹射板：存续期间可以先后弹到两个球；同一个球必须「出去再进来」才触发第二次，
            // 否则停在板上不动的球会被每帧弹飞。
            const Vec2 dir = fromAngle(instance.angle);
            for (int t = 0; t < count; ++t) {
                if (!targets[t].alive) {
                    continue;
                }
                const bool inside =
                    lengthOf(targets[t].pos - instance.pos) <= def.radius + targets[t].radius;
                const bool wasInside = instance.inside[t];
                instance.inside[t] = inside;
                if (!inside || wasInside) {
                    continue;
                }
                HazardEffect effect;
                effect.kind = HazardKind::Launcher;
                effect.defIndex = defIndex;
                effect.target = t;
                effect.vel = dir * def.speed;
                effect.replaceVel = true;
                effects_.push_back(effect);
            }
        } else if (def.kind == HazardKind::Spike) {
            // 地刺：扎到一次就整排消失（consumed），伤害在 Match 那边按固定值扣。
            for (int t = 0; t < count; ++t) {
                if (!targets[t].alive) {
                    continue;
                }
                if (lengthOf(targets[t].pos - instance.pos) > def.radius + targets[t].radius) {
                    continue;
                }
                HazardEffect effect;
                effect.kind = HazardKind::Spike;
                effect.defIndex = defIndex;
                effect.target = t;
                effect.amount = def.value;
                effects_.push_back(effect);
                consumed = true;
                break;
            }
        } else {
            for (int t = 0; t < count; ++t) {
                if (!targets[t].alive) {
                    continue;
                }
                if (lengthOf(targets[t].pos - instance.pos) > def.radius + targets[t].radius) {
                    continue;
                }
                HazardEffect effect;
                effect.kind = HazardKind::Pickup;
                effect.defIndex = defIndex;
                effect.target = t;
                effect.amount = def.value;
                effects_.push_back(effect);
                consumed = true;
                break;
            }
        }

        if (consumed || instance.timer <= 0.0f) {
            instances_.erase(instances_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }
        ++index;
    }
}

} // namespace orbduel
