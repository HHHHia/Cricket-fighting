// 主菜单与选角页的实现：布局 → 命中检测 → 绘制，全部集中在这里。
// 每个页面只有一份布局函数（mainLayoutFor / selectLayoutFor），update() 与 draw() 共用，
// 避免"看到的位置"和"能点的位置"不一致。

#include "orbduel/game/Menu.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "BodyShape.hpp"
#include "Names.hpp"
#include "orbduel/content/MapWriter.hpp"
#include "orbduel/match/Limits.hpp"
#include "render/ui/GlassCard.hpp"
#include "render/ui/UiText.hpp"
#include "render/ui/Widgets.hpp"

namespace orbduel {

using widgets::inside;

namespace {

struct MainLayout {
    Rect startButton;
    Rect ffaButton;
    Rect rosterButton;
    Rect mapsButton;
    Rect eventsButton;
    Rect quitButton;
    Rect languageButton;
    Rect dialog;
    Rect yesButton;
    Rect noButton;
};

// 选角页：上方左右两块预览、下方左右两个五列网格、左下 BACK、右下 FIGHT、
// 网格下面再夹一条地图选择（缩略图 + 名字 + 左右箭头）。
struct SelectLayout {
    Rect leftPreview;
    Rect rightPreview;
    Rect leftGrid;
    Rect rightGrid;
    Rect backButton;
    Rect fightButton;
    Rect arenaPanel;
    Rect arenaPrev;
    Rect arenaNext;
    Rect arenaThumb;
    Vec2 leftAvatar;
    Vec2 rightAvatar;
    float avatarRadius = 40.0f;
    float tileWidth = 0.0f;
    float tileHeight = 88.0f;
    float tileGap = 8.0f;
    float gridPad = 12.0f;
    float tileTop = 12.0f;   // 第一行瓦片距网格顶部：行数少时垂直居中
    int columns = 5;
};

MainLayout mainLayoutFor(float width, float height) {
    MainLayout l;
    const float buttonWidth = 320.0f;
    const float buttonHeight = 56.0f;
    const float buttonGap = 18.0f;
    constexpr int kButtonCount = 6;
    const float stackHeight =
        buttonHeight * static_cast<float>(kButtonCount) +
        buttonGap * static_cast<float>(kButtonCount - 1);
    const float startY = height * 0.5f - stackHeight * 0.5f;
    const float left = width * 0.5f - buttonWidth * 0.5f;
    auto slot = [&](int index) {
        return Rect{left, startY + (buttonHeight + buttonGap) * static_cast<float>(index),
                    buttonWidth, buttonHeight};
    };
    l.startButton = slot(0);
    l.ffaButton = slot(1);
    l.rosterButton = slot(2);
    l.mapsButton = slot(3);
    l.eventsButton = slot(4);
    l.quitButton = slot(5);

    // 右上角语言按钮：单个循环，点一下在中/英之间切
    const float languageWidth = 118.0f;
    const float languageHeight = 34.0f;
    l.languageButton = Rect{width - 20.0f - languageWidth, 20.0f, languageWidth, languageHeight};

    const float dialogWidth = 420.0f;
    const float dialogHeight = 180.0f;
    l.dialog = Rect{width * 0.5f - dialogWidth * 0.5f, height * 0.5f - dialogHeight * 0.5f,
                    dialogWidth, dialogHeight};
    const float choiceWidth = 120.0f;
    const float choiceHeight = 44.0f;
    l.yesButton = Rect{l.dialog.x + 40.0f, l.dialog.bottom() - choiceHeight - 28.0f,
                       choiceWidth, choiceHeight};
    l.noButton = Rect{l.dialog.right() - 40.0f - choiceWidth,
                      l.dialog.bottom() - choiceHeight - 28.0f, choiceWidth, choiceHeight};
    return l;
}

SelectLayout selectLayoutFor(float width, float height, int characterCount) {
    SelectLayout l;
    const float margin = 40.0f;
    const float columnGap = 24.0f;
    const float panelWidth = (width - margin * 2.0f - columnGap) * 0.5f;

    const float previewY = 60.0f;
    const float previewHeight = 272.0f;
    l.leftPreview = Rect{margin, previewY, panelWidth, previewHeight};
    l.rightPreview = Rect{margin + panelWidth + columnGap, previewY, panelWidth, previewHeight};
    l.leftAvatar = Vec2{l.leftPreview.center().x, previewY + 86.0f};
    l.rightAvatar = Vec2{l.rightPreview.center().x, previewY + 86.0f};

    const float buttonHeight = 48.0f;
    const float buttonY = height - 24.0f - buttonHeight;
    l.backButton = Rect{margin, buttonY, 170.0f, buttonHeight};
    l.fightButton = Rect{width - margin - 220.0f, buttonY, 220.0f, buttonHeight};

    // 网格面板高度固定：够放两行 88 高的瓦片，角色更多时压缩瓦片高度
    const float gridY = previewY + previewHeight + 14.0f;
    const float gridHeight = 208.0f;
    l.leftGrid = Rect{margin, gridY, panelWidth, gridHeight};
    l.rightGrid = Rect{margin + panelWidth + columnGap, gridY, panelWidth, gridHeight};

    l.tileWidth = (panelWidth - l.gridPad * 2.0f -
                   l.tileGap * static_cast<float>(l.columns - 1)) /
                  static_cast<float>(l.columns);

    int rows = characterCount / l.columns;
    if (characterCount % l.columns != 0) {
        rows += 1;
    }
    if (rows < 1) {
        rows = 1;
    }
    const float fitHeight = (gridHeight - l.gridPad * 2.0f -
                             l.tileGap * static_cast<float>(rows - 1)) /
                            static_cast<float>(rows);
    l.tileHeight = std::min(88.0f, fitHeight);
    if (l.tileHeight < 48.0f) {
        l.tileHeight = 48.0f;
    }

    const float rowsHeight = static_cast<float>(rows) * l.tileHeight +
                             static_cast<float>(rows - 1) * l.tileGap;
    l.tileTop = std::max(l.gridPad, (gridHeight - rowsHeight) * 0.5f);

    // 地图选择条：夹在网格和底部按钮之间（1280×720 下有 94px 可用）
    const float arenaY = gridY + gridHeight + 10.0f;
    const float arenaHeight = 74.0f;
    l.arenaPanel = Rect{margin, arenaY, width - margin * 2.0f, arenaHeight};
    const float arrowSize = 36.0f;
    const float arrowY = arenaY + (arenaHeight - arrowSize) * 0.5f;
    l.arenaPrev = Rect{l.arenaPanel.x + 116.0f, arrowY, arrowSize, arrowSize};
    l.arenaNext = Rect{l.arenaPanel.right() - 46.0f, arrowY, arrowSize, arrowSize};
    l.arenaThumb = Rect{l.arenaPrev.right() + 14.0f, arenaY + 8.0f, 104.0f, arenaHeight - 16.0f};
    return l;
}

Rect tileRect(const SelectLayout& layout, Rect grid, int index) {
    const int column = index % layout.columns;
    const int row = index / layout.columns;
    return Rect{grid.x + layout.gridPad +
                    static_cast<float>(column) * (layout.tileWidth + layout.tileGap),
                grid.y + layout.tileTop +
                    static_cast<float>(row) * (layout.tileHeight + layout.tileGap),
                layout.tileWidth, layout.tileHeight};
}

// 图鉴页 / 地图页共用：左边一块两列网格 + 左下 BACK，右边整块是当前选中项的详情。
struct ListLayout {
    Rect list;
    Rect detail;
    Rect backButton;
    float tileWidth = 0.0f;
    float tileHeight = 96.0f;
    float tileGap = 10.0f;
    float gridPad = 12.0f;
    float tileTop = 12.0f;   // 左侧当列表用：从上往下排
    int columns = 2;
};

ListLayout listLayoutFor(float width, float height, int itemCount) {
    ListLayout l;
    const float margin = 40.0f;
    const float columnGap = 24.0f;
    const float top = 60.0f;
    const float listWidth = 380.0f;

    const float buttonHeight = 48.0f;
    const float buttonY = height - 24.0f - buttonHeight;
    l.backButton = Rect{margin, buttonY, 170.0f, buttonHeight};

    const float panelHeight = buttonY - 16.0f - top;
    l.list = Rect{margin, top, listWidth, panelHeight};
    l.detail = Rect{margin + listWidth + columnGap, top,
                    width - margin * 2.0f - listWidth - columnGap, panelHeight};

    l.tileWidth = (listWidth - l.gridPad * 2.0f -
                   l.tileGap * static_cast<float>(l.columns - 1)) /
                  static_cast<float>(l.columns);

    int rows = itemCount / l.columns;
    if (itemCount % l.columns != 0) {
        rows += 1;
    }
    if (rows < 1) {
        rows = 1;
    }
    const float fitHeight = (panelHeight - l.gridPad * 2.0f -
                             l.tileGap * static_cast<float>(rows - 1)) /
                            static_cast<float>(rows);
    l.tileHeight = std::min(96.0f, fitHeight);
    if (l.tileHeight < 48.0f) {
        l.tileHeight = 48.0f;
    }

    // 左侧当列表用：从上往下排，角色少也不居中
    l.tileTop = l.gridPad;
    return l;
}

Rect listTileRect(const ListLayout& layout, int index) {
    const int column = index % layout.columns;
    const int row = index / layout.columns;
    return Rect{layout.list.x + layout.gridPad +
                    static_cast<float>(column) * (layout.tileWidth + layout.tileGap),
                layout.list.y + layout.tileTop +
                    static_cast<float>(row) * (layout.tileHeight + layout.tileGap),
                layout.tileWidth, layout.tileHeight};
}

// 多球混战页：左边角色网格（点一下加入/移出），右边上半是已选清单、下半是地图选择条，
// 左下 BACK、右下 FIGHT。
struct FfaLayout {
    ListLayout list;
    Rect arenaPanel;
    Rect arenaPrev;
    Rect arenaNext;
    Rect arenaThumb;
    Rect fightButton;
};

FfaLayout ffaLayoutFor(float width, float height, int itemCount) {
    FfaLayout l;
    l.list = listLayoutFor(width, height, itemCount);

    const float arenaHeight = 74.0f;
    l.arenaPanel = Rect{l.list.detail.x, l.list.detail.bottom() - arenaHeight, l.list.detail.w,
                        arenaHeight};
    const float arrowSize = 36.0f;
    const float arrowY = l.arenaPanel.y + (arenaHeight - arrowSize) * 0.5f;
    l.arenaPrev = Rect{l.arenaPanel.x + 116.0f, arrowY, arrowSize, arrowSize};
    l.arenaNext = Rect{l.arenaPanel.right() - 46.0f, arrowY, arrowSize, arrowSize};
    l.arenaThumb =
        Rect{l.arenaPrev.right() + 14.0f, l.arenaPanel.y + 8.0f, 104.0f, arenaHeight - 16.0f};

    const float fightWidth = 220.0f;
    l.fightButton = Rect{width - 40.0f - fightWidth, l.list.backButton.y, fightWidth,
                         l.list.backButton.h};
    return l;
}

// 地图页右下角：常驻「新建地图」；选中的是自建图时它左边多出「编辑」。
struct MapButtons {
    Rect newMap;
    Rect editMap;
};

MapButtons mapButtonsFor(float width, float height) {
    const float margin = 40.0f;
    const float buttonHeight = 48.0f;
    const float buttonY = height - 24.0f - buttonHeight;
    MapButtons buttons;
    buttons.newMap = Rect{width - margin - 220.0f, buttonY, 220.0f, buttonHeight};
    buttons.editMap = Rect{buttons.newMap.x - 12.0f - 150.0f, buttonY, 150.0f, buttonHeight};
    return buttons;
}

// 随机事件页：一列 kind 开关 + 「每局数量」「间隔」两个步进器。
struct EventsLayout {
    Rect panel;
    Rect row[kHazardKindCount];
    Rect toggle[kHazardKindCount];
    Rect countRow;
    Rect minus;
    Rect plus;
    Rect intervalRow;
    Rect intervalMinus;
    Rect intervalPlus;
    Rect hint;
    Rect backButton;
};

EventsLayout eventsLayoutFor(float width, float height) {
    EventsLayout l;
    const float panelWidth = 660.0f;
    // 两行步进器比原来多一行，面板跟着加高 32px；底边仍有 20px 余量，不会压到左下 BACK。
    const float panelHeight = 508.0f;
    l.panel = Rect{width * 0.5f - panelWidth * 0.5f, 128.0f, panelWidth, panelHeight};

    const float rowHeight = 46.0f;
    const float rowGap = 6.0f;
    float y = l.panel.y + 22.0f;
    for (std::size_t i = 0; i < kHazardKindCount; ++i) {
        l.row[i] = Rect{l.panel.x + 22.0f, y, l.panel.w - 44.0f, rowHeight};
        l.toggle[i] = Rect{l.row[i].right() - 32.0f - 30.0f, y + 7.0f, 32.0f, 32.0f};
        y += rowHeight + rowGap;
    }

    const float step = 36.0f;
    const float valueWidth = 144.0f;   // 够放 "UNLIMITED"
    const float stepperHeight = 54.0f;

    l.countRow = Rect{l.panel.x + 22.0f, y + 6.0f, l.panel.w - 44.0f, stepperHeight};
    l.plus = Rect{l.countRow.right() - 24.0f - step, l.countRow.y + 9.0f, step, step};
    l.minus = Rect{l.plus.x - 12.0f - valueWidth - 12.0f - step, l.countRow.y + 9.0f, step, step};

    l.intervalRow = Rect{l.countRow.x, l.countRow.bottom() + 6.0f, l.countRow.w, stepperHeight};
    l.intervalPlus =
        Rect{l.intervalRow.right() - 24.0f - step, l.intervalRow.y + 9.0f, step, step};
    l.intervalMinus = Rect{l.intervalPlus.x - 12.0f - valueWidth - 12.0f - step,
                           l.intervalRow.y + 9.0f, step, step};

    l.hint = Rect{l.panel.x + 22.0f, l.intervalRow.bottom() + 14.0f, l.panel.w - 44.0f, 22.0f};

    l.backButton = Rect{40.0f, height - 24.0f - 48.0f, 170.0f, 48.0f};
    return l;
}

UiKey hazardKindKey(HazardKind kind) {
    switch (kind) {
    case HazardKind::ZoneDamage:
        return UiKey::KindZoneDamage;
    case HazardKind::ZoneSlow:
        return UiKey::KindZoneSlow;
    case HazardKind::Portal:
        return UiKey::KindPortal;
    case HazardKind::Pickup:
        return UiKey::KindPickup;
    case HazardKind::Launcher:
        return UiKey::KindLauncher;
    case HazardKind::Spike:
        return UiKey::KindSpike;
    }
    return UiKey::KindZoneDamage;
}

// 每局数量：0 显示成 UNLIMITED，别让「0」看起来像「一个都不生成」。
std::string perMatchText(int maxPerMatch, bool cjk) {
    if (maxPerMatch <= 0) {
        return ui(UiKey::Unlimited, cjk);
    }
    return std::to_string(maxPerMatch);
}

// 事件间隔：0 显示成 AUTO（跟内容模板自己的节奏走），其余是「10s / 10 秒」。
std::string intervalText(int intervalSec, bool cjk) {
    if (intervalSec <= 0) {
        return ui(UiKey::Auto, cjk);
    }
    return std::to_string(intervalSec) + (cjk ? " 秒" : "s");
}

// 间隔档位：+ 往上跳一档（AUTO → 5 → 10 … → 30，封顶不动），- 往下一档（5 再往下 = AUTO）。
// 手改存档可能是 7 秒这种非档位值，所以两边都先对齐到档位再走，不当成「无反应」。
int intervalStepUp(int current) {
    if (current < kHazardIntervalMin) {
        return kHazardIntervalMin;
    }
    const int next = (current / kHazardIntervalStep + 1) * kHazardIntervalStep;
    return std::min(kHazardIntervalMax, next);
}

int intervalStepDown(int current) {
    if (current <= kHazardIntervalMin) {
        return 0;
    }
    const int next = ((current - 1) / kHazardIntervalStep) * kHazardIntervalStep;
    return std::max(kHazardIntervalMin, next);
}

std::string numberText(float value, int decimals) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, static_cast<double>(value));
    return std::string(buffer);
}

// 列表页左侧那一大块面板（选角网格 / 地图列表共用）
glass::Style listPanelStyle() {
    glass::Style style;
    style.radius = 18.0f;
    style.glossAlpha = 18;
    style.glossHeight = 24.0f;
    style.edge = Rgba{255, 255, 255, 40};
    return style;
}

// 右侧详情面板的外框
glass::Style detailPanelStyle() {
    glass::Style style;
    style.radius = 18.0f;
    style.edgeThickness = 2.0f;
    style.edge = glass::tint(kPanelEdge, 160);
    style.glossAlpha = 24;
    style.glossHeight = 34.0f;
    return style;
}

// 事件页的一行步进器：左边标签，右边 [-] 值 [+]。wordValue 时值用小字号 ——
// AUTO / UNLIMITED 这种词比数字宽，按数字的字号会顶到两个按钮上。
void drawStepper(Renderer& renderer, const Rect& row, const Rect& minus, const Rect& plus,
                 const std::string& label, const std::string& value, bool wordValue, Vec2 mouse,
                 bool cjk) {
    glass::drawCard(renderer, row, glass::tint(kButtonIdle, 150), listPanelStyle());
    renderer.drawText(label, Vec2{row.x + 16.0f, row.center().y - (cjk ? 10.0f : 8.0f)}, 16,
                      kText);
    widgets::button(renderer, minus, "-", inside(minus, mouse));
    widgets::button(renderer, plus, "+", inside(plus, mouse));
    const int size = wordValue ? 16 : (cjk ? 22 : 24);
    const int width = renderer.measureText(value, size);
    renderer.drawText(value,
                      Vec2{(minus.right() + plus.x) * 0.5f - static_cast<float>(width) * 0.5f,
                           row.center().y - static_cast<float>(size) * 0.5f},
                      size, kText);
}

// 格子：选中的描所属一侧的颜色，悬停提亮。小格子不叠阴影，否则会糊到隔壁。
glass::Style tileStyle(bool selected, bool hot, Rgba accent) {
    glass::Style style;
    style.radius = 12.0f;
    style.glossAlpha = hot ? 50 : 24;
    style.glossHeight = 16.0f;
    style.edgeThickness = selected ? 2.0f : 1.0f;
    style.edge = selected ? glass::tint(accent, 180) : Rgba{255, 255, 255, 48};
    style.topEdge = Rgba{255, 255, 255, 100};
    style.shadowOn = false;
    return style;
}

// 格子底部的名字条
void drawTileLabel(Renderer& renderer, Rect tile, const std::string& name, bool cjk) {
    widgets::textAtCenterX(renderer, name, tile.center().x, tile.bottom() - 16.0f, cjk ? 14 : 8,
                           kText);
}

// 右上角语言按钮：显示「点一下会切到哪种语言」。没有中文字体时置灰并给提示。
void drawLanguageButton(Renderer& renderer, Rect box, Vec2 mouse, bool cjk, bool fontAvailable) {
    const bool hot = fontAvailable && inside(box, mouse);

    Rgba fill = kButtonIdle;
    if (!fontAvailable) {
        fill = Rgba{26, 28, 36, 255};
    } else if (hot) {
        fill = kButtonHot;
    }
    widgets::buttonCard(renderer, box, fill, hot, false);

    if (!fontAvailable) {
        widgets::textAtCenterX(renderer, ui(UiKey::NoCjkFont, false), box.center().x,
                               box.center().y - 4.0f, 8, kDim);
        return;
    }

    const std::string label = ui(UiKey::ToggleToZh, cjk);
    const int size = cjk ? 14 : 16;
    // 垂直位置取 0.55 而不是 0.5：中文 TTF 的字形上重下轻，0.5 看起来偏低
    widgets::textAtCenterX(renderer, label, box.center().x,
                           box.center().y - static_cast<float>(size) * 0.55f, size, kText);
}

std::string skillLine(const ContentPack& pack, const CharacterDef& def, bool cjk) {
    std::string line;
    for (std::size_t i = 0; i < def.skills.size(); ++i) {
        const SkillDef* skill = pack.findSkill(def.skills[i]);
        std::string label = def.skills[i];
        if (skill != nullptr) {
            label = skillLabel(*skill, cjk);
        }
        if (i != 0) {
            if (cjk) {
                line += "、";
            } else {
                line += ", ";
            }
        }
        line += label;
    }
    if (line.empty()) {
        line = ui(UiKey::NoSkill, cjk);
    }
    return line;
}

// 角色卡属性行：英文标签补齐到 7 个字符让数值对齐，中文标签后面留一个空格
std::string statLine(UiKey key, const std::string& value, bool cjk) {
    std::string label = ui(key, cjk);
    if (cjk) {
        label += " ";
    } else {
        while (label.size() < 6) {
            label += ' ';
        }
        label += ' ';
    }
    return label + value;
}

// 球体本身：程序化皮肤（三角形等）优先，否则读贴图，都失败就画个纯色圆
void drawFighterBody(Renderer& renderer, AssetCache& assets, const CharacterDef& def, Vec2 center,
                     float radius, const std::string& contentRoot, Rgba fallback) {
    if (drawShapeSkin(renderer, def.skin, center, radius, 0.0f, def.skin.tint)) {
        return;
    }
    const std::string path = contentRoot + "/" + def.sourceDir + "/" + def.skin.texture;
    SDL_Texture* texture = assets.get(path);
    if (texture == nullptr) {
        renderer.drawCircle(center, radius, fallback);
        return;
    }
    int textureWidth = 1;
    int textureHeight = 1;
    SDL_QueryTexture(texture, nullptr, nullptr, &textureWidth, &textureHeight);
    const float scale = (radius * 2.0f) / static_cast<float>(std::max(1, textureWidth));
    renderer.drawSprite(texture, center, 0.0f, scale, def.skin.tint);
}

// 属性三行。选角页给的行距是 20/21，图鉴页固定 22，所以 step 由调用方给。
void drawCoreStats(Renderer& renderer, float x, float y, float step, const CharacterDef& def,
                   bool cjk) {
    const int size = cjk ? 14 : 8;
    renderer.drawText(statLine(UiKey::StatHp, numberText(def.stats.maxHp, 0), cjk), Vec2{x, y},
                      size, kDim);
    renderer.drawText(statLine(UiKey::StatMass, numberText(def.stats.mass, 2), cjk),
                      Vec2{x, y + step}, size, kDim);
    renderer.drawText(statLine(UiKey::StatSpeed, numberText(def.stats.startSpeed, 0), cjk),
                      Vec2{x, y + step * 2.0f}, size, kDim);
}

// 选角页上方那块：当前所选的大头像 + 名字 + 属性 + 技能
void drawPreviewPanel(Renderer& renderer, AssetCache& assets, const ContentPack& pack,
                      const CharacterDef& def, Rect panel, Vec2 avatar, float avatarRadius,
                      Rgba accent, const std::string& contentRoot, const std::string& slot, bool cjk) {
    glass::Style previewStyle;
    previewStyle.radius = 16.0f;
    previewStyle.edgeThickness = 2.0f;
    previewStyle.edge = glass::tint(accent, 175);
    previewStyle.glossAlpha = 26;
    previewStyle.glossHeight = 34.0f;
    glass::drawCard(renderer, panel, glass::tint(kPanel, 200), previewStyle);

    widgets::textAtCenterX(renderer, slot, panel.center().x, panel.y + 14.0f, cjk ? 14 : 8, accent);
    drawFighterBody(renderer, assets, def, avatar, avatarRadius, contentRoot, accent);
    widgets::textAtCenterX(renderer, characterLabel(def, cjk), panel.center().x,
                           panel.y + 134.0f, 16, kText);

    // 中文 14 号字的实际行高约 19px（换算进面），4 行要 80px，所以面板给到 272
    const float statY = panel.y + 162.0f;
    const float statX = panel.x + 24.0f;
    const float statStep = cjk ? 21.0f : 20.0f;
    drawCoreStats(renderer, statX, statY, statStep, def, cjk);
    renderer.drawText(statLine(UiKey::StatSkill, skillLine(pack, def, cjk), cjk),
                      Vec2{statX, statY + statStep * 3.0f + 4.0f}, cjk ? 14 : 8, kDim);
}

// 网格里的一格：小头像 + 名字；选中的那格描所属一侧的颜色
void drawTile(Renderer& renderer, AssetCache& assets, const CharacterDef& def, Rect tile,
              Rgba accent, bool selected, bool hot, const std::string& contentRoot, bool cjk) {
    glass::drawCard(renderer, tile,
                    glass::tint(glass::lift(hot ? kButtonHot : kButtonIdle, 1.35f), 195),
                    tileStyle(selected, hot, accent));

    const float nameBand = 18.0f;
    const float bodyBand = tile.h - nameBand - 6.0f;
    const float radius = std::min(24.0f, bodyBand * 0.5f);
    const Vec2 center{tile.center().x, tile.y + 6.0f + bodyBand * 0.5f};
    drawFighterBody(renderer, assets, def, center, radius, contentRoot, accent);
    drawTileLabel(renderer, tile, characterLabel(def, cjk), cjk);
}

void drawGrid(Renderer& renderer, AssetCache& assets, const ContentPack& pack, Rect grid,
              const SelectLayout& layout, int selected, Rgba accent, const std::string& contentRoot,
              bool cjk, Vec2 mouse) {
    glass::drawCard(renderer, grid, glass::tint(kPanel, 170), listPanelStyle());

    const int count = static_cast<int>(pack.characters.size());
    for (int i = 0; i < count; ++i) {
        const Rect tile = tileRect(layout, grid, i);
        drawTile(renderer, assets, pack.characters[static_cast<std::size_t>(i)], tile, accent,
                 i == selected, inside(tile, mouse), contentRoot, cjk);
    }
}

// 图鉴页的一条技能：名字 + 主动/被动标签（主动还带冷却）+ 一句话效果。返回下一条的 y。
float drawSkillRow(Renderer& renderer, const SkillDef& skill, float x, float y, bool cjk) {
    const int nameSize = 16;
    const std::string name = skillLabel(skill, cjk);
    renderer.drawText(name, Vec2{x, y}, nameSize, kText);

    std::string tag = ui(UiKey::SkillPassive, cjk);
    if (isActiveSkill(skill)) {
        tag = ui(UiKey::SkillActive, cjk);
        tag += "  ";
        tag += ui(UiKey::SkillCooldown, cjk);
        tag += " ";
        tag += numberText(skill.trigger.cooldown, 1) + "s";
    }
    const int tagSize = cjk ? 14 : 8;
    const int nameWidth = renderer.measureText(name, nameSize);
    renderer.drawText(tag, Vec2{x + static_cast<float>(nameWidth) + 16.0f, y + 4.0f}, tagSize, kDim);

    std::string desc;
    if (cjk) {
        desc = skill.desc.zh;
    } else {
        desc = skill.desc.en;
    }
    if (desc.empty()) {
        return y + 48.0f;
    }
    // 效果说明按一行排：content 里的 desc 都控制在一行宽度内（英文 ≤ 60 字符）
    renderer.drawText(desc, Vec2{x, y + 28.0f}, cjk ? 14 : 8, kDim);
    return y + 76.0f;
}

// 图鉴页右边：大球 + 名字 + 属性 + 技能列表（主动技能排在前面）
void drawRosterDetail(Renderer& renderer, AssetCache& assets, const ContentPack& pack,
                      const CharacterDef& def, Rect panel, const std::string& contentRoot,
                      bool cjk) {
    glass::drawCard(renderer, panel, glass::tint(kPanel, 200), detailPanelStyle());

    drawFighterBody(renderer, assets, def, Vec2{panel.x + 126.0f, panel.y + 132.0f}, 76.0f,
                    contentRoot, kPanelEdge);

    const float textX = panel.x + 280.0f;
    renderer.drawText(characterLabel(def, cjk), Vec2{textX, panel.y + 54.0f}, cjk ? 26 : 16, kText);
    drawCoreStats(renderer, textX, panel.y + 104.0f, 22.0f, def, cjk);

    renderer.drawRect(Rect{panel.x + 24.0f, panel.y + 236.0f, panel.w - 48.0f, 1.0f}, kPanelEdge);

    float y = panel.y + 266.0f;
    if (def.skills.empty()) {
        renderer.drawText(ui(UiKey::NoSkill, cjk), Vec2{panel.x + 24.0f, y}, cjk ? 14 : 8, kDim);
        return;
    }
    // 两趟：先主动（带冷却），再被动
    for (int pass = 0; pass < 2; ++pass) {
        for (const std::string& id : def.skills) {
            const SkillDef* skill = pack.findSkill(id);
            if (skill == nullptr) {
                continue;
            }
            const bool wantActive = pass == 0;
            if (isActiveSkill(*skill) != wantActive) {
                continue;
            }
            y = drawSkillRow(renderer, *skill, panel.x + 24.0f, y, cjk);
        }
    }
}

// 缩圈节奏一句话：「25s 起每 10s 缩 10%」/「25s start, -10% every 10s」
std::string shrinkLine(const ShrinkDef& shrink, bool cjk) {
    const std::string first = numberText(shrink.firstAt, 0);
    const std::string interval = numberText(shrink.interval, 0);
    const std::string step = numberText(shrink.step * 100.0f, 0) + "%";
    if (cjk) {
        return first + "s 起每 " + interval + "s 缩 " + step;
    }
    return first + "s start, -" + step + " every " + interval + "s";
}

// 按 map.json 画缩略图：场地框 + 障碍物（rect / circle）+ 出生点 + 最终缩圈范围。
// 以后加新的障碍形状：这里加一个分支，同时 Game 里画场地的那段也要加（两处对着改）。
void drawMapThumb(Renderer& renderer, const MapDef& map, Rect area, bool detail) {
    const float pad = detail ? 8.0f : 4.0f;
    const float scale = std::min((area.w - pad * 2.0f) / map.size.x,
                                 (area.h - pad * 2.0f) / map.size.y);
    const float width = map.size.x * scale;
    const float height = map.size.y * scale;
    const float left = area.center().x - width * 0.5f;
    const float top = area.center().y - height * 0.5f;

    const Rect field{left, top, width, height};
    renderer.drawRect(field, map.theme.bgColor);
    renderer.drawRectLines(field, 1.0f, map.theme.wallColor);

    for (const ObstacleDef& obstacle : map.obstacles) {
        const Vec2 center{left + obstacle.pos.x * scale, top + obstacle.pos.y * scale};
        if (obstacle.shape == "circle") {
            renderer.drawCircle(center, std::max(1.0f, obstacle.radius * scale), kObstacleFill);
            continue;
        }
        const Rect box{center.x - obstacle.size.x * scale * 0.5f,
                       center.y - obstacle.size.y * scale * 0.5f,
                       std::max(1.0f, obstacle.size.x * scale),
                       std::max(1.0f, obstacle.size.y * scale)};
        renderer.drawRect(box, kObstacleFill);
    }

    if (!detail) {
        return;
    }

    // 缩到底的范围：minInset = 1 时场地会缩成一条线（duel-basic 就是缩到没），
    // 那种情况不画画框，缩圈节奏看下面那行字
    const float minSide = std::min(map.size.x, map.size.y);
    const float inset = clampf(map.shrink.minInset, 0.0f, 1.0f) * 0.5f * minSide * scale;
    const float ringWidth = width - inset * 2.0f;
    const float ringHeight = height - inset * 2.0f;
    if (ringWidth > 6.0f && ringHeight > 6.0f) {
        renderer.drawRectLines(Rect{left + inset, top + inset, ringWidth, ringHeight}, 1.0f,
                               kShrinkRing);
    }

    for (const SpawnDef& spawn : map.spawns) {
        const Vec2 at{left + spawn.pos.x * scale, top + spawn.pos.y * scale};
        renderer.drawCircle(at, 4.0f, kText);
        renderer.drawLine(at, at + normalized(spawn.dir) * 28.0f, 2.0f, kText);
    }
}

void drawMapTile(Renderer& renderer, const MapDef& map, Rect tile, bool selected, bool hot,
                 bool cjk) {
    glass::drawCard(renderer, tile,
                    glass::tint(glass::lift(hot ? kButtonHot : kButtonIdle, 1.35f), 195),
                    tileStyle(selected, hot, kAccentLeft));

    const float nameBand = 18.0f;
    drawMapThumb(renderer, map, Rect{tile.x + 4.0f, tile.y + 4.0f, tile.w - 8.0f,
                                     tile.h - nameBand - 8.0f},
                 false);

    drawTileLabel(renderer, tile, mapLabel(map, cjk), cjk);

    // 自建图给个角标，否则玩家分不清哪张是自己做的（内置图永远只读）
    if (isCustomMapId(map.id)) {
        renderer.drawText(ui(UiKey::CustomTag, cjk), Vec2{tile.x + 6.0f, tile.y + 4.0f},
                          cjk ? 14 : 8, kAccentLeft);
    }
}

// 地图选择条：缩略图 + 名字 + 尺寸/缩圈 + 左右箭头 + 序号。选角页与多球混战页共用。
void drawArenaRow(Renderer& renderer, const ContentPack& pack, int mapIndex, const Rect& panel,
                  const Rect& prev, const Rect& next, const Rect& thumb, Vec2 mouse, bool cjk) {
    if (pack.maps.empty()) {
        return;
    }
    int arenaIndex = mapIndex;
    if (arenaIndex < 0 || arenaIndex >= static_cast<int>(pack.maps.size())) {
        arenaIndex = 0;
    }
    const MapDef& arena = pack.maps[static_cast<std::size_t>(arenaIndex)];
    const int labelSize = cjk ? 14 : 8;
    const float labelY = panel.center().y - (cjk ? 7.0f : 4.0f);

    glass::Style barStyle;
    barStyle.radius = 14.0f;
    barStyle.glossAlpha = 22;
    barStyle.glossHeight = 20.0f;
    barStyle.edge = Rgba{255, 255, 255, 44};
    glass::drawCard(renderer, panel, glass::tint(kPanel, 185), barStyle);
    renderer.drawText(ui(UiKey::EditorArena, cjk), Vec2{panel.x + 16.0f, labelY}, labelSize, kDim);

    widgets::button(renderer, prev, "<", inside(prev, mouse));
    widgets::button(renderer, next, ">", inside(next, mouse));

    drawMapThumb(renderer, arena, thumb, false);
    renderer.drawRectLines(thumb, 1.0f, kPanelEdge);

    const float textX = thumb.right() + 16.0f;
    renderer.drawText(mapLabel(arena, cjk), Vec2{textX, panel.y + 12.0f}, 16, kText);
    const std::string detail =
        numberText(arena.size.x, 0) + " x " + numberText(arena.size.y, 0) + "   " +
        shrinkLine(arena.shrink, cjk);
    renderer.drawText(detail, Vec2{textX, panel.y + 40.0f}, labelSize, kDim);

    const std::string position =
        std::to_string(arenaIndex + 1) + " / " + std::to_string(pack.maps.size());
    const int positionWidth = renderer.measureText(position, labelSize);
    renderer.drawText(position,
                      Vec2{next.x - 14.0f - static_cast<float>(positionWidth), labelY}, labelSize,
                      kDim);
}

// 地图页右边：名字 + 缩略图 + 尺寸 / 缩圈节奏
void drawMapDetail(Renderer& renderer, const MapDef& map, Rect panel, bool cjk) {
    glass::drawCard(renderer, panel, glass::tint(kPanel, 200), detailPanelStyle());

    renderer.drawText(mapLabel(map, cjk), Vec2{panel.x + 24.0f, panel.y + 20.0f}, cjk ? 26 : 16,
                      kText);

    const float textBlock = 96.0f;
    drawMapThumb(renderer, map,
                 Rect{panel.x + 24.0f, panel.y + 68.0f, panel.w - 48.0f,
                      panel.h - 68.0f - textBlock},
                 true);

    const int statSize = cjk ? 14 : 8;
    const float statY = panel.bottom() - textBlock + 20.0f;
    const std::string sizeText = numberText(map.size.x, 0) + " x " + numberText(map.size.y, 0);
    renderer.drawText(statLine(UiKey::StatSize, sizeText, cjk), Vec2{panel.x + 24.0f, statY},
                      statSize, kDim);
    renderer.drawText(statLine(UiKey::StatShrink, shrinkLine(map.shrink, cjk), cjk),
                      Vec2{panel.x + 24.0f, statY + (cjk ? 24.0f : 20.0f)}, statSize, kDim);
}

} // namespace

void Menu::open(const ContentPack& pack, const std::string& leftId, const std::string& rightId,
                bool cjkFontAvailable) {
    pack_ = &pack;
    leftIndex_ = 0;
    rightIndex_ = 0;
    rosterIndex_ = 0;
    mapIndex_ = 0;
    confirmOpen_ = false;
    startRequested_ = false;
    beginRequested_ = false;
    backRequested_ = false;
    quitRequested_ = false;
    languageRequested_ = false;
    rosterRequested_ = false;
    mapsRequested_ = false;
    newMapRequested_ = false;
    editMapRequested_ = false;
    ffaRequested_ = false;
    cjkFontAvailable_ = cjkFontAvailable;

    const int count = static_cast<int>(pack.characters.size());
    if (count == 0) {
        return;
    }
    // 多球混战页的勾选状态：只在角色数量变了时重建，回菜单 / 打完一局回来都保留
    if (ffaSelected_.size() != pack.characters.size()) {
        ffaSelected_.assign(pack.characters.size(), 0);
    }
    rightIndex_ = count > 1 ? 1 : 0;

    for (int i = 0; i < count; ++i) {
        if (pack.characters[static_cast<std::size_t>(i)].id == leftId) {
            leftIndex_ = i;
        }
        if (pack.characters[static_cast<std::size_t>(i)].id == rightId) {
            rightIndex_ = i;
        }
    }
}

void Menu::update(Renderer& renderer, Page page) {
    if (pack_ == nullptr || pack_->characters.empty()) {
        return;
    }

    const Vec2 mouse = renderer.mousePosition();
    const bool clicked = renderer.wasMouseClicked();
    const float width = static_cast<float>(renderer.width());
    const float height = static_cast<float>(renderer.height());
    const int count = static_cast<int>(pack_->characters.size());

    if (page == Page::Select) {
        if (!clicked) {
            return;
        }
        const SelectLayout layout = selectLayoutFor(width, height, count);
        if (inside(layout.backButton, mouse)) {
            backRequested_ = true;
            return;
        }
        if (inside(layout.fightButton, mouse)) {
            beginRequested_ = true;
            return;
        }
        // 地图选择：左右循环，选中项和地图页共用同一个下标
        const int mapCount = static_cast<int>(pack_->maps.size());
        if (mapCount > 0) {
            if (mapIndex_ >= mapCount) {
                mapIndex_ = 0;
            }
            if (inside(layout.arenaPrev, mouse)) {
                mapIndex_ = (mapIndex_ + mapCount - 1) % mapCount;
                return;
            }
            if (inside(layout.arenaNext, mouse)) {
                mapIndex_ = (mapIndex_ + 1) % mapCount;
                return;
            }
        }
        for (int i = 0; i < count; ++i) {
            if (inside(tileRect(layout, layout.leftGrid, i), mouse)) {
                leftIndex_ = i;
                return;
            }
            if (inside(tileRect(layout, layout.rightGrid, i), mouse)) {
                rightIndex_ = i;
                return;
            }
        }
        return;
    }

    if (page == Page::Maps) {
        if (!clicked) {
            return;
        }
        const int itemCount = static_cast<int>(pack_->maps.size());
        const ListLayout layout = listLayoutFor(width, height, itemCount);
        const MapButtons buttons = mapButtonsFor(width, height);
        if (inside(layout.backButton, mouse)) {
            backRequested_ = true;
            return;
        }
        if (inside(buttons.newMap, mouse)) {
            newMapRequested_ = true;
            return;
        }
        const std::string& mapId = selectedMapId();
        if (!mapId.empty() && isCustomMapId(mapId) && inside(buttons.editMap, mouse)) {
            editMapRequested_ = true;
            return;
        }
        for (int i = 0; i < itemCount; ++i) {
            if (inside(listTileRect(layout, i), mouse)) {
                mapIndex_ = i;
                return;
            }
        }
        return;
    }

    if (page == Page::Roster) {
        if (!clicked) {
            return;
        }
        const ListLayout layout = listLayoutFor(width, height, count);
        if (inside(layout.backButton, mouse)) {
            backRequested_ = true;
            return;
        }
        for (int i = 0; i < count; ++i) {
            if (inside(listTileRect(layout, i), mouse)) {
                rosterIndex_ = i;
                return;
            }
        }
        return;
    }

    if (page == Page::Ffa) {
        if (!clicked) {
            return;
        }
        const FfaLayout layout = ffaLayoutFor(width, height, count);
        if (inside(layout.list.backButton, mouse)) {
            backRequested_ = true;
            return;
        }
        if (inside(layout.fightButton, mouse)) {
            // 不足 2 个：按钮本来就画成灰的，点了也不开
            if (ffaCount() >= 2) {
                beginRequested_ = true;
            }
            return;
        }
        // 地图条和选角页共用 mapIndex_
        const int mapCount = static_cast<int>(pack_->maps.size());
        if (mapCount > 0) {
            if (mapIndex_ >= mapCount) {
                mapIndex_ = 0;
            }
            if (inside(layout.arenaPrev, mouse)) {
                mapIndex_ = (mapIndex_ + mapCount - 1) % mapCount;
                return;
            }
            if (inside(layout.arenaNext, mouse)) {
                mapIndex_ = (mapIndex_ + 1) % mapCount;
                return;
            }
        }
        // 点格子 = 加入 / 移出；满 kMaxFighters 个以后不再加
        for (int i = 0; i < count; ++i) {
            if (!inside(listTileRect(layout.list, i), mouse)) {
                continue;
            }
            const std::size_t slot = static_cast<std::size_t>(i);
            if (ffaSelected_[slot] != 0) {
                ffaSelected_[slot] = 0;
            } else if (ffaCount() < kMaxFighters) {
                ffaSelected_[slot] = 1;
            }
            return;
        }
        return;
    }

    if (page == Page::Events) {
        if (!clicked) {
            return;
        }
        const EventsLayout layout = eventsLayoutFor(width, height);
        if (inside(layout.backButton, mouse)) {
            backRequested_ = true;
            return;
        }
        // 整行都能点：把开关做成行级热区，别逼着用户去点 32px 的小方块
        for (std::size_t i = 0; i < kHazardKindCount; ++i) {
            if (inside(layout.row[i], mouse)) {
                hazardSettings_.kindEnabled[i] = !hazardSettings_.kindEnabled[i];
                hazardChanged_ = true;
                return;
            }
        }
        if (inside(layout.minus, mouse)) {
            if (hazardSettings_.maxPerMatch > 0) {
                hazardSettings_.maxPerMatch -= 1;
                hazardChanged_ = true;
            }
            return;
        }
        if (inside(layout.plus, mouse)) {
            if (hazardSettings_.maxPerMatch < kHazardMaxPerMatchLimit) {
                hazardSettings_.maxPerMatch += 1;
                hazardChanged_ = true;
            }
            return;
        }
        if (inside(layout.intervalMinus, mouse)) {
            const int next = intervalStepDown(hazardSettings_.intervalSec);
            if (next != hazardSettings_.intervalSec) {
                hazardSettings_.intervalSec = next;
                hazardChanged_ = true;
            }
            return;
        }
        if (inside(layout.intervalPlus, mouse)) {
            const int next = intervalStepUp(hazardSettings_.intervalSec);
            if (next != hazardSettings_.intervalSec) {
                hazardSettings_.intervalSec = next;
                hazardChanged_ = true;
            }
            return;
        }
        return;
    }

    const MainLayout layout = mainLayoutFor(width, height);
    if (confirmOpen_) {
        if (renderer.wasKeyPressed(SDL_SCANCODE_ESCAPE)) {
            confirmOpen_ = false;
            return;
        }
        if (!clicked) {
            return;
        }
        if (inside(layout.yesButton, mouse)) {
            quitRequested_ = true;
            return;
        }
        if (inside(layout.noButton, mouse) || !inside(layout.dialog, mouse)) {
            confirmOpen_ = false;
        }
        return;
    }

    if (!clicked) {
        return;
    }
    if (inside(layout.startButton, mouse)) {
        startRequested_ = true;
        return;
    }
    if (inside(layout.ffaButton, mouse)) {
        ffaRequested_ = true;
        return;
    }
    if (inside(layout.rosterButton, mouse)) {
        rosterRequested_ = true;
        return;
    }
    if (inside(layout.mapsButton, mouse)) {
        mapsRequested_ = true;
        return;
    }
    if (inside(layout.eventsButton, mouse)) {
        eventsRequested_ = true;
        return;
    }
    if (inside(layout.quitButton, mouse)) {
        confirmOpen_ = true;
        return;
    }
    if (inside(layout.languageButton, mouse) && cjkFontAvailable_) {
        languageRequested_ = true;
    }
}

void Menu::draw(Renderer& renderer, AssetCache& assets, const std::string& contentRoot,
                bool chineseLabels, Page page) const {
    if (pack_ == nullptr || pack_->characters.empty()) {
        return;
    }

    const float width = static_cast<float>(renderer.width());
    const float height = static_cast<float>(renderer.height());
    const Vec2 mouse = renderer.mousePosition();
    const bool cjk = chineseLabels && cjkFontAvailable_;

    if (page == Page::Select) {
        const SelectLayout layout =
            selectLayoutFor(width, height, static_cast<int>(pack_->characters.size()));

        widgets::textAtCenterX(renderer, ui(UiKey::SelectTitle, cjk), width * 0.5f, 22.0f,
                               cjk ? 20 : 16, kText);

        drawPreviewPanel(renderer, assets, *pack_,
                         pack_->characters[static_cast<std::size_t>(leftIndex_)],
                         layout.leftPreview, layout.leftAvatar, layout.avatarRadius, kAccentLeft,
                         contentRoot, ui(UiKey::Player, cjk), cjk);
        drawPreviewPanel(renderer, assets, *pack_,
                         pack_->characters[static_cast<std::size_t>(rightIndex_)],
                         layout.rightPreview, layout.rightAvatar, layout.avatarRadius, kAccentRight,
                         contentRoot, ui(UiKey::Enemy, cjk), cjk);

        drawGrid(renderer, assets, *pack_, layout.leftGrid, layout, leftIndex_, kAccentLeft,
                 contentRoot, cjk, mouse);
        drawGrid(renderer, assets, *pack_, layout.rightGrid, layout, rightIndex_, kAccentRight,
                 contentRoot, cjk, mouse);

        // 地图选择条：缩略图 + 名字 + 尺寸/缩圈 + 左右箭头 + 序号
        drawArenaRow(renderer, *pack_, mapIndex_, layout.arenaPanel, layout.arenaPrev,
                     layout.arenaNext, layout.arenaThumb, mouse, cjk);

        widgets::button(renderer, layout.backButton, ui(UiKey::Back, cjk),
                        inside(layout.backButton, mouse));
        widgets::button(renderer, layout.fightButton, ui(UiKey::Fight, cjk),
                        inside(layout.fightButton, mouse));
        return;
    }

    if (page == Page::Maps) {
        const int count = static_cast<int>(pack_->maps.size());
        const ListLayout layout = listLayoutFor(width, height, count);
        if (count == 0) {
            widgets::button(renderer, layout.backButton, ui(UiKey::Back, cjk),
                            inside(layout.backButton, mouse));
            return;
        }
        widgets::textAtCenterX(renderer, ui(UiKey::MapsTitle, cjk), width * 0.5f, 22.0f,
                               cjk ? 20 : 16, kText);

        glass::drawCard(renderer, layout.list, glass::tint(kPanel, 170), listPanelStyle());
        for (int i = 0; i < count; ++i) {
            const Rect tile = listTileRect(layout, i);
            drawMapTile(renderer, pack_->maps[static_cast<std::size_t>(i)], tile, i == mapIndex_,
                        inside(tile, mouse), cjk);
        }

        drawMapDetail(renderer, pack_->maps[static_cast<std::size_t>(mapIndex_)], layout.detail,
                      cjk);

        // 右下角：新建地图；选中的是自建图时左边多一个编辑
        const MapButtons buttons = mapButtonsFor(width, height);
        widgets::button(renderer, buttons.newMap, ui(UiKey::NewMap, cjk),
                        inside(buttons.newMap, mouse));
        const std::string& mapId = selectedMapId();
        if (!mapId.empty() && isCustomMapId(mapId)) {
            widgets::button(renderer, buttons.editMap, ui(UiKey::EditMap, cjk),
                            inside(buttons.editMap, mouse));
        }

        widgets::button(renderer, layout.backButton, ui(UiKey::Back, cjk),
                        inside(layout.backButton, mouse));
        return;
    }

    if (page == Page::Roster) {
        const int count = static_cast<int>(pack_->characters.size());
        const ListLayout layout = listLayoutFor(width, height, count);
        widgets::textAtCenterX(renderer, ui(UiKey::RosterTitle, cjk), width * 0.5f, 22.0f,
                               cjk ? 20 : 16, kText);

        glass::drawCard(renderer, layout.list, glass::tint(kPanel, 170), listPanelStyle());
        for (int i = 0; i < count; ++i) {
            const Rect tile = listTileRect(layout, i);
            drawTile(renderer, assets, pack_->characters[static_cast<std::size_t>(i)], tile,
                     kAccentLeft, i == rosterIndex_, inside(tile, mouse), contentRoot, cjk);
        }

        drawRosterDetail(renderer, assets, *pack_,
                         pack_->characters[static_cast<std::size_t>(rosterIndex_)], layout.detail,
                         contentRoot, cjk);

        widgets::button(renderer, layout.backButton, ui(UiKey::Back, cjk),
                        inside(layout.backButton, mouse));
        return;
    }

    if (page == Page::Ffa) {
        const int count = static_cast<int>(pack_->characters.size());
        const FfaLayout layout = ffaLayoutFor(width, height, count);
        widgets::textAtCenterX(renderer, ui(UiKey::FfaTitle, cjk), width * 0.5f, 22.0f,
                               cjk ? 20 : 16, kText);

        glass::drawCard(renderer, layout.list.list, glass::tint(kPanel, 170), listPanelStyle());
        for (int i = 0; i < count; ++i) {
            const Rect tile = listTileRect(layout.list, i);
            const bool picked = ffaSelected_[static_cast<std::size_t>(i)] != 0;
            drawTile(renderer, assets, pack_->characters[static_cast<std::size_t>(i)], tile,
                     kAccentLeft, picked, inside(tile, mouse), contentRoot, cjk);
        }

        // 右边：提示 + 已选名单（顺序就是开打后的球序号 P1..Pn）
        glass::drawCard(renderer, layout.list.detail, glass::tint(kPanel, 170), listPanelStyle());
        const int smallSize = cjk ? 14 : 8;
        renderer.drawText(ui(UiKey::FfaHint, cjk),
                          Vec2{layout.list.detail.x + 18.0f, layout.list.detail.y + 16.0f},
                          smallSize, kDim);
        const std::string pickedText =
            std::to_string(ffaCount()) + " / " + std::to_string(kMaxFighters);
        renderer.drawText(pickedText,
                          Vec2{layout.list.detail.right() - 18.0f -
                                   static_cast<float>(renderer.measureText(pickedText, 16)),
                               layout.list.detail.y + 12.0f},
                          16, kText);

        int pickedNumber = 0;
        float lineY = layout.list.detail.y + 46.0f;
        for (int i = 0; i < count; ++i) {
            if (ffaSelected_[static_cast<std::size_t>(i)] == 0) {
                continue;
            }
            ++pickedNumber;
            const std::string line =
                "P" + std::to_string(pickedNumber) + "   " +
                characterLabel(pack_->characters[static_cast<std::size_t>(i)], cjk);
            renderer.drawText(line, Vec2{layout.list.detail.x + 18.0f, lineY}, 16, kText);
            lineY += 28.0f;
        }

        drawArenaRow(renderer, *pack_, mapIndex_, layout.arenaPanel, layout.arenaPrev,
                     layout.arenaNext, layout.arenaThumb, mouse, cjk);

        widgets::button(renderer, layout.list.backButton, ui(UiKey::Back, cjk),
                        inside(layout.list.backButton, mouse));
        const bool ready = ffaCount() >= 2;
        widgets::button(renderer, layout.fightButton, ui(UiKey::Fight, cjk),
                        ready && inside(layout.fightButton, mouse), false, ready ? kText : kDim);
        return;
    }

    if (page == Page::Events) {
        const EventsLayout layout = eventsLayoutFor(width, height);
        widgets::textAtCenterX(renderer, ui(UiKey::EventsTitle, cjk), width * 0.5f, 54.0f,
                               cjk ? 20 : 16, kText);
        glass::drawCard(renderer, layout.panel, glass::tint(kPanel, 170), listPanelStyle());

        for (std::size_t i = 0; i < kHazardKindCount; ++i) {
            const bool hot = inside(layout.row[i], mouse);
            if (hot) {
                renderer.drawRect(layout.row[i], Rgba{255, 255, 255, 14});
            }
            const bool on = hazardSettings_.kindEnabled[i];
            const std::string label = ui(hazardKindKey(static_cast<HazardKind>(i)), cjk);
            renderer.drawText(label,
                              Vec2{layout.row[i].x + 14.0f,
                                   layout.row[i].center().y - (cjk ? 10.0f : 8.0f)},
                              16, on ? kText : kDim);

            glass::Style style = widgets::buttonStyle(hot, false);
            style.radius = 9.0f;
            glass::drawCard(renderer, layout.toggle[i],
                            on ? glass::tint(kAccent, 205) : glass::tint(kButtonIdle, 215), style);
            if (on) {
                // 勾：两条短线，省得为一个对勾再引一套几何
                const Vec2 a{layout.toggle[i].x + 8.0f, layout.toggle[i].center().y};
                const Vec2 b{layout.toggle[i].center().x - 1.0f, layout.toggle[i].bottom() - 9.0f};
                const Vec2 c{layout.toggle[i].right() - 7.0f, layout.toggle[i].y + 9.0f};
                renderer.drawLine(a, b, 3.0f, Rgba{34, 24, 12, 255});
                renderer.drawLine(b, c, 3.0f, Rgba{34, 24, 12, 255});
            }
        }

        // 每局数量：[-] 数字 [+]；0 显示 UNLIMITED
        drawStepper(renderer, layout.countRow, layout.minus, layout.plus,
                    ui(UiKey::PerMatch, cjk), perMatchText(hazardSettings_.maxPerMatch, cjk),
                    hazardSettings_.maxPerMatch <= 0, mouse, cjk);
        // 间隔：[-] 秒数 [+]；0 显示 AUTO（按内容模板自己的节奏刷）
        drawStepper(renderer, layout.intervalRow, layout.intervalMinus, layout.intervalPlus,
                    ui(UiKey::Interval, cjk), intervalText(hazardSettings_.intervalSec, cjk),
                    hazardSettings_.intervalSec <= 0, mouse, cjk);

        renderer.drawText(ui(UiKey::EventsHint, cjk), Vec2{layout.hint.x + 2.0f, layout.hint.y},
                          16, kDim);

        widgets::button(renderer, layout.backButton, ui(UiKey::Back, cjk),
                        inside(layout.backButton, mouse));
        return;
    }

    const MainLayout layout = mainLayoutFor(width, height);
    // 标题 4×8px、副标题 2×8px：像素字体按 8 的倍数设计，非整数倍（如 12）会被重采样发糊
    widgets::textAtCenterX(renderer, ui(UiKey::Title, cjk), width * 0.5f, 34.0f, cjk ? 34 : 32,
                           kText);
    widgets::textAtCenterX(renderer, ui(UiKey::Subtitle, cjk), width * 0.5f, 98.0f,
                           cjk ? 18 : 16, kDim);

    widgets::button(renderer, layout.startButton, ui(UiKey::StartGame, cjk),
                    inside(layout.startButton, mouse));
    widgets::button(renderer, layout.ffaButton, ui(UiKey::FreeForAll, cjk),
                    inside(layout.ffaButton, mouse));
    widgets::button(renderer, layout.rosterButton, ui(UiKey::ViewCharacters, cjk),
                    inside(layout.rosterButton, mouse));
    widgets::button(renderer, layout.mapsButton, ui(UiKey::ViewMaps, cjk),
                    inside(layout.mapsButton, mouse));
    widgets::button(renderer, layout.eventsButton, ui(UiKey::ViewEvents, cjk),
                    inside(layout.eventsButton, mouse));
    widgets::button(renderer, layout.quitButton, ui(UiKey::QuitGame, cjk),
                    inside(layout.quitButton, mouse), true, kDim);

    drawLanguageButton(renderer, layout.languageButton, mouse, cjk, cjkFontAvailable_);

    if (confirmOpen_) {
        widgets::confirmDialog(renderer, layout.dialog, layout.yesButton, layout.noButton,
                               ui(UiKey::QuitConfirm, cjk), cjk, mouse);
    }
}

Rgba Menu::background() const { return kBackground; }

bool Menu::wantsStart() const { return startRequested_; }
bool Menu::wantsRoster() const { return rosterRequested_; }
bool Menu::wantsMaps() const { return mapsRequested_; }
bool Menu::wantsEvents() const { return eventsRequested_; }
bool Menu::wantsFfa() const { return ffaRequested_; }
bool Menu::wantsBegin() const { return beginRequested_; }
bool Menu::wantsBack() const { return backRequested_; }
bool Menu::wantsQuit() const { return quitRequested_; }
bool Menu::wantsNewMap() const { return newMapRequested_; }
bool Menu::wantsEditMap() const { return editMapRequested_; }
bool Menu::wantsLanguageToggle() const { return languageRequested_; }

void Menu::clearRequests() {
    startRequested_ = false;
    rosterRequested_ = false;
    mapsRequested_ = false;
    eventsRequested_ = false;
    ffaRequested_ = false;
    beginRequested_ = false;
    backRequested_ = false;
    quitRequested_ = false;
    languageRequested_ = false;
    newMapRequested_ = false;
    editMapRequested_ = false;
}

const std::string& Menu::leftId() const {
    static const std::string empty;
    if (pack_ == nullptr || pack_->characters.empty()) {
        return empty;
    }
    return pack_->characters[static_cast<std::size_t>(leftIndex_)].id;
}

const std::string& Menu::rightId() const {
    static const std::string empty;
    if (pack_ == nullptr || pack_->characters.empty()) {
        return empty;
    }
    return pack_->characters[static_cast<std::size_t>(rightIndex_)].id;
}

const std::string& Menu::selectedMapId() const {
    static const std::string empty;
    if (pack_ == nullptr || pack_->maps.empty()) {
        return empty;
    }
    return pack_->maps[static_cast<std::size_t>(mapIndex_)].id;
}

const std::vector<char>& Menu::ffaSelected() const { return ffaSelected_; }

int Menu::ffaCount() const {
    int total = 0;
    for (char picked : ffaSelected_) {
        if (picked != 0) {
            ++total;
        }
    }
    return total;
}

void Menu::setHazardSettings(const HazardSettings& settings) {
    hazardSettings_ = settings;
    hazardChanged_ = false;
}

const HazardSettings& Menu::hazardSettings() const { return hazardSettings_; }

bool Menu::wantsHazardChange() const { return hazardChanged_; }

void Menu::clearHazardChange() { hazardChanged_ = false; }

void Menu::selectMap(const std::string& id) {
    if (pack_ == nullptr) {
        return;
    }
    for (std::size_t i = 0; i < pack_->maps.size(); ++i) {
        if (pack_->maps[i].id == id) {
            mapIndex_ = static_cast<int>(i);
            return;
        }
    }
}

} // namespace orbduel
