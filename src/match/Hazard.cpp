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
bool spotFree(const Arena& arena, Vec2 point, float radius, const HazardTarget targets[2],
              float minPlayerDist) {
    if (!arena.contains(point, radius)) {
        return false;
    }
    if (overlapsObstacle(arena, point, radius)) {
        return false;
    }
    for (int i = 0; i < 2; ++i) {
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
}

void HazardSystem::reset(std::uint32_t seed) {
    rng_.reseed(seed != 0 ? static_cast<std::uint64_t>(seed) : 20261124ULL);
    instances_.clear();
    effects_.clear();
    portalGuard_[0] = 0.0f;
    portalGuard_[1] = 0.0f;
    nextAt_.assign(defs_.size(), 0.0f);
    for (std::size_t i = 0; i < defs_.size(); ++i) {
        nextAt_[i] = defs_[i].firstAt;
    }
}

bool HazardSystem::pickSpot(const Arena& arena, float radius, const HazardTarget targets[2],
                            float minPlayerDist, Vec2& out) {
    const Rect field = arena.bounds();
    // 场地已经被缩到放不下这个圆：直接放弃，别把事件塞到墙里。
    if (field.w < radius * 2.0f || field.h < radius * 2.0f) {
        return false;
    }
    for (int attempt = 0; attempt < kPlacementTries; ++attempt) {
        const Vec2 point{rng_.range(field.left(), field.right()),
                         rng_.range(field.top(), field.bottom())};
        if (!spotFree(arena, point, radius, targets, minPlayerDist)) {
            continue;
        }
        out = point;
        return true;
    }
    return false;
}

bool HazardSystem::pickPortalPartner(const Arena& arena, const HazardDef& def,
                                     const HazardTarget targets[2], Vec2 entrance, Vec2& out) {
    const float base = std::max(def.pairDist, def.radius * 2.5f);
    for (int attempt = 0; attempt < kPlacementTries; ++attempt) {
        const float angle = rng_.range(0.0f, 2.0f * kPi);
        const float dist = base * rng_.range(0.85f, 1.15f);
        const Vec2 point = entrance + fromAngle(angle) * dist;
        if (!spotFree(arena, point, def.radius, targets, 0.0f)) {
            continue;
        }
        out = point;
        return true;
    }
    return false;
}

void HazardSystem::setKindEnabled(HazardKind kind, bool enabled) {
    const std::size_t index = static_cast<std::size_t>(kind);
    if (index < std::size(kindEnabled_)) {
        kindEnabled_[index] = enabled;
    }
}

bool HazardSystem::kindEnabled(HazardKind kind) const {
    const std::size_t index = static_cast<std::size_t>(kind);
    return index < std::size(kindEnabled_) ? kindEnabled_[index] : false;
}

void HazardSystem::spawn(int defIndex, const Arena& arena, const HazardTarget targets[2]) {
    const HazardDef& def = defs_[static_cast<std::size_t>(defIndex)];
    if (!def.enabled || !kindEnabled(def.kind)) {
        return;
    }

    HazardInstance instance;
    instance.defIndex = defIndex;
    instance.phase = HazardPhase::Warning;
    instance.timer = def.warnTime;

    if (!pickSpot(arena, def.radius, targets, def.minPlayerDist, instance.pos)) {
        // 抽不到就跳过这一拍，不硬塞。缩圈缩到一定程度以后这是常态。
        return;
    }

    if (def.kind == HazardKind::Portal) {
        Vec2 partner{};
        if (!pickPortalPartner(arena, def, targets, instance.pos, partner)) {
            // 成对的门缺一半没有意义，两个一起放弃。
            return;
        }
        instance.partner = partner;
        instance.hasPartner = true;
    }

    instances_.push_back(instance);
}

void HazardSystem::update(float dt, float elapsed, const Arena& arena,
                          const HazardTarget targets[2]) {
    effects_.clear();
    for (float& guard : portalGuard_) {
        if (guard > 0.0f) {
            guard = std::max(0.0f, guard - dt);
        }
    }
    if (defs_.empty()) {
        return;
    }

    // 1) 到点生成。抽不到位置也算「这一拍用掉了」，等下一个 interval。
    for (std::size_t i = 0; i < defs_.size(); ++i) {
        const HazardDef& def = defs_[i];
        if (elapsed + 1e-4f < nextAt_[i]) {
            continue;
        }

        int aliveCount = 0;
        for (const HazardInstance& instance : instances_) {
            if (instance.defIndex == static_cast<int>(i)) {
                ++aliveCount;
            }
        }
        if (aliveCount < def.maxAlive) {
            spawn(static_cast<int>(i), arena, targets);
        }

        // 按时间轴推进，不累积：8x 倍速下一帧跨过好几拍也只补一个。
        nextAt_[i] = def.interval > 0.0f ? elapsed + def.interval : 1.0e9f;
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

        if (def.kind == HazardKind::ZoneDamage || def.kind == HazardKind::ZoneSlow) {
            for (int t = 0; t < 2; ++t) {
                if (!targets[t].alive) {
                    continue;
                }
                if (lengthOf(targets[t].pos - instance.pos) > def.radius) {
                    continue;
                }
                HazardEffect effect;
                effect.kind = def.kind;
                effect.defIndex = defIndex;
                effect.target = t;
                effect.amount = def.value * dt;
                if (def.kind == HazardKind::ZoneSlow) {
                    // 泥沼：amount 换成减速比例，减速的积分在 Match 那边做
                    effect.amount = clampf(def.factor, 0.0f, 1.0f);
                }
                effects_.push_back(effect);
            }
        } else if (def.kind == HazardKind::Portal) {
            for (int t = 0; t < 2; ++t) {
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
        } else {
            for (int t = 0; t < 2; ++t) {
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
