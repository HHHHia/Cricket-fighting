// 一次性探针：比较三种 letterbox 实现方式在 SDL 2.32 下的实际落点。
// A 手搓 viewport（逻辑坐标，现状）  B 手搓 viewport（物理像素）  C SDL_RenderSetLogicalSize
#define SDL_MAIN_HANDLED
#include <cstdio>
#include <vector>

#include <SDL.h>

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

void applyMode(SDL_Renderer* r, int mode, int winW, int winH) {
    const float kLogicalW = 1280.0f;
    const float kLogicalH = 720.0f;
    if (mode == 2) {
        SDL_RenderSetLogicalSize(r, 1280, 720);
        return;
    }
    const float sx = static_cast<float>(winW) / kLogicalW;
    const float sy = static_cast<float>(winH) / kLogicalH;
    const float scale = sx < sy ? sx : sy;
    const int vw = static_cast<int>(kLogicalW * scale);
    const int vh = static_cast<int>(kLogicalH * scale);
    const int vx = (winW - vw) / 2;
    const int vy = (winH - vh) / 2;
    SDL_Rect vp;
    if (mode == 0) {
        // 逻辑坐标（物理/scale）
        vp.x = static_cast<int>(vx / scale);
        vp.y = static_cast<int>(vy / scale);
        vp.w = static_cast<int>(vw / scale);
        vp.h = static_cast<int>(vh / scale);
    } else {
        vp.x = vx;
        vp.y = vy;
        vp.w = vw;
        vp.h = vh;
    }
    SDL_RenderSetViewport(r, &vp);
    SDL_RenderSetScale(r, scale, scale);
}

} // namespace

int main() {
    SDL_Init(SDL_INIT_VIDEO);
    SDL_Window* window = SDL_CreateWindow("probe", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                          1280, 720, SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
    SDL_Renderer* r = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

    const char* modeName[3] = {"A logical-vp", "B physical-vp", "C logical-size"};
    const int sizes[3][2] = {{1600, 720}, {1000, 500}, {640, 480}};

    for (int mode = 0; mode < 3; ++mode) {
        for (int s = 0; s < 3; ++s) {
            const int winW = sizes[s][0];
            const int winH = sizes[s][1];
            SDL_SetWindowSize(window, winW, winH);
            SDL_PumpEvents();
            SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
            applyMode(r, mode, winW, winH);

            SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
            SDL_RenderClear(r);
            // 重置 viewport 后再设一次（Clear 无视 viewport，但保险）
            applyMode(r, mode, winW, winH);

            SDL_SetRenderDrawColor(r, 255, 0, 0, 255);
            SDL_FRect full{0.0f, 0.0f, 1280.0f, 720.0f};
            SDL_RenderFillRectF(r, &full);
            SDL_SetRenderDrawColor(r, 0, 255, 0, 255);
            SDL_FRect corner{0.0f, 0.0f, 100.0f, 100.0f};
            SDL_RenderFillRectF(r, &corner);

            int outW = 0;
            int outH = 0;
            SDL_GetRendererOutputSize(r, &outW, &outH);
            std::vector<Uint8> pixels(static_cast<std::size_t>(outW) * static_cast<std::size_t>(outH) * 4, 0);
            const int pitch = outW * 4;
            SDL_RenderReadPixels(r, nullptr, SDL_PIXELFORMAT_ARGB8888, pixels.data(), pitch);
            const Bbox green = findColor(pixels, outW, outH, pitch, 0, 255, 0);
            const Bbox red = findColor(pixels, outW, outH, pitch, 255, 0, 0);

            SDL_Rect vp{};
            SDL_RenderGetViewport(r, &vp);
            float scx = 0.0f;
            float scy = 0.0f;
            SDL_RenderGetScale(r, &scx, &scy);
            std::printf("%-14s win=%dx%d vp=(%d,%d,%d,%d) scale=%.3f green=[%d,%d..%d,%d] red=[%d,%d..%d,%d]\n",
                        modeName[mode], winW, winH, vp.x, vp.y, vp.w, vp.h,
                        static_cast<double>(scx), green.minX, green.minY, green.maxX, green.maxY,
                        red.minX, red.minY, red.maxX, red.maxY);
            SDL_RenderPresent(r);
            SDL_PumpEvents();
        }
    }
    SDL_DestroyRenderer(r);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
