#pragma once

// 非对局页面：主菜单（开始 / 竞猜 / 多球混战 / 团队作战 / 查看角色 / 查看地图 / 设置 / 退出 / 语言 / 音量 / BGM）、
// 竞猜赛前面板（左右球卡 + 赔率 + 注额 + 押注方向 + 保险）、
// 选角页（左右各选一个球 + 开战）、图鉴页（左边网格列表，右边当前角色的球体 / 属性 / 技能说明）、
// 地图页（左边网格列表，右边按 map.json 实时画的地图缩略图 + 缩圈参数）、多球混战页（左边角色网格
// 点一下加入/移出，右边已选名单 + 地图条 + FIGHT）、团队作战页（顶部选 2~4 队，每队一个框，框里
// 列出所有角色，点一下加入该队）、设置页（顶部两个页签：随机事件 / 音效）。
//
// 不变量（菜单契约）：
//   1. 只读 ContentPack，不修改任何内容数据
//   2. 不推进时钟与物理：菜单帧不算进对局时间
//   3. 选择结果以 pack 里的下标保存，换内容包后必须重新 open()
//   4. 键盘只响应 ESC，且只在主菜单里用（关退出确认框）；页面之间的切换由 Game 处理
//   5. 语言按钮只发「想切语言」的请求（wantsLanguageToggle），真正的语言状态由 Game 持有
//   6. 当前在哪一页由 Game 决定：update/draw 每帧传入 Page；Menu 只在本页内留状态
//      （选角下标、设置页当前看哪个页签 settingsTab_）
//   7. SOUND 按钮同理：只发「想改音量」的请求（wantsSoundChange），真音量与落盘由 Game 持有
//   8. 设置页的音效页签：文件清单由 Game 扫盘后灌入（setSoundFiles），Menu 不读文件系统，
//      只显示文件名、发「试听哪一个」的请求（wantsPreview / bgmRequest），播放由 Game 调 audio 完成
//      设置页 = Events / SoundLab 两块内容的壳：update/draw 收到 Page::Settings 时按页签转发

#include <string>
#include <vector>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/core/Types.hpp"
#include "orbduel/render/AssetCache.hpp"
#include "orbduel/render/Renderer.hpp"

namespace orbduel {

// 音效试听页可绑定的游戏音效槽位数。
// 顺序是固定契约：Game 的槽位表（Sfx + sound_map 键）和 UiText 的槽位文案都按这个顺序排。
// 前 12 个有内置默认音；后 4 个（UI 点击 / 页面切换 / 障碍压碎 / 技能施放）默认静音，等用户绑。
inline constexpr int kSfxSlotCount = 16;

// 团队作战页最多几支队伍（屏幕上一排放得下 4 个框）。队伍号 0..kTeamCount-1 对应
// RED / BLUE / GREEN / YELLOW，队伍色与文案见 render/ui 的 kTeamColors / teamName。
inline constexpr int kTeamCount = 4;

class Menu {
public:
    enum class Page {
        Main,    // 主菜单：标题 + START GAME + CHARACTERS + MAPS + EVENTS + QUIT GAME + 右上角语言按钮
        Betting, // 竞猜赛前面板：两张球卡 + 赔率 + 注额步进 + 押 A/B + 保险 + START
        Select,  // 选角页：上方左右当前所选 + 下方左右网格 + BACK / FIGHT
        Roster,  // 图鉴页：左边网格列表 + 右边当前角色的球体 / 属性 / 技能说明
        Maps,    // 地图页：左边网格列表 + 右边缩略图 / 尺寸 / 缩圈节奏
        Events,  // 随机事件页：按 kind 开关 + 每局生成数量
        Ffa,     // 多球混战页：左边角色网格（点一下加入/移出）+ 右边已选清单与地图条
        Teams,   // 团队作战页：顶部选队伍数，每个队一个框，点框里的角色 = 加入该队
        SoundLab, // 音效试听页：左边目录、右边文件列表，点文件名即播
        MatchRules, // 对局规则页：终结方式（缩圈 / 全图毒物）
        Settings, // 设置页：顶部三个页签，复用 Events / MatchRules / SoundLab 三块内容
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
    bool wantsBetting() const; // 主菜单点了 BETTING：Game 切到竞猜赛前面板
    bool wantsRoster() const;  // 主菜单点了 CHARACTERS：Game 切到图鉴页
    bool wantsMaps() const;    // 主菜单点了 MAPS：Game 切到地图页
    bool wantsFfa() const;     // 主菜单点了 FREE FOR ALL：Game 切到多球混战页
    bool wantsTeams() const;   // 主菜单点了 TEAM BATTLE：Game 切到团队作战页
    bool wantsBegin() const;   // 选角页 / 多球混战页点了 FIGHT：Game 按当前选择开局
    bool wantsBack() const;    // 选角页 / 图鉴页 / 地图页点了 BACK（或按 ESC）：Game 切回主菜单
    bool wantsQuit() const;

    // ---- 竞猜赛前面板（ADR-062 阶段 2）----
    // Game 选好这一局的双方并灌入余额；注额 / 方向 / 保险由 Menu 自己留状态。
    void openBetting(const std::string& leftId, const std::string& rightId, float balance);
    bool wantsBettingStart() const;   // 点了 START：Game 扣注金并开局
    int bettingSide() const;          // 0 = 左/A，1 = 右/B，-1 = 还没选
    float bettingStake() const;
    bool bettingInsured() const;
    float bettingPremium() const;     // 按 50/50 赔率算好的精算保费
    const std::string& bettingLeftId() const;
    const std::string& bettingRightId() const;
    // 地图页右下角「新建地图」/ 选中自建图时旁边的「编辑」：Game 打开编辑器
    bool wantsNewMap() const;
    bool wantsEditMap() const;
    // 点了语言按钮：Game 负责翻转语言并重新绘制
    bool wantsLanguageToggle() const;
    void clearRequests();

    // ---- 音量（主菜单右上角 SOUND 按钮）----
    // 音量的所有权在 Game（真音量 + 落盘都在那边），Menu 只拿一份副本供显示和点击；
    // 改完置 wantsSoundChange()，由 Game 取走并落盘。
    void setSoundVolume(int volume);
    int soundVolume() const;
    bool wantsSoundChange() const;
    void clearSoundChange();

    // ---- 音效试听页（SOUND LAB）----
    // 文件清单由 Game 扫 content/audio/ 后灌进来：Menu 不碰文件系统，只显示和发请求。
    // 绝对路径；显示时只取 audio/ 之后的那一段。目录分组按路径前缀现算。
    void setSoundFiles(std::vector<std::string> files);
    // 音频没起来时（--no-audio / 没声卡）页面上给一句提示。
    void setAudioAvailable(bool available);
    // 点了某个文件：Game 用 previewPath() 去播，播完 clearPreview()。
    bool wantsPreview() const;
    const std::string& previewPath() const;
    void clearPreview();
    // BGM 试听请求：0 = 菜单曲，1 = 对局曲，2 = 关；-1 = 没有请求。
    int bgmRequest() const;
    void clearBgmRequest();

    // ---- 设置页（Settings）----
    // 主菜单的 SETTINGS 进这一页：顶部两个页签，内容分别复用随机事件页和音效试听页。
    // Menu 只记「现在看哪个页签」，真正的设置数据还是各页那一套。
    bool wantsSettings() const;
    void setSettingsTab(int tab);   // 0 = 随机事件，1 = 音效
    int settingsTab() const;
    void clearSettingsRequest();

    // ---- 音效绑定（试听页）----
    // 绑定表由 Game 持有并落盘（sound_map.json）：下标 = 槽位，值是相对 content 根的路径，
    // 空串 = 用内置默认。Menu 只负责显示文件名和发请求。
    void setSoundBindings(const std::vector<std::string>& paths);
    // 点了 BIND（把当前选中的文件绑到 bindSlot()）或 CLEAR（清掉该槽位的绑定）。
    bool wantsBind() const;
    int bindSlot() const;
    bool bindClear() const;
    void clearBind();
    // 当前选中的试听文件（绝对路径）；没选过是空串。
    const std::string& selectedSoundPath() const;

    // 选择反馈：选中列表项 / 换角色时各发一次请求，Game 负责放对应音效。
    bool wantsSelect() const;
    bool wantsCharSelect() const;
    void clearSelectionSounds();

    // ---- BGM 总开关（主菜单右上角 / 试听页顶栏的 BGM 按钮）----
    // 状态归 Game 持有（落盘 sound.json 的 bgm 字段）；Menu 只显示和发「想切」的请求。
    void setBgmEnabled(bool enabled);
    bool bgmEnabled() const;
    bool wantsBgmToggle() const;
    void clearBgmToggle();

    // 当前选中的角色 id；内容为空时返回空串。
    const std::string& leftId() const;
    const std::string& rightId() const;
    // 地图页当前选中的地图 id；内容为空时返回空串。
    const std::string& selectedMapId() const;
    // 多球混战页：每个角色是否入选（下标和 pack.characters 对齐）。
    // 选了 < 2 个时 FIGHT 是灰的，wantsBegin() 不会置位。
    const std::vector<char>& ffaSelected() const;

    // ---- 团队作战页 ----
    // 当前队伍数（2 ~ kTeamCount）。teamOrder(k) 是该队按「入场顺序」排好的角色下标
    // （下标和 pack.characters 对齐）；同一个角色可以同时出现在多个队里（镜像对战）。
    // 普通团队战：球序号 = 依次遍历各队、每队按这个顺序；接力模式：这个顺序就是换人顺序。
    int teamCount() const;
    const std::vector<int>& teamOrder(int team) const;
    // 接力（车轮战）开关：打开时锁 2 队，每队同时只上 1 个，死了按 teamOrder 换下一个。
    // 状态只在本次运行内保留（进菜单不会重置，重启回到关）。
    bool relayEnabled() const;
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
    // 团队作战页当前选了几个球（FIGHT 的可用条件、计数显示共用）。
    int teamTotalCount() const;
    // 团队作战页能不能开打：每个启用中的队都至少 1 人，且总数 ≤ kMaxFighters。
    bool teamsReady() const;
    // 竞猜面板能不能 START：选了方向、余额够注金 + 保费。
    bool bettingCanStart() const;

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
    bool ffaRequested_ = false;
    std::vector<char> ffaSelected_;   // 多球混战页的勾选状态，下标和 pack.characters 对齐
    bool teamsRequested_ = false;
    int teamCount_ = 2;                              // 团队作战页当前几队
    std::vector<int> teamOrder_[kTeamCount];         // [队] = 按入场顺序排的角色下标
    bool relay_ = false;                             // 接力（车轮战）开关
    bool hazardChanged_ = false;
    HazardSettings hazardSettings_{};

    // ---- 竞猜赛前面板 ----
    bool bettingRequested_ = false;
    bool bettingStartRequested_ = false;
    int bettingLeftIndex_ = 0;    // 只给竞猜面板用，不动 leftIndex_ / rightIndex_
    int bettingRightIndex_ = 0;
    float betStakeAmount_ = 10.0f;  // 当前注额（档位见 betStakePreset_）
    int betStakePreset_ = 0;        // 0..3 = 四档；-1 = 全押 / 半押算出来的金额
    bool betAllIn_ = false;         // 全押：注额按当前现金和保险状态实时算
    int betSide_ = -1;            // -1 = 没选，0 = A，1 = B
    bool betInsured_ = false;
    float bettingBalance_ = 0.0f;

    bool cjkFontAvailable_ = true;
    int soundVolume_ = 66;        // 和 usersettings 的默认值一致
    bool soundChanged_ = false;

    // ---- 音效试听页 ----
    // soundFiles_ 按路径排好序；soundDirs_ 是按父目录切出来的连续段，
    // 每段从 soundDirStart_ 开始、共 soundDirCount_ 个文件。
    std::vector<std::string> soundFiles_;
    std::vector<std::string> soundDirs_;
    std::vector<int> soundDirStart_;
    std::vector<int> soundDirCount_;
    int soundDirIndex_ = 0;
    int soundPage_ = 0;
    int soundPick_ = -1;          // 当前选中 / 正在试听的文件下标
    bool previewRequested_ = false;
    std::string previewPath_;
    int bgmRequest_ = -1;
    bool settingsRequested_ = false;
    int settingsTab_ = 0;    bool audioAvailable_ = true;
    std::vector<std::string> soundBindings_;   // 下标 = 槽位，相对路径；空 = 内置默认
    int soundSlot_ = 0;                        // 当前选中的绑定槽位
    bool bindRequested_ = false;
    bool bindClear_ = false;
    bool bgmEnabled_ = true;
    bool bgmToggleRequested_ = false;
    bool selectChanged_ = false;
    bool charChanged_ = false;
};

} // namespace orbduel
