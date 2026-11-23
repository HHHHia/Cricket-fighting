#pragma once

// 赔率（ADR-062 阶段 1）：纯函数，只接收参数。
// 不读文件、不碰 Match / Wallet / BetBook；公式见 docs/BETTING_MODE.md §5 §6。
//
// 约定：
//   - 概率 p 用 [0,1] 的小数，赔率用十进制（1.9 = 押 1 赢回 1.9，含本金）；
//   - 任何非法参数（NaN / inf / 负数）都返回 0 或钳到安全值，不抛异常、不写日志。

namespace orbduel {

// 赛中赔率的参数。初值见设计稿 §5.2；调参只改这里或调用方传进来的副本。
struct OddsParams {
    float vig = 0.05f;             // 抽水
    float kHp = 0.55f;             // 血量差权重
    float kTime = 0.20f;           // 局势随时间的权重
    float expectedSeconds = 55.0f; // 预期对局时长
    float minProbability = 0.02f;  // 概率下限
    float maxProbability = 0.98f;  // 概率上限
};

// 抽水后的赔率：1 / (p * (1 + vig))。p <= 0 / 非法 → 0。
float oddsFromProbability(float p, float vig);

// 从赔率反解隐含概率：1 / (odds * (1 + vig))。给保费和校验用。
float impliedProbability(float odds, float vig);

// 赛中概率：d = hp0/maxHp0 - hp1/maxHp1；t = clamp(elapsed/expectedSeconds, 0, 1)；
// raw = 0.5 + kHp*d + kTime*d*t；最后钳到 [minProbability, maxProbability]。
float liveProbability(float hp0, float maxHp0, float hp1, float maxHp1,
                      float elapsed, const OddsParams& params = {});

// 保险精算保费：(1 - p) * 0.5 * stake * (1 + vig)。
float insurancePremium(float probability, float stake, float vig);

// 全押能押多少：先付保费，剩下的当注金 —— 注金 + 保费(注金) = cash，解出来
// cash / (1 + (1-p) * 0.5 * (1 + vig))；不买保险时就是 cash。调用方负责取整。
float allInStake(float cash, float probability, float vig, bool insured);

// 赢了的返还（含本金）：stake * odds。
float winPayout(float stake, float odds);

// 赢了的纯盈利：stake * (odds - 1)（赔率小于 1 时为负）。
float winProfit(float stake, float odds);

// 输了买保险退的钱：0.5 * stake。
float insuranceRefund(float stake);

} // namespace orbduel
