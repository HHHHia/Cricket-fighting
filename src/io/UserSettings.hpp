#pragma once

// 随机事件设置的落地文件（不进 content/，也不进 git）：
//   %LOCALAPPDATA%\OrbDuel\events.json
// 音量与 BGM 开关的落地文件（同一个目录）：
//   %LOCALAPPDATA%\OrbDuel\sound.json
//   长这样：{"format": 1, "volume": 66, "bgm": true}（bgm = 背景音乐总开关）
// 音效绑定的落地文件（同一个目录）：
//   %LOCALAPPDATA%\OrbDuel\sound_map.json
//
// 音效绑定长这样（手改也行，坏掉就当没有，绝不阻止启动）：
//   {"format": 1, "slots": {"hit_heavy": "audio/kenney/impact-sounds/impactPunch_heavy_000.ogg"}}
// 路径一律相对 content 根，换机器 / 换盘符还能用；文件被删了由 audio 回退内置默认。
//
// 为什么单独一层 io：这是「用户偏好落盘」，既不是角色 / 技能那种内容数据，
// 也不是 game 层该操心的界面逻辑；换内容包、换地图都应该沿用同一份设置。
// 内容里能不能生成某一类事件由 HazardDef::enabled 决定，这里只做「运行时再收一遍」。
//
// 文件长这样（手改也行，坏掉就当没有，绝不阻止启动）：
//   {"format": 1, "maxPerMatch": 3, "interval": 10,
//    "kinds": {"zone_damage": true, "zone_slow": true, "portal": true,
//              "pickup": true, "launcher": true, "spike": true}}
//
// interval = 两拍之间的秒数；缺省或 0 = AUTO（按内容模板自己的 firstAt / interval）。

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/core/Log.hpp"

namespace orbduel {
namespace usersettings {

// 第一次启动（还没有存档）时的默认值：每局 3 个随机物。
inline constexpr int kDefaultMaxPerMatch = 3;

// kind 的存档键名。必须和 HazardKind 的声明顺序一一对应。
inline const char* kindKey(HazardKind kind) {
    switch (kind) {
    case HazardKind::ZoneDamage:
        return "zone_damage";
    case HazardKind::ZoneSlow:
        return "zone_slow";
    case HazardKind::Portal:
        return "portal";
    case HazardKind::Pickup:
        return "pickup";
    case HazardKind::Launcher:
        return "launcher";
    case HazardKind::Spike:
        return "spike";
    case HazardKind::Block:
        return "block";
    case HazardKind::Meteor:
        return "meteor";
    case HazardKind::Swap:
        return "swap";
    }
    return "";
}

// 存档位置，按顺序尝试：
//   1. %LOCALAPPDATA%\OrbDuel\<file>（正式位置）
//   2. <当前目录>\user\<file>（用户目录写不进去时的退路：绿色版 / 受限环境）
// 没有 LOCALAPPDATA（非 Windows）只用第 2 个。
inline std::vector<std::filesystem::path> settingsCandidatesFor(const char* fileName) {
    std::vector<std::filesystem::path> paths;
    if (const char* base = std::getenv("LOCALAPPDATA")) {
        paths.push_back(std::filesystem::path(base) / "OrbDuel" / fileName);
    }
    std::error_code ec;
    paths.push_back(std::filesystem::current_path(ec) / "user" / fileName);
    return paths;
}

inline std::vector<std::filesystem::path> settingsCandidates() {
    return settingsCandidatesFor("events.json");
}

// 读设置：没有存档 = 用默认值（不记日志）；坏掉 / 缺字段 = 尽量读，读不了的项留默认。
inline HazardSettings loadHazardSettings() {
    HazardSettings settings;
    settings.maxPerMatch = kDefaultMaxPerMatch;

    std::ifstream stream;
    std::filesystem::path file;
    for (const std::filesystem::path& candidate : settingsCandidates()) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(candidate, ec)) {
            continue;
        }
        stream.open(candidate);
        if (stream) {
            file = candidate;
            break;
        }
    }
    // 注意用 is_open() 而不是 !stream：默认构造的 ifstream 没有 failbit，
    // 一个候选都没打开时 `!stream` 仍然是 false，会误记一行「loaded」再解析空流。
    if (!stream.is_open()) {
        return settings;
    }
    log::info("events settings: loaded " + file.string());

    nlohmann::json root;
    try {
        stream >> root;
    } catch (const std::exception&) {
        log::warn("events settings unreadable, using defaults: " + file.string());
        return settings;
    }

    if (root.contains("maxPerMatch") && root["maxPerMatch"].is_number_integer()) {
        const int value = root["maxPerMatch"].get<int>();
        settings.maxPerMatch = std::max(0, std::min(kHazardMaxPerMatchLimit, value));
    }
    if (root.contains("interval") && root["interval"].is_number_integer()) {
        // 小于最小档位的手改值当作 AUTO：宁可回到「跟内容走」，也不要一个 1 秒的拍子。
        const int value = std::max(0, std::min(kHazardIntervalMax, root["interval"].get<int>()));
        settings.intervalSec = value < kHazardIntervalMin ? 0 : value;
    }
    if (root.contains("kinds") && root["kinds"].is_object()) {
        const nlohmann::json& kinds = root["kinds"];
        for (std::size_t i = 0; i < kHazardKindCount; ++i) {
            const char* key = kindKey(static_cast<HazardKind>(i));
            if (kinds.contains(key) && kinds[key].is_boolean()) {
                settings.kindEnabled[i] = kinds[key].get<bool>();
            }
        }
    }
    // 拾取物细分（ADR-058）：老存档没有这一段 → 四项都留默认（全开）。
    if (root.contains("pickups") && root["pickups"].is_object()) {
        const nlohmann::json& pickups = root["pickups"];
        for (std::size_t i = 0; i < kPickupOpCount; ++i) {
            const char* key = pickupOpKey(static_cast<int>(i));
            if (pickups.contains(key) && pickups[key].is_boolean()) {
                settings.pickupEnabled[i] = pickups[key].get<bool>();
            }
        }
    }
    if (root.contains("randomOff") && root["randomOff"].is_number_integer()) {
        settings.randomOffKinds =
            std::max(0, std::min(kHazardRandomOffMax, root["randomOff"].get<int>()));
    }
    // 终结方式：只有明确写 "poison" 才换；缺字段 / 写错都回到缩圈（回归基线靠这个默认值）。
    if (root.contains("endgame") && root["endgame"].is_string()) {
        settings.poisonEndgame = root["endgame"].get<std::string>() == "poison";
    }
    return settings;
}

// 写设置。按 settingsCandidates() 的顺序找第一个写得进去的位置；
// 全失败只记日志：设置丢了就丢了，不能因为写盘失败卡住游戏。
inline bool saveHazardSettings(const HazardSettings& settings) {
    nlohmann::json kinds = nlohmann::json::object();
    for (std::size_t i = 0; i < kHazardKindCount; ++i) {
        kinds[kindKey(static_cast<HazardKind>(i))] = settings.kindEnabled[i];
    }
    nlohmann::json pickups = nlohmann::json::object();
    for (std::size_t i = 0; i < kPickupOpCount; ++i) {
        pickups[pickupOpKey(static_cast<int>(i))] = settings.pickupEnabled[i];
    }
    nlohmann::json root;
    root["format"] = 1;
    root["maxPerMatch"] = settings.maxPerMatch;
    root["interval"] = settings.intervalSec;
    root["kinds"] = kinds;
    root["pickups"] = pickups;
    root["randomOff"] = settings.randomOffKinds;
    root["endgame"] = settings.poisonEndgame ? "poison" : "shrink";
    const std::string body = root.dump(2) + "\n";

    std::string lastError;
    for (const std::filesystem::path& file : settingsCandidates()) {
        std::error_code ec;
        if (!file.parent_path().empty()) {
            std::filesystem::create_directories(file.parent_path(), ec);
        }
        if (ec) {
            lastError = file.parent_path().string() + " (" + ec.message() + ")";
            continue;
        }
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        if (!out) {
            lastError = file.string() + " (open failed)";
            continue;
        }
        out << body;
        if (!out) {
            lastError = file.string() + " (write failed)";
            continue;
        }
        return true;
    }
    log::warn("events settings: cannot save (" + lastError + ")");
    return false;
}

// ---- 音量与 BGM 开关 ----
// volume：0..100，0 = 全静音；默认 66（和 Menu 的初始档一致）。
// bgm：背景音乐总开关，默认开。关掉只停 BGM，音效照放。
// 坏文件、越界值一律回到默认/边界，绝不因为设置文件坏了就让游戏没声音或者崩。

inline constexpr int kDefaultSoundVolume = 66;
inline constexpr bool kDefaultBgmEnabled = true;

struct SoundSettings {
    int volume = kDefaultSoundVolume;
    bool bgmEnabled = kDefaultBgmEnabled;
};

inline bool isValidSoundVolume(int volume) {
    return volume >= 0 && volume <= 100;
}

// 读设置：没有存档或读不出来 = 默认值；缺字段的那一项留默认。
inline SoundSettings loadSoundSettings() {
    SoundSettings settings;
    std::ifstream stream;
    std::filesystem::path file;
    for (const std::filesystem::path& candidate : settingsCandidatesFor("sound.json")) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(candidate, ec)) {
            continue;
        }
        stream.open(candidate);
        if (stream) {
            file = candidate;
            break;
        }
    }
    if (!stream.is_open()) {
        return settings;
    }
    nlohmann::json root;
    try {
        stream >> root;
    } catch (const std::exception&) {
        log::warn("sound settings unreadable, using default: " + file.string());
        return settings;
    }
    if (root.contains("volume") && root["volume"].is_number_integer()) {
        // 手改的越界值夹回 0..100，而不是整份丢掉
        settings.volume = std::max(0, std::min(100, root["volume"].get<int>()));
    }
    if (root.contains("bgm") && root["bgm"].is_boolean()) {
        settings.bgmEnabled = root["bgm"].get<bool>();
    }
    return settings;
}

// 写设置：写不进去只记日志（设置丢了就丢了，不能卡住游戏）。
inline bool saveSoundSettings(const SoundSettings& settings) {
    nlohmann::json root;
    root["format"] = 1;
    root["volume"] = std::max(0, std::min(100, settings.volume));
    root["bgm"] = settings.bgmEnabled;
    const std::string body = root.dump(2) + "\n";

    std::string lastError;
    for (const std::filesystem::path& file : settingsCandidatesFor("sound.json")) {
        std::error_code ec;
        if (!file.parent_path().empty()) {
            std::filesystem::create_directories(file.parent_path(), ec);
        }
        if (ec) {
            lastError = file.parent_path().string() + " (" + ec.message() + ")";
            continue;
        }
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        if (!out) {
            lastError = file.string() + " (open failed)";
            continue;
        }
        out << body;
        if (!out) {
            lastError = file.string() + " (write failed)";
            continue;
        }
        return true;
    }
    log::warn("sound settings: cannot save (" + lastError + ")");
    return false;
}

// ---- 音效绑定 ----
// 键是 game 那边的槽位名（hit_light / hit_heavy / wall / skill_impact / skill_burst /
// ko / round_start / round_win / round_lose），值是相对 content 根的路径。
// 读不出来 = 空表（全部用内置默认）；单项坏掉只跳过那一项。

inline std::vector<std::pair<std::string, std::string>> loadSoundMap() {
    std::vector<std::pair<std::string, std::string>> entries;
    std::ifstream stream;
    std::filesystem::path file;
    for (const std::filesystem::path& candidate : settingsCandidatesFor("sound_map.json")) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(candidate, ec)) {
            continue;
        }
        stream.open(candidate);
        if (stream) {
            file = candidate;
            break;
        }
    }
    if (!stream.is_open()) {
        return entries;
    }

    nlohmann::json root;
    try {
        stream >> root;
    } catch (const std::exception&) {
        log::warn("sound map unreadable, using defaults: " + file.string());
        return entries;
    }
    if (!root.contains("slots") || !root["slots"].is_object()) {
        return entries;
    }
    for (const auto& item : root["slots"].items()) {
        if (!item.value().is_string()) {
            continue;
        }
        const std::string path = item.value().get<std::string>();
        if (!path.empty()) {
            entries.emplace_back(item.key(), path);
        }
    }
    if (!entries.empty()) {
        log::info("sound map: loaded " + file.string());
    }
    return entries;
}

// 写绑定表。写不进去只记日志：绑定丢了就丢了，不能卡住游戏。
inline bool saveSoundMap(const std::vector<std::pair<std::string, std::string>>& entries) {
    nlohmann::json slots = nlohmann::json::object();
    for (const auto& [key, path] : entries) {
        if (!path.empty()) {
            slots[key] = path;
        }
    }
    nlohmann::json root;
    root["format"] = 1;
    root["slots"] = slots;
    const std::string body = root.dump(2) + "\n";

    std::string lastError;
    for (const std::filesystem::path& file : settingsCandidatesFor("sound_map.json")) {
        std::error_code ec;
        if (!file.parent_path().empty()) {
            std::filesystem::create_directories(file.parent_path(), ec);
        }
        if (ec) {
            lastError = file.parent_path().string() + " (" + ec.message() + ")";
            continue;
        }
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        if (!out) {
            lastError = file.string() + " (open failed)";
            continue;
        }
        out << body;
        if (!out) {
            lastError = file.string() + " (write failed)";
            continue;
        }
        return true;
    }
    log::warn("sound map: cannot save (" + lastError + ")");
    return false;
}

} // namespace usersettings
} // namespace orbduel
