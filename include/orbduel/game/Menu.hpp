#pragma once

// 非对局页面：主菜单（开始 / 多球混战 / 查看角色 / 查看地图 / 随机事件 / 退出 / 语言）、选角页（左右各选
// 一个球 + 开战）、图鉴页（左边网格列表，右边当前角色的球体 / 属性 / 技能说明）、地图页（左边网格列表，
// 右边按 map.json 实时画的地图缩略图 + 缩圈参数）、多球混战页（左边角色网格点一下加入/移出，
// 右边已选名单 + 地图条 + FIGHT）。
//
// 不变量（菜单契约）：
//   1. 只读 ContentPack，不修改任何内容数据
//   2. 不推进时钟与物理：菜单帧不算进对局时间
//   3. 选择结果以 pack 里的下标保存，换内容包后必须重新 open()
//   4. 键盘只响应 ESC，且只在主菜单里用（关退出确认框）；页面之间的切换由 Game 处理
//   5. 语言按钮只发「想切语言」的请求（wantsLanguageToggle），真正的语言状态由 Game 持有
//   6. 当前在哪一页由 Game 决定：update/draw 每帧传入 Page，Menu 自己不留页面状态

#include <string>
#include <vector>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/core/Types.hpp"
#include "orbduel/render/AssetCache.hpp"
#include "orbduel/render/Renderer.hpp"

namespace orbduel {

class Menu {
public:
    enum class Page {
        Main,    // 主菜单：标题 + START GAME + CHARACTERS + MAPS + EVENTS + QUIT GAME + 右上角语言按钮
        Select,  // 选角页：上方左右当前所选 + 下方左右网格 + BACK / FIGHT
        Roster,  // 图鉴页：左边网格列表 + 右边当前角色的球体 / 属性 / 技能说明
        Maps,    // 地图页：左边网格列表 + 右边缩略图 / 尺寸 / 缩圈节奏
        Events,  // 随机事件页：按 kind 开关 + 每局生成数量
        Ffa,     // 多球混战页：左边角色网格（点一下加入/移出）+ 右边已选清单与地图条
    };

    // 用当前对战角色打开菜单；id 找不到就退回 pack 里第 0 / 第 1 个角色。
    // cjkFontAvailable=false 时语言按钮置灰不可点（切了也显示不出中文）。
    void open(const ContentPack& pack, const std::string& leftId, const std::string& rightId,
              bool cjkFontAvailable = true);

    // 处理一帧输入。必须在 renderer.pumpEvents() 之后、draw() 之前调用。
    void update(Renderer& renderer, Page page);

    // 画一帧。调用方负责 beginFrame() / endFrame()；chineseLabels 决定名字用中文还是英文。
    void draw(Renderer& renderer, AssetCache& assets, const std::string& contentRoot,
              bool chineseLabels, Page page) const;

    // 清屏用的底色，两个页面共用。
    Rgba background() const;

    bool wantsStart() const;   // 主菜单点了 START GAME：Game 切到选角页
    bool wantsRoster() const;  // 主菜单点了 CHARACTERS：Game 切到图鉴页
    bool wantsMaps() const;    // 主菜单点了 MAPS：Game 切到地图页
    bool wantsEvents() const;  // 主菜单点了 EVENTS：Game 切到随机事件页
    bool wantsFfa() const;     // 主菜单点了 FREE FOR ALL：Game 切到多球混战页
    bool wantsBegin() const;   // 选角页 / 多球混战页点了 FIGHT：Game 按当前选择开局
    bool wantsBack() const;    // 选角页 / 图鉴页 / 地图页点了 BACK（或按 ESC）：Game 切回主菜单
    bool wantsQuit() const;
    // 地图页右下角「新建地图」/ 选中自建图时旁边的「编辑」：Game 打开编辑器
    bool wantsNewMap() const;
    bool wantsEditMap() const;
    // 点了语言按钮：Game 负责翻转语言并重新绘制
    bool wantsLanguageToggle() const;
    void clearRequests();

    // 当前选中的角色 id；内容为空时返回空串。
    const std::string& leftId() const;
    const std::string& rightId() const;
    // 地图页当前选中的地图 id；内容为空时返回空串。
    const std::string& selectedMapId() const;
    // 多球混战页：每个角色是否入选（下标和 pack.characters 对齐）。
    // 选了 < 2 个时 FIGHT 是灰的，wantsBegin() 不会置位。
    const std::vector<char>& ffaSelected() const;
    // 保存完新图后让地图页直接停在那张图上（找不到就忽略）。
    void selectMap(const std::string& id);

    // ---- 随机事件页 ----
    // 设置的所有权在 Game（读盘 / 存盘都在那边），Menu 只拿一份副本改，
    // 改完置 wantsHazardChange()，由 Game 取走并落盘。
    void setHazardSettings(const HazardSettings& settings);
    const HazardSettings& hazardSettings() const;
    bool wantsHazardChange() const;
    void clearHazardChange();

private:
    // 多球混战页当前选了几个（FIGHT 的可用条件、计数显示共用）。
    int ffaCount() const;

    const ContentPack* pack_ = nullptr;
    int leftIndex_ = 0;
    int rightIndex_ = 0;
    int rosterIndex_ = 0;   // 图鉴页右边正在看哪个角色
    int mapIndex_ = 0;      // 地图页右边正在看哪张图
    bool confirmOpen_ = false;
    bool startRequested_ = false;
    bool beginRequested_ = false;
    bool backRequested_ = false;
    bool quitRequested_ = false;
    bool languageRequested_ = false;
    bool rosterRequested_ = false;
    bool mapsRequested_ = false;
    bool newMapRequested_ = false;
    bool editMapRequested_ = false;
    bool eventsRequested_ = false;
    bool ffaRequested_ = false;
    std::vector<char> ffaSelected_;   // 多球混战页的勾选状态，下标和 pack.characters 对齐
    bool hazardChanged_ = false;
    HazardSettings hazardSettings_{};
    bool cjkFontAvailable_ = true;
};

} // namespace orbduel
