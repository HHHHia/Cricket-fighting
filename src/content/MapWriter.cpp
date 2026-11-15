#include "orbduel/content/MapWriter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

#include <nlohmann/json.hpp>

namespace orbduel {

namespace {

namespace fs = std::filesystem;

// 三档尺寸都保持 16:9。逻辑分辨率直接等于地图尺寸（Renderer::init 用的就是它），
// 所以非 16:9 的地图不是不能跑，只是黑边更大，这里索性不开放。
const Vec2 kSizes[kMapSizeTierCount] = {
    {960.0f, 540.0f},
    {1280.0f, 720.0f},
    {1920.0f, 1080.0f},
};

const PaletteDef kPalettes[kPaletteCount] = {
    {"cyber", Rgba{16, 17, 24, 255}, Rgba{90, 120, 255, 255}},
    {"lava", Rgba{26, 14, 12, 255}, Rgba{255, 110, 60, 255}},
    {"forest", Rgba{12, 24, 18, 255}, Rgba{96, 220, 150, 255}},
    {"mono", Rgba{18, 18, 20, 255}, Rgba{205, 210, 220, 255}},
};

// 缩圈表：[尺寸档][节奏档] = {起始秒, 间隔秒}。
// 小图场地小、缩一圈掉的距离少，所以节奏整体更快；大图反过来慢一点，
// 否则 1920 的图上 8 秒一缩会来不及换位。
const float kShrinkTable[kMapSizeTierCount][kShrinkPresetCount][2] = {
    {{15.0f, 7.0f}, {22.0f, 10.0f}, {35.0f, 13.0f}},    // 小 960x540
    {{18.0f, 9.0f}, {25.0f, 10.0f}, {40.0f, 15.0f}},    // 中 1280x720
    {{24.0f, 11.0f}, {32.0f, 12.0f}, {50.0f, 18.0f}},   // 大 1920x1080
};

constexpr float kCircleRadii[kObstacleTierCount] = {24.0f, 40.0f, 64.0f};
const Vec2 kBarSizes[kObstacleTierCount] = {
    {120.0f, 20.0f},
    {240.0f, 24.0f},
    {400.0f, 32.0f},
};

// 出生点到墙与障碍物要留的空隙：球半径 24，再加 6 让它不至于一出生就贴着边。
constexpr float kSpawnClearance = 30.0f;
constexpr int kMaxObstacles = 12;

int tierOfSize(Vec2 size) {
    int best = 1;
    float bestGap = std::fabs(size.x - kSizes[1].x);
    for (int i = 0; i < kMapSizeTierCount; ++i) {
        const float gap = std::fabs(size.x - kSizes[i].x);
        if (gap < bestGap) {
            bestGap = gap;
            best = i;
        }
    }
    return best;
}

// "custom-7" → 7；不是纯数字就返回 -1。
int customNumber(const std::string& id) {
    const std::size_t prefix = std::string(kCustomMapPrefix).size();
    if (id.size() <= prefix) {
        return -1;
    }
    int value = 0;
    for (std::size_t i = prefix; i < id.size(); ++i) {
        const char c = id[i];
        if (c < '0' || c > '9') {
            return -1;
        }
        value = value * 10 + (c - '0');
    }
    return value;
}

std::string nextCustomId(const std::vector<fs::path>& roots) {
    int highest = 0;
    for (const fs::path& root : roots) {
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(root, ec)) {
            if (!entry.is_directory(ec)) {
                continue;
            }
            const int number = customNumber(entry.path().filename().string());
            if (number > highest) {
                highest = number;
            }
        }
    }
    return std::string(kCustomMapPrefix) + std::to_string(highest + 1);
}

bool circleOverlapsObstacle(Vec2 pos, float radius, const ObstacleDef& obstacle) {
    if (obstacle.shape == "circle") {
        const float reach = radius + obstacle.radius;
        return lengthSq(pos - obstacle.pos) < reach * reach;
    }
    // 圆-矩形：把圆心夹到矩形上取最近点，再比距离（和 Collision.cpp 的思路一致）
    const float halfW = obstacle.size.x * 0.5f;
    const float halfH = obstacle.size.y * 0.5f;
    const Vec2 nearest{
        clampf(pos.x, obstacle.pos.x - halfW, obstacle.pos.x + halfW),
        clampf(pos.y, obstacle.pos.y - halfH, obstacle.pos.y + halfH),
    };
    return lengthSq(pos - nearest) < radius * radius;
}

bool obstacleInsideBounds(const ObstacleDef& obstacle, Vec2 size) {
    if (obstacle.shape == "circle") {
        return obstacle.pos.x - obstacle.radius >= -0.5f &&
               obstacle.pos.x + obstacle.radius <= size.x + 0.5f &&
               obstacle.pos.y - obstacle.radius >= -0.5f &&
               obstacle.pos.y + obstacle.radius <= size.y + 0.5f;
    }
    const float halfW = obstacle.size.x * 0.5f;
    const float halfH = obstacle.size.y * 0.5f;
    return obstacle.pos.x - halfW >= -0.5f && obstacle.pos.x + halfW <= size.x + 0.5f &&
           obstacle.pos.y - halfH >= -0.5f && obstacle.pos.y + halfH <= size.y + 0.5f;
}

} // namespace

bool isCustomMapId(const std::string& id) {
    const std::string prefix(kCustomMapPrefix);
    return id.size() > prefix.size() && id.compare(0, prefix.size(), prefix) == 0;
}

Vec2 mapSizeForTier(int tier) {
    const int index = std::clamp(tier, 0, kMapSizeTierCount - 1);
    return kSizes[index];
}

int sizeTierOf(Vec2 size) { return tierOfSize(size); }

const PaletteDef& paletteAt(int index) {
    return kPalettes[std::clamp(index, 0, kPaletteCount - 1)];
}

ShrinkDef shrinkFor(Vec2 size, int preset) {
    const int tier = tierOfSize(size);
    const int rhythm = std::clamp(preset, 0, kShrinkPresetCount - 1);

    ShrinkDef shrink;
    shrink.firstAt = kShrinkTable[tier][rhythm][0];
    shrink.interval = kShrinkTable[tier][rhythm][1];
    shrink.step = 0.10f;
    shrink.minInset = 1.0f;      // 一路缩到 0，靠缩圈结束对局（和 duel-basic 一致）
    shrink.warnTime = 1.0f;
    shrink.animTime = 1.5f;
    shrink.damagePerSec = 4.0f;
    shrink.lullTrigger = 60.0f;
    return shrink;
}

float circleRadiusForTier(int tier) {
    return kCircleRadii[std::clamp(tier, 0, kObstacleTierCount - 1)];
}

Vec2 barSizeForTier(int tier, bool vertical) {
    const Vec2 size = kBarSizes[std::clamp(tier, 0, kObstacleTierCount - 1)];
    if (vertical) {
        return Vec2{size.y, size.x};
    }
    return size;
}

MapDraft draftFromMap(const MapDef& map) {
    MapDraft draft;
    draft.id = map.id;
    draft.size = map.size;

    draft.palette = 0;
    for (int i = 0; i < kPaletteCount; ++i) {
        if (kPalettes[i].bg.r == map.theme.bgColor.r && kPalettes[i].bg.g == map.theme.bgColor.g &&
            kPalettes[i].bg.b == map.theme.bgColor.b && kPalettes[i].wall.r == map.theme.wallColor.r &&
            kPalettes[i].wall.g == map.theme.wallColor.g &&
            kPalettes[i].wall.b == map.theme.wallColor.b) {
            draft.palette = i;
            break;
        }
    }

    // 缩圈节奏按「起始秒最接近」反推：写盘时用的就是同一张表，所以再编辑能精确还原。
    const int tier = tierOfSize(map.size);
    draft.shrinkPreset = 1;
    float bestGap = 1e9f;
    for (int i = 0; i < kShrinkPresetCount; ++i) {
        const float gap = std::fabs(kShrinkTable[tier][i][0] - map.shrink.firstAt);
        if (gap < bestGap) {
            bestGap = gap;
            draft.shrinkPreset = i;
        }
    }

    draft.obstacles = map.obstacles;
    const std::size_t spawnCount = std::min<std::size_t>(map.spawns.size(), 2);
    for (std::size_t i = 0; i < spawnCount; ++i) {
        draft.spawns[i] = map.spawns[i];
    }
    if (spawnCount < 2) {
        // 内容里出生点不足两个时补默认值，编辑器自己保证始终有两个
        draft.spawns[0].pos = Vec2{map.size.x * 0.17f, map.size.y * 0.5f};
        draft.spawns[0].dir = Vec2{1.0f, 0.0f};
        draft.spawns[1].pos = Vec2{map.size.x * 0.83f, map.size.y * 0.5f};
        draft.spawns[1].dir = Vec2{-1.0f, 0.0f};
    }
    return draft;
}

DraftIssue validateDraft(const MapDraft& draft) {
    if (isCustomMapId(draft.id) == false) {
        return DraftIssue::IdNotCustom;
    }
    if (static_cast<int>(draft.obstacles.size()) > kMaxObstacles) {
        return DraftIssue::TooManyObstacles;
    }
    for (const ObstacleDef& obstacle : draft.obstacles) {
        if (!obstacleInsideBounds(obstacle, draft.size)) {
            return DraftIssue::ObstacleOutOfBounds;
        }
    }
    for (const SpawnDef& spawn : draft.spawns) {
        if (spawn.pos.x < kSpawnClearance || spawn.pos.x > draft.size.x - kSpawnClearance ||
            spawn.pos.y < kSpawnClearance || spawn.pos.y > draft.size.y - kSpawnClearance) {
            return DraftIssue::SpawnOutOfBounds;
        }
        for (const ObstacleDef& obstacle : draft.obstacles) {
            if (circleOverlapsObstacle(spawn.pos, kSpawnClearance, obstacle)) {
                return DraftIssue::SpawnBlocked;
            }
        }
    }
    return DraftIssue::None;
}

MapDef buildMap(const MapDraft& draft) {
    MapDef map;
    map.format = 1;
    map.id = draft.id;
    map.size = draft.size;

    const int number = customNumber(draft.id);
    const std::string suffix = number >= 0 ? std::to_string(number) : draft.id;
    map.name.en = "Custom Map " + suffix;
    map.name.zh = "自定地图 " + suffix;

    const PaletteDef& palette = paletteAt(draft.palette);
    map.theme.bgColor = palette.bg;
    map.theme.wallColor = palette.wall;
    map.theme.wallThickness = 6.0f;

    map.spawns = {draft.spawns[0], draft.spawns[1]};
    map.obstacles = draft.obstacles;

    // 和 duel-basic 保持同一套：撞击不掉血（伤害只来自技能和缩圈）
    map.physics.damageScale = 0.0f;
    map.shrink = shrinkFor(draft.size, draft.shrinkPreset);
    map.seed = 0;
    return map;
}

std::string userMapsRoot() {
    if (const char* base = std::getenv("LOCALAPPDATA")) {
        return (fs::path(base) / "OrbDuel" / "maps").string();
    }
    std::error_code ec;
    return (fs::temp_directory_path(ec) / "OrbDuel-maps").string();
}

namespace {

// 把一张图写进 dir/map.json；成功返回 true。不负责校验。
bool writeMapTo(const fs::path& dir, const MapDef& map, std::string& error) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) {
        error = "create_directories failed: " + ec.message() + " (" +
                std::to_string(ec.value()) + ") dir=" + fs::absolute(dir).string();
        return false;
    }

    nlohmann::json root;
    root["format"] = map.format;
    root["id"] = map.id;
    root["name"] = {{"en", map.name.en}, {"zh", map.name.zh}};
    root["size"] = {map.size.x, map.size.y};
    root["theme"] = {
        {"bgColor", {map.theme.bgColor.r, map.theme.bgColor.g, map.theme.bgColor.b,
                     map.theme.bgColor.a}},
        {"wallColor", {map.theme.wallColor.r, map.theme.wallColor.g, map.theme.wallColor.b,
                       map.theme.wallColor.a}},
        {"wallThickness", map.theme.wallThickness},
    };

    nlohmann::json spawns = nlohmann::json::array();
    for (const SpawnDef& spawn : map.spawns) {
        nlohmann::json entry;
        entry["pos"] = {spawn.pos.x, spawn.pos.y};
        entry["dir"] = {spawn.dir.x, spawn.dir.y};
        spawns.push_back(entry);
    }
    root["spawns"] = spawns;

    nlohmann::json obstacles = nlohmann::json::array();
    for (const ObstacleDef& obstacle : map.obstacles) {
        nlohmann::json entry;
        entry["shape"] = obstacle.shape;
        entry["pos"] = {obstacle.pos.x, obstacle.pos.y};
        if (obstacle.shape == "circle") {
            entry["radius"] = obstacle.radius;
        } else {
            entry["size"] = {obstacle.size.x, obstacle.size.y};
        }
        entry["restitution"] = obstacle.restitution;
        obstacles.push_back(entry);
    }
    root["obstacles"] = obstacles;

    root["physics"] = {
        {"wallRestitution", map.physics.wallRestitution},
        {"bounceJitterDeg", map.physics.bounceJitterDeg},
        {"maxSpeed", map.physics.maxSpeed},
        {"damageScale", map.physics.damageScale},
        {"refSpeed", map.physics.refSpeed},
    };
    root["shrink"] = {
        {"firstAt", map.shrink.firstAt},
        {"interval", map.shrink.interval},
        {"step", map.shrink.step},
        {"minInset", map.shrink.minInset},
        {"warnTime", map.shrink.warnTime},
        {"animTime", map.shrink.animTime},
        {"damagePerSec", map.shrink.damagePerSec},
        {"lullTrigger", map.shrink.lullTrigger},
    };
    root["seed"] = map.seed;

    // 随机事件（hazards）是手写内容，编辑器不认识：保存时把原文件里的这个字段原样搬回来，
    // 否则在编辑器里改一次图就把随机事件弄丢了。新图没有旧文件，自然也没有 hazards。
    // 出生点候选池同理：编辑器只画前两个点，第 3 个之后的候选点和 spawnMinDistanceRatio
    // 原样搬回来，不然手写过池的图在编辑器里存一次就只剩 2 点（随机出生静默消失）。
    {
        const fs::path existing = dir / "map.json";
        std::ifstream in(existing, std::ios::binary);
        if (in) {
            nlohmann::json old;
            try {
                in >> old;
            } catch (const std::exception&) {
                // 旧文件坏了就当没有，不阻止保存
            }
            if (old.is_object()) {
                if (old.contains("hazards")) {
                    root["hazards"] = old["hazards"];
                }
                if (old.contains("spawns") && old["spawns"].is_array() &&
                    old["spawns"].size() > 2) {
                    for (std::size_t i = 2; i < old["spawns"].size(); ++i) {
                        root["spawns"].push_back(old["spawns"][i]);
                    }
                }
                if (old.contains("spawnMinDistanceRatio")) {
                    root["spawnMinDistanceRatio"] = old["spawnMinDistanceRatio"];
                }
            }
        }
    }

    const fs::path file = dir / "map.json";
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "open for write failed: " + file.string();
        return false;
    }
    out << root.dump(2) << "\n";
    if (!out) {
        error = "write failed: " + file.string();
        return false;
    }
    return true;
}

} // namespace

bool saveDraft(const std::string& contentRoot, MapDraft& draft, std::string& error) {
    const fs::path contentMaps = fs::path(contentRoot) / "maps";
    const fs::path userMaps(userMapsRoot());

    if (draft.id.empty()) {
        draft.id = nextCustomId({contentMaps, userMaps});
    }

    const DraftIssue issue = validateDraft(draft);
    if (issue != DraftIssue::None) {
        error = "draft rejected: issue " + std::to_string(static_cast<int>(issue));
        return false;
    }

    const MapDef map = buildMap(draft);

    // 先写 content/maps（和内置图同一套路径，validate_content.ps1 也能查）。
    std::string contentError;
    if (writeMapTo(contentMaps / map.id, map, contentError)) {
        draft.savedTo = (contentMaps / map.id).string();
        error.clear();
        return true;
    }

    // content 不可写（只读安装目录 / 沙箱低完整性 / 权限不足）就退到用户目录：
    // 加载器两处都扫，玩家照样能在地图列表里看到自己的图。
    std::string userError;
    if (writeMapTo(userMaps / map.id, map, userError)) {
        draft.savedTo = (userMaps / map.id).string();
        error = "content not writable (" + contentError + "); saved to user profile instead";
        return true;
    }

    error = "content: " + contentError + " / user: " + userError;
    return false;
}

bool deleteCustomMap(const std::string& contentRoot, const std::string& id, std::string& error) {
    if (!isCustomMapId(id)) {
        error = "refusing to delete a built-in map: " + id;
        return false;
    }
    const fs::path candidates[2] = {fs::path(contentRoot) / "maps" / id,
                                    fs::path(userMapsRoot()) / id};
    std::string lastError;
    for (const fs::path& dir : candidates) {
        std::error_code ec;
        if (!fs::is_directory(dir, ec)) {
            continue;
        }
        ec.clear();
        fs::remove_all(dir, ec);
        if (ec) {
            lastError = "remove_all failed: " + ec.message() + " dir=" + dir.string();
            continue;
        }
        return true;
    }
    error = lastError.empty() ? ("map not found: " + id) : lastError;
    return false;
}

} // namespace orbduel
