// 找出「不被裁剪」的线画法：F 版 / int 版 / geometry。
#define SDL_MAIN_HANDLED
#include <cstdio>

#include <SDL.h>

#include "orbduel/render/Renderer.hpp"

using namespace orbduel;

int main() {
    Renderer renderer;
    if (!renderer.init(1280, 720, "line probe", false)) {
        std::printf("init failed: %s\n", SDL_GetError());
        return 1;
    }
    renderer.setLogicalSize(1920, 1080);
    renderer.pumpEvents();
    SDL_Renderer* r = renderer.backend();

    renderer.beginFrame(Rgba{12, 24, 18, 255});

    // A: SDL_RenderDrawLineF（现在用的）
    SDL_SetRenderDrawColor(r, 255, 0, 0, 255);
    SDL_RenderDrawLineF(r, 0.0f, 500.0f, 1920.0f, 500.0f);

    // B: SDL_RenderDrawLine（int 版）
    SDL_SetRenderDrawColor(r, 0, 255, 0, 255);
    SDL_RenderDrawLine(r, 0, 700, 1920, 700);

    // C: SDL_RenderGeometry 画一个四边形
    SDL_SetRenderDrawColor(r, 0, 200, 255, 255);
    SDL_Vertex verts[4];
    const float xs[4] = {1400.0f, 1800.0f, 1800.0f, 1400.0f};
    const float ys[4] = {850.0f, 850.0f, 950.0f, 950.0f};
    for (int i = 0; i < 4; ++i) {
        verts[i].position = SDL_FPoint{xs[i], ys[i]};
        verts[i].color = SDL_Color{0, 200, 255, 255};
        verts[i].tex_coord = SDL_FPoint{0.0f, 0.0f};
    }
    const int indices[6] = {0, 1, 2, 0, 2, 3};
    SDL_RenderGeometry(r, nullptr, verts, 4, indices, 6);

    // D: 填充矩形（已知不被裁剪）
    SDL_SetRenderDrawColor(r, 255, 255, 0, 255);
    SDL_FRect fill{1400.0f, 600.0f, 400.0f, 40.0f};
    SDL_RenderFillRectF(r, &fill);

    renderer.saveScreenshot("tools/probes/line-probe.png");
    renderer.endFrame();
    std::printf("saved tools/probes/line-probe.png\n");
    return 0;
}
