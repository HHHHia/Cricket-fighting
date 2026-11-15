// 一次性探针（源码进仓库，exe 不进）：验证地图写盘 / 校验 / 读回 / 删除。
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "orbduel/content/ContentLoader.hpp"
#include "orbduel/content/MapWriter.hpp"

using namespace orbduel;
namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(bool ok, const char* label) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", label);
    if (!ok) {
        ++failures;
    }
}

MapDraft makeDraft() {
    MapDraft draft;
    draft.size = mapSizeForTier(1);
    draft.palette = 2;
    draft.shrinkPreset = 0;
    draft.spawns[0].pos = Vec2{217.0f, 360.0f};
    draft.spawns[0].dir = Vec2{1.0f, 0.0f};
    draft.spawns[1].pos = Vec2{1063.0f, 360.0f};
    draft.spawns[1].dir = Vec2{-1.0f, 0.0f};

    ObstacleDef bar;
    bar.shape = "rect";
    bar.pos = Vec2{640.0f, 140.0f};
    bar.size = barSizeForTier(1, false);
    bar.restitution = 1.0f;
    draft.obstacles.push_back(bar);

    ObstacleDef ball;
    ball.shape = "circle";
    ball.pos = Vec2{640.0f, 580.0f};
    ball.radius = circleRadiusForTier(1);
    draft.obstacles.push_back(ball);
    return draft;
}

} // namespace

int main(int argc, char** argv) {
    const std::string root = argc > 1 ? argv[1] : "content";
    const bool keep = argc > 2 && std::string(argv[2]) == "keep";
    const fs::path mapsDir = fs::path(root) / "maps";

    MapDraft draft = makeDraft();
    std::string error;
    const bool saved = saveDraft(root, draft, error);
    if (!saved) {
        std::printf("error: %s\n", error.c_str());
    }
    check(saved, "save new map");
    check(draft.id == "custom-1", "auto id is custom-1");
    check(fs::exists(mapsDir / draft.id / "map.json"), "map.json written");

    ContentLoader loader(root);
    check(loader.loadAll(), "content reloads with the new map");
    const MapDef* map = loader.pack().findMap(draft.id);
    check(map != nullptr, "loader finds the custom map");
    if (map != nullptr) {
        check(map->obstacles.size() == 2, "obstacles parsed back");
        check(map->spawns.size() == 2, "spawns parsed back");
        check(map->size.x == 1280.0f && map->size.y == 720.0f, "size roundtrip");
        check(map->theme.wallColor.g == paletteAt(2).wall.g, "palette roundtrip");
        check(map->shrink.firstAt == shrinkFor(map->size, 0).firstAt, "shrink roundtrip");

        MapDraft again = draftFromMap(*map);
        check(again.palette == 2, "palette detected from file");
        check(again.shrinkPreset == 0, "shrink preset detected from file");
    }

    // 出生点候选池：手写在 map.json 里的第 3 个之后的点，编辑器存一次不能丢。
    // 做法和 hazards 一样：写盘时把旧文件里的多余候选点原样搬回来。
    {
        const fs::path file = mapsDir / draft.id / "map.json";
        nlohmann::json doc;
        {
            std::ifstream in(file, std::ios::binary);
            in >> doc;
        }
        check(doc.contains("spawns") && doc["spawns"].is_array(),
              "custom map has a spawns array");
        if (doc.contains("spawns") && doc["spawns"].is_array()) {
            doc["spawns"].push_back({{"pos", {220.0f, 120.0f}}, {"dir", {0.87f, 0.5f}}});
            doc["spawns"].push_back({{"pos", {1060.0f, 600.0f}}, {"dir", {-0.87f, -0.5f}}});
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << doc.dump(2) << "\n";
        }
        MapDraft pooled = draft;
        check(saveDraft(root, pooled, error), "resave map that had a spawn pool");
        ContentLoader pooledLoader(root);
        check(pooledLoader.loadAll(), "content reloads with the spawn pool");
        const MapDef* pooledMap = pooledLoader.pack().findMap(pooled.id);
        check(pooledMap != nullptr && pooledMap->spawns.size() == 4,
              "extra spawn candidates survive editor save");
    }

    MapDraft bad = draft;
    bad.spawns[0].pos = Vec2{640.0f, 140.0f};
    check(validateDraft(bad) == DraftIssue::SpawnBlocked, "spawn inside obstacle rejected");

    bad = draft;
    bad.spawns[0].pos = Vec2{10.0f, 10.0f};
    check(validateDraft(bad) == DraftIssue::SpawnOutOfBounds, "spawn too close to wall rejected");

    bad = draft;
    for (int i = 0; i < 13; ++i) {
        bad.obstacles.push_back(draft.obstacles[0]);
    }
    check(validateDraft(bad) == DraftIssue::TooManyObstacles, "13 obstacles rejected");

    bad = draft;
    bad.id = "duel-basic";
    check(validateDraft(bad) == DraftIssue::IdNotCustom, "builtin id rejected");

    // 大图 + 慢节奏：同一个节奏档在 1920 上应该比 960 更慢
    MapDraft big = makeDraft();
    big.id.clear();
    big.size = mapSizeForTier(2);
    big.spawns[0].pos = Vec2{330.0f, 540.0f};
    big.spawns[1].pos = Vec2{1590.0f, 540.0f};
    big.obstacles[0].pos = Vec2{960.0f, 210.0f};
    big.obstacles[1].pos = Vec2{960.0f, 870.0f};
    check(saveDraft(root, big, error), "save big map");
    check(big.id == "custom-2", "second id is custom-2");
    check(shrinkFor(big.size, 1).firstAt > shrinkFor(mapSizeForTier(0), 1).firstAt,
          "big arena shrinks later");

    // 再存一次同一张图：id 不重复分配，内容覆盖
    MapDraft resave = big;
    check(saveDraft(root, resave, error), "resave same map");
    check(resave.id == "custom-2", "resave keeps id");

    check(!deleteCustomMap(root, "duel-basic", error), "refuses to delete builtin map");
    if (!keep) {
        check(deleteCustomMap(root, "custom-1", error), "delete custom-1");
        check(deleteCustomMap(root, "custom-2", error), "delete custom-2");
        check(!fs::exists(mapsDir / "custom-1"), "custom-1 dir gone");
        check(!fs::exists(mapsDir / "custom-2"), "custom-2 dir gone");
    }
    check(fs::exists(mapsDir / "duel-basic" / "map.json"), "builtin map untouched");

    std::printf("\n%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
