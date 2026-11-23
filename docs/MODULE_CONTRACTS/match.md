# 契约：match

**Owner**：C　**依赖**：`core`、`physics`、`content`　**被依赖**：`game`、`render`

## 职责

- 把 `CharacterDef` 翻译成 `Body` + `Fighter`（HP、护盾、技能状态）
- 伤害结算、连击倍率、胜负判定
- 技能冷却与修饰器生效
- 缩圈调度（`Zone`）与防僵局（`StallGuard`）
- 地图随机事件（`Hazard`）：什么时候在哪生成炮击区 / 泥沼 / 传送门 / 拾取物 / 弹射板 / 地刺，
  以及「整局只生成几个」的名额（`HazardSettings`）
- 缩圈压碎障碍的爆伤（地图配了 `crush` 才生效）

## 不负责

- 不做碰撞检测（`physics` 发事件）
- 不画任何东西（只写状态，`render` 去读）
- 不解析 JSON（用 `content` 给的 `ContentPack`）

## 公开接口

| 文件 | 内容 |
|---|---|
| `match/Match.hpp` | `Match(EventBus&, World&, Arena&)`、`setup(defs, map, pack, rng, teams = {})`（`defs` 是 `std::vector<const CharacterDef*>`，顺序即球序号，2~`kMaxFighters` 个；`teams` 与之等长，同号即队友，空 = 每个球自成一队）、`start()`、`reset()`、`setDemoMode(on)` / `demoMode()`（菜单背景演示，ADR-057）、`update(dt)`、`onEvent(e)`、`applyDamage(id, amount, countsForCombo, source = Skill, sourceBodyId = -1)`、`fighter(i)`、`fighterCount()`、`opponentOf(i)`（最近的不同队活球）、`skills(i)`、`hazards()`、`trails()`、`meteors()`、`plateShots()`、`mines()`、`missileZones()`、`strikeWarning(i, pos, radius, ratio)`、`boomerangView(i, pos, radius)`、`beamView(i, BeamTrailView&)`、`auraRadius(i)`、`escapeReady(i)`、`vesselView(i, head, target)`、`packs()`、`fields()`（危险物的区域形态）、`pillars()`（石柱规则）、`groundPatches()`（地面刺）、`phase()`、`Fighter{ team, damageBySource[3], ... , pierce, gravity, coreTick, coreGuard, chill, frozenLeft, frozenScale, frozenDamageScale, burst, burstEnabled, burstNext, burstCd, escapeAccum, escapeCd, wallGain, speedCap, chaosDeg, chaosWall, chaosBall, orbit, orbitEnabled, orbitAngle, orbCap, orbSpent[], orbRespawn[], launchTimer, hook, hookEnabled, hookSkill, hookLanded, hookFlying, hookPos, hookVel, hookFlightLeft, hookTethered, hookTarget, hookTetherLeft, vessel, vesselEnabled, vesselSkill, vesselFlying, vesselPos, vesselVel, vesselFlightLeft, vesselLinked, vesselTarget, vesselLeft, vesselDamageLeft, vesselHealLeft, vesselHpStart, vesselLen, pack, packEnabled, status, statusCap, poisonBy, poisonRegrow, statusSlowLeft, statusSlowScale, patch, patchEnabled, patchTimer, stance, stanceEnabled, stanceActive, stanceTick, wallHazardSkill, stunLeft }`、`FieldZone{ owner, team, group, pos, radius, dps, slowScale, left }`、`Pillar{ owner, obstacleId, group, pos, radius, contactDamage, hitsLeft, left, hitCd, hp, hpMax, impactScale }`、`GroundPatch{ owner, team, pos, radius, damage, slowScale, slowSeconds }`、`BloodPack{ pos, heal, left, team, owner, ownerLock }`、`MissileZone{ owner, center, radius, left, once, repelled, armed, repelSpeed }`、`PlateShot{ owner, pos, vel, left, damage, radius }`、`PierceMod{ damage, minSpeed, push }`、`GravityMod{ range, accel, coreFactor, ... }`、`DamageSource{ Impact, Skill, Environment }`、`kMaxOrbitSlots` |
| `match/Limits.hpp` | `kMaxFighters = 8`：一局最多几个球。`Fighter`/`SkillSystem`/`TrailField::sources_`/`HazardInstance::inside`/`portalGuard_` 这些定长表都按它开 |
| `match/Match.hpp`（接力 / 车轮战） | `setRelayPlan(rosters)`（`setup()` 之前调用；`rosters[t]` = 第 t 队按入场顺序的球序号，空 = 普通对局；失败会打日志并退回普通对局）、`relayEnabled()`、`relayRemaining(team)`、`relayOnField(team)`、`relayNext(team)`、`relayEliminated(i)`、`relayRound()`、`relayEntryCountdown()` / `relayEntryCountdown(team)`、`relayDuelSeconds()`、`relaySuddenDps()`、`setPoisonEndgame(on)` / `endgameDps()`（全图毒物，`setup()` 之前调用） |
| `match/MatchRule.hpp` | `IMatchRule`、`HpRule`、`MatchResult{ finished, winnerId, reason }`、`FightStatus{ id, hp, maxHp, alive, team }`；`evaluate(const std::vector<FightStatus>&, elapsed)`（按**队**判终局：只剩一个队活着就结束） |
| `match/StallGuard.hpp` | `StallParams`、`StallGuard::onHit/update/lullSeconds/attraction()` |
| `match/Zone.hpp` | `ZoneController(Arena&, ShrinkDef)`、`update(dt, lull)`、`tier()` |
| `match/Skill.hpp` | `SkillSystem::update(dt, hpRatio, body, enemy, rng, events)`、`onEvent(event, body, events)`（`Hit` 事件 → `on_hit` / `on_hit_by`）、`interruptCharge()`、`consumeRam()`、`pullField(PullField&)`、`invulnerable()`、`suppressesPassive()`、`omnipullActive()`、`consumeBlast()`、`consumeTrailCast()`、`consumeMeteorCast()`、`consumeHookCast()`、`consumeCast(def, dir)`（siphon/slam/beam/mine/boomerang/detonate/mark/missile/strike）、`consumeShieldCast(mod)`、`scaleCooldown(def, factor)`、`interruptWinding()`（眩晕专用：连前摇一起掐掉）、`setDetonateReady(bool)`（疫爆门槛）、`PullField{ radius, accel, dpsEdge, dpsCenter }`、`SkillState`（含 `winding` / `windupLeft`） |
| `match/Hazard.hpp` | `HazardSystem::configure(defs)`、`setSettings(HazardSettings)`、`reset(seed)`、`update(dt, elapsed, arena, targets, count)`、`setKindEnabled(kind, bool)`、`kindEnabled(kind)`（用户设置）、`kindLive(kind)`（本局实际生效）、`randomOffCount()`、`spawnsLeft()`、`defs()`、`instances()`、`effects()`；`HazardInstance{ defIndex, phase, pos, partner, hasPartner, timer, age, angle, fired, inside[kMaxFighters], inward }`、`HazardEffect{ kind, defIndex, target, amount, to, vel, replaceVel }`、`HazardTarget{ pos, radius, alive }`、`HazardPhase` |
| `match/Trail.hpp` | `TrailField::clear()`、`reset()`、`attachSource(owner, const SkillDef*)`、`update(dt, elapsed, bodies, count)`、`castPatch(owner, pos, elapsed, const SkillDef*)`、`covering(owner, pos, bodyRadius, selfClaim)`、`patches()`；`TrailPatch{ pos, radius, life, left, age, owner, source, permanent, spec }` |
| `match/Meteor.hpp` | `MeteorField::clear()`、`cast(owner, const MeteorDef&, const Rect& field, Rng&)`、`update(dt)`、`rocks()`、`landed()`；`MeteorRock{ pos, radius, damage, selfHeal, fall, left, owner }` |

## 不变量

1. `Fighter` 是 `match` 的私有概念；`physics::Body` 里**没有** HP。
2. 伤害公式唯一入口：`Match::applyDamage()`。任何绕开它的扣血都是 bug。
3. 每次命中把连击窗口重置为 3 s，窗口内再命中 combo+1；3 s 无命中清零。**环境伤害（缩圈）不计连击**。
4. 技能修饰器只改 `Body` 的公开字段（速度、半径、质量）或 `Fighter` 的护盾值。
5. `Zone` 只能通过 `Arena::setShrinkTarget()` 改场地，不许直接写 `bounds`。
6. `StallGuard` 的吸引只能在 `lullSeconds > params.lullStart` 时施加，命中即清零。
7. 对局结束（`phase == Finished`）后 `update()` 不再结算伤害。
8. 蓄力（`SkillState.charging`）只在开始时清零一次速度；之后 `StallGuard` 的吸力仍能推动它。
9. 蓄力被任何撞击打断即作废并进 CD（不看这一下是否掉血）；冲刺重击一次只结算一次，且必须走 `applyDamage()`。
10. 被动贯穿（`pierce`）在 `setup()` 读一次，存进 `Fighter.pierce`；`update()` 每步按 `自身速度 ≥ minSpeed` 决定要不要给 `Body.phasePush` 赋值，`physics` 只消费这个开关。
11. 贯穿伤害同样只走 `applyDamage()`；一次穿过只结算一次（物理层保证该配对只发一次 `Hit`），与冲刺重击各算各的。
12. 场地缩到装不下**最大的两个球**（`bounds` 的宽或高 `< 最大半径 + 次大半径`）时立即结算：`reason = "zone_zero"`，HP 最高者胜，并列最高就平局（`winnerId = -1`）。
13. 引力井（`gravity`）在 `setup()` 读一次，存进 `Fighter.gravity`。`update()` 每步给范围内的对手 `body.force` 加一个**向心加速度**
    （`accel × 当前质量 / stats.mass`，方向 = 自己 − 对方），保留对方的切向速度，所以轨迹是螺旋而不是直线吸尘器；超出当前半径不加力。
14. 半径与核心伤害都按 `elapsed / growthSeconds` 线性成长（**对局时间，不是施放次数**），同一个 `growthSeconds` 共用。
15. 站在吸力场里（被动场或大招场）按秒掉血：`dps = dpsEdge + (dpsCenter − dpsEdge) × (1 − 距离/半径)`，每步 `applyDamage(dps × dt)`。
16. 对手中心进到 `coreFactor × 自己半径` 以内即判「中心伤害」：伤害 = `damage` 线性长到 `damageMax`，
    走 `applyDamage()`，然后**随机传送**对手（场地内、不压障碍、离自己 ≥ `teleportMinDist`；64 次采样都不行就原地不动）。
    同一个人两次中心伤害至少隔 `tickInterval`，并且传送后有 `teleportGuard` 保护期。
17. 万向天引进行中：被动失效（`suppressesPassive()`）、自己免伤害（`invulnerable()`，连缩圈伤害也不吃）、
    **整对不吃撞击伤害**（`omnipullActive()`）；吸力参数由 `pullField()` 提供，`Match` 负责施加。
    爆炸伤害与冷却都只在**吸完那一步**结算一次，冷却固定 = `trigger.cooldown`，从爆炸那一刻开始算。
18. 撞击伤害按**挨撞的一方**算：`系数 = max(地图 damageScale, 该角色 hitbox.contact)`；0 表示这个人撞了不疼、也不反伤。
19. 质量成长：`stats.massMax > stats.mass` 时每步把 `body.mass` 从 `mass` 线性改到 `massMax`（`massRamp` 秒），并同步 `invMass`。
20. 传送、爆炸都必须走 `applyDamage()`；传送只改 `Body.pos`（并清 `force`），不改速度。
21. 角色 `skills[]` 引用了不存在的技能时，**内容加载就失败**（`content` 报 error、游戏退出码 3）；`setup()` 里的 warn 只是防御。
22. 地图随机事件（`Hazard`）的位置**不在数据里**：`HazardSystem` 用自己的 `Rng` 抽样，种子在 `setup()` / `reset()`
    时从 `rngRef().state()` 派生（所以 `--seed` 也决定位置），重排时清空实例。**不许用 `Match::rngRef()` 那条流抽样**
    ——那会改掉物理/技能的随机序列，`--headless --seed N` 的回归数字全部作废（ADR-023）。
23. `HazardSystem` 只输出 `HazardEffect`，不直接扣血、不直接改 `Body`：伤害照旧走 `applyDamage(amount, countsForCombo=false)`，
    传送只改 `Body.pos` 并清 `force`（不改速度），拾取走 `ModifierOp`，速度类效果走
    `HazardEffect.vel` + `replaceVel`（`true` = 覆盖当前速度，`false` = 叠加增量）。
24. 生成点必须完整落在当前 `Arena::bounds()` 内、不压障碍、离活着的球 ≥ `minPlayerDist + 半径和`；
    抽不到就跳过这一拍，**不许**为了「一定要出」而塞进场外或墙角。
25. 所有事件先 `Warning` 再 `Active`：预警期间不掉血、不传送、不能拾取。
26. `portal` 只在「从门外刚走进来」那一下触发（`HazardInstance::inside[2]` 记上一帧在不在里面），
    `portalGuard` 是第二道保险；出口被缩圈压到场地外时夹回场地内，不许把球塞进墙里。
27. `zone_slow`（泥沼）每步把速度乘 `1 − (1 − factor) × dt`，**速度低于 80 px/s 就不再减**：
    没有摩擦的物理里，纯指数衰减会把球永久粘在泥里。
28. 拾取物复用的 op 里只有 `heal` / `shield` / `add_speed` / `bounce_boost` / `cooldown_reset` 生效，
    其余 5 个只解析并 warning 一次（和技能那边同一个缺口）。
    `bounce_boost` 写进 `Fighter.wallBounceBoost / wallBounceLeft`，`Match` 每步把剩余加成写进
    `Body.wallBounceBoost`，到点清零（物理只读 `Body` 那个字段）。
29. 血管（`vessel`，ADR-042）在 `setup()` 读一次参数；`SkillSystem` 只在 `castRange` 内有活球时
    才把它当主动技能放出去（否则不进冷却）。施放那一帧决定血管头的位置、方向和飞行时长。
30. 血管命中后两球**硬连** `duration` 秒：立刻 `World::ignorePair(a, b, true)`（彼此不碰撞、不发 `Hit`），
    每步解一次距离约束 —— 目标长度按 900 px/s 从「连上时的距离」收拢到「两球半径和」，此后保持；
    修正量按 `invMass` 倒数分配，相对速度的分离分量归零。连满 / 一方阵亡时解除 ignore。
    位置修正之后**必须**再按 `Arena::bounds()` 夹一次（否则贴墙时会被推进墙里）；
    这里不用 `Arena::resolveOverlaps()`，因为它会顺手反射速度（那是物理层下一步的活）。
31. 血管伤害按步 `deferDamage(..., sourceBodyId = 自己)`，回血当场加（`hp` 钳在 `maxHp`）。
    目标开无敌时伤害被吞、回血照给 —— 和 ADR-040 的虹吸同一套口径。
32. 血包（`pack`）只在「血管结束」时生成，点数 = `实际吸到 × ratio`；「实际吸到」= 连上那一刻的 HP
    减结束时的 HP，再钳到 `vessel.damage`（被护盾 / 无敌吃掉的不算吸血）。生成位置 = 被吸者当时的位置。
    场上超过 `maxAlive` 时拆最老的（和地雷同一套）；`life > 0` 才计时消失，`0` = 永久。
33. 血包只有**同队**（`fighter.team == pack.team`）能捡；生成它的球在自己的 `selfLock` 内不能捡自己的包，
    队友不受限。拾取直接加 `hp`（不走 `applyDamage`，因为那是扣血入口），钳在 `maxHp`。
29. 压碎爆伤（`MapDef::crush`）：`Match::onEvent()` 接 `ObstacleCrushed`，以事件位置为圆心、
    `radius` 内按 `1 − 距离/radius` 线性衰减，走 `applyDamage(..., countsForCombo = false)`。
    `crush.enabled == false` 时整段跳过；障碍位置必须由 `Arena::update()` 的副本带出来
    （障碍那时已经被 erase，只有 id 是没用的）。
30. `zone_damage`（炮击）是**一次性**：落地那一帧结算 `value` 伤害 + 沿「远离落点」方向的
    `push` 击退，用 `HazardInstance.fired` 保证只算一次（8x 倍速下一帧会跨好几步，不能靠
    「Active 首帧」判断）；`activeTime` 剩余时间只用于画面。
31. `launcher`（弹射板）**覆盖**速度为 `angle` 方向 × `speed`，不叠加；`angle` 未配置时在
    `spawn()` 里算一次「指向场地中心」存进实例，`update()` 不重算（否则方向每帧抖）。
    同一个球必须「离开板子再进来」才触发第二次（复用 `HazardInstance::inside[2]`）。
32. `HazardSystem::configure()` 收到的 `defs` 已经是**继承后的结果**：地图没写 `hazards` 时由
    `ContentLoader` 填入 `content/hazards/default.json`（ADR-027）。`HazardSystem` 自己不知道
    「默认表」的存在，也不读文件。
33. `TrailField` **不改 `Body`**：它只回答「这块位置在谁的痕迹里」。速度修正、冰冻累积、磨血都由
    `Match::update()` 读 `covering()` 的结果自己施加（和 hazards 的泥沼同一个分工）。
34. 痕迹的判定一律是圆（`圆心距离 ≤ 痕迹半径 + 身体半径`），多块重叠时加速取 `selfScale` 最大的一块、
    减速取 `foeScale` 最小的一块；每块痕迹的参数整份拷贝自铺它的技能，所以两个技能的痕迹可以共存。
35. 生命期按 `elapsed / growthSeconds` 从 `life` 长到 `lifeMax`；`life = 0` 表示**永久**（`TrailPatch.permanent`，
    不再递减）；数量上限**按来源技能**算（`TrailPatch.source`），被动和主动的块互不挤占，同来源超了才拆最老的。
36. 冰冻累积只在「站在**对手**的痕迹上」时增长，离开后按 `chillDecay` 每秒衰减当前值的比例；
    到达 `chillSeconds` 时先把 `burstDamage` 结算完**再**上冰冻状态（否则同一帧会被翻倍两次）。
37. 减速有**下限** `foeSpeedFloor`（默认 260，`max(这个值, 引擎地板 80)`）：只压掉一部分速度，
    不允许把对手拖到停住（否则被控住的一方再也跑不掉，观战很难看）。
38. `frozenDamageScale` 只作用于 `DamageSource::Impact` 与 `DamageSource::Skill`；`Environment`
    （缩圈 / 随机事件 / 压碎）**不翻倍** —— 否则冰面 + 炮击会变成一套无解的连招。
39. `DamageSource` 的默认值是 `Skill`：新增扣血点时若拿不准，默认按「技能伤害」处理更安全，
    环境伤害必须显式标注。
40. 冰爆（`SkillDef::burst`）在 `Match::update()` 末尾判定：`自身速度 > burstNext` 且内置 CD 已走完
    就炸一次 —— 速度回到 `resetSpeed`、自扣 `selfDamage`（走 `Environment`，不吃翻倍）、对半径内的
    对手造成 `damage` 并沿远离自己的方向推开 `push`。炸完 `burstNext += thresholdStep`（封顶
    `thresholdMax`）、`burstCd = cooldown`。所以它是**被动**，不占用「最多 1 个主动技能」的名额。
41. 低速脱困（`map.physics.escape`）对所有球通用：速度连续低于 `escapeSpeed` 满 `escapeSeconds` 就
    把速度设成 `escapeBoost`（沿当前方向；几乎停住时朝远离对手的方向），然后冷却 `escapeCooldown`。
42. `HazardSystem::setSettings()` **必须在 `setup()` 之前**调用：`setup()` → `configure()` → `reset()`
    时按设置排名额（`resetBudget()`）。设置不是内容数据，`configure()` 不覆盖它。
    `maxPerMatch = 0` 且 `intervalSec = 0` = 不限、按各模板 `firstAt` / `interval` 刷（老行为）；
    名额 `> 0` 时整局只有这么多名额：第一次在「启用模板里最早的 `firstAt`」，之后从开着的 kind 里
    均匀抽一条、用它的 `interval` 定下一拍，抽不到合法位置**不占名额**（1 秒后重试）。
    `intervalSec > 0` 时改走固定拍距：下一拍 = `elapsed + intervalSec`，模板自己的 `interval` 不参与
    （`firstAt` 仍决定第一次）；名额为 0 时只受间隔限制，整局一直刷。抽签只吃 `HazardSystem` 自己的 `Rng`。
43. `spike`（地刺）是唯一**不落在场地内部**的事件：位置沿四条边之一、贴墙（圆心距墙正好一个 `radius`，
    这样判定圆和墙相切），`HazardInstance.inward` 记刺尖朝向（生成时算一次，`update()` 不重算）。
    扎到一次发一个 `HazardEffect` 并把整排刺回收（一次性）；伤害走
    `applyDamage(..., countsForCombo = false, DamageSource::Environment)`，所以是**固定值**，
    不吃 `physics.damageScale`、不被冰冻翻倍。
    `escapeReady(i)` 是 HUD 用的只读查询，不改变状态。
44. `MeteorField` 和 `TrailField` 同一个分工：**不改 `Body`、不改 HP**。落点在 `cast()` 那一刻用
    `Match::rngRef()` 一次性抽定（允许压在障碍上 —— 火球是从天上掉的），之后位置永不变；
    `update()` 只递减倒计时，并把本步落地的那几颗挪进 `landed()`（每步清空）。
    伤害与回血都由 `Match::update()` 结算：砸中对手走 `applyDamage(..., true, Skill)`，
    砸中自己**只加 HP**（`min(maxHp, hp + selfHeal)`），不加任何伤害、不封顶。
45. 火球与小球的一次性命中都会发 `EventType::SkillImpact`（`a` = 施法者，`pos` = 命中点，
    `value` = 半径），只给表现层用；`Fx` 用橙色小爆散处理，不能用 `SkillExpire`（那是紫色大招环）。
46. 环绕小球（`SkillDef::orbit`）在 `setup()` 读一次存进 `Fighter`；小球**不进物理**，位置 = 自己身体中心 +
    极坐标（`orbitAngle + 360° × slot / orbCap`），所以不挡路、不产生撞击伤害。
    `orbCap` 按 `elapsed / growthSeconds` 从 `count` 线性长到 `countMax`（最多 `kMaxOrbitSlots = 8`）。
47. 小球撞到对手：`applyDamage(damage, true, Skill)` + 沿「从小球指向对手」的法线加 `push` 速度，
    然后**只消耗那一个槽位**（`orbSpent[slot] = true`，`orbRespawn[slot] = respawn`），到点自动点亮。
    `orbit.contactCooldown > 0` 时改走「不消耗、只进冷却」：`orbSpent` 保持 false、
    `orbRespawn[slot] = contactCooldown`，冷却期间这块板不结算接触伤害（板仍然画在绕身位置）。
    槽位是固定的：球不会重新排布，数量变化只体现在 `orbCap` 上。
48. 火球、小球都是「被动/主动技能的输出」，因此伤害默认算 `DamageSource::Skill`（冻住时照样翻倍）；
    自愈不是伤害，不经过 `applyDamage()`。
49. `applyDamage()` 是唯一的扣血点，因此它发唯一一次 `EventType::Damage`：`a` = 受害者 body id，
    `b` = 攻击者 body id（`-1` = 无主），`value` = 真正从 HP 里减掉的值（护盾吃掉的不算），
    `value2` = 本次结算后的剩余 HP，`tag` = 伤害来源（`DamageSource` 的整数值：0 撞击 / 1 技能 / 2 环境）。
    它在下一次 `dispatch()` 才被订阅者看到（事件总线不递归），所以订阅者读到的可能是本步更晚的 HP，
    需要「准确地」的数值时读事件本身，不要读 `fighter(i).hp`。
50. 多球 / 团队：`setup()` 拿到 N 个 `CharacterDef*`，`count_ = clamp(N, 2, kMaxFighters)`，
    球序号就是传入顺序。每个 `Fighter` 带一个 `team`：`teams` 传空时 `team = i`（自由混战，各打各的）；
    传了就和 `defs` 一一对应，同号互为队友。队友之间**不互相伤害**：撞击 / 技能 / AoE / 缩圈这些
    扣血入口都先判 `team` 相等就返回，`opponentOf()` 也只找不同队的目标。
    `HpRule` 按队判终局（`FightStatus.team`），所以 2v2 里两个队友都活着也会正常结束。
    已知限制：冰面痕迹仍按「谁铺的」区分，队友的冰面照样会滑（`Trail.cpp` 里标了 shortcut）。
51. 「对手」一律通过 `opponentOf(i)` 取：**最近的、活着的、不同队的**那个球。技能（`SkillSystem`）、
    引力井、吸力场、环绕小球、爆伤、脱困方向都只针对它；只有真正的 AoE（大招爆炸、冰爆、火球落点）
    才遍历所有对手。2 球时 `opponentOf()` 恒等于老的 `1 - i`，所以 1v1 行为不变。
52. 出生点（2026-11-16 起地图里没有 `spawns`，全部运行时随机生成）：
    N = 2 时在可落点区域（场地内缩 `墙厚 + 最大球半径 + kSpawnWallMargin`）里拒绝采样撒两个点，
    要求两点中心距 ≥ `场地短边 × MapDef.spawnMinDistanceRatio` 且都不压障碍（净空
    `kSpawnObstacleClearance = 30 px`）；最多 `kSpawnPickRetries = 20` 次，失败退回 8×8 网格扫描，
    再失败用可用区域的对角两端并 `warn`。朝向一律指向场地中心，再随机偏 ±`kSpawnDirJitterDeg = 30°`
    （覆盖老的 ±4° 防僵局抖动）。抽样用**独立 `Rng`**（种子取自本局随机源），所以 `--seed` 决定出生
    位置，抽样不消耗物理/技能那条流（与 hazards 同口径，ADR-023）。N > 2 时沿场地内圈按 N 等分、
    起始角随机（纯随机在小场地摆不下 8 个）。
53. `setup()` 是唯一写出生点的地方：它先按上面的规则算出 `spawnPos[0..N-1]`，再逐个建 `Body`；
    外部（`Game`）不要自己摆 `body.pos`，否则重开一局时位置会跟 seed 对不上。
54. 撞墙增值（`wall_gain`）是**常驻被动**：`setup()` 读一次存进 `Fighter.wallGain`（钳到 `[0, 0.5]`），
    `update()` 每步把 `fighter.alive ? wallGain : 0` 写进 `Body.wallGain`，物理在墙反弹后按它放大速度。
    它和 `bounce_boost` 是两条路：后者加的是「墙的恢复系数」（钳到 1.0，只能少损失），
    前者乘在反射之后（可以真的变快）。
55. 钩锁（`SkillDef::hook`，ADR-038）：`SkillSystem::cast()` 只把定义挂到 `hookCastPending_`，
    真正的飞行 / 拉拽 / 结算在 `Match::updateHooks()`。钩头从自己身上朝「对手当前位置 + 速度 × 0.12」
    直线飞，**不追踪**；命中判定圆 = `hook.radius + 对手身体半径`。到点没碰到（飞行时间
    `range / speed`）算打空：`SkillSystem::scaleCooldown(hookSkill, 0.5)`，下次来得早一点。
56. 拽人 = 每步给对手 `Body.force` 加一个**恒定**加速度 `pullAccel`（**不按质量缩放**，重球也拽得动）；
    一次钩锁最长 `pullSeconds`，对手中心距超过 `pullMaxDist` 或对手死亡都直接断链。
    **一次钩锁只结算一次**：撞上即松链，不会反复结算。
57. 撞上那一帧：伤害 = `damage + damageStep × 本局撞中次数`（封顶 `damageMax`），
    眩晕 = `stunSeconds + stunStep × 次数`（封顶 `stunMax`）；伤害走
    `applyDamage(..., countsForCombo = true, DamageSource::Skill)`，所以**冻住的目标照样翻倍**；
    目标被这一下打死就不上眩晕。成长只按本局撞中次数，重开一局归零。
58. 眩晕（`Fighter.stunLeft`）是**独立状态**，和冰冻不是一回事：
    - 每步把 `Body.vel` / `Body.force` 清零（在 `update()` 最后一步做，前面所有加力逻辑都先算完），
      被别的球撞到仍会被挤开；
    - 眩晕期间**不调用** `skills_[i].update()`：不能放技能，也不推进蓄力 / 冷却；
    - 调 `interruptCharge()`（放够 `interruptImmuneCasts` 的蓄力照样免打断，和撞击同一条规则）；
    - **不翻倍伤害**；和冰冻可以同时存在；
    - 结束那一帧补一个 320 px/s 的向外速度（远离最近的对手），防止停在 0 速后被
      「低速脱困」白送一次弹射。
59. 钩头与链子**不进物理**：不挡路、不产生撞击伤害、不改 `Body.pos`；只有「撞上自己」那一帧改 HP。
60. `Match::update()` 在 `World::step()` **之前**跑（`Game` 的步进顺序就是这样），所以钩锁的拉力和
    眩晕的清零都是「下一步生效」；`updateHooks()` 里读到的位置是这一步物理积分前的位置。
61. 装甲板齐射（`orbit.launchInterval > 0`，ADR-039）：`Match::updatePlates()` 在 orbit 块之后、
    钩锁之前跑。到点把 `!orbSpent` 的槽位按各自角度（`orbitAngle + 360 × slot / orbCap`）生成
    `PlateShot`（起点 = 身体中心 + `orbit.radius`），槽位置为 `orbSpent = true`、`orbRespawn = respawn`。
    到点但一块板都不在（都被打掉 / 正在补）就空射，计时照常重置。
62. `PlateShot` **只在 `Match` 里推进**：`pos += vel × dt`、`left -= dt`；命中判定 = 圆 + 圆
    （`launchRadius + 身体半径`），命中走 `applyDamage(..., true, DamageSource::Skill)` 并发
    `EventType::SkillImpact`，然后该板移除；飞完射程也移除。板不进物理：不挡路、不反弹、不判遮挡。
63. 齐射**不检查对手位置**（固定节拍，空射也是节奏）；`launchInterval = 0` 时完全不发射，
    这时 `orbit` 就是纯环绕（和 ADR-034 的老行为逐位一致）。
64. 主动块（ADR-040）走「`SkillSystem` 挂 pending → `Match::castActiveBlock()` 结算」：
    `siphon` 每个命中目标各回一次 `selfHeal`；`slam` 前摇期间清零速度并进 CD（被撞打断），
    放大只改 `Body.radius`、到点还原；`beam` 用点到线段距离判定，灼烧带复用 `TrailField::castPatch()`；
    `mine` 只被对手点火，`maxAlive` 超了拆最老的；`boomerang` 命中即折返、接回返 CD、撞障碍消失；
    `detonate` 按 `min(毒层, maxStacks)` 结算后清空；`mark` 放大非环境伤害 + 减速 + 压制出伤（ADR-045）。
65. 毒层（`Fighter.poisonStacks`）挂在受害者身上，`aura` 每 `stackInterval` 秒叠一层；
    离开所有光环 `stackClear` 秒后清零。**不许**把毒层挂在施法者身上（FFA 里分不清谁叠的）。
66. `applyDamage()` 的第 5 个参数 `sourceBodyId` 用于**吸血归属**与**定罪压制**（ADR-045）：撞击 / 缩圈 /
    随机事件传 -1 就没有归属，所以它们不给吸血供血、也不吃压制减伤；技能伤害一律要传施法者的
    `bodyId`，否则「血债」这种常驻吸血只对一部分技能生效。`Damage` 事件的 `b` 也只镜像这个参数
    （没传就是 `-1`，不许事后反推攻击者）。吸血回血直接改 `Fighter.hp`，
    不经过 `applyDamage()`（不递归）。
67. `strike` 的预警圈是纯视觉；伤害只看 `warnTime` 到点那一帧的圆（`follow` 时圆心每步跟着对手）。
    地雷 / 回旋镖 / 光束都不进物理。
68. **同一步的效果不分先后**：`update()` 是按球序号逐球结算的，所以新原语（siphon / slam / beam /
    mine / boomerang / detonate / aura / strike / plate）的伤害走 `deferDamage()` 记账，
    步末 `flushDeferred()` 统一调 `applyDamage()`；吸血回血也先记账，等伤害全部落地后
    `flushHeals()` 再加。理由：立刻结算会让 1 号位先扣血、先回血，镜像局（同一角色对同一角色）
    的胜负被序号决定（判据：judge 镜像 28/32、leeches 镜像 0/32）。同一步里互相打死的按平局算
    （`HpRule::evaluate` 的 `aliveTeams == 0` 分支）。外部直接调 `applyDamage()`（撞击事件、探针）
    不受影响：伤害落地即回血。
69. `on_hit` / `on_hit_by` 只判「我在不在这次 `Hit` 里」（`event.a` 或 `event.b` 等于自己）。
    球-球相撞是双向的，`Hit` 事件里的 a / b 只是按球序号随手定的，**不能**拿它当「谁是攻击者」——
    否则 1 号位永远不触发 `on_hit_by`、2 号位永远不触发 `on_hit`。
70. 被动地雷（ADR-044）：`mine.enabled` 且 `trigger.kind = passive` 时，`SkillSystem::update()` 用自己的
    `cooldownLeft` 当定时器（周期仍是 `trigger.cooldown`），到点直接走 `cast()` → `castPending_` →
    `Match::castActiveBlock()` 的埋雷分支。**没有施放动作、没有方向**，世界效果和主动雷逐位一致
    （落点 = 自己脚下、只认对手点火、`maxAlive` 超了拆最老的）。
71. 导弹弹幕（`SkillDef::missile`，ADR-044）：`Match::castMissile()` 在圆心（`center = foe|self|midpoint`）
    周围 `areaRadius` 的圆里按 `sqrt(u)` 均匀采样撒 `count` 枚，落点夹进场地；圈半径被
    `min(场地宽, 场地高) / 2` 夹住。导弹复用 `MeteorField`（`addRock()`），`MeteorRock.selfDamage > 0`
    时砸到施法者自己会**掉血**（`DamageSource::Environment`，不计连击、不吃冰冻/定罪倍率、
    不给吸血供血）；自伤和对手伤害都走 `deferDamage()` 记账。
72. 那个圈**只对施法者是墙**（`Match::updateMissileZones()`）：自己进圈时把速度**覆盖**成
    `repelSpeed × 径向`（叠加会被 `maxSpeed` 收掉，弹不出去），并发一次 `SkillImpact`；
    `repelOnce = true` 时整个弹幕只弹一次，之后可以自由进出、进了就吃自伤。圈到期（撒完 + 最后一枚
    落地 + 0.1 s）自动移除。圈对外人没有任何物理效果。
73. 混沌碰撞（`SkillDef::chaos`，ADR-044）：`Match::onEvent()` 收到 `WallBounce` / `Hit` 之后，
    把该球的**速度方向**旋转 `rng.range(-jitterDeg, +jitterDeg)`（模长不变），`affectWall` / `affectBall`
    分开开关。它只改施法者自己，不改对手；因为事件在步末派发，观感是「撞完才拐弯」。
74. 定罪标记（`SkillDef::mark`，ADR-045）：标记是**挂在受害者身上**的
    `Fighter::markLeft / markScale / markSlowScale / markDealtScale / markBy`。
    主动款在 `castActiveBlock()` 里一次性标记最近 `targets` 个；被动款由 `Match::updateMarks()`
    每步重挑「最近的 `targets` 个存活对手」，被换掉 / 阵亡的自动摘标记（无状态、天然补位）。
    `seconds = 0` 用 `kMarkForever = 1e9` 表示不过期。
75. `updateMarks()` 必须在 `Body.speedScale` 上落减速（`World::step()` 只缩位移、不改 `vel`），
    并且**每个带标记的球都要每步重写** `speedScale`；标记结束时必须还原成 1.0，否则减速会残留。
76. `applyDamage()` 的 `sourceBodyId` 现在有两个用途：吸血归属，以及**定罪压制** ——
    受害者属于「标记者所在队伍」时，出伤方的 `markDealtScale` 会乘进来。所以撞击 / 冲刺 /
    贯穿 / 引力井**都必须传出伤方 `bodyId`**（以前只有技能伤害带），否则减伤只对一半伤害生效。
    环境伤害（缩圈 / 随机事件 / 压碎 / 自伤）没有归属，天然不吃压制。

77. 贯穿光束折射（`SkillDef::beam.segments / falloff`，ADR-046）：`castActiveBlock()` 把 `length`
    **一次走完**——每段用 `Arena::raycast()` 找最近的面（四壁或障碍），走到面就按镜面反射、
    剩余的 `length` 从反射点接着走，最多 `segments` 段。
    - **总长恒等于 `length`**，`segments` 只是「最多拐几次」；撞不到面就提前结束，不会补足长度；
    - 第 i 段伤害 = `damage × falloff^i`，`push` 每段不衰减；
    - 每段都做一遍球判定（同一目标可以被两段各打一次），每段都铺余辉；
    - `segments = 1` 表示不折射，但**仍然在第一面停住**（旧版是直线穿过一切，连墙都不看）。

78. 余辉规格的归属（ADR-046）：出手时优先用 `Fighter.beamTrailSkill`（同角色**被动**技能里写的
    `trail` 块），没有才退回光束自己的 `def.trail`。`beamTrailSkill` 在 `setup()` 里扫描
    `trigger.kind = passive && trail.enabled` 时记下（只记第一个）。
    被动被压制时（`SkillSystem::suppressesPassive()`，万向天引）**不铺余辉** ——
    语义上「被动没了，残留也没了」，几何（光束本身）不受影响。

79. `Match::beamView(i, out)` 是纯读接口：出手后 `kBeamFlashSeconds`（0.18 s）内返回折线
    （球心 + 每个反射点 + 终点，最多 `kMaxBeamPoints` 个）。它只给渲染画闪一下的光柱，
    伤害在出手那一步已经结算完了 —— 渲染慢一帧也不会漏伤。

80. 状态层（`SkillDef::status`，ADR-047）：毒层参数挂在**施加者**（`Fighter.status`，
    `setup()` 读一次；有效上限 `statusCap = status.stackMax`，没写 `status` 时退回 `aura.stackMax`），
    层数挂在受害者（`Fighter.poisonStacks` / `poisonBy` / `poisonRegrow`）。每步：
    - 每层 `deferDamage(stackDot × 层数 × dt, countsForCombo = false)`，归属给毒主；
    - 中毒期间每 `regrowSeconds` 自己 +1 层（封顶 `statusCap`）；
    - 余毒 `poisonLeft` 归零那一刻，按当时的层数在受害者位置生成一片毒雾
      （`FieldZone`，半径 = `overflowBaseRadius + overflowPerStack × 层数`，`group = -1` 不占 hazard 名额），
      同时清零层数、`poisonBy`、`poisonRegrow`。
    毒雾/碎石带的减速写入 `Fighter.statusSlowLeft / statusSlowScale`，由 `updateMarks()` 末段合成
    `Body.speedScale`（与定罪标记取更小值），**只缩位移、不改 `vel`**。

81. 疫爆门槛（ADR-047）：`Match::update()` 在调 `SkillSystem::update()` 之前，按
    「射程内有对手且 `poisonStacks > 0`」算一个布尔值塞进 `SkillSystem::setDetonateReady()`；
    为假时 `SkillSystem` 跳过这个技能，**冷却保持 0**（于是对手一进光环的下一帧就爆）。
    引爆时若层数 ≥ `statusCap` 且 `status.slowSeconds > 0`，目标吃一次减速（走 `statusSlow` 通道）。

82. 危险物（`SkillDef::hazardOnCast / hazardOnWall`，ADR-048）：`spawnHazards()` 是唯一生成入口，
    按 `HazardSpec.group`（0 = 数组序号 + 1）分组计 `maxAlive`，超了**拆同组最老的**。
    - `solid = true`：进 `Arena::addDynamicObstacle()`（id ≥ 1000，`Obstacle.dynamic = true`），
      本体挡球；`Pillar` 只记寿命 / 接触伤害 / 剩余可撞次数。命中判定在 `WallBounce` 事件里，
      同一个球连续压着靠 `hitCd = 0.2 s` 限频；`hitsToBreak` 次撞满就删。
    - `solid = false`：进 `fields_`（`FieldZone`），区域内每步 `dps × dt` 伤害 + 减速。
    - 生成位置夹进 `Arena::bounds()`（留够半径），不许生成到场外。区域 / 接触伤害都走 `deferDamage`。
    石柱被缩圈围到场外时由 `Arena::update()` 删掉、`updatePillars()` 同步清记录，**不发**
    `ObstacleCrushed`（`Obstacle.dynamic` 由 `Game` / `Forecast` 过滤）。

83. 铺场（`SkillDef::patch`，ADR-049）：`updatePatches()` 每步给每个 fighter 递减 `patchTimer`，
    到点就在**自己脚下** `push_back` 一个 `GroundPatch`（不设总量上限、不设寿命 ——
    上限只由「对手碾过就消失」自然收敛）。判定：对手（不含同队）中心距离 ≤
    `radius + 身体半径` 时结算 `damage` + 减速，并把这一根 erase；**主人踩不消、也不掉血**。

84. 形态（`SkillDef::stance`，ADR-050）：`updateStance()` 每步算与 `opponentOf(i)` 的距离，
    ≤ `range` 时 `stanceActive = true`，并按 `tickSeconds` 节拍对「距离 ≤ 双方半径和 + touchSlack」
    的目标 `deferDamage(damage, true, Skill)`；超出范围立即 `stanceActive = false` 且节拍清零。
    **无冷却、无代价**，`Fighter.stanceActive` 只给渲染画双刀；没有形态被压制 / 消耗的机制。

85. 接力（`setRelayPlan()` 非空，ADR-051）：`Fighter::alive` 的含义变成「在场上」，不是「还在这局里」；
    永久退场看 `relayEliminated(i)`。同一时间每队至多 1 个 `alive`；没上场的球 Body 停用并停在
    `(-10000,-10000)`，**不参与物理、不画**。`count_` 仍是报名总数。
86. 接力不缩圈：`update()` 跳过 `zone_.update()` 和 `finishByHp()`；胜负只由「该队 `remaining == 0`」
    决定，`HpRule` 不参与（它只看场上活球，会把「场上只剩 1 个、替补还在等入场」误判成整局结束）。
87. 接力换人分两段：死亡时 `relayOnDeath()` 只记账 + 排 1.0 s 过场；清场 / 存活者回 12% /
    判负都在步末 `relayUpdate()` 里做一次。同一步两球互死时双方都换人、都不回血。
88. 接力入场：新球满血、状态全新（`Fighter{}` 后重挂技能，但不重复注册铺痕来源）、
    落在离对手最远的合法点、0.5 s 无敌（`entryGuard_[]` 在 `applyDamage()` 最前面拦，环境伤害也拦）。
89. 接力每场超过 90 s 无死亡 → 双方每步 `applyDamage(dps × dt, false, Environment)`：
    2 dps 起、每 10 s +2、上限 20；换人时计时与 dps 都清零。
90. 全图毒物（`setPoisonEndgame(true)`，设置页 MATCH 页签）：**不缩圈**，整局第 30 s 起
    每个活着的球每步吃 `applyDamage(dps × dt, false, Environment)`，曲线和接力同一套
    （2 dps 起、每 10 s +2、上限 20，`suddenDpsAt()` 一处实现）；每升一档打一行
    `poison: N dps at Ms`。`endgameDps()` 给 HUD 读当前 dps。和接力互斥：接力局仍只走第 89 条。
91. 接力清场只清技能产物（地雷 / 痕迹 / 区域 / 石柱 / 铺场 / 血包 / 飞行中的板与导弹 / 钩锁血管
    回旋镖落雷预警）和死者施加给存活者的毒 / 标记 / 减速；随机事件与存活者身上的状态保留。
    血管 / 钩锁连着时先 `ignorePair(false)` 再断。
92. 事件节奏（ADR-058）：每一拍的实际间隔 = 模板 `interval`（或设置里的 `intervalSec`）× `Rng.range(0.75, 1.25)`；
    抖动只吃 `HazardSystem` 自己的 `Rng`，所以 `--seed` 仍可复现，物理那条流不受影响。
92. 每局随机禁用（ADR-058）：`reset()` 先 `rollKindsOff()` 决定 `liveKind_[]`（= 用户开关再随机关掉
    `randomOffKinds` 类，**至少留 2 类**），再从活着的模板排时间轴。生成判定只看 `defAllowed()`：
    内容 `enabled` + `kindLive()` + 拾取物的 `pickupOpSlot(op)` 细分开关，三者都过才生成。
    `kindEnabled()` 返回的是用户设置（界面用），`kindLive()` 才是本局实际生效的那套。
93. 一次性 kind（ADR-059）：`block` / `meteor` / `swap` 不进 `instances_`，生成那一步就发一条
    `HazardEffect`（`target = -1`，落点在 `effect.to`）并直接返回。`Match` 必须先按 `kind` 分流再判
    `target`，否则 `-1` 会被当成「没有受害者」丢掉。三种都由 `Match` 自己管寿命：
    `block` → 中立 `Pillar`（`owner = -1`、`hp > 0`，撞满就碎并发 `ObstacleCrushed`）；
    `meteor` → `MeteorField::cast(-1, ...)`；`swap` → 活球位置轮转、不动速度。
94. 中立火球（`MeteorRock::owner < 0`）**不允许**走「砸中对手 / 砸中自己」那条分支：
    它会 `fighters_[-1]` 越界。结算成 `applyDamage(..., false, Environment)`，没有队友 / 自伤豁免。
    掩体受范围伤害走 `damageBlocksAt()`（炮击爆炸与陨石落点共用），同一处 `hp <= 0` → `breakPillarAt()`。
95. 受击统计（ADR-062 阶段 0）：`applyDamage()` 给**所有** `Fighter` 累加 `takenDamage / stepDamage /
    takenHits / damageBySource[3]`，不再只限 `testTarget`（`testTarget` 只影响面板展示与「不吃环境伤害」）。
    `damageBySource` 的下标是 `static_cast<int>(DamageSource)`，只记真正从 HP 扣掉的部分（护盾吸收的不算），
    三项之和 == `takenDamage`。这些字段只喂日志 / 探针 / 结算明细，**不参与任何规则判定**。
96. `Damage` 事件的 `b` 只镜像调用方传进 `applyDamage()` 的 `sourceBodyId`。引力场 / 黑洞核心 / 爆炸 AoE /
    冰痕磨血这几处技能伤害目前没传归属，所以是 `tag = Skill` 但 `b = -1`。**不要**为了补齐 `b` 去加参数：
    那会让吸血与定罪压制对这批伤害生效，属于数值改动（阶段 0 不做）。

## 禁止
- 直接 `#include <SDL.h>`
- 在 `Match` 里做 IO / 读文件
- 把缩圈伤害塞进 `applyDamage` 的连击路径

## 验收

- 同一 seed 两局，HP 曲线一致
- 缩圈到地板尺寸前一定发生至少一次碰撞
- 技能冷却在暂停（`phase != Fighting`）时不走
