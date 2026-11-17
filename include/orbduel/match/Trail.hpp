#pragma once

// 地面痕迹（冰面这类）：只管「场上还剩几块、每块到什么时候、谁踩在上面」。
// 速度修正、冰冻累积由 Match 每步读查询结果自己施加 —— 和 hazards 的泥沼同一个分工，
// 这里**不改 Body**。
//
// 不变量（match 契约）：
//   1. 痕迹的增删只发生在 TrailField 内部；Match 只读 patches()
//   2. 判定一律是圆：圆心距离 ≤ 痕迹半径 + 身体半径
//   3. 每块痕迹的参数整份拷贝自铺它的技能，所以两个技能的痕迹可以共存
//   4. 生命期按「对局时间 / growthSeconds」线性成长；life = 0 表示**永久存在**
//   5. 数量上限**按来源（技能）算**，不同技能的痕迹互不挤占

#include <vector>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/core/Types.hpp"
#include "orbduel/match/Limits.hpp"

namespace orbduel {

class Body;
struct SkillDef;

// 一块痕迹。
struct TrailPatch {
    Vec2 pos{};
    float radius = 0.0f;   // 单块半径
    float life = 0.0f;     // 生成时的生命期（已按时间成长）；0 = 永久
    float left = 0.0f;     // 剩余生命期，≤ 0 就移除（永久痕迹不递减，逻辑不读）
    float age = 0.0f;      // 已存在多久（渲染淡入用，逻辑不读）
    int owner = 0;         // 0 / 1：谁铺的
    int source = 0;        // 铺它的来源在本角色来源表里的下标（同技能共享一个上限）
    bool permanent = false;
    TrailDef spec{};       // 这块痕迹的参数整份副本
};

class TrailField {
public:
    static constexpr int kMaxSources = 4;  // 一个角色最多几个铺痕技能

    // 清空痕迹与所有铺痕来源（Match::setup 用）。
    void clear();

    // 重开一局：保留来源，清空痕迹（Match::reset 用）。
    void reset();

    // 绑定一个铺痕技能（传 SkillDef* 而不是 TrailDef，这样 cast 时能按指针找回来源）；
    // 同一个角色最多 kMaxSources 个，超了忽略并打日志。
    void attachSource(int owner, const SkillDef* skill);

    // 让这个 owner 的铺痕来源忘掉上一帧位置（接力入场用）：否则从存档位瞬移到
    // 出生点的位移会被当成「走了一万像素」，一次铺出几百块痕迹。
    void reseed(int owner);

    // 每步：寿命递减、按移动距离铺被动痕迹（spacing > 0 的来源）。
    // bodies 按 [0, bodyCount) 对齐 Match 的球序号；多余的表项不看。
    void update(float dt, float elapsed, const Body* const* bodies, int bodyCount);

    // 施放主动技能：在 pos 铺一块（参数来自 skill->trail；找不到来源就忽略）。
    void castPatch(int owner, Vec2 pos, float elapsed, const SkillDef* skill);

    // 谁踩在上面：selfClaim=true 找自己铺的，false 找对手铺的；
    // 多块重叠时取「对自己最有利 / 对对手最不利」的那一块（加速取最大、减速取最小）。
    const TrailPatch* covering(int owner, Vec2 pos, float bodyRadius, bool selfClaim) const;

    const std::vector<TrailPatch>& patches() const { return patches_; }

private:
    struct Source {
        const SkillDef* skill = nullptr;
        Vec2 last{};
        float accum = 0.0f;
        bool seeded = false;  // 上一次位置是否已记录
    };

    static float growthOf(float elapsed, float seconds);
    float lifetimeAt(const TrailDef& def, float elapsed) const;
    int findSource(int owner, const SkillDef* skill) const;
    void push(int owner, int source, Vec2 pos, float elapsed, const TrailDef& def);

    std::vector<Source> sources_[kMaxFighters];
    std::vector<TrailPatch> patches_;
};

} // namespace orbduel
