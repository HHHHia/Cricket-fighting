#pragma once

// 开局旁路模拟：用同样的随机源状态，在内存里把这一整局重跑一遍。
//
// OrbDuel 是确定性的（观战型没有玩家输入、物理固定 1/120 s 步长、随机数只有一条
// `Rng`），所以重跑出来的冠军**就是**这一局的结局。这不是「预测」，是提前看答案。
//
// 同一趟模拟顺手产出一个**会出错的**预测：过程中每秒记一次血量，取
// `t = alpha × 总时长` 那一刻血比例最高的球当猜测。alpha 越小越不准，命中率随
// alpha 单调上升 —— 想要「会猜错的模型」就挑一个 alpha 固定下来（见 STATUS 的标定表）。
//
// 不变量：
//   1. 用 `Rng` 的**副本**跑，绝不推进正式对局那条流
//   2. 不改任何正式对局的状态（独立的 EventBus / Arena / World / Match）
//   3. 只读 lineup / map / pack / hazardSettings，不改它们
//   4. 跑之前把 info 日志静音，跑完恢复（否则一局日志变两份）

#include <cstdint>
#include <vector>

#include "orbduel/content/DataModel.hpp"

namespace orbduel {

class ContentPack;
struct CharacterDef;
struct MapDef;

struct ForecastResult {
    bool valid = false;   // 没跑完（超时 / 阵容非法）就是 false
    int truth = -1;       // 冠军球序号（模拟得出，确定性下与正式对局一致）
    float seconds = 0.0f; // 这一局打了多久
    // 与 run() 传进来的 alphas 一一对应：每个 alpha 视线猜谁（-1 = 那一刻没有活球）。
    // 一次模拟把所有 alpha 都算出来，标定曲线就不用为每个 alpha 重跑一整批。
    std::vector<int> guesses;
};

class Forecast {
public:
    // rngState：正式 `setup()` **之前**的 `rng.state()`。旁路用
    // `Rng::fromState()` 从这份状态接着跑（不能用 `Rng(state)`，那会再 mixSeed 一次）。
    // alphas：要评估的视线比例，每个 ∈ (0, 1]；1.0 等于直接看结局。
    ForecastResult run(const std::vector<const CharacterDef*>& lineup, const MapDef& map,
                       const ContentPack& pack, std::uint64_t rngState,
                       const HazardSettings& hazardSettings, const std::vector<float>& alphas);
};

} // namespace orbduel
