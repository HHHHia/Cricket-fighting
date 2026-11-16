#pragma once

// render/ui 内部头（不进 include/orbduel）：菜单与地图编辑器共用的配色、命中判定和控件绘制。
//
// 这两块界面原来各写一份 kText / kButtonIdle / inside() / 按钮 / 确认框，
// 改一个颜色要改两处，两边还会慢慢漂移。现在收成一份。
//
// 只画，不读文件、不碰 match / game 的状态：调用方给矩形和文案。

#include <string>

#include "orbduel/core/Types.hpp"
#include "orbduel/render/Renderer.hpp"
#include "GlassCard.hpp"
#include "UiText.hpp"

namespace orbduel {

// ---------- 配色 ----------

inline constexpr Rgba kBackground{10, 11, 16, 255};
inline constexpr Rgba kPanel{22, 25, 36, 235};
inline constexpr Rgba kPanelEdge{70, 85, 130, 255};
inline constexpr Rgba kText{235, 240, 255, 255};
inline constexpr Rgba kDim{150, 160, 190, 255};
inline constexpr Rgba kAccent{255, 130, 60, 255};      // 编辑器工具条 / 选中态
inline constexpr Rgba kAccentLeft{255, 130, 60, 255};  // 左侧玩家
inline constexpr Rgba kAccentRight{90, 160, 255, 255}; // 右侧玩家
inline constexpr Rgba kButtonIdle{34, 39, 56, 255};
inline constexpr Rgba kButtonHot{56, 66, 96, 255};
inline constexpr Rgba kActive{70, 52, 30, 255};        // 选中的胶囊按钮
inline constexpr Rgba kDangerHot{158, 46, 52, 255};    // 危险按钮悬停
inline constexpr Rgba kConfirmMask{6, 7, 12, 200};
inline constexpr Rgba kObstacleFill{74, 82, 112, 255};
inline constexpr Rgba kWarn{255, 170, 90, 255};
inline constexpr Rgba kShrinkRing{200, 110, 110, 180};
inline constexpr Rgba kGrid{255, 255, 255, 22};
inline constexpr Rgba kGridDot{255, 255, 255, 80};
inline constexpr Rgba kSnapHint{255, 190, 120, 150};

// 团队作战的四支队伍色：菜单里的队伍框标题 / 描边、对局里球外面那圈队伍色环共用。
inline constexpr Rgba kTeamColors[4] = {
    {224, 78, 78, 255},   // RED
    {78, 132, 232, 255},  // BLUE
    {92, 200, 124, 255},  // GREEN
    {230, 196, 80, 255},  // YELLOW
};

// 队伍号 → 颜色；越界按 0 号队算，别让一个坏下标把颜色表读到界外。
inline Rgba teamColor(int team) {
    constexpr int count = static_cast<int>(sizeof(kTeamColors) / sizeof(kTeamColors[0]));
    if (team < 0) {
        return kTeamColors[0];
    }
    return kTeamColors[team % count];
}

namespace widgets {

// 点是否落在矩形内（含边界）。
inline bool inside(Rect box, Vec2 point) {
    return point.x >= box.x && point.x <= box.right() && point.y >= box.y &&
           point.y <= box.bottom();
}

// 水平居中、顶边贴 y 写字。
inline void textAtCenterX(Renderer& renderer, const std::string& text, float centerX, float y,
                          int fontSize, Rgba color) {
    const int width = renderer.measureText(text, fontSize);
    renderer.drawText(text, Vec2{centerX - static_cast<float>(width) * 0.5f, y}, fontSize, color);
}

// 在 box 里水平、垂直都居中写字。
inline void textIn(Renderer& renderer, Rect box, const std::string& text, int fontSize,
                   Rgba color) {
    textAtCenterX(renderer, text, box.center().x,
                  box.center().y - static_cast<float>(fontSize) * 0.5f, fontSize, color);
}

// 玻璃按钮的玻璃样式：hot 提亮边缘和高光，dangerHot 换红边。
inline glass::Style buttonStyle(bool hot, bool dangerHot) {
    glass::Style style;
    style.radius = 13.0f;
    style.glossAlpha = hot ? 60 : 36;
    style.glossHeight = 13.0f;
    style.edge = hot ? Rgba{255, 255, 255, 106} : Rgba{255, 255, 255, 56};
    if (dangerHot) {
        style.edge = Rgba{255, 150, 150, 130};
    }
    style.topEdge = hot ? Rgba{255, 255, 255, 170} : Rgba{255, 255, 255, 110};
    style.shadowColor.a = 44;
    style.shadowOffset = 4.0f;
    return style;
}

// 按钮底板，不含文字（语言按钮那种自绘文字的地方也用它，保证底板一致）。
inline void buttonCard(Renderer& renderer, Rect box, Rgba fill, bool hot, bool dangerHot) {
    glass::drawCard(renderer, box, glass::tint(glass::lift(fill, 1.55f), hot ? 212 : 198),
                    buttonStyle(hot, dangerHot));
}

// 主按钮：danger 的按钮悬停时红底白字（退出类操作），普通按钮只提亮不换色系。
inline void button(Renderer& renderer, Rect box, const std::string& label, bool hot,
                   bool danger = false, Rgba textColor = kText) {
    const bool dangerHot = danger && hot;

    Rgba fill = kButtonIdle;
    if (dangerHot) {
        fill = kDangerHot;
    } else if (hot) {
        fill = kButtonHot;
    }
    buttonCard(renderer, box, fill, hot, dangerHot);
    textIn(renderer, box, label, 16, dangerHot ? kText : textColor);
}

// 模态确认框：全屏压暗 + 玻璃卡片 + 问句 + 是/否。
inline void confirmDialog(Renderer& renderer, Rect dialog, Rect yes, Rect no,
                          const std::string& question, bool cjk, Vec2 mouse) {
    const Rect screen{0.0f, 0.0f, static_cast<float>(renderer.width()),
                      static_cast<float>(renderer.height())};
    renderer.drawRect(screen, kConfirmMask);

    glass::Style style;
    style.radius = 16.0f;
    style.edgeThickness = 2.0f;
    style.glossAlpha = 30;
    style.edge = Rgba{255, 255, 255, 70};
    glass::drawCard(renderer, dialog, glass::tint(glass::lift(kPanel, 1.2f), 225), style);

    textIn(renderer, Rect{dialog.x, dialog.y + 26.0f, dialog.w, 30.0f}, question, 16, kText);
    button(renderer, yes, ui(UiKey::Yes, cjk), inside(yes, mouse), true);
    button(renderer, no, ui(UiKey::No, cjk), inside(no, mouse));
}

} // namespace widgets
} // namespace orbduel
