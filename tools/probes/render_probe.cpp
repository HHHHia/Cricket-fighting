// 验证 setLogicalSize + viewport/scale 的实际落点
#define SDL_MAIN_HANDLED
#include <cstdio>

#include <SDL.h>

#include "orbduel/render/Renderer.hpp"

using namespace orbduel;

int main() {
    Renderer renderer;
    if (!renderer.init(1280, 720, "render probe", false)) {
        std::printf("init failed: %s\n", SDL_GetError());
        return 1;
    }

    renderer.setLogicalSize(1920, 1080);

    renderer.beginFrame(Rgba{0, 0, 0, 255});
    SDL_Rect viewport{};
    SDL_RenderGetViewport(renderer.backend(), &viewport);
    float scaleX = 0.0f;
    float scaleY = 0.0f;
    SDL_RenderGetScale(renderer.backend(), &scaleX, &scaleY);
    std::printf("window=%dx%d viewport=(%d,%d,%d,%d) scale=%.3f,%.3f\n", renderer.width(),
                renderer.height(), viewport.x, viewport.y, viewport.w, viewport.h,
                static_cast<double>(scaleX), static_cast<double>(scaleY));

    // 整个逻辑画面涂红，然后在 (0,0) 画一个 100×100 的绿块
    renderer.drawRect(Rect{0.0f, 0.0f, 1920.0f, 1080.0f}, Rgba{255, 0, 0, 255});
    renderer.drawRect(Rect{0.0f, 0.0f, 100.0f, 100.0f}, Rgba{0, 255, 0, 255});
    renderer.endFrame();
    renderer.saveScreenshot("build/render-probe.png");
    std::printf("saved build/render-probe.png\n");
    return 0;
}
