#include "orbduel/bet/BetBook.hpp"

#include <cmath>

#include "orbduel/bet/Odds.hpp"

namespace orbduel {

BetBook::BetBook(float minStake, float maxStake) {
    if (!std::isfinite(minStake) || minStake < 0.0f) {
        minStake = 0.0f;
    }
    if (!std::isfinite(maxStake) || maxStake < minStake) {
        maxStake = minStake;
    }
    minStake_ = minStake;
    maxStake_ = maxStake;
}

bool BetBook::stakeValid(float stake, bool allowAboveMax) const {
    if (!std::isfinite(stake)) {
        return false;
    }
    return stake >= minStake_ && (allowAboveMax || stake <= maxStake_);
}

bool BetBook::placeMain(BetSide side, float stake, float odds, bool insured, float premium,
                        Wallet& wallet, bool allowAboveMax) {
    if (settled_ || side_ != BetSide::None) {
        return false;
    }
    if (side != BetSide::A && side != BetSide::B) {
        return false;
    }
    if (!stakeValid(stake, allowAboveMax) || !std::isfinite(odds) || odds <= 0.0f) {
        return false;
    }

    float safePremium = 0.0f;
    if (insured) {
        if (!std::isfinite(premium) || premium < 0.0f) {
            return false;
        }
        safePremium = premium;
    }

    // 一次扣完，避免「扣了本金、扣保费时失败」留下半截状态。
    if (!wallet.debit(stake + safePremium)) {
        return false;
    }

    legs_.push_back(Leg{side, stake, odds});
    side_ = side;
    insured_ = insured;
    mainStake_ = stake;
    premium_ = safePremium;
    return true;
}

bool BetBook::addStake(BetSide side, float stake, float odds, Wallet& wallet) {
    if (settled_ || side_ == BetSide::None) {
        return false;
    }
    // 永不反手：方向和主注不一致直接拒。
    if (side != side_) {
        return false;
    }
    if (!stakeValid(stake) || !std::isfinite(odds) || odds <= 0.0f) {
        return false;
    }
    if (!wallet.debit(stake)) {
        return false;
    }
    legs_.push_back(Leg{side, stake, odds});
    return true;
}

BetSettlement BetBook::settle(BetSide outcome, Wallet& wallet) {
    BetSettlement result;
    if (settled_ || side_ == BetSide::None) {
        return result;
    }

    float staked = 0.0f;
    float payout = 0.0f;
    for (const Leg& leg : legs_) {
        staked += leg.stake;
    }

    const bool push = outcome == BetSide::None;
    const bool won = !push && outcome == side_;
    if (won) {
        for (const Leg& leg : legs_) {
            payout += winPayout(leg.stake, leg.odds);
        }
    } else if (push) {
        // 平局：本金全退，保费不退（保费买的是「输了也退一半」，不是保平局）。
        payout = staked;
    } else if (insured_) {
        payout = insuranceRefund(mainStake_);
    }

    wallet.credit(payout);
    settled_ = true;

    result.settled = true;
    result.side = side_;
    result.outcome = outcome;
    result.won = won;
    result.insured = insured_;
    result.staked = staked;
    result.insuredStake = insured_ ? mainStake_ : 0.0f;
    result.premium = premium_;
    result.returned = payout;
    result.profit = payout - staked - premium_;
    return result;
}

bool BetBook::open() const { return side_ != BetSide::None && !settled_; }

bool BetBook::settled() const { return settled_; }

BetSide BetBook::side() const { return side_; }

float BetBook::staked() const {
    float total = 0.0f;
    for (const Leg& leg : legs_) {
        total += leg.stake;
    }
    return total;
}

float BetBook::premiumPaid() const { return premium_; }

int BetBook::legCount() const { return static_cast<int>(legs_.size()); }

void BetBook::reset() {
    legs_.clear();
    side_ = BetSide::None;
    insured_ = false;
    settled_ = false;
    mainStake_ = 0.0f;
    premium_ = 0.0f;
}

} // namespace orbduel
