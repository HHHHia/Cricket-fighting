# 实现状态 / Status

> **每次改动后更新这张表。** AI 开工第一件事是读这里，别猜哪些已经能跑。
> 最后更新：2026-11-14（转为个人项目；`docs/ROADMAP.md` 并入本文件）

## 总览

| 模块 | 接口 | 实现 | 说明 |
|---|---|---|---|
| `core/Types` | ✅ | ✅ | Vec2/Rgba/Rect 与内联数学 |
| `core/Clock` | ✅ | ✅ | 固定步长累加器（1/120，单帧最多 16 步，8x 倍速的余量） |
| `core/Rng` | ✅ | ✅ | xorshift64*，同 seed 可复现 |
| `core/Event` | ✅ | ✅ | 队列式事件总线，步末统一派发 |
| `core/Log` | ✅ | ✅ | 控制台 + 最近 16 行缓冲 |
| `physics/Body` | ✅ | ✅ | 结构体（含 `ghost` 穿透开关） |
| `physics/Arena` | ✅ | ✅ | 缩圈插值（内缩 0–1，可缩到 0）+ 越界推回 + 障碍压碎 |
| `physics/World` | ✅ | ✅ | 积分 / 球-球 / 障碍 / 墙反弹（带抖动） |
| `physics/Collision` | ✅ | ✅ | 圆-圆、圆-矩形、圆-静态圆（解析解） |
| `render/Renderer` | ✅ | ✅ | 窗口 / 画圆 / 线 / 矩形 / 精灵 / TTF 文本 / 截图 |
| `render/AssetCache` | ✅ | ✅ | PNG 懒加载 + 热重载接口 |
| `render/Fx` | ✅ | ✅ | 粒子 / 圆环 / 拖尾 / 震屏 / hit-stop（事件驱动） |
| `render/DebugDraw` | ✅ | ❌ | 头文件在，实现未写 |
| `content/DataModel` | ✅ | ✅ | 纯数据结构 |
| `content/ContentLoader` | ✅ | 🟡 | 解析 + 校验能跑；**热重载未接**（`poll()` 是空实现） |
| `match/Match` | ✅ | ✅ | HP、伤害、连击、死亡、结算、引力/万向天引/传送 |
| `match/MatchRule` | ✅ | ✅ | `IMatchRule` + `HpRule` |
| `match/StallGuard` | ✅ | ✅ | L2 静默吸引（L1 抖动在 physics） |
| `match/Zone` | ✅ | ✅ | 缩圈调度（时间触发，带预警）；缩到 0 时由 `Match` 结算 |
| `match/Skill` | ✅ | 🟡 | `charge` / `pierce` / `add_speed` / `gravity` / `omnipull` 生效；其余原语待接 |
| `game/Game` | ✅ | ✅ | 主循环、装配、HUD（血条 + 技能冷却条）、结算、菜单/选角↔对局切换、蓄力虚线、技能名飘字 |
| `game/Menu` | ✅ | ✅ | 主菜单（开始 / 查看角色 / 查看地图 / 退出）/ 选角页（左右各自选）/ 图鉴页（网格列表 + 右侧球体、属性、技能说明）/ 地图页（网格列表 + 按 `map.json` 实时画的缩略图），读 `content/` 不写死 |
| 内容包 | — | ✅ | 3 角色 / 7 技能 / 1 地图 / 1 字体 |

图例：✅ 完成 / 🟡 部分 / ❌ 未开始

## 现在能玩什么

```powershell
.\build\bin\orbduel.exe                 # 开主菜单（点开始游戏进选角页）
.\build\bin\orbduel.exe --no-menu       # 跳过菜单直接开局
.\build\bin\orbduel.exe --seed 42       # 固定随机种子，可复现
.\build\bin\orbduel.exe --char lancer --enemy singularity --map duel-basic   # 参数只做菜单预选
.\build\bin\orbduel.exe --seconds 10    # 游戏时间跑满 10 秒自动退出
.\build\bin\orbduel.exe --speed 4       # 4 倍速开局（对局中还能点底部按钮切档）
.\build\bin\orbduel.exe --fullscreen    # 启动即全屏（游戏内 F11 也能切）
.\build\bin\orbduel.exe --screenshot out.png   # 游戏时间第 2 秒截图后退出（在菜单里就截菜单）
.\build\bin\orbduel.exe --screenshot late.png --shot-at 12   # 游戏时间第 12 秒截图（看得到大招爆炸）
.\build\bin\orbduel.exe --lang zh       # 角色/技能名显示中文（默认英文）
```

- 启动先进主菜单：左右两张卡各自用 `<` `>` 切换角色（三个角色可选，可以选同一个角色互打），`START GAME` 开局，`QUIT GAME` 弹确认框（点 No / 点框外 / ESC 取消）；退出类按钮（`QUIT GAME`、确认框的 `YES`）鼠标悬停时变红，`NO` 保持普通色；
- 主菜单中间的 `CHARACTERS / 查看角色` 进图鉴页：左边网格列全部角色，右边是所选角色的球体（和对局里同一个画法）、血量 / 质量 / 速度、每个技能的**主动 / 被动**标签与冷却、以及 `content/skills/*.json` 里 `desc` 的一句话效果；`BACK` 或 ESC 回主菜单；
- `MAPS / 查看地图` 进地图页：左边网格列全部地图，右边是**按 `map.json` 实时画**的缩略图（场地框、障碍物、两个出生点带朝向箭头、缩到底的范围框）加尺寸和缩圈节奏；没有图片素材也能画，新加地图不用配图；
- 主菜单右上角语言按钮：点一下在中文 / English 之间切换，菜单和 HUD 的**所有文字**立刻跟着变（标题、按钮、属性、缩圈提示、结算、倍速按钮都翻）；不写盘，启动语言仍由 `--lang` 决定；系统没有中文字体时按钮置灰显示 `NO CJK FONT`；
- **碰撞本身不掉血**（`duel-basic` 的 `damageScale = 0`），伤害只来自技能与缩圈；
- **Lancer（疾锋，150 血）**：橙色瘦长三角（`skin.shape: "triangle"`，**碰撞仍是半径 24 的圆**），尖角朝速度方向、转向限速 20 rad/s；蓄力时按 `turnSpeed`（240°/s）慢慢转向瞄准方向，虚线跟着身体朝向走；
  Dash 冷却 6 s，原地蓄力 3 s 后沿一条会抖的虚线以 500 冲出去，撞到对手补一次额外伤害（≈ 0.12 × 相对速度）；
  被动「贯穿」：自身速度 ≥ 200 时撞到对手**不弹开**、扣 8 血、把对手沿法线推开 120，一次穿过只结算一次；
  Dash 越放越强（本局累计，重开一局重学）：索敌延迟 0.3 s → 0.05 s、蓄力时间 3 s → 0.5 s、第 15 次起打不断；
- **Singularity（黑洞，250 血）**：`hitbox.ghost = true` 让对手直接穿进它身体，`hitbox.contact = 0.6` 让它**只挨撞掉血、撞它的人不掉血**；
  质量 2.6 → 5.0（90 s 长满），吸力加速度乘「当前质量 / 2.6」；
- 黑洞被动「吸引」（`content/skills/gravity-well.json`）：范围 280 → 440、场内每秒掉 1（边缘）~8（中心）血；
  对手中心进到 0.72 × 30 = 21.6 再吃一次 6 → 24 的核心伤害，然后被**随机传送**到场地内站得住的位置（离黑洞 ≥ 240，1.5 s 保护期）；
- 黑洞大招「万向天引」（`content/skills/omnipull.json`）：冷却固定 8 s，吸 2 → 5 s、半径 220 → 420、爆炸 22 → 60（都按对局时间 90 s 长满）；
  吸的过程中场内每秒掉 1~3 血，自己无敌、被动失效、整对不吃撞击伤害；炸完才进冷却；
- **Wooden Dummy（木人桩）**：1000 血、没有任何技能，纯陪练；
- **内容规则**：每个角色**最多 1 个主动技能**（`trigger.kind` 是 `cooldown` / `manual`），被动技能不限个数；
  违反时 `validate_content.ps1` 报 error、游戏加载直接失败（退出码 3）。现有 3 个角色都合规：lancer 1 主 1 被、singularity 1 主 1 被、木人桩 0 主 0 被；
- 任何技能施放时球上方弹出技能名，0.9 s 上浮淡出；大招吸力期间画一圈紫色吸力环；
- 屏幕底部中央一个 `SPEED` 按钮：点一下按 1x → 2x → 4x → 8x → 1x 循环，整局（物理、技能冷却、缩圈、特效）一起快进；
  只在对局中显示，结算画面仍停满 5 秒真实时间；`--speed N` 可指定开局倍速，按 `R` 重开或回菜单再开局都保留当前档；
- 窗口可任意拖大小，`F11` 切无边框全屏（`--fullscreen` 启动即全屏）；画面按 16:9 等比缩放居中，比例不对时留黑边，绘制与 HUD 坐标不随窗口变化；
- 25 秒后开始缩圈（每 10 s 一档，每档 10%，带 1 秒预警），场地一路缩到 0；装不下两个球的那一步立即结算，**HP 高者胜**，同 HP 平局；
- 5 秒没碰撞会触发「静默吸引」，球会缓慢靠近（肉眼几乎看不出）；
- HP 归零或场地归零 → 结算画面，显示 `RETURNING IN 5...`；期间按 `R` 重开同阵容，5 秒后自动回**选角页**；
- 对局中 `ESC` 回**选角页**（**ESC 不再退出进程**）；退出只能在菜单里点 `QUIT GAME` → `YES`。

![screenshot](screenshot.png)

## 当前构建验证（2026-11-13）

| 项 | 结果 | 备注 |
|---|---|---|
| 全量源码编译（21 个 `.cpp`） | ✅ | `-Wall -Wextra` 零警告 |
| `tools/validate_content.ps1` | ✅ | `3 characters, 7 skills, 1 maps` |
| `build-verify/gravity_probe.exe`（不在仓库里） | ✅ | 24 项全过：核心伤害 6 / 传送 ≥ 220 且落在场地内 / 1.5 s 保护期 / 穿透不弹开但 `Hit` 照发 / 只有黑洞挨撞掉血 / 无敌期间扣血无效 / 吸的时候被动失效 / 炸完冷却 8 s / 范围与伤害按时间长满 / 场内 DPS 半程 2、边缘 1 / 质量 2.6→3.8→5.0 |
| `--headless --seconds 130` | ✅ | 49 s 结算：Lancer 死亡，黑洞 5/250，`hits=17` |
| 1x / 8x 结果一致 | ✅ | 同 seed 42：两种倍速都是 `elapsed=54s / hits=9 / hp0=0 / hp1=48`；8x 实际 12.1 s（1x 60.2 s） |
| 窗口缩放 / F11 全屏 | 🟡 | 构建 + 逻辑回归通过；全屏 probe 显示 viewport 居中（1920×1200 窗口内 1920×1080）；实际观感需按 F11 看一眼 |
| 中英双语 | ✅ | `--lang zh` 截图：标题「斗球球 / 球王擂台赛」、玩家/敌人、血量/质量/速度/技能、开始游戏/退出游戏、疾锋/黑洞、速度 1x 全中文；英文菜单对照正常 |
| 「1 主动」规则 | ✅ | 临时给 lancer 加 `omnipull`：validate 报 `每个角色最多 1 个主动技能，当前 2 个: dash, omnipull`、游戏退出码 3；改回后全绿 |
| 主菜单三个角色可选 | ✅ | 截图：Lancer / Singularity / Wooden Dummy 三张卡都能切 |
| 万向天引吸力圈 + 爆炸 | ✅ | 截图：`T 10` 吸力圈半径 220；`T 12` 爆炸环 + 粒子 |

## 2026-11-14 修复后回归

本轮修了 6 处（hit-stop 空操作、内容类型错崩溃、未知枚举静默回落、引用不存在技能静默通过、截图晚于 Present、ps1 空目录假绿），复跑结果：

| 项 | 结果 |
|---|---|
| 增量构建 + 21 个 `.cpp` `-Wall -Wextra` | ✅ 0 警告 |
| `validate_content.ps1` | ✅ `3 characters, 7 skills, 1 maps` |
| `--headless 60 --seed 42` | ✅ 38 s 结算，`hits=16 hp0=14 hp1=0`（与修复前一致） |
| `--speed 8` 同 seed | ✅ 与 1x 完全一致，wall 10 s |
| `--headless 130 --seed 7` | ✅ 56 s 结算 |
| 坏内容：数组元素类型错 | ✅ warn + 默认值，不崩 |
| 坏内容：未知 `trigger.kind` / 引用不存在技能 / 空 characters | ✅ 全部 exit 3，ps1 也报 error |
| `--screenshot` | ✅ 1280×720，画面正常 |

## 路线图（原 `docs/ROADMAP.md` 已并入本文件）

### 已完成

- **阶段一 骨架**：`Clock` / `Rng` / `EventBus` / `Body` / `World` / `Arena` / `Renderer` /
  `AssetCache` / `DataModel` / `ContentLoader` 落地，`--selftest` 与 `validate_content.ps1` 通过。
- **阶段二 可玩竖切**：`Match` + `HpRule` + 伤害连击、`StallGuard`、`Zone` 缩圈到 0、
  蓄力冲刺、粒子/震屏/hit-stop、主菜单选角 + 结算重开。

### 下一步（按优先级，不设日期）

| 优先级 | 任务 | 依赖 | 备注 |
|---|---|---|---|
| P0 | 热重载：`ContentLoader::poll()` + `AssetCache` 重载 + 屏幕报错 | 无 | 演示「拖文件夹」的核心动作 |
| P0 | 技能剩余原语：`lifesteal` / `shield` / `slow_field` | `Match` 上下文 | 三个占位包 |
| P0 | 缩圈压到球的持续伤害（`damagePerSec`，不计连击） | 无 | ADR-010 |
| P1 | `DebugDraw`（F1 碰撞箱 / F2 场地 / F3 事件）+ `--autotest <seconds>` | 无 | 没有单元测试，靠它们回归 |
| P1 | 碰撞箱偏移 `hitbox.offset` 接进物理 | 无 | 现在只按半径算 |
| P2 | 第二张地图 + 素材补齐 | 热重载 | 两张图才看得出「内容可加」 |
| P2 | 地图选择界面 | 热重载 | 现在只能用 `--map` |
| P2 | 观战体验：结算时显示种子与阵容，方便复现 / 分享 | 无 | 现在种子只在命令行 |
| P3 | 音效 | 素材 | 不挡发布 |

### 发布前检查（DoD）

- 干净 clone → `build.ps1` → 能进主菜单开一局；
- 60 秒演示不翻车（断网、无 VS、只用仓库里的东西）；
- 加一个角色只改 `content/`，代码一行不动。

### 暂不做

- 玩家输入 / 手动操作（**设计如此**，这是观战型游戏，见 ADR-016）；
- 像素伤害掩码（`Body` 上预留接口，等玩法定了再接）；
- 游戏内编辑器；
- 联网对战。

## 已知缺口

- 技能只有「蓄力冲刺」「贯穿」「引力井」「万向天引」和 `add_speed` 真的生效，`lifesteal` / `shield` / `slow_field` 三个包是占位（会在日志里提示一次）。
- **木人桩没有任何伤害来源**（本来就是陪练）：没技能、不会主动打人，撞击伤害又被 `damageScale = 0` 关掉，实际为 0。
- 冲刺一次大约 60–100 伤害（0.12 × 相对速度），两下就能打死 150 血的对手——数值还没调。
- 数值只跑过固定 seed 的 headless（49 s、黑洞剩 5/250），**没手动试过手感**。
- 没有热重载；改 JSON 要重启。
- 8x 下球基本一闪而过，只适合赶进度；想看清关键帧要降回 1x/2x。
- 窗口比例不是 16:9 时两侧留黑边（内容固定 16:9）；**放大窗口 / 全屏时文字会变糊**——`SDL_RenderSetScale` 用的是浮点比例，非整数倍放大等于把已渲染好的字再插值一遍（1280×720 窗口下是 1:1，最清楚）；`--screenshot` 截的是 backbuffer 实际尺寸（全屏下是显示器分辨率）。全屏截图底部偏移的成因已定位为「读像素发生在 `SDL_RenderPresent` 之后」并已修掉，实际观感还没复测。
- 缩圈边界压到球的持续伤害（`damagePerSec`）仍未接。
- 没有单元测试：物理回归靠 `--headless --seconds N` + 日志，技能机制靠 `build-verify/` 里的探针（该目录不进仓库）。
- `hitbox.offset` 还没进物理（现在只按半径算）。
- 没有音效。
- 中文名走**系统字体**（`C:/Windows/Fonts/msyh.ttc`，找不到再试 `msyhbd.ttc` / `simhei.ttf`）：默认仍显示英文，`--lang zh` 才切中文；一个字体都打不开就自动退回英文名，不会崩；换平台要在 `content/fonts/` 打包一个 CJK 字体。
- 菜单只能用鼠标操作（键盘只有 ESC 关确认框、F11 切全屏），没有 Enter / 方向键导航。
- 菜单不做地图选择，地图仍由 `--map` 决定。
- **技能数据大量「只解析、不生效」**：`vfx` / `stack` / `priority` 没有消费者；9 个 `modifier.op` 只有 `add_speed` 生效（`pierce` 由 `Match` 单独实现）；7 种 `trigger.kind` 只有 `cooldown` / `passive` 会触发，`SkillSystem::onEvent()` 还是空函数。`docs/CONTENT_FORMAT.md` 已在各表上标注。
- `content/schema/*.json` 只是编辑器提示：没有任何脚本读它。`validate_content.ps1` 是一套手写规则，和 loader 是两套门禁（已对齐主要规则，细节见 `CONTENT_FORMAT.md` §4）。
- 数组元素类型错（如 `"pos": ["a","b"]`）只记 warning 并退回默认值，不拦加载。
- `--headless` 仍会建隐藏窗口和渲染器：没有图形/渲染驱动的环境（CI、远程会话、部分虚拟机）会 `SDL 初始化失败`（退出码 2），不是真无头。
- 菜单布局的固定尺寸（预览 272、网格 208、图鉴文字列 `panel.x + 280`）按 1280×720 设计；换 640×480 这类小地图会压住按钮、文字出屏。目前只有一张 1280×720 的图，所以没暴露。
- 版本号两处不一致：`versionString()` 返回 `0.1.0-skeleton`，`CMakeLists.txt` 是 `0.1.0`；`VERSION.txt` 已改成构建/运行说明，不再写版本来源。
