#pragma once

// 技能运行时：冷却、触发条件、修饰器生效。
// 技能只改 Body 的公开字段或发事件，不画东西（ARCHITECTURE §8）。
//
// 注意：TriggerKind / ModifierOp 的权威定义在 content/DataModel.hpp，
// 这里只使用、不重复定义（否则两个头文件一起 include 会冲突）。

#include <string>
#include <vector>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/core/Event.hpp"
#include "orbduel/core/Types.hpp"

namespace orbduel {

class Body;
class EventBus;
class Rng;
struct SkillDef;

struct SkillState {
    const SkillDef* def = nullptr;
    float cooldownLeft = 0.0f;
    float activeLeft = 0.0f;
    bool active = false;

    // 蓄力冲刺（def->charge.enabled 时才使用）
    bool charging = false;
    float chargeLeft = 0.0f;
    Vec2 aimDir{1.0f, 0.0f};   // 当前锁定方向，已含抖动，虚线与冲出都用它
    float ramLeft = 0.0f;      // > 0 表示「冲出后还能造成一次重击」的窗口
    float aimNoise = 0.0f;     // 当前抖动角（度）：插值出来的，不是每帧随机
    float aimNoiseTarget = 0.0f;
    float aimNoiseTimer = 0.0f;
    int casts = 0;             // 本局已经放出去几次，索敌精度随它提升

    // 原地前摇（slam / beam）：这段时间速度被清零，朝向仍跟着对手
    bool winding = false;
    float windupLeft = 0.0f;

    // 万向天引（def->omnipull.enabled 时才使用）
    float pullLeft = 0.0f;     // > 0 = 正在吸；倒数到 0 就炸
    float pullRadius = 0.0f;   // 本次吸力半径（施放瞬间按时间成长锁定）
    float pullAccel = 0.0f;
    float pullDpsEdge = 0.0f;
    float pullDpsCenter = 0.0f;
    float blastRadius = 0.0f;
    float blastDamage = 0.0f;
    bool blastPending = false;
};

// 吸力场的运行时参数：Match 拿它施加向心加速度 + 场内持续伤害。
struct PullField {
    float radius = 0.0f;
    float accel = 0.0f;      // 已含「质量放大」的话由施加方决定，这里只是数据里的值
    float dpsEdge = 0.0f;    // 边缘每秒伤害
    float dpsCenter = 0.0f;  // 中心每秒伤害（按距离线性插值）
};

class SkillSystem {
public:
    SkillSystem();
    ~SkillSystem() = default;

    void reset();

    // 绑定到一个 body 上，skills 指向内容包里已经校验过的 SkillDef。
    void attach(int bodyId, const std::vector<const SkillDef*>& skills);

    // 每步调用：递减冷却、推进持续时间、检查自动触发。
    // enemy 只用于蓄力时锁定方向；rng 只用于锁定抖动（铁律 6：不许 rand()）。
    void update(float dt, float hpRatio, Body& self, const Body& enemy, Rng& rng, EventBus& events);

    // 事件驱动的触发（on_hit / on_hit_by / on_wall_bounce）。
    void onEvent(const Event& event, Body& self, EventBus& events);

    // 被撞击：正在蓄力的技能立即作废并进 CD（不看这一下掉没掉血）。
    // 前摇（slam / beam）不在这里断——碰撞不该取消前摇，只有眩晕会（interruptWinding）。
    void interruptCharge();

    // 眩晕专用：把正在前摇的技能也掐掉并进 CD（ADR-047：崩地只被眩晕断）。
    void interruptWinding();

    // 疫爆门槛（ADR-047）：场上有毒层才允许放。Match 每步先算好，再调 update()。
    void setDetonateReady(bool ready);

    // 冲刺窗口内的第一次撞击：消费掉，并通过 outScale 返回额外伤害系数。
    bool consumeRam(float& outScale);

    // 万向天引正在吸时填充本次的半径/加速度/场内 DPS。
    bool pullField(PullField& out) const;

    // 万向天引进行中：自己无敌 / 被动失效 / 整对不吃撞击伤害。
    bool invulnerable() const;
    bool suppressesPassive() const;
    bool omnipullActive() const;

    // 吸力结束的那一步取走爆炸参数；只返回一次。
    bool consumeBlast(float& radius, float& damage);

    // 刚放出去的是「铺痕技能」时取走它的定义；只返回一次（Match 拿去在地上铺一块）。
    bool consumeTrailCast(const SkillDef*& out);

    // 刚放出去的是「天降火球」时取走它的定义；只返回一次（Match 拿去排一轮火雨）。
    bool consumeMeteorCast(const SkillDef*& out);

    // 刚放出去的是「钩锁」时取走它的定义；只返回一次（Match 拿去甩钩子）。
    bool consumeHookCast(const SkillDef*& out);

    // 刚放出去的是主动块（siphon / slam / beam / mine / boomerang / detonate / mark）时
    // 取走定义与施放方向；只返回一次。一个角色最多 1 个主动，所以单槽够用。
    bool consumeCast(const SkillDef*& out, Vec2& dir);

    // 刚放出去的技能带 shield 修饰器时取走它；只返回一次（护盾存在 Fighter 里）。
    bool consumeShieldCast(const ModifierDef*& out);

    // 按比例缩短某个技能当前的冷却（钩锁打空时减半）。factor 钳在 [0, 1]。
    void scaleCooldown(const SkillDef* def, float factor);

    // 清空所有技能的冷却（减 CD 拾取物用）。只清 cooldownLeft，正在进行的施放不动。
    void resetCooldowns();

    const std::vector<SkillState>& states() const;
    int bodyId() const;

private:
    void cast(int slot, Body& self, EventBus& events);
    void release(int slot, Body& self, EventBus& events);
    Vec2 aimAt(const Body& self, const Body& enemy, float aimLag) const;
    static float learnProgress(int casts, int steps);

    std::vector<SkillState> states_;
    int bodyId_ = -1;
    // 当前对手（每步由 update() 更新）。只有「事件触发的定向技能」用得上：
    // Event 里只有自己的身体，算不出该朝谁放（on_hit_by 的光束反射就靠它）。
    const Body* enemy_ = nullptr;
    // 疫爆门槛：只有场上有毒层时才放（见 setDetonateReady）
    bool detonateReady_ = true;
    float elapsed_ = 0.0f;   // 本局技能时钟，成长曲线按它算（和 Match 的 elapsed 同步）
    // 刚放出去的铺痕技能（待 Match 取走）；只保留最近一次
    const SkillDef* trailCastPending_ = nullptr;
    // 刚放出去的火雨技能（待 Match 取走）；只保留最近一次
    const SkillDef* meteorCastPending_ = nullptr;
    // 刚放出去的钩锁技能（待 Match 取走）；只保留最近一次
    const SkillDef* hookCastPending_ = nullptr;
    // 刚放出去的主动块技能（待 Match 取走）+ 施放方向；只保留最近一次
    const SkillDef* castPending_ = nullptr;
    Vec2 castDir_{1.0f, 0.0f};
    // 刚放出去的 shield 修饰器（待 Match 取走）；只保留最近一次
    const ModifierDef* shieldPending_ = nullptr;
};

} // namespace orbduel
