#pragma once

// 一局的注单（ADR-062 阶段 1）：主注 + 加注 + 保险，只做记账与结算。
//
// 不变量：
//   1. 一局只有一个方向：先押 A，之后只能加 A；想改押 B 必须等下一局。
//   2. 加注窗口（15–20 s / 30–35 s）由调用方判断，BetBook 不看时间。
//   3. 保险只保赛前主注；加注不复制保险，输了退 0.5 × 主注。
//   4. 结算幂等：第二次 settle() 返回 settled = false，钱包不动。
//   5. 所有被拒操作不留半截状态（钱包和注单都不变）。

#include <vector>

#include "orbduel/bet/Wallet.hpp"

namespace orbduel {

enum class BetSide { None = 0, A, B };

struct BetSettlement {
    bool settled = false;      // 这次调用是否真的结算了
    BetSide side = BetSide::None;     // 押的是哪边
    BetSide outcome = BetSide::None;  // 实际赢的是哪边（None = 平局 / 无结果）
    bool won = false;
    bool insured = false;
    float staked = 0.0f;        // 总注金（主注 + 加注）
    float insuredStake = 0.0f;  // 保险覆盖的那一笔（= 主注）
    float premium = 0.0f;       // 实付保费
    float returned = 0.0f;      // 结算返还（含本金；输了可能是保险退款）
    float profit = 0.0f;        // returned - staked - premium
};

class BetBook {
public:
    BetBook(float minStake, float maxStake);

    // 赛前主注。premium 由调用方用 Odds::insurancePremium() 算好；
    // insured = false 时忽略 premium。金额不在 [minStake, maxStake] 内、余额不足、
    // 已经开过注 → false。allowAboveMax = 全押/半押：只放行 maxStake 上限，下限和余额照查。
    bool placeMain(BetSide side, float stake, float odds, bool insured, float premium,
                   Wallet& wallet, bool allowAboveMax = false);

    // 赛中加注：只能加同一边；余额不足 / 未开注 / 已结算 → false。始终受 maxStake 限制。
    bool addStake(BetSide side, float stake, float odds, Wallet& wallet);

    // 结算：outcome = 赢的那一边；平局传 BetSide::None（按 push 退本金，保费不退）。
    BetSettlement settle(BetSide outcome, Wallet& wallet);

    bool open() const;      // 已有主注且还没结算
    bool settled() const;
    BetSide side() const;
    float staked() const;
    float premiumPaid() const;
    int legCount() const;
    void reset();

private:
    struct Leg {
        BetSide side = BetSide::None;
        float stake = 0.0f;
        float odds = 0.0f;
    };

    bool stakeValid(float stake, bool allowAboveMax = false) const;

    std::vector<Leg> legs_;
    BetSide side_ = BetSide::None;
    bool insured_ = false;
    bool settled_ = false;
    float mainStake_ = 0.0f;
    float premium_ = 0.0f;
    float minStake_ = 10.0f;
    float maxStake_ = 200.0f;
};

} // namespace orbduel
