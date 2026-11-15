// 一次性探针：验证「不用 viewport、只用 SDL_RenderSetScale + 手动逻辑偏移」的 letterbox 方案。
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

} // namespace

int main() {
    SDL_Init(SDL_INIT_VIDEO);
    SDL_Window* window = SDL_CreateWindow("probe", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                          1280, 720, SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
    SDL_Renderer* r = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);
    SDL_RendererInfo info{};
    SDL_GetRendererInfo(r, &info);
    std::printf("renderer backend: %s (flags=0x%x)\n", info.name, info.flags);

    const int sizes[4][2] = {{1280, 720}, {1600, 720}, {1000, 500}, {640, 480}};
    for (int s = 0; s < 4; ++s) {
        const int winW = sizes[s][0];
        const int winH = sizes[s][1];
        SDL_SetWindowSize(window, winW, winH);
        SDL_PumpEvents();
        SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);

        // 计算 letterbox
        int outW = 0;
        int outH = 0;
        SDL_GetRendererOutputSize(r, &outW, &outH);
        const float scale = SDL_min(static_cast<float>(outW) / 1280.0f,
                                    static_cast<float>(outH) / 720.0f);
        const float vpW = 1280.0f * scale;
        const float vpH = 720.0f * scale;
        const float offPxX = (static_cast<float>(outW) - vpW) * 0.5f;
        const float offPxY = (static_cast<float>(outH) - vpH) * 0.5f;
        const float offLogX = offPxX / scale;
        const float offLogY = offPxY / scale;

        SDL_RenderSetViewport(r, nullptr);       // viewport 不平移，交给手动偏移
        SDL_RenderSetScale(r, scale, scale);
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
        SDL_RenderClear(r);

        SDL_SetRenderDrawColor(r, 255, 0, 0, 255);
        SDL_FRect full{offLogX, offLogY, 1280.0f, 720.0f};
        SDL_RenderFillRectF(r, &full);
        SDL_SetRenderDrawColor(r, 0, 255, 0, 255);
        SDL_FRect corner{offLogX, offLogY, 100.0f, 100.0f};
        SDL_RenderFillRectF(r, &corner);

        std::vector<Uint8> pixels(static_cast<std::size_t>(outW) * static_cast<std::size_t>(outH) * 4, 0);
        const int pitch = outW * 4;
        SDL_RenderReadPixels(r, nullptr, SDL_PIXELFORMAT_ARGB8888, pixels.data(), pitch);
        const Bbox green = findColor(pixels, outW, outH, pitch, 0, 255, 0);
        const Bbox red = findColor(pixels, outW, outH, pitch, 255, 0, 0);
        std::printf("win=%dx%d out=%dx%d scale=%.3f offPx=(%.1f,%.1f) offLog=(%.1f,%.1f) "
                    "green=[%d,%d..%d,%d] red=[%d,%d..%d,%d]\n",
                    winW, winH, outW, outH, static_cast<double>(scale),
                    static_cast<double>(offPxX), static_cast<double>(offPxY),
                    static_cast<double>(offLogX), static_cast<double>(offLogY),
                    green.minX, green.minY, green.maxX, green.maxY,
                    red.minX, red.minY, red.maxX, red.maxY);
        SDL_RenderPresent(r);
        SDL_PumpEvents();
    }
    SDL_DestroyRenderer(r);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
