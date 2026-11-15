// 找出线到底在哪里被截断：分别用 Renderer::drawLine / SDL_RenderDrawLineF 画长线。
#define SDL_MAIN_HANDLED
#include <cstdio>

#include <SDL.h>

#include "orbduel/render/Renderer.hpp"

using namespace orbduel;

int main() {
    Renderer renderer;
    if (!renderer.init(1280, 720, "clip probe", false)) {
        std::printf("init failed: %s\n", SDL_GetError());
        return 1;
    }
    renderer.setLogicalSize(1920, 1080);
    renderer.pumpEvents();

    renderer.beginFrame(Rgba{12, 24, 18, 255});
    renderer.drawLine(Vec2{0.0f, 200.0f}, Vec2{1920.0f, 200.0f}, 1.0f, Rgba{255, 0, 0, 255});
    renderer.drawLine(Vec2{200.0f, 0.0f}, Vec2{200.0f, 1080.0f}, 1.0f, Rgba{0, 255, 0, 255});
    SDL_SetRenderDrawColor(renderer.backend(), 0, 128, 255, 255);
    SDL_RenderDrawLineF(renderer.backend(), 0.0f, 400.0f, 1920.0f, 400.0f);
    renderer.saveScreenshot("tools/probes/clip-probe.png");
    renderer.endFrame();

    std::printf("saved tools/probes/clip-probe.png\n");
    return 0;
}
