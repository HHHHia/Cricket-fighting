#pragma once

// 地图随机事件：炮击区（zone_damage）/ 泥沼（zone_slow）/ 传送门（portal）/
// 拾取物（pickup）/ 弹射板（launcher）。
//
// 数据（HazardDef）只有「模板」：什么时候、多大、多少伤害。位置每次运行时抽样，
// 用的是**独立的 Rng**，不吃物理 / 技能那条随机流 —— 所以同 seed 的物理回归数字不变
// （ADR-023，和菜单背景球 ADR-020 是同一个理由）。
//
// 职责边界：
//   - 本类只管「什么时候在哪生成什么」和「谁现在站在里面」；
//   - 伤害一律由 Match 走 applyDamage() 结算，传送由 Match 改 Body.pos，拾取由 Match 施加修饰器；
//   - 不 include SDL、不做 IO、不知道 HP 是什么。

#include <cstddef>
#include <cstdint>
#include <vector>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/core/Rng.hpp"
#include "orbduel/core/Types.hpp"

namespace orbduel {

class Arena;

enum class HazardPhase {
    Idle = 0,  // 还没到出现时间（生成时直接进 Warning，这个状态只做占位）
    Warning,   // 预警中：画得出来，但不生效
    Active,    // 生效中
};

struct HazardInstance {
    int defIndex = -1;   // 指向 HazardSystem::defs() 的下标
    HazardPhase phase = HazardPhase::Warning;
    Vec2 pos{};          // 主位置（portal 的入口）
    Vec2 partner{};      // 仅 portal：出口
    bool hasPartner = false;
    float timer = 0.0f;  // 当前阶段剩余秒数
    float age = 0.0f;    // 从生成到现在（秒）：只给绘制做进场 / 呼吸 / 波纹流动
    // 仅 launcher：本实例的弹射方向（弧度）。内容没写 angle 时按「指向场地中心」算一次并存在这里，
    // 免得每帧重算导致板子方向抖动。
    float angle = 0.0f;
    // 仅 zone_damage（炮击）：落地那一次是否已经结算过。结算只做一次，
    // activeTime 剩下的时间留给画面演冲击波。
    bool fired = false;
    // 仅 portal：每个球上一帧是否已经在门里。只处理「刚进去」那一下，
    // 否则停在门口不动的球会被两门无限来回弹（测过，真的会）。
    bool inside[2] = {false, false};
};

// 每个固定步结算出来的一条效果，由 Match 消费。
struct HazardEffect {
    HazardKind kind = HazardKind::ZoneDamage;
    int defIndex = -1;
    int target = -1;       // 受害者下标 0 / 1
    float amount = 0.0f;   // zone_damage：这一次的伤害；zone_slow：factor；pickup：数值
    Vec2 to{};             // 仅 portal：落点
    // 速度类效果。replaceVel = true 时 vel 是「覆盖后的速度」（launcher）；
    // false 时 vel 是「叠加的增量」（zone_damage 的击退）。
    Vec2 vel{};
    bool replaceVel = false;
};

// 判定用的目标快照，避免 HazardSystem 直接依赖 physics::Body。
struct HazardTarget {
    Vec2 pos{};
    float radius = 0.0f;
    bool alive = false;
};

class HazardSystem {
public:
    HazardSystem() = default;
    ~HazardSystem() = default;

    HazardSystem(const HazardSystem&) = delete;
    HazardSystem& operator=(const HazardSystem&) = delete;

    // 挂上地图的模板；不调用 apply() 之前什么都不做。
    void configure(const std::vector<HazardDef>& defs);

    // 重开一局：清空实例、重置时间轴、用 seed 重排随机序列。
    // 种子由 Match 从本局随机源的状态派生（所以 --seed 也管事件位置），0 表示用固定兜底种子。
    void reset(std::uint32_t seed);

    // 每个固定步调用一次：到点生成 → 推进阶段 → 结算 → 回收。effects() 只保留本步结果。
    void update(float dt, float elapsed, const Arena& arena, const HazardTarget targets[2]);

    // 按 kind 群开关（设置页将来接这里）。内容级的单条开关是 HazardDef::enabled。
    void setKindEnabled(HazardKind kind, bool enabled);
    bool kindEnabled(HazardKind kind) const;

    const std::vector<HazardDef>& defs() const { return defs_; }
    const std::vector<HazardInstance>& instances() const { return instances_; }
    const std::vector<HazardEffect>& effects() const { return effects_; }

private:
    // 在场地里抽一个「放得下、不压障碍、离两个球都够远」的点。
    bool pickSpot(const Arena& arena, float radius, const HazardTarget targets[2],
                  float minPlayerDist, Vec2& out);
    // portal 的第二个门：离入口 pairDist 上下 15% 以内，同样要是合法点。
    bool pickPortalPartner(const Arena& arena, const HazardDef& def, const HazardTarget targets[2],
                           Vec2 entrance, Vec2& out);

    void spawn(int defIndex, const Arena& arena, const HazardTarget targets[2]);

    std::vector<HazardDef> defs_;
    std::vector<HazardInstance> instances_;
    std::vector<HazardEffect> effects_;
    std::vector<float> nextAt_;            // 每个模板的下一次出现时间（对局秒）
    Rng rng_{20261124ULL};                 // 独立随机序列：只给位置抽样用
    float portalGuard_[2] = {0.0f, 0.0f};  // 刚传完的球短暂不再触发传送
    // 按 kind 的开关，下标 = static_cast<std::size_t>(HazardKind)，默认全开
    bool kindEnabled_[kHazardKindCount] = {true, true, true, true, true};
};

} // namespace orbduel
