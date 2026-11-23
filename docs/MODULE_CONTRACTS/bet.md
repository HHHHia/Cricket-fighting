# 契约：bet

**Owner**：C　**依赖**：`core`（`clampf`）、`content`（`BettingEconomy`，只读数）　**被依赖**：`game`（阶段 2 起）

## 职责

- 钱包：现金、扣款、入账、破产重置
- 赔率：抽水、赛中概率、保险精算价、赢/输金额
- 一局注单：主注、加注、保险、结算
- 全部是纯逻辑：参数进、结果出，不落盘、不读文件、不碰 `Match` / `render`

## 不负责

- 不加载 `content/betting/`（`ContentLoader` 的活），不读 `winrates.json`
- 不判断加注窗口（15–20 s / 30–35 s 是 `game` 的计时）
- 不做 UI、不做存档、不做情报（阶段 2 / 3）
- 不碰 `Match` / `Body` / `Event`，也不 include SDL

## 公开接口

| 文件 | 内容 |
|---|---|
| `bet/Wallet.hpp` | `Wallet(startingCash)`、`cash()`、`startingCash()`、`canAfford(amount)`、`debit(amount)`、`credit(amount)`、`reset()` |
| `bet/Odds.hpp` | `OddsParams{ vig, kHp, kTime, expectedSeconds, minProbability, maxProbability }`、`oddsFromProbability(p, vig)`、`impliedProbability(odds, vig)`、`liveProbability(hp0, maxHp0, hp1, maxHp1, elapsed, params)`、`insurancePremium(p, stake, vig)`、`allInStake(cash, p, vig, insured)`、`winPayout(stake, odds)`、`winProfit(stake, odds)`、`insuranceRefund(stake)` |
| `bet/BetBook.hpp` | `BetSide{ None, A, B }`、`BetSettlement{ settled, side, outcome, won, insured, staked, insuredStake, premium, returned, profit }`、`BetBook(minStake, maxStake)`、`placeMain(side, stake, odds, insured, premium, wallet, allowAboveMax = false)`、`addStake(side, stake, odds, wallet)`、`settle(outcome, wallet)`、`open()`、`settled()`、`side()`、`staked()`、`premiumPaid()`、`legCount()`、`reset()` |

## 不变量

1. 纯逻辑：不 include SDL、不做 IO、不认识 `Match` / `Body` / `Event`。
2. 钱包余额**永远非负**；`debit()` 不够就整笔拒绝，不留半截状态。
3. 赔率公式只有一处：`oddsFromProbability()` = `1 / (p × (1 + vig))`；`BetBook` 不另写一份。
4. 一局只有一个方向：先押 A 之后只能加 A；`addStake()` 传 B 一律拒绝（永不反手）。
5. 保险只保**赛前主注**（`insuredStake`），加注不复制保险；输了退 `0.5 × 主注`。
6. 结算幂等：`settle()` 第二次返回 `settled = false`，钱包不动。
7. 平局（`outcome = None`）按 push 处理：本金全退、保费不退（保费保的是「输」）。
8. 所有金额都是币（float）；被拒操作不扣钱、不改注单。
9. 全押（`allInStake`）= 解 `注金 + 保费(注金) = 现金`，即 `cash / (1 + (1-p)·0.5·(1+vig))`；不买保险时就是全部现金。取整由调用方做（`game` 向下取整到 1 币）。
10. `maxStake` 只约束四档注额和 `addStake()`；`placeMain(..., allowAboveMax = true)` 是全押 / 半押的显式放行，下限与余额照查。

## 禁止

- 在 `bet` 里 `#include <SDL.h>` 或读写文件
- 让 `BetBook` 自己算赔率 / 保费（必须调 `Odds`）
- 在 `settle()` 里按「当前赔率」重算已下注的腿

## 验收

- `tools/probes/bet_probe.exe` 全过（抽水倒数和 > 1、余额拒单、同边加注、保险退一半、赢输对账、幂等）
- 赔率参数改动只影响 `Odds`，不碰 `Match` 数值
