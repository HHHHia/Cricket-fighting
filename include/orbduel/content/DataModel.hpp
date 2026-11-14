#pragma once

// 内容数据模型：纯数据，不依赖 SDL2，也不依赖 physics。
// 字段与 content/schema/*.schema.json 一一对应；改动必须同步
// docs/CONTENT_FORMAT.md 与 schema（AGENTS 铁律 1）。

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "orbduel/core/Types.hpp"

namespace orbduel {

struct LocalizedText {
    std::string en;
    std::string zh;
};

struct SkinDef {
    std::string texture;          // 相对角色目录
    std::string shape = "sprite"; // "sprite" 画贴图 | "triangle" 程序化皮肤
    float scale = 1.0f;           // 只影响绘制
    Vec2 anchor{0.5f, 0.5f};      // 归一化锚点
    Rgba tint{255, 255, 255, 255};
};

struct HitboxDef {
    float radius = 18.0f;
    Vec2 offset{};                // 贴图中心 → 碰撞中心的偏移
    bool ghost = false;           // true：对方可以穿进身体（黑洞），不做分离也不推人
    float contact = 0.0f;         // 接触伤害系数：0 = 撞它不掉血；1 = 常规撞击伤害（和地图 damageScale 取大）
};

struct StatsDef {
    float mass = 1.0f;
    float massMax = 0.0f;         // > mass 时质量随对局时间从 mass 长到 massMax
    float massRamp = 90.0f;       // 多少秒长到 massMax
    float restitution = 0.95f;
    float maxHp = 100.0f;
    float startSpeed = 420.0f;
};

struct CharacterDef {
    int format = 1;
    std::string id;
    LocalizedText name;
    SkinDef skin;
    HitboxDef hitbox;
    StatsDef stats;
    // 技能 id。主动技能最多 1 个（触发方式是 cooldown 或 manual），被动不限个数。
    std::vector<std::string> skills;
    std::string sourceDir;             // 例如 "characters/lancer"
};

enum class TriggerKind {
    Cooldown = 0,
    OnHit,
    OnHitBy,
    OnLowHp,
    OnWallBounce,
    Manual,           // 预留给玩家输入
    Passive           // 被动：开局就生效，不进冷却循环
};

enum class ModifierOp {
    AddSpeed = 0,
    Shield,
    Lifesteal,
    SlowField,
    Teleport,
    Resize,
    BounceBoost,
    Heal,
    Pierce,           // 贯穿：撞到对手不弹开、直接穿过，并按 value/minSpeed/push 结算
    CooldownReset     // 清空主动技能的冷却（目前只有拾取物在用）
};

enum class Curve {
    Linear = 0,
    EaseOut,
    EaseInOut
};

enum class VfxType {
    Trail = 0,
    Burst,
    Ring,
    Flash,
    ScreenShake,
    HitStop
};

enum class VfxOn {
    Cast = 0,
    Hit,
    Expire
};

struct TriggerDef {
    TriggerKind kind = TriggerKind::Cooldown;
    float cooldown = 5.0f;
    float hpBelow = 0.3f;
};

struct ModifierDef {
    ModifierOp op = ModifierOp::AddSpeed;
    float value = 0.0f;
    float duration = 0.0f;
    float radius = 0.0f;
    float factor = 1.0f;
    float minSpeed = 0.0f;   // pierce：自身速度 ≥ 它才贯穿
    float push = 0.0f;       // pierce：穿过时给对手加的速度（沿碰撞法线）
    Curve curve = Curve::Linear;
};

struct VfxDef {
    VfxOn on = VfxOn::Cast;
    VfxType type = VfxType::Burst;
    Rgba color{255, 255, 255, 255};
    float duration = 0.5f;
    float value = 0.0f;
    int count = 12;
};

// 蓄力冲刺：冷却到点后先原地蓄力，再沿「延迟锁定的敌人位置」冲出，撞到对手算一次重击。
struct ChargeDef {
    bool enabled = false;
    float duration = 3.0f;         // 蓄力时长（秒，第一次放的时候用）
    float durationMin = 0.0f;      // 放熟之后的蓄力时长下限（0 = 瞬发）
    int durationLearningCasts = 10; // 放几次把蓄力时间压到 durationMin
    float releaseSpeed = 500.0f;   // 释放瞬间的速度
    float aimLag = 0.3f;           // 锁定点落后敌人多少秒（第一次放的时候用）
    float aimJitterDeg = 6.0f;     // 锁定方向的随机抖动（度，第一次放的时候用）
    float aimLagMin = 0.05f;       // 放熟之后的下限
    float aimJitterMinDeg = 0.5f;  // 放熟之后的下限
    int aimLearningCasts = 5;      // 放几次达到最准
    int interruptImmuneCasts = 15; // 放够几次之后蓄力打不断
    float ramDamageScale = 0.12f;  // 撞击额外伤害 = scale × 接触瞬间相对速度
    float turnSpeed = 240.0f;      // 蓄力时身体转向瞄准方向的角速度（度/秒；只影响外观）
};

// 引力井（被动）：把范围内的敌人往自己中心拉；敌人进到核心圈就掉血、并被随机传送走。
// 范围、核心伤害都按「本局已进行时间 / growthSeconds」线性长到上限。
struct GravityDef {
    bool enabled = false;
    float range = 260.0f;         // 起始吸力半径
    float rangeMax = 260.0f;      // 长满时的吸力半径
    float accel = 420.0f;         // 向心加速度（px/s²），保留切向速度 → 会绕圈
    float coreFactor = 0.7f;      // 核心半径 = 本值 × 自身碰撞半径
    float damage = 6.0f;          // 核心伤害起始值
    float damageMax = 18.0f;      // 核心伤害上限
    float growthSeconds = 90.0f;  // 多少秒长满（范围与核心伤害共用）
    float dpsEdge = 0.0f;         // 站在吸力场边缘每秒掉多少血
    float dpsCenter = 0.0f;       // 站在中心每秒掉多少血（按距离线性插值）
    float tickInterval = 0.5f;    // 核心内两次核心伤害的最小间隔
    float teleportGuard = 1.5f;   // 同一个人两次传送的最小间隔
    float teleportMinDist = 240.0f; // 落点离黑洞至少多远
};

// 万向天引（大招）：范围内持续吸力 → N 秒后原地爆炸；期间自己无敌、被动失效、不吃撞击伤害。
// 范围、时长、伤害按时间线性成长；冷却固定用 trigger.cooldown（爆炸之后才开始算）。
struct OmnipullDef {
    bool enabled = false;
    float rangeFrom = 200.0f;
    float rangeTo = 340.0f;
    float accel = 1200.0f;
    float durationFrom = 2.0f;
    float durationTo = 5.0f;
    float damageFrom = 20.0f;
    float damageTo = 48.0f;
    float growthSeconds = 90.0f;
    float dpsEdge = 0.0f;
    float dpsCenter = 0.0f;
    bool invincible = true;
    bool suppressPassive = true;
};

struct SkillDef {
    int format = 1;
    std::string id;
    LocalizedText name;
    // 图鉴页的一句话效果说明（可空；空着就只显示名字和触发方式）
    LocalizedText desc;
    TriggerDef trigger;
    ChargeDef charge;
    GravityDef gravity;
    OmnipullDef omnipull;
    std::vector<ModifierDef> modifiers;
    std::vector<VfxDef> vfx;
    bool stackRefresh = true;
    int priority = 10;
    std::string sourceFile;      // 例如 "skills/dash.json"
};

// 主动技能 = 会被「放」一次、有施放动作/冷却的：cooldown / manual。
// 其余 trigger（passive / on_hit / on_hit_by / on_low_hp / on_wall_bounce）都算被动。
// 规则：一个角色最多带 1 个主动技能（ContentLoader 与 validate_content.ps1 都会拦）。
inline bool isActiveSkill(const SkillDef& def) {
    return def.trigger.kind == TriggerKind::Cooldown || def.trigger.kind == TriggerKind::Manual;
}

struct ObstacleDef {
    std::string shape;           // "rect" | "circle"
    Vec2 pos{};
    Vec2 size{};
    float radius = 0.0f;
    float restitution = 1.0f;
};

struct SpawnDef {
    Vec2 pos{};
    Vec2 dir{1.0f, 0.0f};
    std::string character;       // 可选：指定该出生点固定角色
};

struct ThemeDef {
    std::string bgTexture;       // 可为空
    Rgba bgColor{16, 17, 24, 255};
    Rgba wallColor{90, 120, 255, 255};
    float wallThickness = 6.0f;
};

struct PhysicsDef {
    float wallRestitution = 0.98f;
    float bounceJitterDeg = 1.5f;
    float maxSpeed = 1800.0f;
    float damageScale = 1.0f;
    float refSpeed = 400.0f;
};

struct ShrinkDef {
    float firstAt = 25.0f;
    float interval = 12.0f;
    float step = 0.08f;
    float minInset = 0.40f;
    float warnTime = 1.0f;
    float animTime = 1.5f;
    float damagePerSec = 4.0f;
    float lullTrigger = 8.0f;
};

// 地图随机事件：数据里只写「模板」（什么时候、多大、多少伤害），
// **位置不写**——运行时用一条独立的 Rng 抽样（ADR-023）。
// 种子由 Match 从本局随机源派生，所以 --seed 也能决定位置，抽样却不消耗那条流。
enum class HazardKind {
    ZoneDamage = 0,   // 炮击区：预警结束后砸一次，圈内伤害一次 + 击退
    ZoneSlow,         // 区域内减速（泥沼）
    Portal,           // 成对传送：踩到一个，从另一个出来
    Pickup,           // 拾取：碰到即生效并消失（回血 / 护盾 / 减 CD / 反弹糖）
    Launcher          // 弹射板：站上去就被按板面朝向弹飞
};

// HazardKind 的个数：HazardSystem 的按 kind 开关表用这个开数组。
constexpr std::size_t kHazardKindCount = 5;

// 缩圈压碎障碍时的爆炸伤害。地图级：不写就是关的。
struct CrushDef {
    bool enabled = false;
    float radius = 110.0f;   // 爆炸半径
    float damage = 25.0f;    // 边缘伤害；中心满值，按距离线性衰减到 0
};

struct HazardDef {
    // 内容级开关：false = 这条事件完全不生成。将来的设置页可以按这里逐条开关，
    // 引擎侧不用再改（运行时还有 HazardSystem::setKindEnabled() 可按 kind 群开关）。
    bool enabled = true;
    HazardKind kind = HazardKind::ZoneDamage;
    float firstAt = 12.0f;       // 第一次出现的对局时间（秒）
    float interval = 0.0f;       // 之后每隔多久再出现一次；0 = 只出现一次
    int maxAlive = 1;            // 同时最多存在几个（1–8）
    float warnTime = 1.5f;       // 预警时长：画得出轮廓，但不生效
    float activeTime = 2.0f;     // 生效 / 存在时长
    float radius = 90.0f;        // 圆半径
    float value = 0.0f;          // zone_damage：砸中一次的伤害；pickup：数值
    float factor = 0.6f;         // 仅 zone_slow：区域内每秒把速度缩到这个比例
    ModifierOp op = ModifierOp::Heal;   // 仅 pickup：生效的修饰器（复用技能那套 op）
    float duration = 0.0f;       // 仅 pickup：bounce_boost 这类要持续一段时间的用
    float pairDist = 320.0f;     // 仅 portal：两个门的间距
    float minPlayerDist = 120.0f; // 生成时离球至少多远（防止脸贴脸偷袭）
    float portalGuard = 0.8f;    // 仅 portal：传完之后的免疫时长（防止两门之间来回弹）
    float angle = 0.0f;          // 仅 launcher：弹射方向（度，0 = +X，屏幕坐标顺时针）
    bool hasAngle = false;       // 仅 launcher：内容没写 angle 时为 false，生成时改朝场地中心
    float speed = 760.0f;        // 仅 launcher：弹飞速度（覆盖当前速度，物理侧再按 maxSpeed 限幅）
    float push = 0.0f;           // 仅 zone_damage：砸中时沿「远离落点」方向的击退速度
};

struct MapDef {
    int format = 1;
    std::string id;
    LocalizedText name;
    Vec2 size{1280.0f, 720.0f};
    ThemeDef theme;
    std::vector<SpawnDef> spawns;
    std::vector<ObstacleDef> obstacles;
    PhysicsDef physics;
    ShrinkDef shrink;
    CrushDef crush;
    // 随机事件模板（可选；老地图没有这个字段，行为完全不变）
    std::vector<HazardDef> hazards;
    std::uint32_t seed = 0;
    std::string sourceDir;       // 例如 "maps/duel-basic"
};

struct ContentPack {
    std::vector<CharacterDef> characters;
    std::vector<SkillDef> skills;
    std::vector<MapDef> maps;

    const CharacterDef* findCharacter(const std::string& id) const;
    const SkillDef* findSkill(const std::string& id) const;
    const MapDef* findMap(const std::string& id) const;
};

} // namespace orbduel
