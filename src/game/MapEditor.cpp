#include "orbduel/game/MapEditor.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "orbduel/core/Log.hpp"
#include "GlassCard.hpp"
#include "UiText.hpp"

namespace orbduel {

namespace {

constexpr Rgba kBackground{10, 11, 16, 255};
constexpr Rgba kPanel{22, 25, 36, 235};
constexpr Rgba kPanelEdge{70, 85, 130, 255};
constexpr Rgba kText{235, 240, 255, 255};
constexpr Rgba kDim{150, 160, 190, 255};
constexpr Rgba kAccent{255, 130, 60, 255};
constexpr Rgba kButtonIdle{34, 39, 56, 255};
constexpr Rgba kButtonHot{56, 66, 96, 255};
constexpr Rgba kActive{70, 52, 30, 255};
constexpr Rgba kObstacleFill{74, 82, 112, 255};
constexpr Rgba kWarn{255, 170, 90, 255};
constexpr Rgba kDangerHot{158, 46, 52, 255};
constexpr Rgba kConfirmMask{6, 7, 12, 200};
constexpr Rgba kGrid{255, 255, 255, 22};
constexpr Rgba kGridDot{255, 255, 255, 80};
constexpr Rgba kSnapHint{255, 190, 120, 150};

// 出生点箭头的屏幕长度与手柄半径（屏幕像素，不随地图缩放变化，否则小图上点不中）。
constexpr float kArrowLength = 34.0f;
constexpr float kSpawnHitRadius = 14.0f;
constexpr float kHandleHitRadius = 12.0f;
constexpr float kDirSnapDegrees = 15.0f;

bool inside(Rect rect, Vec2 point) {
    return point.x >= rect.x && point.x <= rect.right() && point.y >= rect.y &&
           point.y <= rect.bottom();
}

void drawCenteredText(Renderer& renderer, Rect box, const std::string& text, int size, Rgba color) {
    const int width = renderer.measureText(text, size);
    renderer.drawText(text,
                      Vec2{box.center().x - static_cast<float>(width) * 0.5f,
                           box.center().y - static_cast<float>(size) * 0.5f},
                      size, color);
}

// 超宽就从头往后截（错误信息是 ASCII，截断不会切坏中文）
std::string elideText(Renderer& renderer, const std::string& text, int size, float maxWidth) {
    if (static_cast<float>(renderer.measureText(text, size)) <= maxWidth) {
        return text;
    }
    std::string cut = text;
    while (!cut.empty() && static_cast<float>(renderer.measureText(cut, size)) > maxWidth) {
        cut.pop_back();
    }
    return cut;
}

int labelSize(bool cjk) { return cjk ? 14 : 8; }

// 小胶囊按钮：选中时橘色描边 + 暖色底。
void drawPill(Renderer& renderer, Rect box, const std::string& label, bool active, bool hot,
              bool cjk) {
    Rgba fill = kButtonIdle;
    if (active) {
        fill = kActive;
    } else if (hot) {
        fill = kButtonHot;
    }
    glass::Style style;
    style.radius = std::min(9.0f, box.h * 0.5f);
    style.glossAlpha = active ? 46 : (hot ? 42 : 20);
    style.glossHeight = 9.0f;
    style.edgeThickness = active ? 2.0f : 1.0f;
    style.edge = active ? glass::tint(kAccent, 190) : Rgba{255, 255, 255, 46};
    style.topEdge = Rgba{255, 255, 255, 96};
    style.shadowOn = false;   // 工具栏一排挨得近，阴影会糊到下一个按钮上
    glass::drawCard(renderer, box, glass::tint(glass::lift(fill, active ? 1.3f : 1.35f), 200),
                    style);
    drawCenteredText(renderer, box, label, labelSize(cjk), active ? kText : kDim);
}

// 底部的主按钮（保存 / 取消 / 删除），字号和主菜单按钮一致。
void drawActionButton(Renderer& renderer, Rect box, const std::string& label, bool hot,
                      bool danger) {
    Rgba fill = kButtonIdle;
    if (danger && hot) {
        fill = kDangerHot;
    } else if (hot) {
        fill = kButtonHot;
    }
    glass::Style style;
    style.radius = std::min(12.0f, box.h * 0.5f);
    style.glossAlpha = hot ? 56 : 34;
    style.glossHeight = 12.0f;
    style.edge = (danger && hot) ? Rgba{255, 150, 150, 130} : Rgba{255, 255, 255, 52};
    style.topEdge = Rgba{255, 255, 255, 110};
    glass::drawCard(renderer, box, glass::tint(glass::lift(fill, 1.5f), hot ? 210 : 196), style);
    drawCenteredText(renderer, box, label, 16, kText);
}

std::string obstacleCountText(int count, bool cjk) {
    return std::string(ui(UiKey::ObstacleCount, cjk)) + "  " + std::to_string(count) + " / 12";
}

} // namespace

void MapEditor::openNew(const ContentPack& pack, const std::string& contentRoot) {
    (void)pack;
    contentRoot_ = contentRoot;

    draft_ = MapDraft{};
    draft_.id.clear();
    draft_.size = mapSizeForTier(1);
    draft_.palette = 0;
    draft_.shrinkPreset = 1;
    draft_.obstacles.clear();
    // 出生点落在格线交点上（横向 3/16 与 13/16，纵向共用一个格线，两球水平对称）
    draft_.spawns[0].pos = Vec2{gridStepX() * 3.0f, gridStepY() * 4.0f};
    draft_.spawns[0].dir = Vec2{1.0f, 0.0f};
    draft_.spawns[1].pos = Vec2{gridStepX() * 13.0f, gridStepY() * 4.0f};
    draft_.spawns[1].dir = Vec2{-1.0f, 0.0f};

    tool_ = Tool::Select;
    obstacleTier_ = 1;
    selectedObstacle_ = -1;
    selectedSpawn_ = -1;
    dragging_ = false;
    draggingDir_ = false;
    confirmDelete_ = false;
    existing_ = false;
    finish_ = Finish::None;
    savedId_.clear();
    issue_ = DraftIssue::None;
    ioError_.clear();
}

void MapEditor::openExisting(const MapDef& map, const std::string& contentRoot) {
    // 内置图不给改：不是 custom- 前缀就当成新建一张，避免玩家把 duel-basic 写坏。
    if (!isCustomMapId(map.id)) {
        openNew(ContentPack{}, contentRoot);
        return;
    }
    openNew(ContentPack{}, contentRoot);

    draft_ = draftFromMap(map);
    existing_ = true;
    if (static_cast<int>(draft_.obstacles.size()) > 12) {
        draft_.obstacles.resize(12);
    }
}

void MapEditor::requestBack() {
    if (confirmDelete_) {
        confirmDelete_ = false;
        return;
    }
    finish_ = Finish::Canceled;
}

void MapEditor::update(Renderer& renderer, bool) {
    if (finish_ != Finish::None) {
        return;
    }

    const float width = static_cast<float>(renderer.width());
    const float height = static_cast<float>(renderer.height());
    const Layout layout = layoutFor(width, height);
    const Vec2 mouse = renderer.mousePosition();
    const bool clicked = renderer.wasMousePressed(SDL_BUTTON_LEFT);

    if (confirmDelete_) {
        if (!clicked) {
            return;
        }
        if (inside(layout.yes, mouse)) {
            doDelete();
        } else if (inside(layout.no, mouse) || !inside(layout.dialog, mouse)) {
            confirmDelete_ = false;
        }
        return;
    }

    if (clicked) {
        if (inside(layout.save, mouse)) {
            trySave();
            return;
        }
        if (inside(layout.cancel, mouse)) {
            finish_ = Finish::Canceled;
            return;
        }
        if (inside(layout.remove, mouse)) {
            if (existing_) {
                confirmDelete_ = true;
            }
            return;
        }
        for (int i = 0; i < 4; ++i) {
            if (inside(layout.tools[i], mouse)) {
                tool_ = static_cast<Tool>(i);
                return;
            }
        }
        for (int i = 0; i < kObstacleTierCount; ++i) {
            if (inside(layout.tiers[i], mouse)) {
                obstacleTier_ = i;
                applyTierToSelection(i);
                return;
            }
        }
        for (int i = 0; i < kPaletteCount; ++i) {
            if (inside(layout.palettes[i], mouse)) {
                draft_.palette = i;
                return;
            }
        }
        for (int i = 0; i < kShrinkPresetCount; ++i) {
            if (inside(layout.shrinks[i], mouse)) {
                draft_.shrinkPreset = i;
                return;
            }
        }
        for (int i = 0; i < kMapSizeTierCount; ++i) {
            if (inside(layout.arenas[i], mouse)) {
                applyArenaTier(i);
                return;
            }
        }
        if (inside(layout.field, mouse)) {
            onCanvasPress(layout, mouse);
            return;
        }
        // 点空白关掉选中，接着点画布不会误拖
        selectedObstacle_ = -1;
        selectedSpawn_ = -1;
        dragging_ = false;
        draggingDir_ = false;
        return;
    }

    if (renderer.wasMousePressed(SDL_BUTTON_RIGHT) && inside(layout.field, mouse)) {
        const int hit = hitObstacle(layout, mouse);
        if (hit >= 0) {
            draft_.obstacles.erase(draft_.obstacles.begin() + hit);
            selectedObstacle_ = -1;
            issue_ = DraftIssue::None;
        }
        return;
    }

    if (dragging_ && renderer.isMouseDown(SDL_BUTTON_LEFT)) {
        onDrag(layout, mouse);
    }
    if (renderer.wasMouseReleased(SDL_BUTTON_LEFT)) {
        dragging_ = false;
        draggingDir_ = false;
    }
}

void MapEditor::onCanvasPress(const Layout& layout, Vec2 screen) {
    // 1) 箭头手柄（比出生点本体更靠外，先判定）
    for (int i = 0; i < 2; ++i) {
        const Vec2 handle = toScreen(layout, draft_.spawns[i].pos) +
                            normalized(draft_.spawns[i].dir) * kArrowLength;
        if (lengthSq(screen - handle) <= kHandleHitRadius * kHandleHitRadius) {
            selectedSpawn_ = i;
            selectedObstacle_ = -1;
            dragging_ = true;
            draggingDir_ = true;
            return;
        }
    }

    // 2) 出生点本体
    for (int i = 0; i < 2; ++i) {
        if (lengthSq(screen - toScreen(layout, draft_.spawns[i].pos)) <=
            kSpawnHitRadius * kSpawnHitRadius) {
            selectedSpawn_ = i;
            selectedObstacle_ = -1;
            dragging_ = true;
            draggingDir_ = false;
            return;
        }
    }

    // 3) 已放置的障碍物（后放的画在上面，所以倒序命中）
    const int hit = hitObstacle(layout, screen);
    if (hit >= 0) {
        selectedObstacle_ = hit;
        selectedSpawn_ = -1;
        dragging_ = true;
        draggingDir_ = false;
        return;
    }

    // 4) 空白处：拿着工具就放一个，否则只是取消选中
    if (tool_ != Tool::Select) {
        placeObstacle(toWorld(layout, screen));
        return;
    }
    selectedObstacle_ = -1;
    selectedSpawn_ = -1;
}

void MapEditor::onDrag(const Layout& layout, Vec2 screen) {
    if (draggingDir_ && selectedSpawn_ >= 0) {
        const Vec2 world = toWorld(layout, screen);
        const Vec2 delta = world - draft_.spawns[selectedSpawn_].pos;
        if (lengthSq(delta) < 4.0f) {
            return;
        }
        const float snap = kDirSnapDegrees * kPi / 180.0f;
        const float angle = std::round(angleOf(delta) / snap) * snap;
        draft_.spawns[selectedSpawn_].dir = fromAngle(angle);
        return;
    }
    if (selectedSpawn_ >= 0) {
        draft_.spawns[selectedSpawn_].pos = clampSpawn(snapToGrid(toWorld(layout, screen)));
        return;
    }
    if (selectedObstacle_ >= 0 && selectedObstacle_ < static_cast<int>(draft_.obstacles.size())) {
        ObstacleDef& obstacle = draft_.obstacles[static_cast<std::size_t>(selectedObstacle_)];
        // 先按鼠标位置试放一个，再让 clampObstacle 把它夹回场地内（直接改 pos 再 clamp 会用旧位置）
        ObstacleDef probe = obstacle;
        probe.pos = snapToGrid(toWorld(layout, screen));
        obstacle.pos = clampObstacle(probe).center();
        return;
    }
}

int MapEditor::hitObstacle(const Layout& layout, Vec2 screen) const {
    for (int i = static_cast<int>(draft_.obstacles.size()) - 1; i >= 0; --i) {
        const ObstacleDef& obstacle = draft_.obstacles[static_cast<std::size_t>(i)];
        const Vec2 center = toScreen(layout, obstacle.pos);
        if (obstacle.shape == "circle") {
            const float radius = obstacle.radius * layout.scale;
            if (lengthSq(screen - center) <= radius * radius) {
                return i;
            }
            continue;
        }
        const float halfW = obstacle.size.x * 0.5f * layout.scale;
        const float halfH = obstacle.size.y * 0.5f * layout.scale;
        if (std::fabs(screen.x - center.x) <= halfW + 2.0f &&
            std::fabs(screen.y - center.y) <= halfH + 2.0f) {
            return i;
        }
    }
    return -1;
}

void MapEditor::placeObstacle(Vec2 world) {
    if (static_cast<int>(draft_.obstacles.size()) >= 12) {
        issue_ = DraftIssue::TooManyObstacles;
        return;
    }

    ObstacleDef obstacle;
    obstacle.restitution = 1.0f;
    if (tool_ == Tool::Circle) {
        obstacle.shape = "circle";
        obstacle.radius = circleRadiusForTier(obstacleTier_);
    } else if (tool_ == Tool::BarH || tool_ == Tool::BarV) {
        obstacle.shape = "rect";
        obstacle.size = barSizeForTier(obstacleTier_, tool_ == Tool::BarV);
    } else {
        return;
    }

    // 中心先吸附到格线交点，再夹回场地内（贴边点也不会有一半露在外面）
    ObstacleDef probe = obstacle;
    probe.pos = snapToGrid(world);
    obstacle.pos = clampObstacle(probe).center();
    draft_.obstacles.push_back(obstacle);
    selectedObstacle_ = static_cast<int>(draft_.obstacles.size()) - 1;
    selectedSpawn_ = -1;
    issue_ = DraftIssue::None;
}

void MapEditor::applyTierToSelection(int tier) {
    if (selectedObstacle_ < 0 || selectedObstacle_ >= static_cast<int>(draft_.obstacles.size())) {
        return;
    }
    ObstacleDef& obstacle = draft_.obstacles[static_cast<std::size_t>(selectedObstacle_)];
    if (obstacle.shape == "circle") {
        obstacle.radius = circleRadiusForTier(tier);
    } else {
        const bool vertical = obstacle.size.x < obstacle.size.y;
        obstacle.size = barSizeForTier(tier, vertical);
    }
    // 尺寸变了以后中心可能不再在格点上，顺手吸回去
    obstacle.pos = snapToGrid(obstacle.pos);
    obstacle.pos = clampObstacle(obstacle).center();
}

void MapEditor::applyArenaTier(int tier) {
    const Vec2 newSize = mapSizeForTier(tier);
    if (std::fabs(newSize.x - draft_.size.x) < 0.5f) {
        return;
    }

    // 换尺寸时等比缩放已有内容，免得改小以后整张图都跑到左边界外。
    const float factor = newSize.x / std::max(1.0f, draft_.size.x);
    for (ObstacleDef& obstacle : draft_.obstacles) {
        obstacle.pos = obstacle.pos * factor;
        if (obstacle.shape == "circle") {
            obstacle.radius = std::max(8.0f, obstacle.radius * factor);
        } else {
            obstacle.size = obstacle.size * factor;
        }
        obstacle.pos = clampObstacle(obstacle).center();
    }
    for (SpawnDef& spawn : draft_.spawns) {
        spawn.pos = clampSpawn(spawn.pos * factor);
    }
    draft_.size = newSize;
    // 新尺寸下格点也变了：等比缩放完再吸一次，保证所有中心仍在格线交点上
    for (ObstacleDef& obstacle : draft_.obstacles) {
        obstacle.pos = snapToGrid(obstacle.pos);
        obstacle.pos = clampObstacle(obstacle).center();
    }
    for (SpawnDef& spawn : draft_.spawns) {
        spawn.pos = clampSpawn(snapToGrid(spawn.pos));
    }
    issue_ = DraftIssue::None;
}

void MapEditor::trySave() {
    MapDraft copy = draft_;
    std::string error;
    if (!saveDraft(contentRoot_, copy, error)) {
        const DraftIssue issue = validateDraft(copy);
        if (issue != DraftIssue::None) {
            issue_ = issue;
            ioError_.clear();
        } else {
            issue_ = DraftIssue::None;
            ioError_ = error;
            log::error("map save failed: " + error);
        }
        return;
    }

    draft_ = copy;
    savedId_ = copy.id;
    issue_ = DraftIssue::None;
    ioError_.clear();
    // content 不可写时会退到用户目录，这里把实际落点写进日志（界面不打扰玩家）
    if (!error.empty()) {
        log::warn(error);
    }
    log::info("map saved: " + savedId_ + " -> " + copy.savedTo);
    finish_ = Finish::Saved;
}

void MapEditor::doDelete() {
    confirmDelete_ = false;
    std::string error;
    if (!deleteCustomMap(contentRoot_, draft_.id, error)) {
        ioError_ = error;
        log::error("map delete failed: " + error);
        return;
    }
    log::info("map deleted: " + draft_.id);
    finish_ = Finish::Deleted;
}

int MapEditor::gridRows() const {
    const float step = draft_.size.x / static_cast<float>(kGridColumns);
    if (step <= 0.5f || draft_.size.y <= 0.5f) {
        return 1;
    }
    const int rows = static_cast<int>(std::lround(draft_.size.y / step));
    return rows < 1 ? 1 : rows;
}

float MapEditor::gridStepX() const {
    return draft_.size.x / static_cast<float>(kGridColumns);
}

float MapEditor::gridStepY() const {
    return draft_.size.y / static_cast<float>(gridRows());
}

Vec2 MapEditor::snapToGrid(Vec2 world) const {
    const float stepX = gridStepX();
    const float stepY = gridStepY();
    return Vec2{std::round(world.x / stepX) * stepX, std::round(world.y / stepY) * stepY};
}

Rect MapEditor::clampObstacle(const ObstacleDef& obstacle) const {
    float halfW = 0.0f;
    float halfH = 0.0f;
    if (obstacle.shape == "circle") {
        halfW = obstacle.radius;
        halfH = obstacle.radius;
    } else {
        halfW = obstacle.size.x * 0.5f;
        halfH = obstacle.size.y * 0.5f;
    }
    // 障碍物比场地还大时退化成居中（正常不会发生：最大长条 400 < 最小场地 960）
    float x = clampf(obstacle.pos.x, halfW, std::max(halfW, draft_.size.x - halfW));
    float y = clampf(obstacle.pos.y, halfH, std::max(halfH, draft_.size.y - halfH));
    return Rect{x - halfW, y - halfH, halfW * 2.0f, halfH * 2.0f};
}

Vec2 MapEditor::clampSpawn(Vec2 pos) const {
    const float margin = 30.0f;
    return Vec2{clampf(pos.x, margin, std::max(margin, draft_.size.x - margin)),
                clampf(pos.y, margin, std::max(margin, draft_.size.y - margin))};
}

MapEditor::Layout MapEditor::layoutFor(float width, float height) const {
    Layout layout;
    const float margin = 20.0f;
    const float sidebarX = margin;
    const float sidebarW = 212.0f;

    const float toolHeight = 30.0f;
    const float toolGap = 6.0f;
    for (int i = 0; i < 4; ++i) {
        layout.tools[i] = Rect{sidebarX, 80.0f + static_cast<float>(i) * (toolHeight + toolGap),
                               sidebarW, toolHeight};
    }

    const float gap = 6.0f;
    const float three = (sidebarW - gap * 2.0f) / 3.0f;
    const float four = (sidebarW - gap * 3.0f) / 4.0f;
    for (int i = 0; i < kPaletteCount; ++i) {
        layout.palettes[i] = Rect{sidebarX + static_cast<float>(i) * (four + gap), 250.0f, four,
                                  30.0f};
    }
    for (int i = 0; i < kObstacleTierCount; ++i) {
        layout.tiers[i] = Rect{sidebarX + static_cast<float>(i) * (three + gap), 312.0f, three,
                               30.0f};
    }
    for (int i = 0; i < kShrinkPresetCount; ++i) {
        layout.shrinks[i] = Rect{sidebarX + static_cast<float>(i) * (three + gap), 374.0f, three,
                                 30.0f};
    }
    for (int i = 0; i < kMapSizeTierCount; ++i) {
        layout.arenas[i] = Rect{sidebarX + static_cast<float>(i) * (three + gap), 436.0f, three,
                                30.0f};
    }

    layout.canvas = Rect{sidebarX + sidebarW + 24.0f, 64.0f,
                         width - (sidebarX + sidebarW + 24.0f) - margin, height - 64.0f - 96.0f};

    const float pad = 10.0f;
    const float scale = std::min((layout.canvas.w - pad * 2.0f) / draft_.size.x,
                                 (layout.canvas.h - pad * 2.0f) / draft_.size.y);
    layout.scale = std::max(0.05f, scale);
    const float fieldW = draft_.size.x * layout.scale;
    const float fieldH = draft_.size.y * layout.scale;
    layout.field = Rect{layout.canvas.center().x - fieldW * 0.5f,
                        layout.canvas.center().y - fieldH * 0.5f, fieldW, fieldH};

    const float buttonY = height - 20.0f - 48.0f;
    layout.remove = Rect{margin, buttonY, 150.0f, 48.0f};
    layout.cancel = Rect{margin + 162.0f, buttonY, 120.0f, 48.0f};
    layout.save = Rect{width - margin - 170.0f, buttonY, 170.0f, 48.0f};

    const float dialogW = 420.0f;
    const float dialogH = 180.0f;
    layout.dialog =
        Rect{width * 0.5f - dialogW * 0.5f, height * 0.5f - dialogH * 0.5f, dialogW, dialogH};
    layout.yes = Rect{layout.dialog.x + 40.0f, layout.dialog.bottom() - 44.0f - 28.0f, 120.0f, 44.0f};
    layout.no = Rect{layout.dialog.right() - 40.0f - 120.0f, layout.yes.y, 120.0f, 44.0f};
    return layout;
}

Vec2 MapEditor::toWorld(const Layout& layout, Vec2 screen) const {
    return Vec2{(screen.x - layout.field.x) / layout.scale,
                (screen.y - layout.field.y) / layout.scale};
}

Vec2 MapEditor::toScreen(const Layout& layout, Vec2 world) const {
    return Vec2{layout.field.x + world.x * layout.scale, layout.field.y + world.y * layout.scale};
}

void MapEditor::draw(Renderer& renderer, bool chinese) const {
    const float width = static_cast<float>(renderer.width());
    const float height = static_cast<float>(renderer.height());
    const Layout layout = layoutFor(width, height);
    const Vec2 mouse = renderer.mousePosition();
    const bool cjk = chinese;

    const std::string title = ui(UiKey::EditorTitle, cjk);
    renderer.drawText(title, Vec2{20.0f, 16.0f}, cjk ? 20 : 16, kText);
    // id 跟在标题右边同一行：中文标题 20px 比英文高，单独占一行会和它叠上
    const int titleWidth = renderer.measureText(title, cjk ? 20 : 16);
    const std::string subtitle = draft_.id.empty() ? std::string("NEW") : draft_.id;
    renderer.drawText(subtitle, Vec2{20.0f + static_cast<float>(titleWidth) + 16.0f, 22.0f},
                      labelSize(cjk), kDim);

    // 左侧工具栏
    const Rect sidebar{12.0f, 52.0f, 228.0f, height - 52.0f - 96.0f};
    glass::Style sidebarStyle;
    sidebarStyle.radius = 16.0f;
    sidebarStyle.glossAlpha = 18;
    sidebarStyle.glossHeight = 30.0f;
    sidebarStyle.edge = Rgba{255, 255, 255, 42};
    glass::drawCard(renderer, sidebar, glass::tint(kPanel, 190), sidebarStyle);

    renderer.drawText(ui(UiKey::EditorTool, cjk), Vec2{20.0f, 60.0f}, labelSize(cjk), kDim);

    const char* toolLabels[4] = {ui(UiKey::ToolSelect, cjk), ui(UiKey::ToolCircle, cjk),
                                 ui(UiKey::ToolBarH, cjk), ui(UiKey::ToolBarV, cjk)};
    for (int i = 0; i < 4; ++i) {
        const bool active = static_cast<int>(tool_) == i;
        drawPill(renderer, layout.tools[i], toolLabels[i], active, inside(layout.tools[i], mouse),
                 cjk);
    }

    renderer.drawText(ui(UiKey::EditorStyle, cjk), Vec2{20.0f, 230.0f}, labelSize(cjk), kDim);
    const char* paletteLabels[4] = {ui(UiKey::StyleCyber, cjk), ui(UiKey::StyleLava, cjk),
                                    ui(UiKey::StyleForest, cjk), ui(UiKey::StyleMono, cjk)};
    for (int i = 0; i < kPaletteCount; ++i) {
        drawPill(renderer, layout.palettes[i], paletteLabels[i], draft_.palette == i,
                 inside(layout.palettes[i], mouse), cjk);
    }

    renderer.drawText(ui(UiKey::StatSize, cjk), Vec2{20.0f, 292.0f}, labelSize(cjk), kDim);
    const char* tierLabels[3] = {ui(UiKey::SizeSmall, cjk), ui(UiKey::SizeMedium, cjk),
                                 ui(UiKey::SizeLarge, cjk)};
    for (int i = 0; i < kObstacleTierCount; ++i) {
        drawPill(renderer, layout.tiers[i], tierLabels[i], obstacleTier_ == i,
                 inside(layout.tiers[i], mouse), cjk);
    }

    renderer.drawText(ui(UiKey::StatShrink, cjk), Vec2{20.0f, 354.0f}, labelSize(cjk), kDim);
    const char* shrinkLabels[3] = {ui(UiKey::PresetFast, cjk), ui(UiKey::PresetNormal, cjk),
                                   ui(UiKey::PresetSlow, cjk)};
    for (int i = 0; i < kShrinkPresetCount; ++i) {
        drawPill(renderer, layout.shrinks[i], shrinkLabels[i], draft_.shrinkPreset == i,
                 inside(layout.shrinks[i], mouse), cjk);
    }

    const int arenaTier = sizeTierOf(draft_.size);
    renderer.drawText(ui(UiKey::EditorArena, cjk), Vec2{20.0f, 416.0f}, labelSize(cjk), kDim);
    for (int i = 0; i < kMapSizeTierCount; ++i) {
        drawPill(renderer, layout.arenas[i], tierLabels[i], arenaTier == i,
                 inside(layout.arenas[i], mouse), cjk);
    }

    // 画布
    const PaletteDef& palette = paletteAt(draft_.palette);
    glass::Style canvasStyle;
    canvasStyle.radius = 16.0f;
    canvasStyle.glossAlpha = 16;
    canvasStyle.glossHeight = 24.0f;
    canvasStyle.edge = Rgba{255, 255, 255, 38};
    glass::drawCard(renderer, layout.canvas, glass::tint(kPanel, 180), canvasStyle);

    renderer.drawRect(layout.field, palette.bg);
    // 网格：把场地严格均分成 kGridColumns × gridRows() 格，线均匀铺到边界，没有半截格子。
    // 物件中心吸附到格线交点（snapToGrid），所以这些线同时也是吸附目标。
    const int rows = gridRows();
    const float stepX = gridStepX();
    const float stepY = gridStepY();
    for (int i = 1; i < kGridColumns; ++i) {
        const float sx = layout.field.x + static_cast<float>(i) * stepX * layout.scale;
        renderer.drawLine(Vec2{sx, layout.field.y}, Vec2{sx, layout.field.bottom()}, 1.0f, kGrid);
    }
    for (int j = 1; j < rows; ++j) {
        const float sy = layout.field.y + static_cast<float>(j) * stepY * layout.scale;
        renderer.drawLine(Vec2{layout.field.x, sy}, Vec2{layout.field.right(), sy}, 1.0f, kGrid);
    }
    // 交点小点：让吸附目标一眼看得出来
    for (int i = 0; i <= kGridColumns; ++i) {
        for (int j = 0; j <= rows; ++j) {
            const Vec2 dot = toScreen(layout, Vec2{static_cast<float>(i) * stepX,
                                                   static_cast<float>(j) * stepY});
            renderer.drawRect(Rect{dot.x - 1.5f, dot.y - 1.5f, 3.0f, 3.0f}, kGridDot);
        }
    }

    for (std::size_t i = 0; i < draft_.obstacles.size(); ++i) {
        const ObstacleDef& obstacle = draft_.obstacles[i];
        const Vec2 center = toScreen(layout, obstacle.pos);
        const bool selected = static_cast<int>(i) == selectedObstacle_;
        if (obstacle.shape == "circle") {
            renderer.drawCircle(center, std::max(1.0f, obstacle.radius * layout.scale),
                                kObstacleFill);
            if (selected) {
                renderer.drawCircleLines(center, std::max(1.0f, obstacle.radius * layout.scale) + 1.0f,
                                         kAccent);
            }
            continue;
        }
        const float w = std::max(1.0f, obstacle.size.x * layout.scale);
        const float h = std::max(1.0f, obstacle.size.y * layout.scale);
        const Rect box{center.x - w * 0.5f, center.y - h * 0.5f, w, h};
        renderer.drawRect(box, kObstacleFill);
        if (selected) {
            renderer.drawRectLines(box, 2.0f, kAccent);
        }
    }

    renderer.drawRectLines(layout.field, 2.0f, palette.wall);

    for (int i = 0; i < 2; ++i) {
        const Vec2 at = toScreen(layout, draft_.spawns[i].pos);
        const Vec2 dir = normalized(draft_.spawns[i].dir);
        const Vec2 tip = at + dir * kArrowLength;
        const Rgba color = (selectedSpawn_ == i) ? kAccent : kText;
        renderer.drawCircle(at, 7.0f, color);
        renderer.drawLine(at, tip, 3.0f, color);
        renderer.drawCircle(tip, 4.0f, color);
    }

    // 吸附预览：拿着放置工具或正在拖物件时，标出松手会落到的格线交点
    if (!draggingDir_ && (tool_ != Tool::Select || dragging_) && inside(layout.field, mouse)) {
        const Vec2 snapped = snapToGrid(toWorld(layout, mouse));
        if (snapped.x >= -0.5f && snapped.x <= draft_.size.x + 0.5f &&
            snapped.y >= -0.5f && snapped.y <= draft_.size.y + 0.5f) {
            renderer.drawCircleLines(toScreen(layout, snapped), 7.0f, kSnapHint);
        }
    }

    // 顶部提示条：提示语 + 障碍物计数放顶栏，不压在场地里（画布整块留给地图）
    renderer.drawText(ui(UiKey::EditorHint, cjk), Vec2{layout.canvas.x, 40.0f}, labelSize(cjk),
                      kDim);
    const std::string countText = obstacleCountText(static_cast<int>(draft_.obstacles.size()), cjk);
    const int countWidth = renderer.measureText(countText, labelSize(cjk));
    renderer.drawText(countText,
                      Vec2{layout.canvas.right() - static_cast<float>(countWidth), 40.0f},
                      labelSize(cjk), kDim);

    // 底部按钮
    if (existing_) {
        drawActionButton(renderer, layout.remove, ui(UiKey::EditorDelete, cjk),
                         inside(layout.remove, mouse), true);
    }
    drawActionButton(renderer, layout.cancel, ui(UiKey::EditorCancel, cjk),
                     inside(layout.cancel, mouse), false);
    drawActionButton(renderer, layout.save, ui(UiKey::EditorSave, cjk), inside(layout.save, mouse),
                     false);

    // 错误 / 校验提示：夹在底部按钮中间，一直显示到下一次成功操作
    std::string problem;
    switch (issue_) {
    case DraftIssue::None:
        break;
    case DraftIssue::IdNotCustom:
    case DraftIssue::TooManyObstacles:
        problem = ui(UiKey::IssueTooMany, cjk);
        break;
    case DraftIssue::ObstacleOutOfBounds:
        problem = ui(UiKey::IssueObstacleBounds, cjk);
        break;
    case DraftIssue::SpawnOutOfBounds:
        problem = ui(UiKey::IssueSpawnBounds, cjk);
        break;
    case DraftIssue::SpawnBlocked:
        problem = ui(UiKey::IssueSpawnBlocked, cjk);
        break;
    }
    if (problem.empty() && !ioError_.empty()) {
        // 把系统给的真实原因（权限 / 路径 / 错误码）直接摆出来，别再只说「保存失败」
        problem = std::string(ui(UiKey::IssueWrite, cjk)) + ": " + ioError_;
    }
    if (!problem.empty()) {
        const Rect slot{layout.cancel.right() + 12.0f, layout.cancel.y,
                        layout.save.x - layout.cancel.right() - 24.0f, 48.0f};
        drawCenteredText(renderer, slot, elideText(renderer, problem, labelSize(cjk), slot.w),
                         labelSize(cjk), kWarn);
    }

    if (confirmDelete_) {
        renderer.drawRect(Rect{0.0f, 0.0f, width, height}, kConfirmMask);
        glass::Style dialogStyle;
        dialogStyle.radius = 16.0f;
        dialogStyle.edgeThickness = 2.0f;
        dialogStyle.glossAlpha = 30;
        dialogStyle.edge = Rgba{255, 255, 255, 70};
        glass::drawCard(renderer, layout.dialog, glass::tint(glass::lift(kPanel, 1.2f), 225),
                        dialogStyle);
        drawCenteredText(renderer, Rect{layout.dialog.x, layout.dialog.y + 24.0f, layout.dialog.w, 30.0f},
                         ui(UiKey::DeleteConfirm, cjk), 16, kText);
        drawActionButton(renderer, layout.yes, ui(UiKey::Yes, cjk), inside(layout.yes, mouse), true);
        drawActionButton(renderer, layout.no, ui(UiKey::No, cjk), inside(layout.no, mouse), false);
    }
}

MapEditor::Finish MapEditor::finish() const { return finish_; }

const std::string& MapEditor::savedId() const { return savedId_; }

Rgba MapEditor::background() const { return kBackground; }

} // namespace orbduel
