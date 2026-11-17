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

// 回旋镖的预判延迟（秒）：和钩锁 / 血管同一套「对手速度 × 延迟」的回推。
constexpr float kBoomerangAimLag = 0.12f;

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
    detonateReady_ = true;
    trailCastPending_ = nullptr;
    meteorCastPending_ = nullptr;
    hookCastPending_ = nullptr;
    castPending_ = nullptr;
    castDir_ = Vec2{1.0f, 0.0f};
    shieldPending_ = nullptr;
}

void SkillSystem::attach(int bodyId, const std::vector<const SkillDef*>& skills) {
    bodyId_ = bodyId;
    elapsed_ = 0.0f;
    detonateReady_ = true;
    trailCastPending_ = nullptr;
    meteorCastPending_ = nullptr;
    hookCastPending_ = nullptr;
    castPending_ = nullptr;
    castDir_ = Vec2{1.0f, 0.0f};
    shieldPending_ = nullptr;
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

    enemy_ = &enemy;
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

        if (state.winding) {
            // 原地前摇：速度清零（和蓄力同一套观感），光束每步重新瞄准
            state.windupLeft -= dt;
            self.vel = Vec2{0.0f, 0.0f};
            if (state.def->beam.enabled) {
                state.aimDir = aimAt(self, enemy, 0.1f);
            }
            if (state.windupLeft <= 0.0f) {
                state.winding = false;
                cast(static_cast<int>(i), self, events);
            }
            continue;
        }

        // 被动地雷（ADR-044）：没有施放动作，到点直接走 cast()，世界效果仍由 Match 结算。
        // 周期直接用 trigger.cooldown（观战型不需要新的 interval 字段）。
        if (state.def->mine.enabled && state.def->trigger.kind == TriggerKind::Passive) {
            if (state.cooldownLeft <= 0.0f) {
                cast(static_cast<int>(i), self, events);
            }
            continue;
        }

        if (state.cooldownLeft > 0.0f || state.def->trigger.kind != TriggerKind::Cooldown) {
            continue;
        }

        // 疫爆：场上没有任何毒层就不放。冷却保持 0，等对手进光环的下一帧再爆（ADR-047）。
        // 「有没有毒」只有 Match 知道（层数挂在受害者身上），所以开关由它每步塞进来。
        if (state.def->detonate.enabled && !detonateReady_) {
            continue;
        }

        // 血管：只有 castRange 内有活着的对手才发。没人在射程里就空过这一步，
        // 冷却保持 0，等对手靠近的下一帧再发（观战型不能等玩家按键）。
        if (state.def->vessel.enabled &&
            lengthOf(enemy.pos - self.pos) > state.def->vessel.castRange) {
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

        // 崩地 / 贯穿光束：先原地站 windup 秒，时间到了才走 cast 那一套（pending 由 Match 取走）
        if (state.def->slam.enabled || state.def->beam.enabled) {
            const float windup = state.def->slam.enabled ? state.def->slam.windup
                                                         : state.def->beam.windup;
            if (windup <= 0.0f) {
                cast(static_cast<int>(i), self, events);
                continue;
            }
            state.winding = true;
            state.windupLeft = windup;
            state.aimDir = aimAt(self, enemy, 0.1f);
            self.vel = Vec2{0.0f, 0.0f};
            log::info("windup start: " + state.def->id);
            continue;
        }

        // 回旋镖这类「没有前摇、冷却一到就扔」的主动：aimDir 从来没被赋过值，
        // 出手方向会永远停在初值 (+x)。这里在出手前用同一套索敌重算一次（ADR-047 的猎手修复）。
        if (state.def->boomerang.enabled) {
            state.aimDir = aimAt(self, enemy, kBoomerangAimLag);
        }

        if (!state.def->charge.enabled) {
            cast(static_cast<int>(i), self, events);
            continue;
        }

        // 原地蓄力：只清一次速度，StallGuard 的吸力照样能把它推走（按设计保留）。
        // `mobile` 的蓄力不清速度：球带着惯性边滑边蓄，冲刺方向仍是释放那一帧的瞄准方向。
        const ChargeDef& charge = state.def->charge;
        state.charging = true;
        state.chargeLeft = charge.duration +
                           (charge.durationMin - charge.duration) *
                               learnProgress(state.casts, charge.durationLearningCasts);
        state.aimNoise = 0.0f;
        state.aimNoiseTarget = 0.0f;
        state.aimNoiseTimer = 0.0f;
        state.aimDir = aimAt(self, enemy, charge.aimLag);
        if (!charge.mobile) {
            self.vel = Vec2{0.0f, 0.0f};
        }
        log::info("charge start: " + state.def->id +
                  " speed=" + std::to_string(static_cast<int>(lengthOf(self.vel))));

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
        if (state.def == nullptr) {
            continue;
        }
        if (!state.charging) {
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

void SkillSystem::interruptWinding() {
    for (SkillState& state : states_) {
        if (state.def == nullptr || !state.winding) {
            continue;
        }
        state.winding = false;
        state.windupLeft = 0.0f;
        state.cooldownLeft = std::max(0.25f, state.def->trigger.cooldown);
        log::info("windup interrupted: " + state.def->id);
    }
}

void SkillSystem::setDetonateReady(bool ready) { detonateReady_ = ready; }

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

bool SkillSystem::consumeHookCast(const SkillDef*& out) {
    if (hookCastPending_ == nullptr) {
        return false;
    }
    out = hookCastPending_;
    hookCastPending_ = nullptr;
    return true;
}

bool SkillSystem::consumeCast(const SkillDef*& out, Vec2& dir) {
    if (castPending_ == nullptr) {
        return false;
    }
    out = castPending_;
    dir = castDir_;
    castPending_ = nullptr;
    return true;
}

bool SkillSystem::consumeShieldCast(const ModifierDef*& out) {
    if (shieldPending_ == nullptr) {
        return false;
    }
    out = shieldPending_;
    shieldPending_ = nullptr;
    return true;
}

void SkillSystem::scaleCooldown(const SkillDef* def, float factor) {
    if (def == nullptr) {
        return;
    }
    const float keep = clampf(factor, 0.0f, 1.0f);
    for (SkillState& state : states_) {
        if (state.def == def) {
            state.cooldownLeft *= keep;
        }
    }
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

    // 事件触发的光束（on_hit_by 的「反射」）没有前摇流程，没人给它算过方向；
    // Event 里只有自己的身体，所以用 update() 记下的对手补一次。
    if (state.def->beam.enabled &&
        (state.def->trigger.kind == TriggerKind::OnHit ||
         state.def->trigger.kind == TriggerKind::OnHitBy) &&
        enemy_ != nullptr) {
        state.aimDir = aimAt(self, *enemy_, 0.0f);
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
        if (modifier.op == ModifierOp::Shield) {
            // 护盾点数与时限存在 Fighter 里，等 Match 取走
            shieldPending_ = &modifier;
            appliedAny = true;
        }
        // 其余原语（lifesteal / slow_field / teleport / resize / bounce_boost）
        // 需要 Match 的上下文，MVP 先留空，下一步接（见 docs/STATUS.md）。
    }

    state.cooldownLeft = std::max(0.25f, state.def->trigger.cooldown);
    state.active = true;
    state.activeLeft = 0.25f;

    // 铺痕技能：把定义挂起来，等 Match 在场上铺一块（不在这里改世界）。
    // 光束的灼烧带由 Match 沿光束铺，不走这条「脚下铺一块」。
    if (state.def->trail.enabled && !state.def->beam.enabled) {
        trailCastPending_ = state.def;
    }

    // 主动块（虹吸 / 血管 / 崩地 / 光束 / 布雷 / 回旋镖 / 疫爆 / 定罪 / 导弹 / 落雷）：挂起来，等 Match 结算
    const bool activeBlock = state.def->siphon.enabled || state.def->vessel.enabled ||
                             state.def->slam.enabled ||
                             state.def->beam.enabled || state.def->mine.enabled ||
                             state.def->boomerang.enabled || state.def->detonate.enabled ||
                             state.def->mark.enabled || state.def->missile.enabled ||
                             state.def->strike.enabled;
    if (activeBlock) {
        castPending_ = state.def;
        castDir_ = state.aimDir;
    }

    // 火雨技能：同样挂起来，等 Match 把一整轮火球排进 MeteorField
    if (state.def->meteor.enabled) {
        meteorCastPending_ = state.def;
    }

    // 钩锁：挂起来，等 Match 从自己身上甩出钩头（飞行、拉拽、眩晕都在 Match 里）
    if (state.def->hook.enabled) {
        hookCastPending_ = state.def;
    }

    Event event;
    event.type = EventType::SkillCast;
    event.a = bodyId_;
    event.pos = self.pos;
    event.value = static_cast<float>(slot);
    events.publish(event);

    if (!appliedAny && !state.def->charge.enabled && !state.def->trail.enabled &&
        !state.def->meteor.enabled && !state.def->hook.enabled && !activeBlock) {
        static std::set<std::string> warned;
        if (warned.insert(state.def->id).second) {
            log::warn("skill '" + state.def->id + "' 的原语在 MVP 里还没实现");
        }
    }
}

void SkillSystem::onEvent(const Event& event, Body& self, EventBus& events) {
    if (event.type != EventType::Hit) {
        return;
    }
    // 球-球相撞是**双向**的：两个球都撞了对方、也都被对方撞。World 的 Hit 事件只是随手
    // 定了个 a / b（按球序号），把它当「谁是攻击者」会让 1 号位永远不触发 on_hit_by、
    // 2 号位永远不触发 on_hit —— 镜像局（同一角色对同一角色）就成了序号决定胜负。
    // 所以这里只判「我在不在这次相撞里」，on_hit / on_hit_by 都按这个口径触发。
    if (event.a != bodyId_ && event.b != bodyId_) {
        return;
    }
    for (std::size_t i = 0; i < states_.size(); ++i) {
        SkillState& state = states_[i];
        if (state.def == nullptr) {
            continue;
        }
        const TriggerKind kind = state.def->trigger.kind;
        if (kind != TriggerKind::OnHit && kind != TriggerKind::OnHitBy) {
            continue;
        }
        if (state.cooldownLeft > 0.0f) {
            continue;
        }
        cast(static_cast<int>(i), self, events);
    }
}

const std::vector<SkillState>& SkillSystem::states() const { return states_; }
int SkillSystem::bodyId() const { return bodyId_; }

} // namespace orbduel
