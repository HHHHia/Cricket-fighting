#pragma once

// 随机事件设置的落地文件（不进 content/，也不进 git）：
//   %LOCALAPPDATA%\OrbDuel\events.json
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
    }
    return "";
}

// 存档位置，按顺序尝试：
//   1. %LOCALAPPDATA%\OrbDuel\events.json（正式位置）
//   2. <当前目录>\user\events.json（用户目录写不进去时的退路：绿色版 / 受限环境）
// 没有 LOCALAPPDATA（非 Windows）只用第 2 个。
inline std::vector<std::filesystem::path> settingsCandidates() {
    std::vector<std::filesystem::path> paths;
    if (const char* base = std::getenv("LOCALAPPDATA")) {
        paths.push_back(std::filesystem::path(base) / "OrbDuel" / "events.json");
    }
    std::error_code ec;
    paths.push_back(std::filesystem::current_path(ec) / "user" / "events.json");
    return paths;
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
    if (!stream) {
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
    return settings;
}

// 写设置。按 settingsCandidates() 的顺序找第一个写得进去的位置；
// 全失败只记日志：设置丢了就丢了，不能因为写盘失败卡住游戏。
inline bool saveHazardSettings(const HazardSettings& settings) {
    nlohmann::json kinds = nlohmann::json::object();
    for (std::size_t i = 0; i < kHazardKindCount; ++i) {
        kinds[kindKey(static_cast<HazardKind>(i))] = settings.kindEnabled[i];
    }
    nlohmann::json root;
    root["format"] = 1;
    root["maxPerMatch"] = settings.maxPerMatch;
    root["interval"] = settings.intervalSec;
    root["kinds"] = kinds;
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

} // namespace usersettings
} // namespace orbduel
