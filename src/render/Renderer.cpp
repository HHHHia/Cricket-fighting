#include "orbduel/render/Renderer.hpp"

#include <SDL_image.h>

#include <algorithm>
#include <cmath>

namespace orbduel {

namespace {

// SDL_BUTTON_LEFT/MIDDLE/RIGHT → 0/1/2；其他键（滚轮、侧键）返回 -1，不参与状态记录。
int buttonIndex(Uint8 button) {
    if (button == SDL_BUTTON_LEFT) {
        return 0;
    }
    if (button == SDL_BUTTON_MIDDLE) {
        return 1;
    }
    if (button == SDL_BUTTON_RIGHT) {
        return 2;
    }
    return -1;
}

// 字号缓存整表释放。正文字体和中文回退字体各有一张表，关闭逻辑是同一份。
void closeFonts(std::unordered_map<int, TTF_Font*>& fonts) {
    for (auto& entry : fonts) {
        if (entry.second != nullptr) {
            TTF_CloseFont(entry.second);
        }
    }
    fonts.clear();
}

// 换字体：清掉旧的字号缓存，把 baseSize 这一档先打开。两张表共用。
bool openFont(std::unordered_map<int, TTF_Font*>& fonts, const std::string& path, int baseSize) {
    if (TTF_WasInit() == 0 && TTF_Init() != 0) {
        return false;
    }
    closeFonts(fonts);
    TTF_Font* font = TTF_OpenFont(path.c_str(), baseSize);
    if (font == nullptr) {
        return false;
    }
    fonts[baseSize] = font;
    return true;
}

} // namespace

Renderer::Renderer() = default;

Renderer::~Renderer() { shutdown(); }

bool Renderer::init(int width, int height, const char* title, bool hidden, bool fullscreen) {
    if (initialized_) {
        return true;
    }

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        return false;
    }

    Uint32 flags = SDL_WINDOW_SHOWN;
    if (hidden) {
        flags = SDL_WINDOW_HIDDEN;
    } else {
        flags |= SDL_WINDOW_RESIZABLE;
        if (fullscreen) {
            // 无边框全屏：切回来不会黑屏闪屏，也不需要改绘制代码
            flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
        }
    }

    window_ = SDL_CreateWindow(title,
                               SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               width, height, flags);
    if (window_ == nullptr) {
        SDL_Quit();
        return false;
    }

    renderer_ = SDL_CreateRenderer(window_, -1,
                                   SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (renderer_ == nullptr) {
        renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED);
    }
    if (renderer_ == nullptr) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
        SDL_Quit();
        return false;
    }

    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    // 逻辑分辨率固定为地图尺寸：窗口随便改大小 / 全屏，绘制坐标都按这一套算。
    // viewport 自己算（不用 SDL_RenderSetLogicalSize）：D3D 全屏下 SDL 的自动居中会算错。
    width_ = width;
    height_ = height;
    fullscreen_ = fullscreen && !hidden;
    focused_ = (SDL_GetWindowFlags(window_) & SDL_WINDOW_INPUT_FOCUS) != 0;
    updateViewport();
    lastTickMs_ = SDL_GetTicks();
    initialized_ = true;
    return true;
}

void Renderer::updateViewport() {
    if (renderer_ == nullptr || window_ == nullptr) {
        return;
    }
    // 输出像素尺寸才是绘制坐标真正落到的空间；高 DPI 下 window size 会小于它。
    int outWidth = 0;
    int outHeight = 0;
    SDL_GetRendererOutputSize(renderer_, &outWidth, &outHeight);
    if (outWidth <= 0 || outHeight <= 0 || width_ <= 0 || height_ <= 0) {
        return;
    }
    const float scaleX = static_cast<float>(outWidth) / static_cast<float>(width_);
    const float scaleY = static_cast<float>(outHeight) / static_cast<float>(height_);
    const float scale = scaleX < scaleY ? scaleX : scaleY;

    viewport_.w = static_cast<int>(std::lround(static_cast<float>(width_) * scale));
    viewport_.h = static_cast<int>(std::lround(static_cast<float>(height_) * scale));
    viewport_.x = (outWidth - viewport_.w) / 2;
    viewport_.y = (outHeight - viewport_.h) / 2;
    viewportScale_ = scale;
    logicalOffset_ = Vec2{static_cast<float>(viewport_.x) / scale,
                          static_cast<float>(viewport_.y) / scale};

    // 只用 SDL 的缩放功能；居中偏移由 device() 在绘制坐标上补。
    // 不能指望 SDL_RenderSetViewport 做平移：D3D 后端（SDL 2.32）下 viewport 的
    // x/y 不生效，只有 w/h 参与缩放计算，结果就是内容永远贴左上角。
    SDL_RenderSetViewport(renderer_, nullptr);
    SDL_RenderSetScale(renderer_, scale, scale);
}

Vec2 Renderer::device(Vec2 point) const {
    return Vec2{point.x + logicalOffset_.x, point.y + logicalOffset_.y};
}

void Renderer::setFullscreen(bool on) {
    if (window_ == nullptr || on == fullscreen_) {
        return;
    }
    SDL_SetWindowFullscreen(window_, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    fullscreen_ = on;
    updateViewport();
}

bool Renderer::isFullscreen() const { return fullscreen_; }

void Renderer::setLogicalSize(int width, int height) {
    if (width <= 0 || height <= 0) {
        return;
    }
    width_ = width;
    height_ = height;
    updateViewport();
}

void Renderer::shutdown() {
    closeFonts(fonts_);
    fontPath_.clear();
    closeFonts(fallbackFonts_);
    fallbackFontPath_.clear();

    if (renderer_ != nullptr) {
        SDL_DestroyRenderer(renderer_);
        renderer_ = nullptr;
    }
    if (window_ != nullptr) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    if (TTF_WasInit() != 0) {
        TTF_Quit();
    }
    if (initialized_) {
        SDL_Quit();
    }
    initialized_ = false;
}

bool Renderer::isInitialized() const { return initialized_; }

bool Renderer::pumpEvents() {
    pressedKeys_.clear();
    mouseClicked_ = false;
    windowMoving_ = false;
    for (int i = 0; i < 3; ++i) {
        mousePressed_[i] = false;
        mouseReleased_[i] = false;
    }
    SDL_Event event;
    while (SDL_PollEvent(&event) != 0) {
        if (event.type == SDL_QUIT) {
            closed_ = true;
        } else if (event.type == SDL_KEYDOWN) {
            pressedKeys_.push_back(event.key.keysym.scancode);
        } else if (event.type == SDL_MOUSEMOTION) {
            mousePosition_ = toLogical(event.motion.x, event.motion.y);
        } else if (event.type == SDL_MOUSEBUTTONDOWN) {
            mousePosition_ = toLogical(event.button.x, event.button.y);
            const int index = buttonIndex(event.button.button);
            if (index >= 0) {
                mouseDown_[index] = true;
                mousePressed_[index] = true;
            }
            if (event.button.button == SDL_BUTTON_LEFT) {
                mouseClicked_ = true;
            }
        } else if (event.type == SDL_MOUSEBUTTONUP) {
            mousePosition_ = toLogical(event.button.x, event.button.y);
            const int index = buttonIndex(event.button.button);
            if (index >= 0) {
                mouseDown_[index] = false;
                mouseReleased_[index] = true;
            }
        } else if (event.type == SDL_WINDOWEVENT) {
            if (event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
                focused_ = true;
            } else if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                focused_ = false;
            } else if (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                       event.window.event == SDL_WINDOWEVENT_RESIZED) {
                windowMoving_ = true;
                updateViewport();
            } else if (event.window.event == SDL_WINDOWEVENT_MOVED) {
                windowMoving_ = true;
            }
        }
    }
    return !closed_;
}

Vec2 Renderer::toLogical(int windowX, int windowY) const {
    if (viewportScale_ <= 0.0f) {
        return Vec2{static_cast<float>(windowX), static_cast<float>(windowY)};
    }
    return Vec2{(static_cast<float>(windowX) - static_cast<float>(viewport_.x)) / viewportScale_,
                (static_cast<float>(windowY) - static_cast<float>(viewport_.y)) / viewportScale_};
}

bool Renderer::wasKeyPressed(SDL_Scancode code) const {
    for (SDL_Scancode pressed : pressedKeys_) {
        if (pressed == code) {
            return true;
        }
    }
    return false;
}

bool Renderer::shouldClose() const { return closed_; }
void Renderer::requestClose() { closed_ = true; }

Vec2 Renderer::mousePosition() const { return mousePosition_; }
bool Renderer::wasMouseClicked() const { return mouseClicked_; }

bool Renderer::isMouseDown(Uint8 button) const {
    const int index = buttonIndex(button);
    return index >= 0 && mouseDown_[index];
}

bool Renderer::wasMousePressed(Uint8 button) const {
    const int index = buttonIndex(button);
    return index >= 0 && mousePressed_[index];
}

bool Renderer::wasMouseReleased(Uint8 button) const {
    const int index = buttonIndex(button);
    return index >= 0 && mouseReleased_[index];
}

void Renderer::beginFrame(Rgba clearColor) {
    // 拖动 / 缩放窗口时整帧跳过绘制：Windows 的窗口移动是模态循环，D3D9 的
    // SDL_RenderPresent 会在里面阻塞好几秒，系统于是把这个进程标成「未响应」
    // （WER: AppHangTransient）。这一帧什么都不发，画面停在上一次的内容，
    // 拖动过程中本来也没人看画面。
    drawingSuppressed_ = shouldSkipDrawing();
    if (drawingSuppressed_) {
        return;
    }

    // SDL_RenderClear 会忽略 viewport、清整个窗口（SDL_render.h），所以 letterbox 区域
    // 拿到的是 clearColor 而不是纯黑——先清一次黑没有任何作用，只会被下面这次覆盖。
    // 想要纯黑边只能在 updateViewport 之后自己画边框矩形。
    // 每帧按当前窗口尺寸重算居中 viewport：拖动窗口 / 切全屏都能立刻跟上
    updateViewport();

    const SDL_Color color = toSdl(clearColor);
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_RenderClear(renderer_);
}

void Renderer::endFrame() {
    if (drawingSuppressed_) {
        drawingSuppressed_ = false;
        return;
    }
    SDL_RenderPresent(renderer_);
}

bool Renderer::shouldSkipDrawing() const {
    // 失焦（Alt+Tab 切走 / 被盖住）：D3D9 的 Present 会阻塞到窗口重新可见，
    // 来回快切就是在反复阻塞，系统会判「未响应」。
    if (!focused_) {
        return true;
    }
    if (windowMoving_) {
        return true;
    }
    // 系统拖拽 / 缩放窗口时会 SetCapture，SDL 把它映射成 MOUSE_CAPTURE。
    // 这期间 Present 会一直阻塞到松手（实测一次拖动卡了 3.4 秒）。
    if (window_ != nullptr) {
        const Uint32 flags = SDL_GetWindowFlags(window_);
        if ((flags & SDL_WINDOW_MOUSE_CAPTURE) != 0) {
            return true;
        }
    }
    return false;
}

int Renderer::width() const { return width_; }
int Renderer::height() const { return height_; }

float Renderer::fps() const {
    const std::uint32_t now = SDL_GetTicks();
    const std::uint32_t delta = now - lastTickMs_;
    if (delta == 0) {
        return 0.0f;
    }
    return 1000.0f / static_cast<float>(delta);
}

void Renderer::drawCircle(Vec2 center, float radius, Rgba color) {
    if (drawingSuppressed_ || radius <= 0.5f) {
        return;
    }
    // 防御：半径来自数据（障碍物 / 特效），异常的大值会让顶点数爆炸
    if (radius > 4096.0f) {
        radius = 4096.0f;
    }
    // 三角扇填充。不能用扫描线：SDL 在 SDL_RenderSetScale 生效时会把「线」裁到
    // 窗口大小的矩形（填充矩形不裁），大地图上半径大的圆会被削掉一大块。
    const Vec2 at = device(center);
    const SDL_Color c = toSdl(color);
    constexpr int kSegments = 48;
    SDL_Vertex verts[kSegments + 2];   // 圆心 + 首尾重合的 48+1 个边缘点
    verts[0].position = toSdl(at);
    verts[0].color = c;
    verts[0].tex_coord = SDL_FPoint{0.0f, 0.0f};
    for (int i = 0; i <= kSegments; ++i) {
        const float angle = (2.0f * kPi) * static_cast<float>(i) / static_cast<float>(kSegments);
        verts[i + 1].position = toSdl(at + Vec2{std::cos(angle), std::sin(angle)} * radius);
        verts[i + 1].color = c;
        verts[i + 1].tex_coord = SDL_FPoint{0.0f, 0.0f};
    }
    int indices[kSegments * 3];
    for (int i = 0; i < kSegments; ++i) {
        indices[i * 3 + 0] = 0;
        indices[i * 3 + 1] = i + 1;
        indices[i * 3 + 2] = i + 2;
    }
    SDL_RenderGeometry(renderer_, nullptr, verts, kSegments + 2, indices, kSegments * 3);
}

void Renderer::drawRingBand(Vec2 center, float radius, float halfThickness, Rgba color) {
    if (drawingSuppressed_ || radius <= 0.0f || halfThickness <= 0.0f) {
        return;
    }
    if (radius > 4096.0f) {
        radius = 4096.0f;
    }
    const Vec2 at = device(center);
    const SDL_Color c = toSdl(color);
    constexpr int kSegments = 48;
    // 最细也要占满 1 个输出像素：地图缩放 0.667 时，1 个逻辑像素只有 0.67 像素宽，
    // 三角形覆盖不到整格，圆环会变成虚线。
    const float minHalf = 0.75f / (viewportScale_ > 0.01f ? viewportScale_ : 1.0f);
    const float half = halfThickness > minHalf ? halfThickness : minHalf;
    float outerR = radius + half;
    float innerR = radius - half;
    if (innerR < 0.0f) {
        innerR = 0.0f;
    }
    SDL_Vertex verts[(kSegments + 1) * 2];
    for (int i = 0; i <= kSegments; ++i) {
        const float angle = (2.0f * kPi) * static_cast<float>(i) / static_cast<float>(kSegments);
        const Vec2 dir{std::cos(angle), std::sin(angle)};
        SDL_Vertex& outer = verts[i * 2 + 0];
        SDL_Vertex& inner = verts[i * 2 + 1];
        outer.position = toSdl(at + dir * outerR);
        outer.color = c;
        outer.tex_coord = SDL_FPoint{0.0f, 0.0f};
        inner.position = toSdl(at + dir * innerR);
        inner.color = c;
        inner.tex_coord = SDL_FPoint{0.0f, 0.0f};
    }
    int indices[kSegments * 6];
    for (int i = 0; i < kSegments; ++i) {
        const int o0 = i * 2 + 0;
        const int i0 = i * 2 + 1;
        const int o1 = (i + 1) * 2 + 0;
        const int i1 = (i + 1) * 2 + 1;
        indices[i * 6 + 0] = o0;
        indices[i * 6 + 1] = o1;
        indices[i * 6 + 2] = i1;
        indices[i * 6 + 3] = o0;
        indices[i * 6 + 4] = i1;
        indices[i * 6 + 5] = i0;
    }
    SDL_RenderGeometry(renderer_, nullptr, verts, (kSegments + 1) * 2, indices,
                       kSegments * 6);
}

void Renderer::drawCircleLines(Vec2 center, float radius, Rgba color) {
    drawRingBand(center, radius, 0.5f, color);
}

void Renderer::drawRing(Vec2 center, float radius, float thickness, Rgba color) {
    const float half = thickness * 0.5f < 0.5f ? 0.5f : thickness * 0.5f;
    drawRingBand(center, radius, half, color);
}

void Renderer::drawLine(Vec2 from, Vec2 to, float thickness, Rgba color) {
    if (drawingSuppressed_) {
        return;
    }
    const Vec2 a = device(from);
    const Vec2 b = device(to);
    const Vec2 delta = b - a;
    const float len = lengthOf(delta);
    if (len <= 0.0001f) {
        return;
    }
    // 用 4 个顶点拼一条带子，而不是 SDL_RenderDrawLineF：
    // 后者在 SDL_RenderSetScale 生效时会被裁到「窗口大小」的矩形里，
    // 1920 的地图缩到 1280 窗口后，x>1280 / y>720 的线会整段消失。
    // 厚度同样封顶，避免数据里的异常值把顶点数放大。
    float half = thickness * 0.5f;
    if (half < 0.5f) {
        half = 0.5f;
    }
    // 同上：最细 1 个输出像素，否则缩放后会断成虚线
    const float minHalf = 0.75f / (viewportScale_ > 0.01f ? viewportScale_ : 1.0f);
    if (half < minHalf) {
        half = minHalf;
    }
    if (half > 32.0f) {
        half = 32.0f;
    }
    const Vec2 normal{-delta.y / len * half, delta.x / len * half};
    const SDL_Color c = toSdl(color);
    const Vec2 quad[4] = {a + normal, b + normal, b - normal, a - normal};
    SDL_Vertex verts[4];
    for (int i = 0; i < 4; ++i) {
        verts[i].position = toSdl(quad[i]);
        verts[i].color = c;
        verts[i].tex_coord = SDL_FPoint{0.0f, 0.0f};
    }
    const int indices[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(renderer_, nullptr, verts, 4, indices, 6);
}

void Renderer::drawRect(Rect rect, Rgba color) {
    if (drawingSuppressed_) {
        return;
    }
    const SDL_Color c = toSdl(color);
    SDL_SetRenderDrawColor(renderer_, c.r, c.g, c.b, c.a);
    const Vec2 at = device(Vec2{rect.x, rect.y});
    SDL_FRect r{at.x, at.y, rect.w, rect.h};
    SDL_RenderFillRectF(renderer_, &r);
}

void Renderer::drawRectLines(Rect rect, float thickness, Rgba color) {
    if (drawingSuppressed_) {
        return;
    }
    if (thickness <= 1.0f) {
        // 同样避开 SDL_RenderDrawRectF（走线裁剪那条路），四条边各画一条带子
        const Vec2 topLeft{rect.x, rect.y};
        const Vec2 topRight{rect.x + rect.w, rect.y};
        const Vec2 bottomRight{rect.x + rect.w, rect.y + rect.h};
        const Vec2 bottomLeft{rect.x, rect.y + rect.h};
        drawLine(topLeft, topRight, 1.0f, color);
        drawLine(topRight, bottomRight, 1.0f, color);
        drawLine(bottomRight, bottomLeft, 1.0f, color);
        drawLine(bottomLeft, topLeft, 1.0f, color);
        return;
    }
    // 粗边框走 drawLine（它自己会加偏移），这里传未偏移的逻辑坐标
    const Vec2 topLeft{rect.x, rect.y};
    const Vec2 topRight{rect.x + rect.w, rect.y};
    const Vec2 bottomRight{rect.x + rect.w, rect.y + rect.h};
    const Vec2 bottomLeft{rect.x, rect.y + rect.h};
    drawLine(topLeft, topRight, thickness, color);
    drawLine(topRight, bottomRight, thickness, color);
    drawLine(bottomRight, bottomLeft, thickness, color);
    drawLine(bottomLeft, topLeft, thickness, color);
}

void Renderer::drawConvexPoly(const Vec2* points, int count, Rgba color) {
    if (drawingSuppressed_ || renderer_ == nullptr || points == nullptr || count < 3) {
        return;
    }
    // 凸多边形从 0 号顶点扇形三角化，正好 count-2 个三角形
    const SDL_Color c = toSdl(color);
    std::vector<SDL_Vertex> vertices;
    vertices.reserve(static_cast<std::size_t>(count - 2) * 3);
    for (int i = 1; i + 1 < count; ++i) {
        for (const Vec2& p : {points[0], points[i], points[i + 1]}) {
            SDL_Vertex vertex{};
            vertex.position = toSdl(device(p));
            vertex.color = c;
            vertices.push_back(vertex);
        }
    }
    SDL_RenderGeometry(renderer_, nullptr, vertices.data(), static_cast<int>(vertices.size()),
                       nullptr, 0);
}

void Renderer::drawSprite(SDL_Texture* texture, Vec2 center, float rotationDeg, float scale, Rgba tint) {
    if (drawingSuppressed_ || texture == nullptr || scale <= 0.0f) {
        return;
    }

    int texWidth = 0;
    int texHeight = 0;
    SDL_QueryTexture(texture, nullptr, nullptr, &texWidth, &texHeight);
    if (texWidth <= 0 || texHeight <= 0) {
        return;
    }

    const float w = static_cast<float>(texWidth) * scale;
    const float h = static_cast<float>(texHeight) * scale;
    const Vec2 at = device(center);
    SDL_FRect dst{at.x - w * 0.5f, at.y - h * 0.5f, w, h};

    SDL_SetTextureColorMod(texture, tint.r, tint.g, tint.b);
    SDL_SetTextureAlphaMod(texture, tint.a);
    SDL_RenderCopyExF(renderer_, texture, nullptr, &dst, rotationDeg, nullptr, SDL_FLIP_NONE);
    SDL_SetTextureColorMod(texture, 255, 255, 255);
    SDL_SetTextureAlphaMod(texture, 255);
}

bool Renderer::loadFont(const std::string& ttfPath, int baseSize) {
    if (!openFont(fonts_, ttfPath, baseSize)) {
        return false;
    }
    fontPath_ = ttfPath;
    baseFontSize_ = baseSize;
    return true;
}

bool Renderer::loadFallbackFont(const std::string& ttfPath, int baseSize) {
    if (!openFont(fallbackFonts_, ttfPath, baseSize)) {
        return false;
    }
    fallbackFontPath_ = ttfPath;
    fallbackBaseFontSize_ = baseSize;
    return true;
}

bool Renderer::hasFallbackFont() const { return !fallbackFontPath_.empty(); }

TTF_Font* Renderer::fontFor(int fontSize, bool fallback) const {
    const int size = fontSize > 0 ? fontSize : (fallback ? fallbackBaseFontSize_ : baseFontSize_);
    std::unordered_map<int, TTF_Font*>& cache = fallback ? fallbackFonts_ : fonts_;
    const std::string& path = fallback ? fallbackFontPath_ : fontPath_;

    auto it = cache.find(size);
    if (it != cache.end()) {
        return it->second;
    }
    if (path.empty()) {
        return nullptr;
    }
    TTF_Font* font = TTF_OpenFont(path.c_str(), size);
    if (font == nullptr) {
        return nullptr;
    }
    // 像素字体按 8px 网格设计：MONO 把笔画对齐到整像素，边缘才不会一段灰一段白。
    // 中文 TTF 同样受益（12→14px 的笔画更实），代价是极小字号会偏硬。
    TTF_SetFontHinting(font, TTF_HINTING_MONO);
    cache[size] = font;
    return font;
}

namespace {

// 只要出现非 ASCII 字节就交给中文字体：这些字符像素字体一定没有
bool needsFallbackFont(const std::string& text) {
    for (char c : text) {
        if (static_cast<unsigned char>(c) >= 0x80) {
            return true;
        }
    }
    return false;
}

} // namespace

void Renderer::drawText(const std::string& text, Vec2 position, int fontSize, Rgba color) {
    if (drawingSuppressed_ || text.empty()) {
        return;
    }
    const bool fallback = hasFallbackFont() && needsFallbackFont(text);
    TTF_Font* font = fontFor(fontSize, fallback);
    if (font == nullptr && fallback) {
        font = fontFor(fontSize, false);
    }
    if (font == nullptr) {
        return;
    }

    const SDL_Color c = toSdl(color);
    // 像素字体本来就没有灰阶：走 Solid 关掉抗锯齿，8/16/24 才是真硬边。
    // 中文字体走 Blended，笔画细，AA 反而更好读。
    SDL_Surface* surface = nullptr;
    if (fallback) {
        surface = TTF_RenderUTF8_Blended(font, text.c_str(), c);
    } else {
        surface = TTF_RenderUTF8_Solid(font, text.c_str(), c);
    }
    if (surface == nullptr) {
        return;
    }

    SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer_, surface);
    if (texture != nullptr) {
        // 落点取整：浮点坐标下每个字的边缘会被重采样一次，字距看上去一跳一跳
        const Vec2 at = device(position);
        SDL_FRect dst{std::floor(at.x), std::floor(at.y),
                      static_cast<float>(surface->w), static_cast<float>(surface->h)};
        SDL_RenderCopyF(renderer_, texture, nullptr, &dst);
        SDL_DestroyTexture(texture);
    }
    SDL_FreeSurface(surface);
}

int Renderer::measureText(const std::string& text, int fontSize) const {
    if (text.empty()) {
        return 0;
    }
    const bool fallback = hasFallbackFont() && needsFallbackFont(text);
    TTF_Font* font = fontFor(fontSize, fallback);
    if (font == nullptr && fallback) {
        font = fontFor(fontSize, false);
    }
    if (font == nullptr) {
        return 0;
    }
    int w = 0;
    int h = 0;
    TTF_SizeUTF8(font, text.c_str(), &w, &h);
    return w;
}

SDL_Renderer* Renderer::backend() const { return renderer_; }

bool Renderer::saveScreenshot(const std::string& path) {
    if (renderer_ == nullptr) {
        return false;
    }

    // 读的是输出 backbuffer 的实际像素尺寸：窗口被缩放或全屏时这个值大于逻辑分辨率，
    // 按逻辑尺寸分配会写越界（全屏下曾直接崩 0xC0000005）。
    int outputWidth = width_;
    int outputHeight = height_;
    if (SDL_GetRendererOutputSize(renderer_, &outputWidth, &outputHeight) != 0 ||
        outputWidth <= 0 || outputHeight <= 0) {
        return false;
    }

    SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(0, outputWidth, outputHeight, 32,
                                                          SDL_PIXELFORMAT_ARGB8888);
    if (surface == nullptr) {
        return false;
    }

    const bool readOk = SDL_RenderReadPixels(renderer_, nullptr, SDL_PIXELFORMAT_ARGB8888,
                                             surface->pixels, surface->pitch) == 0;
    const bool saved = readOk && IMG_SavePNG(surface, path.c_str()) == 0;
    SDL_FreeSurface(surface);
    return saved;
}

} // namespace orbduel
