// 主菜单与选角页的实现：布局 → 命中检测 → 绘制，全部集中在这里。
// 每个页面只有一份布局函数（mainLayoutFor / selectLayoutFor），update() 与 draw() 共用，
// 避免"看到的位置"和"能点的位置"不一致。

#include "orbduel/game/Menu.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "BodyShape.hpp"
#include "Names.hpp"
#include "UiText.hpp"

namespace orbduel {
namespace {

constexpr Rgba kBackground{10, 11, 16, 255};
constexpr Rgba kPanel{22, 25, 36, 235};
constexpr Rgba kPanelEdge{70, 85, 130, 255};
constexpr Rgba kText{235, 240, 255, 255};
constexpr Rgba kDim{150, 160, 190, 255};
constexpr Rgba kAccentLeft{255, 130, 60, 255};
constexpr Rgba kAccentRight{90, 160, 255, 255};
constexpr Rgba kButtonIdle{34, 39, 56, 255};
constexpr Rgba kButtonHot{56, 66, 96, 255};
// 危险按钮（QUIT GAME / 确认退出的 YES）悬停时用红色，和普通按钮区分开
constexpr Rgba kDangerHot{158, 46, 52, 255};
constexpr Rgba kDangerEdge{214, 92, 92, 255};
constexpr Rgba kConfirmMask{6, 7, 12, 200};
// 地图缩略图：障碍物用中性灰蓝，缩圈后范围用暗红，和场地墙色区分开
constexpr Rgba kObstacleFill{74, 82, 112, 255};
constexpr Rgba kShrinkRing{200, 110, 110, 180};

bool inside(Rect rect, Vec2 point) {
    return point.x >= rect.x && point.x <= rect.right() &&
           point.y >= rect.y && point.y <= rect.bottom();
}

struct MainLayout {
    Rect startButton;
    Rect rosterButton;
    Rect mapsButton;
    Rect quitButton;
    Rect languageButton;
    Rect dialog;
    Rect yesButton;
    Rect noButton;
};

// 选角页：上方左右两块预览、下方左右两个五列网格、左下 BACK、右下 FIGHT。
struct SelectLayout {
    Rect leftPreview;
    Rect rightPreview;
    Rect leftGrid;
    Rect rightGrid;
    Rect backButton;
    Rect fightButton;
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
    const float stackHeight = buttonHeight * 4.0f + buttonGap * 3.0f;
    const float startY = height * 0.5f - stackHeight * 0.5f;
    const float left = width * 0.5f - buttonWidth * 0.5f;
    l.startButton = Rect{left, startY, buttonWidth, buttonHeight};
    l.rosterButton = Rect{left, startY + buttonHeight + buttonGap, buttonWidth, buttonHeight};
    l.mapsButton = Rect{left, startY + (buttonHeight + buttonGap) * 2.0f, buttonWidth, buttonHeight};
    l.quitButton = Rect{left, startY + (buttonHeight + buttonGap) * 3.0f, buttonWidth, buttonHeight};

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

void drawCentered(Renderer& renderer, const std::string& text, float centerX, float y,
                  int fontSize, Rgba color) {
    const int width = renderer.measureText(text, fontSize);
    renderer.drawText(text, Vec2{centerX - static_cast<float>(width) * 0.5f, y}, fontSize, color);
}

// danger=true 的按钮悬停时变红底白字（退出类操作）；普通按钮只变亮，不换色系
void drawButton(Renderer& renderer, Rect box, const std::string& label, Rgba textColor, bool hot,
                bool danger = false) {
    const bool dangerHot = danger && hot;

    Rgba fill = kButtonIdle;
    if (dangerHot) {
        fill = kDangerHot;
    } else if (hot) {
        fill = kButtonHot;
    }
    renderer.drawRect(box, fill);

    Rgba edge = kPanelEdge;
    if (dangerHot) {
        edge = kDangerEdge;
    }
    renderer.drawRectLines(box, 1.0f, edge);

    Rgba labelColor = textColor;
    if (dangerHot) {
        labelColor = kText;
    }
    const int width = renderer.measureText(label, 16);
    renderer.drawText(label,
                      Vec2{box.center().x - static_cast<float>(width) * 0.5f, box.center().y - 8.0f},
                      16, labelColor);
}

std::string numberText(float value, int decimals) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, static_cast<double>(value));
    return std::string(buffer);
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
    renderer.drawRect(box, fill);
    renderer.drawRectLines(box, 1.0f, kPanelEdge);

    if (!fontAvailable) {
        const std::string hint = ui(UiKey::NoCjkFont, false);
        const int hintWidth = renderer.measureText(hint, 8);
        renderer.drawText(hint,
                          Vec2{box.center().x - static_cast<float>(hintWidth) * 0.5f,
                               box.center().y - 4.0f},
                          8, kDim);
        return;
    }

    const std::string label = ui(UiKey::ToggleToZh, cjk);
    const int size = cjk ? 14 : 16;
    const int labelWidth = renderer.measureText(label, size);
    renderer.drawText(label,
                      Vec2{box.center().x - static_cast<float>(labelWidth) * 0.5f,
                           box.center().y - static_cast<float>(size) * 0.55f},
                      size, kText);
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

// 选角页上方那块：当前所选的大头像 + 名字 + 属性 + 技能
void drawPreviewPanel(Renderer& renderer, AssetCache& assets, const ContentPack& pack,
                      const CharacterDef& def, Rect panel, Vec2 avatar, float avatarRadius,
                      Rgba accent, const std::string& contentRoot, const std::string& slot, bool cjk) {
    renderer.drawRect(panel, kPanel);
    renderer.drawRectLines(panel, 2.0f, accent);

    drawCentered(renderer, slot, panel.center().x, panel.y + 14.0f, cjk ? 14 : 8, accent);
    drawFighterBody(renderer, assets, def, avatar, avatarRadius, contentRoot, accent);
    drawCentered(renderer, characterLabel(def, cjk), panel.center().x, panel.y + 134.0f, 16, kText);

    // 中文 14 号字的实际行高约 19px（换算进面），4 行要 80px，所以面板给到 272
    const float statY = panel.y + 162.0f;
    const float statX = panel.x + 24.0f;
    const int statSize = cjk ? 14 : 8;
    const float statStep = cjk ? 21.0f : 20.0f;
    renderer.drawText(statLine(UiKey::StatHp, numberText(def.stats.maxHp, 0), cjk),
                      Vec2{statX, statY}, statSize, kDim);
    renderer.drawText(statLine(UiKey::StatMass, numberText(def.stats.mass, 2), cjk),
                      Vec2{statX, statY + statStep}, statSize, kDim);
    renderer.drawText(statLine(UiKey::StatSpeed, numberText(def.stats.startSpeed, 0), cjk),
                      Vec2{statX, statY + statStep * 2.0f}, statSize, kDim);
    renderer.drawText(statLine(UiKey::StatSkill, skillLine(pack, def, cjk), cjk),
                      Vec2{statX, statY + statStep * 3.0f + 4.0f}, statSize, kDim);
}

// 网格里的一格：小头像 + 名字；选中的那格描所属一侧的颜色
void drawTile(Renderer& renderer, AssetCache& assets, const CharacterDef& def, Rect tile,
              Rgba accent, bool selected, bool hot, const std::string& contentRoot, bool cjk) {
    renderer.drawRect(tile, hot ? kButtonHot : kButtonIdle);
    if (selected) {
        renderer.drawRectLines(tile, 2.0f, accent);
    } else {
        renderer.drawRectLines(tile, 1.0f, kPanelEdge);
    }

    const float nameBand = 18.0f;
    const float bodyBand = tile.h - nameBand - 6.0f;
    const float radius = std::min(24.0f, bodyBand * 0.5f);
    const Vec2 center{tile.center().x, tile.y + 6.0f + bodyBand * 0.5f};
    drawFighterBody(renderer, assets, def, center, radius, contentRoot, accent);

    const int nameSize = cjk ? 14 : 8;
    const std::string name = characterLabel(def, cjk);
    const int nameWidth = renderer.measureText(name, nameSize);
    renderer.drawText(name,
                      Vec2{tile.center().x - static_cast<float>(nameWidth) * 0.5f,
                           tile.bottom() - nameBand + 2.0f},
                      nameSize, kText);
}

void drawGrid(Renderer& renderer, AssetCache& assets, const ContentPack& pack, Rect grid,
              const SelectLayout& layout, int selected, Rgba accent, const std::string& contentRoot,
              bool cjk, Vec2 mouse) {
    renderer.drawRect(grid, kPanel);
    renderer.drawRectLines(grid, 1.0f, kPanelEdge);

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
    renderer.drawRect(panel, kPanel);
    renderer.drawRectLines(panel, 2.0f, kPanelEdge);

    drawFighterBody(renderer, assets, def, Vec2{panel.x + 126.0f, panel.y + 132.0f}, 76.0f,
                    contentRoot, kPanelEdge);

    const float textX = panel.x + 280.0f;
    renderer.drawText(characterLabel(def, cjk), Vec2{textX, panel.y + 54.0f}, cjk ? 26 : 16, kText);

    const int statSize = cjk ? 14 : 8;
    const float statY = panel.y + 104.0f;
    renderer.drawText(statLine(UiKey::StatHp, numberText(def.stats.maxHp, 0), cjk),
                      Vec2{textX, statY}, statSize, kDim);
    renderer.drawText(statLine(UiKey::StatMass, numberText(def.stats.mass, 2), cjk),
                      Vec2{textX, statY + 22.0f}, statSize, kDim);
    renderer.drawText(statLine(UiKey::StatSpeed, numberText(def.stats.startSpeed, 0), cjk),
                      Vec2{textX, statY + 44.0f}, statSize, kDim);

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
    renderer.drawRect(tile, hot ? kButtonHot : kButtonIdle);
    if (selected) {
        renderer.drawRectLines(tile, 2.0f, kAccentLeft);
    } else {
        renderer.drawRectLines(tile, 1.0f, kPanelEdge);
    }

    const float nameBand = 18.0f;
    drawMapThumb(renderer, map, Rect{tile.x + 4.0f, tile.y + 4.0f, tile.w - 8.0f,
                                     tile.h - nameBand - 8.0f},
                 false);

    const int nameSize = cjk ? 14 : 8;
    const std::string name = mapLabel(map, cjk);
    const int nameWidth = renderer.measureText(name, nameSize);
    renderer.drawText(name,
                      Vec2{tile.center().x - static_cast<float>(nameWidth) * 0.5f,
                           tile.bottom() - nameBand + 2.0f},
                      nameSize, kText);
}

// 地图页右边：名字 + 缩略图 + 尺寸 / 缩圈节奏
void drawMapDetail(Renderer& renderer, const MapDef& map, Rect panel, bool cjk) {
    renderer.drawRect(panel, kPanel);
    renderer.drawRectLines(panel, 2.0f, kPanelEdge);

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
    cjkFontAvailable_ = cjkFontAvailable;

    const int count = static_cast<int>(pack.characters.size());
    if (count == 0) {
        return;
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

    if (page == Page::Roster || page == Page::Maps) {
        if (!clicked) {
            return;
        }
        int itemCount = static_cast<int>(pack_->maps.size());
        if (page == Page::Roster) {
            itemCount = count;
        }
        const ListLayout layout = listLayoutFor(width, height, itemCount);
        if (inside(layout.backButton, mouse)) {
            backRequested_ = true;
            return;
        }
        for (int i = 0; i < itemCount; ++i) {
            if (!inside(listTileRect(layout, i), mouse)) {
                continue;
            }
            if (page == Page::Roster) {
                rosterIndex_ = i;
            } else {
                mapIndex_ = i;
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
    if (inside(layout.rosterButton, mouse)) {
        rosterRequested_ = true;
        return;
    }
    if (inside(layout.mapsButton, mouse)) {
        mapsRequested_ = true;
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

        drawCentered(renderer, ui(UiKey::SelectTitle, cjk), width * 0.5f, 22.0f, cjk ? 20 : 16,
                     kText);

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

        drawButton(renderer, layout.backButton, ui(UiKey::Back, cjk), kText,
                   inside(layout.backButton, mouse));
        drawButton(renderer, layout.fightButton, ui(UiKey::Fight, cjk), kText,
                   inside(layout.fightButton, mouse));
        return;
    }

    if (page == Page::Maps) {
        const int count = static_cast<int>(pack_->maps.size());
        const ListLayout layout = listLayoutFor(width, height, count);
        drawCentered(renderer, ui(UiKey::MapsTitle, cjk), width * 0.5f, 22.0f, cjk ? 20 : 16,
                     kText);

        renderer.drawRect(layout.list, kPanel);
        renderer.drawRectLines(layout.list, 1.0f, kPanelEdge);
        for (int i = 0; i < count; ++i) {
            const Rect tile = listTileRect(layout, i);
            drawMapTile(renderer, pack_->maps[static_cast<std::size_t>(i)], tile, i == mapIndex_,
                        inside(tile, mouse), cjk);
        }

        drawMapDetail(renderer, pack_->maps[static_cast<std::size_t>(mapIndex_)], layout.detail,
                      cjk);

        drawButton(renderer, layout.backButton, ui(UiKey::Back, cjk), kText,
                   inside(layout.backButton, mouse));
        return;
    }

    if (page == Page::Roster) {
        const int count = static_cast<int>(pack_->characters.size());
        const ListLayout layout = listLayoutFor(width, height, count);
        drawCentered(renderer, ui(UiKey::RosterTitle, cjk), width * 0.5f, 22.0f, cjk ? 20 : 16,
                     kText);

        renderer.drawRect(layout.list, kPanel);
        renderer.drawRectLines(layout.list, 1.0f, kPanelEdge);
        for (int i = 0; i < count; ++i) {
            const Rect tile = listTileRect(layout, i);
            drawTile(renderer, assets, pack_->characters[static_cast<std::size_t>(i)], tile,
                     kAccentLeft, i == rosterIndex_, inside(tile, mouse), contentRoot, cjk);
        }

        drawRosterDetail(renderer, assets, *pack_,
                         pack_->characters[static_cast<std::size_t>(rosterIndex_)], layout.detail,
                         contentRoot, cjk);

        drawButton(renderer, layout.backButton, ui(UiKey::Back, cjk), kText,
                   inside(layout.backButton, mouse));
        return;
    }

    const MainLayout layout = mainLayoutFor(width, height);
    drawCentered(renderer, ui(UiKey::Title, cjk), width * 0.5f, 40.0f, cjk ? 28 : 24, kText);
    drawCentered(renderer, ui(UiKey::Subtitle, cjk), width * 0.5f, 92.0f, cjk ? 14 : 8, kDim);

    drawButton(renderer, layout.startButton, ui(UiKey::StartGame, cjk), kText,
               inside(layout.startButton, mouse));
    drawButton(renderer, layout.rosterButton, ui(UiKey::ViewCharacters, cjk), kText,
               inside(layout.rosterButton, mouse));
    drawButton(renderer, layout.mapsButton, ui(UiKey::ViewMaps, cjk), kText,
               inside(layout.mapsButton, mouse));
    drawButton(renderer, layout.quitButton, ui(UiKey::QuitGame, cjk), kDim,
               inside(layout.quitButton, mouse), true);

    drawLanguageButton(renderer, layout.languageButton, mouse, cjk, cjkFontAvailable_);

    if (confirmOpen_) {
        renderer.drawRect(Rect{0.0f, 0.0f, width, height}, kConfirmMask);
        renderer.drawRect(layout.dialog, kPanel);
        renderer.drawRectLines(layout.dialog, 2.0f, kPanelEdge);
        drawCentered(renderer, ui(UiKey::QuitConfirm, cjk), layout.dialog.center().x,
                     layout.dialog.y + 34.0f, 16, kText);
        drawButton(renderer, layout.yesButton, ui(UiKey::Yes, cjk), kText,
                   inside(layout.yesButton, mouse), true);
        drawButton(renderer, layout.noButton, ui(UiKey::No, cjk), kText,
                   inside(layout.noButton, mouse));
    }
}

Rgba Menu::background() const { return kBackground; }

bool Menu::wantsStart() const { return startRequested_; }
bool Menu::wantsRoster() const { return rosterRequested_; }
bool Menu::wantsMaps() const { return mapsRequested_; }
bool Menu::wantsBegin() const { return beginRequested_; }
bool Menu::wantsBack() const { return backRequested_; }
bool Menu::wantsQuit() const { return quitRequested_; }
bool Menu::wantsLanguageToggle() const { return languageRequested_; }

void Menu::clearRequests() {
    startRequested_ = false;
    rosterRequested_ = false;
    mapsRequested_ = false;
    beginRequested_ = false;
    backRequested_ = false;
    quitRequested_ = false;
    languageRequested_ = false;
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

} // namespace orbduel
