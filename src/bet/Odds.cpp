#include "orbduel/bet/Odds.hpp"

#include <algorithm>
#include <cmath>

#include "orbduel/core/Types.hpp"

namespace orbduel {

namespace {

// 概率钳制：min > max 时按大小排好，避免 clampf 收到反区间。
float clampProbability(float value, const OddsParams& params) {
    const float low = std::min(params.minProbability, params.maxProbability);
    const float high = std::max(params.minProbability, params.maxProbability);
    return clampf(value, low, high);
}

} // namespace

float oddsFromProbability(float p, float vig) {
    if (!std::isfinite(p) || p <= 0.0f) {
        return 0.0f;
    }
    if (p > 1.0f) {
        p = 1.0f;
    }
    if (!std::isfinite(vig) || vig < 0.0f) {
        vig = 0.0f;
    }
    return 1.0f / (p * (1.0f + vig));
}

float impliedProbability(float odds, float vig) {
    if (!std::isfinite(odds) || odds <= 0.0f) {
        return 0.0f;
    }
    if (!std::isfinite(vig) || vig < 0.0f) {
        vig = 0.0f;
    }
    return clampf(1.0f / (odds * (1.0f + vig)), 0.0f, 1.0f);
}

float liveProbability(float hp0, float maxHp0, float hp1, float maxHp1, float elapsed,
                      const OddsParams& params) {
    float ratio0 = 0.0f;
    if (std::isfinite(hp0) && std::isfinite(maxHp0) && maxHp0 > 0.0f) {
        ratio0 = clampf(hp0 / maxHp0, 0.0f, 1.0f);
    }
    float ratio1 = 0.0f;
    if (std::isfinite(hp1) && std::isfinite(maxHp1) && maxHp1 > 0.0f) {
        ratio1 = clampf(hp1 / maxHp1, 0.0f, 1.0f);
    }

    float t = 0.0f;
    if (std::isfinite(elapsed) && elapsed > 0.0f && params.expectedSeconds > 0.0f) {
        t = clampf(elapsed / params.expectedSeconds, 0.0f, 1.0f);
    }

    const float d = ratio0 - ratio1;
    const float raw = 0.5f + params.kHp * d + params.kTime * d * t;
    return clampProbability(raw, params);
}

float insurancePremium(float probability, float stake, float vig) {
    if (!std::isfinite(stake) || stake <= 0.0f) {
        return 0.0f;
    }
    float p = 0.5f;
    if (std::isfinite(probability)) {
        p = clampf(probability, 0.0f, 1.0f);
    }
    if (!std::isfinite(vig) || vig < 0.0f) {
        vig = 0.0f;
    }
    return (1.0f - p) * 0.5f * stake * (1.0f + vig);
}

float allInStake(float cash, float probability, float vig, bool insured) {
    if (!std::isfinite(cash) || cash <= 0.0f) {
        return 0.0f;
    }
    if (!insured) {
        return cash;
    }
    float p = 0.5f;
    if (std::isfinite(probability)) {
        p = clampf(probability, 0.0f, 1.0f);
    }
    if (!std::isfinite(vig) || vig < 0.0f) {
        vig = 0.0f;
    }
    // 和 insurancePremium() 同一个费率：保费 = 注金 * (1-p) * 0.5 * (1+vig)。
    return cash / (1.0f + (1.0f - p) * 0.5f * (1.0f + vig));
}

float winPayout(float stake, float odds) {
    if (!std::isfinite(stake) || stake <= 0.0f || !std::isfinite(odds) || odds <= 0.0f) {
        return 0.0f;
    }
    return stake * odds;
}

float winProfit(float stake, float odds) {
    if (!std::isfinite(stake) || stake <= 0.0f || !std::isfinite(odds) || odds <= 0.0f) {
        return 0.0f;
    }
    return stake * (odds - 1.0f);
}

float insuranceRefund(float stake) {
    if (!std::isfinite(stake) || stake <= 0.0f) {
        return 0.0f;
    }
    return 0.5f * stake;
}

} // namespace orbduel
