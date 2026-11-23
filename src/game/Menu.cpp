// 主菜单与选角页的实现：布局 → 命中检测 → 绘制，全部集中在这里。
// 每个页面只有一份布局函数（mainLayoutFor / selectLayoutFor），update() 与 draw() 共用，
// 避免"看到的位置"和"能点的位置"不一致。

#include "orbduel/game/Menu.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "BodyShape.hpp"
#include "BettingScreen.hpp"
#include "FighterPreview.hpp"
#include "Names.hpp"
#include "orbduel/bet/Odds.hpp"
#include "orbduel/content/MapWriter.hpp"
#include "orbduel/match/Limits.hpp"
#include "render/ui/GlassCard.hpp"
#include "render/ui/UiText.hpp"
#include "render/ui/Widgets.hpp"

namespace orbduel {

using widgets::inside;

namespace {

// 竞猜面板的四档注额（设计稿 §2 的赛前面板）。改档位改这里。
constexpr float kBetStakeSteps[4] = {10.0f, 50.0f, 100.0f, 200.0f};

struct MainLayout {
    Rect startButton;
    Rect bettingButton;
    Rect ffaButton;
    Rect teamsButton;
    Rect rosterButton;
    Rect mapsButton;
    Rect settingsButton;
    Rect quitButton;
    Rect languageButton;
    Rect soundButton;
    Rect bgmButton;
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
    // 8 个按钮（加了竞猜）：高度 52→48、间距 14→12，才不顶到上面的副标题
    const float buttonHeight = 48.0f;
    const float buttonGap = 12.0f;
    constexpr int kButtonCount = 8;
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
    l.bettingButton = slot(1);
    l.ffaButton = slot(2);
    l.teamsButton = slot(3);
    l.rosterButton = slot(4);
    l.mapsButton = slot(5);
    l.settingsButton = slot(6);
    l.quitButton = slot(7);

    // 右上角语言按钮：单个循环，点一下在中/英之间切
    const float languageWidth = 118.0f;
    const float languageHeight = 34.0f;
    l.languageButton = Rect{width - 20.0f - languageWidth, 20.0f, languageWidth, languageHeight};

    // 音量按钮排在语言按钮左边，同一行：点一下循环 OFF/33/66/100。
    // 宽度按最长文案留够：「SOUND 100%」= 10 个字符 × 16px（像素字体 1 em 一个字符）
    const float soundWidth = 180.0f;
    l.soundButton = Rect{l.languageButton.x - 10.0f - soundWidth, 20.0f, soundWidth,
                         languageHeight};
    // 音效设置已并进 SETTINGS 页，右上角只留音量与 BGM 两个快捷开关
    // BGM 总开关放在语言按钮下面：和试听页顶栏那颗是同一个状态
    l.bgmButton = Rect{l.languageButton.x, l.languageButton.bottom() + 8.0f, languageWidth,
                       languageHeight};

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

// 设置页顶部三个页签（随机事件 / 对局 / 音效）：内容直接复用 Events / MatchRules /
// SoundLab 三页，只换标题。
struct SettingsTabs {
    Rect events;
    Rect match;
    Rect sound;
};

SettingsTabs settingsTabsFor(float width) {
    SettingsTabs t;
    const float tabWidth = 160.0f;
    const float tabHeight = 34.0f;
    const float y = 8.0f;
    t.events = Rect{width * 0.5f - tabWidth * 1.5f - 12.0f, y, tabWidth, tabHeight};
    t.match = Rect{width * 0.5f - tabWidth * 0.5f, y, tabWidth, tabHeight};
    t.sound = Rect{width * 0.5f + tabWidth * 0.5f + 12.0f, y, tabWidth, tabHeight};
    return t;
}

void drawSettingsTabs(Renderer& renderer, float width, int activeTab, Vec2 mouse, bool cjk) {
    const SettingsTabs tabs = settingsTabsFor(width);
    const Rect rects[3] = {tabs.events, tabs.match, tabs.sound};
    const UiKey labels[3] = {UiKey::ViewEvents, UiKey::Match, UiKey::Sound};
    for (int i = 0; i < 3; ++i) {
        const bool hot = inside(rects[i], mouse);
        const bool active = i == activeTab;
        Rgba fill = kButtonIdle;
        if (active) {
            fill = kActive;
        } else if (hot) {
            fill = kButtonHot;
        }
        widgets::buttonCard(renderer, rects[i], fill, hot, false);
        widgets::textIn(renderer, rects[i], ui(labels[i], cjk), 16, active ? kText : kDim);
    }
}

// 对局规则页（设置页的 MATCH 页签）：终结方式二选一 —— 地图缩圈 / 全图毒物。
struct MatchRulesLayout {
    Rect panel;
    Rect shrink;
    Rect toxic;
    Rect back;
};

MatchRulesLayout matchRulesLayoutFor(float width, float height) {
    MatchRulesLayout l;
    const float panelWidth = 640.0f;
    l.panel = Rect{width * 0.5f - panelWidth * 0.5f, 150.0f, panelWidth, 250.0f};
    l.shrink = Rect{l.panel.x + 40.0f, l.panel.y + 110.0f, 250.0f, 56.0f};
    l.toxic = Rect{l.panel.right() - 290.0f, l.panel.y + 110.0f, 250.0f, 56.0f};
    l.back = Rect{40.0f, height - 24.0f - 48.0f, 170.0f, 48.0f};
    return l;
}

void drawMatchRules(Renderer& renderer, float width, float height, bool poison, Vec2 mouse,
                    bool cjk) {
    const MatchRulesLayout layout = matchRulesLayoutFor(width, height);
    glass::Style panelStyle;
    panelStyle.radius = 12.0f;
    panelStyle.edgeThickness = 2.0f;
    panelStyle.edge = glass::tint(kPanelEdge, 160);
    glass::drawCard(renderer, layout.panel, glass::tint(kPanel, 200), panelStyle);
    widgets::textAtCenterX(renderer, ui(UiKey::Match, cjk), width * 0.5f,
                           layout.panel.y + 30.0f, cjk ? 20 : 16, kText);
    const Rect rects[2] = {layout.shrink, layout.toxic};
    const UiKey keys[2] = {UiKey::Shrink, UiKey::Toxic};
    for (int i = 0; i < 2; ++i) {
        const bool active = (i == 1) == poison;
        const bool hot = inside(rects[i], mouse);
        widgets::buttonCard(renderer, rects[i], active ? kActive : (hot ? kButtonHot : kButtonIdle),
                            hot, false);
        widgets::textIn(renderer, rects[i], ui(keys[i], cjk), 18, active ? kText : kDim);
    }
    widgets::button(renderer, layout.back, ui(UiKey::Back, cjk), inside(layout.back, mouse));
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

Rect tileRect(const SelectLayout& layout, Rect grid, int index) {    const int column = index % layout.columns;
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

// 音效试听页：顶部一排音量 / BGM，左边目录列表，右边文件列表（两列 × 10 行，翻页），左下 BACK。
// 内容包里的音频有七百多段，一屏放不下，所以必须分页；目录先分组，找起来不用翻几十页。
constexpr int kSoundRows = 10;
constexpr int kSoundColumns = 2;
constexpr int kSoundPerPage = kSoundRows * kSoundColumns;
// 目录 Rect 的上限：正常一屏排 14 行就够；内容包里目录多了就把行高压小、最多列 kSoundDirSlots 个，
// 数组按上限开，绝不能按「一屏行数」开 —— 越界会直接写坏后面的布局。
constexpr int kSoundDirSlots = 32;
constexpr float kSoundDirMinRow = 18.0f;

// 绑定槽位的显示文案，顺序 = 槽位顺序（Game 的绑定表 / sound_map 键按同一顺序排）。
constexpr UiKey kSfxSlotLabels[kSfxSlotCount] = {
    UiKey::SfxHitLight,    UiKey::SfxHitHeavy,     UiKey::SfxWall,
    UiKey::SfxSkillImpact, UiKey::SfxSkillBurst,   UiKey::SfxKo,
    UiKey::SfxRoundStart,  UiKey::SfxRoundWin,     UiKey::SfxRoundLose,
    UiKey::SfxUiClick,     UiKey::SfxUiPage,       UiKey::SfxObstacleCrush,
    UiKey::SfxSkillCast,   UiKey::SfxUiSelect,     UiKey::SfxCharSelect,
    UiKey::SfxDamage,
};

struct SoundLayout {
    Rect dirPanel;
    Rect slotPanel;
    Rect filePanel;
    Rect dirRow[kSoundDirSlots];
    int dirRowCount = 0;
    Rect slotRow[kSfxSlotCount];
    Rect bindButton;
    Rect clearButton;
    Rect fileRow[kSoundPerPage];
    Rect prev;
    Rect next;
    Rect back;
    Rect volumeMinus;
    Rect volumePlus;
    Rect volumeLabel;
    Rect bgmToggle;
    Rect bgmMenu;
    Rect bgmMatch;
    Rect bgmOff;
};

SoundLayout soundLayoutFor(float width, float height, int dirCount) {
    SoundLayout l;
    const float margin = 40.0f;
    const float barY = 46.0f;
    const float barHeight = 34.0f;

    // 音量：[-] 当前值 [+]
    l.volumeMinus = Rect{margin, barY, 36.0f, barHeight};
    l.volumeLabel = Rect{margin + 40.0f, barY, 150.0f, barHeight};
    l.volumePlus = Rect{l.volumeLabel.right() + 6.0f, barY, 36.0f, barHeight};

    // BGM 试听贴右边：三颗等宽按钮，从右往左排；它们左边是 BGM 总开关
    const float bgmWidth = 150.0f;
    l.bgmOff = Rect{width - margin - bgmWidth, barY, bgmWidth, barHeight};
    l.bgmMatch = Rect{l.bgmOff.x - 8.0f - bgmWidth, barY, bgmWidth, barHeight};
    l.bgmMenu = Rect{l.bgmMatch.x - 8.0f - bgmWidth, barY, bgmWidth, barHeight};
    l.bgmToggle = Rect{l.bgmMenu.x - 8.0f - 126.0f, barY, 126.0f, barHeight};

    const float top = barY + barHeight + 14.0f;
    const float backHeight = 44.0f;
    const float backY = height - 56.0f;
    const float panelHeight = backY - 14.0f - top;
    const float gap = 12.0f;
    const float dirWidth = 230.0f;
    const float slotWidth = 300.0f;
    l.dirPanel = Rect{margin, top, dirWidth, panelHeight};
    l.slotPanel = Rect{margin + dirWidth + gap, top, slotWidth, panelHeight};
    l.filePanel = Rect{l.slotPanel.right() + gap, top,
                       width - margin * 2.0f - dirWidth - slotWidth - gap * 2.0f, panelHeight};
    l.back = Rect{margin, backY, 170.0f, backHeight};

    const float pad = 10.0f;
    const float dirArea = l.dirPanel.h - pad * 2.0f;
    // 目录多时把行高压小，尽量一屏列完：内容包里现在就有 18 个目录，固定 34px 会漏掉几个
    l.dirRowCount = std::min(dirCount, kSoundDirSlots);
    l.dirRowCount = std::min(l.dirRowCount, static_cast<int>(dirArea / kSoundDirMinRow));
    float dirRowHeight = 34.0f;
    if (l.dirRowCount > 0) {
        dirRowHeight =
            std::min(34.0f, dirArea / static_cast<float>(l.dirRowCount));
    }
    for (int i = 0; i < l.dirRowCount; ++i) {
        l.dirRow[i] = Rect{l.dirPanel.x + pad,
                           l.dirPanel.y + pad + static_cast<float>(i) * dirRowHeight,
                           l.dirPanel.w - pad * 2.0f, dirRowHeight - 4.0f};
    }

    // 中间：绑定槽位（名字 + 当前绑定的文件名），底下 BIND / CLEAR。
    // 16 行要塞进 556px，所以一行 28+2：两行小字刚好放得下。
    const float slotRowHeight = 28.0f;
    for (int i = 0; i < kSfxSlotCount; ++i) {
        l.slotRow[i] = Rect{l.slotPanel.x + pad,
                            l.slotPanel.y + 30.0f +
                                static_cast<float>(i) * (slotRowHeight + 2.0f),
                            l.slotPanel.w - pad * 2.0f, slotRowHeight};
    }
    const float slotButtonHeight = 34.0f;
    const float slotButtonY = l.slotPanel.bottom() - slotButtonHeight - 12.0f;
    l.bindButton = Rect{l.slotPanel.x + pad, slotButtonY, 130.0f, slotButtonHeight};
    l.clearButton = Rect{l.bindButton.right() + 8.0f, slotButtonY, 130.0f, slotButtonHeight};

    const float navHeight = 32.0f;
    const float navY = l.filePanel.bottom() - navHeight - 10.0f;
    l.prev = Rect{l.filePanel.x + pad, navY, 90.0f, navHeight};
    l.next = Rect{l.filePanel.right() - pad - 90.0f, navY, 90.0f, navHeight};

    const float fileTop = l.filePanel.y + pad;
    const float fileRowHeight = (navY - 8.0f - fileTop) / static_cast<float>(kSoundRows);
    const float columnGap = 8.0f;
    const float columnWidth =
        (l.filePanel.w - pad * 2.0f - columnGap) / static_cast<float>(kSoundColumns);
    for (int i = 0; i < kSoundPerPage; ++i) {
        const int column = i / kSoundRows;
        const int row = i % kSoundRows;
        l.fileRow[i] = Rect{l.filePanel.x + pad +
                                static_cast<float>(column) * (columnWidth + columnGap),
                            fileTop + static_cast<float>(row) * fileRowHeight, columnWidth,
                            fileRowHeight - 2.0f};
    }
    return l;
}

// 文件列表只显示文件名、目录列表只显示 audio/ 之后的那一段：绝对路径画不下。
std::string soundBaseName(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\");
    if (slash == std::string::npos) {
        return path;
    }
    return path.substr(slash + 1);
}

std::string soundDirLabel(const std::string& dir) {
    // 有的素材目录是 Audio/（大写），按小写副本找位置，再在原始串上切
    std::string lower = dir;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const std::size_t at = lower.rfind("audio/");
    if (at == std::string::npos) {
        return dir;
    }
    return dir.substr(at + 6);
}

// 画不下的名字从左边砍、保留结尾：目录名越长越没用，留着最后一段（8-Bit jingles）才好认
std::string fitTail(Renderer& renderer, const std::string& text, int fontSize, float maxWidth) {
    if (maxWidth <= 0.0f || static_cast<float>(renderer.measureText(text, fontSize)) <= maxWidth) {
        return text;
    }
    for (std::size_t start = 1; start < text.size(); ++start) {
        const std::string candidate = ".." + text.substr(start);
        if (static_cast<float>(renderer.measureText(candidate, fontSize)) <= maxWidth) {
            return candidate;
        }
    }
    return text;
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

// 团队作战页：顶部 2/3/4 三颗队伍数按钮，下面每个队一个框（框里列出全部角色，点一下加入该队），
// 底部 BACK + 地图条 + FIGHT。框宽按队伍数均分：2 队时一框五列，3~4 队时一框三列。
struct TeamsLayout {
    Rect countButton[kTeamCount - 1];   // 2 / 3 / 4
    Rect relayButton;                   // RELAY 开关（打开后锁 2 队）
    Rect box[kTeamCount];
    Rect back;
    Rect fight;
    Rect arenaPanel;
    Rect arenaPrev;
    Rect arenaNext;
    Rect arenaThumb;
    float tileWidth = 0.0f;
    float tileHeight = 0.0f;
    float tileGap = 8.0f;
    float pad = 10.0f;
    float headerHeight = 34.0f;
    float tileTop = 0.0f;
    int columns = 3;
    int rows = 1;
};

TeamsLayout teamsLayoutFor(float width, float height, int teamCount, int characterCount) {
    TeamsLayout l;
    const float margin = 24.0f;
    const int teams = teamCount < 2 ? 2 : (teamCount > kTeamCount ? kTeamCount : teamCount);

    // 顶部：2 / 3 / 4，右边对齐
    const float countWidth = 52.0f;
    const float countHeight = 30.0f;
    const float countGap = 8.0f;
    const float countX = width - margin -
                         (countWidth * static_cast<float>(kTeamCount - 1) +
                          countGap * static_cast<float>(kTeamCount - 2));
    for (int i = 0; i < kTeamCount - 1; ++i) {
        l.countButton[i] = Rect{countX + static_cast<float>(i) * (countWidth + countGap), 12.0f,
                                countWidth, countHeight};
    }
    // RELAY 开关放在队伍数左边：比「TEAMS」标签再往左一个按钮位。
    l.relayButton = Rect{countX - 12.0f - 110.0f, 12.0f, 110.0f, countHeight};

    // 底部：BACK / 地图条 / FIGHT
    const float buttonHeight = 44.0f;
    const float buttonY = height - 24.0f - buttonHeight;
    l.back = Rect{margin, buttonY, 170.0f, buttonHeight};
    l.fight = Rect{width - margin - 220.0f, buttonY, 220.0f, buttonHeight};
    const float arenaHeight = 74.0f;
    const float arenaY = buttonY - 10.0f - arenaHeight;
    l.arenaPanel = Rect{margin + 170.0f + 16.0f, arenaY,
                        width - (margin + 170.0f + 16.0f) - margin - 220.0f - 16.0f, arenaHeight};
    const float arrowSize = 36.0f;
    const float arrowY = arenaY + (arenaHeight - arrowSize) * 0.5f;
    l.arenaPrev = Rect{l.arenaPanel.x + 116.0f, arrowY, arrowSize, arrowSize};
    l.arenaNext = Rect{l.arenaPanel.right() - 46.0f, arrowY, arrowSize, arrowSize};
    l.arenaThumb = Rect{l.arenaPrev.right() + 14.0f, arenaY + 8.0f, 104.0f, arenaHeight - 16.0f};

    // 框区：从标题下面到地图条上面
    const float top = 52.0f;
    const float boxHeight = arenaY - 10.0f - top;
    const float boxGap = 12.0f;
    const float boxWidth = (width - margin * 2.0f - boxGap * static_cast<float>(teams - 1)) /
                           static_cast<float>(teams);
    for (int i = 0; i < kTeamCount; ++i) {
        l.box[i] = Rect{margin + static_cast<float>(i) * (boxWidth + boxGap), top, boxWidth,
                        boxHeight};
    }

    const int count = characterCount > 0 ? characterCount : 1;
    l.columns = boxWidth > 430.0f ? 5 : 3;
    l.rows = (count + l.columns - 1) / l.columns;
    if (l.rows < 1) {
        l.rows = 1;
    }
    l.tileWidth = (boxWidth - l.pad * 2.0f - l.tileGap * static_cast<float>(l.columns - 1)) /
                  static_cast<float>(l.columns);
    const float areaHeight = boxHeight - l.headerHeight - l.pad * 2.0f;
    float tileHeight = (areaHeight - l.tileGap * static_cast<float>(l.rows - 1)) /
                       static_cast<float>(l.rows);
    if (tileHeight > 120.0f) {
        tileHeight = 120.0f;   // 行数少时别把格子拉成竖条
    }
    l.tileHeight = tileHeight;
    // 行数少（2 队五列只有三行）时把格子垂直居中，别都挤在框顶
    const float rowsHeight = tileHeight * static_cast<float>(l.rows) +
                             l.tileGap * static_cast<float>(l.rows - 1);
    l.tileTop = l.headerHeight + l.pad + std::max(0.0f, (areaHeight - rowsHeight) * 0.5f);
    return l;
}

Rect teamTileRect(const TeamsLayout& layout, int team, int index) {
    const Rect box = layout.box[team];
    const int column = index % layout.columns;
    const int row = index / layout.columns;
    return Rect{box.x + layout.pad +
                    static_cast<float>(column) * (layout.tileWidth + layout.tileGap),
                box.y + layout.tileTop +
                    static_cast<float>(row) * (layout.tileHeight + layout.tileGap),
                layout.tileWidth, layout.tileHeight};
}

// 已选角色卡面右上角的两个小按钮：0 = 上场顺序往前挪，1 = 往后挪。
// 放右上角而不是左下角：卡面底部是角色名，压上去看不清。
Rect teamOrderArrowRect(Rect tile, int which) {
    const float size = 16.0f;
    return Rect{tile.right() - 3.0f - (size + 2.0f) * static_cast<float>(2 - which),
                tile.y + 3.0f, size, size};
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

// 随机事件页（ADR-058 / 059 重排）：kind 改成 3 列网格（9 类），下面一行拾取物细分开关，
// 再下面三个步进器（每局数量 / 间隔 / 每局随机关闭几类）。
struct EventsLayout {
    Rect panel;
    Rect row[kHazardKindCount];
    Rect pickupChip[kPickupOpCount];
    Rect pickupTitle;
    Rect countRow;
    Rect minus;
    Rect plus;
    Rect intervalRow;
    Rect intervalMinus;
    Rect intervalPlus;
    Rect randomRow;
    Rect randomMinus;
    Rect randomPlus;
    Rect hint;
    Rect backButton;
};

EventsLayout eventsLayoutFor(float width, float height) {
    EventsLayout l;
    const float panelWidth = 760.0f;
    const float panelHeight = 486.0f;
    l.panel = Rect{width * 0.5f - panelWidth * 0.5f, 110.0f, panelWidth, panelHeight};

    constexpr int cols = 3;
    const float pad = 24.0f;
    const float gap = 10.0f;
    const float cellW = (panelWidth - pad * 2.0f - gap * static_cast<float>(cols - 1)) /
                        static_cast<float>(cols);
    const float cellH = 40.0f;
    const int rows = (static_cast<int>(kHazardKindCount) + cols - 1) / cols;

    float y = l.panel.y + 20.0f;
    for (std::size_t i = 0; i < kHazardKindCount; ++i) {
        const int col = static_cast<int>(i) % cols;
        const int row = static_cast<int>(i) / cols;
        l.row[i] = Rect{l.panel.x + pad + static_cast<float>(col) * (cellW + gap),
                        y + static_cast<float>(row) * (cellH + gap), cellW, cellH};
    }
    y += static_cast<float>(rows) * cellH + static_cast<float>(rows - 1) * gap + 22.0f;

    // 拾取物细分：一行四个小开关（标题画在它们上面一行）
    l.pickupTitle = Rect{l.panel.x + pad, y - 20.0f, panelWidth - pad * 2.0f, 18.0f};
    const float chipW = (panelWidth - pad * 2.0f - gap * 3.0f) / 4.0f;
    for (std::size_t i = 0; i < kPickupOpCount; ++i) {
        l.pickupChip[i] = Rect{l.panel.x + pad +
                                   static_cast<float>(i) * (chipW + gap),
                               y, chipW, 36.0f};
    }
    y += 36.0f + 12.0f;

    const float step = 36.0f;
    const float valueWidth = 144.0f;
    const float stepperHeight = 52.0f;
    const float stepperGap = 6.0f;

    l.countRow = Rect{l.panel.x + pad, y, panelWidth - pad * 2.0f, stepperHeight};
    l.plus = Rect{l.countRow.right() - 20.0f - step, l.countRow.y + 8.0f, step, step};
    l.minus = Rect{l.plus.x - 12.0f - valueWidth - 12.0f - step, l.countRow.y + 8.0f, step, step};

    l.intervalRow = Rect{l.countRow.x, l.countRow.bottom() + stepperGap, l.countRow.w,
                         stepperHeight};
    l.intervalPlus =
        Rect{l.intervalRow.right() - 20.0f - step, l.intervalRow.y + 8.0f, step, step};
    l.intervalMinus = Rect{l.intervalPlus.x - 12.0f - valueWidth - 12.0f - step,
                           l.intervalRow.y + 8.0f, step, step};

    l.randomRow = Rect{l.intervalRow.x, l.intervalRow.bottom() + stepperGap, l.intervalRow.w,
                       stepperHeight};
    l.randomPlus = Rect{l.randomRow.right() - 20.0f - step, l.randomRow.y + 8.0f, step, step};
    l.randomMinus = Rect{l.randomPlus.x - 12.0f - valueWidth - 12.0f - step,
                         l.randomRow.y + 8.0f, step, step};

    l.hint = Rect{l.panel.x + pad, l.randomRow.bottom() + 10.0f, panelWidth - pad * 2.0f, 22.0f};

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
    case HazardKind::Block:
        return UiKey::KindBlock;
    case HazardKind::Meteor:
        return UiKey::KindMeteor;
    case HazardKind::Swap:
        return UiKey::KindSwap;
    }
    return UiKey::KindZoneDamage;
}

// 拾取物细分开关的文案（下标见 pickupOpSlot）。
UiKey pickupOpKeyUi(int slot) {
    switch (slot) {
    case 1:
        return UiKey::PickupShield;
    case 2:
        return UiKey::PickupCooldown;
    case 3:
        return UiKey::PickupBounce;
    default:
        return UiKey::PickupHeal;
    }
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

// 格子底部的名字条。团队作战页一框四列时格子只有八十多像素宽，
// 名字按 UTF-8 码点从尾部砍到放得下（保头：角色名的辨识度都在前面）。
void drawTileLabel(Renderer& renderer, Rect tile, const std::string& name, bool cjk) {
    const int size = cjk ? 14 : 8;
    std::string text = name;
    const float maxWidth = tile.w - 8.0f;
    if (maxWidth > 0.0f && static_cast<float>(renderer.measureText(text, size)) > maxWidth) {
        while (!text.empty() &&
               static_cast<float>(renderer.measureText(text + "..", size)) > maxWidth) {
            std::size_t cut = text.size() - 1;
            while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) {
                --cut;
            }
            text.erase(cut);
        }
        if (text.empty()) {
            text = name;
        } else {
            text += "..";
        }
    }
    widgets::textAtCenterX(renderer, text, tile.center().x, tile.bottom() - 16.0f, size, kText);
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

// 右上角音量按钮：点一下换一档。静音时按钮文字变暗，和「能用/不能用」的视觉语言一致。
void drawSoundButton(Renderer& renderer, Rect box, Vec2 mouse, int volume, bool cjk) {
    const bool hot = inside(box, mouse);
    widgets::buttonCard(renderer, box, hot ? kButtonHot : kButtonIdle, hot, false);
    const std::string label = soundButtonText(volume, cjk);
    const int size = cjk ? 14 : 16;
    widgets::textAtCenterX(renderer, label, box.center().x,
                           box.center().y - static_cast<float>(size) * 0.55f, size,
                           volume > 0 ? kText : kDim);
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

// 角色卡属性行 / 球体 / 属性三行都挪到了 FighterPreview（图鉴页、选角页、竞猜面板共用）。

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

// 把一段说明拆成「可断行的最小单位」：ASCII 按词（连后面的空格），其余按 UTF-8 码点。
// 中文没有空格，只能逐字断；英文按词断才有正常的换行观感。
std::vector<std::string> splitTextUnits(const std::string& text) {
    std::vector<std::string> units;
    std::size_t i = 0;
    while (i < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == ' ') {
            ++i;
            continue;
        }
        if (c < 0x80) {
            const std::size_t start = i;
            while (i < text.size() && static_cast<unsigned char>(text[i]) < 0x80 && text[i] != ' ') {
                ++i;
            }
            if (i < text.size() && text[i] == ' ') {
                ++i;
            }
            units.push_back(text.substr(start, i - start));
            continue;
        }
        std::size_t len = 1;
        if ((c >> 5) == 0x6) {
            len = 2;
        } else if ((c >> 4) == 0xE) {
            len = 3;
        } else if ((c >> 3) == 0x1E) {
            len = 4;
        }
        if (i + len > text.size()) {
            len = 1;
        }
        units.push_back(text.substr(i, len));
        i += len;
    }
    return units;
}

// 按像素宽度贪心折行。measureText 走的是真的 TTF 度量，所以中英混排也准。
std::vector<std::string> wrapText(Renderer& renderer, const std::string& text, int fontSize,
                                  float maxWidth) {
    std::vector<std::string> lines;
    std::string line;
    for (const std::string& unit : splitTextUnits(text)) {
        if (line.empty()) {
            line = unit;
            continue;
        }
        if (static_cast<float>(renderer.measureText(line + unit, fontSize)) > maxWidth) {
            while (!line.empty() && line.back() == ' ') {
                line.pop_back();
            }
            lines.push_back(line);
            line = unit;
        } else {
            line += unit;
        }
    }
    while (!line.empty() && line.back() == ' ') {
        line.pop_back();
    }
    if (!line.empty()) {
        lines.push_back(line);
    }
    return lines;
}

// 图鉴页的一条技能：名字 + 主动/被动标签（主动还带冷却）+ 效果说明（按面板宽度折行）。
// maxLines 由面板剩余高度算出来，超出的部分截断并补省略号。返回下一条的 y。
float drawSkillRow(Renderer& renderer, const SkillDef& skill, float x, float y, float maxWidth,
                   int maxLines, bool cjk) {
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
    // 效果说明折行：字号和行距跟中文/英文分开定，行数上限由面板高度算出来的 maxLines 决定
    const int descSize = cjk ? 14 : 8;
    const float descLine = cjk ? 19.0f : 13.0f;
    const std::vector<std::string> lines = wrapText(renderer, desc, descSize, maxWidth);
    const int limit = std::max(1, maxLines);
    const int count = std::min(static_cast<int>(lines.size()), limit);
    float textY = y + 28.0f;
    for (int i = 0; i < count; ++i) {
        std::string line = lines[static_cast<std::size_t>(i)];
        if (i == count - 1 && count < static_cast<int>(lines.size())) {
            line += "…";   // 放不下就截断，别让文字压到下一条技能上
        }
        renderer.drawText(line, Vec2{x, textY}, descSize, kDim);
        textY += descLine;
    }
    return textY + 10.0f;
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
    // 两趟：先主动（带冷却），再被动。
    // 竖向预算按「技能条数」均分，行数上限交给 drawSkillRow —— 说明变长以后不能再按固定 76 px 排。
    int skillCount = 0;
    for (const std::string& id : def.skills) {
        if (pack.findSkill(id) != nullptr) {
            ++skillCount;
        }
    }
    if (skillCount < 1) {
        skillCount = 1;
    }
    const float listBottom = panel.y + panel.h - 16.0f;
    const float perRow = (listBottom - y) / static_cast<float>(skillCount);
    const float descLine = cjk ? 19.0f : 13.0f;
    int maxLines = static_cast<int>((perRow - 36.0f) / descLine);
    maxLines = std::max(1, std::min(maxLines, 6));
    const float maxWidth = panel.w - 48.0f;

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
            y = drawSkillRow(renderer, *skill, panel.x + 24.0f, y, maxWidth, maxLines, cjk);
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
    teamsRequested_ = false;
    bettingRequested_ = false;
    bettingStartRequested_ = false;
    soundChanged_ = false;
    settingsRequested_ = false;
    previewRequested_ = false;
    bgmRequest_ = -1;
    bindRequested_ = false;
    bindClear_ = false;
    bgmToggleRequested_ = false;
    selectChanged_ = false;
    charChanged_ = false;
    cjkFontAvailable_ = cjkFontAvailable;

    const int count = static_cast<int>(pack.characters.size());
    if (count == 0) {
        return;
    }
    // 多球混战页的勾选状态：只在角色数量变了时重建，回菜单 / 打完一局回来都保留
    if (ffaSelected_.size() != pack.characters.size()) {
        ffaSelected_.assign(pack.characters.size(), 0);
    }
    // 团队作战页同理：每队一份有序名单。角色表变了只丢掉越界的下标，剩下的顺序保留
    // （内容包换了角色也不该把玩家排好的顺序打乱）。
    for (std::vector<int>& order : teamOrder_) {
        for (std::size_t i = 0; i < order.size();) {
            if (order[i] < 0 || order[i] >= count) {
                order.erase(order.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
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

    // 设置页：先处理顶部页签，再按页签复用下面 Events / MatchRules / SoundLab 三块逻辑
    Page content = page;
    if (content == Page::Settings) {
        const SettingsTabs tabs = settingsTabsFor(width);
        if (clicked) {
            if (inside(tabs.events, mouse)) {
                settingsTab_ = 0;
                return;
            }
            if (inside(tabs.match, mouse)) {
                settingsTab_ = 1;
                return;
            }
            if (inside(tabs.sound, mouse)) {
                settingsTab_ = 2;
                return;
            }
        }
        if (settingsTab_ == 1) {
            content = Page::MatchRules;
        } else if (settingsTab_ == 2) {
            content = Page::SoundLab;
        } else {
            content = Page::Events;
        }
    }

    if (content == Page::Betting) {
        if (!clicked) {
            return;
        }
        const betui::SetupLayout layout = betui::setupLayoutFor(width, height);
        for (int i = 0; i < 4; ++i) {
            if (inside(layout.stakeButton[i], mouse)) {
                if (betStakePreset_ != i || betAllIn_) {
                    betStakePreset_ = i;
                    betStakeAmount_ = kBetStakeSteps[i];
                    betAllIn_ = false;
                    selectChanged_ = true;
                }
                return;
            }
        }
        if (inside(layout.stakeAllIn, mouse)) {
            betAllIn_ = true;
            betStakePreset_ = -1;
            selectChanged_ = true;
            return;
        }
        if (inside(layout.stakeHalf, mouse)) {
            const float half = std::floor(bettingBalance_ * 0.5f / 10.0f) * 10.0f;
            if (half >= pack_->betting.minStake) {
                betStakeAmount_ = half;
                betStakePreset_ = -1;
                betAllIn_ = false;
                selectChanged_ = true;
            }
            return;
        }
        if (inside(layout.sideA, mouse)) {
            if (betSide_ != 0) {
                betSide_ = 0;
                charChanged_ = true;
            }
            return;
        }
        if (inside(layout.sideB, mouse)) {
            if (betSide_ != 1) {
                betSide_ = 1;
                charChanged_ = true;
            }
            return;
        }
        if (inside(layout.insurance, mouse)) {
            betInsured_ = !betInsured_;
            selectChanged_ = true;
            return;
        }
        if (inside(layout.start, mouse)) {
            if (bettingCanStart()) {
                bettingStartRequested_ = true;
            }
            return;
        }
        if (inside(layout.back, mouse)) {
            backRequested_ = true;
        }
        return;
    }

    if (content == Page::MatchRules) {
        if (!clicked) {
            return;
        }
        const MatchRulesLayout layout = matchRulesLayoutFor(width, height);
        if (inside(layout.shrink, mouse)) {
            if (hazardSettings_.poisonEndgame) {
                hazardSettings_.poisonEndgame = false;
                hazardChanged_ = true;
                selectChanged_ = true;
            }
            return;
        }
        if (inside(layout.toxic, mouse)) {
            if (!hazardSettings_.poisonEndgame) {
                hazardSettings_.poisonEndgame = true;
                hazardChanged_ = true;
                selectChanged_ = true;
            }
            return;
        }
        if (inside(layout.back, mouse)) {
            backRequested_ = true;
        }
        return;
    }

    if (content == Page::Select) {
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
                selectChanged_ = true;
                return;
            }
            if (inside(layout.arenaNext, mouse)) {
                mapIndex_ = (mapIndex_ + 1) % mapCount;
                selectChanged_ = true;
                return;
            }
        }
        for (int i = 0; i < count; ++i) {
            if (inside(tileRect(layout, layout.leftGrid, i), mouse)) {
                if (leftIndex_ != i) {
                    leftIndex_ = i;
                    selectChanged_ = true;
                    charChanged_ = true;
                }
                return;
            }
            if (inside(tileRect(layout, layout.rightGrid, i), mouse)) {
                if (rightIndex_ != i) {
                    rightIndex_ = i;
                    selectChanged_ = true;
                    charChanged_ = true;
                }
                return;
            }
        }
        return;
    }

    if (content == Page::Maps) {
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
                if (mapIndex_ != i) {
                    mapIndex_ = i;
                    selectChanged_ = true;
                }
                return;
            }
        }
        return;
    }

    if (content == Page::Roster) {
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
                if (rosterIndex_ != i) {
                    rosterIndex_ = i;
                    selectChanged_ = true;
                    charChanged_ = true;
                }
                return;
            }
        }
        return;
    }

    if (content == Page::Ffa) {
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
                selectChanged_ = true;
                return;
            }
            if (inside(layout.arenaNext, mouse)) {
                mapIndex_ = (mapIndex_ + 1) % mapCount;
                selectChanged_ = true;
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
            selectChanged_ = true;
            return;
        }
        return;
    }

    if (content == Page::Teams) {
        if (!clicked) {
            return;
        }
        const TeamsLayout layout = teamsLayoutFor(width, height, teamCount_, count);
        if (inside(layout.back, mouse)) {
            backRequested_ = true;
            return;
        }
        if (inside(layout.fight, mouse)) {
            // 每个启用中的队都要有人：不满足时按钮本来就是灰的，点了也不开
            if (teamsReady()) {
                beginRequested_ = true;
            }
            return;
        }
        // RELAY 开关：打开后锁 2 队（接力本来就只有两队轮流）。
        if (inside(layout.relayButton, mouse)) {
            relay_ = !relay_;
            if (relay_ && teamCount_ != 2) {
                for (int team = 2; team < kTeamCount; ++team) {
                    teamOrder_[team].clear();
                }
                teamCount_ = 2;
            }
            return;
        }
        // 队伍数 2 / 3 / 4：减队时把砍掉那几队的名单清空（那些角色退回未分配）；
        // 选 3/4 队等于退出接力。
        for (int i = 0; i < kTeamCount - 1; ++i) {
            if (!inside(layout.countButton[i], mouse)) {
                continue;
            }
            const int next = i + 2;
            for (int team = next; team < kTeamCount; ++team) {
                teamOrder_[team].clear();
            }
            teamCount_ = next;
            if (next != 2) {
                relay_ = false;
            }
            return;
        }
        // 地图条和选角页 / 混战页共用 mapIndex_
        const int mapCount = static_cast<int>(pack_->maps.size());
        if (mapCount > 0) {
            if (mapIndex_ >= mapCount) {
                mapIndex_ = 0;
            }
            if (inside(layout.arenaPrev, mouse)) {
                mapIndex_ = (mapIndex_ + mapCount - 1) % mapCount;
                selectChanged_ = true;
                return;
            }
            if (inside(layout.arenaNext, mouse)) {
                mapIndex_ = (mapIndex_ + 1) % mapCount;
                selectChanged_ = true;
                return;
            }
        }
        // 已选角色卡面左下角的 ↑↓：只在接力模式下显示，但也只在接力模式下有意义。
        if (relay_) {
            for (int team = 0; team < teamCount_; ++team) {
                std::vector<int>& order = teamOrder_[team];
                for (std::size_t slot = 0; slot < order.size(); ++slot) {
                    const Rect tile = teamTileRect(layout, team, order[slot]);
                    if (inside(teamOrderArrowRect(tile, 0), mouse)) {
                        if (slot > 0) {
                            std::swap(order[slot], order[slot - 1]);
                        }
                        return;
                    }
                    if (inside(teamOrderArrowRect(tile, 1), mouse)) {
                        if (slot + 1 < order.size()) {
                            std::swap(order[slot], order[slot + 1]);
                        }
                        return;
                    }
                }
            }
        }
        // 点角色 = 加入队尾 / 移出该队；同一个角色可以同时在多个队（镜像对战）
        for (int team = 0; team < teamCount_; ++team) {
            std::vector<int>& order = teamOrder_[team];
            for (int i = 0; i < count; ++i) {
                if (!inside(teamTileRect(layout, team, i), mouse)) {
                    continue;
                }
                const std::vector<int>::iterator it = std::find(order.begin(), order.end(), i);
                if (it != order.end()) {
                    order.erase(it);
                } else if (teamTotalCount() < kMaxFighters) {
                    order.push_back(i);
                }
                selectChanged_ = true;
                return;
            }
        }
        return;
    }

    if (content == Page::Events) {
        if (!clicked) {
            return;
        }
        const EventsLayout layout = eventsLayoutFor(width, height);
        if (inside(layout.backButton, mouse)) {
            backRequested_ = true;
            return;
        }
        // 整格都能点：把开关做成格级热区，别逼着用户去点那个 26px 的小方块
        for (std::size_t i = 0; i < kHazardKindCount; ++i) {
            if (inside(layout.row[i], mouse)) {
                hazardSettings_.kindEnabled[i] = !hazardSettings_.kindEnabled[i];
                hazardChanged_ = true;
                return;
            }
        }
        for (std::size_t i = 0; i < kPickupOpCount; ++i) {
            if (inside(layout.pickupChip[i], mouse)) {
                hazardSettings_.pickupEnabled[i] = !hazardSettings_.pickupEnabled[i];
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
        if (inside(layout.randomMinus, mouse)) {
            if (hazardSettings_.randomOffKinds > 0) {
                hazardSettings_.randomOffKinds -= 1;
                hazardChanged_ = true;
            }
            return;
        }
        if (inside(layout.randomPlus, mouse)) {
            if (hazardSettings_.randomOffKinds < kHazardRandomOffMax) {
                hazardSettings_.randomOffKinds += 1;
                hazardChanged_ = true;
            }
            return;
        }
        return;
    }

    if (content == Page::SoundLab) {
        if (!clicked) {
            return;
        }
        const SoundLayout layout =
            soundLayoutFor(width, height, static_cast<int>(soundDirs_.size()));
        if (inside(layout.back, mouse)) {
            backRequested_ = true;
            return;
        }
        if (inside(layout.volumeMinus, mouse)) {
            soundVolume_ = std::max(0, soundVolume_ - 10);
            soundChanged_ = true;
            return;
        }
        if (inside(layout.volumePlus, mouse)) {
            soundVolume_ = std::min(100, soundVolume_ + 10);
            soundChanged_ = true;
            return;
        }
        if (inside(layout.bgmMenu, mouse)) {
            bgmRequest_ = 0;
            return;
        }
        if (inside(layout.bgmMatch, mouse)) {
            bgmRequest_ = 1;
            return;
        }
        if (inside(layout.bgmOff, mouse)) {
            bgmRequest_ = 2;
            return;
        }
        if (inside(layout.bgmToggle, mouse)) {
            bgmToggleRequested_ = true;
            return;
        }
        for (int i = 0; i < kSfxSlotCount; ++i) {
            if (inside(layout.slotRow[i], mouse)) {
                if (soundSlot_ != i) {
                    soundSlot_ = i;
                    selectChanged_ = true;
                }
                return;
            }
        }
        if (inside(layout.bindButton, mouse)) {
            bindRequested_ = true;
            bindClear_ = false;
            return;
        }
        if (inside(layout.clearButton, mouse)) {
            bindRequested_ = true;
            bindClear_ = true;
            return;
        }
        for (int i = 0; i < layout.dirRowCount; ++i) {
            if (inside(layout.dirRow[i], mouse)) {
                if (soundDirIndex_ != i) {
                    soundDirIndex_ = i;
                    soundPage_ = 0;
                    selectChanged_ = true;
                }
                return;
            }
        }

        int first = 0;
        int total = 0;
        if (soundDirIndex_ >= 0 && soundDirIndex_ < static_cast<int>(soundDirs_.size())) {
            const std::size_t dir = static_cast<std::size_t>(soundDirIndex_);
            first = soundDirStart_[dir];
            total = soundDirCount_[dir];
        }
        const int pageCount = std::max(1, (total + kSoundPerPage - 1) / kSoundPerPage);
        if (inside(layout.prev, mouse)) {
            if (soundPage_ > 0) {
                --soundPage_;
            }
            return;
        }
        if (inside(layout.next, mouse)) {
            if (soundPage_ + 1 < pageCount) {
                ++soundPage_;
            }
            return;
        }
        // 页号可能在换目录后越界：画和点都用夹紧后的同一个值
        const int pageIndex = std::min(soundPage_, pageCount - 1);
        soundPage_ = pageIndex;
        const int pageFirst = first + pageIndex * kSoundPerPage;
        const int pageEnd = std::min(first + total, pageFirst + kSoundPerPage);
        for (int i = 0; pageFirst + i < pageEnd; ++i) {
            if (!inside(layout.fileRow[i], mouse)) {
                continue;
            }
            const int index = pageFirst + i;
            soundPick_ = index;
            previewPath_ = soundFiles_[static_cast<std::size_t>(index)];
            previewRequested_ = true;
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
    if (inside(layout.bettingButton, mouse)) {
        bettingRequested_ = true;
        return;
    }
    if (inside(layout.ffaButton, mouse)) {
        ffaRequested_ = true;
        return;
    }
    if (inside(layout.teamsButton, mouse)) {
        teamsRequested_ = true;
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
    if (inside(layout.settingsButton, mouse)) {
        settingsRequested_ = true;
        return;
    }
    if (inside(layout.quitButton, mouse)) {
        confirmOpen_ = true;
        return;
    }
    if (inside(layout.languageButton, mouse) && cjkFontAvailable_) {
        languageRequested_ = true;
        return;
    }
    // 点 SOUND：循环换档，真音量由 Game 应用并落盘
    if (inside(layout.soundButton, mouse)) {
        soundVolume_ = nextSoundVolume(soundVolume_);
        soundChanged_ = true;
        return;
    }
    if (inside(layout.bgmButton, mouse)) {
        bgmToggleRequested_ = true;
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

    // 设置页：顶部画两个页签，下面按页签复用 Events / SoundLab 两块绘制
    Page content = page;
    if (page == Page::Settings) {
        drawSettingsTabs(renderer, width, settingsTab_, mouse, cjk);
        if (settingsTab_ == 1) {
            content = Page::MatchRules;
        } else if (settingsTab_ == 2) {
            content = Page::SoundLab;
        } else {
            content = Page::Events;
        }
    }

    if (content == Page::Betting) {
        const betui::SetupLayout layout = betui::setupLayoutFor(width, height);
        const int count = static_cast<int>(pack_->characters.size());
        betui::SetupView view;
        if (bettingLeftIndex_ >= 0 && bettingLeftIndex_ < count) {
            view.left = &pack_->characters[static_cast<std::size_t>(bettingLeftIndex_)];
        }
        if (bettingRightIndex_ >= 0 && bettingRightIndex_ < count) {
            view.right = &pack_->characters[static_cast<std::size_t>(bettingRightIndex_)];
        }
        view.contentRoot = contentRoot;
        view.stakeIndex = betAllIn_ ? -1 : betStakePreset_;
        view.stake = bettingStake();
        view.allIn = betAllIn_;
        view.side = betSide_;
        view.insured = betInsured_;
        view.premium = bettingPremium();
        view.odds = oddsFromProbability(0.5f, pack_->betting.vig);
        view.balance = bettingBalance_;
        view.canStart = bettingCanStart();
        betui::drawSetup(renderer, assets, layout, view, cjk);
        return;
    }

    if (content == Page::MatchRules) {
        drawMatchRules(renderer, width, height, hazardSettings_.poisonEndgame, mouse, cjk);
        return;
    }

    if (content == Page::Select) {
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

    if (content == Page::Maps) {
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

    if (content == Page::Roster) {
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

    if (content == Page::Ffa) {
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

    if (content == Page::Teams) {
        const int count = static_cast<int>(pack_->characters.size());
        const TeamsLayout layout = teamsLayoutFor(width, height, teamCount_, count);

        widgets::textAtCenterX(renderer, ui(UiKey::TeamBattle, cjk), width * 0.5f, 20.0f,
                               cjk ? 20 : 16, kText);
        // 顶部左边一句操作提示（回菜单再进来不用猜怎么用）
        renderer.drawText(ui(UiKey::TeamsHint, cjk),
                          Vec2{24.0f, 24.0f}, cjk ? 14 : 8, kDim);

        // 顶部右边：RELAY 开关 + 队伍数 2 / 3 / 4，当前那颗点亮
        {
            const bool hot = inside(layout.relayButton, mouse);
            Rgba fill = kButtonIdle;
            if (relay_) {
                fill = kActive;
            } else if (hot) {
                fill = kButtonHot;
            }
            widgets::buttonCard(renderer, layout.relayButton, fill, hot, false);
            widgets::textIn(renderer, layout.relayButton, ui(UiKey::Relay, cjk),
                            cjk ? 14 : 8, relay_ ? kText : kDim);
        }
        const Rect first = layout.countButton[0];
        const std::string countLabel = ui(UiKey::TeamCount, cjk);
        const int countLabelSize = cjk ? 14 : 8;
        renderer.drawText(countLabel,
                          Vec2{layout.relayButton.x - 10.0f -
                                   static_cast<float>(renderer.measureText(countLabel, countLabelSize)),
                               first.center().y - (cjk ? 7.0f : 4.0f)},
                          countLabelSize, kDim);
        for (int i = 0; i < kTeamCount - 1; ++i) {
            const bool active = i + 2 == teamCount_;
            const bool hot = inside(layout.countButton[i], mouse);
            Rgba fill = kButtonIdle;
            if (active) {
                fill = kActive;
            } else if (hot) {
                fill = kButtonHot;
            }
            widgets::buttonCard(renderer, layout.countButton[i], fill, hot, false);
            widgets::textIn(renderer, layout.countButton[i], std::to_string(i + 2), 16,
                            active ? kText : kDim);
        }
        if (relay_) {
            // 接力模式下顶栏再加一句顺序提示，否则「卡面数字」容易被当成人数
            renderer.drawText(ui(UiKey::RelayHint, cjk), Vec2{400.0f, 24.0f},
                              cjk ? 14 : 8, kDim);
        }

        // 每个队一个框：框里列出全部角色，点一下 = 加入队尾 / 移出这个队
        for (int team = 0; team < teamCount_; ++team) {
            const Rect box = layout.box[team];
            const Rgba color = teamColor(team);
            glass::Style style = listPanelStyle();
            style.edge = glass::tint(color, 150);
            glass::drawCard(renderer, box, glass::tint(kPanel, 170), style);

            const std::string name = teamName(team, cjk);
            renderer.drawText(name, Vec2{box.x + layout.pad, box.y + 8.0f}, cjk ? 16 : 8, color);
            const std::vector<int>& order = teamOrder_[team];
            const std::string memberText = std::to_string(order.size());
            const int memberSize = cjk ? 16 : 8;
            renderer.drawText(memberText,
                              Vec2{box.right() - layout.pad -
                                       static_cast<float>(renderer.measureText(memberText,
                                                                               memberSize)),
                                   box.y + 8.0f},
                              memberSize, color);

            for (int i = 0; i < count; ++i) {
                const Rect tile = teamTileRect(layout, team, i);
                const std::vector<int>::const_iterator it =
                    std::find(order.begin(), order.end(), i);
                const bool selected = it != order.end();
                drawTile(renderer, assets, pack_->characters[static_cast<std::size_t>(i)], tile,
                         color, selected, inside(tile, mouse), contentRoot, cjk);
                if (!selected) {
                    continue;
                }
                // 左上角序号 = 入场顺序；接力模式下再加一组 ↑↓ 调序。
                const std::string badge = std::to_string(
                    static_cast<int>(it - order.begin()) + 1);
                const Rect badgeRect{tile.x + 3.0f, tile.y + 3.0f, 16.0f, 16.0f};
                renderer.drawRect(badgeRect, glass::tint(color, 225));
                renderer.drawText(badge, Vec2{badgeRect.x + 5.0f, badgeRect.y + 2.0f}, 8, kText);
                if (!relay_) {
                    continue;
                }
                for (int which = 0; which < 2; ++which) {
                    const Rect arrow = teamOrderArrowRect(tile, which);
                    const bool arrowHot = inside(arrow, mouse);
                    renderer.drawRect(arrow, arrowHot ? kButtonHot : kButtonIdle);
                    renderer.drawRectLines(arrow, 1.0f, glass::tint(color, 160));
                    const Vec2 c = arrow.center();
                    const float half = 4.0f;
                    const float lift = which == 0 ? 2.5f : -2.5f;
                    const Vec2 tri[3] = {Vec2{c.x - half, c.y + lift},
                                         Vec2{c.x + half, c.y + lift},
                                         Vec2{c.x, c.y - lift}};
                    renderer.drawConvexPoly(tri, 3, kText);
                }
            }
        }

        drawArenaRow(renderer, *pack_, mapIndex_, layout.arenaPanel, layout.arenaPrev,
                     layout.arenaNext, layout.arenaThumb, mouse, cjk);

        widgets::button(renderer, layout.back, ui(UiKey::Back, cjk), inside(layout.back, mouse));
        const bool ready = teamsReady();
        widgets::button(renderer, layout.fight, ui(UiKey::Fight, cjk),
                        ready && inside(layout.fight, mouse), false, ready ? kText : kDim);
        return;
    }

    if (content == Page::Events) {
        const EventsLayout layout = eventsLayoutFor(width, height);
        // 设置页里顶部是页签，不再重复画本页标题
        if (page != Page::Settings) {
            widgets::textAtCenterX(renderer, ui(UiKey::EventsTitle, cjk), width * 0.5f, 54.0f,
                                   cjk ? 20 : 16, kText);
        }
        glass::drawCard(renderer, layout.panel, glass::tint(kPanel, 170), listPanelStyle());

        for (std::size_t i = 0; i < kHazardKindCount; ++i) {
            const Rect& cell = layout.row[i];
            const bool hot = inside(cell, mouse);
            const bool on = hazardSettings_.kindEnabled[i];
            glass::Style style = widgets::buttonStyle(hot, false);
            style.radius = 10.0f;
            glass::drawCard(renderer, cell,
                            on ? glass::tint(kAccent, 120) : glass::tint(kButtonIdle, 150), style);
            // 左边一颗指示灯：亮 = 这类开着。比右侧一个勾更好扫，也不占横向空间。
            if (on) {
                renderer.drawCircle(Vec2{cell.x + 15.0f, cell.center().y}, 4.0f,
                                    Rgba{34, 24, 12, 255});
            } else {
                renderer.drawRing(Vec2{cell.x + 15.0f, cell.center().y}, 4.0f, 1.5f, kDim);
            }
            const std::string label = ui(hazardKindKey(static_cast<HazardKind>(i)), cjk);
            renderer.drawText(label,
                              Vec2{cell.x + 28.0f, cell.center().y - (cjk ? 10.0f : 8.0f)}, 16,
                              on ? kText : kDim);
        }

        // 拾取物细分：一行四个小开关
        renderer.drawText(ui(UiKey::PickupSection, cjk),
                          Vec2{layout.pickupTitle.x + 2.0f, layout.pickupTitle.y}, 14, kDim);
        for (std::size_t i = 0; i < kPickupOpCount; ++i) {
            const Rect& chip = layout.pickupChip[i];
            const bool hot = inside(chip, mouse);
            const bool on = hazardSettings_.pickupEnabled[i];
            glass::Style style = widgets::buttonStyle(hot, false);
            style.radius = 9.0f;
            glass::drawCard(renderer, chip,
                            on ? glass::tint(kAccent, 175) : glass::tint(kButtonIdle, 150), style);
            const std::string label = ui(pickupOpKeyUi(static_cast<int>(i)), cjk);
            renderer.drawText(label,
                              Vec2{chip.x + 12.0f, chip.center().y - (cjk ? 9.0f : 7.0f)}, 14,
                              on ? kText : kDim);
        }

        // 每局数量：[-] 数字 [+]；0 显示 UNLIMITED
        drawStepper(renderer, layout.countRow, layout.minus, layout.plus,
                    ui(UiKey::PerMatch, cjk), perMatchText(hazardSettings_.maxPerMatch, cjk),
                    hazardSettings_.maxPerMatch <= 0, mouse, cjk);
        // 间隔：[-] 秒数 [+]；0 显示 AUTO（按内容模板自己的节奏刷）
        drawStepper(renderer, layout.intervalRow, layout.intervalMinus, layout.intervalPlus,
                    ui(UiKey::Interval, cjk), intervalText(hazardSettings_.intervalSec, cjk),
                    hazardSettings_.intervalSec <= 0, mouse, cjk);
        // 每局随机关闭几类事件：0 = 每局都一样
        drawStepper(renderer, layout.randomRow, layout.randomMinus, layout.randomPlus,
                    ui(UiKey::RandomOff, cjk),
                    std::to_string(hazardSettings_.randomOffKinds), false, mouse, cjk);

        renderer.drawText(ui(UiKey::EventsHint, cjk), Vec2{layout.hint.x + 2.0f, layout.hint.y},
                          16, kDim);

        widgets::button(renderer, layout.backButton, ui(UiKey::Back, cjk),
                        inside(layout.backButton, mouse));
        return;
    }

    if (content == Page::SoundLab) {
        const SoundLayout layout =
            soundLayoutFor(width, height, static_cast<int>(soundDirs_.size()));
        // 设置页里顶部是页签，不再重复画本页标题
        if (page != Page::Settings) {
            widgets::textAtCenterX(renderer, ui(UiKey::SoundLab, cjk), width * 0.5f, 12.0f,
                                   cjk ? 20 : 16, kText);
        }

        // 顶部左边音量步进，右边 BGM 试听三连（点了立刻换曲，不恢复）
        widgets::button(renderer, layout.volumeMinus, "-", inside(layout.volumeMinus, mouse));
        widgets::button(renderer, layout.volumePlus, "+", inside(layout.volumePlus, mouse));
        widgets::textAtCenterX(renderer, soundButtonText(soundVolume_, cjk),
                               layout.volumeLabel.center().x,
                               layout.volumeLabel.center().y - (cjk ? 9.0f : 8.0f),
                               cjk ? 14 : 16, soundVolume_ > 0 ? kText : kDim);
        widgets::button(renderer, layout.bgmMenu, ui(UiKey::BgmMenu, cjk),
                        inside(layout.bgmMenu, mouse));
        widgets::button(renderer, layout.bgmMatch, ui(UiKey::BgmMatch, cjk),
                        inside(layout.bgmMatch, mouse));
        widgets::button(renderer, layout.bgmOff, ui(UiKey::SoundOff, cjk),
                        inside(layout.bgmOff, mouse));
        // BGM 总开关：关掉后游戏里不再放背景音乐（试听按钮仍然能听）
        widgets::button(renderer, layout.bgmToggle,
                        ui(bgmEnabled_ ? UiKey::BgmOn : UiKey::BgmOff, cjk),
                        inside(layout.bgmToggle, mouse), false, bgmEnabled_ ? kText : kDim);

        glass::drawCard(renderer, layout.dirPanel, glass::tint(kPanel, 170), listPanelStyle());
        glass::drawCard(renderer, layout.slotPanel, glass::tint(kPanel, 170), listPanelStyle());
        glass::drawCard(renderer, layout.filePanel, glass::tint(kPanel, 170), listPanelStyle());

        // 左边：目录名 + 该目录的文件数
        const int dirSize = cjk ? 12 : 8;
        for (int i = 0; i < layout.dirRowCount; ++i) {
            const Rect row = layout.dirRow[i];
            const bool hot = inside(row, mouse);
            const bool selected = i == soundDirIndex_;
            if (selected) {
                glass::drawCard(renderer, row, glass::tint(kAccent, 55),
                                tileStyle(true, hot, kAccent));
            } else if (hot) {
                renderer.drawRect(row, Rgba{255, 255, 255, 14});
            }
            const float textY = row.center().y - (cjk ? 7.0f : 5.0f);
            const std::string countText =
                std::to_string(soundDirCount_[static_cast<std::size_t>(i)]);
            const float countWidth = static_cast<float>(renderer.measureText(countText, dirSize));
            const std::string label =
                fitTail(renderer, soundDirLabel(soundDirs_[static_cast<std::size_t>(i)]),
                        dirSize, row.w - 20.0f - countWidth - 8.0f);
            renderer.drawText(label, Vec2{row.x + 10.0f, textY}, dirSize,
                              selected ? kText : kDim);
            renderer.drawText(countText, Vec2{row.right() - 10.0f - countWidth, textY}, dirSize,
                              kDim);
        }

        // 中间：绑定槽位。第一行是游戏音效名，第二行是当前绑定的文件（没绑就是 DEFAULT）
        const int slotLabelSize = cjk ? 12 : 8;
        renderer.drawText(ui(UiKey::Targets, cjk),
                          Vec2{layout.slotPanel.x + 12.0f, layout.slotPanel.y + 10.0f},
                          slotLabelSize, kDim);
        for (int i = 0; i < kSfxSlotCount; ++i) {
            const Rect row = layout.slotRow[i];
            const bool hot = inside(row, mouse);
            const bool selected = i == soundSlot_;
            if (selected) {
                glass::drawCard(renderer, row, glass::tint(kAccent, 55),
                                tileStyle(true, hot, kAccent));
            } else if (hot) {
                renderer.drawRect(row, Rgba{255, 255, 255, 14});
            }
            renderer.drawText(ui(kSfxSlotLabels[i], cjk),
                              Vec2{row.x + 8.0f, row.y + 2.0f}, slotLabelSize,
                              selected ? kText : kDim);
            std::string bound = ui(UiKey::SlotDefault, cjk);
            if (i < static_cast<int>(soundBindings_.size()) && !soundBindings_[i].empty()) {
                bound = soundBaseName(soundBindings_[static_cast<std::size_t>(i)]);
            }
            renderer.drawText(fitTail(renderer, bound, cjk ? 10 : 8, row.w - 16.0f),
                              Vec2{row.x + 8.0f, row.y + 15.0f}, cjk ? 10 : 8,
                              selected ? kText : kDim);
        }
        const bool hasPick = soundPick_ >= 0;
        bool hasBinding = false;
        if (soundSlot_ >= 0 && soundSlot_ < static_cast<int>(soundBindings_.size())) {
            hasBinding = !soundBindings_[static_cast<std::size_t>(soundSlot_)].empty();
        }
        widgets::button(renderer, layout.bindButton, ui(UiKey::Bind, cjk),
                        hasPick && inside(layout.bindButton, mouse), false,
                        hasPick ? kText : kDim);
        widgets::button(renderer, layout.clearButton, ui(UiKey::ClearBinding, cjk),
                        hasBinding && inside(layout.clearButton, mouse), false,
                        hasBinding ? kText : kDim);

        // 右边：文件列表 + 翻页
        int first = 0;
        int total = 0;
        if (soundDirIndex_ >= 0 && soundDirIndex_ < static_cast<int>(soundDirs_.size())) {
            const std::size_t dir = static_cast<std::size_t>(soundDirIndex_);
            first = soundDirStart_[dir];
            total = soundDirCount_[dir];
        }
        const int pageCount = std::max(1, (total + kSoundPerPage - 1) / kSoundPerPage);
        const int pageIndex = std::min(soundPage_, pageCount - 1);
        const int pageFirst = first + pageIndex * kSoundPerPage;
        const int pageEnd = std::min(first + total, pageFirst + kSoundPerPage);

        const int nameSize = cjk ? 12 : 8;
        for (int i = 0; pageFirst + i < pageEnd; ++i) {
            const int index = pageFirst + i;
            const Rect row = layout.fileRow[i];
            const bool hot = inside(row, mouse);
            const bool picked = index == soundPick_;
            if (picked) {
                glass::drawCard(renderer, row, glass::tint(kAccent, 55),
                                tileStyle(true, hot, kAccent));
            } else if (hot) {
                renderer.drawRect(row, Rgba{255, 255, 255, 14});
            }
            renderer.drawText(
                fitTail(renderer, soundBaseName(soundFiles_[static_cast<std::size_t>(index)]),
                        nameSize, row.w - 20.0f),
                Vec2{row.x + 10.0f, row.center().y - (cjk ? 7.0f : 5.0f)}, nameSize,
                picked ? kText : kDim);
        }

        widgets::button(renderer, layout.prev, ui(UiKey::PrevPage, cjk),
                        inside(layout.prev, mouse), false, pageIndex > 0 ? kText : kDim);
        widgets::button(renderer, layout.next, ui(UiKey::NextPage, cjk),
                        inside(layout.next, mouse), false,
                        pageIndex + 1 < pageCount ? kText : kDim);
        const std::string pageText = std::to_string(pageIndex + 1) + " / " +
                                     std::to_string(pageCount) + "  -  " +
                                     std::to_string(total) + " FILES";
        widgets::textAtCenterX(renderer, pageText, (layout.prev.right() + layout.next.x) * 0.5f,
                               layout.prev.center().y - (cjk ? 8.0f : 4.0f), cjk ? 12 : 8, kDim);

        widgets::button(renderer, layout.back, ui(UiKey::Back, cjk), inside(layout.back, mouse));
        renderer.drawText(ui(UiKey::PreviewHint, cjk),
                          Vec2{layout.back.right() + 18.0f,
                               layout.back.center().y - (cjk ? 8.0f : 6.0f)},
                          cjk ? 14 : 8, kDim);
        if (!audioAvailable_) {
            const std::string broken = ui(UiKey::AudioBroken, cjk);
            renderer.drawText(
                broken,
                Vec2{width - 40.0f - static_cast<float>(renderer.measureText(broken, 16)),
                     layout.back.center().y - 8.0f},
                16, kWarn);
        }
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
    widgets::button(renderer, layout.bettingButton, ui(UiKey::Betting, cjk),
                    inside(layout.bettingButton, mouse));
    widgets::button(renderer, layout.ffaButton, ui(UiKey::FreeForAll, cjk),
                    inside(layout.ffaButton, mouse));
    widgets::button(renderer, layout.teamsButton, ui(UiKey::TeamBattle, cjk),
                    inside(layout.teamsButton, mouse));
    widgets::button(renderer, layout.rosterButton, ui(UiKey::ViewCharacters, cjk),
                    inside(layout.rosterButton, mouse));
    widgets::button(renderer, layout.mapsButton, ui(UiKey::ViewMaps, cjk),
                    inside(layout.mapsButton, mouse));
    widgets::button(renderer, layout.settingsButton, ui(UiKey::Settings, cjk),
                    inside(layout.settingsButton, mouse));
    widgets::button(renderer, layout.quitButton, ui(UiKey::QuitGame, cjk),
                    inside(layout.quitButton, mouse), true, kDim);

    drawLanguageButton(renderer, layout.languageButton, mouse, cjk, cjkFontAvailable_);
    drawSoundButton(renderer, layout.soundButton, mouse, soundVolume_, cjk);
    widgets::button(renderer, layout.bgmButton,
                    ui(bgmEnabled_ ? UiKey::BgmOn : UiKey::BgmOff, cjk),
                    inside(layout.bgmButton, mouse), false, bgmEnabled_ ? kText : kDim);

    if (confirmOpen_) {
        widgets::confirmDialog(renderer, layout.dialog, layout.yesButton, layout.noButton,
                               ui(UiKey::QuitConfirm, cjk), cjk, mouse);
    }
}

Rgba Menu::background() const { return kBackground; }

bool Menu::wantsStart() const { return startRequested_; }
bool Menu::wantsRoster() const { return rosterRequested_; }
bool Menu::wantsMaps() const { return mapsRequested_; }
bool Menu::wantsFfa() const { return ffaRequested_; }
bool Menu::wantsTeams() const { return teamsRequested_; }
bool Menu::wantsBetting() const { return bettingRequested_; }
bool Menu::wantsBettingStart() const { return bettingStartRequested_; }

void Menu::openBetting(const std::string& leftId, const std::string& rightId, float balance) {
    bettingBalance_ = balance < 0.0f ? 0.0f : balance;
    betStakePreset_ = 0;
    betStakeAmount_ = kBetStakeSteps[0];
    betAllIn_ = false;
    betSide_ = -1;
    betInsured_ = false;
    bettingRequested_ = false;
    bettingStartRequested_ = false;
    bettingLeftIndex_ = 0;
    bettingRightIndex_ = 0;
    if (pack_ == nullptr) {
        return;
    }
    const int count = static_cast<int>(pack_->characters.size());
    if (count == 0) {
        return;
    }
    bettingRightIndex_ = count > 1 ? 1 : 0;
    for (int i = 0; i < count; ++i) {
        if (pack_->characters[static_cast<std::size_t>(i)].id == leftId) {
            bettingLeftIndex_ = i;
        }
        if (pack_->characters[static_cast<std::size_t>(i)].id == rightId) {
            bettingRightIndex_ = i;
        }
    }
}

float Menu::bettingStake() const {
    if (betAllIn_ && pack_ != nullptr) {
        // 全押：先付保费，剩下的当注金；取整到 1 币（零头留在余额里）。
        return std::floor(allInStake(bettingBalance_, 0.5f, pack_->betting.vig, betInsured_));
    }
    return betStakeAmount_;
}

bool Menu::bettingInsured() const { return betInsured_; }

int Menu::bettingSide() const { return betSide_; }

float Menu::bettingPremium() const {
    if (pack_ == nullptr) {
        return 0.0f;
    }
    return insurancePremium(0.5f, bettingStake(), pack_->betting.vig);
}

bool Menu::bettingCanStart() const {
    if (pack_ == nullptr || betSide_ < 0) {
        return false;
    }
    const float stake = bettingStake();
    // 上限只约束四档注额；全押 / 半押是玩家显式选的金额，可以超过 maxStake。
    if (stake < pack_->betting.minStake) {
        return false;
    }
    const float total = stake + (betInsured_ ? bettingPremium() : 0.0f);
    return bettingBalance_ + 0.001f >= total;
}

const std::string& Menu::bettingLeftId() const {
    static const std::string empty;
    if (pack_ == nullptr || bettingLeftIndex_ < 0 ||
        bettingLeftIndex_ >= static_cast<int>(pack_->characters.size())) {
        return empty;
    }
    return pack_->characters[static_cast<std::size_t>(bettingLeftIndex_)].id;
}

const std::string& Menu::bettingRightId() const {
    static const std::string empty;
    if (pack_ == nullptr || bettingRightIndex_ < 0 ||
        bettingRightIndex_ >= static_cast<int>(pack_->characters.size())) {
        return empty;
    }
    return pack_->characters[static_cast<std::size_t>(bettingRightIndex_)].id;
}
int Menu::teamCount() const { return teamCount_; }
const std::vector<int>& Menu::teamOrder(int team) const {
    return teamOrder_[team < 0 ? 0 : (team >= kTeamCount ? kTeamCount - 1 : team)];
}
bool Menu::relayEnabled() const { return relay_; }
int Menu::teamTotalCount() const {
    int total = 0;
    for (int team = 0; team < teamCount_; ++team) {
        total += static_cast<int>(teamOrder_[team].size());
    }
    return total;
}
bool Menu::teamsReady() const {
    if (teamTotalCount() > kMaxFighters) {
        return false;
    }
    // 每个启用中的队都要至少 1 人：空队开打等于那队直接不存在
    for (int team = 0; team < teamCount_; ++team) {
        if (teamOrder_[team].empty()) {
            return false;
        }
    }
    return teamTotalCount() >= 2;
}
bool Menu::wantsBegin() const { return beginRequested_; }
bool Menu::wantsBack() const { return backRequested_; }
bool Menu::wantsQuit() const { return quitRequested_; }
bool Menu::wantsNewMap() const { return newMapRequested_; }
bool Menu::wantsEditMap() const { return editMapRequested_; }
bool Menu::wantsLanguageToggle() const { return languageRequested_; }

void Menu::setSoundVolume(int volume) { soundVolume_ = volume; }
int Menu::soundVolume() const { return soundVolume_; }
bool Menu::wantsSoundChange() const { return soundChanged_; }
void Menu::clearSoundChange() { soundChanged_ = false; }

void Menu::setSoundFiles(std::vector<std::string> files) {
    // 进页面时 Game 会重扫一遍（挑素材的人常常一边往目录里塞文件一边试听）：
    // 能停回原来的目录就停回去，找不到才退回第一个。
    std::string keepDir;
    if (soundDirIndex_ >= 0 && soundDirIndex_ < static_cast<int>(soundDirs_.size())) {
        keepDir = soundDirs_[static_cast<std::size_t>(soundDirIndex_)];
    }
    soundFiles_ = std::move(files);
    soundDirs_.clear();
    soundDirStart_.clear();
    soundDirCount_.clear();

    // 清单在 Game 那边按路径排过序，同一目录的文件一定挨着：扫一遍切段就够了
    std::size_t i = 0;
    while (i < soundFiles_.size()) {
        const std::size_t slash = soundFiles_[i].find_last_of("/\\");
        const std::string dir =
            slash == std::string::npos ? std::string() : soundFiles_[i].substr(0, slash);
        std::size_t end = i + 1;
        while (end < soundFiles_.size()) {
            const std::string& next = soundFiles_[end];
            const std::size_t nextSlash = next.find_last_of("/\\");
            const std::string nextDir =
                nextSlash == std::string::npos ? std::string() : next.substr(0, nextSlash);
            if (nextDir != dir) {
                break;
            }
            ++end;
        }
        soundDirs_.push_back(dir);
        soundDirStart_.push_back(static_cast<int>(i));
        soundDirCount_.push_back(static_cast<int>(end - i));
        i = end;
    }
    soundDirIndex_ = 0;
    for (int i = 0; i < static_cast<int>(soundDirs_.size()); ++i) {
        if (soundDirs_[static_cast<std::size_t>(i)] == keepDir) {
            soundDirIndex_ = i;
            break;
        }
    }
    if (keepDir.empty()) {
        soundPage_ = 0;
    }
    soundPick_ = -1;
}

void Menu::setAudioAvailable(bool available) { audioAvailable_ = available; }

bool Menu::wantsSettings() const { return settingsRequested_; }
void Menu::setSettingsTab(int tab) { settingsTab_ = tab < 0 ? 0 : (tab > 2 ? 2 : tab); }
int Menu::settingsTab() const { return settingsTab_; }
void Menu::clearSettingsRequest() { settingsRequested_ = false; }
bool Menu::wantsPreview() const { return previewRequested_; }
const std::string& Menu::previewPath() const { return previewPath_; }
void Menu::clearPreview() { previewRequested_ = false; }
int Menu::bgmRequest() const { return bgmRequest_; }
void Menu::clearBgmRequest() { bgmRequest_ = -1; }

void Menu::setSoundBindings(const std::vector<std::string>& paths) {
    soundBindings_ = paths;
    soundBindings_.resize(static_cast<std::size_t>(kSfxSlotCount));
}

bool Menu::wantsBind() const { return bindRequested_; }
int Menu::bindSlot() const { return soundSlot_; }
bool Menu::bindClear() const { return bindClear_; }
void Menu::clearBind() { bindRequested_ = false; }

const std::string& Menu::selectedSoundPath() const {
    static const std::string empty;
    if (soundPick_ >= 0 && soundPick_ < static_cast<int>(soundFiles_.size())) {
        return soundFiles_[static_cast<std::size_t>(soundPick_)];
    }
    return empty;
}

void Menu::setBgmEnabled(bool enabled) { bgmEnabled_ = enabled; }
bool Menu::bgmEnabled() const { return bgmEnabled_; }
bool Menu::wantsBgmToggle() const { return bgmToggleRequested_; }
void Menu::clearBgmToggle() { bgmToggleRequested_ = false; }

bool Menu::wantsSelect() const { return selectChanged_; }
bool Menu::wantsCharSelect() const { return charChanged_; }
void Menu::clearSelectionSounds() {
    selectChanged_ = false;
    charChanged_ = false;
}

void Menu::clearRequests() {
    startRequested_ = false;
    rosterRequested_ = false;
    mapsRequested_ = false;
    ffaRequested_ = false;
    teamsRequested_ = false;
    bettingRequested_ = false;
    bettingStartRequested_ = false;
    beginRequested_ = false;
    backRequested_ = false;
    quitRequested_ = false;
    languageRequested_ = false;
    newMapRequested_ = false;
    editMapRequested_ = false;
    soundChanged_ = false;
    settingsRequested_ = false;
    previewRequested_ = false;
    bgmRequest_ = -1;
    bindRequested_ = false;
    bindClear_ = false;
    bgmToggleRequested_ = false;
    selectChanged_ = false;
    charChanged_ = false;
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
