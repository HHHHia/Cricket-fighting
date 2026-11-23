# 内容格式 / Content Format

> `format: 1`。破坏性改动必须把 `format` 加一，并在本文件写迁移说明。
> 单位：长度 px，角度 deg，时间 s。坐标系：**左上角为原点，y 向下**。

---

## 0. 目录结构

```
content/
├── characters/<id>/
│   ├── character.json
│   └── skin.png
├── skills/<id>.json
├── maps/<id>/
│   ├── map.json
│   └── bg.png            (可选)
├── hazards/default.json  全局默认随机事件表（地图没写 hazards 时继承）
├── betting/economy.json  竞猜模式数值（ADR-062；改数值不用改代码）
├── schema/               JSON Schema（编辑器提示用）
└── ASSETS.md             素材来源与许可证登记
```

`<id>` 规则：`[a-z0-9][a-z0-9-]{0,31}`，全局唯一（角色、技能、地图各自命名空间内唯一）。

---

## 1. character.json

```json
{
  "format": 1,
  "id": "lancer",
  "name": { "en": "Lancer", "zh": "疾锋" },
  "skin": { "texture": "skin.png", "shape": "sprite", "scale": 1.0, "tint": [255, 255, 255, 255] },
  "hitbox": { "shape": "circle", "radius": 18.0, "offset": [0, 0] },
  "stats": { "mass": 1.0, "restitution": 0.95, "maxHp": 100.0, "startSpeed": 420.0 },
  "skills": ["dash", "pierce"]
}
```

| 字段 | 类型 | 必填 | 约束 | 说明 |
|---|---|---|---|---|
| `format` | int | ✔ | 必须为 1 | 格式版本 |
| `id` | string | ✔ | 与目录名一致 | 唯一 id |
| `name.en` | string | ✔ | 1–32 字符 | 显示名 |
| `name.zh` | string | ✘ | 1–16 字符 | 缺省回退 `name.en`；默认显示英文，`--lang zh` 且有中文字体才显示中文 |
| `skin.texture` | string | ✔ | 相对本目录的文件名 | PNG，建议 256×256 |
| `skin.shape` | string | ✘ | `"sprite"`（默认）\| `"triangle"` | `sprite` 画贴图；`triangle` 不读贴图，直接画瘦长三角 |
| `skin.scale` | float | ✘ | 0.1–8 | 默认 1.0；**只影响绘制，不影响碰撞** |
| `skin.tint` | int[4] | ✘ | 0–255 | 乘算染色，默认白色 |
| `hitbox.shape` | string | ✔ | `"circle"` | schema 与校验器要求写；**loader 不读它**（v1 只支持圆） |
| `hitbox.radius` | float | ✔ | 6–120 | 运动碰撞半径 |
| `hitbox.offset` | float[2] | ✘ | ±40 | 相对贴图中心的偏移；**未接入物理，目前不生效** |
| `hitbox.ghost` | bool | ✘ | 默认 `false` | `true` = 对手可以直接穿进身体（黑洞）；不做分离也不推人，但撞击伤害照算 |
| `hitbox.contact` | float | ✘ | 0–10，默认 0 | **挨撞时**的接触伤害倍率：0 = 撞它不疼（也打不出反伤）；1 = 常规撞击伤害。和地图 `damageScale` 取大 |
| `stats.mass` | float | ✔ | 0.2–20 | 质量，影响碰撞后的速度分配 |
| `stats.massMax` | float | ✘ | 0–20，默认 0 | > `mass` 时质量随对局时间从 `mass` 长到它（0 = 不成长）；吸力会按 `当前质量 / mass` 放大 |
| `stats.massRamp` | float | ✘ | 0–600 | 多少秒长到 `massMax`（默认 90） |
| `stats.restitution` | float | ✔ | 0–1 | 恢复系数（弹性） |
| `stats.maxHp` | float | ✔ | 10–10000 | 最大生命 |
| `stats.startSpeed` | float | ✔ | 0–1800 | 开局速度大小 |
| `stats.speedCap` | float | ✘ | 0–1800，默认 0 | 这只球的速度上限（px/s）；`0` = 只受地图 `physics.maxSpeed` 限制。每步钳一次，撞墙增值/爆炸推力都会被它压住（巨像用 400） |
| `skills` | string[] | ✔ | 必须是已存在的技能 id；**主动技能最多 1 个，被动不限** | 技能槽，见下方规则 |
| `hidden` | bool | ✘ | 默认 `false` | `true` = 数据仍参与校验，但**不加载进内容包**：主菜单、`--char`、随机补位都看不到它。用于让旧角色退役（不必删目录） |
| `testTarget` | bool | ✘ | 默认 `false` | 测试靶（ADR-043）：真打不动（钉在出生点）、不吃环境伤害、不会死（打空就回满，只记 `saves`），只统计「挨了多少 / 回了多少」。只给手工内容开（`wooden-dummy`），正常角色不要写 |

**皮肤与碰撞箱的关系**（你最初问的那个点）：
贴图只是外观；`hitbox.radius` 是运动碰撞；以后加"像素伤害掩码"时，
`hitbox` 仍是运动圆，掩码只管"打没打中"，两者互不影响。

`skin.shape = "triangle"` 同理：**碰撞仍是那个圆**，三角形只决定画出来的轮廓。
尖角朝向 = 速度方向（蓄力时精确指向蓄力虚线，虚线从尖角出发）；
比例写死在 `src/game/BodyShape.hpp`（尖端 1.35×半径、尾部半宽 0.72×半径），
`skin.tint` 是填充色，描边自动亮一档。想加新形状就在这里加一个分支 + 一个 `shape` 值。

---

## 2. skills/<id>.json

```json
{
  "format": 1,
  "id": "dash",
  "name": { "en": "Dash", "zh": "冲刺" },
  "desc": { "en": "Winds up, then dashes at the foe", "zh": "蓄力后朝敌人冲出" },
  "trigger": { "kind": "cooldown", "cooldown": 6.0 },
  "sfx": "energy",
  "charge": {
    "duration": 3.0,
    "durationMin": 0.5,
    "durationLearningCasts": 10,
    "releaseSpeed": 500.0,
    "aimLag": 0.3,
    "aimJitterDeg": 6.0,
    "aimLagMin": 0.05,
    "aimJitterMinDeg": 0.5,
    "aimLearningCasts": 5,
    "interruptImmuneCasts": 15,
    "ramDamageScale": 0.12,
    "turnSpeed": 240.0
  },
  "modifiers": [],
  "vfx": [
    { "on": "cast", "type": "trail", "color": [255, 180, 60, 255], "duration": 1.2 }
  ],
  "stack": "refresh",
  "priority": 10
}
```

### 2.1 trigger

| `kind` | 额外字段 | 何时触发 |
|---|---|---|
| `cooldown` | `cooldown` (0.5–60) | 冷却好就自动放（现阶段无输入的默认方式） |
| `on_hit` | `cooldown` 可选 | 自己命中对手后 |
| `on_hit_by` | `cooldown` 可选 | 自己被命中后 |
| `on_low_hp` | `hpBelow` (0–1) | HP 低于比例时 |
| `on_wall_bounce` | `cooldown` 可选 | 自己撞墙后 |
| `passive` | — | **被动**：开局读一次就常驻，不进冷却、不会「施放」 |

> `manual` 触发方式已定义但不用：**对局内**没有玩家输入（ADR-016），技能全靠 `cooldown` / `passive` / 被动事件触发。
> 竞猜模式下玩家能下注，但那是局外操作（ADR-062），不会触发 `manual`。

> **实现状态**：运行时只有 `cooldown` 与 `passive` 真的会触发；`on_hit` / `on_hit_by` 由
> `SkillSystem::onEvent()` 接住（2026-11-16 起：`Hit` 事件到达时按 `event.a` / `event.b` 判断
> 攻击方 / 挨打方，冷却好了就放）；`on_low_hp` / `on_wall_bounce` / `manual` 仍只做解析。

**主动 vs 被动**（角色配技能时按这个判）：
- **主动** = `cooldown` 或 `manual` 触发 —— 会「放」一次，有施放动作/冷却（dash、omnipull、slow-field、hook）。
- **被动** = 其余触发方式 —— `passive`、`on_hit`、`on_hit_by`、`on_low_hp`、`on_wall_bounce`，常驻或事件触发（pierce、gravity-well、lifesteal、shield）。
- 一个角色**最多 1 个主动技能**，被动不限个数（木人桩是 0 个主动的合法例子）。

### 2.2 modifiers

| `op` | 参数 | 效果 | 备注 |
|---|---|---|---|
| `add_speed` | `value` px/s, `duration` | 沿当前速度方向加一个脉冲 | 最常见的"冲刺" |
| `shield` | `value` 吸收点数, `duration` | 吸收伤害，破盾即失效 | 护盾 |
| `lifesteal` | `value` 0–1, `duration` | 造成伤害的该比例回血 | 吸血 |
| `slow_field` | `radius` px, `factor` 0–1, `duration` | 半径内对手速度乘 `factor` | 减速力场 |
| `teleport` | `radius` px | 瞬移到场地内随机位置 | 逃脱 |
| `resize` | `value` 倍率 0.5–2.0, `duration` | 改半径与质量 | 体型变化 |
| `bounce_boost` | `value` 0–1, `duration` | 撞墙额外恢复系数 | 反弹强化 |
| `heal` | `value` HP | 直接回血 | 兜底原语 |
| `pierce` | `value` HP, `minSpeed` px/s, `push` px/s | 撞到对手**不弹开、直接穿过**；速度 ≥ `minSpeed` 时每次穿过扣对手 `value` 血，并沿法线给对方加 `push` 速度 | 只有 `passive` 用；速度不够就退回普通碰撞 |
| `cooldown_reset` | — | 把主动技能的冷却清零 | 目前只有地图拾取物在用；写进技能的 `modifiers` 里**不生效** |
| `wall_gain` | `value` −0.5–0.5 | 墙反弹后把整体速度乘 `(1 + value)`：正数 = 撞墙不减反增，负数 = 撞墙掉速 | 目前只有 `passive` 用；`Match::setup` 读一次写进 `Body.wallGain`，物理每次墙反弹读它 |

`curve`：`linear`（默认）/ `ease_out` / `ease_in_out`。只影响数值随时间的变化曲线。

> **实现状态**：`SkillSystem::cast()` 里 `add_speed` 与 `shield` 生效（护盾点数与时限存进
> `Fighter`，在 `Match::update()` 里落地）；`lifesteal` 在 `setup()` 读一次（按伤害比例回血，
> 可带 `cap` / `capWindow`）；`pierce` 与 `wall_gain` 由 `Match` 单独实现；
> `slow_field` / `teleport` / `resize` / `bounce_boost` 仍是占位（触发时日志会留一条「原语还没实现」）。
> `cap` / `capWindow` 只在 `lifesteal` 上生效：`cap` = 每个窗口最多回多少（占最大 HP 的比例，
> 0 = 不封顶），`capWindow` = 窗口长度（秒，默认 3）。

### 2.3 vfx

> **实现状态：未接入。** `vfx` 会被解析进 `SkillDef`，但 render / game 都不读它；
> 现在的粒子、圆环、拖尾、震屏、hit-stop 全是代码里写死的事件反应。
> 这一段描述的是目标格式，不是当前行为——配了不会看见任何效果。

| `type` | 参数 | 表现 |
|---|---|---|
| `trail` | `color`, `duration` | 拖尾 |
| `burst` | `color`, `count`, `value`(速度) | 粒子爆散 |
| `ring` | `color`, `value`(半径) | 扩散圆环 |
| `flash` | `color`, `duration` | 整体闪白/染色 |
| `screen_shake` | `value` 强度 px | 震屏 |
| `hit_stop` | `duration` | 短暂停顿（0.03–0.12 s） |

`on`：`cast` / `hit` / `expire`。

### 2.4 其他字段

| 字段 | 类型 | 说明 |
|---|---|---|
| `desc` | object `{en, zh}` | 效果说明，只用于图鉴页（主菜单「查看角色」）；可省，省了只显示名字和触发方式。**按面板宽度自动折行**（英文按词、中文按字），行数上限由面板高度 ÷ 技能条数算（3 个技能时 3 行、2 个时 5 行），超出截断并补「…」；建议中文 ≤ 100 字、英文 ≤ 180 字符 |
| `sfx` | string | 施放音色：`laser` / `energy` / `dark`；**省略 = 不出声**（ADR-041）。只认这三个内置 id，内容包不能自带音频文件；命中/爆开的反馈音是引擎统一的，不在这里配 |
| `stack` | string | `refresh`（重置持续时间）/ `stack`（叠加数值）；**未实现**，解析后不消费 |
| `priority` | int | 同一帧多个技能触发时的顺序，小的先；**未实现**，解析后不排序 |

### 2.5 charge（蓄力冲刺）

有 `charge` 块的技能不再「冷却好立刻放」，而是先蓄力再冲出去；默认蓄力期间站定不动，
`mobile: true` 的变体（光球的 `lumen-dash`）则继续保持原速度滑行。
带 `charge` 的技能 `modifiers` 可以为空（位移与伤害由 `charge` 负责）。

| 字段 | 类型 | 说明 |
|---|---|---|
| `duration` | float 0.2–10 | 蓄力时长（第一次放的时候用）；默认这期间速度被清零、球定在原地（`mobile` 为 `true` 时不清零） |
| `durationMin` | float 0–10 | 放熟之后的蓄力时长下限；`0` = 瞬发（不能大于 `duration`） |
| `durationLearningCasts` | int 1–50 | 放几次把蓄力时间压到 `durationMin` |
| `releaseSpeed` | float 50–2000 | 蓄满瞬间把速度设成这个值，方向 = 虚线方向 |
| `aimLag` | float 0–2 | 锁定点落后敌人多少秒（越大越打不准） |
| `aimJitterDeg` | float 0–45 | 锁定方向的随机抖动（度）；抖动是低频噪声，慢慢飘，不是每帧乱跳 |
| `aimLagMin` | float 0–2 | 「放熟」之后的延迟下限（不能大于 `aimLag`） |
| `aimJitterMinDeg` | float 0–45 | 「放熟」之后的抖动下限（不能大于 `aimJitterDeg`） |
| `aimLearningCasts` | int 1–50 | 放出几次后达到最准；本局累计，重开一局归零 |
| `interruptImmuneCasts` | int 0–100 | 本局放够几次之后蓄力不再被撞击打断 |
| `ramDamageScale` | float 0–5 | 冲出后第一次撞到对手的额外伤害 = 该值 × 接触相对速度 |
| `turnSpeed` | float 30–1440 | 蓄力时身体转向瞄准方向的角速度（度/秒），只影响外观；虚线跟着身体朝向走 |
| `mobile` | bool | 默认 `false`：蓄力时速度清零、球定在原地。`true`：不清速度，球带着惯性边滑边蓄力；冲刺方向仍是释放那一帧的瞄准方向。打断规则不变（撞击 / 眩晕照样取消蓄力） |

不变量：蓄力被任何撞击打断就作废并进 CD（放够 `interruptImmuneCasts` 次之后不再被打断）；一次冲刺只结算一次额外伤害。
`mobile` 只决定蓄力开始时要不要把速度清零，其余（打断、转向、成长、释放速度）全走同一套。
三个「越放越强」的量都按本局释放次数线性插值，各自独立：蓄力时长（`durationLearningCasts`）、锁定延迟与抖动（`aimLearningCasts`）、打断免疫（`interruptImmuneCasts`）。
转向只改朝向动画：蓄力时按 `turnSpeed` 慢慢转，按剩余蓄力时间算不够就自动提速，释放那一帧一定已经对准（冲刺方向始终是瞄准方向，不受转向影响）。

### 2.6 passive（被动 / 贯穿）

`content/skills/pierce.json` 就是最小例子：

```json
"trigger": { "kind": "passive" },
"modifiers": [{ "op": "pierce", "value": 8.0, "minSpeed": 200.0, "push": 120.0 }]
```

开局读一次，之后每一步看速度：自身速度 ≥ `minSpeed` 就贯穿——撞上对手不分离、不换速度，
穿过时扣对手 `value` 血，并把对手沿法线推开 `push`。**一次穿过只扣一次血**（物理层按配对去重）。
速度不够时（例如原地蓄力，速度是 0）退回普通碰撞：该弹还弹、蓄力该打断还打断。

### 2.7 gravity（被动 / 引力井）

`content/skills/gravity-well.json` 是唯一例子。有 `gravity` 块时 `modifiers` 可以为空。
它不靠撞击生效，而是**每步**给范围内的对手加一个向心加速度，并每秒扣一点血：

```json
"trigger": { "kind": "passive" },
"gravity": {
  "range": 280.0, "rangeMax": 440.0, "growthSeconds": 90.0,
  "accel": 460.0, "coreFactor": 0.72,
  "damage": 6.0, "damageMax": 24.0,
  "dpsEdge": 1.0, "dpsCenter": 8.0,
  "tickInterval": 0.5, "teleportGuard": 1.5, "teleportMinDist": 240.0
}
```

| 字段 | 类型 | 说明 |
|---|---|---|
| `range` | float 1–2000 | 起始吸力半径；出去就不拉，也不掉血 |
| `rangeMax` | float 1–2000 | 长满时的半径（不能小于 `range`） |
| `growthSeconds` | float (0,600] | 范围与核心伤害多少秒长满（按**对局时间**，不是放了几次） |
| `accel` | float 0–6000 | 向心加速度（px/s²）。保留对方切向速度 → 会绕着你转；实际值还会乘 `当前质量 / stats.mass` |
| `coreFactor` | float (0,1] | 核心半径 = 本值 × 自己 `hitbox.radius`；进核心才算「中心伤害」 |
| `damage` | float 0–500 | 起始中心伤害 |
| `damageMax` | float 0–500 | 中心伤害上限（按 `growthSeconds` 线性长到它） |
| `dpsEdge` | float 0–100 | 站在吸力场边缘每秒掉多少血 |
| `dpsCenter` | float 0–100 | 站在中心每秒掉多少血（按距离线性插值，0/0 = 场内不掉血） |
| `tickInterval` | float (0,10] | 核心内两次核心伤害的最小间隔 |
| `teleportGuard` | float 0–30 | 被传送走之后的保护期，期间不再吃中心伤害 |
| `teleportMinDist` | float 0–3000 | 落点离黑洞至少多远（防止刚传走就被吸回去） |

中心伤害之后对手会被随机丢到一个「站得住」的位置：在场地内、不压任何障碍、离黑洞 ≥ `teleportMinDist`。
采样 64 次都找不到就原地不动——宁可没传送，也不会把球塞进墙里。
配合 `hitbox.ghost` 才有「吞进去」的观感：不 ghost 时对手根本进不到核心圈。

### 2.8 omnipull（大招 / 万向天引）

```json
"trigger": { "kind": "cooldown", "cooldown": 8.0 },
"omnipull": {
  "rangeFrom": 220.0, "rangeTo": 420.0, "accel": 1100.0,
  "durationFrom": 2.0, "durationTo": 5.0,
  "damageFrom": 22.0, "damageTo": 60.0, "growthSeconds": 90.0,
  "dpsEdge": 1.0, "dpsCenter": 3.0,
  "invincible": true, "suppressPassive": true
}
```

冷却到点后开始吸：范围内持续给对手加速度、每秒扣血 → 吸 `duration` 秒 → **原地爆炸**（半径 = 本次吸力半径，
命中范围内对手）→ 这时才进冷却。期间自己无敌、被动失效、整对不吃撞击伤害。
半径/时长/伤害按**对局时间**线性成长，`growthSeconds` 秒长满；**冷却固定 = `trigger.cooldown`**。

| 字段 | 说明 |
|---|---|
| `rangeFrom` → `rangeTo` | 吸力/爆炸半径 |
| `durationFrom` → `durationTo` | 吸多久才炸 |
| `damageFrom` → `damageTo` | 爆炸伤害 |
| `growthSeconds` | 多少秒长满（三组 `*From/*To` 共用） |
| `accel` | 吸力加速度，不成长（但会乘质量倍率） |
| `dpsEdge` / `dpsCenter` | 场内每秒掉血，算法同 §2.7 |
| `invincible` | 吸的过程中免伤害（默认 `true`） |
| `suppressPassive` | 吸的过程中自己的被动失效（默认 `true`） |

### 2.9 trail（地面痕迹 / 冰面）

```json
"trigger": { "kind": "passive" },
"trail": {
  "style": "patch",
  "radius": 78.0, "life": 3.0, "lifeMax": 6.5, "growthSeconds": 90.0,
  "spacing": 75.0, "maxPatches": 6,
  "selfScale": 1.15, "foeScale": 0.7, "foeSpeedFloor": 260.0,
  "chillSeconds": 0.6, "chillDecay": 0.5, "dps": 2.5, "burstDamage": 10.0,
  "frozenSeconds": 0.45, "frozenScale": 0.05, "frozenDamageScale": 2.0
}
```

在地面上留一块圆形痕迹（有生命期）：**自己在上面加速、对手在上面减速**；对手待够 `chillSeconds`
会被冻住，冻住期间挨的**撞击/技能**伤害 ×`frozenDamageScale`。有 `trail` 块时 `modifiers` 可以为空。

- `spacing > 0`：**移动时**每走 `spacing` px 铺一块（被动留痕，如 `cryo-trail`）；
- `spacing = 0`：**只在技能被放出来时**在脚下铺一块（如 `glacier`，主动技能）；
- 每块痕迹的参数**整份拷贝自铺它的技能**，所以两个技能的痕迹可以同时存在、各用各的数值；
- 生命期按对局时间从 `life` 长到 `lifeMax`；`life = 0` 表示**永久存在**（不再长大也不消失，如 `glacier`）；
- **上限按来源技能算**（`maxPatches`）：被动 6 块和主动 3 块互不挤占，同一个来源超了才拆最老的。

| 字段 | 说明 |
|---|---|
| `style` | 只影响渲染：`patch`（默认，冰面那套半透明圆 + 刻痕）或 `shard`（发光晶体碎片，给光束余晖用，ADR-046） |
| `radius` | 单块半径（判定是圆，不追求跟贴图一致） |
| `life` → `lifeMax` | 生命期，随对局时间线性成长 |
| `growthSeconds` | 多少秒长满 |
| `spacing` | 移动铺痕的间距；`0` = 只在施放时铺 |
| `maxPatches` | **这个技能的**痕迹同时最多几块（不同技能分开算） |
| `selfScale` | 自己在痕迹上的速度倍率（必须 ≥ 1） |
| `foeScale` | 对手在痕迹上的速度倍率（`(0, 1]`） |
| `foeSpeedFloor` | 对手速度被降到这个值就不再降（留一点机动性，默认 260；0 = 用引擎地板 80） |
| `chillSeconds` | 对手累积多久被冻住（0 = 不冻） |
| `chillDecay` | 离开痕迹后每秒衰减掉**当前累积值**的比例 |
| `dps` | 对手踩在上面每秒掉血（按步结算，不计连击） |
| `burstDamage` | **冻住那一帧**的碎冰伤害（先结算再上状态，不吃翻倍） |
| `frozenSeconds` / `frozenScale` | 冻住时长 / 冻住期间的速度倍率 |
| `frozenDamageScale` | 冻住时挨撞击和技能伤害的倍率；**环境伤害（缩圈/事件/压碎）不翻** |

### 2.10 burst（超速自爆 / 冰爆）

```json
"trigger": { "kind": "passive" },
"burst": {
  "threshold": 400.0, "thresholdStep": 40.0, "thresholdMax": 800.0, "cooldown": 1.5,
  "resetSpeed": 200.0, "selfDamage": 0.0,
  "radius": 150.0, "damage": 40.0, "push": 200.0
}
```

自己的速度**超过阈值**就炸一次：速度回到 `resetSpeed`（必须小于阈值，否则会连环爆）、
对 `radius` 内的对手造成 `damage` + `push` 推开；`selfDamage > 0` 时还会自扣一点血
（算环境伤害，不吃冰冻翻倍）。

- **越爆越难爆**：每爆一次阈值 +`thresholdStep`，到 `thresholdMax` 封顶（防止后期变成永不触发）；
- **内置 CD**：两次爆炸至少隔 `cooldown` 秒，避免一帧内被加速顶过阈值又炸；
- 这是**被动**（速度决定触发，AI 不主动放），不占「每个角色最多 1 个主动技能」的名额。

| 字段 | 说明 |
|---|---|
| `threshold` | 第一次触发的速度（px/s） |
| `thresholdStep` / `thresholdMax` | 每爆一次阈值抬多少 / 抬到多少封顶（`0` = 不成长） |
| `cooldown` | 内置 CD：两次爆炸的最小间隔 |
| `resetSpeed` | 炸完之后自己的速度 |
| `selfDamage` | 自扣血量（0 = 不扣，默认 0） |
| `radius` / `damage` / `push` | 溅射范围、伤害、推开速度 |

### 2.11 meteor（天降火球 / 陨火天降）

```json
"trigger": { "kind": "cooldown", "cooldown": 10.0 },
"meteor": {
  "count": 5, "spread": 2.4, "fallTime": 0.55,
  "radius": 110.0, "damage": 16.0, "selfHeal": 4.0
}
```

施放时在整个场地**均匀随机**撒 `count` 颗火球，`spread` 秒内错开落下；每颗先亮一圈落点，
`fallTime` 秒后砸地：砸中对手吃 `damage`，砸中自己回 `selfHeal`（**不扣血、不封顶**）。
有 `meteor` 块时 `modifiers` 可以为空。

- **落点不在数据里**：施放那一刻用对局随机源一次性抽定，之后永不改 —— 火球不追人，命中靠运气；
- 落点允许压在障碍上（火球从天上来，障碍不挡）；
- 判定是圆：`落点距离 ≤ radius + 身体半径`，对手和自己各判一次，互不影响；
- 伤害走技能伤害（冻住的目标照样翻倍），回血直接改 HP、不走 `applyDamage()`。

| 字段 | 类型 | 默认 | 说明 |
|---|---|---|---|
| `count` | int 1–64 | 20 | 一次撒几颗（默认值只是格式默认，熔岩实际用 5） |
| `spread` | float 0–10 | 2.4 | 多少秒内撒完（0 = 全部同一帧落地） |
| `fallTime` | float (0,5] | 0.55 | 每颗的下落时长 = 落点预警时长 |
| `radius` | float 1–400 | 110 | 砸中判定半径 |
| `damage` | float 0–500 | 30 | 砸中对手的伤害 |
| `selfHeal` | float 0–200 | 12 | 砸中自己的回血 |

> `count × radius` 决定「一场火雨盖住多少地面」：1280×720 的场地里，半径 110 的一颗只占 4.1%，
> 5 颗随机撒下去，站着不动的球期望吃 0.2 颗 —— 想让它更疼就加颗数或加半径，别只加 `damage`。
> 实测（`--char magma` 对三个角色、12 个 seed）火雨是这个角色 80% 以上的输出。
> **加颗数要同时准备削单发伤害**：`count × radius² × damage` 大致就是这轮火雨的总输出，
> 只加颗数会直接把胜率推高（8 颗 / 110 / 10 那一版对 Lancer 是 9 胜 2 负，比 5 颗那版更极端）。

### 2.12 orbit（环绕小球 / 熔火环）

```json
"trigger": { "kind": "passive" },
"orbit": {
  "count": 4, "countMax": 8, "growthSeconds": 90.0,
  "radius": 46.0, "orbRadius": 8.0, "spinDeg": 120.0,
  "damage": 7.0, "push": 70.0, "respawn": 4.5
}
```

几颗小球绕着自己转：碰到对手造成 `damage` + 沿法线推开 `push`，然后**消失**，`respawn` 秒后补回
同一个槽位。槽位数按对局时间从 `count` 长到 `countMax`。有 `orbit` 块时 `modifiers` 可以为空。

`orbit` 还能表达第二种形态 —— **周期性齐射**（堡垒的装甲板，ADR-039）：

```json
"orbit": {
  "count": 5, "countMax": 8, "growthSeconds": 90.0,
  "radius": 56.0, "orbRadius": 11.0, "spinDeg": 70.0,
  "damage": 1.5, "push": 20.0, "respawn": 2.6, "contactCooldown": 4.5,
  "launchInterval": 4.0, "launchSpeed": 800.0, "launchRange": 500.0,
  "launchDamage": 5.0, "launchRadius": 18.0
}
```

每 `launchInterval` 秒，把当时**还亮着的**板沿各自绕身角度直线射出去；命中对手造成 `launchDamage`
后消失，飞完 `launchRange` 也消失，射出去的槽位按 `respawn` 补回。`contactCooldown > 0` 时，
板碰到对手**不再被消耗**，只是进这么多秒的接触冷却（板还在身上转）—— 否则贴身的那个方向
恰好每轮都被接触吃掉一块，齐射永远打不中贴脸的目标。

- 小球 / 板**不进物理**：不挡路、不产生撞击伤害，位置 = 自己身体中心 + 极坐标（角度每步加 `spinDeg × dt`）；
- 槽位固定，不会重排：数量变多只体现为「多亮几颗」，被撞掉的那颗从它自己的角度补回来；
- 判定是圆：`小球到对手的距离 ≤ orbRadius + 身体半径`；射出去的板用 `launchRadius + 身体半径`；
- 伤害走技能伤害（冻住的目标照样翻倍），推开只加速度、不瞬移；
- 齐射不检查对手在哪（到点就射，空射也是节奏）；板是放射状的，命中靠角度，不是必中。

| 字段 | 类型 | 默认 | 说明 |
|---|---|---|---|
| `count` | int 1–8 | 4 | 开局槽位数 |
| `countMax` | int ≥ count，≤ 8 | = count | 长满时的槽位数 |
| `growthSeconds` | float (0,600] | 90 | 多少秒长满（按对局时间，不是施放次数） |
| `radius` | float 1–400 | 46 | 环绕半径（离身体中心） |
| `orbRadius` | float 0.5–60 | 8 | 小球判定 / 绘制半径 |
| `spinDeg` | float −720–720 | 120 | 角速度（度/秒，正 = 屏幕坐标顺时针；负数反向转） |
| `damage` | float 0–500 | 14 | 碰一次对手掉多少血 |
| `push` | float 0–600 | 140 | 碰一次沿法线推开的速度 |
| `respawn` | float 0–30 | 2.5 | 撞掉之后多久补回来（0 = 下一帧就亮） |
| `contactCooldown` | float 0–30 | 0 | > 0 时接触不消耗板，只进这么多秒冷却；0 = 老行为（碰一次就消失） |
| `launchInterval` | float 0–30 | 0 | 齐射间隔；0 = 不齐射（纯环绕） |
| `launchSpeed` | float 0–3000 | 700 | 射出去的初速 |
| `launchRange` | float 0–2000 | 380 | 最远飞多远（飞行时间 = range / speed） |
| `launchDamage` | float 0–500 | 7 | 射出去的板命中一次掉多少血 |
| `launchRadius` | float 0–60 | 12 | 射出去的板的判定半径 |

> 小球是**接触频率**最高的伤害源：贴着对手时几乎每 0.2 s 就有一颗撞上。所以 `respawn` 和 `push`
> 比 `damage` 更影响对局——`push` 大了会把对手的冲刺撞歪（对 Lancer 尤其明显），
> `respawn` 短了等于一套不间断的持续伤害。`damage` 和 `respawn` 一起动才有效。
>
> 齐射的**命中率**是几何问题：板从半径 `radius` 处沿各自角度飞出，对手在距离 `d` 处时，
> 一块板能命中的角度窗口约 `2 × asin((launchRadius + 身体半径) / d)` —— 贴脸时几乎必中，
> 远距离基本是抽奖。所以「齐射伤害」要按贴脸数值来定，别指望它稳定输出。

### 2.13 hook（钩锁 / 眩晕）

```json
"trigger": { "kind": "cooldown", "cooldown": 9.0 },
"hook": {
  "range": 720.0, "speed": 1300.0, "radius": 16.0,
  "pullAccel": 2400.0, "pullSeconds": 1.2, "pullMaxDist": 900.0,
  "damage": 17.0, "stunSeconds": 0.48,
  "damageStep": 2.0, "damageMax": 60.0, "stunStep": 0.03, "stunMax": 1.1
}
```

朝对手甩出一根带链的钩头：命中后把对手往自己这边拽，对手**撞到自己身上那一帧**结算
「眩晕 + 伤害」。命中伤害和眩晕时长都随本局成功撞中的次数成长（ADR-038）。
有 `hook` 块时 `modifiers` 可以为空。

| 字段 | 类型 | 默认 | 说明 |
|---|---|---|---|
| `range` | float (0,2000] | 720 | 钩头最远飞多远；到点没碰到就算打空 |
| `speed` | float (0,3000] | 1300 | 钩头飞行的速度（px/s）；飞行时间 = `range / speed` |
| `radius` | float (0,60] | 16 | 钩头判定半径；实际命中 = 本值 + 对手身体半径 |
| `pullAccel` | float (0,6000] | 2400 | 拽人时给对手的加速度；**恒定，不按质量缩放**（重球也拽得动） |
| `pullSeconds` | float (0,3] | 1.2 | 一次最多拽多久；到点还没撞上就松链 |
| `pullMaxDist` | float [0,3000] | 900 | 链子最长多长；对手被弹开超过它就直接断 |
| `damage` | float [0,500] | 45 | 撞上那一帧的伤害（起始值） |
| `stunSeconds` | float [0,3] | 0.7 | 眩晕时长（起始值） |
| `damageStep` | float [0,100] | 3 | 每成功撞中一次加多少伤害 |
| `damageMax` | float [0,1000] | 90 | 伤害上限 |
| `stunStep` | float [0,0.5] | 0.03 | 每成功撞中一次加多少眩晕（秒） |
| `stunMax` | float [0,5] | 1.1 | 眩晕上限 |

硬规则：

- **只能配 `trigger.kind = cooldown`**：对局内没有玩家输入（ADR-016），被动钩锁没有触发点；校验器与加载器都会拦。
  钩锁算「主动技能」，占用「每个角色最多 1 个主动」的名额。
- **飞行不追踪**：施放那一刻锁定「对手当前位置 + 速度 × 0.12」的提前量，之后走直线。
  打空是正常结果（对手转向就会躲掉）；打空只付一半代价 —— 飞行结束那一帧把**当前剩余冷却**乘 0.5
  （`SkillSystem::scaleCooldown`），不是把总冷却减半。
- **一次钩锁只打一下**：撞上就松链，不会反复结算；中途对手死亡 / 距离超过 `pullMaxDist` /
  `pullSeconds` 用完，链子直接断，不结算伤害。
- **伤害与眩晕的成长**只按「本局成功撞中的次数」算，重开一局归零（和蓄力冲刺的成长同一套口径）。
- **眩晕是独立状态**，和冰冻（`trail` 的冻住）不是一回事：
  - 眩晕期间每步把速度和外力清零（被别的球撞到仍会被挤开一点）、**不能放技能**、打断蓄力
    （放够 `interruptImmuneCasts` 的蓄力例外，和撞击同一条规则）；
  - **不吃双倍伤害**（冰冻才翻倍）；两个状态可以同时存在，先冻住再被钩中，那一帧照样翻倍；
  - 眩晕结束那一帧补一个 320 px/s 的向外速度 —— 否则会停在 0 速，碰上「低速脱困」
    2 秒后白送一次 500 弹射。
- 钩头和链子**不进物理**：不挡路、不产生撞击伤害；只有「撞上自己」那一帧改 HP
  （走 `applyDamage`，算技能伤害）。

> **实现状态**：已生效（`Match::updateHooks()` / `Match::updateStun()`）。
> `vfx` 和别的技能一样未接入，链子与钩头由 `Game` 直接画。

---

### 2.14 八个角色块（ADR-040）

这九个块一次补齐了「有伤害、但不像钩锁/火雨」的一批机制。全部走 `Match` 结算，
`modifiers` 可以为空。**主动块只能配 `trigger.kind = cooldown`**（对局内没有玩家输入，ADR-016；
唯一的例外是 ADR-044 之后的 `mine`：它也可以做成常驻被动）：

| 块 | 触发 | 一句话 |
|---|---|---|
| `siphon` | 主动 | 范围内每个对手掉血，自己按目标数回血 |
| `slam` | 主动 / 反打 | 原地前摇 → 以自己为圆心 AoE + 击退 + 自己放大一段时间；配 `on_hit` / `on_hit_by` 时无前摇、立刻炸（ADR-053） |
| `beam` | 主动 / 反打 | 前摇 → 沿瞄准方向一条长光束；路径上的灼烧带复用 `trail`；配 `on_hit` / `on_hit_by` 时无前摇、方向由引擎补（ADR-053） |
| `mine` | 主动 | 脚下埋雷；对手踩进来才点火，爆炸可连锁 |
| `boomerang` | 主动 | 飞出去再飞回来，去程/回程各结算一次 |
| `detonate` | 主动 | 引爆对手身上的毒层（毒层来自 `aura`） |
| `mark` | 主动 / 被动 | 标记最近的 N 个对手：易伤 + 减速 + 压制（ADR-045） |
| `missile` | 主动 | 在对手周围撒一圈导弹：每枚独立预警、落地伤害，**会砸到自己** |
| `aura` | 被动 | 每秒磨血 + 叠毒层 |
| `strike` | 被动 / 主动 | 在对手脚下亮预警圈，到时落雷 |
| `chaos` | 被动 | 每次撞墙 / 撞球之后，自己的速度方向随机偏一点 |

```json
"siphon":   { "radius": 200.0, "damage": 16.0, "selfHeal": 16.0 },
"slam":     { "windup": 0.8, "radius": 180.0, "damage": 25.0, "push": 240.0,
              "selfScale": 1.5, "selfScaleSeconds": 2.0 },
"beam":     { "windup": 1.2, "length": 900.0, "width": 36.0, "damage": 30.0, "push": 180.0,
              "segments": 1, "falloff": 0.6 },
"mine":     { "maxAlive": 3, "triggerRadius": 90.0, "fuse": 0.4, "blastRadius": 140.0,
              "damage": 35.0, "push": 200.0, "chainRadius": 120.0 },
"boomerang":{ "range": 500.0, "speed": 900.0, "radius": 18.0, "damage": 25.0,
              "catchBonus": 0.4, "catchRefund": 0.4 },
"aura":     { "radius": 200.0, "dps": 6.0, "stackInterval": 1.0, "stackMax": 4,
              "stackClear": 2.0 },
"detonate": { "radius": 200.0, "damagePerStack": 8.0, "maxStacks": 4 },
"strike":   { "interval": 5.0, "warnTime": 0.8, "radius": 90.0, "damage": 28.0, "follow": true },
"mark":     { "seconds": 4.0, "damageScale": 1.2, "targets": 1, "slowScale": 1.0,
              "dealtScale": 1.0 },
"missile":  { "count": 16, "spread": 3.0, "fallTime": 1.0, "radius": 90.0, "damage": 30.0,
              "selfDamageScale": 0.75, "areaRadius": 380.0, "center": "foe",
              "repelSpeed": 700.0, "repelOnce": true },
"chaos":    { "jitterDeg": 10.0, "affectWall": true, "affectBall": true }
```

| 字段 | 说明 |
|---|---|
| `siphon.radius` | 判定半径（再叠加对方身体半径）；每个命中目标各回一次 `selfHeal` |
| `slam.windup` | 前摇时长：这段时间速度清零，被撞会打断（和蓄力同一条规则，进 CD） |
| `slam.selfScale` | 放大倍率（1–2）；改的是 `Body.radius`，质量不动，到点还原 |
| `beam.length` / `width` | 线段长度 / 线宽；判定 = 点到线段距离 ≤ `width/2 + 身体半径` |
| `beam.segments` | 最多几段直线（1~6，默认 1 = 不折射）。**总长仍是 `length`**：碰到墙/障碍就按镜面拐弯，剩下的长度接着走；`1` 时也会在第一面停住，不再穿墙（ADR-046） |
| `beam.falloff` | 每拐一次的伤害倍率（`(0, 1]`，默认 0.6 → 100% / 60% / 36%）；`push` 不衰减 |
| `beam` + `trail` | 同一条光束的残留伤害：`trail` 可以写在这个光束技能里（老写法），也可以写在同角色的**被动**技能里（新写法，ADR-046）；两处都写时**被动优先**。`trail.spacing` 必须是 0，否则还会按移动铺痕 |
| `mine.maxAlive` | 同一个人同时最多几颗（超过拆最老的）；**自己踩不炸**，只认对手 |
| `mine.fuse` | 对手进入 `triggerRadius` 后多少秒爆；`chainRadius` 内的其他雷会被引燃（0.05 s 后爆） |
| `boomerang.range` | 去程最远距离（不是时间）；命中会立刻折返 |
| `boomerang.catchRefund` | 自己接回时返还的剩余冷却比例；`catchBonus` 是下一发伤害加成 |
| `boomerang` 撞障碍 | 直接消失：不返还冷却、也不给加成，也不会伤到人 |
| `aura` | 被动：每秒 `dps` 磨血；每 `stackInterval` 秒叠 1 层毒（上限 `stackMax`）；离开光环 `stackClear` 秒后毒层清零 |
| `detonate` | 每个对手按 `min(毒层, maxStacks) × damagePerStack` 结算，引爆后清空 |
| `strike.follow` | `true` = 预警圈跟着对手走（跑不掉）；`false` = 钉在亮圈的位置（能躲） |
| `strike.followSeconds` | `> 0` 时只跟这么多秒，之后预警圈钉在最后位置，对手可以在剩下的时间里跑出去（`0` = 整段预警都跟着，必砸在落脚点）。审判用 0.7 秒 |
| `strike.interval` | **只有被动款用**：自己按它循环；主动款由 `trigger.cooldown` 限频 |
| `mark.seconds` | 标记持续秒数；**`0` = 不过期**（被动款：每步重挑最近的目标，倒下自动补位） |
| `mark.targets` | 同时标几个人（1~8，默认 1）：每步取最近的 N 个存活对手，被换掉的自动摘标记 |
| `mark.damageScale` | 1.1 = 被标记者受到的非环境伤害 +10%；只放大**非环境伤害**（和冰冻同一条口径） |
| `mark.slowScale` | 被标记者**位移**的倍率（0.7 = 慢 30%）：只缩移动，不改 `vel`，撞人能量照旧 |
| `mark.dealtScale` | 被标记者打「标记者及其队友」时的伤害倍率（0.7 = 少 30%）；打第三方照常 |
| `missile.center` | 圈的圆心：`foe`（施放瞬间对手的位置）/ `self` / `midpoint`（两者中点） |
| `missile.areaRadius` | 落点圈的半径，也是「只对施法者生效的墙」的半径；被场地短边的一半夹住 |
| `missile.selfDamageScale` | 砸到自己时按 `damage × 本值` 掉血（0 = 不自伤，1 = 和对手同伤） |
| `missile.repelSpeed` | 自己第一次碰边界时被弹开的速度（沿径向，**覆盖**当前速度） |
| `missile.repelOnce` | `true` = 整个弹幕只弹一次（之后能自己进去吃自伤）；`false` = 每次进圈都弹 |
| `chaos.jitterDeg` | 每次碰撞后速度方向偏移的幅度（度，±）；只改方向，不改速度大小 |
| `chaos.affectWall` / `affectBall` | 分别开关「撞墙」和「撞球」两条触发路径 |

硬规则：

- 主动块（`siphon` / `slam` / `beam` / `mine` / `boomerang` / `detonate` / `missile`，
  以及 §2.15 的 `vessel`）算「主动技能」，占「每个角色最多 1 个主动」的名额；
  `aura` / `strike` / `pack` / `chaos` 是常驻被动，不占名额。
  例外：配 `on_hit` / `on_hit_by` 的 `slam` / `beam` 按触发方式算**被动**，不占名额（ADR-053）。
- **`mine` 和 `mark` 是例外**：两者都能配 `cooldown`，也能配 `passive`
  （`mine` = 定时自动埋，ADR-044；`mark` = 常驻标人、每步重挑最近 N 个，ADR-045）。
  `strike` 反过来也能做成主动（配 `cooldown`）：`judgment` 就是这么用的。
  `chaos` 只能配 `passive`，`missile` 只能配 `cooldown`。
- **`slam` / `beam` 也能配 `on_hit` / `on_hit_by`**（ADR-053，做「挨打反打」）：
  事件触发没有前摇流程，所以这两种必须 `windup = 0`，会被校验器拦下。
  光束在这种写法下由引擎按当前对手位置补方向（`Event` 里没有对手）。
- **伤害归属**：`applyDamage(..., sourceBodyId)` 多了一个可选的「谁打的」。吸血只认带归属的伤害；
  撞击 / 缩圈 / 随机事件没有归属，不会给吸血供血。
- 毒层挂在**受害者**身上，不区分来源：两个疫医同时贴脸会各叠各的，层数共享同一个上限。
- `strike` 的预警圈是**画出来给观众看的**；判定只看 `warnTime` 结束那一帧的圆，和圈的颜色无关。
- 地雷 / 回旋镖 / 光束 / 导弹都**不进物理**：不挡路、不产生撞击伤害，只按「圆 / 线段 + 身体半径」结算。
- 导弹的圈对外人没有物理效果；它只对**施法者**是一道墙，而且默认只弹一次（`repelOnce`）。
  自伤算环境伤害：不计连击、不吃冰冻 / 定罪倍率、也不给吸血供血。

### 2.15 血管 `vessel` + 血包 `pack`（ADR-042）

```json
"vessel": { "castRange": 300.0, "speed": 1300.0, "radius": 16.0,
            "duration": 2.5, "damage": 18.0, "selfHeal": 9.0 },
"pack":   { "ratio": 0.5, "maxAlive": 4, "life": 30.0, "selfLock": 2.0 }
```

| 字段 | 说明 |
|---|---|
| `vessel.castRange` | 施放门槛 + 射程：**这个范围内有活着的对手才发**，没人就原地等（不进冷却）；血管头最远飞这么远 |
| `vessel.speed` / `radius` | 血管头飞行速度 / 判定半径（再叠加对手身体半径） |
| `vessel.duration` | 连住多久，也是「吸完一根」的时长 |
| `vessel.damage` / `selfHeal` | 整根吸完的总伤害 / 总回血，按步均摊；**只连 1 个目标**，不随人数翻倍 |
| `pack.ratio` | 「实际吸到的血 × 本值」留在被吸者脚下变成血包（0~1） |
| `pack.maxAlive` | 场上同时最多几个（1~8，超了拆最老的） |
| `pack.life` | 落地多少秒消失（0 = 永不消失） |
| `pack.selfLock` | 生成它的那具身体多少秒内捡不了自己的包（队友不受限） |

硬规则：

- `vessel` 是主动块，占「每个角色最多 1 个主动」，**只能配 `trigger.kind = cooldown`**。
- `pack` 是被动块（挂在 `blood-debt` 这类技能上），不占主动名额；`modifiers` 可以为空。
- 连接期间两球**互相透明**（不碰撞、不发 `Hit`、没有撞击伤害），由 `World::ignorePair()` 实现；
  血管吸完 / 一方阵亡时解除。
- 「实际吸到的血」按被吸者真正掉的 HP 算：护盾吃掉、无敌吞掉的部分**不算**，所以打无敌目标只回血、不掉包。
- 血包只有**同队**能捡；健康时捡会把超出上限的部分丢掉（`hp` 钳在 `maxHp`）。

### 2.16 四个新原语：状态层 / 危险物 / 铺场 / 形态（ADR-047~050）

```json
"status": {
  "stackMax": 6, "stackDot": 1.2, "regrowSeconds": 3.0,
  "slowSeconds": 1.2, "slowScale": 0.6,
  "overflow": { "baseRadius": 40.0, "radiusPerStack": 20.0,
                "life": 6.0, "dps": 2.5, "slowScale": 0.85 }
},
"hazardOnCast": [
  { "solid": true,  "radius": 22.0, "life": 8.0, "maxAlive": 3,
    "contactDamage": 6.0, "hitsToBreak": 3, "group": 1 },
  { "solid": false, "radius": 215.0, "life": 6.0, "maxAlive": 4,
    "dps": 5.0, "slowScale": 0.85, "group": 2 }
],
"hazardOnWall": [
  { "solid": true, "radius": 22.0, "life": 8.0, "maxAlive": 3,
    "contactDamage": 6.0, "hitsToBreak": 3, "group": 1 }
],
"patch": { "interval": 4.0, "radius": 26.0, "damage": 4.0, "slowScale": 0.7, "slowSeconds": 1.0 },
"stance": { "range": 250.0, "tickSeconds": 0.5, "damage": 9.0, "touchSlack": 12.0 }
```

**`status`（状态层）** 挂在「叠毒的那个技能」上（通常是带 `aura` 的被动）。有它之后毒层
不再只是引爆的弹药：每层自己烧、中毒期间自己增殖、余毒散掉时按层数留一片毒雾、
引爆时满层再补一次减速。

| 字段 | 说明 |
|---|---|
| `stackMax` | 有效层数上限，同时是「满层」判定线；光环叠层与自我增殖都按它封顶 |
| `stackDot` | 每层每秒伤害（叠加在 `aura.dps` 之上，不计连击） |
| `regrowSeconds` | 中毒期间每多少秒自己再长 1 层（0 = 不增殖） |
| `slowSeconds` / `slowScale` | 引爆时**层数到达上限**才触发：减速时长 / 速度倍率 |
| `overflow.*` | 层数清零那一刻在受害者位置留一片区域：`baseRadius + radiusPerStack × 层数`、寿命、每秒伤害、减速倍率 |

**`hazardOnCast` / `hazardOnWall`（危险物）** 是同一个 `HazardSpec` 的数组：前者在主动技能
施放那一步生成，后者在**撞到竞技场边界**时生成（撞障碍物 / 撞石柱不算）。

| 字段 | 说明 |
|---|---|
| `solid` | `true` = 石柱：进物理、真的挡球；`false` = 碎石带 / 毒雾：只判伤害与减速 |
| `count` / `ringRadius` | 一次生成几个；以生成点为圆心、`ringRadius` 为半径均分 |
| `radius` / `life` | 半径 / 寿命（0 = 不消失） |
| `maxAlive` | 同一 `group` 同时最多几个，超了拆最老的 |
| `group` | 名额分组：留空 = 按数组序号分组；两个数组写同一个值就共用名额（巨像的石柱） |
| `dps` / `slowScale` | 仅 `solid: false`：区域内每秒伤害 / 速度倍率（只缩位移） |
| `contactDamage` / `hitsToBreak` | 仅 `solid: true`：对手撞上掉多少血 / 撞几次碎（0 = 撞不碎） |

**`patch`（铺场）** 每隔 `interval` 秒在自己脚下钉一个地面物：对手碰到掉 `damage` + 减速，
**并且这一根随即被碾掉**；自己踩不消、也不掉血。不设总量上限、不设寿命（限制在伤害低）。

**`stance`（形态）** 与最近对手距离 ≤ `range` 时自动进入：每 `tickSeconds` 对贴住的目标
（距离 ≤ 双方半径和 + `touchSlack`）结算一次 `damage`；拉开距离立刻退出，无冷却、无代价。

硬规则：

- 四个块都**不占主动技能名额**（只有 `hazardOnCast` 必须挂在主动技能上，因为它由施放触发）。
- 所有新区域 / 铺场对**同队无害**；石柱是物理，挡人不分敌我，但接触伤害只打对手。
- 石柱进了 `Arena` 的运行时障碍表：缩圈把它围到场外时**直接删掉**，不触发压碎爆伤
  （`Obstacle.dynamic = true` 就是给这条用的）。
- 减速走统一通道（`Fighter.statusSlowLeft/scale`）：与定罪标记取更狠的那个，只缩位移、
  不改 `vel`，撞人时仍按真实速度结算。
- `hazardOnWall` 只认**场地四壁**：事件里的位置是球心，判定时按「球心离边界 ≤ 半径 + 8」算。

---

## 3. maps/<id>/map.json

主菜单「查看地图」会按这份数据**实时画缩略图**：`size`（场地框）、`theme.bgColor` / `wallColor`、
`obstacles`（rect / circle）、`shrink.minInset`（缩到底的范围框，缩成一条线时不画）。
改这些字段缩略图自动跟上；**新增障碍形状要同时改两处**：`game/Game.cpp` 画场地的分支和 `game/Menu.cpp`
的 `drawMapThumb`，否则缩略图里那类障碍不显示。

> 2026-11-16 起地图里**没有 `spawns` 字段**了：出生点由引擎在开局随机生成（见下面「出生点怎么生成」）。

```json
{
  "format": 1,
  "id": "duel-basic",
  "name": { "en": "Basic Duel", "zh": "基础场地" },
  "size": [1280, 720],
  "theme": { "bgColor": [16, 17, 24, 255], "wallColor": [90, 120, 255, 255], "wallThickness": 6 },
  "obstacles": [
    { "shape": "rect", "pos": [640, 140], "size": [260, 24], "restitution": 0.9 },
    { "shape": "circle", "pos": [640, 580], "radius": 40, "restitution": 1.0 }
  ],
  "physics": {
    "wallRestitution": 0.98, "bounceJitterDeg": 1.5, "maxSpeed": 1800,
    "damageScale": 0.0, "refSpeed": 400,
    "escape": { "speed": 120.0, "seconds": 2.0, "boost": 500.0, "cooldown": 5.0 }
  },
  "shrink": { "firstAt": 25.0, "interval": 10.0, "step": 0.10, "minInset": 1.0, "warnTime": 1.0, "animTime": 1.5, "damagePerSec": 4.0, "lullTrigger": 60.0 },
  "seed": 20261124
}
```

| 字段 | 类型 | 必填 | 约束 | 说明 |
|---|---|---|---|---|
| `size` | int[2] | ✔ | 640–3840 × 480–2160 | 场地原始尺寸 = 窗口尺寸 |
| `spawnMinDistanceRatio` | float | ✘ | 0.05–0.9，默认 0.25 | 随机出生的两球最小间距 = 场地短边 × 这个比例 |
| `obstacles[]` | object[] | ✘ | 0–12 个 | 静态障碍 |
| `obstacles[].shape` | string | ✔ | `rect` / `circle` | — |
| `physics.wallRestitution` | float | ✘ | 0–1，默认 0.98 | 墙的弹性 |
| `physics.bounceJitterDeg` | float | ✘ | 0–5，默认 1.5 | 防僵局 L1 |
| `physics.damageScale` | float | ✘ | 0–10，默认 1.0 | 碰撞伤害倍率；**0 = 关掉碰撞伤害**（只靠技能） |
| `physics.escape.speed` | float | ✘ | 0–1200，默认 120 | 低速脱困：速度低于它开始计时（对所有球通用） |
| `physics.escape.seconds` | float | ✘ | 0–30，默认 2 | 连续低速满多少秒才弹（0 = 关掉这个机制） |
| `physics.escape.boost` | float | ✘ | 0–5000，默认 500 | 弹出后的速度（沿当前方向；几乎停住时朝远离对手） |
| `physics.escape.cooldown` | float | ✘ | 0–60，默认 5 | 用完之后多久恢复（HUD 白点灭 = 冷却中） |
| `shrink.firstAt` | float | ✘ | 5–300，默认 25 | 第一次缩圈的绝对时间 |
| `shrink.interval` | float | ✘ | 3–120，默认 12 | 之后每隔多久一档 |
| `shrink.step` | float | ✘ | 0.01–0.2，默认 0.08 | 每档内缩比例（相对原尺寸） |
| `shrink.minInset` | float | ✘ | 0–1，默认 0.40 | 缩到多少停；`1` = 缩到 0，场地消失即结算 |
| `shrink.damagePerSec` | float | ✘ | 0–50，默认 4 | 压到球的持续伤害；**未实现**（目前只推回，不持续扣血，见 ADR-010 / STATUS） |
| `shrink.lullTrigger` | float | ✘ | 0–60，默认 8 | 静默超过它就提前缩 |
| `crush` | object | ✘ | 见 §3.2 | 缩圈压碎障碍时的爆伤；不写 = 关闭 |
| `hazards[]` | array | ✘ | 0–8 条，见 §3.1 | 随机事件模板；**不写 = 整套继承 `content/hazards/default.json`**，写空数组 = 主动关掉所有事件 |
| `seed` | int | ✘ | 任意 | `--headless` / `--screenshot` 用地图的 `seed`（没有就用固定 `20261124`，同一份内容每次都是同一局）；**手动开局不传 `--seed` 时用时钟**，所以每局事件位置都不同 |

> **出生点怎么生成**（`Match::setup`，2026-11-16 起）：地图只管场地 / 障碍 / 缩圈，出生点是运行时行为。
> 2 球时在场地内随机撒两个点（拒绝采样，最多 20 次）：可落点 = 场地内缩「墙厚 + 最大球半径 + 8 px」，
> 且离障碍 ≥ 30 px；两点中心距必须 ≥ `短边 × spawnMinDistanceRatio`。20 次都不成就退回 8×8 网格扫描，
> 再不成用可用区域的对角两端并打一行 `warn`。朝向一律**指向场地中心**再随机偏 **±30°**。
> 3 球以上沿内圈均分（纯随机在小场地摆不下 8 个），起始角随机。抽样用独立 `Rng`（种子取自本局随机源），
> 所以 `--seed` 决定出生位置，而抽样本身不消耗物理/技能那条流。
> 加载期只拦「场地放不下」：可用区域的对角线必须够最小间距（球半径按全体角色最大值算）。

> 一个「只解析、不生效」的字段：`theme.bgTexture`（背景目前只有 `bgColor`，图不会加载）。
> 写它不会报错，但也不会有任何效果。

> **地图编辑器写出来的图**（ADR-017）只用本节这些字段：`size` 是 960×540 / 1280×720 / 1920×1080
> 三档之一，`theme` 只写 `bgColor` / `wallColor` / `wallThickness`，`obstacles` 只有**轴对齐**的
> `rect` 与 `circle`，`shrink` 来自「尺寸 × 节奏」预设表。文件落在 `content/maps/custom-N/`，
> `id` 与显示名（`Custom Map N` / `自定地图 N`）自动生成——手改 `id` 会和目录名对不上，
> `validate_content.ps1` 会拦。编辑器**不产生也不保存出生点**：手写进旧 `map.json` 的 `spawns`
> 会在保存时被丢掉（`spawnMinDistanceRatio` 仍保留），出生点一律走运行时的随机生成。

### 3.1 hazards（随机事件模板）

> 实现状态：**已生效**（`match/HazardSystem`，ADR-023 / 058 / 059）。九种 `kind` 都能跑：
> `zone_damage`（炮击）/ `zone_slow`（泥沼）/ `portal`（传送门）/ `pickup`（拾取）/
> `launcher`（弹射板）/ `spike`（地刺）/ `block`（可破坏掩体）/ `meteor`（无主陨石雨）/
> `swap`（位置互换）。后三种是**一次性事件**：不吃 `warnTime` / `maxAlive`，生成那一步就结算。
>
> **默认表**：`content/hazards/default.json` 是全局默认事件表。地图的 `map.json` **没写**
> `hazards` 字段时整套继承它——包括编辑器新建的地图，所以「新地图也有随机事件」不需要
> 每张图抄一份（ADR-027）。地图写了就整体覆盖，写 `"hazards": []` 就是主动关掉。
>
> **整局数量 / 间隔**不写在内容里：都是运行时设置（`HazardSettings`，游戏主菜单 → SETTINGS → EVENTS 页签可调，
> 存在 `%LOCALAPPDATA%\OrbDuel\events.json`）。`maxPerMatch = 0` 且 `intervalSec = 0` 时按各条
> 模板自己的 `firstAt` / `interval` 刷，和加设置之前完全一样（见 §3.1 末尾）。

位置**不写进数据**——运行时才抽。抽样用一条**独立的 `Rng`**，种子从本局随机源派生
（所以 `--seed` 也决定位置），但抽样本身不吃物理/技能那条流：同 seed 每局位置一致，
`--headless` 回归也可复现。

```json
"hazards": [
  { "kind": "zone_damage", "firstAt": 7, "interval": 10, "warnTime": 1.1,
    "activeTime": 0.35, "radius": 110, "value": 18, "push": 320 },
  { "kind": "zone_slow", "firstAt": 10, "interval": 12, "radius": 130, "factor": 0.45 },
  { "kind": "portal", "firstAt": 20, "interval": 15, "radius": 70,
    "pairDist": 340, "activeTime": 3, "portalGuard": 0.8 },
  { "kind": "launcher", "firstAt": 9, "interval": 14, "radius": 44,
    "activeTime": 18, "speed": 820 },
  { "kind": "launcher", "firstAt": 21, "radius": 44, "speed": 780, "angle": 205 },
  { "kind": "pickup", "op": "heal", "firstAt": 8, "interval": 10,
    "radius": 36, "activeTime": 2.5, "value": 30 },
  { "kind": "pickup", "op": "bounce_boost", "firstAt": 24, "radius": 30,
    "value": 0.12, "duration": 5 },
  { "kind": "spike", "firstAt": 12, "interval": 14, "radius": 26,
    "length": 150, "value": 5, "activeTime": 6 }
]
```

| 字段 | 类型 | 默认 | 说明 |
|---|---|---|---|
| `enabled` | bool | `true` | **内容级开关**：`false` = 这条彻底不生成（设置页将来按它逐条开关） |
| `kind` | string | `zone_damage` | `zone_damage` / `zone_slow` / `portal` / `pickup` / `launcher` / `spike` / `block` / `meteor` / `swap` |
| `firstAt` | float | 12 | 第一次出现的对局时间（0–600） |
| `interval` | float | 0 | 之后每隔多久再出一次（0–120）；`0` = 只出一次 |
| `maxAlive` | int | 1 | 同时最多存在几个（1–8）；`interval` 比存活时间短时会叠加 |
| `warnTime` | float | 1.5 | 预警时长：只画轮廓、不生效（0.1–8） |
| `activeTime` | float | 2.0 | 生效 / 存在时长（0.2–30）。`zone_damage` 例外：伤害只在落地那一帧结算一次，剩下的时间只用来演冲击波 |
| `radius` | float | 90 | 圆半径（20–600）；`launcher` 建议 ≤ 120 |
| `value` | float | 0 | `zone_damage`：落地**一次**的伤害；`pickup`：数值（回血量 / 护盾点数 / 额外恢复系数） |
| `factor` | float | 0.6 | **仅 zone_slow**：区域内每秒把速度缩到这个比例（必须在 0 和 1 之间） |
| `op` | string | `heal` | **仅 pickup**：复用的 `modifiers[].op`（见 §2.2） |
| `duration` | float | 0 | **仅 pickup**：`bounce_boost` 必需且 > 0；立刻结算的 op 忽略它 |
| `pairDist` | float | 320 | **仅 portal**：两个门的间距（必须 ≥ 2 × `radius`） |
| `minPlayerDist` | float | 120 | 生成时离球至少多远（防止脸贴脸） |
| `portalGuard` | float | 0.8 | **仅 portal**：传完之后的免疫时长 |
| `angle` | float | 不写 | **仅 launcher**：弹射方向（度，`0` = +X，屏幕坐标顺时针，即 90 = 向下）。**不写 = 生成时朝场地中心** |
| `speed` | float | 760 | **仅 launcher**：弹飞速度（**覆盖**当前速度；物理侧仍按 `physics.maxSpeed` 限幅） |
| `push` | float | 0 | **仅 zone_damage**：砸中时沿「远离落点」方向的击退速度 |
| `length` | float | 140 | **仅 spike**：沿墙铺开多长（20–600）；只是**画**的长度，判定仍用 `radius`。**仅 block（长条）**：长边 |
| `width` | float | 0 | **仅 block**：`0` = 圆形掩体（半径用 `radius`）；`> 0` = 长条的短边 |
| `hp` | float | 100 | **仅 block**：总血量，撞击伤害 = 撞击速度 × `impactScale`；`0` 在加载器里变成「撞不碎」 |
| `impactScale` | float | 0.06 | **仅 block**：每 1 px/s 撞击速度扣多少血 |
| `count` | int | 6 | **仅 meteor**：一轮撒几颗火球（1–40） |
| `fallTime` | float | 1.1 | **仅 meteor**：每颗从出现到落地的秒数（也是预警时长） |

**硬规则**（`validate_content.ps1` 和加载器都会拦 kind / op 写错，数值范围只有校验器查）：

- 生成点必须**完整在当前场地内**、不压障碍、离活着的球 ≥ `minPlayerDist + 半径和`。
  抽 48 次都不行就**跳过这一拍**（缩圈缩到后期这是常态，不是 bug）。
  所以 `radius` 别超过场地短边的一半减球半径 —— 太大了根本放不下，事件等于没配。
- 事件都有预警期：`Warning` 期间不掉血、不减速、不传送、不能拾取、不弹射。三类一次性事件（`block` / `meteor` / `swap`）**没有预警**：它们生成那一步就结算（陨石自己有下落预警）。
- `zone_damage`（炮击）：预警结束后**落地砸一次**——圈内的球吃 `value` 伤害（走
  `Match::applyDamage(..., countsForCombo = false)`，**不计连击**），并沿「远离落点」方向被推
  `push`；`activeTime` 剩下的时间不再结算，只留给画面演冲击波（用 `fired` 标记，8x 倍速下也
  只结算一次）。正好站在落点上时击退方向是随机的（避免零向量）。
- `zone_slow` 每步把速度乘 `1 − (1 − factor) × dt`，**速度低于 80 px/s 就停止减速**（否则球会粘死在泥里）；
  `portal` 只改 `Body.pos`（并清 `force`），不动速度；
  `launcher`（弹射板）**覆盖**球的速度为 `speed`、方向 = `angle`（不写角度则生成时朝场地中心算一次）；
  同一个球必须「离开板子再进来」才触发第二次，所以停在板上不会被每帧弹飞，但存续期间可以先后
  弹到两个球；
  `pickup` 复用的 op 里目前 **`heal` / `shield` / `add_speed` / `bounce_boost` / `cooldown_reset` 生效**，
  其余 5 个只解析（日志提示一次）。
- `bounce_boost` 只影响**吃到糖的那个球**的墙反弹（`min(1, wallRestitution + value)`），不影响球-球碰撞；
  它需要改 `Body.wallBounceBoost`，`match` 每步写、到点清零。
- `cooldown_reset` 把该角色**所有主动技能**的冷却清零，下一帧就会重放。
- `portal` 只在「从门外刚走进来」那一下触发，`portalGuard` 是第二道保险——
  只有 guard 的话，停在门口不动的球会被两门无限来回弹。
  `pairDist` 是**愿望值**：场地缩到放不下这么远时，出口先退到 70%、再退到 45% 去找，
  仍然找不到才放弃整对门（否则缩圈之后传送门会再也不出现）。
  `default.json` 里写的是 640（半张 1280 宽），比原来的 380 传得远。
- `spike`（地刺）**生在场地边上**（四条边之一，沿墙铺 `length` 长），不按 `radius` 在场地里
  随机放。判定圆正好和墙相切，所以贴着墙跑的球一定会蹭到；扎到一次扣 `value`（**固定值**，
  不吃 `physics.damageScale`，也不会被冰冻翻倍 —— 走 `DamageSource::Environment`），
  然后整排刺消失（一次性）。`radius` 别超过 80（校验器会拦），否则一面墙全是刺。
- `block`（可破坏掩体）：落在场地里当**真障碍**（挡住球、能被缩圈压掉），带 `hp`。球撞它按
  **撞击速度 × `impactScale`** 掉血，炮击的爆炸圈和陨石落点也各扣一份；血量归零就碎（发
  `ObstacleCrushed`，有灰尘和音效）。`width = 0` 是半径 `radius` 的圆，`width > 0` 是
  `length × width` 的长条。`owner` 是 -1：不属于任何球，谁撞谁出力，没有队友豁免。
- `meteor`（无主陨石雨）：撒 `count` 颗火球、`fallTime` 秒后落地，砸中谁算谁（环境伤害，
  没有队友 / 自伤豁免），落点允许压在障碍上（火球从天上掉）。`activeTime` 当「摊开时长」用，
  写 0 就是全部同一帧砸下。
- `swap`（位置互换）：活着的球位置**轮转**一圈，速度不动（换速度会凭空造出高速对撞）。
  只有 1 个活球时不触发。落点按当前场地边界夹紧，缩圈后期也安全。
- 每局还会从「你开着的 kind」里**随机关掉** 0–3 类（`HazardSettings::randomOffKinds`，至少留 2 类），
  所以同一套内容每局的组合都不一样；实际关掉了哪几类写在日志里（`hazard kind off this match`）。
  每一拍的间隔还会抖 ±25%，不再像节拍器。
- 按 kind 的群开关在运行时：`HazardSystem::setKindEnabled(kind, bool)`（等价于改
  `HazardSettings::kindEnabled`）；单条开关是 `enabled`。两层都关掉才算真关。
  主菜单 → SETTINGS → EVENTS 页签就是这两个开关的 UI。拾取物另外按 `op` 拆成四个细分开关
  （回血 / 护盾 / 减 CD / 反弹糖，`HazardSettings::pickupEnabled[4]`），不想让回血刷得太勤
  只关那一个就行，不用整套 `pickup` 关掉。
- **整局名额**：`HazardSettings::maxPerMatch > 0` 时，整局只生成这么多个（所有 kind 共用）；
  第一次出现在「启用模板里最早的 `firstAt`」，之后每次从开着的 kind 里**均匀抽**一条，
  再用这条模板的 `interval` 决定下一拍（`interval = 0` 时兜底 12 秒）。
  抽不到合法位置不占名额（1 秒后重试）。`maxPerMatch = 0` = 不限，回到逐条时间轴。
- **间隔**：`HazardSettings::intervalSec > 0` 时改用固定拍距 —— 每 `intervalSec` 秒生成一个，
  不再看抽到的那条模板的 `interval`（`firstAt` 仍决定第一次出现）。它和名额正交：
  名额管「整局几个」，间隔管「多久一个」；名额 0 + 间隔 > 0 = 只受间隔限制、整局一直刷。
  两个都 0 才是原来的逐模板时间轴。

### 3.2 crush（缩圈压碎障碍的爆伤）

不写这个块 = 关闭，老地图行为不变。

```json
"crush": { "enabled": true, "radius": 110, "damage": 22 }
```

| 字段 | 说明 |
|---|---|
| `enabled` | 关掉就只是障碍消失、不炸 |
| `radius` | 爆炸半径（20–600） |
| `damage` | **圆心处**的伤害；按距离线性衰减到 0 |

**硬规则**：障碍被缩圈压出边界时，以它**原来的位置**为圆心结算一次范围伤害，
走 `applyDamage(..., countsForCombo = false)`（环境伤害、不计连击）。
`Arena::update()` 返回被压碎障碍的副本（带 id 与位置），`Game` 转成 `ObstacleCrushed` 事件，
`Match::onEvent()` 接住才结算。

> 时机取决于缩圈节奏：`duel-basic` 的两个障碍分别在第 1 档和第 3 档被压碎（约 25 s / 45 s），
> 一局若在 30 s 内结束就只会看到一次。想早点看到就把障碍摆得贴墙一点。



---

## 4. betting/economy.json

竞猜模式的数值（ADR-062，设计稿 §4）：改数值不用改代码。加载器缺这个文件会退回内置默认值，
但 `validate_content.ps1` 把「缺失 / 越界」当 error。

```json
{
  "format": 1,
  "startingCash": 1000,
  "minStake": 10,
  "maxStake": 200,
  "vig": 0.05,
  "reopenPrice": 5,
  "intelPrice": { "open": 0, "hidden": 30, "preview": 80 },
  "window1At": 15.0,
  "windowSeconds": 5.0
}
```

| 字段 | 类型 | 必填 | 约束 | 说明 |
|---|---|---|---|---|
| `format` | int | ✔ | 必须为 1 | 格式版本 |
| `startingCash` | float | ✔ | 1–10000000 | 初始资金 |
| `minStake` | float | ✔ | 1–1000000 | 单注下限 |
| `maxStake` | float | ✔ | 1–1000000，且 ≥ `minStake` | 单注上限 |
| `vig` | float | ✔ | 0–0.5 | 抽水；赔率 `1 / (p × (1 + vig))` |
| `reopenPrice` | float | ✔ | 0–100000 | 赛中「开眼」一次的价格 |
| `intelPrice.open` | float | ✔ | 0–100000 | 情报第一档（公开，免费） |
| `intelPrice.hidden` | float | ✔ | 0–100000 | 第二档：隐藏修正 |
| `intelPrice.preview` | float | ✔ | 0–100000 | 第三档：赛中预告 |
| `window1At` | float | ✔ | 0–600 | 第一个加注窗口开始（秒） |
| `windowSeconds` | float | ✔ | 0.1–60 | 窗口时长 |

**故意不写的字段**：

- `insurancePremium`：它是按赔率算出来的派生值（设计稿 §6），不是常数；
- `kHp` / `kTime` / `expectedSeconds`：阶段 1 还在 `OddsParams` 的默认值里，等需要调参时再进这份文件。

---

## 5. 校验：两套规则 + 一份 schema

**`content/schema/*.json` 只是编辑器提示，没有任何脚本读取它**——schema 过了不等于内容没问题。

真正会拦内容的是两处：

| 检查 | `tools/validate_content.ps1` | 游戏加载（`ContentLoader`） |
|---|---|---|
| JSON 语法 | error | error（退出码 3） |
| `format == 1` | error | 不查（只赋值） |
| `id` 与目录/文件名一致 | error | 不查 |
| 角色引用的技能存在 | error | error |
| 每个角色最多 1 个主动技能 | error | error |
| 未知的 kind / op / curve / vfx.type / vfx.on | error | error |
| `hazards[]` 的 `kind` / `op` | error | error |
| `hazards[]` 的数值范围（radius / warnTime / factor / pairDist …） | error | 不查（解析时只保默认值） |
| `crush` 的 `radius` / `damage` | error | 不查 |
| 数值范围（radius 6–120、size 640–3840 × 480–2160 等） | error | 部分（如 `radius < 6`） |
| 场地放不下随机出生点（可用区域对角线 < 最小间距） | error | error |
| `characters/` 或 `maps/` 为空 | error | error |
| 数组元素类型错（如 `"pos": ["a","b"]`） | 可能漏（依赖 PowerShell 强转） | warn + 退回默认值，不崩 |
| 未知字段 / 贴图与 `bgTexture` 是否存在 / `radius < min(size)/4` / 障碍在场地内 | **未实现** | **未实现** |

退出码：`validate_content.ps1` 0 = 通过（可有 warning）/ 1 = 有 error / 2 = 路径不对；游戏加载失败一律 3。

已知差异：类型错目前只在游戏侧 warning、不拦（是否升级见 `docs/STATUS.md` 已知缺口）。

输出示例：

```
[error] characters/lancer: hitbox.radius 太小
[error] characters/lancer: 引用了不存在的技能: nope
[ok   ] 3 characters, 7 skills, 1 maps
```

---

## 6. 命名约定

- 文件名全小写，连字符分隔：`slow-field.json`，不要 `SlowField.json`。
- 技能 id 与文件名一致；角色 id 与文件夹名一致。
- 一个技能只做一件事；"冲刺 + 回血"拆成两个技能，组合靠角色携带。
