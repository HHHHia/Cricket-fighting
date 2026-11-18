#pragma once

// SDL2 的唯一出口（ADR-001）。其他模块不许 include <SDL.h>（AGENTS 铁律 2）。

#include <SDL.h>
#include <SDL_ttf.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "orbduel/core/Types.hpp"

namespace orbduel {

inline SDL_Color toSdl(Rgba color) {
    return SDL_Color{color.r, color.g, color.b, color.a};
}
inline SDL_FPoint toSdl(Vec2 v) {
    return SDL_FPoint{v.x, v.y};
}

class Renderer {
public:
    Renderer();
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // hidden=true 时不显示窗口（--selftest 用）。fullscreen 只在窗口模式下生效。
    // 逻辑分辨率固定为 width×height：窗口缩放或全屏时 SDL 自动等比缩放居中（16:9 以外留黑边）。
    bool init(int width, int height, const char* title, bool hidden = false,
              bool fullscreen = false);
    void shutdown();
    bool isInitialized() const;

    // 无边框全屏切换；逻辑分辨率与绘制坐标不变。
    void setFullscreen(bool on);
    bool isFullscreen() const;

    // 改逻辑分辨率（= 地图尺寸）。窗口大小不变，viewport 下一帧按新尺寸重算。
    // 选角页换地图时用：大图会被缩放到窗口里显示，不重建窗口。
    void setLogicalSize(int width, int height);

    // ---- 像素模式（ADR-056）----
    // divisor > 1：世界层画进 1/divisor 尺寸的离屏画布，收尾时整块最近邻放大到窗口，
    // 拿低分辨率像素的观感；divisor <= 1 关闭，回到「逻辑坐标直接画窗口」。
    void setPixelDivisor(int divisor);
    int pixelDivisor() const;
    // 本帧的世界层是否画进离屏画布。只影响世界层：菜单 / HUD 永远直画（文字不缩）。
    // 必须在 beginFrame 之前设置，在切到 HUD 之前调 flushPixelWorld()。
    void setPixelWorld(bool on);
    // 世界层收尾：把画布放大贴到窗口的 16:9 区域，之后恢复成窗口直画。
    // 没开画布时是空操作，可以无条件调用。
    void flushPixelWorld();

    // 每帧调用一次，清空 SDL 事件队列并记录本帧按下的键。返回 false 表示窗口被关闭。
    bool pumpEvents();
    bool wasKeyPressed(SDL_Scancode code) const;
    bool shouldClose() const;
    void requestClose();

    // 本帧是否应该整帧跳过绘制。两种情况：
    //   1. 窗口正在被拖动 / 缩放（本帧有 MOVED / SIZE_CHANGED，或系统 capture 了鼠标）
    //   2. 窗口没有输入焦点（Alt+Tab 切走、被别的窗口盖住）
    // 这两种情况下 D3D9 的 Present 会阻塞到窗口重新可见为止；来回快切几次就会累积成
    // 好几秒不处理消息，Windows 5 秒判「未响应」（WER: AppHangTransient）。
    bool shouldSkipDrawing() const;

    // 鼠标：逻辑坐标（窗口被缩放/全屏时已换算回来，和绘制坐标同一坐标系）。clicked = 本帧左键按下过一次。
    Vec2 mousePosition() const;
    bool wasMouseClicked() const;

    // 鼠标键状态，参数用 SDL_BUTTON_LEFT / MIDDLE / RIGHT：
    //   isMouseDown    = 现在是否按住（拖拽用，跨帧有效）
    //   wasMousePressed / wasMouseReleased = 本帧的按下 / 松开边沿
    bool isMouseDown(Uint8 button) const;
    bool wasMousePressed(Uint8 button) const;
    bool wasMouseReleased(Uint8 button) const;

    void beginFrame(Rgba clearColor);
    void endFrame();

    int width() const;
    int height() const;
    float fps() const;

    void drawCircle(Vec2 center, float radius, Rgba color);
    void drawCircleLines(Vec2 center, float radius, Rgba color);
    void drawRing(Vec2 center, float radius, float thickness, Rgba color);
    void drawLine(Vec2 from, Vec2 to, float thickness, Rgba color);
    void drawRect(Rect rect, Rgba color);
    void drawRectLines(Rect rect, float thickness, Rgba color);

    // 填充凸多边形，points 是世界坐标顶点（不自交），count >= 3。
    // 给程序化皮肤用：形状由数据决定，坐标由 game 算好。
    void drawConvexPoly(const Vec2* points, int count, Rgba color);

    // rotationDeg 顺时针为正；scale 只影响绘制尺寸，不影响碰撞。
    void drawSprite(SDL_Texture* texture, Vec2 center, float rotationDeg, float scale, Rgba tint);

    // 非等比缩放版（ADR-061）：spriteScale.x/y 分别是横向 / 纵向的缩放，旋转仍然绕中心。
    // 挤压形变要「沿撞击轴压扁」，等比缩放做不到。x 或 y <= 0 时直接跳过。
    void drawSpriteEx(SDL_Texture* texture, Vec2 center, float rotationDeg, Vec2 spriteScale,
                      Rgba tint);

    // SDL2_ttf 需要外部字体文件；baseSize 是常用字号，其他字号按需缓存。
    bool loadFont(const std::string& ttfPath, int baseSize);
    // 主字体没有的字（例如中文）用这个字体；没加载成功就继续用主字体（会显示成方框）。
    bool loadFallbackFont(const std::string& ttfPath, int baseSize);
    bool hasFallbackFont() const;
    void drawText(const std::string& text, Vec2 position, int fontSize, Rgba color);
    int measureText(const std::string& text, int fontSize) const;

    // 给 AssetCache / Fx 用，别在业务代码里直接拿它画东西。
    SDL_Renderer* backend() const;

    // 把当前帧存成 PNG（调试 / 截图用）。
    bool saveScreenshot(const std::string& path);

private:
    TTF_Font* fontFor(int fontSize, bool fallback) const;
    // 窗口像素坐标 → 逻辑坐标（窗口被缩放/全屏时换算，未缩放时原样返回）。
    Vec2 toLogical(int windowX, int windowY) const;
    // 按当前输出像素尺寸重算缩放与居中偏移；逻辑分辨率固定为 width_×height_。
    void updateViewport();
    // 逻辑坐标 → 加过 letterbox 偏移的绘制坐标。所有 draw* 内部都过这一层。
    Vec2 device(Vec2 point) const;
    // 画一圈带宽度的圆环（一次 geometry 提交）。分成很多小段单独画会在弦接缝处露白点。
    void drawRingBand(Vec2 center, float radius, float halfThickness, Rgba color);
    // 按当前绘制目标（窗口 / 离屏画布）建好像素画布，尺寸不变时复用。
    void ensureCanvas(int w, int h);
    // 最细一笔在「当前绘制目标」里能画多细：直画窗口时按输出像素算，画进画布时就是半个像素。
    float minHalfPx() const;
    // 逻辑字号 → 当前目标实际用的字号；画布模式下低于可读下限就抬到下限。
    int effectiveFontSize(int fontSize, bool fallback) const;

    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;

    std::string fontPath_;
    int baseFontSize_ = 16;
    mutable std::unordered_map<int, TTF_Font*> fonts_;

    std::string fallbackFontPath_;
    int fallbackBaseFontSize_ = 16;
    mutable std::unordered_map<int, TTF_Font*> fallbackFonts_;

    std::vector<SDL_Scancode> pressedKeys_;
    Vec2 mousePosition_{};
    bool mouseClicked_ = false;
    // 下标 0/1/2 = 左/中/右，对应 SDL_BUTTON_LEFT/MIDDLE/RIGHT
    bool mouseDown_[3] = {false, false, false};
    bool mousePressed_[3] = {false, false, false};
    bool mouseReleased_[3] = {false, false, false};
    bool closed_ = false;
    bool initialized_ = false;
    bool fullscreen_ = false;
    // 本帧有窗口移动 / 缩放事件 → 这一帧整帧不画（合并绘制命令也不发，避免 Present 阻塞）
    bool windowMoving_ = false;
    // 窗口当前有没有输入焦点。失去焦点时 present 会阻塞在 DWM 上，必须跳过绘制。
    bool focused_ = true;
    bool drawingSuppressed_ = false;
    int width_ = 0;
    int height_ = 0;
    // 逻辑分辨率在窗口里实际占的像素矩形（居中，可能带黑边）
    SDL_Rect viewport_{0, 0, 0, 0};
    float viewportScale_ = 1.0f;
    // 内容原点相对窗口原点的逻辑位移；SDL 的 viewport 平移在 D3D 后端不生效，
    // 所以居中靠绘制时自己加（见 device()）。
    Vec2 logicalOffset_{};
    // 像素模式：离屏画布（1/divisor 分辨率）与「本帧世界层是否画进去」。
    SDL_Texture* canvas_ = nullptr;
    int canvasW_ = 0;
    int canvasH_ = 0;
    int pixelDivisor_ = 1;
    bool pixelWorld_ = false;
    // 本帧是否真的在画布上画（canvas_ 建成了才算）；绘制函数靠它决定坐标怎么换算。
    bool canvasActive_ = false;
    // 逻辑坐标 → 画布像素的比例（= canvasW_ / width_）；不在画布上时是 1。
    float canvasScale_ = 1.0f;
    // 本帧的清屏色：画布收尾要把窗口也清一遍，补 letterbox 的黑边。
    Rgba lastClear_{};
    std::uint32_t lastTickMs_ = 0;
};

} // namespace orbduel
