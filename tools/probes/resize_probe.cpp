// 一次性探针（源码进仓库、产物不进）：窗口 resize 后 letterbox / viewport 落点是否正确。
// 每轮把逻辑 (0,0)-(1280,720) 涂红、(0,0,100,100) 涂绿，读回像素找 bbox。
#define SDL_MAIN_HANDLED
#include <cstdio>
#include <vector>

#include <SDL.h>

#include "orbduel/render/Renderer.hpp"

using namespace orbduel;

namespace {

struct Bbox {
    int minX = 1 << 30;
    int minY = 1 << 30;
    int maxX = -1;
    int maxY = -1;
};

Bbox findColor(const std::vector<Uint8>& pixels, int w, int h, int stride, Uint8 r, Uint8 g, Uint8 b) {
    Bbox box;
    for (int y = 0; y < h; ++y) {
        const Uint8* row = pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride);
        for (int x = 0; x < w; ++x) {
            // ARGB8888 在小端机器上内存顺序是 B G R A
            const Uint8* p = row + x * 4;
            if (p[0] == b && p[1] == g && p[2] == r) {
                if (x < box.minX) box.minX = x;
                if (y < box.minY) box.minY = y;
                if (x > box.maxX) box.maxX = x;
                if (y > box.maxY) box.maxY = y;
            }
        }
    }
    return box;
}

void dump(const char* label, const Bbox& green, const Bbox& red,
          int winW, int winH, float scale, SDL_Rect vp) {
    std::printf("%-16s win=%dx%d scale=%.3f vp=(%d,%d,%d,%d) green=[%d,%d..%d,%d] red=[%d,%d..%d,%d]\n",
                label, winW, winH, static_cast<double>(scale), vp.x, vp.y, vp.w, vp.h,
                green.minX, green.minY, green.maxX, green.maxY,
                red.minX, red.minY, red.maxX, red.maxY);
}

} // namespace

int main() {
    Renderer renderer;
    if (!renderer.init(1280, 720, "resize probe", false)) {
        std::printf("init failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window* window = SDL_RenderGetWindow(renderer.backend());
    if (window == nullptr) {
        std::printf("no window\n");
        return 1;
    }

    struct Case {
        const char* label;
        int w;
        int h;
    };
    const Case cases[] = {
        {"1280x720", 1280, 720},      {"1600x720", 1600, 720},
        {"1000x500", 1000, 500},      {"640x480", 640, 480},
        {"900x1000", 900, 1000},      {"1920x1080", 1920, 1080},
    };

    for (const Case& c : cases) {
        SDL_SetWindowSize(window, c.w, c.h);
        for (int i = 0; i < 3; ++i) {
            renderer.pumpEvents();
            renderer.beginFrame(Rgba{0, 0, 0, 255});
            renderer.drawRect(Rect{0.0f, 0.0f, 1280.0f, 720.0f}, Rgba{255, 0, 0, 255});
            renderer.drawRect(Rect{0.0f, 0.0f, 100.0f, 100.0f}, Rgba{0, 255, 0, 255});
            renderer.endFrame();
        }

        renderer.beginFrame(Rgba{0, 0, 0, 255});
        renderer.drawRect(Rect{0.0f, 0.0f, 1280.0f, 720.0f}, Rgba{255, 0, 0, 255});
        renderer.drawRect(Rect{0.0f, 0.0f, 100.0f, 100.0f}, Rgba{0, 255, 0, 255});

        int outW = 0;
        int outH = 0;
        SDL_GetRendererOutputSize(renderer.backend(), &outW, &outH);
        std::vector<Uint8> pixels(static_cast<std::size_t>(outW) * static_cast<std::size_t>(outH) * 4,
                                  0);
        const int pitch = outW * 4;
        SDL_RenderReadPixels(renderer.backend(), nullptr, SDL_PIXELFORMAT_ARGB8888, pixels.data(), pitch);

        SDL_Rect vp{};
        SDL_RenderGetViewport(renderer.backend(), &vp);
        float sx = 0.0f;
        float sy = 0.0f;
        SDL_RenderGetScale(renderer.backend(), &sx, &sy);

        const Bbox green = findColor(pixels, outW, outH, pitch, 0, 255, 0);
        const Bbox red = findColor(pixels, outW, outH, pitch, 255, 0, 0);
        dump(c.label, green, red, outW, outH, sx, vp);
        renderer.endFrame();
    }
    return 0;
}
