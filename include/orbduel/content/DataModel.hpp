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

// 地面痕迹：施放时（或移动中）在地上留一块圆形区域，有生命期，生命期随对局时间变长。
// 站在自己铺的痕迹上加速、对手踩上去减速；对手在上面待够时间会被冻住，此时挨的撞击/技能伤害加倍。
// 判定全是圆，和 hazards 一样不追求形状精确（ADR-031）。
struct TrailDef {
    bool enabled = false;
    float radius = 60.0f;            // 单块半径
    float life = 3.0f;               // 生命期（开局）；0 = 永久存在（不随时间消失）
    float lifeMax = 6.0f;            // 长满时的生命期
    float growthSeconds = 90.0f;     // 多少秒从 life 长到 lifeMax
    float spacing = 60.0f;           // 移动时每走多少 px 铺一块；0 = 只在施放时铺
    int maxPatches = 12;             // 这个技能在场上同时最多留几块（只算自己铺的）
    float selfScale = 1.25f;         // 自己在痕迹上的速度倍率
    float foeScale = 0.65f;          // 对手在痕迹上的速度倍率
    float foeSpeedFloor = 260.0f;    // 对手速度被压到这里就不再降（「留一些速度」）
    float chillSeconds = 1.5f;       // 对手在痕迹上累计待多久被冻住
    float chillDecay = 0.5f;         // 离开痕迹后每秒衰减掉当前累积值的比例
    float dps = 0.0f;                // 对手踩在痕迹上每秒掉多少血
    float burstDamage = 0.0f;        // 冻住那一刻的碎冰伤害（先结算再上状态，不吃翻倍）
    float frozenSeconds = 0.6f;      // 冻住时长
    float frozenScale = 0.05f;       // 冻住期间的速度倍率
    float frozenDamageScale = 2.0f;  // 对冻住目标的伤害倍率（撞击/技能，不含环境伤害）
};

// 超速自爆：自己的速度超过 threshold 就炸一次（回到 resetSpeed、自扣 selfDamage、
// 对 radius 内的对手造成 damage + push）。炸完速度必然低于阈值，所以不需要额外的开关（ADR-032）。
struct BurstDef {
    bool enabled = false;
    float threshold = 400.0f;      // 第一次触发的速度
    float thresholdStep = 40.0f;   // 每爆一次阈值抬多少（越爆越难爆）
    float thresholdMax = 800.0f;   // 阈值上限，防止后期变成「永不触发」
    float cooldown = 1.5f;         // 内置 CD：两次爆炸的最小间隔（防一帧内连爆）
    float resetSpeed = 200.0f;
    float selfDamage = 0.0f;
    float radius = 150.0f;
    float damage = 40.0f;
    float push = 200.0f;
};

// 天降火球（陨火天降）：施放后在全场均匀撒 count 颗火球，每颗先亮落点、再下落 fallTime 秒砸下。
// 砸中对手吃 damage，砸中自己回 selfHeal（**不扣血**）。落点不写进数据 —— 施放时一次性抽样，
// 之后不会追人，所以命中靠运气，只能用「颗数 × 判定半径」补（ADR-034）。
struct MeteorDef {
    bool enabled = false;
    int count = 20;            // 一次施放撒几颗
    float spread = 2.4f;       // 多少秒内撒完（错开发射，看起来像火雨而不是一次性爆炸）
    float fallTime = 0.55f;    // 每颗从「出现在天上」到落地的时长（也是落点预警时长）
    float radius = 110.0f;     // 砸中判定半径
    float damage = 30.0f;      // 砸中对手的伤害
    float selfHeal = 12.0f;    // 砸中自己的回血（不扣血，也不封顶）
};

// 环绕小球（熔火环）：常驻被动，几颗小球绕着自己转。碰到对手造成 damage + 沿法线 push，
// 碰一次就消失，respawn 秒后补回同一个槽位。槽位上限按对局时间从 count 长到 countMax（ADR-034）。
struct OrbitDef {
    bool enabled = false;
    int count = 4;             // 开局槽位数
    int countMax = 8;          // 长满时的槽位数（最多 8）
    float growthSeconds = 90.0f; // 多少秒长满
    float radius = 46.0f;      // 环绕半径（离身体中心的距离）
    float orbRadius = 8.0f;    // 小球判定 / 绘制半径
    float spinDeg = 120.0f;    // 角速度（度/秒，正数 = 屏幕坐标顺时针）
    float damage = 14.0f;      // 碰一次对手掉多少血
    float push = 140.0f;       // 碰一次沿法线推开的速度
    float respawn = 2.5f;      // 撞掉之后多久补回来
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
    TrailDef trail;
    BurstDef burst;
    MeteorDef meteor;
    OrbitDef orbit;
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

// 一个候选出生点。地图的 spawns 是**候选池**：2 球开局从池里不放回抽 2 个点，
// 各自按 dir 的基准朝向前进。只写 2 个点 = 固定出生（老地图行为不变）。
struct SpawnDef {
    Vec2 pos{};
    Vec2 dir{1.0f, 0.0f};        // 基准朝向；实际朝向还会随机偏 ±kSpawnDirJitterDeg
    std::string character;       // 可选：指定该出生点固定角色
};

// 出生点规则。除了间距比例可以按图覆盖（MapDef::spawnMinDistanceRatio），
// 其余都是引擎行为，不写进 map.json。
constexpr float kSpawnDirJitterDeg = 30.0f;       // 朝向相对 dir 的随机幅度（度，±）
constexpr int kSpawnPickRetries = 20;             // 间距不合格时最多重抽几次
constexpr float kSpawnMinDistanceRatio = 0.25f;   // 默认最小间距 = 场地短边 × 这个比例
constexpr float kSpawnWallMargin = 8.0f;          // 离墙余量（球半径之外，加载期校验用）
constexpr float kSpawnObstacleClearance = 30.0f;  // 与障碍的净空（加载期校验用）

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

    // 低速脱困：球的速度连续低于 escapeSpeed 满 escapeSeconds 秒，就朝当前方向爆一段
    // escapeBoost 的速度摆脱；之后冷却 escapeCooldown 秒（ADR-032）。对所有球通用。
    float escapeSpeed = 120.0f;
    float escapeSeconds = 2.0f;
    float escapeBoost = 500.0f;
    float escapeCooldown = 5.0f;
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
    Launcher,         // 弹射板：站上去就被按板面朝向弹飞
    Spike             // 地刺：贴着场地边生成，碰到扣固定伤害，扎一次就消失
};

// HazardKind 的个数：HazardSystem 的按 kind 开关表用这个开数组。
constexpr std::size_t kHazardKindCount = 6;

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
    float length = 140.0f;       // 仅 spike：沿墙铺开多长（画出来是一排刺，判定仍用 radius）
};

// 运行时的随机事件设置：由游戏内的 EVENTS 页编辑，存到用户目录（不进内容文件）。
// 放在 DataModel 里是因为 game（界面）和 match（生效）都要用，而两边都依赖 content。
struct HazardSettings {
    // 每局最多生成几次（所有 kind 共用同一个名额）；0 = 不限，回到按模板时间轴刷的老行为。
    // 有名额时生成时机不再按各模板的 firstAt 走，改成「第一次 = 启用模板里最早的 firstAt，
    // 之后每次在上一次的基础上加『这次抽到的模板的 interval』」。
    int maxPerMatch = 0;
    // 全局节拍（秒）：> 0 时不再看模板自己的 interval，改成每 N 秒生成一个（所有 kind 共用
    // 一条拍子，抽到哪条由 Rng 决定）；名额模式下同时受 maxPerMatch 限制。
    // 0（默认）= AUTO，按内容模板的 firstAt / interval 走 —— 和加这个字段之前完全一样。
    // 档位取 kHazardIntervalStep 的倍数（5 / 10 / ... / 30）；手改存档可以是任意秒数。
    int intervalSec = 0;
    // 按 kind 的开关，下标 = static_cast<std::size_t>(kind)。关掉的 kind 永远不生成，
    // 也不占名额（抽不到它）。
    bool kindEnabled[kHazardKindCount] = {true, true, true, true, true, true};

    bool operator==(const HazardSettings& other) const {
        if (maxPerMatch != other.maxPerMatch || intervalSec != other.intervalSec) {
            return false;
        }
        for (std::size_t i = 0; i < kHazardKindCount; ++i) {
            if (kindEnabled[i] != other.kindEnabled[i]) {
                return false;
            }
        }
        return true;
    }
};

// 设置页能调到的上限。再大就不是「随机物」而是「背景装饰」了。
constexpr int kHazardMaxPerMatchLimit = 20;

// 事件页「间隔」的档位：0 = AUTO（跟内容模板走），其余按 step 递增到上限。
// 5 秒是「一局里一直在出事」的下限，30 秒是「偶尔来一个」的上限，再往两边就不是调节是换玩法了。
constexpr int kHazardIntervalMin = 5;
constexpr int kHazardIntervalMax = 30;
constexpr int kHazardIntervalStep = 5;

struct MapDef {
    int format = 1;
    std::string id;
    LocalizedText name;
    Vec2 size{1280.0f, 720.0f};
    ThemeDef theme;
    std::vector<SpawnDef> spawns;           // 候选池（≥ 2 个）
    float spawnMinDistanceRatio = kSpawnMinDistanceRatio;  // 可被 map.json 覆盖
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
