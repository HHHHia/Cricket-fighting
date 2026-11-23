#pragma once

// 钱包（ADR-062 阶段 1）：只管现金，不做规则判定、不落盘、不碰 Match。
//
// 不变量：
//   1. 余额永远非负；非法金额（负数 / NaN / inf）一律拒绝，状态不变。
//   2. debit() 没钱就整笔拒绝，不会扣成负数（不做部分扣款）。

namespace orbduel {

class Wallet {
public:
    explicit Wallet(float startingCash = 1000.0f);

    float cash() const;
    float startingCash() const;

    // 现金够不够付 amount。amount 非法（负数 / NaN）返回 false。
    bool canAfford(float amount) const;

    // 扣款：不够或参数非法返回 false，余额不变。
    bool debit(float amount);

    // 入账：amount <= 0 / 非法直接忽略。
    void credit(float amount);

    // 回到起始资金（破产重置用；不涉及存档）。
    void reset();

private:
    float startingCash_ = 1000.0f;
    float cash_ = 1000.0f;
};

} // namespace orbduel
