#pragma once

// 玻璃卡片（game 层内部头，Menu / MapEditor 共用，不进 include/orbduel）。
//
// SDL_Renderer 没有 shader，做不出真正的背景模糊和折射，这里是「磨砂玻璃」的视觉近似：
//   外阴影 + 半透明主体 + 顶部高光带 + 外沿亮边 + 顶沿镜面线
// 圆角用凸多边形拼（drawConvexPoly），描边逐段 drawLine。
//
// 用法：drawCard(renderer, box, 原面板颜色)；半径 / 高光强度可用 Style 改。

#include <algorithm>
#include <cmath>

#include "orbduel/core/Types.hpp"
#include "orbduel/render/Renderer.hpp"

namespace orbduel {
namespace glass {

constexpr int kCornerSegments = 5;
constexpr int kMaxPoints = 4 * (kCornerSegments + 1);

struct Style {
    float radius = 10.0f;
    float edgeThickness = 1.0f;
    Rgba edge{255, 255, 255, 46};      // 外沿亮边
    Rgba topEdge{255, 255, 255, 96};   // 顶沿那条更亮的镜面线
    bool shadowOn = true;
    float shadowOffset = 3.0f;
    Rgba shadowColor{0, 0, 0, 60};
    int glossAlpha = 34;               // 顶部高光带最亮处
    float glossHeight = 12.0f;
};

// 圆角矩形的边界点（顺时针、凸），写入 out，返回点数。
inline int roundedRectPoints(Rect box, float radius, Vec2* out) {
    if (out == nullptr) {
        return 0;
    }
    const float maxRadius = std::min(box.w, box.h) * 0.5f;
    const float r = clampf(radius, 0.0f, maxRadius);
    if (r < 0.5f) {
        out[0] = Vec2{box.left(), box.top()};
        out[1] = Vec2{box.right(), box.top()};
        out[2] = Vec2{box.right(), box.bottom()};
        out[3] = Vec2{box.left(), box.bottom()};
        return 4;
    }

    // 四个角的圆心（左上 / 右上 / 右下 / 左下）和各自的起始弧度。
    // y 轴向下，所以弧度增大 = 顺时针，正好绕一圈。
    const Vec2 centers[4] = {
        Vec2{box.left() + r, box.top() + r},
        Vec2{box.right() - r, box.top() + r},
        Vec2{box.right() - r, box.bottom() - r},
        Vec2{box.left() + r, box.bottom() - r},
    };
    const float startAngles[4] = {kPi, -kPi * 0.5f, 0.0f, kPi * 0.5f};

    int count = 0;
    for (int corner = 0; corner < 4; ++corner) {
        for (int i = 0; i <= kCornerSegments; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(kCornerSegments);
            const float angle = startAngles[corner] + t * (kPi * 0.5f);
            out[count].x = centers[corner].x + std::cos(angle) * r;
            out[count].y = centers[corner].y + std::sin(angle) * r;
            ++count;
        }
    }
    return count;
}

// 色调降透明度：让卡片透出背景，玻璃感主要靠亮边和高光立起来。
inline Rgba tint(Rgba base, int alpha) {
    const int clamped = std::max(0, std::min(255, alpha));
    return Rgba{base.r, base.g, base.b, static_cast<unsigned char>(clamped)};
}

// 提亮 RGB（不动 alpha）：深色面板直接当玻璃会显得发闷，先抬一档再叠高光。
inline Rgba lift(Rgba base, float factor) {
    const float r = clampf(static_cast<float>(base.r) * factor, 0.0f, 255.0f);
    const float g = clampf(static_cast<float>(base.g) * factor, 0.0f, 255.0f);
    const float b = clampf(static_cast<float>(base.b) * factor, 0.0f, 255.0f);
    return Rgba{static_cast<unsigned char>(r + 0.5f), static_cast<unsigned char>(g + 0.5f),
                static_cast<unsigned char>(b + 0.5f), base.a};
}

inline void drawCard(Renderer& renderer, Rect box, Rgba fill, const Style& style = Style{}) {
    if (box.w <= 0.0f || box.h <= 0.0f) {
        return;
    }
    Vec2 points[kMaxPoints];

    // 1) 外阴影：同形状下移一点，给卡片「浮起来」的感觉
    if (style.shadowOn) {
        const Rect shadowBox{box.x, box.y + style.shadowOffset, box.w, box.h};
        const int shadowCount = roundedRectPoints(shadowBox, style.radius, points);
        renderer.drawConvexPoly(points, shadowCount, style.shadowColor);
    }

    // 2) 主体
    const int count = roundedRectPoints(box, style.radius, points);
    renderer.drawConvexPoly(points, count, fill);

    // 3) 顶部高光带：从顶沿往下 alpha 递减，叠出「玻璃有厚度」。
    // 用 2px 一条的密集层做渐变（层数太少会在深色卡上看到硬边）。
    if (style.glossAlpha > 0 && style.glossHeight >= 2.0f) {
        const float inset = std::max(2.0f, style.radius);
        const float width = box.w - inset * 2.0f;
        int layers = static_cast<int>(style.glossHeight / 3.0f);
        if (layers < 1) {
            layers = 1;
        }
        if (layers > 12) {
            layers = 12;
        }
        const float layerHeight = style.glossHeight / static_cast<float>(layers);
        if (width > 0.0f && layerHeight >= 1.0f) {
            for (int i = 0; i < layers; ++i) {
                const float t = 1.0f - static_cast<float>(i) / static_cast<float>(layers);
                // 平方衰减：顶沿最亮，往下很快收敛，接近真实的镜面反射
                const float curve = t * t;
                const int alpha = static_cast<int>(static_cast<float>(style.glossAlpha) * curve);
                if (alpha <= 0) {
                    continue;
                }
                renderer.drawRect(Rect{box.x + inset,
                                       box.y + 1.0f + static_cast<float>(i) * layerHeight, width,
                                       layerHeight + 0.5f},
                                  Rgba{255, 255, 255, static_cast<unsigned char>(alpha)});
            }
        }
    }

    // 4) 外沿亮边：逐段描一圈（圆角也能跟上）
    if (style.edgeThickness > 0.0f) {
        for (int i = 0; i < count; ++i) {
            const Vec2& a = points[i];
            const Vec2& b = points[(i + 1) % count];
            renderer.drawLine(a, b, style.edgeThickness, style.edge);
        }
    }

    // 5) 顶沿镜面线：比周围亮，模拟光源从上打下来
    if (style.topEdge.a > style.edge.a) {
        const float r = clampf(style.radius, 0.0f, std::min(box.w, box.h) * 0.5f);
        renderer.drawLine(Vec2{box.left() + r, box.top()}, Vec2{box.right() - r, box.top()},
                          style.edgeThickness, style.topEdge);
    }
}

// 按钮专用：半径小一点，悬停态换成更亮的玻璃。
inline void drawCardButton(Renderer& renderer, Rect box, Rgba fill, bool hot) {
    Style style;
    style.radius = std::min(14.0f, box.h * 0.5f);
    style.glossAlpha = hot ? 64 : 38;
    style.glossHeight = 14.0f;
    style.edge = hot ? Rgba{255, 255, 255, 110} : Rgba{255, 255, 255, 58};
    style.topEdge = hot ? Rgba{255, 255, 255, 170} : Rgba{255, 255, 255, 110};
    style.shadowColor.a = 44;
    style.shadowOffset = 4.0f;
    drawCard(renderer, box, tint(lift(fill, 1.55f), hot ? 214 : 198), style);
}

} // namespace glass
} // namespace orbduel
