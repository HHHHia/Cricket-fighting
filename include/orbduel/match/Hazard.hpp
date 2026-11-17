#pragma once

// 地图随机事件：炮击区（zone_damage）/ 泥沼（zone_slow）/ 传送门（portal）/
// 拾取物（pickup）/ 弹射板（launcher）/ 地刺（spike）。
//
// 数据（HazardDef）只有「模板」：什么时候、多大、多少伤害。位置每次运行时抽样，
// 用的是**独立的 Rng**，不吃物理 / 技能那条随机流 —— 所以同 seed 的物理回归数字不变
// （ADR-023，和菜单背景球 ADR-020 是同一个理由）。
//
// 两种生成节奏（HazardSettings）：
//   - maxPerMatch = 0 且 intervalSec = 0（默认 AUTO）：每条模板各走各的 firstAt / interval，
//     和加设置之前完全一样；
//   - 其余情况：整局走一条「拍子」，每拍从开着的 kind 里抽一条模板生成，拍距 = intervalSec
//     （设了的话）或抽到的模板自己的 interval。maxPerMatch > 0 时拍子总共只打这么多次，
//     = 0 时只看间隔、整局一直刷。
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
#include "orbduel/match/Limits.hpp"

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
    bool inside[kMaxFighters] = {};
    // 仅 spike：刺尖朝向场地中心的方向（单位向量）。位置在墙上，绘制和判定都靠它摆一排刺。
    Vec2 inward{};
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

    // 运行时设置（EVENTS 页 / 存档）。**必须在 setup() 之前**设：reset() 会按它重排名额。
    // 不调用时是「名额不限 + 间隔 AUTO + 所有 kind 全开」，和加设置之前的行为没有区别。
    void setSettings(const HazardSettings& settings);
    const HazardSettings& settings() const { return settings_; }

    // 重开一局：清空实例、重置时间轴、用 seed 重排随机序列。
    // 种子由 Match 从本局随机源的状态派生（所以 --seed 也管事件位置），0 表示用固定兜底种子。
    void reset(std::uint32_t seed);

    // 每个固定步调用一次：到点生成 → 推进阶段 → 结算 → 回收。effects() 只保留本步结果。
    // targets 按球序号排，只用前 targetCount 个。
    void update(float dt, float elapsed, const Arena& arena, const HazardTarget* targets,
                int targetCount);

    // 按 kind 群开关（= 改 settings().kindEnabled）。内容级的单条开关是 HazardDef::enabled。
    void setKindEnabled(HazardKind kind, bool enabled);
    bool kindEnabled(HazardKind kind) const;

    // 本局实际生效的 kind：用户开关再减去 reset() 时随机关掉的那几类。
    // 生成判定只看它，界面 / 日志也读它 —— 所以「这局没有传送门」是可解释的，不是玄学。
    bool kindLive(HazardKind kind) const;
    int randomOffCount() const { return randomOffCount_; }

    // 本局还剩几个名额（不限时返回 -1）。给 HUD / 调试看。
    int spawnsLeft() const;

    const std::vector<HazardDef>& defs() const { return defs_; }
    const std::vector<HazardInstance>& instances() const { return instances_; }
    const std::vector<HazardEffect>& effects() const { return effects_; }

private:
    // 在场地里抽一个「放得下、不压障碍、离每个球都够远」的点。
    bool pickSpot(const Arena& arena, float radius, const HazardTarget* targets, int targetCount,
                  float minPlayerDist, Vec2& out);
    // portal 的第二个门：离入口 pairDist 上下 15% 以内，同样要是合法点。
    bool pickPortalPartner(const Arena& arena, const HazardDef& def, const HazardTarget* targets,
                           int targetCount, Vec2 entrance, Vec2& out);
    // spike 的落点：沿四条边之一贴墙抽，inward 是刺尖朝向场内的单位向量。
    bool pickEdgeSpot(const Arena& arena, const HazardDef& def, const HazardTarget* targets,
                      int targetCount, Vec2& out, Vec2& inward);

    // 有名额时：从「开着的 kind」里均匀抽一条模板，再在该 kind 的模板里均匀抽一条。
    // 一条都用不了（全关 / 内容里没有）返回 -1，调用方就此停手。
    int pickBudgetDef();
    // 按 settings_ 重排名额与下一次生成时间；reset() 调。
    void resetBudget();

    // 这一步能不能生成这条模板：内容开关 + kind 生效 + 拾取物的细分开关。
    bool defAllowed(const HazardDef& def) const;
    // 每局开局的「随机关掉几类」：从 settings_.kindEnabled 里抽，至少留 2 类。
    void rollKindsOff();
    // 间隔抖动：±25%。观战里「固定第 10 秒响一次」比随机更假。
    float jitterGap(float gap);

    // 返回 true 表示真的生成了一个实例（抽不到位置时返回 false，不占名额）。
    bool spawn(int defIndex, const Arena& arena, const HazardTarget* targets, int targetCount);

    std::vector<HazardDef> defs_;
    std::vector<HazardInstance> instances_;
    std::vector<HazardEffect> effects_;
    std::vector<float> nextAt_;            // 每个模板的下一次出现时间（对局秒）
    Rng rng_{20261124ULL};                 // 独立随机序列：只给位置抽样用
    float portalGuard_[kMaxFighters] = {}; // 刚传完的球短暂不再触发传送
    HazardSettings settings_{};            // 按 kind 开关 + 每局名额
    bool liveKind_[kHazardKindCount] = {true, true, true, true, true, true, true, true, true};
    int randomOffCount_ = 0;               // 本局随机关掉了几类（日志 / HUD 用）
    int budgetLeft_ = 0;                   // 名额还剩几个（settings_.maxPerMatch = 0 时不用）
    float nextBudgetAt_ = 0.0f;            // 有名额时的下一次生成时间（对局秒）
};

} // namespace orbduel
