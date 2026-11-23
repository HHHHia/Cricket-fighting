#include "BettingScreen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "FighterPreview.hpp"
#include "Names.hpp"
#include "orbduel/content/DataModel.hpp"
#include "orbduel/render/AssetCache.hpp"
#include "orbduel/render/Renderer.hpp"
#include "render/ui/GlassCard.hpp"
#include "render/ui/UiText.hpp"
#include "render/ui/Widgets.hpp"

namespace orbduel {
namespace betui {

namespace {

using widgets::inside;

glass::Style panelStyle(Rgba edge, float radius) {
    glass::Style style;
    style.radius = radius;
    style.edgeThickness = 2.0f;
    style.edge = edge;
    style.glossAlpha = 26;
    style.glossHeight = 34.0f;
    return style;
}

std::string oddsText(float odds) {
    char buffer[24];
    std::snprintf(buffer, sizeof(buffer), "%.2f", static_cast<double>(odds));
    return std::string(buffer);
}

std::string moneyText(float value) {
    char buffer[24];
    std::snprintf(buffer, sizeof(buffer), "%.0f", static_cast<double>(value));
    return std::string(buffer);
}

std::string premiumText(float value) {
    char buffer[24];
    std::snprintf(buffer, sizeof(buffer), "%.2f", static_cast<double>(value));
    return std::string(buffer);
}

std::string signedMoneyText(float value) {
    const std::string body = moneyText(std::fabs(value));
    if (value > 0.5f) {
        return "+" + body;
    }
    if (value < -0.5f) {
        return "-" + body;
    }
    return body;
}

std::string countdownText(float seconds) {
    char buffer[24];
    std::snprintf(buffer, sizeof(buffer), "%.0f", static_cast<double>(std::ceil(seconds)));
    return std::string(buffer);
}

void drawCharacterCard(Renderer& renderer, AssetCache& assets, const CharacterDef* def,
                       const Rect& card, Vec2 avatar, float avatarRadius, Rgba accent,
                       const std::string& contentRoot, const std::string& slot, bool cjk) {
    glass::drawCard(renderer, card, glass::tint(kPanel, 210), panelStyle(glass::tint(accent, 175), 16.0f));
    widgets::textAtCenterX(renderer, slot, card.center().x, card.y + 14.0f, cjk ? 14 : 8, accent);
    if (def == nullptr) {
        return;
    }
    drawFighterBody(renderer, assets, *def, avatar, avatarRadius, contentRoot, accent);
    widgets::textAtCenterX(renderer, characterLabel(*def, cjk), card.center().x,
                           card.y + 176.0f, 18, kText);
    const float statX = card.x + 42.0f;
    const float statY = card.y + 218.0f;
    drawCoreStats(renderer, statX, statY, cjk ? 22.0f : 20.0f, *def, cjk);
}

} // namespace

SetupLayout setupLayoutFor(float width, float height) {
    SetupLayout layout;
    const float margin = 60.0f;
    const float gap = 40.0f;
    const float cardWidth = (width - margin * 2.0f - gap) * 0.5f;
    const float cardY = 70.0f;
    const float cardHeight = 320.0f;
    const float bottomY = height - 84.0f;

    layout.leftCard = Rect{margin, cardY, cardWidth, cardHeight};
    layout.rightCard = Rect{margin + cardWidth + gap, cardY, cardWidth, cardHeight};
    layout.leftAvatar = Vec2{layout.leftCard.center().x, cardY + 110.0f};
    layout.rightAvatar = Vec2{layout.rightCard.center().x, cardY + 110.0f};

    layout.oddsRow = Rect{width * 0.5f - 220.0f, bottomY - 240.0f, 440.0f, 28.0f};

    const float stakeWidth = 96.0f;
    const float stakeHeight = 38.0f;
    const float stakeGap = 10.0f;
    const float stakeTotal = stakeWidth * 6.0f + stakeGap * 5.0f;
    const float stakeX = width * 0.5f - stakeTotal * 0.5f;
    for (int i = 0; i < 4; ++i) {
        layout.stakeButton[i] = Rect{stakeX + static_cast<float>(i) * (stakeWidth + stakeGap),
                                     bottomY - 174.0f, stakeWidth, stakeHeight};
    }
    layout.stakeAllIn = Rect{stakeX + 4.0f * (stakeWidth + stakeGap), bottomY - 174.0f,
                             stakeWidth, stakeHeight};
    layout.stakeHalf = Rect{stakeX + 5.0f * (stakeWidth + stakeGap), bottomY - 174.0f,
                            stakeWidth, stakeHeight};

    layout.sideA = Rect{width * 0.5f - 220.0f, bottomY - 122.0f, 200.0f, 48.0f};
    layout.sideB = Rect{width * 0.5f + 20.0f, bottomY - 122.0f, 200.0f, 48.0f};
    layout.insurance = Rect{width * 0.5f - 260.0f, bottomY - 56.0f, 260.0f, 40.0f};
    layout.start = Rect{width * 0.5f - 110.0f, bottomY, 220.0f, 52.0f};
    layout.back = Rect{margin, bottomY, 170.0f, 52.0f};
    return layout;
}

void drawSetup(Renderer& renderer, AssetCache& assets, const SetupLayout& layout,
               const SetupView& view, bool cjk) {
    const Vec2 mouse = renderer.mousePosition();
    const float width = static_cast<float>(renderer.width());

    widgets::textAtCenterX(renderer, ui(UiKey::BettingTitle, cjk), width * 0.5f, 22.0f,
                           cjk ? 24 : 24, kText);

    drawCharacterCard(renderer, assets, view.left, layout.leftCard, layout.leftAvatar,
                      layout.avatarRadius, kAccentLeft, view.contentRoot, ui(UiKey::Player, cjk),
                      cjk);
    drawCharacterCard(renderer, assets, view.right, layout.rightCard, layout.rightAvatar,
                      layout.avatarRadius, kAccentRight, view.contentRoot, ui(UiKey::Enemy, cjk),
                      cjk);

    const std::string oddsLine = std::string(ui(UiKey::Odds, cjk)) + "   A " +
                                 oddsText(view.odds) + "   B " + oddsText(view.odds);
    widgets::textAtCenterX(renderer, oddsLine, width * 0.5f, layout.oddsRow.y, cjk ? 16 : 16,
                           kText);

    const std::string balanceLine =
        std::string(ui(UiKey::Balance, cjk)) + " " + moneyText(view.balance);
    widgets::textAtCenterX(renderer, balanceLine, width * 0.5f, layout.oddsRow.y + 22.0f,
                           cjk ? 14 : 8, kDim);

    std::string stakeTitle = ui(UiKey::Stake, cjk);
    if (view.stakeIndex < 0) {
        // 全押 / 半押算出来的金额不在四档里：标题后面直接写出来
        stakeTitle += " " + moneyText(view.stake);
    }
    widgets::textAtCenterX(renderer, stakeTitle, width * 0.5f,
                           layout.stakeButton[0].y - 16.0f, cjk ? 14 : 8, kDim);
    const int steps[4] = {10, 50, 100, 200};
    for (int i = 0; i < 4; ++i) {
        const bool selected = view.stakeIndex == i;
        const bool hot = inside(layout.stakeButton[i], mouse);
        Rgba fill = selected ? kActive : (hot ? kButtonHot : kButtonIdle);
        widgets::buttonCard(renderer, layout.stakeButton[i], fill, hot, false);
        widgets::textIn(renderer, layout.stakeButton[i], std::to_string(steps[i]), 16,
                        selected ? kText : kDim);
    }
    const Rect extraRects[2] = {layout.stakeAllIn, layout.stakeHalf};
    const UiKey extraKeys[2] = {UiKey::AllIn, UiKey::Half};
    for (int i = 0; i < 2; ++i) {
        const bool hot = inside(extraRects[i], mouse);
        const bool active = i == 0 && view.allIn;
        widgets::buttonCard(renderer, extraRects[i], active ? kActive : (hot ? kButtonHot : kButtonIdle),
                            hot, false);
        widgets::textIn(renderer, extraRects[i], ui(extraKeys[i], cjk), 16,
                        active ? kText : kDim);
    }

    const Rect sideRects[2] = {layout.sideA, layout.sideB};
    const UiKey sideKeys[2] = {UiKey::BetA, UiKey::BetB};
    const Rgba sideAccents[2] = {kAccentLeft, kAccentRight};
    for (int i = 0; i < 2; ++i) {
        const bool selected = view.side == i;
        const bool hot = inside(sideRects[i], mouse);
        Rgba fill = selected ? glass::tint(sideAccents[i], 165) : (hot ? kButtonHot : kButtonIdle);
        widgets::buttonCard(renderer, sideRects[i], fill, hot, false);
        widgets::textIn(renderer, sideRects[i], ui(sideKeys[i], cjk), 16, kText);
    }

    const bool insuranceHot = inside(layout.insurance, mouse);
    widgets::buttonCard(renderer, layout.insurance,
                        view.insured ? kActive : (insuranceHot ? kButtonHot : kButtonIdle),
                        insuranceHot, false);
    const std::string insuranceLabel =
        std::string(view.insured ? "[X] " : "[ ] ") + ui(UiKey::Insurance, cjk);
    widgets::textIn(renderer, layout.insurance, insuranceLabel, 16,
                    view.insured ? kText : kDim);
    const float premiumX = layout.insurance.right() + 16.0f;
    renderer.drawText(std::string(ui(UiKey::Premium, cjk)) + " " + premiumText(view.premium),
                      Vec2{premiumX, layout.insurance.center().y - 6.0f}, cjk ? 14 : 8, kDim);

    const bool startHot = inside(layout.start, mouse);
    widgets::button(renderer, layout.start, ui(UiKey::Start, cjk), startHot, false,
                    view.canStart ? kText : kDim);
    if (!view.canStart) {
        // 点不动的 START：压一层暗色，别让玩家以为点了没反应
        renderer.drawRect(layout.start, Rgba{8, 9, 14, 110});
    }

    widgets::button(renderer, layout.back, ui(UiKey::Back, cjk), inside(layout.back, mouse));
}

Rect hudAddButton() { return Rect{360.0f, 644.0f, 110.0f, 40.0f}; }

void drawHud(Renderer& renderer, const HudView& view, bool cjk) {
    const Rect panel{20.0f, 626.0f, 470.0f, 76.0f};
    glass::drawCard(renderer, panel, glass::tint(kPanel, 215), panelStyle(glass::tint(kPanelEdge, 200), 12.0f));

    const int small = cjk ? 14 : 8;
    const std::string line1 = std::string(ui(UiKey::Odds, cjk)) + "  A " + oddsText(view.oddsA) +
                              "   B " + oddsText(view.oddsB) + "     " +
                              ui(UiKey::Balance, cjk) + " " + moneyText(view.balance);
    renderer.drawText(line1, Vec2{panel.x + 14.0f, panel.y + 12.0f}, small, kText);

    std::string line2;
    if (view.closed) {
        line2 = ui(UiKey::WindowClosed, cjk);
    } else if (view.windowOpen) {
        line2 = std::string(ui(UiKey::WindowOpen, cjk)) + " " + countdownText(view.windowLeft);
        if (view.side == 0) {
            line2 += "   A";
        } else if (view.side == 1) {
            line2 += "   B";
        }
    } else if (view.beforeFirst) {
        line2 = std::string(ui(UiKey::NextWindow, cjk)) + " " + countdownText(view.windowLeft);
    } else {
        line2 = std::string(ui(UiKey::NextWindow, cjk)) + " " + countdownText(view.windowLeft);
    }
    renderer.drawText(line2, Vec2{panel.x + 14.0f, panel.y + 42.0f}, small, kDim);

    if (view.windowOpen) {
        const bool hot = inside(hudAddButton(), renderer.mousePosition());
        const bool enabled = view.canAdd;
        widgets::button(renderer, hudAddButton(), ui(UiKey::AddStake, cjk), hot && enabled, false,
                        enabled ? kText : kDim);
        if (!enabled) {
            renderer.drawRect(hudAddButton(), Rgba{8, 9, 14, 120});
        }
    }
}

Rect settleNextButton() {
    const float width = 1280.0f;
    return Rect{width * 0.5f - 270.0f, 520.0f, 250.0f, 52.0f};
}

Rect settleMenuButton() {
    const float width = 1280.0f;
    return Rect{width * 0.5f + 20.0f, 520.0f, 250.0f, 52.0f};
}

void drawSettle(Renderer& renderer, const SettleView& view, bool cjk) {
    const float width = static_cast<float>(renderer.width());
    const float height = static_cast<float>(renderer.height());
    renderer.drawRect(Rect{0.0f, 0.0f, width, height}, Rgba{8, 9, 14, 190});

    const Rect card{width * 0.5f - 320.0f, 110.0f, 640.0f, 500.0f};
    glass::drawCard(renderer, card, glass::tint(glass::lift(kPanel, 1.15f), 230),
                    panelStyle(Rgba{255, 255, 255, 70}, 18.0f));
    widgets::textAtCenterX(renderer, ui(UiKey::SettleTitle, cjk), card.center().x, card.y + 24.0f,
                           24, kText);

    const CharacterDef* winner = nullptr;
    if (view.outcome == 0) {
        winner = view.left;
    } else if (view.outcome == 1) {
        winner = view.right;
    }
    const std::string headline =
        winner != nullptr ? characterLabel(*winner, cjk) + " " + ui(UiKey::Wins, cjk)
                          : ui(UiKey::Draw, cjk);
    widgets::textAtCenterX(renderer, headline, card.center().x, card.y + 64.0f, 24,
                           view.won ? kText : kDim);

    const std::string sideName =
        view.side == 0 ? (view.left != nullptr ? characterLabel(*view.left, cjk) : "A")
                       : (view.side == 1 ? (view.right != nullptr ? characterLabel(*view.right, cjk) : "B")
                                         : "-");
    const std::string resultText = view.won ? ui(UiKey::BetWin, cjk)
                                            : (view.outcome < 0 ? ui(UiKey::Draw, cjk)
                                                                : ui(UiKey::BetLose, cjk));

    const int labelSize = cjk ? 14 : 8;
    const int valueSize = cjk ? 14 : 8;
    const float labelX = card.x + 50.0f;
    const float valueX = card.x + 300.0f;
    float rowY = card.y + 132.0f;
    const float step = 34.0f;
    auto row = [&](UiKey key, const std::string& value, Rgba valueColor) {
        renderer.drawText(ui(key, cjk), Vec2{labelX, rowY}, labelSize, kDim);
        renderer.drawText(value, Vec2{valueX, rowY}, valueSize, valueColor);
        rowY += step;
    };
    row(UiKey::YourBet, sideName, kText);
    row(UiKey::Result, resultText, view.won ? kText : kDim);
    row(UiKey::Stake, moneyText(view.staked), kText);
    row(UiKey::Premium, view.insured ? premiumText(view.premium) : "-", kDim);
    row(UiKey::Returned, moneyText(view.returned), kText);
    const Rgba profitColor = view.profit > 0.5f ? Rgba{120, 220, 140, 255}
                             : (view.profit < -0.5f ? Rgba{235, 120, 120, 255} : kText);
    row(UiKey::Profit, signedMoneyText(view.profit), profitColor);
    row(UiKey::Balance, moneyText(view.balance), kText);

    const Vec2 mouse = renderer.mousePosition();
    widgets::button(renderer, settleNextButton(), ui(UiKey::NextRound, cjk),
                    inside(settleNextButton(), mouse));
    widgets::button(renderer, settleMenuButton(), ui(UiKey::MainMenu, cjk),
                    inside(settleMenuButton(), mouse), false, kDim);
}

Rect confirmDialogRect() {
    return Rect{1280.0f * 0.5f - 210.0f, 720.0f * 0.5f - 90.0f, 420.0f, 180.0f};
}

Rect confirmYesButton() {
    const Rect dialog = confirmDialogRect();
    return Rect{dialog.x + 40.0f, dialog.bottom() - 72.0f, 120.0f, 44.0f};
}

Rect confirmNoButton() {
    const Rect dialog = confirmDialogRect();
    return Rect{dialog.right() - 160.0f, dialog.bottom() - 72.0f, 120.0f, 44.0f};
}

void drawConfirm(Renderer& renderer, bool cjk, Vec2 mouse) {
    widgets::confirmDialog(renderer, confirmDialogRect(), confirmYesButton(), confirmNoButton(),
                           ui(UiKey::BetVoidConfirm, cjk), cjk, mouse);
}

WindowStatus windowStatus(const BettingEconomy& economy, float elapsed) {
    WindowStatus status;
    const float length = economy.windowSeconds;
    if (length <= 0.0f) {
        status.phase = WindowPhase::Closed;
        return status;
    }
    const float firstStart = economy.window1At;
    // 设计稿 §2：两段窗口在第 15–20 秒、第 30–35 秒；第二段起点 = 第一段 + 15 s。
    const float secondStart = firstStart + 15.0f;

    if (elapsed < firstStart) {
        status.phase = WindowPhase::Before;
        status.left = firstStart - elapsed;
        return status;
    }
    if (elapsed < firstStart + length) {
        status.phase = WindowPhase::Open;
        status.left = firstStart + length - elapsed;
        return status;
    }
    if (elapsed < secondStart) {
        status.phase = WindowPhase::Between;
        status.left = secondStart - elapsed;
        return status;
    }
    if (elapsed < secondStart + length) {
        status.phase = WindowPhase::Open;
        status.left = secondStart + length - elapsed;
        return status;
    }
    status.phase = WindowPhase::Closed;
    return status;
}

} // namespace betui
} // namespace orbduel
