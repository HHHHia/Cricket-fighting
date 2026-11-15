// 一次性探针（源码进仓库、产物不进）：背景球 + 菜单各页的实际观感截图。
#define SDL_MAIN_HANDLED
#include <cstdint>
#include <cstdio>

#include <SDL.h>

#include "orbduel/content/ContentLoader.hpp"
#include "orbduel/game/BackgroundBalls.hpp"
#include "orbduel/game/Menu.hpp"
#include "orbduel/render/AssetCache.hpp"
#include "orbduel/render/Renderer.hpp"

using namespace orbduel;

int main() {
    Renderer renderer;
    if (!renderer.init(1280, 720, "background probe", false)) {
        std::printf("init failed: %s\n", SDL_GetError());
        return 1;
    }
    renderer.loadFont("content/fonts/PressStart2P-Regular.ttf", 10);
    renderer.loadFallbackFont("C:/Windows/Fonts/msyh.ttc", 10);

    ContentLoader loader("content");
    if (!loader.loadAll()) {
        std::printf("content load failed\n");
        return 1;
    }
    const ContentPack& pack = loader.pack();
    AssetCache assets(renderer.backend());

    Menu menu;
    menu.open(pack, "lancer", "singularity", renderer.hasFallbackFont());

    BackgroundBalls background;
    background.reset(0x0BADC0DE5EEDULL);
    // 模拟在菜单里停 2.5 秒
    for (int i = 0; i < 150; ++i) {
        background.update(1.0 / 60.0);
    }

    auto shot = [&](const char* path, Menu::Page page, bool chinese) {
        for (int i = 0; i < 2; ++i) {
            renderer.pumpEvents();
            renderer.beginFrame(menu.background());
            background.draw(renderer);
            menu.draw(renderer, assets, loader.root(), chinese, page);
            renderer.endFrame();
        }
        renderer.beginFrame(menu.background());
        background.draw(renderer);
        menu.draw(renderer, assets, loader.root(), chinese, page);
        const bool ok = renderer.saveScreenshot(path);
        renderer.endFrame();
        std::printf("%s %s\n", ok ? "saved" : "FAILED", path);
    };

    shot("build/bg-select.png", Menu::Page::Select, false);
    shot("build/bg-maps.png", Menu::Page::Maps, false);
    shot("build/bg-roster.png", Menu::Page::Roster, true);

    // 帧率检查：开了 vsync，所以正常应该 ~16.7 ms/帧；玻璃卡片把 draw call 拉高后如果掉帧，
    // 这里会跳到 33 ms（等下一个刷新）。
    const Uint64 start = SDL_GetPerformanceCounter();
    constexpr int kRounds = 180;
    for (int i = 0; i < kRounds; ++i) {
        renderer.pumpEvents();
        renderer.beginFrame(menu.background());
        background.draw(renderer);
        menu.draw(renderer, assets, loader.root(), false, Menu::Page::Select);
        renderer.endFrame();
    }
    const Uint64 end = SDL_GetPerformanceCounter();
    const double msPerFrame = static_cast<double>(end - start) * 1000.0 /
                              static_cast<double>(SDL_GetPerformanceFrequency()) /
                              static_cast<double>(kRounds);
    std::printf("select page: %.2f ms/frame (%.1f fps with vsync)\n", msPerFrame,
                1000.0 / msPerFrame);
    return 0;
}
