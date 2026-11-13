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

// 结算倒计时："RETURNING IN 5   R = REMATCH" / "5 秒后返回   R = 重开"。
// 中英语序不同，所以整句拼，不做单词替换。
inline std::string returningText(int seconds, bool chinese) {
    if (chinese) {
        return std::to_string(seconds) + " 秒后返回   R = 重开";
    }
    return "RETURNING IN " + std::to_string(seconds) + "   R = REMATCH";
}

} // namespace orbduel
