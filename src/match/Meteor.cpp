#include "orbduel/match/Meteor.hpp"

#include <algorithm>

#include "orbduel/core/Rng.hpp"

namespace orbduel {

void MeteorField::clear() {
    rocks_.clear();
    landed_.clear();
}

void MeteorField::cast(int owner, const MeteorDef& def, const Rect& field, Rng& rng) {
    if (def.count < 1 || field.w <= 1.0f || field.h <= 1.0f) {
        return;
    }

    const int count = def.count;
    const float spread = std::max(0.0f, def.spread);
    // 每颗之间的间隔：spread 秒均匀撒完。spread = 0 时全部同一帧落地。
    const float step = count > 1 ? spread / static_cast<float>(count) : 0.0f;

    for (int i = 0; i < count; ++i) {
        MeteorRock rock;
        // 落点：整个场地均匀撒。留出半径，免得一大半砸在墙外。
        const float margin = std::min(def.radius, std::min(field.w, field.h) * 0.5f);
        rock.pos = Vec2{rng.range(field.left() + margin, field.right() - margin),
                        rng.range(field.top() + margin, field.bottom() - margin)};
        rock.radius = def.radius;
        rock.damage = def.damage;
        rock.selfDamage = 0.0f;
        rock.selfHeal = def.selfHeal;
        rock.fall = std::max(0.05f, def.fallTime);
        rock.owner = owner;
        // 排队时间在 [i*step, (i+1)*step) 内抖动，避免 20 颗排成一条匀速传送带
        const float jitter = step > 0.0f ? rng.range(0.0f, step) : 0.0f;
        rock.left = rock.fall + step * static_cast<float>(i) + jitter;
        rocks_.push_back(rock);
    }
}

void MeteorField::addRock(int owner, Vec2 pos, float radius, float damage, float selfDamage,
                          float selfHeal, float fall, float delay) {
    MeteorRock rock;
    rock.owner = owner;
    rock.pos = pos;
    rock.radius = std::max(0.0f, radius);
    rock.damage = std::max(0.0f, damage);
    rock.selfDamage = std::max(0.0f, selfDamage);
    rock.selfHeal = std::max(0.0f, selfHeal);
    rock.fall = std::max(0.05f, fall);
    rock.left = rock.fall + std::max(0.0f, delay);
    rocks_.push_back(rock);
}

void MeteorField::update(float dt) {
    landed_.clear();
    for (MeteorRock& rock : rocks_) {
        rock.left -= dt;
        if (rock.left <= 0.0f) {
            landed_.push_back(rock);
        }
    }
    if (landed_.empty()) {
        return;
    }
    rocks_.erase(std::remove_if(rocks_.begin(), rocks_.end(),
                                [](const MeteorRock& rock) { return rock.left <= 0.0f; }),
                 rocks_.end());
}

} // namespace orbduel
