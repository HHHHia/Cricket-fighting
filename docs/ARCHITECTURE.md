# 架构 / Architecture

> 本文是工程的事实来源。改结构先改这里，再改代码。

## 0. 一句话

**引擎只认「实体 + 修饰器 + 事件」；角色、技能、地图是外部数据包；表现层只订阅事件。**

这条线同时解决三件事：
1. 「技能特效怎么覆盖到角色身上」→ 不覆盖，靠事件广播，特效层独立绘制；
2. 可发布性：内容包让游戏能持续加角色、技能、地图，而不改引擎；
3. 单人维护（AI 协作）→ 模块边界即改动边界，公共接口先冻结，谁改都不至于踩到别处。

## 1. 硬约束

| 约束 | 来源 | 后果 |
|---|---|---|
| 单人维护、没有截止日期 | 个人项目 | 不做 ECS、不做插件 DLL、不做脚本引擎；宁可少功能，也要少维护面 |
| 对局中没有玩家输入 | 产品定位（ADR-016，ADR-062 补充） | 对局必须自己打得起来；玩家只在局外下注 / 买情报，不碰球的物理 |
| 要做到「别人下载就能玩」 | 发布目标 | 依赖全部离线预编译进仓库，一键脚本 |
| 打算开源、给别人看 | 展示目标 | 素材必须 CC0，文档中英双语 |
| 演示要 1 分钟能看懂 | 可玩性目标 | 必须一键跑起来；热重载是演示动作，**还没接**（见 `STATUS.md`） |

## 2. 分层

```
┌───────────────────────────────────────────────┐
│ game      装配、主循环、输入、场景切换          │  ← 唯一知道"这是一局游戏"的地方
├──────────────────────┬────────────────────────┤
│ editor   地图编辑器    │ io       用户偏好落盘  │
├──────────────────────┼────────────────────────┤
│ match     HP、伤害、连击、技能冷却、缩圈、防僵局 │  ← 规则层，不画东西
├──────────────────────┼────────────────────────┤
│ physics               │ render                 │
│ 圆体、弹性碰撞、场地   │ SDL2 封装、精灵、粒子   │
│                       │ ui/ 控件、文案、玻璃卡  │
├──────────────────────┼────────────────────────┤
│ content   JSON 模型、加载、校验、热重载          │
├──────────────────────┼────────────────────────┤
│ core      Vec2/Rect、固定步长时钟、RNG、事件总线 │
└──────────────────────┴────────────────────────┘
                       audio：SDL2_mixer 音效 + BGM（只依赖 core）
```

**依赖只能向下。** 反向依赖一律视为设计错误。

- `physics` 不认识 HP、技能、贴图。它只知道圆、速度、质量、恢复系数。
- `content` 不认识 SDL2，也不认识 `Body`；它产出纯数据。
- `match` 负责把 `CharacterDef` 「翻译」成 `Body` + `Fighter`。
- `render` 不推进物理、不改状态，只读。`render/ui/` 是菜单和编辑器共用的控件工具箱（私有头，不进 `include/`）。
- `editor` 只改内存里的 `MapDraft`，落盘走 `content/MapWriter`；不推进时钟、不认识对局规则（ADR-035）。
- `io` 只管「读 / 写用户偏好文件」；文件坏了退回默认、写不进去只记日志，不挡启动（ADR-035）。
- `audio` 和 `render` 一样是表现层：只吃事件总线，不认识 `Match` / 内容规则；没声卡时整层降级为静音（ADR-041）。

## 3. 一帧的生命周期

```
frame(frameSeconds)
 ├─ hit-stop 计时：> 0 时本帧冻结（不喂 Clock、不跑步，也不丢时间）
 ├─ Clock.tick(frameSeconds)            # 累加，算出这一帧要跑几个固定步
 ├─ 重复 N 次（N ≤ 16）:
 │   ├─ （无输入采样：对局内零输入，ADR-016；Input.hpp 只是预留；下注在局外）
 │   ├─ Match.update(dt)                # 技能冷却、连击计时、HP
 │   ├─ StallGuard.update(dt)           # 静默计时 → 可能施加微弱吸引
 │   ├─ World.step(dt)                  # 积分 → 碰撞检测 → 碰撞响应 → 产生事件
 │   ├─ Zone.update(dt)                 # 缩圈计时、Arena 插值、障碍碎裂
 │   ├─ EventBus.dispatch()             # 统一派发本步产生的事件
 │   └─ Match.onEvent(e) / Fx / Audio 的事件订阅 # 结算伤害、播特效、出声
 ├─ Audio.setBgm(按当前屏幕)             # 幂等：菜单曲 / 对局曲 / 静音
 ├─ Renderer.beginFrame()
 ├─ 画背景 → 障碍 → 球 → 粒子 → HUD（调试层未实现）
 └─ Renderer.endFrame()
```

要点：
- **事件在步末统一派发**，物理过程中不回调，避免重入（见 ADR-004）。
- 物理步长恒定 `1/120 s`；一帧最多补 16 步（`Clock` 的 `maxSteps`，8x 倍速的余量），超了直接丢时间，避免「死亡螺旋」。
- 渲染用 `Clock.alpha()` 做插值（可选，先不做也不影响正确性）。
- hit-stop 的时长由 `Fx` 给出（`consumeHitStop()` 返回秒数），`game` 用**真实秒**计时并冻结物理；不要用负的 `Clock::tick`（它直接丢掉非正数）。
- 截图必须在 `Renderer::endFrame()`（`SDL_RenderPresent`）**之前**读 backbuffer，放循环末尾会读到下一帧。
- **主菜单是另一条帧路径**：在菜单里整段物理都不跑，只调 `Menu.update()` + `Menu.draw()`；`Clock` 不推进，菜单停留时间不算进对局（见 `MODULE_CONTRACTS/game.md` 不变量 6）。

## 4. 内容包

```
content/
  characters/<id>/character.json   + skin.png
  skills/<id>.json                  # 全局技能库，角色按 id 引用
  maps/<id>/map.json               + bg.png
  hazards/default.json              # 全局默认随机事件表（地图没写 hazards 时继承，ADR-027）
```

加载流程（`ContentLoader::loadAll`）：

1. 扫描三个目录 → 读 JSON → 结构校验（字段、类型、范围；未知枚举记 error）
2. 交叉校验（角色引用的技能 id 必须存在；**贴图文件是否存在不校验**，画不出来时退回圆形占位）
3. 构建 `ContentPack`（角色表、技能表、地图表）
4. **任何一条失败都不崩**：记 `LoadIssue{severity, packId, message}`；error 级会让 `loadAll()` 返回 false，游戏以退出码 3 拒绝启动。
   `loadAll()` 会先清空旧包，所以失败就是失败——「保留旧版本」要等热重载接上再定

热重载（`ContentLoader::poll`，设计为每 0.5 s 一轮，**目前 `poll()` 是空实现**）：

- 比对文件 `last_write_time`；有变化 → 只重载变化的包
- 贴图由 `AssetCache` 按路径重载（`UnloadTexture` + `LoadTexture`）
- 重载失败 → 日志一行红字，游戏继续跑（这条是演示时的保险）

## 5. 物理模型

| 项 | 取值 | 说明 |
|---|---|---|
| 形状 | 圆 | 后续「像素伤害掩码」只影响伤害判定，不影响运动 |
| 步长 | 1/120 s | 见 ADR-003 |
| 重力 | 无 | 题目要求 |
| 积分 | 半隐式欧拉 | `v += a·dt; p += v·dt` |
| 球-球恢复系数 | `min(e1, e2)` | 各自 `stats.restitution` |
| 墙恢复系数 | `map.physics.wallRestitution` | 默认 0.98 |
| 墙反弹抖动 | `±bounceJitterDeg`（默认 1.5°） | 防周期轨道，见 §6 |
| 重叠修正 | 位置分离 80% + 速度沿法线交换 | 防止球黏在一起 |
| 最大速度 | 1800 px/s | 防止穿模与数值爆炸 |

碰撞检测顺序：球-球（1 对）→ 球-障碍 → 球-墙。全部解析解，无迭代求解器。

**确定性**：同一个 seed + 同一个二进制 + 同一台机器 → 同一局结果。
跨编译器不保证（浮点 `-ffast-math` 之类的差异），所以不要拿录像去逐帧对比。

## 6. 防僵局：四层

问题：两球同速同向、无重力、矩形场地时，可以停在同一条周期轨道上**永远不接触**。
单纯随机初速解决不了，因为对局中会重新进入近似周期轨道。

| 层 | 机制 | 参数 | 触发 | 可见性 |
|---|---|---|---|---|
| L1 | 撞墙反射角加噪 | `bounceJitterDeg = 1.5°` | 每次撞墙 | 看不见 |
| L2 | 静默吸引：向对方施加加速度 | 5 s 后渐入，1.5 s 到满，上限 15 px/s² | 无碰撞计时 | 几乎看不见 |
| L3 | 缩圈 | 默认每档 8%、预警 1 s、动画 1.5 s；`duel-basic` 覆盖成 10% / 10 s | 默认 25 s 起，或静默超过 `lullTrigger` | 看得见（故意的） |
| L4 | 缩圈终点 | `shrink.minInset`（`1` = 缩到 0） | 缩到 `minInset` | — |

L2 的细节（这是最容易做难看的一层）：
- 只在 `lullSeconds > 5` 时生效，碰撞立刻清零 → 正常对打时完全不存在；
- 加速度从 0 线性爬升，不是阶跃，避免"球突然拐弯"；
- 两球距离 < `3 × (r₁+r₂)` 时停止施力，避免"吸过头"变成贴贴；
- 施力方向沿两球连线，且**只加在速度上、不改质量**。

L3 由 `Zone` 负责调度，L4 是它的停止条件。

> 判定「僵局」的阈值集中在 `match/StallGuard.hpp` 的 `StallParams`，调参只改这一处。

## 7. 可变场地与缩圈

`Arena` 不是常量矩形，而是三态：

```
base    原始矩形（来自 map.size 与上下留白）
current 当前矩形（球实际反弹的边界）
target  目标矩形（缩圈时被设置）
```

- `setShrinkTarget(inset01, duration)` 设置目标并开启插值；
- `update(dt)` 用 smoothstep 把 `current` 推向 `target`，并把不再完整落在 `current` 里的障碍压碎（返回 id 列表）；
- 球在 `current` 外 → 由 `World::step` **每步**沿最近边推回并反射（`Arena::resolveOverlaps()` 是同一套逻辑的备用实现，目前没有调用点）；
- 缩圈期间 `current` 每步都会变，所以这个夹回必须每步做，不能只在缩圈结束时做。

缩圈参数在 `map.json` 里，每张图可以不一样（见 `CONTENT_FORMAT.md`）。

压到球时的伤害：`damagePerSec` 持续扣，默认 4 HP/s，且**不触发连击**（避免缩圈送分）。

## 8. 事件 → 表现层

事件是引擎与表现之间唯一的桥。目前定义：

| 事件 | 载荷 | 谁发 | 谁关心 |
|---|---|---|---|
| `hit` | 双方 id、接触点、相对速度 | physics | match（结算）、fx（火花/震屏）、audio（轻/重撞击）、hud |
| `wall_bounce` | 球 id、位置、速度 | physics | fx（拖尾/灰尘）、audio（撞墙） |
| `obstacle_crushed` | 障碍 id、位置 | zone | fx（碎裂） |
| `skill_cast` | 施法者 id、技能 id | match | fx（光环/拖尾）、hud（冷却条） |
| `skill_expire` | 施法者 id、中心点、半径 | match（大招炸完） | fx（爆炸环/粒子/震屏）、audio |
| `skill_impact` | 施法者 id、命中点、半径 | match（火球落地 / 小珠撞人一类） | fx、audio |
| `zone_shrink` | 新矩形、档位 | zone（**至今没人 publish**） | fx（边界红光）、hud（警告） |
| `death` | 球 id | match | game（结算）、audio（KO 音） |
| `round_end` | 胜者 id（-1 = 平局） | match（一局结束） | game（结算页）、fx、audio（胜利/低沉旋律） |

**"技能特效怎么盖在角色身上"的答案**：

```
技能定义 ──(数据)──► Modifier 列表 ──► 改物理/状态
        └─(数据)──► vfx 绑定 ──► 订阅事件 ──► 粒子/拖尾/震屏
```

- 技能**只改状态、只发事件**，绝不直接画东西；
- **现状（未完成）**：`vfx` 数据没有被任何代码消费，`Fx` 是按事件写死颜色/粒子数的。要接上得让 `game`
  把 `SkillDef::vfx` 翻译成 `Fx` 调用（`render` 不依赖 `content`）；在那之前，换技能特效要改 `Fx`。

绘制顺序（从下到上）：
`背景 → 场地边框 → 障碍 → 球体拖尾 → 球体贴图 → 粒子/光环 → 伤害飘字 → HUD（调试层未实现）`

角色的 `skin.tint` 会给贴图染色（换色不换图）。没有 `vfx.overrides` 这种机制——`vfx` 数据本身都还没接上。

## 9. 对局

- 单局：HP 归零结束（`HpRule`），平局仅在两球同一步死亡时成立。
- 伤害：`dmg = baseDamage × (relSpeed / refSpeed) × comboMult`，参考速度 400 px/s；
  `baseDamage` 的倍率按**挨撞的一方**取 `max(map.physics.damageScale, 该角色 hitbox.contact)`，
  `duel-basic` 把地图倍率设成 0，所以碰撞本身不掉血，伤害全来自技能。
- 连击：每次命中把窗口重置为 3 s；窗口内再命中 combo+1，倍率 `1 + 0.15 × (combo-1)`，上限 2.5；3 s 无命中清零。
- `IMatchRule` 是接口，`HpRule` 是默认实现；以后要「限时得分」「三局两胜」加一个实现即可，不改 `Match`。

## 10. 失败与调试

- **内容错误**（JSON 语法错、未知枚举、引用不存在的技能、违反「最多 1 个主动」）：**致命**——记 `LoadIssue{error}` + 控制台红字，`loadAll()` 返回 false，游戏退出码 3。
- **内容警告**（数组元素类型错、`modifiers` 为空、贴图缺失等）：非致命，日志一行，游戏继续（类型错会退回默认值）。
- **引擎错误**（窗口创建失败、SDL 初始化失败）：致命，`log::error` + 返回码 2。
- 调试键（`DebugDraw` **尚未实现**）：`F1` 碰撞箱与速度矢量，`F2` 场地边界与缩圈目标，`F3` 事件流，`F4` 帧时间/步数。
- `--autotest <seconds>`：**尚未实现**（`Options::autotestSeconds` 有字段、没解析入口）。改物理后现在用 `--headless --seconds 60` 看日志里的 `hits` / `hp0` / `hp1` 做回归。

## 11. 预留的扩展点

| 想做的事 | 在哪里加 | 要不要改接口 |
|---|---|---|
| 限时/多局模式 | `match/MatchRule.hpp` 新增实现 | 否 |
| 像素级伤害掩码 | `content/HitMask` + `match` 的伤害判定 | 是，`Body` 加 `HitMask*` |
| 新技能原语 | `match/Skill.cpp` 的 `op` 分派 + `CONTENT_FORMAT.md`；参数块类的（`gravity` / `trail` / `meteor` / `orbit`）再加一份 `DataModel` 的 `*Def` | 是，但只有一处 |
| 新的场地实体（会留在场上、有生命期） | 参照 `match/Trail.hpp`：只回答问题，不改 `Body`，由 `Match` 施加效果 | 否 |
| 不在地面上的东西（坠落物 / 绕身物） | 参照 `match/Meteor.hpp`（`MeteorField` 只管时间与位置，伤害归 `Match`）与 `Fighter.orbit`（纯极坐标跟随，不进物理） | 否 |
| 换渲染后端 | `render/` 整个目录 | 是（有意为之，见 ADR-002） |
| 换音频后端 | `audio/` 整个目录（`Audio.hpp` 里没有 SDL 类型） | 否，只动 `Audio.cpp` |
| 加一个音效 | 文件放 `content/audio/orbduel/sfx/`，`Audio.cpp` 的表里加一行 + 需要的话扩 `Sfx` | 是，但只有一处 |
| 游戏内编辑器 | `editor/`（2026-11-15 已拆成独立模块，见 ADR-035） | 否 |

> **对局内**玩家操作不在计划里（ADR-016）：`game/Input.hpp` 的接口只是预留，不排期。
> 对局外的下注 / 买情报是另一层输入，见 ADR-062 与 `docs/BETTING_MODE.md`。

## 12. 目录对照

```
orbduel/
├── AGENTS.md                   AI 协作规则
├── README.md                   双语门面
├── CMakeLists.txt
├── build.ps1                   一键配置+构建+冒烟
├── include/orbduel/            公开接口（只有声明）
│   ├── core/       Types Time Rng Event Log
│   ├── physics/    Body Arena World Collision
│   ├── render/     Renderer Fx DebugDraw AssetCache
│   ├── content/    DataModel ContentLoader MapWriter
│   ├── match/      Match MatchRule StallGuard Zone Skill Hazard Trail Meteor Limits
│   ├── editor/     MapEditor
│   └── game/       Game Menu BackgroundBalls Input
├── src/                        实现（各模块 .cpp，共 28 个）
│   ├── render/ui/              菜单 / 编辑器共用的控件箱（私有头：GlassCard UiText Widgets）
│   ├── audio/                  音效与 BGM（私有头：Audio.hpp）
│   └── io/                     用户偏好落盘（私有头：UserSettings）
├── content/                    数据包 + schema（音效在 content/audio/）
├── docs/                       文档
├── tools/                      校验脚本 + 探针（probes/，不参与构建）
└── third_party/sdl2/          离线预编译（mingw / msvc）
```
