#pragma once

// 界面固定文案的中英对照表。
//
// 角色名、技能名不在这里：它们来自 content 的 name.en / name.zh（见 Names.hpp）。
// 这里只放代码里写死的 UI 文字（按钮、HUD、结算）。
//
// 用法：ui(UiKey::StartGame, chinese) 返回 const char*，可以直接传给 drawText。

#include <cstdio>
#include <string>

namespace orbduel {

enum class UiKey {
    Title,        // ORBDUEL / 斗球球
    Subtitle,     // TWO ORBS - ONE ARENA / 球王擂台赛
    Player,       // PLAYER / 玩家
    Enemy,        // ENEMY / 敌人
    StatHp,       // HP / 血量
    StatMass,     // MASS / 质量
    StatSpeed,    // SPEED / 速度
    StatSkill,    // SKILL / 技能
    StartGame,    // START GAME / 开始游戏
    QuitGame,     // QUIT GAME / 退出游戏
    QuitConfirm,  // QUIT GAME? / 确定退出？
    Yes,          // YES / 确定
    No,           // NO / 取消
    NoSkill,      // no skill / 无技能
    ZoneClosing,  // ZONE CLOSING / 缩圈中
    Draw,         // DRAW / 平局
    Wins,         // WINS / 获胜
    SpeedLabel,   // SPEED / 速度（倍速按钮前缀）
    ToggleToZh,   // 英文模式下按钮显示「中文」（点它切中文）；中文模式显示 EN
    NoCjkFont,    // NO CJK FONT（没有中文字体时按钮上的提示）
    SelectTitle,  // SELECT FIGHTER / 选择角色（选角页标题）
    Fight,        // FIGHT / 开战（选角页开始对局）
    Back,         // BACK / 返回（选角页回主菜单）
    ViewCharacters, // CHARACTERS / 查看角色（主菜单第三个按钮）
    RosterTitle,  // ROSTER / 角色图鉴（图鉴页标题）
    SkillActive,  // ACTIVE / 主动
    SkillPassive, // PASSIVE / 被动
    SkillCooldown, // COOLDOWN / 冷却
    ViewMaps,     // MAPS / 查看地图（主菜单第四个按钮）
    MapsTitle,    // ARENAS / 地图一览（地图页标题）
    StatSize,     // SIZE / 尺寸
    StatShrink,   // SHRINK / 缩圈

    // ---- 随机事件页 ----
    ViewEvents,      // EVENTS / 随机事件（主菜单第五个按钮）
    EventsTitle,     // EVENT SETTINGS / 随机事件设置
    PerMatch,        // PER MATCH / 每局数量
    Interval,        // INTERVAL / 间隔
    Auto,            // AUTO / 自动
    Unlimited,       // UNLIMITED / 不限
    EventsHint,      // 0 = UNLIMITED/AUTO, ALL OFF = NONE / 0 = 不限 / 自动 · 全关 = 本局没有随机物
    KindZoneDamage,  // ARTILLERY / 炮击
    KindZoneSlow,    // MUD / 泥沼
    KindPortal,      // PORTAL / 传送门
    KindPickup,      // PICKUP / 拾取物
    KindLauncher,    // LAUNCHER / 弹射板
    KindSpike,       // SPIKE / 尖刺
    KindBlock,       // BLOCK / 掩体
    KindMeteor,      // METEOR / 陨石雨
    KindSwap,        // SWAP / 换位
    PickupSection,   // PICKUP TYPES / 拾取物细分
    PickupHeal,      // HEAL / 回血
    PickupShield,    // SHIELD / 护盾
    PickupCooldown,  // CD RESET / 减CD
    PickupBounce,    // BOUNCE / 反弹
    RandomOff,       // RANDOM OFF / 随机关闭

    // ---- 多球混战页 ----
    FreeForAll,      // FREE FOR ALL / 多球混战（主菜单第二个按钮）
    FfaTitle,        // FREE FOR ALL / 多球混战（选球页标题）
    FfaHint,         // CLICK AN ORB TO ADD IT - 2 TO 8 / 点球加入 · 2~8 个

    // ---- 团队作战页 ----
    TeamBattle,      // TEAM BATTLE / 团队作战（主菜单第三个按钮 + 页标题）
    TeamsHint,       // CLICK A CHARACTER TO PUT IT IN THAT TEAM / 点框里的角色 = 加入该队
    TeamCount,       // TEAMS / 队伍数
    TeamRed,         // TEAM RED / 红队
    TeamBlue,        // TEAM BLUE / 蓝队
    TeamGreen,       // TEAM GREEN / 绿队
    TeamYellow,      // TEAM YELLOW / 黄队

    // ---- 地图编辑器 ----
    NewMap,          // NEW MAP / 新建地图
    EditMap,         // EDIT / 编辑（地图页选中自建图时出现）
    CustomTag,       // CUSTOM / 自建
    EditorTitle,     // MAP EDITOR / 地图编辑器
    EditorHint,      // CLICK TO PLACE - DRAG TO MOVE - RIGHT CLICK TO DELETE - SNAP TO GRID / 点一下放置 · 拖动移动 · 右键删除 · 吸附网格
    EditorTool,      // TOOL / 工具
    ToolSelect,      // SELECT / 选择
    ToolCircle,      // CIRCLE / 圆形
    ToolBarH,        // BAR - / 横条
    ToolBarV,        // BAR | / 竖条
    EditorStyle,     // STYLE / 配色
    StyleCyber,      // CYBER / 赛博
    StyleLava,       // LAVA / 熔岩
    StyleForest,     // FOREST / 森林
    StyleMono,       // MONO / 灰白
    PresetFast,      // FAST / 快
    PresetNormal,    // NORMAL / 中
    PresetSlow,      // SLOW / 慢
    SizeSmall,       // SMALL / 小
    SizeMedium,      // MED / 中
    SizeLarge,       // LARGE / 大
    EditorSave,      // SAVE / 保存
    EditorCancel,    // CANCEL / 取消
    EditorDelete,    // DELETE / 删除此图
    DeleteConfirm,   // DELETE THIS MAP? / 删除这张地图？
    IssueObstacleBounds, // OBSTACLE OUTSIDE ARENA / 障碍物超出场地
    IssueTooMany,        // MAX 12 OBSTACLES / 障碍物最多 12 个
    IssueWrite,          // SAVE FAILED / 保存失败
    EditorArena,         // ARENA / 场地
    ObstacleCount,       // OBSTACLES / 障碍物

    // ---- 音量（主菜单右上角 SOUND 按钮）----
    Sound,               // SOUND / 音效
    SoundOff,            // OFF / 关

    // ---- 音效试听页（SOUND LAB）----
    SoundLab,            // SOUND LAB / 音效试听（主菜单入口）
    BgmMenu,             // MENU BGM / 菜单曲
    BgmMatch,            // MATCH BGM / 对局曲
    BgmOn,               // BGM ON / 音乐开
    BgmOff,              // BGM OFF / 音乐关
    PreviewHint,         // CLICK A FILE TO PREVIEW / 点文件名试听
    PrevPage,            // PREV / 上一页
    NextPage,            // NEXT / 下一页
    AudioBroken,         // AUDIO OFF / 音频不可用

    // ---- 音效绑定（顺序和 kSfxSlotCount 一致，见 Menu.hpp）----
    Targets,             // TARGETS / 绑定槽位
    Bind,                // BIND / 绑定
    ClearBinding,        // CLEAR / 清除
    SlotDefault,         // DEFAULT / 默认
    SfxHitLight,         // HIT LIGHT / 轻撞击
    SfxHitHeavy,         // HIT HEAVY / 重撞击
    SfxWall,             // WALL / 撞墙
    SfxSkillImpact,      // SKILL HIT / 技能命中
    SfxSkillBurst,       // SKILL BURST / 技能爆开
    SfxKo,               // KO / KO
    SfxRoundStart,       // ROUND START / 开场
    SfxRoundWin,         // WIN / 胜利
    SfxRoundLose,        // LOSE / 失败
    SfxUiClick,          // UI CLICK / 按钮点击
    SfxUiPage,           // PAGE SWITCH / 页面切换
    SfxObstacleCrush,    // OBSTACLE / 障碍压碎
    SfxSkillCast,        // SKILL CAST / 技能施放
    SfxUiSelect,         // SELECT / 选择
    SfxCharSelect,       // CHARACTER / 选择角色
    SfxDamage,           // DAMAGE / 受击

    // ---- 设置页 ----
    Settings,            // SETTINGS / 设置（主菜单第五个按钮）

    // ---- 接力（车轮战）----
    Relay,               // RELAY / 接力（Teams 页开关）
    RelayHint,           // WINNER STAYS - USE THE ARROWS TO SET THE ORDER / 胜者留场 · 用箭头调顺序
    Round,               // ROUND / 回合
    Next,                // NEXT / 下一个
    SuddenDeath,         // SUDDEN DEATH / 决胜时刻
    Remaining,           // LEFT / 剩余

    // ---- 竞猜模式（ADR-062 阶段 2）----
    Betting,             // BETTING / 竞猜（主菜单入口）
    BettingTitle,        // PLACE YOUR BET / 赛前押注
    Odds,                // ODDS / 赔率
    Stake,               // STAKE / 注额
    Insurance,           // INSURANCE / 保险
    Premium,             // PREMIUM / 保费
    BetA,                // BET A / 押 A
    BetB,                // BET B / 押 B
    Balance,             // BALANCE / 余额
    Start,               // START / 开始
    WindowOpen,          // WINDOW OPEN / 可加注
    NextWindow,          // NEXT WINDOW / 下个窗口
    WindowClosed,        // BETTING CLOSED / 已封盘
    AddStake,            // ADD / 加注
    SettleTitle,         // SETTLEMENT / 结算
    YourBet,             // YOUR BET / 押注
    Result,              // RESULT / 结果
    Returned,            // RETURNED / 返还
    Profit,              // PROFIT / 盈亏
    NextRound,           // NEXT ROUND / 下一局
    MainMenu,            // MAIN MENU / 主菜单
    BetWin,              // WIN / 赢
    BetLose,             // LOSE / 输
    BetVoidConfirm,      // VOID BET? STAKE LOST / 作废注单？本金不退
    AllIn,               // ALL IN / 全押
    Half,                // HALF / 半押
    Match,               // MATCH / 对局
    Shrink,              // SHRINK / 缩圈
    Toxic,               // TOXIC / 毒物
};

namespace detail {

struct UiEntry {
    const char* en;
    const char* zh;
};

// 顺序必须和 UiKey 完全一致。
constexpr UiEntry kUiEntries[] = {
    {"ORBDUEL", "斗球球"},
    {"TWO ORBS - ONE ARENA", "球王擂台赛"},
    {"PLAYER", "玩家"},
    {"ENEMY", "敌人"},
    {"HP", "血量"},
    {"MASS", "质量"},
    {"SPEED", "速度"},
    {"SKILL", "技能"},
    {"START GAME", "开始游戏"},
    {"QUIT GAME", "退出游戏"},
    {"QUIT GAME?", "确定退出？"},
    {"YES", "确定"},
    {"NO", "取消"},
    {"no skill", "无技能"},
    {"ZONE CLOSING", "缩圈中"},
    {"DRAW", "平局"},
    {"WINS", "获胜"},
    {"SPEED", "速度"},
    {"中文", "EN"},
    {"NO CJK FONT", "NO CJK FONT"},
    {"SELECT FIGHTER", "选择角色"},
    {"FIGHT", "开战"},
    {"BACK", "返回"},
    {"CHARACTERS", "查看角色"},
    {"ROSTER", "角色图鉴"},
    {"ACTIVE", "主动"},
    {"PASSIVE", "被动"},
    {"COOLDOWN", "冷却"},
    {"MAPS", "查看地图"},
    {"ARENAS", "地图一览"},
    {"SIZE", "尺寸"},
    {"SHRINK", "缩圈"},
    {"EVENTS", "随机事件"},
    {"EVENT SETTINGS", "随机事件设置"},
    {"PER MATCH", "每局数量"},
    {"INTERVAL", "间隔"},
    {"AUTO", "自动"},
    {"UNLIMITED", "不限"},
    {"0 = UNLIMITED/AUTO, RANDOM OFF = TYPES MISSING", "0 = 不限 / 自动 · 随机关闭 = 本局少几类"},
    {"ARTILLERY", "炮击"},
    {"MUD", "泥沼"},
    {"PORTAL", "传送门"},
    {"PICKUP", "拾取物"},
    {"LAUNCHER", "弹射板"},
    {"SPIKE", "尖刺"},
    {"BLOCK", "掩体"},
    {"METEOR", "陨石雨"},
    {"SWAP", "换位"},
    {"PICKUP TYPES", "拾取物细分"},
    {"HEAL", "回血"},
    {"SHIELD", "护盾"},
    {"CD RESET", "减CD"},
    {"BOUNCE", "反弹"},
    {"RANDOM OFF", "随机关闭"},
    {"FREE FOR ALL", "多球混战"},
    {"FREE FOR ALL", "多球混战"},
    {"CLICK AN ORB TO ADD IT - 2 TO 8", "点球加入 · 2~8 个"},
    {"TEAM BATTLE", "团队作战"},
    {"CLICK A CHARACTER TO PUT IT IN THAT TEAM", "点框里的角色 = 加入该队"},
    {"TEAMS", "队伍数"},
    {"TEAM RED", "红队"},
    {"TEAM BLUE", "蓝队"},
    {"TEAM GREEN", "绿队"},
    {"TEAM YELLOW", "黄队"},
    {"NEW MAP", "新建地图"},
    {"EDIT", "编辑"},
    {"CUSTOM", "自建"},
    {"MAP EDITOR", "地图编辑器"},
    {"CLICK TO PLACE - DRAG TO MOVE - RIGHT CLICK TO DELETE - SNAP TO GRID", "点一下放置 · 拖动移动 · 右键删除 · 吸附网格"},
    {"TOOL", "工具"},
    {"SELECT", "选择"},
    {"CIRCLE", "圆形"},
    {"BAR -", "横条"},
    {"BAR |", "竖条"},
    {"STYLE", "配色"},
    {"CYBER", "赛博"},
    {"LAVA", "熔岩"},
    {"FOREST", "森林"},
    {"MONO", "灰白"},
    {"FAST", "快"},
    {"NORMAL", "中"},
    {"SLOW", "慢"},
    {"SMALL", "小"},
    {"MED", "中"},
    {"LARGE", "大"},
    {"SAVE", "保存"},
    {"CANCEL", "取消"},
    {"DELETE", "删除此图"},
    {"DELETE THIS MAP?", "删除这张地图？"},
    {"OBSTACLE OUTSIDE ARENA", "障碍物超出场地"},
    {"MAX 12 OBSTACLES", "障碍物最多 12 个"},
    {"SAVE FAILED", "保存失败"},
    {"ARENA", "场地"},
    {"OBSTACLES", "障碍物"},
    {"SOUND", "音效"},
    {"OFF", "关"},
    {"SOUND LAB", "音效试听"},
    {"MENU BGM", "菜单曲"},
    {"MATCH BGM", "对局曲"},
    {"BGM ON", "音乐开"},
    {"BGM OFF", "音乐关"},
    {"CLICK A FILE TO PREVIEW", "点文件名试听"},
    {"PREV", "上一页"},
    {"NEXT", "下一页"},
    {"AUDIO OFF", "音频不可用"},
    {"TARGETS", "绑定槽位"},
    {"BIND", "绑定"},
    {"CLEAR", "清除"},
    {"DEFAULT", "默认"},
    {"HIT LIGHT", "轻撞击"},
    {"HIT HEAVY", "重撞击"},
    {"WALL", "撞墙"},
    {"SKILL HIT", "技能命中"},
    {"SKILL BURST", "技能爆开"},
    {"KO", "KO"},
    {"ROUND START", "开场"},
    {"WIN", "胜利"},
    {"LOSE", "失败"},
    {"UI CLICK", "按钮点击"},
    {"PAGE SWITCH", "页面切换"},
    {"OBSTACLE", "障碍压碎"},
    {"SKILL CAST", "技能施放"},
    {"SELECT", "选择"},
    {"CHARACTER", "选择角色"},
    {"DAMAGE", "受击"},
    {"SETTINGS", "设置"},
    {"RELAY", "接力"},
    {"WINNER STAYS - USE THE ARROWS TO SET THE ORDER", "胜者留场 · 用箭头调顺序"},
    {"ROUND", "回合"},
    {"NEXT", "下一个"},
    {"SUDDEN DEATH", "决胜时刻"},
    {"LEFT", "剩余"},
    {"BETTING", "竞猜"},
    {"PLACE YOUR BET", "赛前押注"},
    {"ODDS", "赔率"},
    {"STAKE", "注额"},
    {"INSURANCE", "保险"},
    {"PREMIUM", "保费"},
    {"BET A", "押 A"},
    {"BET B", "押 B"},
    {"BALANCE", "余额"},
    {"START", "开始"},
    {"WINDOW OPEN", "可加注"},
    {"NEXT WINDOW", "下个窗口"},
    {"BETTING CLOSED", "已封盘"},
    {"ADD", "加注"},
    {"SETTLEMENT", "结算"},
    {"YOUR BET", "押注"},
    {"RESULT", "结果"},
    {"RETURNED", "返还"},
    {"PROFIT", "盈亏"},
    {"NEXT ROUND", "下一局"},
    {"MAIN MENU", "主菜单"},
    {"WIN", "赢"},
    {"LOSE", "输"},
    {"VOID BET? STAKE LOST", "作废注单？本金不退"},
    {"ALL IN", "全押"},
    {"HALF", "半押"},
    {"MATCH", "对局"},
    {"SHRINK", "缩圈"},
    {"TOXIC", "毒物"},
};

} // namespace detail

// chinese=true 返回中文，否则英文。
inline const char* ui(UiKey key, bool chinese) {
    const detail::UiEntry& entry = detail::kUiEntries[static_cast<int>(key)];
    if (chinese) {
        return entry.zh;
    }
    return entry.en;
}

// 团队作战的队伍名：0..3 = RED / BLUE / GREEN / YELLOW，越界按 0 号队算。
inline const char* teamName(int team, bool chinese) {
    switch (team) {
    case 1:
        return ui(UiKey::TeamBlue, chinese);
    case 2:
        return ui(UiKey::TeamGreen, chinese);
    case 3:
        return ui(UiKey::TeamYellow, chinese);
    default:
        return ui(UiKey::TeamRed, chinese);
    }
}

// 倍速按钮文字："SPEED 2x" / "速度 2x"。整数档不显示小数。
inline std::string speedButtonText(float speed, bool chinese) {
    char buffer[32];
    const float rounded = static_cast<float>(static_cast<int>(speed + 0.5f));
    if (speed - rounded < 0.01f && rounded - speed < 0.01f) {
        std::snprintf(buffer, sizeof(buffer), "%s %.0fx", ui(UiKey::SpeedLabel, chinese),
                      static_cast<double>(speed));
    } else {
        std::snprintf(buffer, sizeof(buffer), "%s %.1fx", ui(UiKey::SpeedLabel, chinese),
                      static_cast<double>(speed));
    }
    return std::string(buffer);
}

// 音量按钮文字："SOUND 66%" / "音效 66%"，静音时是 "SOUND OFF" / "音效 关"。
inline std::string soundButtonText(int volume, bool chinese) {
    std::string label = ui(UiKey::Sound, chinese);
    label += ' ';
    if (volume <= 0) {
        label += ui(UiKey::SoundOff, chinese);
    } else {
        label += std::to_string(volume) + "%";
    }
    return label;
}

// SOUND 按钮的档位循环：0 -> 33 -> 66 -> 100 -> 0。对局里的 M 键也走这一套。
inline int nextSoundVolume(int volume) {
    if (volume <= 0) {
        return 33;
    }
    if (volume < 50) {
        return 66;
    }
    if (volume < 90) {
        return 100;
    }
    return 0;
}

// 结算倒计时："RETURNING IN 5   R = REMATCH" / "5 秒后返回   R = 重开"。
// 中英语序不同，所以整句拼，不做单词替换。
inline std::string returningText(int seconds, bool chinese) {
    if (chinese) {
        return std::to_string(seconds) + " 秒后返回   R = 重开";
    }
    return "RETURNING IN " + std::to_string(seconds) + "   R = REMATCH";
}

} // namespace orbduel
