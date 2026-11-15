// 隔离测试：只画一个圆环，看 drawCircleLines 是不是完整。
#define SDL_MAIN_HANDLED
#include <cstdio>

#include <SDL.h>

#include "orbduel/render/Renderer.hpp"

using namespace orbduel;

int main() {
    Renderer renderer;
    if (!renderer.init(1280, 720, "ring probe", false)) {
        std::printf("init failed: %s\n", SDL_GetError());
        return 1;
    }
    renderer.setLogicalSize(1920, 1080);
    renderer.pumpEvents();

    renderer.beginFrame(Rgba{12, 24, 18, 255});
    renderer.drawCircleLines(Vec2{960.0f, 540.0f}, 283.0f, Rgba{190, 140, 255, 150});
    renderer.saveScreenshot("tools/probes/ring-probe.png");
    renderer.endFrame();

    std::printf("saved tools/probes/ring-probe.png\n");
    return 0;
}
