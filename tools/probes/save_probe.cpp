// 一次性探针：模拟「点编辑器里的 SAVE 按钮」，走完整的 trySave → saveDraft 路径。
#include <cstdio>
#include <filesystem>

#include <SDL.h>

#include "orbduel/content/ContentLoader.hpp"
#include "orbduel/editor/MapEditor.hpp"
#include "orbduel/render/Renderer.hpp"

using namespace orbduel;
namespace fs = std::filesystem;

namespace {

void click(Renderer& renderer, float x, float y) {
    SDL_Event down{};
    down.type = SDL_MOUSEBUTTONDOWN;
    down.button.button = SDL_BUTTON_LEFT;
    down.button.state = SDL_PRESSED;
    down.button.x = static_cast<int>(x);
    down.button.y = static_cast<int>(y);
    down.button.clicks = 1;
    SDL_PushEvent(&down);
    renderer.pumpEvents();
}

} // namespace

int main(int argc, char** argv) {
    const std::string root = argc > 1 ? argv[1] : "content";
    int exitCode = 0;

    std::printf("cwd=%s\n", fs::current_path().string().c_str());
    std::printf("root=%s\n", root.c_str());
    std::printf("abs(map dir)=%s\n",
                fs::absolute(fs::path(root) / "maps" / "custom-1").string().c_str());

    ContentLoader loader(root);
    if (!loader.loadAll()) {
        std::printf("content load failed\n");
        return 1;
    }

    Renderer renderer;
    if (!renderer.init(1280, 720, "editor probe", true)) {
        std::printf("renderer init failed: %s\n", SDL_GetError());
        return 2;
    }

    MapEditor editor;
    editor.openNew(loader.pack(), loader.root());

    click(renderer, 1180.0f, 676.0f);
    std::printf("mouse=%.1f,%.1f pressed=%d\n", static_cast<double>(renderer.mousePosition().x),
                static_cast<double>(renderer.mousePosition().y),
                static_cast<int>(renderer.wasMousePressed(SDL_BUTTON_LEFT)));
    editor.update(renderer, false);
    std::printf("finish=%d (1=Saved)\n", static_cast<int>(editor.finish()));

    const bool written = fs::exists(fs::path(root) / "maps" / "custom-1" / "map.json");
    std::printf("custom-1 written=%d\n", static_cast<int>(written));
    if (!written) {
        exitCode = 3;
    }

    // 再走一遍 Game 保存后的动作：重新读盘 + 找回地图
    if (written) {
        ContentLoader reloaded(root);
        const bool ok = reloaded.loadAll();
        std::printf("reload ok=%d\n", static_cast<int>(ok));
        std::printf("findMap(custom-1)=%d\n", static_cast<int>(reloaded.pack().findMap("custom-1") != nullptr));
        if (!ok) {
            exitCode = 4;
        }
    }

    return exitCode;
}
