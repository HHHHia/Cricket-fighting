#include "orbduel/match/Trail.hpp"

#include <algorithm>

#include "orbduel/core/Log.hpp"
#include "orbduel/physics/World.hpp"

namespace orbduel {

namespace {

// 和 Match / SkillSystem 同一套成长口径：线性 0 → 1
float growth01(float elapsed, float seconds) {
    if (seconds <= 0.01f) {
        return 1.0f;
    }
    return clampf(elapsed / seconds, 0.0f, 1.0f);
}

} // namespace

void TrailField::clear() {
    for (auto& list : sources_) {
        list.clear();
    }
    patches_.clear();
}

void TrailField::reset() {
    patches_.clear();
    for (auto& list : sources_) {
        for (Source& source : list) {
            source.last = Vec2{};
            source.accum = 0.0f;
            source.seeded = false;
        }
    }
}

void TrailField::attachSource(int owner, const SkillDef* skill) {
    if (owner < 0 || owner >= kMaxFighters || skill == nullptr || !skill->trail.enabled) {
        return;
    }
    std::vector<Source>& list = sources_[owner];
    if (static_cast<int>(list.size()) >= kMaxSources) {
        log::warn("角色 " + std::to_string(owner) + " 的铺痕技能超过 " +
                  std::to_string(kMaxSources) + " 个，多出来的被忽略");
        return;
    }
    Source source;
    source.skill = skill;
    list.push_back(source);
}

void TrailField::reseed(int owner) {
    if (owner < 0 || owner >= kMaxFighters) {
        return;
    }
    for (Source& source : sources_[owner]) {
        source.seeded = false;
        source.accum = 0.0f;
        source.last = Vec2{};
    }
}

void TrailField::update(float dt, float elapsed, const Body* const* bodies, int bodyCount) {
    // 1. 寿命：永久痕迹（life = 0）不减
    for (TrailPatch& patch : patches_) {
        patch.age += dt;
        if (!patch.permanent) {
            patch.left -= dt;
        }
    }
    patches_.erase(std::remove_if(patches_.begin(), patches_.end(),
                                  [](const TrailPatch& patch) {
                                      return !patch.permanent && patch.left <= 0.0f;
                                  }),
                   patches_.end());

    // 2. 被动铺痕：按移动距离切段，每走满 spacing 铺一块
    const int owners = std::min(bodyCount, kMaxFighters);
    for (int owner = 0; owner < owners; ++owner) {
        const Body* body = bodies[owner];
        if (body == nullptr) {
            continue;
        }
        const int sourceCount = static_cast<int>(sources_[owner].size());
        for (int index = 0; index < sourceCount; ++index) {
            Source& source = sources_[owner][static_cast<std::size_t>(index)];
            if (source.skill == nullptr) {
                continue;
            }
            const TrailDef& def = source.skill->trail;
            if (def.spacing <= 0.01f) {
                continue;
            }
            if (!source.seeded) {
                source.last = body->pos;
                source.seeded = true;
                continue;
            }
            source.accum += lengthOf(body->pos - source.last);
            source.last = body->pos;
            while (source.accum >= def.spacing) {
                source.accum -= def.spacing;
                push(owner, index, body->pos, elapsed, def);
            }
        }
    }
}

void TrailField::castPatch(int owner, Vec2 pos, float elapsed, const SkillDef* skill) {
    if (skill == nullptr || !skill->trail.enabled) {
        return;
    }
    const int source = findSource(owner, skill);
    if (source < 0) {
        return;
    }
    push(owner, source, pos, elapsed, skill->trail);
}

const TrailPatch* TrailField::covering(int owner, Vec2 pos, float bodyRadius,
                                       bool selfClaim) const {
    const TrailPatch* best = nullptr;
    for (const TrailPatch& patch : patches_) {
        // shortcut: 这里按「谁铺的」区分自己/别人的痕迹，团队战要改成按 team 判
        const bool own = patch.owner == owner;
        if (own != selfClaim) {
            continue;
        }
        if (lengthOf(pos - patch.pos) > patch.radius + bodyRadius) {
            continue;
        }
        if (best == nullptr) {
            best = &patch;
            continue;
        }
        // 加速取最猛的那块，减速取最狠的那块
        if (selfClaim) {
            if (patch.spec.selfScale > best->spec.selfScale) {
                best = &patch;
            }
        } else if (patch.spec.foeScale < best->spec.foeScale) {
            best = &patch;
        }
    }
    return best;
}

float TrailField::growthOf(float elapsed, float seconds) {
    return growth01(elapsed, seconds);
}

float TrailField::lifetimeAt(const TrailDef& def, float elapsed) const {
    if (def.life <= 0.0f) {
        return 0.0f;  // 永久
    }
    const float t = growthOf(elapsed, def.growthSeconds);
    return def.life + (def.lifeMax - def.life) * t;
}

int TrailField::findSource(int owner, const SkillDef* skill) const {
    if (owner < 0 || owner >= kMaxFighters) {
        return -1;
    }
    const std::vector<Source>& list = sources_[owner];
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (list[i].skill == skill) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void TrailField::push(int owner, int source, Vec2 pos, float elapsed, const TrailDef& def) {
    TrailPatch patch;
    patch.pos = pos;
    patch.radius = def.radius;
    patch.life = lifetimeAt(def, elapsed);
    patch.permanent = def.life <= 0.0f;
    patch.left = patch.permanent ? 0.0f : patch.life;
    patch.age = 0.0f;
    patch.owner = owner;
    patch.source = source;
    patch.spec = def;
    patches_.push_back(patch);

    // 超上限就拆**同一个来源**里最老的那一块（不同技能的上限互不影响）
    const int cap = std::max(1, def.maxPatches);
    int count = 0;
    for (const TrailPatch& other : patches_) {
        if (other.owner == owner && other.source == source) {
            ++count;
        }
    }
    while (count > cap) {
        for (auto it = patches_.begin(); it != patches_.end(); ++it) {
            if (it->owner == owner && it->source == source) {
                patches_.erase(it);
                --count;
                break;
            }
        }
    }
}

} // namespace orbduel
