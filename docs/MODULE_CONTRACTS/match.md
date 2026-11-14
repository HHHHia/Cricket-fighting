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
| `match/Match.hpp` | `Match(EventBus&, World&, Arena&)`、`setup(left, right, map, pack, rng)`、`start()`、`reset()`、`update(dt)`、`onEvent(e)`、`applyDamage(id, amount, countsForCombo, source)`、`fighter(i)`、`skills(i)`、`hazards()`、`trails()`、`escapeReady(i)`、`phase()`、`Fighter{ ..., pierce, gravity, coreTick, coreGuard, chill, frozenLeft, frozenScale, frozenDamageScale, burst, burstEnabled, burstNext, burstCd, escapeAccum, escapeCd }`、`PierceMod{ damage, minSpeed, push }`、`GravityMod{ range, accel, coreFactor, ... }`、`DamageSource{ Impact, Skill, Environment }` |
| `match/MatchRule.hpp` | `IMatchRule`、`HpRule`、`MatchResult{ finished, winnerId, reason }` |
| `match/StallGuard.hpp` | `StallParams`、`StallGuard::onHit/update/lullSeconds/attraction()` |
| `match/Zone.hpp` | `ZoneController(Arena&, ShrinkDef)`、`update(dt, lull)`、`tier()` |
| `match/Skill.hpp` | `SkillSystem::update(dt, hpRatio, body, enemy, rng, events)`、`interruptCharge()`、`consumeRam()`、`pullField(PullField&)`、`invulnerable()`、`suppressesPassive()`、`omnipullActive()`、`consumeBlast()`、`PullField{ radius, accel, dpsEdge, dpsCenter }`、`SkillState` |
| `match/Hazard.hpp` | `HazardSystem::configure(defs)`、`setSettings(HazardSettings)`、`reset(seed)`、`update(dt, elapsed, arena, targets[2])`、`setKindEnabled(kind, bool)`、`kindEnabled(kind)`、`spawnsLeft()`、`defs()`、`instances()`、`effects()`；`HazardInstance{ defIndex, phase, pos, partner, hasPartner, timer, age, angle, fired, inside[2], inward }`、`HazardEffect{ kind, defIndex, target, amount, to, vel, replaceVel }`、`HazardTarget{ pos, radius, alive }`、`HazardPhase` |
| `match/Trail.hpp` | `TrailField::clear()`、`reset()`、`attachSource(owner, const SkillDef*)`、`update(dt, elapsed, bodies[2])`、`castPatch(owner, pos, elapsed, const SkillDef*)`、`covering(owner, pos, bodyRadius, selfClaim)`、`patches()`；`TrailPatch{ pos, radius, life, left, age, owner, source, permanent, spec }` |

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
12. 场地缩到装不下两个球（`bounds` 的宽或高 `< r1 + r2`）时立即结算：`reason = "zone_zero"`，HP 高者胜，同 HP 平局（`winnerId = -1`）。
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
    `maxPerMatch = 0` = 不限，按各模板 `firstAt` / `interval` 刷（老行为）；`> 0` 时整局只有这么多名额：
    第一次在「启用模板里最早的 `firstAt`」，之后从开着的 kind 里均匀抽一条、用它的 `interval` 定下一拍，
    抽不到合法位置**不占名额**（1 秒后重试）。抽签只吃 `HazardSystem` 自己的 `Rng`。
43. `spike`（地刺）是唯一**不落在场地内部**的事件：位置沿四条边之一、贴墙（圆心距墙正好一个 `radius`，
    这样判定圆和墙相切），`HazardInstance.inward` 记刺尖朝向（生成时算一次，`update()` 不重算）。
    扎到一次发一个 `HazardEffect` 并把整排刺回收（一次性）；伤害走
    `applyDamage(..., countsForCombo = false, DamageSource::Environment)`，所以是**固定值**，
    不吃 `physics.damageScale`、不被冰冻翻倍。
    `escapeReady(i)` 是 HUD 用的只读查询，不改变状态。

## 禁止

- 直接 `#include <SDL.h>`
- 在 `Match` 里做 IO / 读文件
- 把缩圈伤害塞进 `applyDamage` 的连击路径

## 验收

- 同一 seed 两局，HP 曲线一致
- 缩圈到地板尺寸前一定发生至少一次碰撞
- 技能冷却在暂停（`phase != Fighting`）时不走
