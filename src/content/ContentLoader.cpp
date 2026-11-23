#include "orbduel/content/ContentLoader.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>

#include <nlohmann/json.hpp>

#include "orbduel/content/MapWriter.hpp"
#include "orbduel/core/Log.hpp"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace orbduel {

namespace {

// ---------- JSON 小工具（缺字段/类型不对时退回默认值，不让解析炸掉） ----------

float readFloat(const json& object, const char* key, float fallback) {
    auto it = object.find(key);
    if (it == object.end() || !it->is_number()) {
        return fallback;
    }
    return it->get<float>();
}

int readInt(const json& object, const char* key, int fallback) {
    auto it = object.find(key);
    if (it == object.end() || !it->is_number_integer()) {
        return fallback;
    }
    return it->get<int>();
}


std::string readString(const json& object, const char* key, const std::string& fallback) {
    auto it = object.find(key);
    if (it == object.end() || !it->is_string()) {
        return fallback;
    }
    return it->get<std::string>();
}

Vec2 readVec2(const json& object, const char* key, Vec2 fallback) {
    auto it = object.find(key);
    if (it == object.end() || !it->is_array() || it->size() != 2) {
        return fallback;
    }
    // 元素也必须是数字：["a", "b"] 这种长度对、类型错的值，get<float>() 会抛异常并整个进程退出。
    if (!(*it)[0].is_number() || !(*it)[1].is_number()) {
        log::warn(std::string("字段 \"") + key + "\" 不是数字数组，已退回默认值");
        return fallback;
    }
    return Vec2{(*it)[0].get<float>(), (*it)[1].get<float>()};
}

bool readBool(const json& object, const char* key, bool fallback) {
    auto it = object.find(key);
    if (it == object.end() || !it->is_boolean()) {
        return fallback;
    }
    return it->get<bool>();
}

Rgba readRgba(const json& object, const char* key, Rgba fallback) {
    auto it = object.find(key);
    if (it == object.end() || !it->is_array() || it->size() != 4) {
        return fallback;
    }
    for (const json& channel : *it) {
        if (!channel.is_number()) {
            log::warn(std::string("字段 \"") + key + "\" 不是数字数组，已退回默认值");
            return fallback;
        }
    }
    Rgba color;
    color.r = static_cast<unsigned char>((*it)[0].get<int>());
    color.g = static_cast<unsigned char>((*it)[1].get<int>());
    color.b = static_cast<unsigned char>((*it)[2].get<int>());
    color.a = static_cast<unsigned char>((*it)[3].get<int>());
    return color;
}

LocalizedText readName(const json& object) {
    LocalizedText name;
    auto it = object.find("name");
    if (it != object.end() && it->is_object()) {
        name.en = readString(*it, "en", "");
        name.zh = readString(*it, "zh", "");
    }
    return name;
}

// 技能的一句话效果说明；没写就保持空串（图鉴页会跳过这一行）
LocalizedText readDesc(const json& object) {
    LocalizedText desc;
    auto it = object.find("desc");
    if (it != object.end() && it->is_object()) {
        desc.en = readString(*it, "en", "");
        desc.zh = readString(*it, "zh", "");
    }
    return desc;
}

// 枚举解析：不认识的写法必须报出来，不能静默回落成另一个枚举。
// 反例：把 "passive" 拼成 "passiv" 会变成主动 cooldown 技能，还会连带触发
// 「最多 1 个主动」的误报，定位成本很高。
void addIssue(std::vector<LoadIssue>& issues, IssueSeverity severity,
              const std::string& source, const std::string& message);

std::string unknownEnumMessage(const char* field, const std::string& text) {
    return std::string(field) + " 不认识: \"" + text + "\"";
}

TriggerKind parseTriggerKind(const std::string& text, std::vector<LoadIssue>& issues,
                             const std::string& source) {
    if (text == "cooldown") { return TriggerKind::Cooldown; }
    if (text == "on_hit") { return TriggerKind::OnHit; }
    if (text == "on_hit_by") { return TriggerKind::OnHitBy; }
    if (text == "on_low_hp") { return TriggerKind::OnLowHp; }
    if (text == "on_wall_bounce") { return TriggerKind::OnWallBounce; }
    if (text == "manual") { return TriggerKind::Manual; }
    if (text == "passive") { return TriggerKind::Passive; }
    addIssue(issues, IssueSeverity::Error, source, unknownEnumMessage("trigger.kind", text));
    return TriggerKind::Cooldown;
}

ModifierOp parseModifierOp(const std::string& text, std::vector<LoadIssue>& issues,
                           const std::string& source,
                           const char* field = "modifiers[].op") {
    if (text == "add_speed") { return ModifierOp::AddSpeed; }
    if (text == "shield") { return ModifierOp::Shield; }
    if (text == "lifesteal") { return ModifierOp::Lifesteal; }
    if (text == "slow_field") { return ModifierOp::SlowField; }
    if (text == "teleport") { return ModifierOp::Teleport; }
    if (text == "resize") { return ModifierOp::Resize; }
    if (text == "bounce_boost") { return ModifierOp::BounceBoost; }
    if (text == "heal") { return ModifierOp::Heal; }
    if (text == "pierce") { return ModifierOp::Pierce; }
    if (text == "cooldown_reset") { return ModifierOp::CooldownReset; }
    if (text == "wall_gain") { return ModifierOp::WallGain; }
    addIssue(issues, IssueSeverity::Error, source, unknownEnumMessage(field, text));
    return ModifierOp::AddSpeed;
}

// 地图随机事件的 kind。位置不写：运行时用独立 Rng 抽样（ADR-023）。
HazardKind parseHazardKind(const std::string& text, std::vector<LoadIssue>& issues,
                           const std::string& source) {
    if (text == "zone_damage") { return HazardKind::ZoneDamage; }
    if (text == "zone_slow") { return HazardKind::ZoneSlow; }
    if (text == "portal") { return HazardKind::Portal; }
    if (text == "pickup") { return HazardKind::Pickup; }
    if (text == "launcher") { return HazardKind::Launcher; }
    if (text == "spike") { return HazardKind::Spike; }
    if (text == "block") { return HazardKind::Block; }
    if (text == "meteor") { return HazardKind::Meteor; }
    if (text == "swap") { return HazardKind::Swap; }
    addIssue(issues, IssueSeverity::Error, source, unknownEnumMessage("hazards[].kind", text));
    return HazardKind::ZoneDamage;
}

Curve parseCurve(const std::string& text, std::vector<LoadIssue>& issues,
                 const std::string& source) {
    if (text == "linear") { return Curve::Linear; }
    if (text == "ease_out") { return Curve::EaseOut; }
    if (text == "ease_in_out") { return Curve::EaseInOut; }
    addIssue(issues, IssueSeverity::Error, source, unknownEnumMessage("modifiers[].curve", text));
    return Curve::Linear;
}

// 导弹弹幕的圆心（ADR-044）：对手 / 自己 / 两者中点。
MissileCenter parseMissileCenter(const std::string& text, std::vector<LoadIssue>& issues,
                                 const std::string& source) {
    if (text == "foe") { return MissileCenter::Foe; }
    if (text == "self") { return MissileCenter::Self; }
    if (text == "midpoint") { return MissileCenter::Midpoint; }
    addIssue(issues, IssueSeverity::Error, source, unknownEnumMessage("missile.center", text));
    return MissileCenter::Foe;
}

VfxType parseVfxType(const std::string& text, std::vector<LoadIssue>& issues,
                     const std::string& source) {
    if (text == "burst") { return VfxType::Burst; }
    if (text == "trail") { return VfxType::Trail; }
    if (text == "ring") { return VfxType::Ring; }
    if (text == "flash") { return VfxType::Flash; }
    if (text == "screen_shake") { return VfxType::ScreenShake; }
    if (text == "hit_stop") { return VfxType::HitStop; }
    addIssue(issues, IssueSeverity::Error, source, unknownEnumMessage("vfx[].type", text));
    return VfxType::Burst;
}

VfxOn parseVfxOn(const std::string& text, std::vector<LoadIssue>& issues,
                 const std::string& source) {
    if (text == "cast") { return VfxOn::Cast; }
    if (text == "hit") { return VfxOn::Hit; }
    if (text == "expire") { return VfxOn::Expire; }
    addIssue(issues, IssueSeverity::Error, source, unknownEnumMessage("vfx[].on", text));
    return VfxOn::Cast;
}

void addIssue(std::vector<LoadIssue>& issues, IssueSeverity severity,
              const std::string& source, const std::string& message) {
    issues.push_back(LoadIssue{severity, source, message});
    if (severity == IssueSeverity::Error) {
        log::error(source + ": " + message);
    } else {
        log::warn(source + ": " + message);
    }
}

// 危险物（ADR-048）的取值校验：solid 与 zone 两种形态共用一套范围检查。
void checkHazardSpec(const HazardSpec& spec, std::vector<LoadIssue>& issues,
                     const std::string& source) {
    if (spec.radius <= 0.0f) {
        addIssue(issues, IssueSeverity::Error, source, "hazard.radius 必须大于 0");
    }
    if (spec.life < 0.0f) {
        addIssue(issues, IssueSeverity::Error, source, "hazard.life 不能为负（0 = 不消失）");
    }
    if (spec.maxAlive < 1 || spec.maxAlive > 8) {
        addIssue(issues, IssueSeverity::Error, source, "hazard.maxAlive 落在 1~8");
    }
    if (spec.count < 1 || spec.count > 8) {
        addIssue(issues, IssueSeverity::Error, source, "hazard.count 落在 1~8");
    }
    if (spec.ringRadius < 0.0f) {
        addIssue(issues, IssueSeverity::Error, source, "hazard.ringRadius 不能为负");
    }
    if (spec.dps < 0.0f || spec.contactDamage < 0.0f) {
        addIssue(issues, IssueSeverity::Error, source, "hazard.dps / contactDamage 不能为负");
    }
    if (spec.slowScale < 0.0f || spec.slowScale > 1.0f) {
        addIssue(issues, IssueSeverity::Error, source, "hazard.slowScale 落在 0~1");
    }
    if (spec.hitsToBreak < 0 || spec.hitsToBreak > 8) {
        addIssue(issues, IssueSeverity::Error, source, "hazard.hitsToBreak 落在 0~8（0 = 撞不碎）");
    }
}

// ---------- 各类内容 ----------

// 读一个 JSON 文件；打不开就当这个文件不存在（不记 issue），解析失败记一条 Error。
bool readJsonFile(const fs::path& file, const std::string& source, std::vector<LoadIssue>& issues,
                  json& root) {
    std::ifstream stream(file);
    if (!stream) {
        return false;
    }
    try {
        stream >> root;
    } catch (const std::exception& error) {
        addIssue(issues, IssueSeverity::Error, source,
                 std::string("JSON 解析失败: ") + error.what());
        return false;
    }
    return true;
}

// 按路径排好序列出 dir 下的子目录（wantDirs）或 .json 文件。三种内容都用它。
std::vector<fs::path> sortedEntries(const fs::path& dir, bool wantDirs) {
    std::vector<fs::path> entries;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        bool match = false;
        if (wantDirs) {
            match = entry.is_directory(ec);
        } else {
            match = entry.is_regular_file(ec) && entry.path().extension() == ".json";
        }
        if (match) {
            entries.push_back(entry.path());
        }
    }
    std::sort(entries.begin(), entries.end());
    return entries;
}

void loadSkills(const fs::path& dir, ContentPack& pack, std::vector<LoadIssue>& issues) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        addIssue(issues, IssueSeverity::Error, "skills", "目录不存在");
        return;
    }

    for (const fs::path& file : sortedEntries(dir, false)) {
        json root;
        if (!readJsonFile(file, "skills/" + file.stem().string(), issues, root)) {
            continue;
        }

        SkillDef def;
        def.format = readInt(root, "format", 1);
        def.id = readString(root, "id", file.stem().string());
        def.name = readName(root);
        def.desc = readDesc(root);
        def.sourceFile = "skills/" + file.filename().string();
        def.sfx = readString(root, "sfx", "");

        if (root.contains("trigger") && root["trigger"].is_object()) {
            const json& trigger = root["trigger"];
            def.trigger.kind =
                parseTriggerKind(readString(trigger, "kind", "cooldown"), issues, def.sourceFile);
            def.trigger.cooldown = readFloat(trigger, "cooldown", 5.0f);
            def.trigger.hpBelow = readFloat(trigger, "hpBelow", 0.3f);
        }

        if (root.contains("charge") && root["charge"].is_object()) {
            const json& charge = root["charge"];
            def.charge.enabled = true;
            def.charge.duration = readFloat(charge, "duration", 3.0f);
            def.charge.durationMin = readFloat(charge, "durationMin", 0.0f);
            def.charge.durationLearningCasts = readInt(charge, "durationLearningCasts", 10);
            def.charge.releaseSpeed = readFloat(charge, "releaseSpeed", 500.0f);
            def.charge.aimLag = readFloat(charge, "aimLag", 0.3f);
            def.charge.aimJitterDeg = readFloat(charge, "aimJitterDeg", 6.0f);
            def.charge.aimLagMin = readFloat(charge, "aimLagMin", 0.05f);
            def.charge.aimJitterMinDeg = readFloat(charge, "aimJitterMinDeg", 0.5f);
            def.charge.aimLearningCasts = readInt(charge, "aimLearningCasts", 5);
            def.charge.interruptImmuneCasts = readInt(charge, "interruptImmuneCasts", 15);
            def.charge.ramDamageScale = readFloat(charge, "ramDamageScale", 0.12f);
            def.charge.turnSpeed = readFloat(charge, "turnSpeed", 240.0f);
            def.charge.mobile = readBool(charge, "mobile", false);
        }

        if (root.contains("gravity") && root["gravity"].is_object()) {
            const json& gravity = root["gravity"];
            def.gravity.enabled = true;
            def.gravity.range = readFloat(gravity, "range", 260.0f);
            def.gravity.rangeMax = readFloat(gravity, "rangeMax", def.gravity.range);
            def.gravity.accel = readFloat(gravity, "accel", 420.0f);
            def.gravity.coreFactor = readFloat(gravity, "coreFactor", 0.7f);
            def.gravity.damage = readFloat(gravity, "damage", 6.0f);
            def.gravity.damageMax = readFloat(gravity, "damageMax", 18.0f);
            def.gravity.growthSeconds = readFloat(gravity, "growthSeconds", 90.0f);
            def.gravity.dpsEdge = readFloat(gravity, "dpsEdge", 0.0f);
            def.gravity.dpsCenter = readFloat(gravity, "dpsCenter", 0.0f);
            def.gravity.tickInterval = readFloat(gravity, "tickInterval", 0.5f);
            def.gravity.teleportGuard = readFloat(gravity, "teleportGuard", 1.5f);
            def.gravity.teleportMinDist = readFloat(gravity, "teleportMinDist", 240.0f);
        }

        if (root.contains("omnipull") && root["omnipull"].is_object()) {
            const json& pull = root["omnipull"];
            def.omnipull.enabled = true;
            def.omnipull.rangeFrom = readFloat(pull, "rangeFrom", 200.0f);
            def.omnipull.rangeTo = readFloat(pull, "rangeTo", 340.0f);
            def.omnipull.accel = readFloat(pull, "accel", 1200.0f);
            def.omnipull.durationFrom = readFloat(pull, "durationFrom", 2.0f);
            def.omnipull.durationTo = readFloat(pull, "durationTo", 5.0f);
            def.omnipull.damageFrom = readFloat(pull, "damageFrom", 20.0f);
            def.omnipull.damageTo = readFloat(pull, "damageTo", 48.0f);
            def.omnipull.growthSeconds = readFloat(pull, "growthSeconds", 90.0f);
            def.omnipull.dpsEdge = readFloat(pull, "dpsEdge", 0.0f);
            def.omnipull.dpsCenter = readFloat(pull, "dpsCenter", 0.0f);
            def.omnipull.invincible = readBool(pull, "invincible", true);
            def.omnipull.suppressPassive = readBool(pull, "suppressPassive", true);
        }

        if (root.contains("trail") && root["trail"].is_object()) {
            const json& trail = root["trail"];
            def.trail.enabled = true;
            def.trail.style = readString(trail, "style", "patch") == "shard" ? TrailStyle::Shard
                                                                            : TrailStyle::Patch;
            def.trail.radius = readFloat(trail, "radius", 60.0f);
            def.trail.life = readFloat(trail, "life", 3.0f);
            def.trail.lifeMax = readFloat(trail, "lifeMax", def.trail.life);
            def.trail.growthSeconds = readFloat(trail, "growthSeconds", 90.0f);
            def.trail.spacing = readFloat(trail, "spacing", 60.0f);
            def.trail.maxPatches = readInt(trail, "maxPatches", 12);
            def.trail.selfScale = readFloat(trail, "selfScale", 1.25f);
            def.trail.foeScale = readFloat(trail, "foeScale", 0.65f);
            def.trail.foeSpeedFloor = readFloat(trail, "foeSpeedFloor", 260.0f);
            def.trail.chillSeconds = readFloat(trail, "chillSeconds", 1.5f);
            def.trail.chillDecay = readFloat(trail, "chillDecay", 0.5f);
            def.trail.dps = readFloat(trail, "dps", 0.0f);
            def.trail.burstDamage = readFloat(trail, "burstDamage", 0.0f);
            def.trail.frozenSeconds = readFloat(trail, "frozenSeconds", 0.6f);
            def.trail.frozenScale = readFloat(trail, "frozenScale", 0.05f);
            def.trail.frozenDamageScale = readFloat(trail, "frozenDamageScale", 2.0f);
        }

        if (root.contains("burst") && root["burst"].is_object()) {
            const json& burst = root["burst"];
            def.burst.enabled = true;
            def.burst.threshold = readFloat(burst, "threshold", 400.0f);
            def.burst.thresholdStep = readFloat(burst, "thresholdStep", 40.0f);
            def.burst.thresholdMax = readFloat(burst, "thresholdMax", 800.0f);
            def.burst.cooldown = readFloat(burst, "cooldown", 1.5f);
            def.burst.resetSpeed = readFloat(burst, "resetSpeed", 200.0f);
            def.burst.selfDamage = readFloat(burst, "selfDamage", 5.0f);
            def.burst.radius = readFloat(burst, "radius", 150.0f);
            def.burst.damage = readFloat(burst, "damage", 40.0f);
            def.burst.push = readFloat(burst, "push", 200.0f);
        }

        if (root.contains("meteor") && root["meteor"].is_object()) {
            const json& meteor = root["meteor"];
            def.meteor.enabled = true;
            def.meteor.count = readInt(meteor, "count", 20);
            def.meteor.spread = readFloat(meteor, "spread", 2.4f);
            def.meteor.fallTime = readFloat(meteor, "fallTime", 0.55f);
            def.meteor.radius = readFloat(meteor, "radius", 110.0f);
            def.meteor.damage = readFloat(meteor, "damage", 30.0f);
            def.meteor.selfHeal = readFloat(meteor, "selfHeal", 12.0f);
        }

        if (root.contains("missile") && root["missile"].is_object()) {
            const json& missile = root["missile"];
            def.missile.enabled = true;
            def.missile.count = readInt(missile, "count", 16);
            def.missile.spread = readFloat(missile, "spread", 3.0f);
            def.missile.fallTime = readFloat(missile, "fallTime", 1.0f);
            def.missile.radius = readFloat(missile, "radius", 90.0f);
            def.missile.damage = readFloat(missile, "damage", 30.0f);
            def.missile.selfDamageScale = readFloat(missile, "selfDamageScale", 0.75f);
            def.missile.areaRadius = readFloat(missile, "areaRadius", 380.0f);
            def.missile.center =
                parseMissileCenter(readString(missile, "center", "foe"), issues, def.sourceFile);
            def.missile.repelSpeed = readFloat(missile, "repelSpeed", 700.0f);
            def.missile.repelOnce = readBool(missile, "repelOnce", true);
        }

        if (root.contains("chaos") && root["chaos"].is_object()) {
            const json& chaos = root["chaos"];
            def.chaos.enabled = true;
            def.chaos.jitterDeg = readFloat(chaos, "jitterDeg", 10.0f);
            def.chaos.affectWall = readBool(chaos, "affectWall", true);
            def.chaos.affectBall = readBool(chaos, "affectBall", true);
        }

        if (root.contains("orbit") && root["orbit"].is_object()) {
            const json& orbit = root["orbit"];
            def.orbit.enabled = true;
            def.orbit.count = readInt(orbit, "count", 4);
            def.orbit.countMax = readInt(orbit, "countMax", def.orbit.count);
            def.orbit.growthSeconds = readFloat(orbit, "growthSeconds", 90.0f);
            def.orbit.radius = readFloat(orbit, "radius", 46.0f);
            def.orbit.orbRadius = readFloat(orbit, "orbRadius", 8.0f);
            def.orbit.spinDeg = readFloat(orbit, "spinDeg", 120.0f);
            def.orbit.damage = readFloat(orbit, "damage", 14.0f);
            def.orbit.push = readFloat(orbit, "push", 140.0f);
            def.orbit.respawn = readFloat(orbit, "respawn", 2.5f);
            def.orbit.contactCooldown = readFloat(orbit, "contactCooldown", 0.0f);
            def.orbit.launchInterval = readFloat(orbit, "launchInterval", 0.0f);
            def.orbit.launchSpeed = readFloat(orbit, "launchSpeed", 700.0f);
            def.orbit.launchRange = readFloat(orbit, "launchRange", 380.0f);
            def.orbit.launchDamage = readFloat(orbit, "launchDamage", 7.0f);
            def.orbit.launchRadius = readFloat(orbit, "launchRadius", 12.0f);
        }

        if (root.contains("hook") && root["hook"].is_object()) {
            const json& hook = root["hook"];
            def.hook.enabled = true;
            def.hook.range = readFloat(hook, "range", 720.0f);
            def.hook.speed = readFloat(hook, "speed", 1300.0f);
            def.hook.radius = readFloat(hook, "radius", 16.0f);
            def.hook.pullAccel = readFloat(hook, "pullAccel", 2400.0f);
            def.hook.pullSeconds = readFloat(hook, "pullSeconds", 1.2f);
            def.hook.pullMaxDist = readFloat(hook, "pullMaxDist", 900.0f);
            def.hook.damage = readFloat(hook, "damage", 45.0f);
            def.hook.stunSeconds = readFloat(hook, "stunSeconds", 0.7f);
            def.hook.damageStep = readFloat(hook, "damageStep", 3.0f);
            def.hook.damageMax = readFloat(hook, "damageMax", 90.0f);
            def.hook.stunStep = readFloat(hook, "stunStep", 0.03f);
            def.hook.stunMax = readFloat(hook, "stunMax", 1.1f);
        }

        if (root.contains("siphon") && root["siphon"].is_object()) {
            const json& block = root["siphon"];
            def.siphon.enabled = true;
            def.siphon.radius = readFloat(block, "radius", 200.0f);
            def.siphon.damage = readFloat(block, "damage", 16.0f);
            def.siphon.selfHeal = readFloat(block, "selfHeal", 16.0f);
        }

        if (root.contains("vessel") && root["vessel"].is_object()) {
            const json& block = root["vessel"];
            def.vessel.enabled = true;
            def.vessel.castRange = readFloat(block, "castRange", 300.0f);
            def.vessel.speed = readFloat(block, "speed", 1300.0f);
            def.vessel.radius = readFloat(block, "radius", 16.0f);
            def.vessel.duration = readFloat(block, "duration", 2.5f);
            def.vessel.damage = readFloat(block, "damage", 24.0f);
            def.vessel.selfHeal = readFloat(block, "selfHeal", 12.0f);
        }

        if (root.contains("pack") && root["pack"].is_object()) {
            const json& block = root["pack"];
            def.pack.enabled = true;
            def.pack.ratio = readFloat(block, "ratio", 0.5f);
            def.pack.maxAlive = readInt(block, "maxAlive", 4);
            def.pack.life = readFloat(block, "life", 30.0f);
            def.pack.selfLock = readFloat(block, "selfLock", 2.0f);
        }

        if (root.contains("slam") && root["slam"].is_object()) {
            const json& block = root["slam"];
            def.slam.enabled = true;
            def.slam.windup = readFloat(block, "windup", 0.8f);
            def.slam.radius = readFloat(block, "radius", 180.0f);
            def.slam.damage = readFloat(block, "damage", 25.0f);
            def.slam.push = readFloat(block, "push", 240.0f);
            def.slam.selfScale = readFloat(block, "selfScale", 1.5f);
            def.slam.selfScaleSeconds = readFloat(block, "selfScaleSeconds", 2.0f);
        }

        if (root.contains("beam") && root["beam"].is_object()) {
            const json& block = root["beam"];
            def.beam.enabled = true;
            def.beam.windup = readFloat(block, "windup", 1.2f);
            def.beam.length = readFloat(block, "length", 900.0f);
            def.beam.width = readFloat(block, "width", 36.0f);
            def.beam.damage = readFloat(block, "damage", 30.0f);
            def.beam.push = readFloat(block, "push", 180.0f);
            def.beam.segments = readInt(block, "segments", 1);
            def.beam.falloff = readFloat(block, "falloff", 0.6f);
        }

        if (root.contains("mine") && root["mine"].is_object()) {
            const json& block = root["mine"];
            def.mine.enabled = true;
            def.mine.maxAlive = readInt(block, "maxAlive", 3);
            def.mine.triggerRadius = readFloat(block, "triggerRadius", 90.0f);
            def.mine.fuse = readFloat(block, "fuse", 0.4f);
            def.mine.blastRadius = readFloat(block, "blastRadius", 140.0f);
            def.mine.damage = readFloat(block, "damage", 35.0f);
            def.mine.push = readFloat(block, "push", 200.0f);
            def.mine.chainRadius = readFloat(block, "chainRadius", 120.0f);
        }

        if (root.contains("boomerang") && root["boomerang"].is_object()) {
            const json& block = root["boomerang"];
            def.boomerang.enabled = true;
            def.boomerang.range = readFloat(block, "range", 500.0f);
            def.boomerang.speed = readFloat(block, "speed", 900.0f);
            def.boomerang.radius = readFloat(block, "radius", 18.0f);
            def.boomerang.damage = readFloat(block, "damage", 25.0f);
            def.boomerang.catchBonus = readFloat(block, "catchBonus", 0.4f);
            def.boomerang.catchRefund = readFloat(block, "catchRefund", 0.4f);
        }

        if (root.contains("aura") && root["aura"].is_object()) {
            const json& block = root["aura"];
            def.aura.enabled = true;
            def.aura.radius = readFloat(block, "radius", 200.0f);
            def.aura.dps = readFloat(block, "dps", 6.0f);
            def.aura.stackInterval = readFloat(block, "stackInterval", 1.0f);
            def.aura.stackMax = readInt(block, "stackMax", 4);
            def.aura.stackClear = readFloat(block, "stackClear", 2.0f);
        }

        if (root.contains("detonate") && root["detonate"].is_object()) {
            const json& block = root["detonate"];
            def.detonate.enabled = true;
            def.detonate.radius = readFloat(block, "radius", 200.0f);
            def.detonate.damagePerStack = readFloat(block, "damagePerStack", 8.0f);
            def.detonate.maxStacks = readInt(block, "maxStacks", 4);
        }

        // ---- ADR-047~050：状态层 / 危险物 / 铺场 / 形态 ----

        if (root.contains("status") && root["status"].is_object()) {
            const json& block = root["status"];
            def.status.enabled = true;
            def.status.stackMax = readInt(block, "stackMax", 6);
            def.status.stackDot = readFloat(block, "stackDot", 1.2f);
            def.status.regrowSeconds = readFloat(block, "regrowSeconds", 3.0f);
            def.status.slowSeconds = readFloat(block, "slowSeconds", 0.0f);
            def.status.slowScale = readFloat(block, "slowScale", 1.0f);
            if (block.contains("overflow") && block["overflow"].is_object()) {
                const json& overflow = block["overflow"];
                def.status.overflowBaseRadius = readFloat(overflow, "baseRadius", 0.0f);
                def.status.overflowPerStack = readFloat(overflow, "radiusPerStack", 0.0f);
                def.status.overflowLife = readFloat(overflow, "life", 0.0f);
                def.status.overflowDps = readFloat(overflow, "dps", 0.0f);
                def.status.overflowSlowScale = readFloat(overflow, "slowScale", 1.0f);
            }
        }

        // hazardOnCast / hazardOnWall 都是同一个 HazardSpec 的数组：前者施放时生成，
        // 后者撞到场地边界时生成（撞墙剥落）。
        auto readHazardList = [&](const char* key, std::vector<HazardSpec>& out) {
            if (!root.contains(key) || !root[key].is_array()) {
                return;
            }
            for (const json& item : root[key]) {
                HazardSpec spec;
                spec.solid = readBool(item, "solid", false);
                spec.count = readInt(item, "count", 1);
                spec.ringRadius = readFloat(item, "ringRadius", 0.0f);
                spec.radius = readFloat(item, "radius", 60.0f);
                spec.life = readFloat(item, "life", 6.0f);
                spec.maxAlive = readInt(item, "maxAlive", 4);
                spec.dps = readFloat(item, "dps", 0.0f);
                spec.slowScale = readFloat(item, "slowScale", 1.0f);
                spec.contactDamage = readFloat(item, "contactDamage", 0.0f);
                spec.hitsToBreak = readInt(item, "hitsToBreak", 0);
                spec.group = readInt(item, "group", 0);
                out.push_back(spec);
            }
        };
        readHazardList("hazardOnCast", def.hazardOnCast);
        readHazardList("hazardOnWall", def.hazardOnWall);

        if (root.contains("patch") && root["patch"].is_object()) {
            const json& block = root["patch"];
            def.patch.enabled = true;
            def.patch.interval = readFloat(block, "interval", 4.0f);
            def.patch.radius = readFloat(block, "radius", 26.0f);
            def.patch.damage = readFloat(block, "damage", 4.0f);
            def.patch.slowScale = readFloat(block, "slowScale", 0.7f);
            def.patch.slowSeconds = readFloat(block, "slowSeconds", 1.0f);
        }

        if (root.contains("stance") && root["stance"].is_object()) {
            const json& block = root["stance"];
            def.stance.enabled = true;
            def.stance.range = readFloat(block, "range", 250.0f);
            def.stance.tickSeconds = readFloat(block, "tickSeconds", 0.5f);
            def.stance.damage = readFloat(block, "damage", 9.0f);
            def.stance.touchSlack = readFloat(block, "touchSlack", 12.0f);
        }

        if (root.contains("strike") && root["strike"].is_object()) {
            const json& block = root["strike"];
            def.strike.enabled = true;
            def.strike.interval = readFloat(block, "interval", 5.0f);
            def.strike.warnTime = readFloat(block, "warnTime", 0.8f);
            def.strike.radius = readFloat(block, "radius", 90.0f);
            def.strike.damage = readFloat(block, "damage", 28.0f);
            def.strike.follow = readBool(block, "follow", true);
            def.strike.followSeconds = readFloat(block, "followSeconds", 0.0f);
        }

        if (root.contains("mark") && root["mark"].is_object()) {
            const json& block = root["mark"];
            def.mark.enabled = true;
            def.mark.seconds = readFloat(block, "seconds", 4.0f);
            def.mark.damageScale = readFloat(block, "damageScale", 1.2f);
            // ADR-045：targets = 同时标几个人；slowScale = 被标记者速度倍率；
            // dealtScale = 被标记者打「标记者这一方」时的伤害倍率。
            def.mark.targets = readInt(block, "targets", 1);
            def.mark.slowScale = readFloat(block, "slowScale", 1.0f);
            def.mark.dealtScale = readFloat(block, "dealtScale", 1.0f);
        }

        if (root.contains("modifiers") && root["modifiers"].is_array()) {
            for (const json& item : root["modifiers"]) {
                ModifierDef modifier;
                modifier.op =
                    parseModifierOp(readString(item, "op", "add_speed"), issues, def.sourceFile);
                modifier.value = readFloat(item, "value", 0.0f);
                modifier.duration = readFloat(item, "duration", 0.0f);
                modifier.radius = readFloat(item, "radius", 0.0f);
                modifier.factor = readFloat(item, "factor", 1.0f);
                modifier.minSpeed = readFloat(item, "minSpeed", 0.0f);
                modifier.push = readFloat(item, "push", 0.0f);
                modifier.cap = readFloat(item, "cap", 0.0f);
                modifier.capWindow = readFloat(item, "capWindow", 3.0f);
                modifier.curve =
                    parseCurve(readString(item, "curve", "linear"), issues, def.sourceFile);
                def.modifiers.push_back(modifier);
            }
        }

        if (root.contains("vfx") && root["vfx"].is_array()) {
            for (const json& item : root["vfx"]) {
                VfxDef vfx;
                vfx.on = parseVfxOn(readString(item, "on", "cast"), issues, def.sourceFile);
                vfx.type = parseVfxType(readString(item, "type", "burst"), issues, def.sourceFile);
                vfx.color = readRgba(item, "color", Rgba{255, 255, 255, 255});
                vfx.duration = readFloat(item, "duration", 0.5f);
                vfx.value = readFloat(item, "value", 0.0f);
                vfx.count = readInt(item, "count", 12);
                def.vfx.push_back(vfx);
            }
        }

        def.stackRefresh = readString(root, "stack", "refresh") == "refresh";
        def.priority = readInt(root, "priority", 10);

        if (def.modifiers.empty() && !def.charge.enabled && !def.gravity.enabled &&
            !def.omnipull.enabled && !def.trail.enabled && !def.burst.enabled &&
            !def.meteor.enabled && !def.orbit.enabled && !def.hook.enabled &&
            !def.siphon.enabled && !def.vessel.enabled && !def.pack.enabled &&
            !def.slam.enabled && !def.beam.enabled &&
            !def.mine.enabled && !def.boomerang.enabled && !def.aura.enabled &&
            !def.detonate.enabled && !def.strike.enabled && !def.mark.enabled &&
            !def.missile.enabled && !def.chaos.enabled &&
            !def.status.enabled && def.hazardOnCast.empty() && def.hazardOnWall.empty() &&
            !def.patch.enabled && !def.stance.enabled) {
            addIssue(issues, IssueSeverity::Warning, def.sourceFile, "modifiers 为空，这个技能不会有效果");
        }

        // ---- ADR-047~050 的取值校验 ----
        if (def.status.enabled) {
            if (def.status.stackMax < 1 || def.status.stackMax > 12) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "status.stackMax 落在 1~12");
            }
            if (def.status.stackDot < 0.0f || def.status.regrowSeconds < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "status.stackDot / regrowSeconds 不能为负");
            }
            if (def.status.slowScale < 0.0f || def.status.slowScale > 1.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "status.slowScale 落在 0~1");
            }
            if (def.status.overflowLife < 0.0f || def.status.overflowDps < 0.0f ||
                def.status.overflowBaseRadius < 0.0f || def.status.overflowPerStack < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "status.overflow 的 life / dps / 半径不能为负");
            }
        }
        for (const HazardSpec& spec : def.hazardOnCast) {
            checkHazardSpec(spec, issues, def.sourceFile);
        }
        for (const HazardSpec& spec : def.hazardOnWall) {
            checkHazardSpec(spec, issues, def.sourceFile);
        }
        if (def.patch.enabled) {
            if (def.patch.interval < 0.05f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "patch.interval 至少 0.05 秒");
            }
            if (def.patch.radius <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "patch.radius 必须大于 0");
            }
            if (def.patch.damage < 0.0f || def.patch.slowScale < 0.0f ||
                def.patch.slowScale > 1.0f || def.patch.slowSeconds < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "patch.damage / slowSeconds 不能为负，slowScale 落在 0~1");
            }
        }
        if (def.stance.enabled) {
            if (def.stance.range <= 0.0f || def.stance.tickSeconds < 0.1f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "stance.range 必须大于 0，tickSeconds 至少 0.1");
            }
            if (def.stance.damage < 0.0f || def.stance.touchSlack < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "stance.damage / touchSlack 不能为负");
            }
        }

        // 这些是「被放一次才生效」的主动块：观战型没有玩家输入，只能配 cooldown。
        // 地雷是例外：既可主动施放（cooldown），也可做成常驻被动（ADR-044）。
        // 定罪也是例外：被动款常驻标人（ADR-045，审判的定罪）。
        // 混沌碰撞是纯被动：只认 passive（它是「碰撞之后改速度」，没有施放动作）。
        // 崩地 / 光束也是例外：可以挂在 on_hit / on_hit_by 上做「挨打反打」（ADR-053）——
        // 事件触发没有前摇流程，所以这两种必须 windup = 0。
        const bool hitTriggered = def.trigger.kind == TriggerKind::OnHit ||
                                  def.trigger.kind == TriggerKind::OnHitBy;
        const bool counterBlock = hitTriggered && (def.slam.enabled || def.beam.enabled);
        if ((def.siphon.enabled || def.vessel.enabled ||
             (!counterBlock && (def.slam.enabled || def.beam.enabled)) ||
             def.boomerang.enabled || def.detonate.enabled || def.missile.enabled) &&
            def.trigger.kind != TriggerKind::Cooldown) {
            addIssue(issues, IssueSeverity::Error, def.sourceFile,
                     "siphon / vessel / slam / beam / boomerang / detonate / missile "
                     "只能配 trigger.kind = cooldown（slam / beam 例外，可配 on_hit / on_hit_by）");
        }
        if (counterBlock) {
            const float windup = def.slam.enabled ? def.slam.windup : def.beam.windup;
            if (windup > 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "on_hit / on_hit_by 的 slam / beam 没有前摇，windup 必须为 0");
            }
        }
        if (def.mark.enabled && def.trigger.kind != TriggerKind::Cooldown &&
            def.trigger.kind != TriggerKind::Passive) {
            addIssue(issues, IssueSeverity::Error, def.sourceFile,
                     "mark 只能配 trigger.kind = cooldown 或 passive");
        }
        if (def.mine.enabled && def.trigger.kind != TriggerKind::Cooldown &&
            def.trigger.kind != TriggerKind::Passive) {
            addIssue(issues, IssueSeverity::Error, def.sourceFile,
                     "mine 只能配 trigger.kind = cooldown 或 passive");
        }
        if (def.chaos.enabled && def.trigger.kind != TriggerKind::Passive) {
            addIssue(issues, IssueSeverity::Error, def.sourceFile,
                     "chaos 只能配 trigger.kind = passive");
        }

        if (def.vessel.enabled) {
            if (def.vessel.castRange <= 0.0f || def.vessel.speed <= 0.0f ||
                def.vessel.radius <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "vessel.castRange / speed / radius 必须大于 0");
            }
            if (def.vessel.duration <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "vessel.duration 必须大于 0");
            }
            if (def.vessel.damage < 0.0f || def.vessel.selfHeal < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "vessel.damage / selfHeal 不能为负");
            }
        }
        if (def.pack.enabled) {
            if (def.pack.ratio < 0.0f || def.pack.ratio > 1.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "pack.ratio 落在 0~1");
            }
            if (def.pack.maxAlive < 1 || def.pack.maxAlive > 8) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "pack.maxAlive 落在 1~8");
            }
            if (def.pack.life < 0.0f || def.pack.selfLock < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "pack.life / selfLock 不能为负");
            }
        }

        if (def.siphon.enabled && (def.siphon.radius <= 0.0f || def.siphon.damage < 0.0f)) {
            addIssue(issues, IssueSeverity::Error, def.sourceFile,
                     "siphon.radius 必须大于 0，damage 不能为负");
        }
        if (def.slam.enabled) {
            if (def.slam.radius <= 0.0f || def.slam.windup < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "slam.radius 必须大于 0，windup 不能为负");
            }
            if (def.slam.selfScale < 1.0f || def.slam.selfScale > 2.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "slam.selfScale 落在 1~2");
            }
        }
        if (def.beam.enabled && (def.beam.length <= 0.0f || def.beam.width <= 0.0f ||
                                 def.beam.windup < 0.0f)) {
            addIssue(issues, IssueSeverity::Error, def.sourceFile,
                     "beam.length / width 必须大于 0，windup 不能为负");
        }
        if (def.beam.enabled) {
            if (def.beam.segments < 1 || def.beam.segments > 6) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "beam.segments 落在 1~6（引擎最多记 7 个折点）");
            }
            if (def.beam.falloff <= 0.0f || def.beam.falloff > 1.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "beam.falloff 落在 (0, 1]（1 = 每段不减伤）");
            }
        }
        if (def.mine.enabled) {
            if (def.mine.maxAlive < 1 || def.mine.maxAlive > 8) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "mine.maxAlive 落在 1~8");
            }
            if (def.mine.blastRadius <= 0.0f || def.mine.fuse < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "mine.blastRadius 必须大于 0，fuse 不能为负");
            }
        }
        if (def.boomerang.enabled && (def.boomerang.range <= 0.0f ||
                                      def.boomerang.speed <= 0.0f ||
                                      def.boomerang.radius <= 0.0f)) {
            addIssue(issues, IssueSeverity::Error, def.sourceFile,
                     "boomerang.range / speed / radius 必须大于 0");
        }
        if (def.aura.enabled) {
            if (def.aura.radius <= 0.0f || def.aura.stackInterval <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "aura.radius / stackInterval 必须大于 0");
            }
            if (def.aura.stackClear < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "aura.stackClear 不能为负");
            }
        }
        if (def.detonate.enabled && def.detonate.radius <= 0.0f) {
            addIssue(issues, IssueSeverity::Error, def.sourceFile, "detonate.radius 必须大于 0");
        }
        if (def.strike.enabled) {
            if (def.strike.interval <= 0.0f || def.strike.warnTime <= 0.0f ||
                def.strike.radius <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "strike.interval / warnTime / radius 必须大于 0");
            }
        }
        if (def.mark.enabled) {
            // ADR-045：seconds = 0 合法（不过期，被动款）；active 款靠 trigger.cooldown 限频。
            if (def.mark.seconds < 0.0f || def.mark.damageScale <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "mark.seconds 不能为负 / damageScale 必须大于 0");
            }
            if (def.mark.targets < 1 || def.mark.targets > 8) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "mark.targets 落在 1~8");
            }
            if (def.mark.slowScale < 0.0f || def.mark.slowScale > 1.0f ||
                def.mark.dealtScale < 0.0f || def.mark.dealtScale > 1.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "mark.slowScale / dealtScale 落在 [0, 1]");
            }
            if (def.trigger.kind == TriggerKind::Passive && def.mark.seconds > 0.0f) {
                addIssue(issues, IssueSeverity::Warning, def.sourceFile,
                         "被动定罪会每步重挑目标，mark.seconds 不生效（写 0 更清楚）");
            }
        }

        if (def.trail.enabled) {
            if (def.trail.radius <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "trail.radius 必须大于 0");
            }
            if (def.trail.life < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "trail.life 不能为负（0 = 永久存在）");
            }
            if (def.trail.lifeMax < def.trail.life) {
                addIssue(issues, IssueSeverity::Warning, def.sourceFile,
                         "trail.lifeMax 小于 life，痕迹不会随时间变长");
            }
            if (def.trail.growthSeconds <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "trail.growthSeconds 必须大于 0");
            }
            if (def.trail.maxPatches < 1) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "trail.maxPatches 至少为 1");
            }
            if (def.trail.spacing < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "trail.spacing 不能为负");
            }
            if (def.trail.foeScale <= 0.0f || def.trail.foeScale > 1.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "trail.foeScale 落在 (0, 1]");
            }
            if (def.trail.selfScale < 1.0f) {
                addIssue(issues, IssueSeverity::Warning, def.sourceFile,
                         "trail.selfScale 小于 1，自己的痕迹反而拖慢自己");
            }
            if (def.trail.frozenDamageScale < 1.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "trail.frozenDamageScale 不能小于 1");
            }
            if (def.trail.foeSpeedFloor < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "trail.foeSpeedFloor 不能为负");
            }
        }

        if (def.burst.enabled) {
            if (def.burst.threshold <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "burst.threshold 必须大于 0");
            }
            if (def.burst.resetSpeed >= def.burst.threshold) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "burst.resetSpeed 必须小于 threshold，否则会连环爆");
            }
            if (def.burst.thresholdMax < def.burst.threshold) {
                addIssue(issues, IssueSeverity::Warning, def.sourceFile,
                         "burst.thresholdMax 小于 threshold，第一次就顶到上限");
            }
            if (def.burst.radius <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "burst.radius 必须大于 0");
            }
        }

        if (def.meteor.enabled) {
            if (def.meteor.count < 1 || def.meteor.count > 64) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "meteor.count 必须落在 1~64");
            }
            if (def.meteor.radius <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "meteor.radius 必须大于 0");
            }
            if (def.meteor.fallTime <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "meteor.fallTime 必须大于 0");
            }
            if (def.meteor.spread < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "meteor.spread 不能为负");
            }
            if (def.meteor.damage < 0.0f || def.meteor.selfHeal < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "meteor.damage / selfHeal 不能为负");
            }
        }

        if (def.missile.enabled) {
            if (def.missile.count < 1 || def.missile.count > 64) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "missile.count 必须落在 1~64");
            }
            if (def.missile.radius <= 0.0f || def.missile.areaRadius <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "missile.radius / areaRadius 必须大于 0");
            }
            if (def.missile.fallTime <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "missile.fallTime 必须大于 0");
            }
            if (def.missile.spread < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "missile.spread 不能为负");
            }
            if (def.missile.damage < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "missile.damage 不能为负");
            }
            if (def.missile.selfDamageScale < 0.0f || def.missile.selfDamageScale > 1.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "missile.selfDamageScale 落在 0~1");
            }
            if (def.missile.repelSpeed < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "missile.repelSpeed 不能为负");
            }
        }

        if (def.chaos.enabled) {
            if (def.chaos.jitterDeg < 0.0f || def.chaos.jitterDeg > 45.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "chaos.jitterDeg 落在 0~45");
            }
        }

        if (def.orbit.enabled) {
            if (def.orbit.count < 1 || def.orbit.count > 8) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "orbit.count 必须落在 1~8");
            }
            if (def.orbit.countMax < def.orbit.count || def.orbit.countMax > 8) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "orbit.countMax 必须 ≥ count 且 ≤ 8");
            }
            if (def.orbit.radius <= 0.0f || def.orbit.orbRadius <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "orbit.radius / orbRadius 必须大于 0");
            }
            if (def.orbit.growthSeconds <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "orbit.growthSeconds 必须大于 0");
            }
            if (def.orbit.respawn < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "orbit.respawn 不能为负");
            }
            if (def.orbit.launchInterval < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "orbit.launchInterval 不能为负");
            }
            if (def.orbit.contactCooldown < 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "orbit.contactCooldown 不能为负");
            }
            if (def.orbit.launchInterval > 0.0f) {
                if (def.orbit.launchSpeed <= 0.0f) {
                    addIssue(issues, IssueSeverity::Error, def.sourceFile,
                             "orbit.launchSpeed 必须大于 0（否则板射不出去）");
                }
                if (def.orbit.launchRange <= 0.0f) {
                    addIssue(issues, IssueSeverity::Error, def.sourceFile,
                             "orbit.launchRange 必须大于 0（否则板一出膛就消失）");
                }
                if (def.orbit.launchRadius <= 0.0f) {
                    addIssue(issues, IssueSeverity::Error, def.sourceFile,
                             "orbit.launchRadius 必须大于 0");
                }
            }
        }

        if (def.hook.enabled) {
            // 钩锁只能主动放：观战型没有玩家输入，被动钩锁没有触发点
            if (def.trigger.kind != TriggerKind::Cooldown) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "hook 只能配 trigger.kind = cooldown");
            }
            if (def.hook.range <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "hook.range 必须大于 0");
            }
            if (def.hook.speed <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "hook.speed 必须大于 0");
            }
            if (def.hook.radius <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "hook.radius 必须大于 0");
            }
            if (def.hook.pullAccel <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "hook.pullAccel 必须大于 0");
            }
            if (def.hook.pullSeconds <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "hook.pullSeconds 必须大于 0");
            }
            if (def.hook.pullMaxDist < def.hook.range) {
                addIssue(issues, IssueSeverity::Warning, def.sourceFile,
                         "hook.pullMaxDist 小于 range，钩中远端时链子会立刻断");
            }
            if (def.hook.damageMax < def.hook.damage) {
                addIssue(issues, IssueSeverity::Warning, def.sourceFile,
                         "hook.damageMax 小于 damage，伤害不会成长");
            }
            if (def.hook.stunMax < def.hook.stunSeconds) {
                addIssue(issues, IssueSeverity::Warning, def.sourceFile,
                         "hook.stunMax 小于 stunSeconds，眩晕不会成长");
            }
        }

        if (def.gravity.enabled) {
            if (def.gravity.range <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "gravity.range 必须大于 0");
            }            if (def.gravity.coreFactor <= 0.0f || def.gravity.coreFactor > 1.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "gravity.coreFactor 必须落在 (0, 1]");
            }
            if (def.gravity.damageMax < def.gravity.damage) {
                addIssue(issues, IssueSeverity::Warning, def.sourceFile,
                         "gravity.damageMax 小于 damage，伤害不会成长");
            }
            if (def.gravity.growthSeconds <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "gravity.growthSeconds 必须大于 0");
            }
            if (def.gravity.tickInterval <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile, "gravity.tickInterval 必须大于 0");
            }
        }

        if (def.omnipull.enabled) {
            if (def.omnipull.growthSeconds <= 0.0f) {
                addIssue(issues, IssueSeverity::Error, def.sourceFile,
                         "omnipull.growthSeconds 必须大于 0");
            }
            if (def.omnipull.rangeTo < def.omnipull.rangeFrom ||
                def.omnipull.damageTo < def.omnipull.damageFrom ||
                def.omnipull.durationTo < def.omnipull.durationFrom) {
                addIssue(issues, IssueSeverity::Warning, def.sourceFile,
                         "omnipull 的 *To 小于 *From，越放越弱");
            }
        }

        pack.skills.push_back(def);
    }
}

void loadCharacters(const fs::path& dir, ContentPack& pack, std::vector<LoadIssue>& issues,
                    bool includeHidden) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        addIssue(issues, IssueSeverity::Error, "characters", "目录不存在");
        return;
    }

    for (const fs::path& folder : sortedEntries(dir, true)) {
        const fs::path file = folder / "character.json";
        const std::string source = "characters/" + folder.filename().string();
        if (!fs::is_regular_file(file, ec)) {
            addIssue(issues, IssueSeverity::Warning, source, "缺少 character.json");
            continue;
        }

        json root;
        if (!readJsonFile(file, source, issues, root)) {
            continue;
        }

        CharacterDef def;
        def.format = readInt(root, "format", 1);
        def.id = readString(root, "id", folder.filename().string());
        def.name = readName(root);
        def.sourceDir = source;

        if (root.contains("skin") && root["skin"].is_object()) {
            const json& skin = root["skin"];
            def.skin.texture = readString(skin, "texture", "skin.png");
            def.skin.shape = readString(skin, "shape", "sprite");
            def.skin.scale = readFloat(skin, "scale", 1.0f);
            def.skin.anchor = readVec2(skin, "anchor", Vec2{0.5f, 0.5f});
            def.skin.tint = readRgba(skin, "tint", Rgba{255, 255, 255, 255});
        }

        if (root.contains("hitbox") && root["hitbox"].is_object()) {
            const json& hitbox = root["hitbox"];
            def.hitbox.radius = readFloat(hitbox, "radius", 18.0f);
            def.hitbox.offset = readVec2(hitbox, "offset", Vec2{0.0f, 0.0f});
            def.hitbox.ghost = readBool(hitbox, "ghost", false);
            def.hitbox.contact = readFloat(hitbox, "contact", 0.0f);
        }

        if (root.contains("stats") && root["stats"].is_object()) {
            const json& stats = root["stats"];
            def.stats.mass = readFloat(stats, "mass", 1.0f);
            def.stats.massMax = readFloat(stats, "massMax", 0.0f);
            def.stats.massRamp = readFloat(stats, "massRamp", 90.0f);
            def.stats.restitution = readFloat(stats, "restitution", 0.95f);
            def.stats.maxHp = readFloat(stats, "maxHp", 100.0f);
            def.stats.startSpeed = readFloat(stats, "startSpeed", 400.0f);
            def.stats.speedCap = readFloat(stats, "speedCap", 0.0f);
        }

        if (root.contains("skills") && root["skills"].is_array()) {
            for (const json& item : root["skills"]) {
                if (item.is_string()) {
                    def.skills.push_back(item.get<std::string>());
                }
            }
        }

        // 测试靶（ADR-043）：只给手工内容用，正常角色不要写
        def.testTarget = readBool(root, "testTarget", false);

        if (def.hitbox.radius < 6.0f) {
            addIssue(issues, IssueSeverity::Error, source, "hitbox.radius 太小");
            continue;
        }
        if (def.skin.shape != "sprite" && def.skin.shape != "triangle") {
            addIssue(issues, IssueSeverity::Error, source,
                     "skin.shape 只能是 sprite 或 triangle");
            continue;
        }
        if (!fs::is_regular_file(folder / def.skin.texture, ec)) {
            addIssue(issues, IssueSeverity::Warning, source, "贴图不存在: " + def.skin.texture);
        }

        // 隐藏角色：数据照常解析、照常校验（坏内容不会悄悄烂掉），但不进内容包 ——
        // 主菜单、--char、随机补位都看不到它。用来把旧角色退役，不必删目录（可逆）。
        // --dummy 测试模式会让加载器带上它们（setIncludeHidden(true)），玩家侧仍然看不到。
        if (!includeHidden && readBool(root, "hidden", false)) {
            continue;
        }

        pack.characters.push_back(def);
    }
}

// 解析一组随机事件模板。地图自己的 hazards 和 content/hazards/default.json 共用这套字段，
// 免得两处解析逻辑漂移。
std::vector<HazardDef> parseHazardList(const json& items, const std::string& source,
                                       std::vector<LoadIssue>& issues) {
    std::vector<HazardDef> result;
    if (!items.is_array()) {
        addIssue(issues, IssueSeverity::Error, source, "hazards 必须是数组");
        return result;
    }
    for (const json& item : items) {
        if (!item.is_object()) {
            addIssue(issues, IssueSeverity::Error, source, "hazards[] 必须是对象");
            continue;
        }
        HazardDef hazard;
        hazard.enabled = readBool(item, "enabled", true);
        hazard.kind = parseHazardKind(readString(item, "kind", "zone_damage"), issues, source);
        hazard.firstAt = readFloat(item, "firstAt", 12.0f);
        hazard.interval = readFloat(item, "interval", 0.0f);
        hazard.maxAlive = readInt(item, "maxAlive", 1);
        hazard.warnTime = readFloat(item, "warnTime", 1.5f);
        hazard.activeTime = readFloat(item, "activeTime", 2.0f);
        hazard.radius = readFloat(item, "radius", 90.0f);
        hazard.value = readFloat(item, "value", 0.0f);
        hazard.factor = readFloat(item, "factor", 0.6f);
        hazard.op = parseModifierOp(readString(item, "op", "heal"), issues, source,
                                    "hazards[].op");
        hazard.duration = readFloat(item, "duration", 0.0f);
        hazard.pairDist = readFloat(item, "pairDist", 320.0f);
        hazard.minPlayerDist = readFloat(item, "minPlayerDist", 120.0f);
        hazard.portalGuard = readFloat(item, "portalGuard", 0.8f);
        hazard.angle = readFloat(item, "angle", 0.0f);
        // 区分「写了 0 度」和「没写」：没写时生成阶段改成朝场地中心。
        hazard.hasAngle = item.contains("angle");
        hazard.speed = readFloat(item, "speed", 760.0f);
        hazard.push = readFloat(item, "push", 0.0f);
        hazard.length = readFloat(item, "length", 140.0f);
        // ADR-059：可破坏掩体 / 陨石雨的字段
        hazard.width = readFloat(item, "width", 0.0f);
        hazard.hp = readFloat(item, "hp", 100.0f);
        hazard.impactScale = readFloat(item, "impactScale", 0.06f);
        hazard.count = readInt(item, "count", 6);
        hazard.fallTime = readFloat(item, "fallTime", 1.1f);
        // 撞不碎 = 等价于「血量极大」，内容里写 hp = 0 也当撞不碎（避免除零 / 秒碎）
        if (hazard.hp <= 0.0f && hazard.kind == HazardKind::Block) {
            hazard.hp = 1.0e9f;
        }
        result.push_back(hazard);
    }
    return result;
}

// 全局默认事件模板。地图没写 hazards 字段时整套继承它 —— 这样新地图
// （包括编辑器存到用户目录的图）不用逐个抄一份事件表也有随机事件。
std::vector<HazardDef> loadDefaultHazards(const fs::path& file, std::vector<LoadIssue>& issues) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        addIssue(issues, IssueSeverity::Warning, "hazards/default",
                 "缺少 content/hazards/default.json，没有写 hazards 的地图将不会生成任何事件");
        return {};
    }
    json root;
    if (!readJsonFile(file, "hazards/default", issues, root)) {
        return {};
    }
    if (!root.contains("hazards")) {
        addIssue(issues, IssueSeverity::Error, "hazards/default", "缺少 hazards 数组");
        return {};
    }
    return parseHazardList(root["hazards"], "hazards/default", issues);
}

// 竞猜经济（ADR-062，设计稿 §4）：缺文件不算 fatal —— 第三方内容目录照样能跑，
// 竞猜数值退回内置默认值。范围与类型由 tools/validate_content.ps1 守，loader 只负责读对数值。
void loadBettingEconomy(const fs::path& file, ContentPack& pack, std::vector<LoadIssue>& issues) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        addIssue(issues, IssueSeverity::Warning, "betting/economy",
                 "缺少 content/betting/economy.json，竞猜数值使用内置默认值");
        return;
    }
    json root;
    if (!readJsonFile(file, "betting/economy", issues, root)) {
        return;
    }

    BettingEconomy& economy = pack.betting;
    economy.startingCash = readFloat(root, "startingCash", economy.startingCash);
    economy.minStake = readFloat(root, "minStake", economy.minStake);
    economy.maxStake = readFloat(root, "maxStake", economy.maxStake);
    economy.vig = readFloat(root, "vig", economy.vig);
    economy.reopenPrice = readFloat(root, "reopenPrice", economy.reopenPrice);
    economy.window1At = readFloat(root, "window1At", economy.window1At);
    economy.windowSeconds = readFloat(root, "windowSeconds", economy.windowSeconds);

    auto intel = root.find("intelPrice");
    if (intel != root.end() && intel->is_object()) {
        economy.intelOpenPrice = readFloat(*intel, "open", economy.intelOpenPrice);
        economy.intelHiddenPrice = readFloat(*intel, "hidden", economy.intelHiddenPrice);
        economy.intelPreviewPrice = readFloat(*intel, "preview", economy.intelPreviewPrice);
    }
}

void loadMaps(const fs::path& dir, ContentPack& pack, std::vector<LoadIssue>& issues,
              const std::vector<HazardDef>& defaultHazards) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        addIssue(issues, IssueSeverity::Error, "maps", "目录不存在");
        return;
    }

    for (const fs::path& folder : sortedEntries(dir, true)) {
        const fs::path file = folder / "map.json";
        const std::string source = "maps/" + folder.filename().string();
        if (!fs::is_regular_file(file, ec)) {
            addIssue(issues, IssueSeverity::Warning, source, "缺少 map.json");
            continue;
        }

        json root;
        if (!readJsonFile(file, source, issues, root)) {
            continue;
        }

        MapDef def;
        def.format = readInt(root, "format", 1);
        def.id = readString(root, "id", folder.filename().string());
        def.name = readName(root);
        def.sourceDir = source;
        def.size = readVec2(root, "size", Vec2{1280.0f, 720.0f});

        if (root.contains("theme") && root["theme"].is_object()) {
            const json& theme = root["theme"];
            def.theme.bgTexture = readString(theme, "bgTexture", "");
            def.theme.bgColor = readRgba(theme, "bgColor", Rgba{16, 17, 24, 255});
            def.theme.wallColor = readRgba(theme, "wallColor", Rgba{90, 120, 255, 255});
            def.theme.wallThickness = readFloat(theme, "wallThickness", 6.0f);
        }

        def.spawnMinDistanceRatio = clampf(
            readFloat(root, "spawnMinDistanceRatio", kSpawnMinDistanceRatio), 0.05f, 0.9f);

        if (root.contains("obstacles") && root["obstacles"].is_array()) {
            for (const json& item : root["obstacles"]) {
                ObstacleDef obstacle;
                obstacle.shape = readString(item, "shape", "rect");
                obstacle.pos = readVec2(item, "pos", Vec2{0.0f, 0.0f});
                obstacle.size = readVec2(item, "size", Vec2{0.0f, 0.0f});
                obstacle.radius = readFloat(item, "radius", 0.0f);
                obstacle.restitution = readFloat(item, "restitution", 1.0f);
                def.obstacles.push_back(obstacle);
            }
        }

        if (root.contains("physics") && root["physics"].is_object()) {
            const json& physics = root["physics"];
            def.physics.wallRestitution = readFloat(physics, "wallRestitution", 0.98f);
            def.physics.bounceJitterDeg = readFloat(physics, "bounceJitterDeg", 1.5f);
            def.physics.maxSpeed = readFloat(physics, "maxSpeed", 1800.0f);
            def.physics.damageScale = readFloat(physics, "damageScale", 1.0f);
            def.physics.refSpeed = readFloat(physics, "refSpeed", 400.0f);
        if (physics.contains("escape") && physics["escape"].is_object()) {
            const json& escape = physics["escape"];
            def.physics.escapeSpeed = readFloat(escape, "speed", 120.0f);
            def.physics.escapeSeconds = readFloat(escape, "seconds", 2.0f);
            def.physics.escapeBoost = readFloat(escape, "boost", 500.0f);
            def.physics.escapeCooldown = readFloat(escape, "cooldown", 5.0f);
        }
        }

        if (root.contains("shrink") && root["shrink"].is_object()) {
            const json& shrink = root["shrink"];
            def.shrink.firstAt = readFloat(shrink, "firstAt", 25.0f);
            def.shrink.interval = readFloat(shrink, "interval", 12.0f);
            def.shrink.step = readFloat(shrink, "step", 0.08f);
            def.shrink.minInset = readFloat(shrink, "minInset", 0.40f);
            def.shrink.warnTime = readFloat(shrink, "warnTime", 1.0f);
            def.shrink.animTime = readFloat(shrink, "animTime", 1.5f);
            def.shrink.damagePerSec = readFloat(shrink, "damagePerSec", 4.0f);
            def.shrink.lullTrigger = readFloat(shrink, "lullTrigger", 8.0f);
        }

        if (root.contains("crush") && root["crush"].is_object()) {
            const json& crush = root["crush"];
            def.crush.enabled = readBool(crush, "enabled", false);
            def.crush.radius = readFloat(crush, "radius", 110.0f);
            def.crush.damage = readFloat(crush, "damage", 25.0f);
        }

        // 地图写了 hazards 就整套覆盖（包括写成空数组 = 主动关掉所有事件）；
        // 没写就继承全局默认表。
        if (root.contains("hazards")) {
            def.hazards = parseHazardList(root["hazards"], source, issues);
        } else {
            def.hazards = defaultHazards;
        }

        def.seed = static_cast<std::uint32_t>(readInt(root, "seed", 0));

        // 出生点由运行时随机生成（见 Match::setup），地图里不再写 spawns。
        // 加载期只能检查「场地放不放得下」：可用矩形的对角线必须够两个球的最小间距，
        // 否则无论怎么抽都会贴脸。球半径按全体角色的最大值算（开局前不知道谁上场）。
        float maxRadius = 18.0f;
        for (const CharacterDef& character : pack.characters) {
            maxRadius = std::max(maxRadius, character.hitbox.radius);
        }
        const float spawnInset = def.theme.wallThickness + maxRadius + kSpawnWallMargin;
        const float usableW = def.size.x - spawnInset * 2.0f;
        const float usableH = def.size.y - spawnInset * 2.0f;
        const float shortSide =
            std::max(64.0f, std::min(def.size.x, def.size.y) - def.theme.wallThickness * 2.0f);
        const float minDistance = shortSide * def.spawnMinDistanceRatio;
        if (usableW <= 0.0f || usableH <= 0.0f ||
            std::sqrt(usableW * usableW + usableH * usableH) < minDistance) {
            addIssue(issues, IssueSeverity::Error, source,
                     "场地太小，随机出生点放不下两个相距 " +
                         std::to_string(static_cast<int>(minDistance)) +
                         " px 的球（缩小 spawnMinDistanceRatio 或换大图）");
            continue;
        }

        pack.maps.push_back(def);
    }
}

// 规则：一个角色最多 1 个主动技能（cooldown / manual），被动不限个数。
// 主动/被动的判定见 DataModel.hpp 的 isActiveSkill()。
void validateCharacterSkills(const ContentPack& pack, std::vector<LoadIssue>& issues) {
    for (const CharacterDef& character : pack.characters) {
        int activeCount = 0;
        std::string activeIds;
        for (const std::string& skillId : character.skills) {
            const SkillDef* skill = pack.findSkill(skillId);
            if (skill == nullptr) {
                // 技能 id 拼错必须拦下来：否则角色静默少一个技能，开局只留一条 warning。
                addIssue(issues, IssueSeverity::Error, "characters/" + character.id,
                         "引用了不存在的技能: " + skillId);
                continue;
            }
            if (!isActiveSkill(*skill)) {
                continue;
            }
            activeCount++;
            if (!activeIds.empty()) {
                activeIds += ", ";
            }
            activeIds += skillId;
        }
        if (activeCount > 1) {
            addIssue(issues, IssueSeverity::Error, "characters/" + character.id,
                     "最多只能有 1 个主动技能（cooldown/manual），当前 " +
                         std::to_string(activeCount) + " 个: " + activeIds);
        }
    }
}

} // namespace

ContentLoader::ContentLoader(std::string contentRoot) : root_(std::move(contentRoot)) {}

void ContentLoader::setIncludeHidden(bool include) { includeHidden_ = include; }

bool ContentLoader::loadAll() {
    pack_ = ContentPack{};
    issues_.clear();
    stamps_.clear();

    const fs::path root(root_);
    // 兜底：内容错误一律走 issues，不许异常穿到调用方（content 契约不变量 1）。
    // 字段级还会各自做类型检查，这里只接住漏网的。
    try {
        // 默认事件表一次读进来，供所有没写 hazards 的地图共用（含用户目录里的地图）。
        const std::vector<HazardDef> defaultHazards =
            loadDefaultHazards(root / "hazards" / "default.json", issues_);
        loadBettingEconomy(root / "betting" / "economy.json", pack_, issues_);
        loadSkills(root / "skills", pack_, issues_);
        loadCharacters(root / "characters", pack_, issues_, includeHidden_);
        loadMaps(root / "maps", pack_, issues_, defaultHazards);
        // 编辑器写不进 content 时会落到用户目录，这里一并扫；同 id 以 content 里的为准。
        const std::string userMaps = userMapsRoot();
        std::error_code userMapsEc;
        if (!userMaps.empty() && fs::is_directory(userMaps, userMapsEc)) {
            loadMaps(userMaps, pack_, issues_, defaultHazards);
            std::vector<MapDef> merged;
            for (MapDef& def : pack_.maps) {
                bool duplicate = false;
                for (const MapDef& kept : merged) {
                    if (kept.id == def.id) {
                        duplicate = true;
                        break;
                    }
                }
                if (duplicate) {
                    continue;
                }
                merged.push_back(def);
            }
            pack_.maps = std::move(merged);
        }
        validateCharacterSkills(pack_, issues_);
    } catch (const std::exception& error) {
        addIssue(issues_, IssueSeverity::Error, "content",
                 std::string("加载时出现未处理的异常: ") + error.what());
    }

    // 有 error 级问题（比如角色配了 2 个主动技能、技能 id 不存在）就整体拒绝加载，
    // 让 Game 明确报错退出，而不是带着半坏的内容包继续跑。
    return !pack_.characters.empty() && !pack_.maps.empty() && !hasFatal();
}

void ContentLoader::poll() {
    // MVP：先不做热重载，等接到「下一步」里再做（见 docs/STATUS.md）
    pollTimer_ += 1.0f;
}

const ContentPack& ContentLoader::pack() const { return pack_; }

std::vector<std::string> ContentLoader::characterIds() const {
    std::vector<std::string> ids;
    for (const CharacterDef& def : pack_.characters) {
        ids.push_back(def.id);
    }
    return ids;
}

std::vector<std::string> ContentLoader::skillIds() const {
    std::vector<std::string> ids;
    for (const SkillDef& def : pack_.skills) {
        ids.push_back(def.id);
    }
    return ids;
}

std::vector<std::string> ContentLoader::mapIds() const {
    std::vector<std::string> ids;
    for (const MapDef& def : pack_.maps) {
        ids.push_back(def.id);
    }
    return ids;
}

const std::vector<LoadIssue>& ContentLoader::issues() const { return issues_; }

bool ContentLoader::hasFatal() const {
    for (const LoadIssue& issue : issues_) {
        if (issue.severity == IssueSeverity::Error) {
            return true;
        }
    }
    return false;
}

void ContentLoader::clearIssues() { issues_.clear(); }

const std::string& ContentLoader::root() const { return root_; }

const CharacterDef* ContentPack::findCharacter(const std::string& id) const {
    for (const CharacterDef& def : characters) {
        if (def.id == id) {
            return &def;
        }
    }
    return nullptr;
}

const SkillDef* ContentPack::findSkill(const std::string& id) const {
    for (const SkillDef& def : skills) {
        if (def.id == id) {
            return &def;
        }
    }
    return nullptr;
}

const MapDef* ContentPack::findMap(const std::string& id) const {
    for (const MapDef& def : maps) {
        if (def.id == id) {
            return &def;
        }
    }
    return nullptr;
}

} // namespace orbduel
