// 一次性探针：窗口 resize / 全屏切换 / 绘制混合压力测试，找卡死。
#define SDL_MAIN_HANDLED
#include <cstdio>

#include <SDL.h>

#include "orbduel/render/Renderer.hpp"

using namespace orbduel;

int main() {
    Renderer renderer;
    if (!renderer.init(1280, 720, "stress probe", false)) {
        std::printf("init failed: %s\n", SDL_GetError());
        return 1;
    }
    renderer.loadFont("content/fonts/PressStart2P-Regular.ttf", 10);
    renderer.loadFallbackFont("C:/Windows/Fonts/msyh.ttc", 10);
    SDL_Window* window = SDL_RenderGetWindow(renderer.backend());

    const Uint64 start = SDL_GetPerformanceCounter();
    constexpr int kFrames = 900;
    int sizeX = 1280;
    int sizeY = 720;

    for (int frame = 0; frame < kFrames; ++frame) {
        if (frame % 25 == 0) {
            sizeX = 500 + (frame * 37) % 1500;
            sizeY = 300 + (frame * 53) % 900;
            SDL_SetWindowSize(window, sizeX, sizeY);
            std::printf("frame %d: size %dx%d\n", frame, sizeX, sizeY);
        }
        if (frame % 300 == 299) {
            const bool on = !renderer.isFullscreen();
            renderer.setFullscreen(on);
            std::printf("frame %d: fullscreen %d\n", frame, on ? 1 : 0);
        }

        renderer.pumpEvents();
        renderer.beginFrame(Rgba{10, 11, 16, 255});
        renderer.drawRect(Rect{40.0f, 40.0f, 400.0f, 200.0f}, Rgba{30, 40, 60, 200});
        renderer.drawCircle(Vec2{300.0f, 300.0f}, 60.0f, Rgba{255, 120, 60, 200});
        renderer.drawRing(Vec2{500.0f, 300.0f}, 70.0f, 4.0f, Rgba{120, 200, 255, 200});
        renderer.drawLine(Vec2{0.0f, 0.0f}, Vec2{1280.0f, 720.0f}, 3.0f, Rgba{80, 90, 120, 200});
        Vec2 tri[3] = {Vec2{700.0f, 400.0f}, Vec2{900.0f, 400.0f}, Vec2{800.0f, 300.0f}};
        renderer.drawConvexPoly(tri, 3, Rgba{255, 200, 80, 220});
        renderer.drawText("STRESS 42 SPF", Vec2{60.0f, 500.0f}, 16, Rgba{235, 240, 255, 255});
        renderer.endFrame();

        if (frame % 100 == 0) {
            std::printf("frame %d ok (%.1f s)\n", frame,
                        static_cast<double>(SDL_GetPerformanceCounter() - start) /
                            static_cast<double>(SDL_GetPerformanceFrequency()));
            std::fflush(stdout);
        }
    }

    const double seconds = static_cast<double>(SDL_GetPerformanceCounter() - start) /
                           static_cast<double>(SDL_GetPerformanceFrequency());
    std::printf("done: %d frames in %.2f s (%.1f fps)\n", kFrames, seconds,
                static_cast<double>(kFrames) / seconds);
    return 0;
}
