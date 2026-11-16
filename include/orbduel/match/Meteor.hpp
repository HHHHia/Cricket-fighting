#pragma once

// 天降火球（陨火天降）：只管「天上还有几颗、什么时候落地、落在哪」。
// 伤害与回血由 Match 每步读 landed() 自己结算 —— 和 TrailField 同一个分工，这里**不改 Body、不改 HP**。
//
// 不变量（match 契约）：
//   1. 火球的增删只发生在 MeteorField 内部；Match 只读 rocks() / landed()
//   2. 落点在施放那一刻一次性抽定（用 Match 的 rng），之后不再变 —— 火球不追人
//   3. 判定一律是圆：落点距离 ≤ 火球半径 + 身体半径
//   4. landed() 每步清空，只保留「这一步刚落地」的那几颗（结算与火星用）
//   5. 落点允许压在障碍上：火球从天上掉，障碍不挡（ADR-034）

#include <vector>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/core/Types.hpp"

namespace orbduel {

class Rng;

// 一颗火球。
struct MeteorRock {
    Vec2 pos{};           // 落点
    float radius = 0.0f;  // 判定半径
    float damage = 0.0f;  // 砸中对手的伤害
    float selfDamage = 0.0f; // 砸中施法者自己的伤害（导弹用；火雨恒为 0）
    float selfHeal = 0.0f;
    float fall = 0.0f;    // 总下落时间（渲染按 1 - left/fall 算进度）
    float left = 0.0f;    // 距离落地还有多久；> fall 表示还在排队、天上还没出现
    int owner = 0;        // 0 / 1：谁放的
};

class MeteorField {
public:
    // 清空全部火球（Match::setup / reset 用）。
    void clear();

    // 施放一轮火雨：撒 def.count 颗，落点在整个场地内均匀抽样，
    // `spread` 秒内按顺序错开。rng 用 Match 那条流，同一个 seed 可复现。
    void cast(int owner, const MeteorDef& def, const Rect& field, Rng& rng);

    // 手动排一颗（ADR-044 的导弹弹幕用）：落点、判定、伤害、自伤、自回、下落时长、延迟
    // 全由调用方给。cast() 内部也走它，所以火雨的老行为不变。
    void addRock(int owner, Vec2 pos, float radius, float damage, float selfDamage,
                 float selfHeal, float fall, float delay);

    // 每步推进：左移倒计时，把本步落地的挪进 landed()。
    void update(float dt);

    const std::vector<MeteorRock>& rocks() const { return rocks_; }
    const std::vector<MeteorRock>& landed() const { return landed_; }

private:
    std::vector<MeteorRock> rocks_;
    std::vector<MeteorRock> landed_;
};

} // namespace orbduel
