// tools/probes/bet_probe.cpp —— 竞猜纯逻辑（ADR-062 阶段 1）。
//
// 覆盖：抽水赔率（两边倒数和 > 1）/ 赛中概率公式与钳制 / 余额不足拒单 /
//       加注只能同一边 / 保险精算价与「输了退一半本金、不改方向」/
//       赢输金额与赔率对账 / 结算幂等 / 平局 push / 单注上下限 / 钱包守卫
//
// 编译（不链 SDL、不链 match，全部假数据）：
//   g++ -std=c++17 -Wall -Wextra -Iinclude tools/probes/bet_probe.cpp ^
//       src/bet/Wallet.cpp src/bet/Odds.cpp src/bet/BetBook.cpp -o tools/probes/bet_probe.exe

#include <cmath>
#include <cstdio>
#include <string>

#include "orbduel/bet/BetBook.hpp"
#include "orbduel/bet/Odds.hpp"
#include "orbduel/bet/Wallet.hpp"

using namespace orbduel;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const std::string& what) {
    if (ok) {
        ++g_pass;
        std::printf("[ok   ] %s\n", what.c_str());
    } else {
        ++g_fail;
        std::printf("[FAIL ] %s\n", what.c_str());
    }
}

void checkNear(float actual, float expected, const std::string& what) {
    if (std::fabs(actual - expected) < 1.0e-3f) {
        ++g_pass;
        std::printf("[ok   ] %s (%.4f)\n", what.c_str(), static_cast<double>(actual));
    } else {
        ++g_fail;
        std::printf("[FAIL ] %s: expected %.4f, got %.4f\n", what.c_str(),
                    static_cast<double>(expected), static_cast<double>(actual));
    }
}

// 1. 抽水：odds = 1/(p(1+vig))，两边赔率倒数和 = 1 + vig > 1。
void testOddsWithVig() {
    const float vig = 0.05f;
    const float oddsA = oddsFromProbability(0.5f, vig);
    const float oddsB = oddsFromProbability(0.5f, vig);
    checkNear(oddsA, 1.0f / (0.5f * 1.05f), "赔率：p=0.5, vig=0.05");
    const float overround = 1.0f / oddsA + 1.0f / oddsB;
    check(overround > 1.0f, "抽水：两边赔率倒数和 > 1");
    checkNear(overround, 1.05f, "抽水：倒数和 = 1 + vig");
    checkNear(impliedProbability(oddsA, vig), 0.5f, "赔率反解回原概率");

    const float oddsHot = oddsFromProbability(0.7f, vig);
    const float oddsCold = oddsFromProbability(0.3f, vig);
    checkNear(1.0f / oddsHot + 1.0f / oddsCold, 1.05f, "抽水：任意概率倒数和都 = 1 + vig");
    check(oddsFromProbability(0.0f, vig) == 0.0f, "赔率：p=0 返回 0（不除零）");
}

// 2. 赛中公式：d、t、clamp。
void testLiveProbability() {
    OddsParams params;
    // d = 500/1000 - 1000/1000 = -0.5；t = 0 → raw = 0.5 - 0.275 = 0.225
    checkNear(liveProbability(500.0f, 1000.0f, 1000.0f, 1000.0f, 0.0f, params), 0.225f,
              "赛中：t=0 时只看血量差");
    // t = 1 → raw = 0.5 - 0.275 - 0.1 = 0.125
    checkNear(liveProbability(500.0f, 1000.0f, 1000.0f, 1000.0f, 55.0f, params), 0.125f,
              "赛中：时间越晚，落后方的概率越低");
    // 满血对残血：d = 0.5 → 0.775
    checkNear(liveProbability(1000.0f, 1000.0f, 500.0f, 1000.0f, 0.0f, params), 0.775f,
              "赛中：领先方概率");

    OddsParams wild = params;
    wild.kHp = 10.0f;
    checkNear(liveProbability(0.0f, 1000.0f, 1000.0f, 1000.0f, 0.0f, wild),
              wild.minProbability, "赛中：概率下限 0.02");
    wild.kHp = 10.0f;
    checkNear(liveProbability(1000.0f, 1000.0f, 0.0f, 1000.0f, 0.0f, wild),
              wild.maxProbability, "赛中：概率上限 0.98");

    // 非法 maxHp 不炸，按 0 处理。
    checkNear(liveProbability(100.0f, 0.0f, 100.0f, 0.0f, 0.0f, params), 0.5f,
              "赛中：maxHp=0 按比例 0 处理");
}

// 3. 余额不足：整笔拒绝，钱包与注单都不变。
void testInsufficientCash() {
    Wallet poor(50.0f);
    BetBook bookPoor(10.0f, 200.0f);
    check(!bookPoor.placeMain(BetSide::A, 100.0f, 2.0f, false, 0.0f, poor),
          "余额：押 100 > 50 被拒");
    checkNear(poor.cash(), 50.0f, "余额：被拒后现金不变");
    check(!bookPoor.open(), "余额：被拒后注单未开");

    check(!bookPoor.placeMain(BetSide::A, 40.0f, 2.0f, true, 40.0f, poor),
          "余额：本金够但本金+保费不够 → 整笔拒");
    checkNear(poor.cash(), 50.0f, "余额：保费拒单后现金不变");

    // 加注超过剩余余额。
    Wallet wallet2(150.0f);
    BetBook book2(10.0f, 200.0f);
    check(book2.placeMain(BetSide::A, 100.0f, 2.0f, false, 0.0f, wallet2), "余额：主注 100 成功");
    check(!book2.addStake(BetSide::A, 100.0f, 2.0f, wallet2), "余额：加注 100 > 剩余 50 被拒");
    checkNear(wallet2.cash(), 50.0f, "余额：加注被拒后现金不变");
}

// 4. 加注只能同一边。
void testAddSameSideOnly() {
    Wallet wallet(1000.0f);
    BetBook book(10.0f, 200.0f);
    check(book.placeMain(BetSide::A, 100.0f, 2.0f, false, 0.0f, wallet), "加注：先押 A");
    check(!book.addStake(BetSide::B, 50.0f, 2.0f, wallet), "加注：改押 B 被拒");
    check(book.side() == BetSide::A, "加注：被拒后方向仍是 A");
    checkNear(book.staked(), 100.0f, "加注：被拒后总注金不变");
    check(book.addStake(BetSide::A, 50.0f, 2.0f, wallet), "加注：加同一边 A 成功");
    checkNear(book.staked(), 150.0f, "加注：总注金 150");
    check(book.legCount() == 2, "加注：注单两条腿");
    check(!book.addStake(BetSide::None, 50.0f, 2.0f, wallet), "加注：side=None 被拒");
}

// 5. 保险：精算价、输了退一半本金、不改变方向。
void testInsurance() {
    const float p = 0.4f;
    const float stake = 100.0f;
    const float vig = 0.05f;
    const float premium = insurancePremium(p, stake, vig);
    checkNear(premium, (1.0f - p) * 0.5f * stake * (1.0f + vig), "保险：保费公式");

    Wallet wallet(500.0f);
    BetBook book(10.0f, 200.0f);
    const float odds = oddsFromProbability(p, vig);
    check(book.placeMain(BetSide::A, stake, odds, true, premium, wallet), "保险：带保险下注");
    checkNear(wallet.cash(), 500.0f - stake - premium, "保险：本金和保费分开扣");

    const BetSettlement result = book.settle(BetSide::B, wallet);
    check(result.settled, "保险：结算发生");
    check(!result.won, "保险：押 A 开 B = 输");
    check(result.side == BetSide::A, "保险：输了方向仍是 A（没有反手）");
    check(result.insured, "保险：结算标记已投保");
    checkNear(result.returned, 0.5f * stake, "保险：赔付是本金一半");
    checkNear(result.profit, 0.5f * stake - stake - premium, "保险：净亏 = 本金一半 + 保费");
    checkNear(wallet.cash(), 500.0f - stake - premium + 0.5f * stake,
              "保险：钱回到钱包");
}

// 6. 赢 / 输金额与赔率对账。
void testWinLossMath() {
    Wallet winWallet(1000.0f);
    BetBook winBook(10.0f, 200.0f);
    check(winBook.placeMain(BetSide::A, 100.0f, 2.5f, false, 0.0f, winWallet), "对账：押 100 @2.5");
    const BetSettlement win = winBook.settle(BetSide::A, winWallet);
    check(win.won, "对账：赢");
    checkNear(win.returned, 250.0f, "对账：赢返 250");
    checkNear(win.profit, 150.0f, "对账：赢净赚 150");
    checkNear(winWallet.cash(), 1150.0f, "对账：钱包 1150");

    Wallet loseWallet(1000.0f);
    BetBook loseBook(10.0f, 200.0f);
    check(loseBook.placeMain(BetSide::B, 100.0f, 2.5f, false, 0.0f, loseWallet), "对账：押 B");
    const BetSettlement lose = loseBook.settle(BetSide::A, loseWallet);
    check(!lose.won, "对账：输");
    checkNear(lose.returned, 0.0f, "对账：输了返 0");
    checkNear(lose.profit, -100.0f, "对账：输净亏 100");
    checkNear(loseWallet.cash(), 900.0f, "对账：钱包 900");

    // 多条腿各自按自己的赔率结算。
    Wallet multiWallet(1000.0f);
    BetBook multiBook(10.0f, 200.0f);
    check(multiBook.placeMain(BetSide::A, 100.0f, 2.0f, false, 0.0f, multiWallet), "对账：主注 100 @2.0");
    check(multiBook.addStake(BetSide::A, 50.0f, 3.0f, multiWallet), "对账：加注 50 @3.0");
    const BetSettlement multi = multiBook.settle(BetSide::A, multiWallet);
    checkNear(multi.staked, 150.0f, "对账：总注金 150");
    checkNear(multi.returned, 350.0f, "对账：返 200 + 150");
    checkNear(multi.profit, 200.0f, "对账：净赚 200");
}

// 7. 单注上下限、结算幂等、平局 push、reset。
void testLimitsIdempotenceDraw() {
    Wallet wallet(1000.0f);
    BetBook book(10.0f, 200.0f);
    check(!book.placeMain(BetSide::A, 5.0f, 2.0f, false, 0.0f, wallet), "限额：低于 minStake 被拒");
    check(!book.placeMain(BetSide::A, 201.0f, 2.0f, false, 0.0f, wallet), "限额：高于 maxStake 被拒");
    check(book.placeMain(BetSide::A, 10.0f, 2.0f, false, 0.0f, wallet), "限额：边界 10 通过");
    check(!book.addStake(BetSide::A, 201.0f, 2.0f, wallet), "限额：加注高于 maxStake 被拒");

    const float cashAfterLoss = wallet.cash();
    const BetSettlement first = book.settle(BetSide::B, wallet);
    const BetSettlement second = book.settle(BetSide::B, wallet);
    check(first.settled, "幂等：第一次结算成功");
    check(!second.settled, "幂等：第二次结算返回 false");
    checkNear(wallet.cash(), cashAfterLoss, "幂等：第二次不再动钱");
    check(!book.open(), "幂等：结算后注单关闭");

    Wallet drawWallet(1000.0f);
    BetBook drawBook(10.0f, 200.0f);
    check(drawBook.placeMain(BetSide::A, 100.0f, 2.0f, false, 0.0f, drawWallet), "平局：先下注");
    const BetSettlement draw = drawBook.settle(BetSide::None, drawWallet);
    check(draw.settled, "平局：结算发生");
    checkNear(draw.returned, 100.0f, "平局：本金全退");
    checkNear(draw.profit, 0.0f, "平局：不赚不亏");
    checkNear(drawWallet.cash(), 1000.0f, "平局：钱包复原");

    BetBook resetBook(10.0f, 200.0f);
    Wallet resetWallet(100.0f);
    check(resetBook.placeMain(BetSide::A, 50.0f, 2.0f, false, 0.0f, resetWallet), "重置：先下注");
    resetBook.reset();
    check(!resetBook.open(), "重置：注单关闭");
    checkNear(resetBook.staked(), 0.0f, "重置：总注金归零");
    check(resetBook.legCount() == 0, "重置：腿清空");
    checkNear(resetWallet.cash(), 50.0f, "重置：钱包不因 reset 变化");
}

// 8. 全押：注金 + 保费(注金) = 现金；全押可以用 over maxStake 的金额，普通注单不行。
void testAllIn() {
    const float vig = 0.05f;
    const float rate = 0.5f * 0.5f * (1.0f + vig);   // p = 0.5 时的保费费率
    checkNear(allInStake(200.0f, 0.5f, vig, false), 200.0f, "全押：不保险 = 全部现金");
    const float insuredStake = allInStake(200.0f, 0.5f, vig, true);
    checkNear(insuredStake, 200.0f / (1.0f + rate), "全押：带保险解方程");
    checkNear(insuredStake + insurancePremium(0.5f, insuredStake, vig), 200.0f,
              "全押：注金 + 保费 = 现金");
    checkNear(allInStake(0.0f, 0.5f, vig, true), 0.0f, "全押：现金 0 返回 0");
    checkNear(allInStake(std::nanf(""), 0.5f, vig, true), 0.0f, "全押：NaN 现金返回 0");

    Wallet wallet(1000.0f);
    BetBook book(10.0f, 200.0f);
    check(!book.placeMain(BetSide::A, 1000.0f, 2.0f, false, 0.0f, wallet),
          "全押：不带 allowAboveMax 仍被上限拒");
    check(book.placeMain(BetSide::A, 1000.0f, 2.0f, false, 0.0f, wallet, true),
          "全押：allowAboveMax 放行 1000");
    checkNear(wallet.cash(), 0.0f, "全押：余额扣光");

    Wallet addWallet(1000.0f);
    BetBook addBook(10.0f, 200.0f);
    check(addBook.placeMain(BetSide::A, 100.0f, 2.0f, false, 0.0f, addWallet),
          "全押：加注前先押 100");
    check(!addBook.addStake(BetSide::A, 1000.0f, 2.0f, addWallet),
          "全押：加注不受 allowAboveMax 影响，>maxStake 仍被拒");
}

// 9. 钱包守卫。
void testWalletGuards() {
    Wallet wallet(100.0f);
    check(!wallet.debit(-5.0f), "钱包：负数扣款被拒");
    check(!wallet.debit(std::nanf("")), "钱包：NaN 扣款被拒");
    checkNear(wallet.cash(), 100.0f, "钱包：被拒后余额不变");
    check(wallet.debit(100.0f), "钱包：刚好扣光");
    checkNear(wallet.cash(), 0.0f, "钱包：余额 0");
    check(!wallet.debit(1.0f), "钱包：余额 0 再扣被拒");
    wallet.credit(-1.0f);
    checkNear(wallet.cash(), 0.0f, "钱包：负数入账忽略");
    wallet.credit(std::nanf(""));
    checkNear(wallet.cash(), 0.0f, "钱包：NaN 入账忽略");
    wallet.credit(30.0f);
    checkNear(wallet.cash(), 30.0f, "钱包：正常入账");
    wallet.reset();
    checkNear(wallet.cash(), 100.0f, "钱包：reset 回起始资金");
}

} // namespace

int main() {
    testOddsWithVig();
    testLiveProbability();
    testInsufficientCash();
    testAddSameSideOnly();
    testInsurance();
    testWinLossMath();
    testLimitsIdempotenceDraw();
    testAllIn();
    testWalletGuards();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
