#include "orbduel/bet/Wallet.hpp"

#include <cmath>

namespace orbduel {

Wallet::Wallet(float startingCash) {
    if (!std::isfinite(startingCash) || startingCash < 0.0f) {
        startingCash = 0.0f;
    }
    startingCash_ = startingCash;
    cash_ = startingCash;
}

float Wallet::cash() const { return cash_; }

float Wallet::startingCash() const { return startingCash_; }

bool Wallet::canAfford(float amount) const {
    if (!std::isfinite(amount) || amount < 0.0f) {
        return false;
    }
    return cash_ >= amount;
}

bool Wallet::debit(float amount) {
    if (!canAfford(amount)) {
        return false;
    }
    cash_ -= amount;
    return true;
}

void Wallet::credit(float amount) {
    if (!std::isfinite(amount) || amount <= 0.0f) {
        return;
    }
    cash_ += amount;
}

void Wallet::reset() { cash_ = startingCash_; }

} // namespace orbduel
