#include "orbduel/match/Skill.hpp"

#include <algorithm>
#include <set>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/core/Event.hpp"
#include "orbduel/core/Log.hpp"
#include "orbduel/core/Rng.hpp"
#include "orbduel/physics/Body.hpp"

namespace orbduel {

namespace {

// 冲出后还能造成重击的窗口：够穿过一次场地，撞一次就结束
constexpr float kRamWindow = 1.2f;

// 虚线抖动是低频噪声：每 0.5 s 换一个目标角度，再用 0.35 s 插值过去，
// 这样线是「慢慢飘」而不是每帧乱跳。
constexpr float kAimNoiseSeconds = 0.5f;
constexpr float kAimSmoothSeconds = 0.35f;

// 成长曲线：对局时间 / 时长，线性 0 → 1。黑洞的伤害/范围/时长都按它长。
float growthByTime(float elapsed, float seconds) {
    if (seconds <= 0.01f) {
        return 1.0f;
    }
    return clampf(elapsed / seconds, 0.0f, 1.0f);
}

} // namespace

SkillSystem::SkillSystem() = default;

void SkillSystem::reset() {
    states_.clear();
    bodyId_ = -1;
    elapsed_ = 0.0f;
    trailCastPending_ = nullptr;
    meteorCastPending_ = nullptr;
}

void SkillSystem::attach(int bodyId, const std::vector<const SkillDef*>& skills) {
    bodyId_ = bodyId;
    elapsed_ = 0.0f;
    trailCastPending_ = nullptr;
    meteorCastPending_ = nullptr;
    states_.clear();
    for (const SkillDef* def : skills) {
        if (def == nullptr) {
            continue;
        }
        SkillState state;
        state.def = def;
        state.cooldownLeft = def->trigger.cooldown > 0.0f ? def->trigger.cooldown : 1.0f;
        states_.push_back(state);
    }
}

void SkillSystem::update(float dt,
                         float hpRatio,
                         Body& self,
                         const Body& enemy,
                         Rng& rng,
                         EventBus& events) {
    (void)hpRatio;

    elapsed_ += dt;

    for (std::size_t i = 0; i < states_.size(); ++i) {
        SkillState& state = states_[i];
        if (state.def == nullptr) {
            continue;
        }

        state.cooldownLeft = std::max(0.0f, state.cooldownLeft - dt);
        if (state.active) {
            state.activeLeft -= dt;
            if (state.activeLeft <= 0.0f) {
                state.active = false;
            }
        }
        if (state.ramLeft > 0.0f) {
            state.ramLeft = std::max(0.0f, state.ramLeft - dt);
        }

        // 万向天引：正在吸就只推进倒计时；吸完的那一步挂上爆炸，再从那一刻开始算冷却
        if (state.pullLeft > 0.0f) {
            state.pullLeft -= dt;
            if (state.pullLeft <= 0.0f) {
                state.pullLeft = 0.0f;
                state.blastPending = true;
                // 冷却固定用 trigger.cooldown，爆炸之后才开始算
                state.cooldownLeft = state.def->trigger.cooldown;
                log::info("omnipull blast: " + state.def->id);
            }
            continue;
        }

        if (state.charging) {
            // 蓄力中：方向每帧重算，但抖动走低频噪声 + 插值，线是「飘」不是「抖」
            const ChargeDef& charge = state.def->charge;
            const float progress = learnProgress(state.casts, charge.aimLearningCasts);
            const float lag = charge.aimLag + (charge.aimLagMin - charge.aimLag) * progress;
            const float jitter = charge.aimJitterDeg +
                                 (charge.aimJitterMinDeg - charge.aimJitterDeg) * progress;

            state.aimNoiseTimer -= dt;
            if (state.aimNoiseTimer <= 0.0f) {
                state.aimNoiseTarget = jitter > 0.0f ? rng.range(-jitter, jitter) : 0.0f;
                state.aimNoiseTimer = kAimNoiseSeconds;
            }
            const float blend = clampf(dt / kAimSmoothSeconds, 0.0f, 1.0f);
            state.aimNoise += (state.aimNoiseTarget - state.aimNoise) * blend;

            state.aimDir = rotated(aimAt(self, enemy, lag), degToRad(state.aimNoise));
            state.chargeLeft -= dt;
            if (state.chargeLeft <= 0.0f) {
                release(static_cast<int>(i), self, events);
            }
            continue;
        }

        if (state.cooldownLeft > 0.0f || state.def->trigger.kind != TriggerKind::Cooldown) {
            continue;
        }

        if (state.def->omnipull.enabled) {
            // 万向天引：按对局时间锁定本次的半径/时长/伤害，冷却等炸完再进
            const OmnipullDef& pull = state.def->omnipull;
            const float progress = growthByTime(elapsed_, pull.growthSeconds);
            state.pullRadius = pull.rangeFrom + (pull.rangeTo - pull.rangeFrom) * progress;
            state.pullAccel = pull.accel;
            state.pullDpsEdge = pull.dpsEdge;
            state.pullDpsCenter = pull.dpsCenter;
            state.pullLeft = pull.durationFrom + (pull.durationTo - pull.durationFrom) * progress;
            state.blastRadius = state.pullRadius;
            state.blastDamage = pull.damageFrom + (pull.damageTo - pull.damageFrom) * progress;
            state.active = true;
            state.activeLeft = state.pullLeft;

            Event event;
            event.type = EventType::SkillCast;
            event.a = bodyId_;
            event.pos = self.pos;
            event.value = static_cast<float>(i);
            events.publish(event);
            log::info("omnipull start: " + state.def->id);
            continue;
        }

        if (!state.def->charge.enabled) {
            cast(static_cast<int>(i), self, events);
            continue;
        }

        // 原地蓄力：只清一次速度，StallGuard 的吸力照样能把它推走（按设计保留）
        const ChargeDef& charge = state.def->charge;
        state.charging = true;
        state.chargeLeft = charge.duration +
                           (charge.durationMin - charge.duration) *
                               learnProgress(state.casts, charge.durationLearningCasts);
        state.aimNoise = 0.0f;
        state.aimNoiseTarget = 0.0f;
        state.aimNoiseTimer = 0.0f;
        state.aimDir = aimAt(self, enemy, charge.aimLag);
        self.vel = Vec2{0.0f, 0.0f};
        log::info("charge start: " + state.def->id);

        // 蓄力时间已经缩到 0：当帧就冲出去，不再等
        if (state.chargeLeft <= 0.0f) {
            release(static_cast<int>(i), self, events);
        }
    }
}

// 0 = 第一次放，1 = 已经放够 steps 次
float SkillSystem::learnProgress(int casts, int steps) {
    const int need = steps > 0 ? steps : 1;
    return clampf(static_cast<float>(casts) / static_cast<float>(need), 0.0f, 1.0f);
}

Vec2 SkillSystem::aimAt(const Body& self, const Body& enemy, float aimLag) const {
    // shortcut: 用「敌人速度 × 延迟」回推锁定点，不存历史轨迹；敌人撞墙反弹那一下会偏，
    // 观感上正好是「不会百发百中」。要精确复刻轨迹再改成环形缓冲。
    const Vec2 locked = enemy.pos - enemy.vel * aimLag;

    Vec2 dir = normalized(locked - self.pos);
    if (lengthSq(dir) < 0.5f) {
        dir = normalized(self.vel);
    }
    if (lengthSq(dir) < 0.5f) {
        dir = Vec2{1.0f, 0.0f};
    }
    return dir;
}

void SkillSystem::release(int slot, Body& self, EventBus& events) {
    SkillState& state = states_[static_cast<std::size_t>(slot)];
    state.charging = false;
    state.ramLeft = kRamWindow;
    self.vel = state.aimDir * state.def->charge.releaseSpeed;
    state.casts += 1;   // 放出去一次，下一次锁得更准
    log::info("charge release: " + state.def->id);
    // 冲出也算一次施放：冷却、事件、vfx 都走同一条路
    cast(slot, self, events);
}

void SkillSystem::interruptCharge() {
    for (SkillState& state : states_) {
        if (!state.charging || state.def == nullptr) {
            continue;
        }
        // 放够次数之后就打不断了
        if (state.casts >= state.def->charge.interruptImmuneCasts) {
            continue;
        }
        state.charging = false;
        state.cooldownLeft = std::max(0.25f, state.def->trigger.cooldown);
        log::info("charge interrupted: " + state.def->id);
    }
}

bool SkillSystem::consumeRam(float& outScale) {
    for (SkillState& state : states_) {
        if (state.ramLeft <= 0.0f || state.def == nullptr) {
            continue;
        }
        state.ramLeft = 0.0f;
        outScale = state.def->charge.ramDamageScale;
        return true;
    }
    return false;
}

bool SkillSystem::pullField(PullField& out) const {
    for (const SkillState& state : states_) {
        if (state.pullLeft <= 0.0f || state.def == nullptr) {
            continue;
        }
        out.radius = state.pullRadius;
        out.accel = state.pullAccel;
        out.dpsEdge = state.pullDpsEdge;
        out.dpsCenter = state.pullDpsCenter;
        return true;
    }
    return false;
}

bool SkillSystem::invulnerable() const {
    for (const SkillState& state : states_) {
        if (state.pullLeft > 0.0f && state.def != nullptr && state.def->omnipull.enabled &&
            state.def->omnipull.invincible) {
            return true;
        }
    }
    return false;
}

bool SkillSystem::suppressesPassive() const {
    for (const SkillState& state : states_) {
        if (state.pullLeft > 0.0f && state.def != nullptr && state.def->omnipull.enabled &&
            state.def->omnipull.suppressPassive) {
            return true;
        }
    }
    return false;
}

bool SkillSystem::omnipullActive() const {
    for (const SkillState& state : states_) {
        if (state.pullLeft > 0.0f && state.def != nullptr && state.def->omnipull.enabled) {
            return true;
        }
    }
    return false;
}

bool SkillSystem::consumeBlast(float& radius, float& damage) {
    for (SkillState& state : states_) {
        if (!state.blastPending) {
            continue;
        }
        state.blastPending = false;
        radius = state.blastRadius;
        damage = state.blastDamage;
        return true;
    }
    return false;
}

bool SkillSystem::consumeTrailCast(const SkillDef*& out) {
    if (trailCastPending_ == nullptr) {
        return false;
    }
    out = trailCastPending_;
    trailCastPending_ = nullptr;
    return true;
}

bool SkillSystem::consumeMeteorCast(const SkillDef*& out) {
    if (meteorCastPending_ == nullptr) {
        return false;
    }
    out = meteorCastPending_;
    meteorCastPending_ = nullptr;
    return true;
}

void SkillSystem::resetCooldowns() {
    for (SkillState& state : states_) {
        state.cooldownLeft = 0.0f;
    }
}

void SkillSystem::cast(int slot, Body& self, EventBus& events) {
    if (slot < 0 || slot >= static_cast<int>(states_.size())) {
        return;
    }
    SkillState& state = states_[slot];
    if (state.def == nullptr) {
        return;
    }

    bool appliedAny = false;
    for (const ModifierDef& modifier : state.def->modifiers) {
        if (modifier.op == ModifierOp::AddSpeed) {
            Vec2 direction = normalized(self.vel);
            if (lengthSq(direction) < 1e-4f) {
                direction = Vec2{1.0f, 0.0f};
            }
            self.vel += direction * modifier.value;
            appliedAny = true;
        }
        // 其余原语（shield / lifesteal / slow_field / teleport / resize / bounce_boost）
        // 需要 Match 的上下文，MVP 先留空，下一步接（见 docs/STATUS.md）。
    }

    state.cooldownLeft = std::max(0.25f, state.def->trigger.cooldown);
    state.active = true;
    state.activeLeft = 0.25f;

    // 铺痕技能：把定义挂起来，等 Match 在场上铺一块（不在这里改世界）
    if (state.def->trail.enabled) {
        trailCastPending_ = state.def;
    }

    // 火雨技能：同样挂起来，等 Match 把一整轮火球排进 MeteorField
    if (state.def->meteor.enabled) {
        meteorCastPending_ = state.def;
    }

    Event event;
    event.type = EventType::SkillCast;
    event.a = bodyId_;
    event.pos = self.pos;
    event.value = static_cast<float>(slot);
    events.publish(event);

    if (!appliedAny && !state.def->charge.enabled && !state.def->trail.enabled &&
        !state.def->meteor.enabled) {
        static std::set<std::string> warned;
        if (warned.insert(state.def->id).second) {
            log::warn("skill '" + state.def->id + "' 的原语在 MVP 里还没实现");
        }
    }
}

void SkillSystem::onEvent(const Event& event, Body& self) {
    (void)event;
    (void)self;
    // on_hit / on_hit_by 等事件触发留给下一步；当前只有 Cooldown 生效。
}

const std::vector<SkillState>& SkillSystem::states() const { return states_; }
int SkillSystem::bodyId() const { return bodyId_; }

} // namespace orbduel
