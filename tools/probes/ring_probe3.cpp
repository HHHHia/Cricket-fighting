// A/B：窗口和逻辑尺寸都 1920×1080（scale=1），同样的四个圆。
#define SDL_MAIN_HANDLED
#include <cstdio>

#include <SDL.h>

#include "orbduel/render/Renderer.hpp"

using namespace orbduel;

int main() {
    Renderer renderer;
    if (!renderer.init(1920, 1080, "ring probe", false)) {
        std::printf("init failed: %s\n", SDL_GetError());
        return 1;
    }
    renderer.setLogicalSize(1920, 1080);
    renderer.pumpEvents();

    renderer.beginFrame(Rgba{12, 24, 18, 255});
    renderer.drawCircleLines(Vec2{300.0f, 540.0f}, 90.0f, Rgba{190, 140, 255, 200});
    renderer.drawCircleLines(Vec2{700.0f, 540.0f}, 180.0f, Rgba{190, 140, 255, 200});
    renderer.drawCircleLines(Vec2{1200.0f, 540.0f}, 283.0f, Rgba{190, 140, 255, 200});
    renderer.drawCircleLines(Vec2{1600.0f, 540.0f}, 400.0f, Rgba{190, 140, 255, 200});
    renderer.saveScreenshot("tools/probes/ring-probe3.png");
    renderer.endFrame();

    std::printf("saved tools/probes/ring-probe3.png\n");
    return 0;
}
