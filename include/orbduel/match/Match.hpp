#pragma once

// 一局比赛：把 CharacterDef 翻译成 Body + Fighter，结算伤害/连击/胜负，
// 调度 StallGuard 与 Zone。
//
// 不变量（match 契约）：
//   1. HP 只存在 Fighter 里，physics::Body 没有 hp 字段
//   2. 扣血唯一入口是 applyDamage()
//   3. 环境伤害不计连击
//   4. 对局结束后不再结算伤害

#include <memory>
#include <vector>

#include "orbduel/core/Types.hpp"
#include "orbduel/match/Hazard.hpp"
#include "orbduel/match/Limits.hpp"
#include "orbduel/match/MatchRule.hpp"
#include "orbduel/match/Meteor.hpp"
#include "orbduel/match/Skill.hpp"
#include "orbduel/match/StallGuard.hpp"
#include "orbduel/match/Trail.hpp"
#include "orbduel/match/Zone.hpp"

namespace orbduel {

class EventBus;
class World;
class Arena;
class Rng;
struct Body;
struct CharacterDef;
struct MapDef;
struct ContentPack;

enum class MatchPhase {
    Idle = 0,
    Fighting,
    Finished
};

// 伤害来源：只有「撞击」和「技能」对冻住的目标翻倍；环境伤害（缩圈 / 随机事件 / 压碎）
// 不翻倍，否则冰面 + 炮击会变成一套无解的连招（ADR-031）。
enum class DamageSource {
    Impact = 0,
    Skill,
    Environment
};

// 测试靶的运动方式（--dummy-mode，ADR-043）。
// Still = 钉在出生点不动（默认，测数值最稳）；Circle = 绕场地中心匀速跑；Chase = 追最近的对手。
enum class TestDummyMode {
    Still = 0,
    Circle,
    Chase
};

// 环绕小球的槽位上限：内容里的 count / countMax 最多到这里（再多一颗球就挤成一圈糊了）。
constexpr int kMaxOrbitSlots = 8;

// 定罪标记的「不过期」哨兵（ADR-045）：被动款每步都会重新刷成这个值，
// 倒计时逻辑照常减，永远减不完；渲染按「无限」处理（金环脉动而不是收圈）。
constexpr float kMarkForever = 1.0e9f;

// 贯穿（被动技能）：撞上不弹开、直接穿过并刮一次伤害；速度不够时退回普通碰撞。
struct PierceMod {    float damage = 0.0f;    // 穿过一次掉多少血
    float minSpeed = 0.0f;  // 自身速度 ≥ 它才贯穿
    float push = 0.0f;      // 穿过时给对手加的速度（沿碰撞法线）
};

// 引力井（被动技能）的生效参数：数据在 SkillDef::gravity，这里只放运行时要用的副本。
struct GravityMod {
    float range = 0.0f;         // 0 = 没有引力井（起始半径）
    float rangeMax = 0.0f;      // 长满时的半径
    float growthSeconds = 0.0f; // 多少秒长满
    float accel = 0.0f;
    float coreFactor = 0.0f;
    float damage = 0.0f;
    float damageMax = 0.0f;
    float dpsEdge = 0.0f;       // 吸力场里每秒掉血（边缘 / 中心，按距离插值）
    float dpsCenter = 0.0f;
    float tickInterval = 0.0f;
    float teleportGuard = 0.0f;
    float teleportMinDist = 0.0f;
};

struct Fighter {
    int bodyId = -1;
    int team = 0;              // 同 team 互为队友（自由混战每个球各一个 team）
    const CharacterDef* def = nullptr;
    float hp = 100.0f;
    float maxHp = 100.0f;
    float shield = 0.0f;
    int combo = 0;
    float comboTimer = 0.0f;
    bool alive = true;
    PierceMod pierce{};
    GravityMod gravity{};
    float wallBounceBoost = 0.0f;  // 反弹糖：额外的墙恢复系数 [0,1]，写进 Body
    float wallBounceLeft = 0.0f;   // 反弹糖剩余时间；到点清零
    float wallGain = 0.0f;         // 撞墙增值：墙反弹后速度放大 (1 + 本值)，被动读一次
    float speedCap = 0.0f;         // 本角色的速度上限（0 = 不限）；每步写进 Body
    // 混沌碰撞（被动，参数在 SkillDef::chaos，ADR-044）：碰撞后把自己的速度方向随机偏 ±chaosDeg。
    float chaosDeg = 0.0f;
    bool chaosWall = false;
    bool chaosBall = false;
    float coreTick = 0.0f;    // 自己作为黑洞，距离下次核心伤害还要多久
    float coreGuard = 0.0f;   // 自己作为受害者，距离下次能被核心伤害/传送还要多久

    // 环绕小球（「熔火环」这类被动，参数在 SkillDef::orbit）
    OrbitDef orbit{};
    bool orbitEnabled = false;
    float orbitAngle = 0.0f;                     // 当前角度（度），每步按 orbit.spinDeg 转
    int orbCap = 0;                              // 当前槽位数（按对局时间从 count 长到 countMax）
    bool orbSpent[kMaxOrbitSlots] = {};           // 这个槽位撞掉了、正在补
    float orbRespawn[kMaxOrbitSlots] = {};        // 还要多久补回来
    float launchTimer = 0.0f;                     // 距离下一次齐射还有多久（orbit.launchInterval）

    // 钩锁（主动，参数在 SkillDef::hook）
    HookDef hook{};
    bool hookEnabled = false;
    const SkillDef* hookSkill = nullptr;  // 打空要缩短冷却，得按它找到 SkillState
    int hookLanded = 0;                   // 本局成功撞中几次（伤害 / 眩晕按它成长）
    bool hookFlying = false;              // 钩头还在飞
    Vec2 hookPos{};                       // 钩头当前位置
    Vec2 hookVel{};                       // 钩头速度（直线，不追踪）
    float hookFlightLeft = 0.0f;          // 还能飞多久（到点算打空）
    bool hookTethered = false;            // 钩头已经咬住，正在拽
    int hookTarget = -1;                  // 被拽的是谁
    float hookTetherLeft = 0.0f;          // 还能拽多久

    // 眩晕（钩锁撞中）：速度清零、不能放技能、打断蓄力；和冰冻（减速 + 双倍伤害）不是一回事
    float stunLeft = 0.0f;

    // 贯穿光束（主动，参数在 SkillDef::beam）：出手那一下的折线，只给渲染看（ADR-046）。
    // 光照到的每一段都会铺余辉；余辉规格优先取「同类被动技能里的 trail」，
    // 没有就退回光束自己写的 trail —— 老内容包（beam + trail 写一起）照旧能用。
    const SkillDef* beamTrailSkill = nullptr;
    Vec2 beamPoints[kMaxBeamPoints]{};  // 折线顶点，第 0 个是出手时的球心
    int beamPointCount = 0;
    float beamLeft = 0.0f;              // 光柱还亮多久（纯表现，逻辑不读）
    float beamWidth = 0.0f;             // 本次光柱的宽度（渲染用）

    // 血管（主动，参数在 SkillDef::vessel）：发射 → 咬住 → 硬连 duration 秒边连边吸（ADR-042）
    VesselDef vessel{};
    bool vesselEnabled = false;
    const SkillDef* vesselSkill = nullptr;  // 打空要缩冷却，得按它找到 SkillState
    bool vesselFlying = false;              // 血管头还在飞
    Vec2 vesselPos{};                       // 血管头当前位置
    Vec2 vesselVel{};                       // 血管头速度（直线，不追踪）
    float vesselFlightLeft = 0.0f;          // 还能飞多久（到点算打空）
    bool vesselLinked = false;              // 已经连上，正在吸
    int vesselTarget = -1;                  // 连的是谁
    float vesselLeft = 0.0f;                // 还能连多久
    float vesselDamageLeft = 0.0f;          // 这根血管还没吸完的伤害
    float vesselHealLeft = 0.0f;            // 这根血管还没回完的血
    float vesselHpStart = 0.0f;             // 连上那一刻对手的 HP（算「实际吸到多少」）
    float vesselLen = 0.0f;                 // 刚性约束当前的目标长度（会收拢到贴住）

    // 血包（被动，参数在 SkillDef::pack）
    PackDef pack{};
    bool packEnabled = false;

    // 测试靶（ADR-043，内容里 testTarget: true）：真打不动、不吃环境伤害、不会死，只记账
    bool testTarget = false;
    Vec2 homePos{};             // Still 模式钉住的位置（出生点）
    float takenDamage = 0.0f;   // 真正从 HP 里扣掉的伤害
    // 按来源拆开的累计伤害：下标 = static_cast<int>(DamageSource)
    // （0 = 撞击 / 1 = 技能 / 2 = 环境）。只记真正从 HP 扣掉的部分，护盾吸收的不算。
    // 所有 Fighter 都累加（不只测试靶）；只喂日志 / 探针 / 结算明细，不参与规则判定。
    float damageBySource[3] = {};
    float absorbed = 0.0f;      // 被护盾吃掉的伤害
    int takenHits = 0;          // 挨了几次（applyDamage 调用次数，不是连击）
    float healedTotal = 0.0f;   // 一共回了多少血
    int deathSaves = 0;         // 被打空几次（真死会结束对局，测试靶改成回满继续）
    // 每步统计：回血 = 步末 HP − 步初 HP + 这一步吃到的伤害
    float stepHpStart = 0.0f;
    float stepDamage = 0.0f;

    // 地面痕迹（冰面）留下的状态
    float chill = 0.0f;             // 冰冻累积（秒）：站在对手的痕迹上才涨
    float chillDecay = 0.5f;        // 离开痕迹后每秒衰减掉当前累积值的比例
    float frozenLeft = 0.0f;        // 冰冻剩余时间；> 0 就算「冻住」
    float frozenScale = 0.05f;      // 冻住期间的速度倍率（生成那一刻从痕迹参数拷来）
    float frozenDamageScale = 2.0f; // 攻击方对它造成的伤害倍率（撞击 / 技能）

    // 超速自爆（「冰爆」这类被动，参数在 SkillDef::burst）
    BurstDef burst{};
    bool burstEnabled = false;
    float burstNext = 0.0f;  // 当前阈值（每爆一次抬升，上限 burst.thresholdMax）
    float burstCd = 0.0f;    // 内置 CD 剩余

    // 低速脱困：所有球通用，参数在地图 physics.escape
    float escapeAccum = 0.0f;  // 速度低于阈值的累计时长
    float escapeCd = 0.0f;     // 脱困冷却剩余

    // 护膜 / 护盾：shield 是吸收点数（沿用老字段），shieldLeft 是剩余时间
    float shieldLeft = 0.0f;

    // 血债（lifesteal）：造成伤害按比例回血，每 lifestealWindow 秒最多回
    // lifestealCap × maxHp（cap = 0 表示不封顶）
    float lifestealPct = 0.0f;
    float lifestealCap = 0.0f;
    float lifestealCapWindow = 3.0f;
    float lifestealWindow = 0.0f;
    float lifestealHealed = 0.0f;

    // 崩地：放大后的半径与剩余时间（只改 Body 半径，质量不动）
    float baseRadius = 0.0f;
    float growLeft = 0.0f;
    float growScale = 1.0f;

    // 腐蚀光环（被动）：参数开局读一次；毒层挂在受害者身上
    AuraDef aura{};
    bool auraEnabled = false;
    int poisonStacks = 0;   // 被这具身体叠上的毒层
    float poisonLeft = 0.0f; // 离开光环后清零倒计时
    float auraTick = 0.0f;   // 光环自己的叠层节拍

    // 状态层（原语 #1，ADR-047）：让毒层自己会烧、会增殖、离场会溢出。
    // 参数挂在「施加者」身上；增殖 / 减速计时挂在「受害者」身上：
    StatusDef status{};
    bool statusEnabled = false;
    int statusCap = 0;            // 有效层数上限（有 status 用它的 stackMax，否则 aura.stackMax）
    int poisonBy = -1;            // 受害者：毒是谁上的（光环主人），-1 = 没有主
    float poisonRegrow = 0.0f;    // 受害者：距离下一次自增殖还有多久
    float statusSlowLeft = 0.0f;  // 受害者：减速剩余（毒雾 / 地面刺 / 满层引爆共用这个通道）
    float statusSlowScale = 1.0f;

    // 疫爆参数（开局读一次；门槛判定在 Match 里做）
    DetonateDef detonateSpec{};
    bool detonateEnabled = false;

    // 铺场（原语 #3，ADR-049）：定时在脚下钉地面物
    PatchDef patch{};
    bool patchEnabled = false;
    float patchTimer = 0.0f;

    // 形态（原语 #4，ADR-050）：距离驱动的贴身形态
    StanceDef stance{};
    bool stanceEnabled = false;
    bool stanceActive = false;
    float stanceTick = 0.0f;

    // 撞墙剥落的配置来源（ADR-048）：撞墙事件里要按它生成 hazardOnWall
    const SkillDef* wallHazardSkill = nullptr;

    // 定罪标记（挂在受害者身上；ADR-045）
    float markLeft = 0.0f;        // 剩余时间；kMarkForever 表示不过期（被动款）
    float markScale = 1.0f;       // 受到的伤害倍率
    float markSlowScale = 1.0f;   // 速度倍率（每步写进 Body.speedScale）
    float markDealtScale = 1.0f;  // 打「标记者这一方」时的伤害倍率
    int markBy = -1;              // 谁定的罪（画连线 / 判队友）；-1 = 没被标记
    // 被动定罪的日志节流：FFA 里目标会随距离来回换，不节流会把每步都刷一行
    float markLogCd = 0.0f;

    // 自己作为**被动**定罪的一方：参数开局读一次，之后每步重挑最近的 targets 个对手
    MarkDef markDef{};
    bool markEnabled = false;

    // 落雷（被动 / 主动都走这里）：参数开局读一次
    StrikeDef strike{};
    bool strikeEnabled = false;
    bool strikeSelfTimed = true;  // true = 自己按 interval 循环（被动款）；false = 等主动施放
    float strikeTimer = 0.0f;     // 距离下一次亮圈还有多久（只有被动款用）
    float strikeWarnLeft = 0.0f;  // 预警圈剩余时间
    Vec2 strikePos{};

    // 回旋镖（主动）：同一时间只有一发
    bool boomerangActive = false;
    bool boomerangOut = true;   // true = 去程，false = 回程
    BoomerangDef boomerangSpec{};
    Vec2 boomerangPos{};
    Vec2 boomerangVel{};
    float boomerangLeft = 0.0f; // 去程还能飞多远（px）
    bool boomerangHitOut = false;
    bool boomerangHitBack = false;
    float boomerangBonus = 0.0f;     // 下一发伤害倍率加成（接回来的奖励）
    float boomerangShotBonus = 0.0f; // 这一发的加成（发射时从 bonus 转过来）
    const SkillDef* boomerangSkill = nullptr;
};

// 地雷：进物理世界，只做「圆 + 圆」判定。fuse < 0 表示还没点火。
struct Mine {
    int owner = -1;
    Vec2 pos{};
    float fuse = -1.0f;
    MineDef spec{};
};

// 导弹弹幕的「场」（ADR-044）：一次施放对应一个，弹幕结束后消失。
// 它只对 owner 自己是墙：第一次碰到边界就被沿径向弹开（repelOnce 之后不再弹），
// 对外人没有物理效果 —— 外面的球照常进出，只是会吃落下来的导弹。
struct MissileZone {
    int owner = -1;
    Vec2 center{};
    float radius = 0.0f;
    float left = 0.0f;      // 弹幕还要持续多久（撒完 + 最后一枚落地）
    bool once = true;       // true = 整个弹幕期间只弹一次
    bool repelled = false;  // 已经弹过（once 时从此不再弹）
    bool armed = true;      // 人已经在圈外：下次进圈才允许再弹（once = false 时才用得上）
    float repelSpeed = 700.0f; // 弹开时给的速度（沿径向，覆盖当前速度）
};

// 血包：血管吸完留在被吸者脚下的可拾取物（ADR-042）。不是物理实体，只做「圆 + 圆」判定，
// 不挡路、不反弹。只有同队的球能捡；生成它的那具身体在 ownerLock 秒内捡不了自己的包。
struct BloodPack {
    Vec2 pos{};
    float heal = 0.0f;       // 捡起来回多少血
    float left = 0.0f;       // 剩余寿命；< 0 = 永不消失（pack.life = 0）
    int team = 0;            // 只有同队能捡
    int owner = -1;          // 生成它的球序号（只用来锁它自己）
    float ownerLock = 0.0f;  // 生成者还要多久不能捡
};

// 危险物的「区域」形态（原语 #2，ADR-048）：碎石带 / 毒雾。不进物理，只判「圆 + 圆」，
// 区域内每秒 dps + 把速度乘 slowScale（只缩位移，不改 vel）。left < 0 表示不消失。
struct FieldZone {
    int owner = -1;      // 谁的球序号（伤害归属 / 画颜色）
    int team = 0;        // 同队无害
    int group = 0;       // 来自哪条 hazard 配置（maxAlive 按它分组）
    Vec2 pos{};
    float radius = 0.0f;
    float dps = 0.0f;
    float slowScale = 1.0f;
    float left = -1.0f;
};

// 危险物的「障碍」形态（原语 #2，ADR-048）：石柱。障碍本体在 Arena 里（物理挡路），
// 这里只记规则：对手撞上掉 contactDamage，撞满 hitsLeft 次碎，到寿命拆掉。
struct Pillar {
    int owner = -1;
    int obstacleId = -1;   // Arena 里的障碍 id（>= 1000）
    int group = 0;         // 来自哪条 hazard 配置（maxAlive 按它分组）
    Vec2 pos{};
    float radius = 0.0f;
    float contactDamage = 0.0f;
    int hitsLeft = 0;      // 0 = 撞不碎
    float left = -1.0f;    // 剩余寿命；< 0 = 不消失
    float hitCd = 0.0f;    // 同一颗球压着不放时的判定冷却
    // 可破坏掩体（ADR-059）：owner = -1 表示中立（不属于任何球）。
    // hp > 0 时按撞击速度掉血，撞满就碎；hp 为 0 的（石柱）走 hitsLeft 那条老路。
    float hp = 0.0f;
    float hpMax = 0.0f;
    float impactScale = 0.06f;  // 撞击伤害 = 撞击速度 × 本值
};

// 铺场（原语 #3，ADR-049）：地面刺。对手碰到 → 掉血 + 减速，这一根随即被碾掉。
struct GroundPatch {
    int owner = -1;
    int team = 0;
    Vec2 pos{};
    float radius = 0.0f;
    float damage = 0.0f;
    float slowScale = 1.0f;
    float slowSeconds = 0.0f;
};

// 装甲板齐射：板离开身体之后的飞行状态。不是物理实体，只做「圆 + 圆」判定，
// 不挡路、不反弹；命中或飞完射程就消失（ADR-039）。
struct PlateShot {
    int owner = -1;      // 谁的球序号（伤害归属）
    Vec2 pos{};
    Vec2 vel{};
    float left = 0.0f;   // 还能飞多久（秒）
    float damage = 0.0f;
    float radius = 0.0f;
};

// 光束出手那一瞬的折线快照：只读，给渲染画「闪一下的光柱」。
// 每段颜色由渲染按段序号决定（白 → 品红 → 青），所以这里不存颜色。
struct BeamTrailView {
    int pointCount = 0;
    Vec2 points[kMaxBeamPoints]{};
    float left = 0.0f;   // 还剩多久（秒）
    float life = 1.0f;   // 一开始有多久（秒），渲染用 left / life 算淡出
    float width = 0.0f;  // 光束宽度（px），渲染自己再放大一点
};

class Match {
public:
    Match(EventBus& events, World& world, Arena& arena);
    ~Match() = default;

    Match(const Match&) = delete;
    Match& operator=(const Match&) = delete;

    void setRule(std::unique_ptr<IMatchRule> rule);

    // 接力（车轮战）名单：rosters[t] = 第 t 队按入场顺序排好的球序号。
    // 必须在 setup() 之前调用；传空 = 普通对局（所有球开局就在场上）。
    // 限制：2 队、每队至少 1 个、每个球恰好出现在一队里，否则整局退回普通对局并打日志。
    // 接力里同一时间每队只有 1 个球在场上；没上场的球停在"存档位"（Body 停用），
    // 死了的球永久退场。不缩圈；每场超过 kRelaySuddenDeathAt 秒开始双方吃环境伤害。
    void setRelayPlan(const std::vector<std::vector<int>>& rosters);

    bool relayEnabled() const;
    // 该队还没被淘汰的球数（含正在场上的那个）。
    int relayRemaining(int team) const;
    // 该队现在场上的球序号；过场中（上一个死了、下一个还没上）返回刚死的那个，没有就 -1。
    int relayOnField(int team) const;
    // 该队下一个要上场的球序号；没有下一个就 -1。
    int relayNext(int team) const;
    // 这个球是不是已经被淘汰（接力里死一次就永久退场）。
    bool relayEliminated(int index) const;
    // 第几场（从 1 开始）。
    int relayRound() const;
    // 过场剩余秒数；0 = 没有在等入场。带 team 的版本只问某一队。
    float relayEntryCountdown() const;
    float relayEntryCountdown(int team) const;
    // 本场已经打了多少秒（90s 后开始 environment 伤害）。
    float relayDuelSeconds() const;
    // 当前每秒环境伤害；0 = 还没到 90s。
    float relaySuddenDps() const;

    // 全图毒物（BETTING_MODE.md §11 的反作弊顺手带出来的对局模式）：不缩圈，从 30s 起
    // 全场活着的人一起按 relay sudden death 的同一套曲线吃 Environment 伤害。
    // 必须在 setup() 之前调用；和接力互斥（接力仍旧只走它自己那套 90s）。
    void setPoisonEndgame(bool on);
    // 当前每秒环境伤害（毒物或接力的 sudden death）；0 = 没有。
    float endgameDps() const;

    // 建 N 个 Body、挂技能、重置 HP。defs 的顺序就是球序号。
    // teams 和 defs 一一对应：同一个队号互为队友，队友之间不互相伤害；传空 = 每个球自成一队（自由混战）。
    // rng 用于初始偏角抖动（防僵局）。
    void setup(const std::vector<const CharacterDef*>& defs,
               const MapDef& map,
               const ContentPack& pack,
               Rng& rng,
               const std::vector<int>& teams = {});

    void start();
    void reset();

    // 菜单背景演示（ADR-057）：真跑技能与物理，但不吃伤害、不缩圈、不结算，
    // 所以永远打不死、也不会结束。必须在 setup() 之前设。
    void setDemoMode(bool on);
    bool demoMode() const;

    // 测试靶的运动方式（--dummy-mode）；只对有 testTarget 的球生效，默认 Still。
    void setTestDummyMode(TestDummyMode mode);

    // 每个固定步调用一次。
    void update(float dt);

    // 只处理本步派发的事件。
    void onEvent(const Event& event);

    // 唯一扣血入口。countsForCombo=false 时用于缩圈等环境伤害。
    // source 决定冻住目标时要不要翻倍伤害（环境伤害不翻）。
    // sourceBodyId ≥ 0 时伤害算这个人的（吸血从这里回血），-1 表示无归属。
    void applyDamage(int victimBodyId, float amount, bool countsForCombo,
                     DamageSource source = DamageSource::Skill, int sourceBodyId = -1);

    MatchPhase phase() const;
    int hitCount() const;
    // 本局有几个球（2 ~ kMaxFighters）。
    int fighterCount() const;
    // 离 index 最近的、还活着的、不同队的对手；没有就返回 -1。
    // 技能 / 撞击 / 爆伤都靠它把「对手」从「另一个球」推广到 N 个球。
    int opponentOf(int index) const;
    const Fighter& fighter(int index) const;
    const MatchResult& result() const;
    float elapsed() const;

    StallGuard& stallGuard();
    ZoneController& zone();
    const StallGuard& stallGuard() const;
    SkillSystem& skills(int index);
    const SkillSystem& skills(int index) const;

    // 地图随机事件（威胁区域 / 传送门 / 拾取物）。只读：位置与阶段由 HazardSystem 自己推进，
    // 对外只暴露给渲染看；非 const 版本给设置页按 kind 开关用。
    HazardSystem& hazards();
    const HazardSystem& hazards() const;

    // 地面痕迹（冰面）。只读：位置与寿命由 TrailField 自己推进，对外只暴露给渲染看。
    const TrailField& trails() const;

    // 天降火球。只读：落点与倒计时由 MeteorField 自己推进，对外只暴露给渲染看。
    const MeteorField& meteors() const;

    // 装甲板齐射：正在飞的板。只读，给渲染画。
    const std::vector<PlateShot>& plateShots() const;

    // 地雷：场上还埋着的（含已点火的）。只读，给渲染画。
    const std::vector<Mine>& mines() const;

    // 导弹弹幕的圈：还在持续的（含已经弹过自己一次)。只读，给渲染画边界。
    const std::vector<MissileZone>& missileZones() const;

    // 血包：场上还没被捡走的。只读，给渲染画。
    const std::vector<BloodPack>& packs() const;

    // 危险物的区域形态（碎石带 / 毒雾）：只读，给渲染画。
    const std::vector<FieldZone>& fields() const;

    // 危险物的障碍形态（石柱）：只读，给渲染画（障碍本体由 Arena 画）。
    const std::vector<Pillar>& pillars() const;

    // 铺场（地面刺）：只读，给渲染画。
    const std::vector<GroundPatch>& groundPatches() const;

    // 血管：正在飞或在连时返回 true，填血管头位置与目标球序号（-1 = 还在飞）。
    bool vesselView(int index, Vec2& head, int& target) const;

    // 测试靶统计打一行（--dummy 用；对局自然结束时自动打，提前退出时由 Game 直接调）。
    void logTestSummary() const;

    // 落雷预警：还在预警期时填 pos / radius / ratio（0→1 表示收圈进度），否则返回 false。
    bool strikeWarning(int index, Vec2& pos, float& radius, float& ratio) const;

    // 回旋镖：正在飞时填 pos / radius，否则返回 false。
    bool boomerangView(int index, Vec2& pos, float& radius) const;

    // 贯穿光束：出手后的 `life` 秒内返回折线（球心 + 每个反射点 + 终点），否则返回 false。
    bool beamView(int index, BeamTrailView& out) const;

    // 腐蚀光环半径（没有光环返回 0），给渲染画一圈范围。
    float auraRadius(int index) const;

    // 低速脱困是否可用（HUD 上的白点：亮 = 可用，暗 = 冷却中）。
    bool escapeReady(int index) const;

private:
    // setup() 一定先于 update() 调用；这里只兜住「没给 rng」的情况，避免解空指针。
    Rng& rngRef();

    // 场地缩到装不下两个球时的结算：HP 高者胜，同 HP 平局。
    void finishByHp();

    // 把某个 fighter 随机丢到一个「站得住」的位置：在场地内、不压障碍、离 awayFrom 至少
    // minDist。找不到就原地不动（宁可没传送，也不能塞进墙里）。
    void teleportRandom(int victimIndex, Vec2 awayFrom, float minDist);

    // ---- 接力（车轮战）----
    // 把角色的技能挂到球上（setup 与接力入场共用）。attachTrails=false 只重置技能状态和
    // 被动参数，不重复注册铺痕来源 —— TrailField 按来源上限计数，重复注册会被丢掉并刷警告。
    void bindSkills(int index, const CharacterDef& def, const ContentPack& pack,
                    bool attachTrails);
    // 把一个还没上场的球放上场：重置 Fighter / Body、重新挂技能、给入场无敌。
    void relayBeginEntry(int index);
    // 死亡回调（applyDamage 里调）：记账、安排该队下一个入场。
    void relayOnDeath(int index);
    // 每步末尾：过场倒计时、入场、sudden death、判负。
    void relayUpdate(float dt);
    // 换人时清掉上一场双方技能留下的地面物与飞行物（随机事件保留）。
    void relayClearField();
    // 清掉死者施加给存活者的毒 / 定罪标记 / 减速。
    void relayClearDebuffsFrom(int deadIndex);
    // 结束整局：winnerTeam = -1 表示平局。
    void relayFinish(int winnerTeam);
    // 入场点：场地内、不压障碍、离 awayFrom 最远的候选点。
    Vec2 pickEntryPos(float radius, Vec2 awayFrom);
    // 该队场上那个球是否还活着。
    bool relayOnFieldAlive(int team) const;

    // 拾取物的效果：复用技能那套 ModifierOp。目前只有 heal / shield / add_speed /
    // bounce_boost / cooldown_reset 有「到点立刻生效」的实现，其余 op 只解析不生效
    // （和技能那边一致，日志里提示一次）。
    void applyPickup(const HazardEffect& effect);

    // 障碍被缩圈压碎：以障碍位置为圆心做一次范围伤害（地图配了 crush 才生效）。
    void applyCrushBlast(const Event& event);

    // 钩锁：甩出钩头、飞行判定、拉拽、撞中自己那一帧的眩晕 + 伤害（ADR-038）。
    void updateHooks(float dt, Body* bodies[]);

    // 眩晕：每步清零速度与外力；结束那一帧补一段向外速度，避免被「低速脱困」白送一次弹射。
    void updateStun(float dt, Body* bodies[]);

    // 装甲板齐射：到点把亮着的板沿各自朝向射出去，再推进飞行中的板（命中 / 飞完）。
    void updatePlates(float dt, Body* bodies[]);

    // 主动块（siphon / slam / beam / mine / boomerang / detonate / mark）：施放那一步统一在这里结算。
    void castActiveBlock(int index, const SkillDef& def, Vec2 dir, Body* bodies[]);

    // 崩地的体型回弹：到点把半径还原。
    void updateGrow(float dt, Body* bodies[]);

    // 地雷：点火、引信、爆炸、连锁。
    void updateMines(float dt, Body* bodies[]);

    // 导弹弹幕（ADR-044）：撒一整轮导弹 + 记下那一圈；之后推进倒计时，
    // 并在施法者第一次碰边界时把他沿径向弹出去（只对自己生效）。
    void castMissile(int index, const SkillDef& def, Body* bodies[]);
    void updateMissileZones(float dt, Body* bodies[]);

    // 混沌碰撞（ADR-044）：把 bodyId 这个球的速度旋转 ±chaosDeg。
    // wall = true 走撞墙那条开关，false 走撞球那条。
    void applyChaos(int bodyId, bool wall);

    // 血管：甩出血管头 → 咬住 → 刚性连在一起边连边吸 → 吸完掉血包（ADR-042）。
    void updateVessels(float dt, Body* bodies[]);

    // 结束一条血管（吸完 / 到点 / 一方死亡）：解开「互相透明」，按需掉血包。
    // joinTick = true 表示是「吸完」而不是被打断（打断也给包，只要真的吸到过血）。
    void endVessel(int owner, Body* bodies[]);

    // 血包：推进寿命、判拾取（同队 + 生成者自己的 2 秒锁定）。
    void updatePacks(float dt, Body* bodies[]);

    // 测试靶（ADR-043）：每步末尾定运动方式（钉住 / 绕圈 / 追人），并且不信它死了。
    void updateTestDummies(float dt, Body* bodies[]);

    // 一颗雷爆炸：范围伤害 + 击退 + 给 chainRadius 内还没点火的雷点火。
    void explodeMine(const Mine& mine, Body* bodies[]);

    // 回旋镖撞障碍判定（圆 vs 障碍，和 teleportRandom 同一套几何）。
    bool boomerangBlocked(Vec2 pos, float radius) const;

    // 回旋镖：去程 / 回程、命中、接回返还冷却、撞障碍消失。
    void updateBoomerang(int index, float dt, Body* bodies[]);

    // 腐蚀光环：范围内每秒掉血 + 叠毒层；离开光环 stackClear 秒后毒层清零。
    void updateAura(float dt, Body* bodies[]);

    // 状态层（ADR-047）：每层 DoT、自我增殖、离场溢出成毒雾。由 updateAura 每步调用。
    void updateStatus(float dt, Body* bodies[]);

    // 危险物（ADR-048）：区域形态的持续伤害 / 减速 / 寿命。
    void updateFields(float dt, Body* bodies[]);

    // 危险物（ADR-048）：石柱的寿命、撞碎、缩圈后清场。
    void updatePillars(float dt, Body* bodies[]);

    // 石柱被撞：按「贴到柱子」的球结算接触伤害与碎裂计数（撞墙事件里调）。
    void applyPillarHits(int bodyId, Vec2 contactPos);

    // 打碎一根柱子 / 一块掩体：拆障碍 + 发 ObstacleCrushed（灰尘与音效靠它）。
    void breakPillarAt(std::size_t index);

    // ---- 随机事件的一次性形态（ADR-059）----
    // 可破坏掩体：把一条 block 模板落成 Arena 里的动态障碍 + 一条中立 Pillar。
    void spawnHazardBlock(int defIndex, Vec2 pos);
    // 陨石雨：把一条 meteor 模板转成一轮无主火球（owner = -1：砸谁算谁）。
    void castHazardMeteor(int defIndex);
    // 位置互换：所有活着的球位置轮转一圈（只换位置，不动速度）。
    void swapFighterPositions();
    // 范围内所有可破坏掩体掉血（炮击 / 陨石 / 技能命中都走这里）。
    void damageBlocksAt(Vec2 at, float radius, float damage);

    // 铺场（ADR-049）：定时钉刺 + 对手踩踏判定。
    void updatePatches(float dt, Body* bodies[]);

    // 形态（ADR-050）：距离驱动的贴身形态与每 tick 的伤害。
    void updateStance(float dt, Body* bodies[]);

    // 生成一组 hazard（施放 / 撞墙共用）：solid 进 Arena，其余进 fields。
    void spawnHazards(int index, const std::vector<HazardSpec>& specs, Vec2 at);

    // 落雷：计时 → 预警圈（可选跟人）→ 落地伤害。
    void updateStrike(int index, float dt, Body* bodies[]);

    // 定罪标记（ADR-045）：被动款每步重挑最近的 targets 个对手、死了自动补位；
    // 限时款倒计时；最后把 markSlowScale 写进 Body.speedScale。
    void updateMarks(float dt, Body* bodies[]);

    // 一步之内的延迟伤害：先记「谁打谁多少」，步末统一走 applyDamage()。
    // 为什么：update() 是「按球序号逐球」结算的，同一步里两个球的效果本该同时发生；
    // 立刻结算会让 1 号位先扣血、先回血，镜像局（同一角色对同一角色）的胜负被序号决定。
    // 延迟到步末之后，双方伤害都基于步初状态，同时死就是平局（HpRule 已经这么判）。
    struct PendingHit {
        int victimBodyId = -1;
        float amount = 0.0f;
        bool countsForCombo = true;
        DamageSource source = DamageSource::Skill;
        int sourceBodyId = -1;
    };
    void deferDamage(int victimBodyId, float amount, bool countsForCombo,
                     DamageSource source = DamageSource::Skill, int sourceBodyId = -1);
    // 结算这一步攒下的全部伤害；在 update() 末尾、判胜负之前调用。
    void flushDeferred();

    // 吸血回血也先记账、步末统一加。否则同一步里「谁先挨打」决定吸血管不管用：
    // 先被打的那边还在满血，回血被上限吃掉，另一边就白赚一次治疗（镜像局又变成序号决定）。
    struct PendingHeal {
        int fighterIndex = -1;
        float amount = 0.0f;
    };
    void flushHeals();

    EventBus& events_;
    World& world_;
    Arena& arena_;

    std::unique_ptr<IMatchRule> rule_;
    // 接力（车轮战）状态：enabled=false 时整块都不参与结算，普通对局零影响。
    struct RelayState {
        bool enabled = false;
        int teamCount = 0;
        std::vector<std::vector<int>> rosters;  // 队 -> 球序号（入场顺序）
        std::vector<int> next;                 // 队 -> rosters 里的下一个下标
        std::vector<int> onField;              // 队 -> 场上球序号，-1 = 无人
        std::vector<int> remaining;            // 队 -> 未淘汰人数（含场上）
        std::vector<float> entryLeft;          // 队 -> 距下一个入场还有多久
        int round = 0;                         // 第几场（从 1 开始）
        float duelElapsed = 0.0f;              // 本场计时（到多少秒开始环境伤害）
        float suddenDps = 0.0f;                // 当前每秒环境伤害（0 = 还没开始）
        bool duelLive = false;                 // 场上双方是否都活着（用来数「场」）
    };
    RelayState relay_;
    bool eliminated_[kMaxFighters] = {};   // 接力：这个球已经被淘汰
    float entryGuard_[kMaxFighters] = {};  // 入场无敌剩余秒数
    const ContentPack* pack_ = nullptr;    // 入场要重新挂技能，得记住内容包
    // 定长表：上限见 kMaxFighters，实际数量是 count_。用定长而不是 vector 是为了
    // 不引入「SkillSystem 能不能 move」这种与玩法无关的约束。
    Fighter fighters_[kMaxFighters];
    SkillSystem skills_[kMaxFighters];
    int count_ = 2;
    StallGuard stall_;
    ZoneController zone_;
    HazardSystem hazards_;
    TrailField trails_;
    MeteorField meteors_;
    std::vector<PlateShot> plateShots_;
    std::vector<Mine> mines_;
    std::vector<MissileZone> missileZones_;
    std::vector<BloodPack> packs_;
    std::vector<FieldZone> fields_;
    std::vector<Pillar> pillars_;
    std::vector<GroundPatch> patches_;
    // 本步攒下的伤害（见 PendingHit）。每步清空，容量按球数预留不用管。
    std::vector<PendingHit> pendingHits_;
    // 本步攒下的吸血回血（见 PendingHeal），在伤害全部结算之后再加。
    std::vector<PendingHeal> pendingHeals_;
    // true = 正在批量结算本步伤害：吸血回血先记账。false（外部直接调 applyDamage，比如
    // 撞击事件或探针）就直接加，保持「伤害落地即回血」的老语义。
    bool batchingHits_ = false;
    // 每个 hazard 模板只提示一次「这个 op 还没实现」，避免日志被刷屏
    std::vector<char> pickupOpWarned_;
    Rng* rng_ = nullptr;

    MatchPhase phase_ = MatchPhase::Idle;
    MatchResult result_{};
    TestDummyMode dummyMode_ = TestDummyMode::Still;
    float elapsed_ = 0.0f;
    int hitCount_ = 0;
    // 菜单背景演示：不吃伤害、不缩圈（ADR-057）
    bool demoMode_ = false;
    // 全图毒物：不缩圈，30s 起全场吃环境伤害；dps 每档变化时记一次
    bool poisonEndgame_ = false;
    float poisonDps_ = 0.0f;
    void poisonUpdate(float dt);
    const MapDef* map_ = nullptr;
};

} // namespace orbduel
