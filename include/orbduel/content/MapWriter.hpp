#pragma once

// 地图写盘（内容层，不依赖 SDL）：把编辑器里的草稿 MapDraft 变成 content/maps/<id>/map.json，
// 以及删除玩家自建的地图目录。
//
// 职责边界：
//   - 只有 id 以 "custom-" 开头的地图能被写 / 删；内置地图永远只读（见 isCustomMapId）。
//   - 写出来的 JSON 只包含 format 1 的字段，格式与 ContentLoader 读的完全一致，
//     所以新图不需要改加载器、也不需要改 validate_content.ps1。
//   - 尺寸 / 配色 / 缩圈都是预设表里的常量：同一张图读回来再存，字节级稳定。
//
// 不变量：
//   1. 写盘前一定先过 validateDraft()，不合格的草稿不会落盘。
//   2. 任何一步失败都只返回 false + 错误原因，不抛异常。
//   3. 不写 text / 不拼 UI 文案：校验失败返回枚举，由 game 层翻成中英文。

#include <string>
#include <vector>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/core/Types.hpp"

namespace orbduel {

// 玩家自建地图的 id 前缀：content/maps/custom-1、custom-2……
inline constexpr const char* kCustomMapPrefix = "custom-";

bool isCustomMapId(const std::string& id);

// 尺寸档位：0 小 / 1 中 / 2 大，都保持 16:9（逻辑分辨率 = 地图尺寸，非 16:9 会多出黑边）。
inline constexpr int kMapSizeTierCount = 3;
Vec2 mapSizeForTier(int tier);
int sizeTierOf(Vec2 size);   // 不在档位上时返回最接近的那一档

// 配色预设：背景 + 墙色，墙厚固定 6。
struct PaletteDef {
    const char* key;   // 稳定的英文 key（日志 / 调试用）
    Rgba bg;
    Rgba wall;
};
inline constexpr int kPaletteCount = 4;
const PaletteDef& paletteAt(int index);

// 缩圈节奏预设：0 快 / 1 中 / 2 慢。实际参数按地图尺寸查表（小图偏快、大图偏慢）。
inline constexpr int kShrinkPresetCount = 3;
ShrinkDef shrinkFor(Vec2 size, int preset);

// 障碍物尺寸档位（0 小 / 1 中 / 2 大）。长条的 size.x 永远是长边，竖条由编辑器交换 x/y。
inline constexpr int kObstacleTierCount = 3;
float circleRadiusForTier(int tier);
Vec2 barSizeForTier(int tier, bool vertical);

// 编辑器的全部可变状态。保存时由 buildMap() 补全 theme / shrink / physics。
struct MapDraft {
    std::string id;                 // 空 = 新图；保存时分配 custom-N
    Vec2 size{1280.0f, 720.0f};
    int palette = 0;
    int shrinkPreset = 1;
    std::vector<ObstacleDef> obstacles;
    SpawnDef spawns[2];
    // 保存成功后填：真的写到哪个目录（content/maps 或用户目录）。只用于日志 / 提示。
    std::string savedTo;
};

// 从已存在的地图反推出草稿（配色 / 缩圈 / 尺寸都尽量还原；认不出来就用默认值）。
MapDraft draftFromMap(const MapDef& map);

// 校验失败的原因。None = 可以保存。
enum class DraftIssue {
    None,
    IdNotCustom,        // id 不是 custom- 开头（不允许覆盖内置图）
    TooManyObstacles,   // 超过 schema 的 12 个上限
    ObstacleOutOfBounds,
    SpawnOutOfBounds,
    SpawnBlocked,       // 出生点落在障碍物里（物理开局会把球挤出来，直接拦掉）
};

DraftIssue validateDraft(const MapDraft& draft);

// 草稿 → MapDef（补全 theme / shrink / physics）。不校验。
MapDef buildMap(const MapDraft& draft);

// 用户目录里的地图根：%LOCALAPPDATA%/OrbDuel/maps。
// 只有当 content 写不进去（安装目录只读、沙箱低完整性等）时才会退到这里；
// 加载器两处都扫，所以玩家不用关心图到底落在哪。
std::string userMapsRoot();

// 写 <contentRoot>/maps/<id>/map.json。draft.id 为空时自动分配 custom-N 并写回 draft.id。
// content 写不进去时自动退到 userMapsRoot()，成功后在 draft.savedTo 里记下实际位置。
// 成功返回 true；失败时 error 里是英文原因（含系统错误码）。
bool saveDraft(const std::string& contentRoot, MapDraft& draft, std::string& error);

// 删除自建地图：先找 <contentRoot>/maps/<id>，没有再找 userMapsRoot()/<id>。
// 只接受 custom- 前缀的 id。
bool deleteCustomMap(const std::string& contentRoot, const std::string& id, std::string& error);

} // namespace orbduel
