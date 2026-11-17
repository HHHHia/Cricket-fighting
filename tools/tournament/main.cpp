// tools/tournament/main.cpp —— 批量胜率采集器（1v1 全对阵 + 多球混战全组合）。
//
// 为什么单独一个程序：orbduel.exe --headless 仍然是「按帧喂时钟」的循环，
// 一局 60 s 游戏时间至少等 7.5 s（8x 上限）；这里把同一个固定步长循环直接连续跑完，
// 一局通常十几毫秒。循环顺序与 Game::run 的对局分支、src/game/Forecast.cpp 的旁路模拟
// 保持一致（match.update → world.step → arena.update → 压碎事件 → dispatch）。
//
// 本程序不链 SDL：没有窗口、没有渲染、没有字体，所以也能在 CI / 远程会话里跑。
//
// 手动编译（没跑 CMake 时也能用；CMake target 叫 orbduel_tournament）：
//   g++ -std=c++17 -O2 -Wall -Wextra -Iinclude -Ithird_party tools/tournament/main.cpp `
//       src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp `
//       src/physics/Arena.cpp src/physics/Collision.cpp src/physics/World.cpp `
//       src/content/ContentLoader.cpp `
//       src/match/Hazard.cpp src/match/Match.cpp src/match/MatchRule.cpp src/match/Meteor.cpp `
//       src/match/Skill.cpp src/match/StallGuard.cpp src/match/Trail.cpp src/match/Zone.cpp `
//       -o build/bin/orbduel_tournament.exe
//
// 产物是 JSONL：第一行 meta（内容哈希 / 配置），之后每局一行。统计交给
// tools/tournament_report.py，采集器只负责「跑」和「记」。

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "orbduel/content/ContentLoader.hpp"
#include "orbduel/core/Event.hpp"
#include "orbduel/core/Log.hpp"
#include "orbduel/core/Rng.hpp"
#include "orbduel/match/Match.hpp"
#include "orbduel/physics/Arena.hpp"
#include "orbduel/physics/World.hpp"

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

constexpr float kStep = 1.0f / 120.0f;   // 和主循环同一个固定步长
constexpr std::uint32_t kSeedStride = 977;  // 和 winrate_matrix.py 同一个步长，方便对数

// ---------------------------------------------------------------------------
// 选项
// ---------------------------------------------------------------------------
struct Options {
    std::string content = "content";
    std::string mode = "both";        // 1v1 / ffa / both
    std::string chars;                // 逗号分隔；空 = 内容包全部角色
    std::string only;                 // 只跑「阵容里含这个角色」的格（增量调参用）
    std::string map = "duel-basic";   // 地图 id；all = 全部地图
    std::string sizes;                // 逗号分隔的 FFA 人数；空 = 3..角色数
    std::string out;                  // 空 = build/winrate/<hash>/rows.jsonl
    std::string shard;                // "i/N"
    std::string hazardKinds;          // 逗号分隔；空 = 全开；none = 全关
    int seeds = 96;
    std::uint32_t seedBase = 1000;
    float cap = 180.0f;
    int hazards = 3;                  // 每局随机事件名额；和游戏默认值一致
    int hazardInterval = 0;           // 0 = AUTO（跟内容模板走）
    bool ordersBoth = true;           // 1v1 两个顺序都跑
    bool mirrors = true;              // 1v1 同角色镜像（公平性校验）
    bool shuffleFfa = true;           // FFA 每局洗牌球序；--no-shuffle 时按给定顺序（对账用）
    bool resume = false;
    bool listOnly = false;
    bool help = false;
};

void printHelp() {
    std::printf(
        "orbduel_tournament —— 批量胜率采集器（无窗口 / 无 SDL / 固定步长）\n"
        "\n"
        "  --mode 1v1|ffa|both      默认 both\n"
        "  --chars a,b,c            默认内容包里全部已加载角色（hidden 的不算）\n"
        "  --only <id>              只跑阵容里含这个角色的格（改了一个角色时增量重测用）\n"
        "  --sizes 3,4,5,6          FFA 每局人数，默认 3..角色数\n"
        "  --map <id>|all           默认 duel-basic；all = 内容包里每张图\n"
        "  --seeds N                每格局数，默认 96\n"
        "  --seed-base N            第一颗种子，默认 1000（每颗 +977）\n"
        "  --orders both|one        1v1 两个顺序都跑 / 只跑一个，默认 both\n"
        "  --no-mirrors             不跑同角色镜像\n"
        "  --no-shuffle             FFA 不洗牌球序（和 --headless 对账时用）\n"
        "  --hazards N              每局随机事件名额，默认 3（和游戏默认一致）\n"
        "  --hazard-interval S      事件间隔秒，0 = AUTO，默认 0\n"
        "  --hazard-kinds a,b|none  默认全开（zone_damage,zone_slow,portal,pickup,launcher,spike）\n"
        "  --cap S                  单局上限秒数，默认 180\n"
        "  --shard i/N              只跑第 i 片（0 起），默认 0/1\n"
        "  --out PATH               JSONL 输出，默认 build/winrate/<content-hash>/rows.jsonl\n"
        "  --resume                 跳过输出里已有的 (模式,阵容,地图,种子)\n"
        "  --list                   只列角色 / 地图 / 组合数\n"
        "\n"
        "退出码：0 正常；2 参数 / 内容 / 续跑冲突。\n");
}

bool parseArgs(int argc, char** argv, Options& opt, std::string& error) {
    auto needValue = [&](int& i, const char* name) -> const char* {
        if (i + 1 >= argc) {
            error = std::string(name) + " 需要一个值";
            return nullptr;
        }
        return argv[++i];
    };
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            opt.help = true;
        } else if (arg == "--list") {
            opt.listOnly = true;
        } else if (arg == "--content") {
            const char* v = needValue(i, "--content");
            if (v == nullptr) {
                return false;
            }
            opt.content = v;
        } else if (arg == "--mode") {
            const char* v = needValue(i, "--mode");
            if (v == nullptr) {
                return false;
            }
            opt.mode = v;
        } else if (arg == "--chars") {
            const char* v = needValue(i, "--chars");
            if (v == nullptr) {
                return false;
            }
            opt.chars = v;
        } else if (arg == "--only") {
            const char* v = needValue(i, "--only");
            if (v == nullptr) {
                return false;
            }
            opt.only = v;
        } else if (arg == "--sizes") {
            const char* v = needValue(i, "--sizes");
            if (v == nullptr) {
                return false;
            }
            opt.sizes = v;
        } else if (arg == "--map") {
            const char* v = needValue(i, "--map");
            if (v == nullptr) {
                return false;
            }
            opt.map = v;
        } else if (arg == "--seeds") {
            const char* v = needValue(i, "--seeds");
            if (v == nullptr) {
                return false;
            }
            opt.seeds = std::atoi(v);
        } else if (arg == "--seed-base") {
            const char* v = needValue(i, "--seed-base");
            if (v == nullptr) {
                return false;
            }
            opt.seedBase = static_cast<std::uint32_t>(std::strtoul(v, nullptr, 10));
        } else if (arg == "--orders") {
            const char* v = needValue(i, "--orders");
            if (v == nullptr) {
                return false;
            }
            const std::string value = v;
            if (value != "both" && value != "one") {
                error = "--orders 只能是 both 或 one";
                return false;
            }
            opt.ordersBoth = value == "both";
        } else if (arg == "--no-mirrors") {
            opt.mirrors = false;
        } else if (arg == "--no-shuffle") {
            opt.shuffleFfa = false;
        } else if (arg == "--hazards") {
            const char* v = needValue(i, "--hazards");
            if (v == nullptr) {
                return false;
            }
            opt.hazards = std::atoi(v);
        } else if (arg == "--hazard-interval") {
            const char* v = needValue(i, "--hazard-interval");
            if (v == nullptr) {
                return false;
            }
            opt.hazardInterval = std::atoi(v);
        } else if (arg == "--hazard-kinds") {
            const char* v = needValue(i, "--hazard-kinds");
            if (v == nullptr) {
                return false;
            }
            opt.hazardKinds = v;
        } else if (arg == "--cap") {
            const char* v = needValue(i, "--cap");
            if (v == nullptr) {
                return false;
            }
            opt.cap = static_cast<float>(std::atof(v));
        } else if (arg == "--shard") {
            const char* v = needValue(i, "--shard");
            if (v == nullptr) {
                return false;
            }
            opt.shard = v;
        } else if (arg == "--out") {
            const char* v = needValue(i, "--out");
            if (v == nullptr) {
                return false;
            }
            opt.out = v;
        } else if (arg == "--resume") {
            opt.resume = true;
        } else {
            error = "未知参数: " + arg;
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// 小工具
// ---------------------------------------------------------------------------
std::uint64_t fnv1a(std::uint64_t hash, const std::string& text) {
    for (unsigned char byte : text) {
        hash ^= static_cast<std::uint64_t>(byte);
        hash *= 1099511628211ull;
    }
    return hash;
}

std::uint64_t fnv1a(std::uint64_t hash, std::uint64_t value) {
    for (int byte = 0; byte < 8; ++byte) {
        hash ^= (value >> (byte * 8)) & 0xFFull;
        hash *= 1099511628211ull;
    }
    return hash;
}

std::string hex64(std::uint64_t value) {
    char text[17] = {};
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
    return text;
}

std::vector<std::string> splitComma(const std::string& text) {
    std::vector<std::string> parts;
    std::string current;
    for (char ch : text) {
        if (ch == ',') {
            if (!current.empty()) {
                parts.push_back(current);
            }
            current.clear();
        } else if (ch != ' ' && ch != '\t') {
            current.push_back(ch);
        }
    }
    if (!current.empty()) {
        parts.push_back(current);
    }
    return parts;
}

// 内容指纹：所有文件的相对路径 + 大小 + 修改时间。内容一改就换一份结果，
// 避免别的会话改完内容后新旧结果混进同一张表。
std::uint64_t hashContent(const fs::path& root) {
    std::error_code ec;
    std::vector<fs::path> files;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file(ec)) {
            files.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end());
    std::uint64_t hash = 1469598103934665603ull;
    for (const fs::path& file : files) {
        std::error_code sizeEc;
        const auto size = static_cast<std::uint64_t>(fs::file_size(file, sizeEc));
        std::error_code timeEc;
        const auto stamp = static_cast<std::uint64_t>(
            fs::last_write_time(file, timeEc).time_since_epoch().count());
        hash = fnv1a(hash, fs::relative(file, root, ec).generic_string());
        hash = fnv1a(hash, size);
        hash = fnv1a(hash, stamp);
    }
    return hash;
}

// 和 src/game/main.cpp 同一套：先看命令行给的路径，再从 exe 所在目录向上找 4 层。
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

const char* hazardKindKey(int index) {
    switch (index) {
    case 0: return "zone_damage";
    case 1: return "zone_slow";
    case 2: return "portal";
    case 3: return "pickup";
    case 4: return "launcher";
    case 5: return "spike";
    default: return "";
    }
}

int hazardKindIndex(const std::string& key) {
    for (int i = 0; i < static_cast<int>(orbduel::kHazardKindCount); ++i) {
        if (key == hazardKindKey(i)) {
            return i;
        }
    }
    return -1;
}

// ---------------------------------------------------------------------------
// 任务：一片「格子」= 一套阵容 + 一张图；每格跑 seeds 颗种子
// ---------------------------------------------------------------------------
struct Cell {
    bool ffa = false;
    std::vector<const orbduel::CharacterDef*> base;  // FFA 是内容包顺序（跑的时候洗牌）
    const orbduel::MapDef* map = nullptr;
};

std::uint64_t cellHash(const Cell& cell) {
    std::vector<std::string> ids;
    ids.reserve(cell.base.size());
    for (const orbduel::CharacterDef* def : cell.base) {
        ids.push_back(def->id);
    }
    std::sort(ids.begin(), ids.end());
    std::uint64_t hash = 1469598103934665603ull;
    hash = fnv1a(hash, cell.ffa ? "ffa" : "1v1");
    hash = fnv1a(hash, cell.map->id);
    for (const std::string& id : ids) {
        hash = fnv1a(hash, id);
    }
    return hash;
}

// 续跑用的键：模式 + 阵容（1v1 分顺序，FFA 不分）+ 地图 + 种子。
std::string cellKey(const Cell& cell, std::uint32_t seed) {
    std::string key;
    if (cell.ffa) {
        std::vector<std::string> ids;
        for (const orbduel::CharacterDef* def : cell.base) {
            ids.push_back(def->id);
        }
        std::sort(ids.begin(), ids.end());
        key = "ffa|";
        for (const std::string& id : ids) {
            key += id;
            key += ',';
        }
    } else {
        key = "1v1|" + cell.base[0]->id + "|" + cell.base[1]->id;
    }
    key += "|" + cell.map->id + "|" + std::to_string(seed);
    return key;
}

// 迭代式组合枚举（不用递归）：对 n 选 k 的每个下标组合调用 fn。
template <typename Fn>
void forEachCombination(int n, int k, Fn fn) {
    if (k <= 0 || k > n) {
        return;
    }
    std::vector<int> index(static_cast<std::size_t>(k));
    for (int i = 0; i < k; ++i) {
        index[static_cast<std::size_t>(i)] = i;
    }
    while (true) {
        fn(index);
        int i = k - 1;
        while (i >= 0 && index[static_cast<std::size_t>(i)] == n - k + i) {
            --i;
        }
        if (i < 0) {
            return;
        }
        ++index[static_cast<std::size_t>(i)];
        for (int j = i + 1; j < k; ++j) {
            index[static_cast<std::size_t>(j)] = index[static_cast<std::size_t>(j - 1)] + 1;
        }
    }
}

// ---------------------------------------------------------------------------
// 跑一局
// ---------------------------------------------------------------------------
struct Trial {
    bool finished = false;
    int winner = -2;               // 球序号（相对 order）；-2 = 没打完，-1 = 平局
    float seconds = 0.0f;
    std::string reason;
    std::vector<float> hp;
    std::vector<const orbduel::CharacterDef*> order;  // 实际球序（FFA 洗过牌）
};

Trial runTrial(const Cell& cell, const orbduel::ContentPack& pack, std::uint32_t seed,
               float cap, const orbduel::HazardSettings& hazards, std::uint64_t hash,
               bool shuffleFfa) {
    Trial trial;
    trial.order = cell.base;

    // FFA 洗牌：球序号会影响出生点内圈位置和随机数消耗顺序，固定顺序会给 P1 系统性偏差。
    // 洗牌种子只由 (seed, 阵容, 地图) 决定，跟任务在列表里的位置无关，换角色集也能复现。
    if (shuffleFfa && cell.ffa && trial.order.size() > 2) {
        orbduel::Rng shuffle(static_cast<std::uint64_t>(seed) * 0x9E3779B97F4A7C15ull ^ hash ^
                             0xD1B54A32D192ED03ull);
        for (std::size_t i = trial.order.size(); i > 1; --i) {
            const int j = shuffle.rangeInt(0, static_cast<int>(i));
            std::swap(trial.order[i - 1], trial.order[static_cast<std::size_t>(j)]);
        }
    }

    orbduel::EventBus events;
    orbduel::Arena arena;
    orbduel::World world(events, arena);
    orbduel::Match match(events, world, arena);

    // 和 Game::run 一样：撞击与压碎必须订阅，少了伤害就不结算。
    events.subscribe(orbduel::EventType::Hit,
                     [&match](const orbduel::Event& event) { match.onEvent(event); });
    events.subscribe(orbduel::EventType::ObstacleCrushed,
                     [&match](const orbduel::Event& event) { match.onEvent(event); });
    // 墙反弹 → 混沌碰撞（ADR-044）与巨像的硬壁石柱（ADR-048）。Game::run 也订阅了这一条；
    // 少了它，采集器里巨像永远不掉石柱，同一颗种子会和 --headless 打出两场不同的球。
    events.subscribe(orbduel::EventType::WallBounce,
                     [&match](const orbduel::Event& event) { match.onEvent(event); });

    // 必须在 setup() 之前：名额是在 reset 时排出来的。
    match.hazards().setSettings(hazards);

    orbduel::Rng rng(seed);
    match.setup(trial.order, *cell.map, pack, rng);
    match.start();

    while (match.phase() != orbduel::MatchPhase::Finished && match.elapsed() < cap) {
        match.update(kStep);
        world.step(kStep);

        const std::vector<orbduel::Obstacle> crushed = arena.update(kStep);
        for (const orbduel::Obstacle& obstacle : crushed) {
            // 与 Game::run 一致：运行时障碍（ADR-048 的石柱）被缩圈吞掉只是消失，不发压碎爆伤
            if (obstacle.dynamic) {
                continue;
            }
            orbduel::Event event;
            event.type = orbduel::EventType::ObstacleCrushed;
            event.a = obstacle.id;
            event.pos = obstacle.pos;
            event.value = obstacle.shape == orbduel::ObstacleShape::Circle
                              ? obstacle.radius
                              : std::max(obstacle.size.x, obstacle.size.y) * 0.5f;
            events.publish(event);
        }
        events.dispatch();
    }

    trial.seconds = match.elapsed();
    trial.finished = match.phase() == orbduel::MatchPhase::Finished;
    const int count = match.fighterCount();
    trial.hp.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        trial.hp.push_back(match.fighter(i).hp);
    }
    if (trial.finished) {
        const int winnerId = match.result().winnerId;
        trial.winner = -1;
        for (int i = 0; i < count; ++i) {
            if (match.fighter(i).bodyId == winnerId) {
                trial.winner = i;
                break;
            }
        }
        trial.reason = match.result().reason;
    }
    return trial;
}

} // namespace

int main(int argc, char** argv) {
    Options options;
    std::string error;
    if (!parseArgs(argc, argv, options, error)) {
        std::fprintf(stderr, "参数错误: %s\n", error.c_str());
        return 2;
    }
    if (options.help) {
        printHelp();
        return 0;
    }
    if (options.seeds <= 0) {
        std::fprintf(stderr, "--seeds 必须 > 0\n");
        return 2;
    }
    if (options.seedBase == 0) {
        options.seedBase = 1;   // seed 0 在游戏里是「用默认种子」，别在这条线上制造特例
    }
    if (options.hazards < 0) {
        options.hazards = 0;
    }

    const fs::path root = resolveContentRoot(options.content, argc > 0 ? argv[0] : nullptr);
    orbduel::ContentLoader loader(root.string());
    if (!loader.loadAll()) {
        std::fprintf(stderr, "内容加载失败（%s），先跑 tools/validate_content.ps1\n",
                     root.string().c_str());
        for (const orbduel::LoadIssue& issue : loader.issues()) {
            std::fprintf(stderr, "  [%s] %s\n", issue.source.c_str(), issue.message.c_str());
        }
        return 2;
    }
    const orbduel::ContentPack& pack = loader.pack();
    if (pack.characters.size() < 2) {
        std::fprintf(stderr, "内容包里少于 2 个角色\n");
        return 2;
    }

    // 角色：默认内容包全部（hidden 的已经在加载期被跳过）。
    std::vector<const orbduel::CharacterDef*> chars;
    if (options.chars.empty()) {
        for (const orbduel::CharacterDef& def : pack.characters) {
            chars.push_back(&def);
        }
    } else {
        for (const std::string& id : splitComma(options.chars)) {
            const orbduel::CharacterDef* def = pack.findCharacter(id);
            if (def == nullptr) {
                std::fprintf(stderr, "内容包里没有角色: %s\n", id.c_str());
                return 2;
            }
            chars.push_back(def);
        }
    }

    // 地图：默认 duel-basic（和游戏默认一致）；all = 全部。找不到默认图就退回第一张。
    std::vector<const orbduel::MapDef*> maps;
    if (options.map == "all") {
        for (const orbduel::MapDef& def : pack.maps) {
            maps.push_back(&def);
        }
    } else {
        const orbduel::MapDef* def = pack.findMap(options.map);
        if (def == nullptr) {
            if (!options.map.empty() && options.map != "duel-basic") {
                std::fprintf(stderr, "内容包里没有地图: %s\n", options.map.c_str());
                return 2;
            }
            def = &pack.maps.front();
        }
        maps.push_back(def);
    }

    // FFA 人数：默认 3..角色数。
    std::vector<int> sizes;
    if (!options.sizes.empty()) {
        for (const std::string& text : splitComma(options.sizes)) {
            const int size = std::atoi(text.c_str());
            if (size < 3 || size > orbduel::kMaxFighters || size > static_cast<int>(chars.size())) {
                std::fprintf(stderr, "--sizes 里的 %d 不合法（3..%d，且不超过角色数 %zu）\n",
                             size, orbduel::kMaxFighters, chars.size());
                return 2;
            }
            sizes.push_back(size);
        }
    } else {
        for (int size = 3; size <= static_cast<int>(chars.size()); ++size) {
            sizes.push_back(size);
        }
    }
    std::sort(sizes.begin(), sizes.end());
    sizes.erase(std::unique(sizes.begin(), sizes.end()), sizes.end());

    // 模式
    const bool want1v1 = options.mode == "both" || options.mode == "1v1";
    const bool wantFfa = options.mode == "both" || options.mode == "ffa";
    if (!want1v1 && !wantFfa) {
        std::fprintf(stderr, "--mode 只能是 1v1 / ffa / both\n");
        return 2;
    }
    if (wantFfa && chars.size() < 3) {
        std::fprintf(stderr, "FFA 至少要 3 个角色\n");
        return 2;
    }

    // 随机事件设置
    orbduel::HazardSettings hazardSettings;
    hazardSettings.maxPerMatch = options.hazards;
    hazardSettings.intervalSec = options.hazardInterval;
    if (options.hazardKinds == "none") {
        for (std::size_t i = 0; i < orbduel::kHazardKindCount; ++i) {
            hazardSettings.kindEnabled[i] = false;
        }
    } else if (!options.hazardKinds.empty()) {
        for (std::size_t i = 0; i < orbduel::kHazardKindCount; ++i) {
            hazardSettings.kindEnabled[i] = false;
        }
        for (const std::string& key : splitComma(options.hazardKinds)) {
            const int index = hazardKindIndex(key);
            if (index < 0) {
                std::fprintf(stderr, "未知事件 kind: %s\n", key.c_str());
                return 2;
            }
            hazardSettings.kindEnabled[static_cast<std::size_t>(index)] = true;
        }
    }

    // 格子
    std::vector<Cell> cells;
    for (const orbduel::MapDef* map : maps) {
        if (want1v1) {
            for (std::size_t a = 0; a < chars.size(); ++a) {
                for (std::size_t b = 0; b < chars.size(); ++b) {
                    const bool same = a == b;
                    if (same && !options.mirrors) {
                        continue;
                    }
                    if (!same && !options.ordersBoth && b < a) {
                        continue;   // 只跑一个顺序
                    }
                    Cell cell;
                    cell.ffa = false;
                    cell.base = {chars[a], chars[b]};
                    cell.map = map;
                    cells.push_back(cell);
                }
            }
        }
        if (wantFfa) {
            for (int size : sizes) {
                forEachCombination(static_cast<int>(chars.size()), size,
                                   [&](const std::vector<int>& index) {
                                       Cell cell;
                                       cell.ffa = true;
                                       cell.map = map;
                                       for (int at : index) {
                                           cell.base.push_back(chars[static_cast<std::size_t>(at)]);
                                       }
                                       cells.push_back(cell);
                                   });
            }
        }
    }
    if (cells.empty()) {
        std::fprintf(stderr, "没有可跑的组合（检查 --mode / --sizes / --chars）\n");
        return 2;
    }

    // 增量：只跑阵容里含这一个角色的格（改了一个角色的数值时，其余格子的结果是确定的，
    // 上一轮的 rows 可以直接复用）。必须在分片之前过滤，否则分片编号会对不上。
    if (!options.only.empty()) {
        std::vector<Cell> kept;
        for (const Cell& cell : cells) {
            bool contains = false;
            for (const orbduel::CharacterDef* def : cell.base) {
                if (def != nullptr && def->id == options.only) {
                    contains = true;
                    break;
                }
            }
            if (contains) {
                kept.push_back(cell);
            }
        }
        if (kept.empty()) {
            std::fprintf(stderr, "--only 找不到角色 %s\n", options.only.c_str());
            return 2;
        }
        cells = kept;
    }

    // 分片
    int shardIndex = 0;
    int shardCount = 1;
    if (!options.shard.empty()) {
        const std::size_t slash = options.shard.find('/');
        if (slash == std::string::npos) {
            std::fprintf(stderr, "--shard 要写成 i/N，例如 0/8\n");
            return 2;
        }
        shardIndex = std::atoi(options.shard.substr(0, slash).c_str());
        shardCount = std::atoi(options.shard.substr(slash + 1).c_str());
        if (shardCount <= 0 || shardIndex < 0 || shardIndex >= shardCount) {
            std::fprintf(stderr, "--shard 的 i 必须在 [0, N) 里\n");
            return 2;
        }
    }

    const std::uint64_t contentHash = hashContent(root);
    const std::string hashText = hex64(contentHash);
    if (options.out.empty()) {
        options.out = "build/winrate/" + hashText + "/rows.jsonl";
    }
    const fs::path outPath(options.out);
    std::error_code ec;
    if (!outPath.parent_path().empty()) {
        fs::create_directories(outPath.parent_path(), ec);
    }

    if (options.listOnly) {
        std::printf("characters (%zu):", chars.size());
        for (const orbduel::CharacterDef* def : chars) {
            std::printf(" %s", def->id.c_str());
        }
        std::printf("\nmaps (%zu):", maps.size());
        for (const orbduel::MapDef* def : maps) {
            std::printf(" %s", def->id.c_str());
        }
        long long oneVsOne = 0;
        long long ffa = 0;
        for (const Cell& cell : cells) {
            if (cell.ffa) {
                ++ffa;
            } else {
                ++oneVsOne;
            }
        }
        std::printf("\ncells: 1v1=%lld ffa=%lld seeds=%d total=%lld\n", oneVsOne, ffa,
                    options.seeds, (oneVsOne + ffa) * options.seeds);
        std::printf("content_hash: %s\n", hashText.c_str());
        return 0;
    }

    // 续跑：先读旧文件里的 (meta, 键)。内容哈希不一致就拒绝，防止两份内容混成一张表。
    std::vector<std::string> done;
    if (options.resume && fs::is_regular_file(outPath)) {
        std::ifstream in(outPath, std::ios::binary);
        std::string line;
        std::string oldHash;
        while (std::getline(in, line)) {
            if (line.empty()) {
                continue;
            }
            json row;
            try {
                row = json::parse(line);
            } catch (const std::exception&) {
                continue;   // 上次被中断，最后一行可能写了一半
            }
            if (row.value("kind", "") == "meta") {
                oldHash = row.value("content_hash", "");
            } else if (row.contains("mode") && row.contains("lineup") && row.contains("map") &&
                       row.contains("seed")) {
                std::vector<std::string> ids;
                for (const json& id : row["lineup"]) {
                    ids.push_back(id.get<std::string>());
                }
                std::sort(ids.begin(), ids.end());
                std::string key = row.value("mode", "") == "ffa" ? "ffa|" : "1v1|";
                if (row.value("mode", "") == "1v1") {
                    key += row["lineup"][0].get<std::string>() + "|" +
                           row["lineup"][1].get<std::string>() + "|";
                } else {
                    for (const std::string& id : ids) {
                        key += id;
                        key += ',';
                    }
                    key += "|";
                }
                key += row["map"].get<std::string>() + "|" + std::to_string(row["seed"].get<std::uint32_t>());
                done.push_back(key);
            }
        }
        std::sort(done.begin(), done.end());
        done.erase(std::unique(done.begin(), done.end()), done.end());
        if (!oldHash.empty() && oldHash != hashText) {
            std::fprintf(stderr,
                         "拒绝续跑：%s 里的内容哈希是 %s，当前内容是 %s。\n"
                         "内容改过就换一个 --out，别把两份结果混进同一张表。\n",
                         outPath.string().c_str(), oldHash.c_str(), hashText.c_str());
            return 2;
        }
    }

    std::ofstream out(outPath, std::ios::binary | (options.resume ? std::ios::app : std::ios::trunc));
    if (!out) {
        std::fprintf(stderr, "写不了输出文件: %s\n", outPath.string().c_str());
        return 2;
    }

    const long long totalTasks = static_cast<long long>(cells.size()) *
                                 static_cast<long long>(shardCount) * options.seeds;
    if (!options.resume) {
        json meta;
        meta["kind"] = "meta";
        meta["version"] = 1;
        meta["content_hash"] = hashText;
        meta["content_root"] = root.string();
        meta["chars"] = json::array();
        for (const orbduel::CharacterDef* def : chars) {
            meta["chars"].push_back(def->id);
        }
        meta["maps"] = json::array();
        for (const orbduel::MapDef* def : maps) {
            meta["maps"].push_back(def->id);
        }
        json hazardKindsJson = json::array();
        for (std::size_t i = 0; i < orbduel::kHazardKindCount; ++i) {
            json entry;
            entry[hazardKindKey(static_cast<int>(i))] = hazardSettings.kindEnabled[i];
            hazardKindsJson.push_back(entry);
        }
        json hazardsJson;
        hazardsJson["max_per_match"] = hazardSettings.maxPerMatch;
        hazardsJson["interval"] = hazardSettings.intervalSec;
        hazardsJson["kinds"] = hazardKindsJson;
        meta["config"] = {{"mode", options.mode},
                          {"sizes", sizes},
                          {"seeds", options.seeds},
                          {"seed_base", options.seedBase},
                          {"cap", options.cap},
                          {"orders_both", options.ordersBoth},
                          {"mirrors", options.mirrors},
                          {"shuffle_ffa", options.shuffleFfa},
                          {"shard", options.shard.empty() ? "0/1" : options.shard},
                          {"hazards", hazardsJson}};
        out << meta.dump() << '\n';
    }

    // 跑之前把 info 静音：一局几百行 spawn / escape 日志会把进度刷没。
    // 排查「采集器和游戏对不上」时设 ORBDUEL_T_LOG=1，只跑一格 + 1 seed 再和 --headless 的日志逐行比。
    orbduel::log::setQuiet(std::getenv("ORBDUEL_T_LOG") == nullptr);

    const auto startTime = std::chrono::steady_clock::now();
    long long ran = 0;
    long long skipped = 0;
    long long timeouts = 0;
    long long taskIndex = 0;
    long long myTasks = 0;
    for (const Cell& cell : cells) {
        for (int seedIndex = 0; seedIndex < options.seeds; ++seedIndex) {
            const std::uint32_t seed = options.seedBase +
                                       static_cast<std::uint32_t>(seedIndex) * kSeedStride;
            const long long index = taskIndex++;
            if (shardCount > 1 && index % shardCount != shardIndex) {
                continue;
            }
            ++myTasks;

            const std::string key = cellKey(cell, seed);
            if (std::binary_search(done.begin(), done.end(), key)) {
                ++skipped;
                continue;
            }

            const Trial trial = runTrial(cell, pack, seed, options.cap, hazardSettings,
                                         cellHash(cell), options.shuffleFfa);
            if (!trial.finished) {
                ++timeouts;
            }

            json row;
            row["kind"] = "row";
            row["mode"] = cell.ffa ? "ffa" : "1v1";
            row["map"] = cell.map->id;
            row["lineup"] = json::array();
            for (const orbduel::CharacterDef* def : trial.order) {
                row["lineup"].push_back(def->id);
            }
            row["seed"] = seed;
            if (trial.winner == -2) {
                row["winner"] = nullptr;
            } else {
                row["winner"] = trial.winner;
            }
            row["finished"] = trial.finished;
            row["draw"] = trial.finished && trial.winner == -1;
            row["seconds"] = std::round(static_cast<double>(trial.seconds) * 100.0) / 100.0;
            row["hp"] = json::array();
            for (const float hp : trial.hp) {
                row["hp"].push_back(std::round(static_cast<double>(hp) * 100.0) / 100.0);
            }
            row["reason"] = trial.reason;
            out << row.dump() << '\n';
            ++ran;

            if (ran % 200 == 0) {
                const double elapsed = std::chrono::duration<double>(
                                           std::chrono::steady_clock::now() - startTime)
                                           .count();
                const double rate = ran > 0 ? static_cast<double>(ran) / elapsed : 0.0;
                const double eta = rate > 0.0 ? (static_cast<double>(myTasks - ran - skipped)) / rate
                                              : 0.0;
                std::fprintf(stderr, "  %lld/%lld  %.1fs  %.0f 局/s  ETA %.0fs\n", ran, myTasks,
                             elapsed, rate, eta);
                out.flush();
            }
        }
    }
    out.flush();

    const double wall = std::chrono::duration<double>(
                            std::chrono::steady_clock::now() - startTime)
                            .count();
    json summary;
    summary["matches"] = ran;
    summary["skipped"] = skipped;
    summary["timeouts"] = timeouts;
    summary["wall_seconds"] = std::round(wall * 100.0) / 100.0;
    summary["ms_per_match"] = ran > 0 ? std::round(wall * 1000.0 / static_cast<double>(ran) * 10.0) / 10.0 : 0.0;
    summary["out"] = outPath.string();
    summary["content_hash"] = hashText;
    std::printf("%s\n", summary.dump().c_str());

    if (ran == 0 && skipped == 0) {
        std::fprintf(stderr, "这一片没有任务（total=%lld）\n", totalTasks);
    }
    return 0;
}
