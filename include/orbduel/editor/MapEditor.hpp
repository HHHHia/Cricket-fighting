#pragma once

// 地图编辑器页（editor 层）。玩家在地图页点「新建地图 / 编辑」进来，往场地里放圆形和长条形障碍物，
// 拖出生点与初始朝向，选场地尺寸 / 配色 / 缩圈节奏，保存成 content/maps/custom-*/map.json。
//
// 不变量：
//   1. 只改内存里的 MapDraft；落盘只发生在点「保存」时（走 MapWriter）。
//   2. 内置地图永远只读：openExisting 收到非 custom- 的 id 时当成新建，不覆盖原图。
//   3. 不推进时钟与物理：编辑器帧不算对局时间。
//   4. 页面切换由 Game 决定，编辑器只把 finish() 置成 Saved / Canceled / Deleted。
//   5. 障碍物中心与出生点任何时候都吸附在格线交点上（除非被 clampObstacle / clampSpawn
//      夹回场地内）——放置、拖动、改尺寸都走同一条 snapToGrid。

#include <string>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/content/MapWriter.hpp"
#include "orbduel/core/Types.hpp"
#include "orbduel/render/Renderer.hpp"

namespace orbduel {

class MapEditor {
public:
    enum class Tool { Select = 0, Circle = 1, BarH = 2, BarV = 3 };
    enum class Finish { None, Saved, Canceled, Deleted };

    // 新图：1280x720、赛博配色、中速缩圈，两个出生点在左右 1/6 处对着。
    void openNew(const ContentPack& pack, const std::string& contentRoot);
    // 重新编辑已有的自建图；内置图会退回 openNew。
    void openExisting(const MapDef& map, const std::string& contentRoot);

    // ESC：确认框开着就只关确认框，否则等于取消本次编辑。
    void requestBack();

    // 处理一帧输入；必须在 renderer.pumpEvents() 之后、draw() 之前调用。
    void update(Renderer& renderer, bool chinese);
    // 画一帧；调用方负责 beginFrame() / endFrame()。
    void draw(Renderer& renderer, bool chinese) const;

    Finish finish() const;
    const std::string& savedId() const;   // 保存成功后的地图 id，Game 用它在地图页选中新图
    Rgba background() const;

private:
    // 背景网格：横向固定 16 列，纵向行数让格子尽量是正方形。
    // 三条预设尺寸都是 16:9，所以实际恒为 16×9（1280×720 时 80px 方格）。
    // 格线均匀铺满整张场地，最后一条线与场地边界重合，不存在半截格子。
    static constexpr int kGridColumns = 16;
    int gridRows() const;
    float gridStepX() const;
    float gridStepY() const;
    // 把中心点吸附到最近的格线交点（放置 / 拖动 / 改尺寸都用它）。
    Vec2 snapToGrid(Vec2 world) const;

    // 所有可点区域。每帧按当前窗口重算，update / draw 用同一份结果。
    struct Layout {
        Rect tools[4];
        Rect tiers[3];
        Rect palettes[4];
        Rect shrinks[3];
        Rect arenas[3];
        Rect save;
        Rect cancel;
        Rect remove;
        Rect dialog;
        Rect yes;
        Rect no;
        Rect canvas;   // 可画区域
        Rect field;    // 地图实际占的矩形（等比居中）
        float scale = 1.0f;
    };

    Layout layoutFor(float width, float height) const;
    Vec2 toWorld(const Layout& layout, Vec2 screen) const;
    Vec2 toScreen(const Layout& layout, Vec2 world) const;

    void onCanvasPress(const Layout& layout, Vec2 screen);
    void onDrag(const Layout& layout, Vec2 screen);
    int hitObstacle(const Layout& layout, Vec2 screen) const;
    void placeObstacle(Vec2 world);
    void applyTierToSelection(int tier);
    void applyArenaTier(int tier);
    void trySave();
    void doDelete();

    Rect clampObstacle(const ObstacleDef& obstacle) const;
    Vec2 clampSpawn(Vec2 pos) const;

    std::string contentRoot_;
    MapDraft draft_;
    Tool tool_ = Tool::Select;
    int obstacleTier_ = 1;      // 0 小 / 1 中 / 2 大
    int selectedObstacle_ = -1;
    int selectedSpawn_ = -1;
    bool dragging_ = false;
    bool draggingDir_ = false;
    bool confirmDelete_ = false;
    bool existing_ = false;
    Finish finish_ = Finish::None;
    std::string savedId_;
    DraftIssue issue_ = DraftIssue::None;
    std::string ioError_;
};

} // namespace orbduel
