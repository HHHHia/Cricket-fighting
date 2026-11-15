// 一次性探针（源码进仓库，exe 不进）：验证地图写盘 / 校验 / 读回 / 删除。
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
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

    // 跑之前就存在的地图目录。最后只删探针自己创建的那几张 ——
    // 否则在真实 content 上跑一次就把玩家的 custom-1/2 删了。
    std::set<std::string> preExisting;
    if (fs::exists(mapsDir)) {
        for (const fs::directory_entry& entry : fs::directory_iterator(mapsDir)) {
            if (entry.is_directory()) {
                preExisting.insert(entry.path().filename().string());
            }
        }
    }
    std::set<std::string> created;

    MapDraft draft = makeDraft();
    std::string error;
    const bool saved = saveDraft(root, draft, error);
    if (!saved) {
        std::printf("error: %s\n", error.c_str());
    }
    check(saved, "save new map");
    check(isCustomMapId(draft.id), "auto id is custom-N");
    if (!preExisting.count(draft.id)) {
        created.insert(draft.id);
    }
    check(fs::exists(mapsDir / draft.id / "map.json"), "map.json written");

    ContentLoader loader(root);
    check(loader.loadAll(), "content reloads with the new map");
    const MapDef* map = loader.pack().findMap(draft.id);
    check(map != nullptr, "loader finds the custom map");
    if (map != nullptr) {
        check(map->obstacles.size() == 2, "obstacles parsed back");
        check(map->size.x == 1280.0f && map->size.y == 720.0f, "size roundtrip");
        check(map->theme.wallColor.g == paletteAt(2).wall.g, "palette roundtrip");
        check(map->shrink.firstAt == shrinkFor(map->size, 0).firstAt, "shrink roundtrip");

        MapDraft again = draftFromMap(*map);
        check(again.palette == 2, "palette detected from file");
        check(again.shrinkPreset == 0, "shrink preset detected from file");
    }

    // 出生点不再写进地图（2026-11-16 起由引擎开局随机生成）：
    // 存出来的 JSON 里不该有 spawns，手写进去的旧 spawns 也要在保存时被丢掉。
    {
        const fs::path file = mapsDir / draft.id / "map.json";
        nlohmann::json doc;
        {
            std::ifstream in(file, std::ios::binary);
            in >> doc;
        }
        check(!doc.contains("spawns"), "custom map has no spawns field");
        doc["spawns"] = nlohmann::json::array({{{"pos", {220.0f, 120.0f}},
                                                {"dir", {0.87f, 0.5f}}}});
        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << doc.dump(2) << "\n";
        }
        MapDraft legacy = draft;
        check(saveDraft(root, legacy, error), "resave a map that still had spawns");
        ContentLoader legacyLoader(root);
        check(legacyLoader.loadAll(), "content reloads after dropping spawns");
        nlohmann::json reread;
        {
            std::ifstream in(file, std::ios::binary);
            in >> reread;
        }
        check(!reread.contains("spawns"), "stale spawns dropped on save");
    }

    MapDraft bad = draft;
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
    big.obstacles[0].pos = Vec2{960.0f, 210.0f};
    big.obstacles[1].pos = Vec2{960.0f, 870.0f};
    check(saveDraft(root, big, error), "save big map");
    check(isCustomMapId(big.id) && big.id != draft.id, "second map gets its own id");
    if (!preExisting.count(big.id)) {
        created.insert(big.id);
    }
    check(shrinkFor(big.size, 1).firstAt > shrinkFor(mapSizeForTier(0), 1).firstAt,
          "big arena shrinks later");

    // 再存一次同一张图：id 不重复分配，内容覆盖
    MapDraft resave = big;
    check(saveDraft(root, resave, error), "resave same map");
    check(resave.id == big.id, "resave keeps id");

    check(!deleteCustomMap(root, "duel-basic", error), "refuses to delete builtin map");
    if (!keep) {
        for (const std::string& id : created) {
            const std::string label = "delete " + id;
            check(deleteCustomMap(root, id, error), label.c_str());
        }
        for (const std::string& id : created) {
            check(!fs::exists(mapsDir / id), "created map dir gone");
        }
    }
    check(fs::exists(mapsDir / "duel-basic" / "map.json"), "builtin map untouched");

    std::printf("\n%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
