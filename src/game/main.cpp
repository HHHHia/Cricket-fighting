// OrbDuel 入口：解析命令行 → 自检 / 列内容 / 开始游戏。

#include <SDL.h>

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "orbduel/content/ContentLoader.hpp"
#include "orbduel/game/Game.hpp"
#include "orbduel/version.hpp"

namespace fs = std::filesystem;

namespace {

std::vector<std::string> listDirs(const fs::path& dir) {
    std::vector<std::string> names;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        return names;
    }
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (entry.is_directory(ec)) {
            names.push_back(entry.path().filename().string());
        }
    }
    std::sort(names.begin(), names.end());
    return names;
}

std::vector<std::string> listJsonFiles(const fs::path& dir) {
    std::vector<std::string> names;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        return names;
    }
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (entry.is_regular_file(ec) && entry.path().extension() == ".json") {
            names.push_back(entry.path().stem().string());
        }
    }
    std::sort(names.begin(), names.end());
    return names;
}

void printIds(const char* label, const std::vector<std::string>& ids) {
    std::printf("%-11s(%zu):", label, ids.size());
    for (const auto& id : ids) {
        std::printf(" %s", id.c_str());
    }
    std::printf("\n");
}

// 先看命令行给的路径，再从 exe 所在目录向上找 4 层。
fs::path resolveContentRoot(const std::string& requested, const char* argv0) {
    std::error_code ec;

    fs::path candidate = fs::absolute(requested, ec);
    if (!ec && fs::is_directory(candidate / "characters", ec)) {
        return candidate;
    }

    if (argv0 != nullptr) {
        fs::path dir = fs::absolute(fs::path(argv0), ec).parent_path();
        for (int depth = 0; depth < 4; ++depth) {
            fs::path guess = dir / "content";
            if (fs::is_directory(guess / "characters", ec)) {
                return guess;
            }
            if (!dir.has_parent_path()) {
                break;
            }
            dir = dir.parent_path();
        }
    }

    return fs::absolute(requested, ec);
}

int probeWindow() {
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::printf("window      FAILED: SDL_Init: %s\n", SDL_GetError());
        return 2;
    }

    SDL_Window* window = SDL_CreateWindow("orbduel selftest",
                                          SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                          320, 200, SDL_WINDOW_HIDDEN);
    if (window == nullptr) {
        std::printf("window      FAILED: CreateWindow: %s\n", SDL_GetError());
        SDL_Quit();
        return 2;
    }

    SDL_Renderer* renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);
    SDL_RendererInfo info{};
    const char* rendererName = "none";
    if (renderer != nullptr && SDL_GetRendererInfo(renderer, &info) == 0) {
        rendererName = info.name;
    }

    std::printf("window      OK (hidden 320x200, video=%s, renderer=%s)\n",
                SDL_GetCurrentVideoDriver(), rendererName);

    if (renderer != nullptr) {
        SDL_DestroyRenderer(renderer);
    }
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    orbduel::Options options;
    options.contentRoot = "content";

    bool selftest = false;
    bool wantWindow = false;
    bool listOnly = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--selftest") {
            selftest = true;
        } else if (arg == "--window") {
            wantWindow = true;
        } else if (arg == "--list") {
            listOnly = true;
        } else if (arg == "--headless") {
            options.headless = true;
        } else if (arg == "--no-menu") {
            options.startInMenu = false;
        } else if (arg == "--content" && i + 1 < argc) {
            options.contentRoot = argv[++i];
        } else if (arg == "--map" && i + 1 < argc) {
            options.mapId = argv[++i];
        } else if (arg == "--char" && i + 1 < argc) {
            options.characterId = argv[++i];
        } else if (arg == "--enemy" && i + 1 < argc) {
            options.enemyId = argv[++i];
        } else if (arg == "--seed" && i + 1 < argc) {
            options.seed = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "--seconds" && i + 1 < argc) {
            options.runSeconds = static_cast<float>(std::atof(argv[++i]));
        } else if (arg == "--screenshot" && i + 1 < argc) {
            options.screenshotPath = argv[++i];
        } else if (arg == "--shot-at" && i + 1 < argc) {
            options.shotAtSeconds = static_cast<float>(std::atof(argv[++i]));
        } else if (arg == "--lang" && i + 1 < argc) {
            options.language = argv[++i];
        } else if (arg == "--speed" && i + 1 < argc) {
            options.speed = static_cast<float>(std::atof(argv[++i]));
        } else if (arg == "--fullscreen") {
            options.fullscreen = true;
        } else if (arg == "--smooth") {
            // 关掉像素模式：世界层按逻辑分辨率直接画（改画风前的旧观感，用来对照）
            options.pixelDivisor = 1;
        } else if (arg == "--pixel-scale" && i + 1 < argc) {
            // 像素粗细：2 = 640×360（默认）/ 4 = 320×180 / 8 = 160×90；1 = 关掉
            options.pixelDivisor = std::atoi(argv[++i]);
            if (options.pixelDivisor < 1) {
                options.pixelDivisor = 1;
            } else if (options.pixelDivisor > 16) {
                options.pixelDivisor = 16;
            }
        } else if (arg == "--ffa" && i + 1 < argc) {
            options.fighters = std::atoi(argv[++i]);
        } else if (arg == "--relay" && i + 1 < argc) {
            // "lancer,medic|colossus,hunter"：竖线分队，逗号是入场顺序
            options.relaySpec = argv[++i];
            options.startInMenu = false;
        } else if (arg == "--no-audio") {
            options.noAudio = true;
        } else if (arg == "--audio-log") {
            options.audioLog = true;
        } else if (arg == "--dummy") {
            options.testDummy = true;
        } else if (arg == "--dummy-mode" && i + 1 < argc) {
            // 只写模式也等于开了测试靶：否则角色是 hidden 的，装不进内容包
            options.testDummy = true;
            const std::string mode = argv[++i];
            if (mode == "circle") {
                options.dummyMode = 1;
            } else if (mode == "chase") {
                options.dummyMode = 2;
            } else {
                options.dummyMode = 0;
            }
        } else if (arg == "--help" || arg == "-h") {
            std::printf("OrbDuel %s\n", orbduel::versionString());
            std::printf("用法:\n");
            std::printf("  orbduel                         直接开一局\n");
            std::printf("  orbduel --char lancer --enemy singularity --map duel-basic\n");
            std::printf("  orbduel --seed 1234             固定随机种子（可复现）\n");
            std::printf("  orbduel --selftest [--window]   环境自检\n");
            std::printf("  orbduel --list                  只列内容包\n");
            std::printf("  orbduel --headless              不开窗口（只做逻辑）\n");
            std::printf("  orbduel --no-menu               跳过主菜单直接开局\n");
            std::printf("  orbduel --speed 4               4 倍速开局（对局中可点底部按钮切档）\n");
            std::printf("  orbduel --fullscreen            启动即全屏（游戏内 F11 也能切）\n");
            std::printf("  orbduel --smooth                关掉像素画风（世界层按原分辨率画，对照用）\n");
            std::printf("  orbduel --pixel-scale 3         像素更粗：2 = 640×360（默认）/ 4 = 320×180 / 8 = 160×90\n");
            std::printf("  orbduel --ffa 4                 4 个球自由混战（2~8，默认 2）\n");
            std::printf("  orbduel --relay \"a,b|c,d\"       接力（车轮战）：竖线分队、逗号是入场顺序\n");
            std::printf("  orbduel --seconds 5             游戏时间跑满 5 秒后自动退出\n");
            std::printf("  orbduel --screenshot a.png --shot-at 11   游戏时间第 11 秒存图后退出\n");
            std::printf("  orbduel --no-audio              静音启动（录屏 / 排查用）\n");
            std::printf("  orbduel --audio-log             每放一次音效打一行日志（回归用）\n");
            std::printf("  orbduel --lang zh               角色/技能名显示中文（默认英文）\n");
            std::printf("  orbduel --dummy                 带上 hidden 角色（测试木人桩），默认自己当左侧\n");
            std::printf("  orbduel --dummy-mode still|circle|chase   木人桩站着 / 绕圈 / 追人\n");
            return 0;
        }
    }

    const fs::path root = resolveContentRoot(options.contentRoot, argc > 0 ? argv[0] : nullptr);
    options.contentRoot = root.string();

    // 测试靶模式：没指定角色时默认自己当木人桩（hidden 角色刚被放进来，按字母序第一个不是它）
    if (options.testDummy && options.characterId.empty()) {
        options.characterId = "wooden-dummy";
    }

    if (listOnly || selftest) {
        std::printf("OrbDuel %s\n", orbduel::versionString());
        std::printf("SDL         %d.%d.%d\n", SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_PATCHLEVEL);
        std::printf("content     %s\n", root.string().c_str());
        // 角色列表以「真正加载进来的包」为准：hidden 的角色不出现在这里，
        // 否则 tools/probes 那种按 --list 排阵容的脚本会挑到加载期被跳过的角色。
        std::vector<std::string> characterIds = listDirs(root / "characters");
        orbduel::ContentLoader probe(root.string());
        probe.setIncludeHidden(options.testDummy);
        if (probe.loadAll()) {
            characterIds = probe.characterIds();
        }
        printIds("characters", characterIds);
        printIds("skills", listJsonFiles(root / "skills"));
        printIds("maps", listDirs(root / "maps"));

        int exitCode = 0;
        if (listDirs(root / "characters").empty() || listDirs(root / "maps").empty()) {
            std::printf("status      FAILED: content/characters 或 content/maps 为空\n");
            exitCode = 3;
        } else {
            std::printf("status      OK\n");
        }

        if (selftest && wantWindow) {
            exitCode = probeWindow();
        }
        return exitCode;
    }

    return orbduel::Game().run(options);
}
