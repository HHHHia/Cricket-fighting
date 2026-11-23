#pragma once

// 竞猜模式的界面（ADR-062 阶段 2）：赛前面板 / 对局 HUD / 结算遮罩 / 弃局确认框。
//
// 只算布局 + 画；钱包、注单、时钟都在 Game 手里，Menu 只持有面板上的选择。
// 本文件属于 game 层，可以用 bet/ 与 render/ui；render/ 不反向依赖它。

#include <string>

#include "orbduel/bet/BetBook.hpp"
#include "orbduel/core/Types.hpp"

namespace orbduel {

class Renderer;
class AssetCache;
struct CharacterDef;
struct BettingEconomy;

namespace betui {

// ---- 赛前面板 ----
struct SetupLayout {
    Rect leftCard;
    Rect rightCard;
    Rect oddsRow;
    Rect stakeButton[4];
    Rect stakeAllIn;
    Rect stakeHalf;
    Rect sideA;
    Rect sideB;
    Rect insurance;
    Rect start;
    Rect back;
    Vec2 leftAvatar;
    Vec2 rightAvatar;
    float avatarRadius = 46.0f;
};

SetupLayout setupLayoutFor(float width, float height);

struct SetupView {
    const CharacterDef* left = nullptr;
    const CharacterDef* right = nullptr;
    std::string contentRoot;
    int stakeIndex = 0;     // -1 = 全押（不亮档位），否则对应 10/50/100/200
    float stake = 0.0f;
    bool allIn = false;
    int side = -1;          // -1 未选 / 0 左 A / 1 右 B
    bool insured = false;
    float premium = 0.0f;
    float odds = 0.0f;      // 赛前两边同赔率
    float balance = 0.0f;
    bool canStart = false;
};

void drawSetup(Renderer& renderer, AssetCache& assets, const SetupLayout& layout,
               const SetupView& view, bool cjk);

// ---- 对局 HUD ----
struct HudView {
    float oddsA = 0.0f;
    float oddsB = 0.0f;
    bool windowOpen = false;
    float windowLeft = 0.0f;   // 开着 = 剩余秒数；没开 = 距下一次开始
    bool beforeFirst = false;
    bool closed = false;
    int side = -1;
    float stake = 0.0f;
    float balance = 0.0f;
    bool canAdd = false;
};

Rect hudAddButton();

void drawHud(Renderer& renderer, const HudView& view, bool cjk);

// ---- 结算遮罩 ----
struct SettleView {
    const CharacterDef* left = nullptr;
    const CharacterDef* right = nullptr;
    int side = -1;       // 押的哪边：-1 没有 / 0 A / 1 B
    int outcome = -1;    // 赢的是哪边：-1 平 / 0 A / 1 B
    bool won = false;
    bool insured = false;
    float staked = 0.0f;
    float premium = 0.0f;
    float returned = 0.0f;
    float profit = 0.0f;
    float balance = 0.0f;
};

Rect settleNextButton();
Rect settleMenuButton();
void drawSettle(Renderer& renderer, const SettleView& view, bool cjk);

// ---- 弃局确认框（对局中按 ESC）----
Rect confirmDialogRect();
Rect confirmYesButton();
Rect confirmNoButton();
void drawConfirm(Renderer& renderer, bool cjk, Vec2 mouse);

// ---- 加注窗口 ----
enum class WindowPhase {
    Before,   // 还没到第一段
    Open,     // 窗口内，可加注
    Between,  // 两段之间
    Closed    // 第二段结束
};

struct WindowStatus {
    WindowPhase phase = WindowPhase::Closed;
    float left = 0.0f;   // 窗口剩余 / 距下一次开始（Closed 时为 0）
};

// 设计稿 §2：15–20 s、30–35 s 两段，起点与长度来自 economy.json。
WindowStatus windowStatus(const BettingEconomy& economy, float elapsed);

} // namespace betui
} // namespace orbduel
