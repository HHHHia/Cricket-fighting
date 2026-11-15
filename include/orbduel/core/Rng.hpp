#pragma once

// 全项目唯一的随机源（ADR-007）。同一个 seed 必须给出同一个序列，
// 否则 --seed 复现演示、--autotest 回归都失效。

#include <cstdint>

#include "orbduel/core/Types.hpp"

namespace orbduel {

class Rng {
public:
    explicit Rng(std::uint64_t seed = 0x9E3779B97F4A7C15ULL);
    ~Rng() = default;

    // 从另一条随机流的**当前状态**接着跑（不经过 mixSeed）。
    // 旁路模拟、存档续跑这类「从现在这一刻起复制一份」的场景用它；
    // 普通开局仍然用 `Rng(seed)`。注意 `state()` 返回的是原始状态，
    // 直接喂给 `Rng(seed)` 会再打散一次，两条流就不同步了。
    static Rng fromState(std::uint64_t state);

    void reseed(std::uint64_t seed);

    std::uint32_t nextU32();

    // [0, 1)
    float nextFloat();

    // [low, high)
    float range(float low, float high);

    // [lowInclusive, highExclusive)，high 必须 > low
    int rangeInt(int lowInclusive, int highExclusive);

    // 单位圆上均匀分布的方向向量
    Vec2 unitVector();

    std::uint64_t state() const;

private:
    std::uint64_t state_;
};

} // namespace orbduel
