// 一次性探针（源码进仓库、产物不进）：验证编辑器网格严格均分 + 格线交点吸附 + resize 后画面居中。
#define SDL_MAIN_HANDLED
#include <cstdio>
#include <string>

#include <SDL.h>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/content/MapWriter.hpp"
#include "orbduel/core/Types.hpp"
#include "orbduel/render/Renderer.hpp"

#define private public
#include "orbduel/editor/MapEditor.hpp"
#undef private

using namespace orbduel;

namespace {

int failures = 0;

void check(bool ok, const char* label) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", label);
    if (!ok) {
        ++failures;
    }
}

void checkNear(float got, float want, const char* label) {
    const bool ok = std::fabs(got - want) < 0.01f;
    std::printf("%s %s (got %.2f want %.2f)\n", ok ? "ok  " : "FAIL", label,
                static_cast<double>(got), static_cast<double>(want));
    if (!ok) {
        ++failures;
    }
}

Vec2 snapExpected(Vec2 world, Vec2 size) {
    const float stepX = size.x / 16.0f;
    const int rows = static_cast<int>(std::lround(size.y / stepX));
    const float stepY = size.y / static_cast<float>(rows);
    return Vec2{std::round(world.x / stepX) * stepX, std::round(world.y / stepY) * stepY};
}

void pushLeftDown(Renderer& renderer, Vec2 screen) {
    SDL_Event event{};
    event.type = SDL_MOUSEBUTTONDOWN;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.state = SDL_PRESSED;
    event.button.x = static_cast<int>(std::lround(screen.x));
    event.button.y = static_cast<int>(std::lround(screen.y));
    SDL_PushEvent(&event);
    renderer.pumpEvents();
}

void pushLeftUp(Renderer& renderer, Vec2 screen) {
    SDL_Event event{};
    event.type = SDL_MOUSEBUTTONUP;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.state = SDL_RELEASED;
    event.button.x = static_cast<int>(std::lround(screen.x));
    event.button.y = static_cast<int>(std::lround(screen.y));
    SDL_PushEvent(&event);
    renderer.pumpEvents();
}

void pushMotion(Renderer& renderer, Vec2 screen) {
    SDL_Event event{};
    event.type = SDL_MOUSEMOTION;
    event.motion.x = static_cast<int>(std::lround(screen.x));
    event.motion.y = static_cast<int>(std::lround(screen.y));
    SDL_PushEvent(&event);
    renderer.pumpEvents();
}

} // namespace

int main() {
    Renderer renderer;
    if (!renderer.init(1280, 720, "editor probe", false)) {
        std::printf("init failed: %s\n", SDL_GetError());
        return 1;
    }
    MapEditor editor;
    editor.openNew(ContentPack{}, "content");

    // ---- 网格几何 ----
    const MapEditor::Layout layout = editor.layoutFor(1280.0f, 720.0f);
    check(editor.gridRows() == 9, "grid rows == 9");
    checkNear(editor.gridStepX(), 80.0f, "grid step x");
    checkNear(editor.gridStepY(), 80.0f, "grid step y");

    // ---- 放置吸附 ----
    editor.tool_ = MapEditor::Tool::Circle;
    const Vec2 pressWorld{100.0f, 150.0f};
    pushLeftDown(renderer, editor.toScreen(layout, pressWorld));
    editor.update(renderer, false);
    pushLeftUp(renderer, editor.toScreen(layout, pressWorld));
    editor.update(renderer, false);
    check(editor.draft_.obstacles.size() == 1, "one obstacle placed");
    if (editor.draft_.obstacles.size() == 1) {
        const Vec2 want = snapExpected(pressWorld, editor.draft_.size);
        checkNear(editor.draft_.obstacles[0].pos.x, want.x, "circle center snapped x");
        checkNear(editor.draft_.obstacles[0].pos.y, want.y, "circle center snapped y");
    }

    // ---- 拖动吸附 ----
    editor.tool_ = MapEditor::Tool::Select;
    const ObstacleDef before = editor.draft_.obstacles.empty() ? ObstacleDef{} : editor.draft_.obstacles[0];
    const Vec2 grab = editor.toScreen(layout, before.pos);
    pushLeftDown(renderer, grab);
    editor.update(renderer, false);
    const Vec2 dragWorld{300.0f, 260.0f};
    pushMotion(renderer, editor.toScreen(layout, dragWorld));
    editor.update(renderer, false);
    pushLeftUp(renderer, editor.toScreen(layout, dragWorld));
    editor.update(renderer, false);
    if (!editor.draft_.obstacles.empty()) {
        const Vec2 want = snapExpected(dragWorld, editor.draft_.size);
        checkNear(editor.draft_.obstacles[0].pos.x, want.x, "drag snapped x");
        checkNear(editor.draft_.obstacles[0].pos.y, want.y, "drag snapped y");
    }

    // ---- 出生点吸附 ----
    const Vec2 spawnStart = editor.draft_.spawns[0].pos;
    checkNear(spawnStart.x, 240.0f, "new map spawn0 x on grid point");
    checkNear(spawnStart.y, 320.0f, "new map spawn0 y on grid point");
    pushLeftDown(renderer, editor.toScreen(layout, spawnStart));
    editor.update(renderer, false);
    const Vec2 spawnTarget{200.0f, 200.0f};
    pushMotion(renderer, editor.toScreen(layout, spawnTarget));
    editor.update(renderer, false);
    pushLeftUp(renderer, editor.toScreen(layout, spawnTarget));
    editor.update(renderer, false);
    const Vec2 wantSpawn = snapExpected(spawnTarget, editor.draft_.size);
    checkNear(editor.draft_.spawns[0].pos.x, wantSpawn.x, "spawn snapped x");
    checkNear(editor.draft_.spawns[0].pos.y, wantSpawn.y, "spawn snapped y");

    // ---- 换尺寸后仍在格点上 ----
    editor.applyArenaTier(2);   // 1920x1080
    const float s2x = editor.draft_.size.x / 16.0f;
    for (const ObstacleDef& obstacle : editor.draft_.obstacles) {
        const bool onGrid = std::fabs(obstacle.pos.x / s2x - std::round(obstacle.pos.x / s2x)) < 0.01f;
        check(onGrid, "obstacle stays on grid after arena resize");
    }
    checkNear(editor.draft_.size.x, 1920.0f, "arena width 1920");

    // ---- 截图：1280x720 ----
    editor.applyArenaTier(1);
    renderer.loadFont("content/fonts/PressStart2P-Regular.ttf", 10);
    renderer.loadFallbackFont("C:/Windows/Fonts/msyh.ttc", 10);

    // 鼠标停在场地上、手里拿着圆形工具：应该看得到吸附预览圈
    editor.tool_ = MapEditor::Tool::Circle;
    pushMotion(renderer, editor.toScreen(layout, Vec2{520.0f, 470.0f}));
    editor.update(renderer, false);

    renderer.beginFrame(editor.background());
    editor.draw(renderer, false);
    renderer.saveScreenshot("build/editor-grid.png");
    renderer.endFrame();

    renderer.beginFrame(editor.background());
    editor.draw(renderer, true);
    renderer.saveScreenshot("build/editor-grid-zh.png");
    renderer.endFrame();

    // ---- 截图：窗口拉到 1000x500（letterbox 居中）----
    SDL_SetWindowSize(SDL_RenderGetWindow(renderer.backend()), 1000, 500);
    for (int i = 0; i < 3; ++i) {
        renderer.pumpEvents();
        renderer.beginFrame(editor.background());
        editor.draw(renderer, true);
        renderer.endFrame();
    }
    renderer.beginFrame(editor.background());
    editor.draw(renderer, true);
    renderer.saveScreenshot("build/editor-grid-resized.png");
    renderer.endFrame();

    std::printf("%s (%d failures)\n", failures == 0 ? "ALL PASS" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}
