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
    float speedCap = 0.0f;        // >0 = 这只球的速度上限（px/s，每步钳一次）；0 = 只受地图上限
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
    // 测试靶：真打不动、不吃环境伤害、不会死，只记「挨了多少、回了多少」（ADR-043）。
    // 只给开发期用手工内容（wooden-dummy）开，正常角色不要写。
    bool testTarget = false;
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
    CooldownReset,    // 清空主动技能的冷却（目前只有拾取物在用）
    WallGain          // 撞墙增值：墙反弹后再把速度乘 (1 + value)，value > 0 才生效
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
    // lifesteal：每 capWindow 秒最多回 cap 比例的自身最大 HP（0 = 不封顶）。
    float cap = 0.0f;
    float capWindow = 3.0f;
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

// 蓄力冲刺：冷却到点后先蓄力，再沿「延迟锁定的敌人位置」冲出，撞到对手算一次重击。
// 默认蓄力时原地站住（速度清零）；`mobile` 打开后带着惯性边滑边蓄力。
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
    bool mobile = false;           // 蓄力时保持当前速度继续滑行（false = 原地站住，光球用 true）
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

// 痕迹的外观风格：只影响渲染，不影响判定。patch = 冰面（半透明圆 + 刻痕），
// shard = 发光晶体碎片（菱形 + 亮芯），给「光束余晖」这类非冰面痕迹用。
enum class TrailStyle {
    Patch = 0,
    Shard = 1,
};

// 地面痕迹：施放时（或移动中）在地上留一块圆形区域，有生命期，生命期随对局时间变长。
// 站在自己铺的痕迹上加速、对手踩上去减速；对手在上面待够时间会被冻住，此时挨的撞击/技能伤害加倍。
// 判定全是圆，和 hazards 一样不追求形状精确（ADR-031）。
struct TrailDef {
    bool enabled = false;
    TrailStyle style = TrailStyle::Patch;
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

// 导弹弹幕（主动，ADR-044）：在圆心周围 areaRadius 的圈里撒 count 枚导弹，落点先亮预警、
// 再下落 fallTime 秒。砸中对手吃 damage；砸中自己按 selfDamageScale 掉血 —— 这是目前唯一
// 会自伤的主动块。弹幕期间，那个圈对**施法者自己**是一道墙：第一次碰到就被沿径向弹出去
// （repelOnce = true），之后可以自由进出、进了就吃自伤。
// 圆心由 center 决定：foe = 施放瞬间对手的位置、self = 自己、midpoint = 两者中点。
enum class MissileCenter {
    Foe = 0,
    Self,
    Midpoint
};

struct MissileDef {
    bool enabled = false;
    int count = 16;              // 一次撒几枚
    float spread = 3.0f;         // 多少秒内撒完（错开发射，像弹幕不像一次性爆炸）
    float fallTime = 1.0f;       // 每枚从「出现在天上」到落地的时长（也是落点预警时长）
    float radius = 90.0f;        // 每枚的判定半径
    float damage = 30.0f;        // 砸中对手的伤害
    float selfDamageScale = 0.75f; // 砸中自己时按 damage × 本值掉血（0 = 不自伤）
    float areaRadius = 380.0f;   // 落点圈的半径，也是「只对自己生效的墙」的半径
    MissileCenter center = MissileCenter::Foe;
    float repelSpeed = 700.0f;   // 被自己那道墙弹开时给的速度（沿径向）
    bool repelOnce = true;       // true = 整个弹幕期间只弹一次；false = 每次碰边界都弹
};

// 混沌碰撞（被动，ADR-044）：墙反弹 / 撞球之后，把自己的速度方向随机偏 ±jitterDeg。
// 只改方向不改模长（旋转不会凭空加速）；同一 seed 可复现（走 Match 那条 Rng）。
struct ChaosDef {
    bool enabled = false;
    float jitterDeg = 10.0f;     // 偏移幅度（度，±）
    bool affectWall = true;      // 撞墙反弹后扰动
    bool affectBall = true;      // 球-球相撞后扰动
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

    // 接触冷却：> 0 时「碰到对手」不再消耗这块板，只让它进 contactCooldown 秒冷却
    // （板还在身上转，只是这段时间不再结算接触伤害）。0 = 老行为（碰一次就消失、等 respawn）。
    // 堡垒的装甲板需要它：板子被接触吃掉的话，齐射的那一刻「朝对手那块」恰好不在，
    // 齐射会永远打不中贴身的目标（ADR-039）。
    float contactCooldown = 0.0f;

    // 齐射（可选）：每隔 launchInterval 秒，把当时还亮着的板沿各自朝向射出去；
    // 射出去的板命中对手造成 launchDamage，然后按 respawn 补回（ADR-039）。
    // launchInterval = 0 表示不齐射，退回纯环绕。
    float launchInterval = 0.0f;  // 间隔（秒）；0 = 关闭
    float launchSpeed = 700.0f;   // 飞出去的初速
    float launchRange = 380.0f;   // 最远飞多远
    float launchDamage = 7.0f;    // 命中一次掉多少血
    float launchRadius = 12.0f;   // 板的判定半径
};

// 钩锁（主动）：朝对手甩出一根带链的钩子，命中后把对手往自己这边拽；
// 对手撞到自己身上那一帧结算「眩晕 + 伤害」。伤害和眩晕都随本局成功撞中的次数成长（ADR-038）。
// 只能挂在 cooldown 触发上（观战型没有玩家输入）。
struct HookDef {
    bool enabled = false;
    float range = 720.0f;        // 钩子最远飞行距离（到点没碰到就消失）
    float speed = 1300.0f;       // 钩头飞行速度
    float radius = 16.0f;        // 钩头判定半径（再叠加对手身体半径）
    float pullAccel = 2400.0f;   // 拽人时给对手的加速度（px/s²，恒定，不按质量缩放）
    float pullSeconds = 1.2f;    // 一次拽最多持续多久
    float pullMaxDist = 900.0f;  // 链子最长多长：超过就断（拽不动就放弃）
    float damage = 45.0f;        // 撞上自己那一帧的伤害（起始值）
    float stunSeconds = 0.7f;    // 眩晕时长（起始值）
    float damageStep = 3.0f;     // 每成功撞中一次 +多少伤害
    float damageMax = 90.0f;     // 伤害上限
    float stunStep = 0.03f;      // 每成功撞中一次 +多少眩晕
    float stunMax = 1.1f;        // 眩晕上限
};

// 虹吸（主动）：范围内每个对手掉 damage，自己回 selfHeal（每个命中目标各回一次，不封顶到 maxHp）。
struct SiphonDef {
    bool enabled = false;
    float radius = 200.0f;
    float damage = 16.0f;
    float selfHeal = 16.0f;
};

// 血管（主动）：朝最近的对手射出一根血管，命中后两球被硬性连在一起 duration 秒；
// 连接期间按步吸 damage 总量的血，自己被回 selfHeal 总量。连接期间两球互不碰撞（ADR-042）。
// 「刚性」= Match 每步解一次距离约束（质量加权），不是物理层的新约束类型。
struct VesselDef {
    bool enabled = false;
    float castRange = 300.0f;   // 施放门槛：这个范围内有活着的对手才发（否则不进冷却）
    float speed = 1300.0f;      // 血管头飞行速度
    float radius = 16.0f;       // 血管头判定半径（再叠加对手身体半径）
    float duration = 2.5f;      // 连住多久（也是吸完一根血管的时间）
    float damage = 24.0f;       // 整根吸完，对手一共掉多少血
    float selfHeal = 12.0f;     // 整根吸完，自己一共回多少血（和伤害逐段同比例结算）
};

// 血包（被动，挂在血债这类技能上）：血管每吸完一根，把「吸到伤害 × ratio」留在被吸者脚下。
// 自己和队友都能捡；生成它的那具身体在 selfLock 秒内捡不了自己的包（ADR-042）。
struct PackDef {
    bool enabled = false;
    float ratio = 0.5f;     // 吸血量 → 血包点数的比例（0~1）
    int maxAlive = 4;       // 场上同时最多几个（1~8，超了拆最老的）
    float life = 30.0f;     // 落地多少秒后消失（0 = 永不消失）
    float selfLock = 2.0f;  // 生成者自己多少秒内不能捡（0 = 不锁）
};

// 崩地（主动）：原地 windup 秒（速度清零），然后以自己为圆心 AoE 一次；
// 同一帧把自己放大 selfScale 倍、持续 selfScaleSeconds 秒（改的是 Body 半径，质量不动）。
struct SlamDef {
    bool enabled = false;
    float windup = 0.8f;
    float radius = 180.0f;
    float damage = 25.0f;
    float push = 240.0f;
    float selfScale = 1.5f;
    float selfScaleSeconds = 2.0f;
};

// 贯穿光束（主动，ADR-046）：windup 秒后沿瞄准方向打一条长 length、宽 width 的光束，
// 命中造成 damage + 沿光束方向 push。路径上的灼烧带复用 trail 块
// （trail 可以写在别的（被动）技能里，由 Match 出手时取用）。
//
// 折射：光束碰到场地边界或障碍物就按镜面反射继续走，最多切成 segments 段，
// **总长仍然是 length**（墙在前面就先拐弯，剩下的长度接着走）。第 i 段的伤害是
// damage × falloff^i，所以拐弯段是补刀，不是主输出。segments = 1 表示不折射，
// 但光束仍然会在第一次撞面处停住（不再穿墙）。
struct BeamDef {
    bool enabled = false;
    float windup = 1.2f;
    float length = 900.0f;
    float width = 36.0f;
    float damage = 30.0f;
    float push = 180.0f;
    int segments = 1;          // 最多几段直线（= 最多反射 segments-1 次）
    float falloff = 0.6f;      // 每拐一次的伤害倍率（0.6 → 100% / 60% / 36%）
};

// 布雷（主动）：每放一次丢一颗雷，同一时间最多 maxAlive 颗（超了拆最老的）。
// 对手进入 triggerRadius + 身体半径 后点火，fuse 秒后爆炸：blastRadius 内 damage + push。
// 连锁：一颗炸了会立刻给 chainRadius 内的其他雷点火。自己踩不炸 —— 只认对手。
struct MineDef {
    bool enabled = false;
    int maxAlive = 3;
    float triggerRadius = 90.0f;
    float fuse = 0.4f;
    float blastRadius = 140.0f;
    float damage = 35.0f;
    float push = 200.0f;
    float chainRadius = 120.0f;
};

// 回旋镖（主动）：飞 range（距离，不是时间）或命中后折返；去程 / 回程各 damage。
// 自己接回：返还 catchRefund 比例的剩余冷却，下一发伤害 ×(1 + catchBonus)。
// 撞到障碍：直接消失，不返还、也不算接回。
struct BoomerangDef {
    bool enabled = false;
    float range = 500.0f;
    float speed = 900.0f;
    float radius = 18.0f;
    float damage = 25.0f;
    float catchBonus = 0.4f;
    float catchRefund = 0.4f;
};

// 腐蚀光环（被动）：radius 内对手每秒掉 dps；待在光环里每 stackInterval 秒叠一层毒（上限 stackMax）。
// 离开光环 stackClear 秒后毒层清零（余毒）。
struct AuraDef {
    bool enabled = false;
    float radius = 200.0f;
    float dps = 6.0f;
    float stackInterval = 1.0f;
    int stackMax = 4;
    float stackClear = 2.0f;
};

// 疫爆（主动）：引爆 radius 内每个对手身上的毒层，每层 damagePerStack（最多 maxStacks 层），引爆后清空。
struct DetonateDef {
    bool enabled = false;
    float radius = 200.0f;
    float damagePerStack = 8.0f;
    int maxStacks = 4;
};

// 状态层（原语 #1，ADR-047）：毒层不只是「引爆的弹药」——它自己会烧、会增殖，
// 离场时按层数在原地溢出一片毒雾，满层引爆再补一次减速。
// 有效上限是 stackMax：光环叠层与增殖都按它封顶（detonate.maxStacks 也要 ≥ 它才有意义）。
struct StatusDef {
    bool enabled = false;
    int stackMax = 6;            // 层数上限，同时是「满层」判定线
    float stackDot = 1.2f;       // 每层每秒伤害（与光环 dps 叠加）
    float regrowSeconds = 3.0f;  // 中毒期间自己再 +1 层的间隔（0 = 不增殖）
    float slowSeconds = 0.0f;    // 满层引爆后的减速时长（0 = 不上减速）
    float slowScale = 1.0f;      // 满层引爆后的速度倍率
    // 溢出：层数清零那一刻在受害者位置留一片区域（只伤害对手，自己与队友无害）
    float overflowBaseRadius = 0.0f;
    float overflowPerStack = 0.0f;
    float overflowLife = 0.0f;   // 0 = 不出毒雾
    float overflowDps = 0.0f;
    float overflowSlowScale = 1.0f;
};

// 危险物（原语 #2，ADR-048）：一次生成、有寿命的场上产物，两种形态：
//   solid = true  进物理当障碍（石柱）：对手撞上掉 contactDamage，撞满 hitsToBreak 次碎；
//   solid = false 只判伤害（碎石带 / 毒雾）：区域内每秒 dps + 减速 slowScale，不挡路。
// 同一技能在场上最多 maxAlive 个（超了拆最老的）；life = 0 表示不消失。
// count > 1 时以生成点为圆心、ringRadius 为半径均分摆开。
struct HazardSpec {
    bool solid = false;
    int count = 1;
    float ringRadius = 0.0f;
    float radius = 60.0f;
    float life = 6.0f;
    int maxAlive = 4;
    float dps = 0.0f;
    float slowScale = 1.0f;
    float contactDamage = 0.0f;
    int hitsToBreak = 0;
    // 名额分组：maxAlive 按「同一 owner + 同一 group」计数。0 = 按本数组的序号自动分组，
    // 显式填同一个值可以让「崩地的石柱」和「撞墙剥落的石柱」共用一份名额。
    int group = 0;
};

// 铺场（原语 #3，ADR-049）：每隔 interval 秒在自己脚下钉一个地面物；对手碰到掉 damage + 减速，
// 并且这一次就被碾掉（自己踩不消）。不设总量上限、不设寿命——限制在伤害低。
struct PatchDef {
    bool enabled = false;
    float interval = 4.0f;
    float radius = 26.0f;
    float damage = 4.0f;
    float slowScale = 0.7f;
    float slowSeconds = 1.0f;
};

// 形态（原语 #4，ADR-050）：与最近对手距离 ≤ range 时自动进入贴身形态，每 tickSeconds 对
// 贴住的目标结算一次 damage；拉开距离立即退出，无冷却、无代价。
struct StanceDef {
    bool enabled = false;
    float range = 250.0f;
    float tickSeconds = 0.5f;
    float damage = 9.0f;
    float touchSlack = 12.0f;    // 判定：双方半径和 + 本值
};

// 落雷：在对手位置亮 warnTime 秒预警圈（radius），到时砸 damage。
// follow = true：预警圈跟着对手走（跑不掉，靠冷却限频）；false：钉在亮圈时的位置（能躲）。
// trigger.kind = passive 时自己按 interval 循环；cooldown 时由冷却驱动（interval 不参与）。
struct StrikeDef {
    bool enabled = false;
    float interval = 5.0f;
    float warnTime = 0.8f;
    float radius = 90.0f;
    float damage = 28.0f;
    bool follow = true;
    float followSeconds = 0.0f;   // >0 = 预警圈只跟这么多秒就钉住（0 = 全程跟着，必定砸在落脚点）
};

// 定罪（ADR-045）：标记最近的 targets 个对手（主动款一秒一个，被动款常驻）。
// 被标记者：受到的非环境伤害 ×damageScale（易伤）；
//            对标记者及其队友造成的伤害 ×dealtScale（压制，只作用于「标记者这一方」）；
//            速度 ×slowScale（减速）。
// seconds = 0 表示不过期：被动款每步重挑目标，被标记者死了 / 跑出最近 N 名就自动换人。
struct MarkDef {
    bool enabled = false;
    float seconds = 4.0f;
    float damageScale = 1.2f;
    int targets = 1;
    float slowScale = 1.0f;
    float dealtScale = 1.0f;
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
    MissileDef missile;
    ChaosDef chaos;
    OrbitDef orbit;
    HookDef hook;
    SiphonDef siphon;
    VesselDef vessel;
    PackDef pack;
    SlamDef slam;
    BeamDef beam;
    MineDef mine;
    BoomerangDef boomerang;
    AuraDef aura;
    DetonateDef detonate;
    // ADR-047~050 的四个新原语
    StatusDef status;
    std::vector<HazardSpec> hazardOnCast;   // 施放那一步在施放点生成
    std::vector<HazardSpec> hazardOnWall;   // 撞到场地边界时在撞击点生成
    PatchDef patch;
    StanceDef stance;
    StrikeDef strike;
    MarkDef mark;
    std::vector<ModifierDef> modifiers;
    std::vector<VfxDef> vfx;
    bool stackRefresh = true;
    int priority = 10;
    std::string sourceFile;      // 例如 "skills/dash.json"
    // 施放音色（ADR-041）：空 = 不出声（默认）。只认引擎内置的几个 id
    // （laser / energy / dark），内容包暂时不能自带音频文件。
    std::string sfx;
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

// 出生点完全由引擎在开局时随机生成，**不再写进 map.json**（2026-11-16 起：
// 地图只管场地、障碍和缩圈，出生点是运行时行为）。
//
// 生成规则（Match::setup）：在竞技场内取点，离墙 ≥ 墙厚 + 最大球半径 + kSpawnWallMargin，
// 不压障碍（净空 kSpawnObstacleClearance），两点间距 ≥ 场地短边 × spawnMinDistanceRatio；
// 朝向一律指向场地中心，再随机偏 ±kSpawnDirJitterDeg。种子来自本局 Rng，所以 --seed 可复现。
constexpr float kSpawnDirJitterDeg = 30.0f;       // 朝向的随机幅度（度，±）
constexpr int kSpawnPickRetries = 20;             // 间距不合格时最多重抽几次
constexpr float kSpawnMinDistanceRatio = 0.25f;   // 默认最小间距 = 场地短边 × 这个比例
constexpr float kSpawnWallMargin = 8.0f;          // 离墙余量（球半径之外）
constexpr float kSpawnObstacleClearance = 30.0f;  // 与障碍的净空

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
    Spike,            // 地刺：贴着场地边生成，碰到扣固定伤害，扎一次就消失
    Block,            // 可破坏掩体：长条（width > 0）或圆（width = 0），带 HP，撞 / 炸都会掉血
    Meteor,           // 陨石雨：一整轮火球落在场地里，砸中谁算谁（无主）
    Swap              // 位置互换：所有活着的球位置轮转一圈
};

// HazardKind 的个数：HazardSystem 的按 kind 开关表用这个开数组。
constexpr std::size_t kHazardKindCount = 9;

// 拾取物的四个细分档（EVENTS 页的四个小开关）。下标即存档键顺序：
// 回血 / 护盾 / 减 CD / 反弹糖。别的 op 落在 0（回血）格，见 pickupOpSlot()。
constexpr std::size_t kPickupOpCount = 4;

inline int pickupOpSlot(ModifierOp op) {
    switch (op) {
    case ModifierOp::Shield:
        return 1;
    case ModifierOp::CooldownReset:
        return 2;
    case ModifierOp::BounceBoost:
        return 3;
    default:
        return 0;
    }
}

// 存档 / 日志里的键名，顺序和 pickupOpSlot 一致。
inline const char* pickupOpKey(int slot) {
    switch (slot) {
    case 1:
        return "shield";
    case 2:
        return "cooldown";
    case 3:
        return "bounce";
    default:
        return "heal";
    }
}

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
    // 仅 block（ADR-059）：长条 = width > 0 的矩形（length 作长边、width 作短边），
    // width = 0 时是半径 radius 的圆。hp 是总血量，撞击伤害 = 相对速度 × impactScale。
    float width = 0.0f;
    float hp = 100.0f;
    float impactScale = 0.06f;
    // 仅 meteor：一轮撒几颗、下落多快。落点由 MeteorField 在场地里抽。
    int count = 6;
    float fallTime = 1.1f;       // 从出现到落地（秒）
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
    bool kindEnabled[kHazardKindCount] = {true, true, true, true, true, true, true, true, true};
    // 拾取物细分开关，下标见 pickupOpSlot()。关掉的 op 永远不生成（kind 本身还开着）。
    bool pickupEnabled[kPickupOpCount] = {true, true, true, true};
    // 每局开局时，再从「已经开着的 kind」里随机关掉几类（0 = 每局都一样）。
    // 随机源是本局的 hazard Rng，所以 --seed 能复现；实际关掉了哪几类会写日志。
    int randomOffKinds = 1;
    // 终结方式：false = 地图缩圈（默认），true = 全图毒物（不缩圈，30s 起全场环境伤害）。
    // 存在 events.json 里（这是目前唯一的对局用户设置存档），不影响观战回归的默认值。
    bool poisonEndgame = false;

    bool operator==(const HazardSettings& other) const {
        if (maxPerMatch != other.maxPerMatch || intervalSec != other.intervalSec ||
            randomOffKinds != other.randomOffKinds ||
            poisonEndgame != other.poisonEndgame) {
            return false;
        }
        for (std::size_t i = 0; i < kHazardKindCount; ++i) {
            if (kindEnabled[i] != other.kindEnabled[i]) {
                return false;
            }
        }
        for (std::size_t i = 0; i < kPickupOpCount; ++i) {
            if (pickupEnabled[i] != other.pickupEnabled[i]) {
                return false;
            }
        }
        return true;
    }
};

// 设置页能调到的上限。再大就不是「随机物」而是「背景装饰」了。
constexpr int kHazardMaxPerMatchLimit = 20;

// 「每局随机关掉几类」的档位上限：最多关 3 类，而且永远至少留 2 类 ——
// 全关掉的话随机事件就名存实亡，玩家会以为是 bug。
constexpr int kHazardRandomOffMax = 3;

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
    std::vector<ObstacleDef> obstacles;
    float spawnMinDistanceRatio = kSpawnMinDistanceRatio;  // 可被 map.json 覆盖
    PhysicsDef physics;
    ShrinkDef shrink;
    CrushDef crush;
    // 随机事件模板（可选；老地图没有这个字段，行为完全不变）
    std::vector<HazardDef> hazards;
    std::uint32_t seed = 0;
    std::string sourceDir;       // 例如 "maps/duel-basic"
};

// 竞猜经济（ADR-062，设计稿 §4）：数值只在 content/betting/economy.json。
// 保险保费是派生值（见设计稿 §6），不存字段；赔率参数的 kHp / kTime 等也不在这里。
struct BettingEconomy {
    float startingCash = 1000.0f;
    float minStake = 10.0f;
    float maxStake = 200.0f;
    float vig = 0.05f;
    float reopenPrice = 5.0f;         // 赛中「开眼」一次
    float intelOpenPrice = 0.0f;      // 情报第一档（公开，免费）
    float intelHiddenPrice = 30.0f;   // 第二档：隐藏修正
    float intelPreviewPrice = 80.0f;  // 第三档：赛中预告
    float window1At = 15.0f;          // 第一个加注窗口开始（秒）
    float windowSeconds = 5.0f;       // 窗口时长
};

struct ContentPack {
    std::vector<CharacterDef> characters;
    std::vector<SkillDef> skills;
    std::vector<MapDef> maps;
    BettingEconomy betting{};

    const CharacterDef* findCharacter(const std::string& id) const;
    const SkillDef* findSkill(const std::string& id) const;
    const MapDef* findMap(const std::string& id) const;
};

} // namespace orbduel
