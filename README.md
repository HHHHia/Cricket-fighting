# OrbDuel

Two orbs, one arena, zero gravity. Character / skill / map are **data folders** you can drop in without recompiling.

两个球、一块场地、没有重力。角色 / 技能 / 地图都是**外部文件夹**，改完不用重编译。

---

## 这是什么 / What this is

一个 C++17 + SDL2 的 2D 双球物理对战游戏，重点不在玩法多复杂，而在**内容与引擎解耦**：
引擎只提供「实体 + 修饰器 + 事件」，角色和技能全部由 `content/` 下的 JSON 描述。
往 `content/characters/` 里丢一个文件夹，游戏里就多一个角色。

个人项目，没有截止日期，目标是做成能发布、别人下载下来就能看的小游戏：两球全自动对打，**不需要任何输入**（赛博斗蛐蛐）。

A 2D two-orb physics duel in C++17 + SDL2. The point is not the gameplay depth — it is
**content/engine separation**: the engine only knows bodies, modifiers and events; every
character and skill is described by JSON under `content/`. Drop a folder into
`content/characters/` and a new character appears.

A solo project with no deadline, aiming for something releasable. No input at all: the orbs
fight on autopilot and you just watch.

## 快速开始 / Quick start

需要 / Requires: CMake ≥ 3.20，Ninja，MinGW-w64 g++ 13+（或 32 位 MSVC 2022——仓库里的 MSVC 预编译包是 x86，64 位要自备）。
SDL2 2.32.10 已放在 `third_party/`，**不需要联网、不需要 vcpkg**。

```powershell
.\build.ps1                     # 配置 + 构建 + 跑冒烟测试
.\build\bin\orbduel.exe         # 启动游戏
.\tools\validate_content.ps1    # 校验所有内容包
```

手动构建 / Manual build:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

## 一局是什么样 / A round

启动先进主菜单：左右两张卡各自用 `<` `>` 切换角色（可以选同一个角色互打），
`START GAME` 开局，`QUIT GAME` 弹确认框（点 No / 点框外 / ESC 取消）。
对局内 `ESC` 回**选角页**；结算时**胜者名字用 56px 大字**打出来（金色 `WINS` 在下面），
显示 `RETURNING IN 5...`，期间按 `R` 重开同阵容，5 秒后自动回**选角页**。

两球自动对撞（**无玩家输入，这是设计**，见 ADR-016）：碰撞本身不掉血（`damageScale = 0`），伤害只来自技能与缩圈；
Lancer（疾锋，150 血）是个橙色瘦长三角，尖角永远朝速度方向；它的 Dash 会原地蓄力 3 秒（越放越短）、沿一条会抖的虚线冲出去撞人，速度够快时撞上对手不弹开、直接穿过去（贯穿被动）；
Singularity（黑洞，250 血、`hitbox.ghost`）能让对手穿进身体：撞进来的人不掉血，只有它自己挨撞会掉血；被动「吸引」把范围内的对手拖成螺旋轨道、每秒在吸力场里掉血，进了核心再爆一次伤害并被随机传送走；大招「万向天引」范围吸人、吸完原地爆炸，期间自己无敌、被动失效、不吃撞击伤害；范围/伤害/吸的时长都随对局时间变大，冷却固定 8 s；
Wooden Dummy（木人桩）是 1000 血的陪练，没有技能；
Magma（熔岩，165 血）靠火活命：被动「熔火环」有 4 颗熔岩小球绕着身体转，碰到对手烧掉 7 血并把对手推开，撞掉的那颗 4.5 秒后补回来、槽位随对局时间从 4 涨到 8；主动「陨火天降」每 10 秒在全场随机撒 5 颗火球，砸中对手 16 伤害，砸中自己回 4 血；
25 秒后开始缩圈，每 10 秒一档一路缩到 0，场地装不下两个球的那一步就按 HP 高者结算；5 秒没有碰撞会触发极弱的「静默吸引」。
角色名与技能名默认显示英文；加 `--lang zh` 且系统有中文字体时显示中文。
主菜单右上角有个语言按钮：点一下在中文 / English 之间切换，菜单和 HUD 立刻变（不写盘，下次启动仍看 `--lang`）。
主菜单的 `EVENTS / 随机事件` 页管局内随机物：六类事件（炮击 / 泥沼 / 传送门 / 拾取物 / 弹射板 / 尖刺）点整行开关，
底部 `[-] 数量 [+]` 调**每局一共生成几个**（0 = 不限）。默认每局 3 个、全开；改动立刻存到
`%LOCALAPPDATA%\OrbDuel\events.json`（写不进去退到 exe 目录的 `user\events.json`），**下一局**生效。
对局中屏幕底部中央有个 `SPEED` 按钮：点一下按 1x → 2x → 4x → 8x → 1x 循环，整局（物理、技能冷却、缩圈、特效）一起快进；结算画面仍停满 5 秒真实时间。
窗口可以随便拖大小，按 `F11`（或启动加 `--fullscreen`）切全屏；画面始终按 16:9 等比缩放居中，窗口比例不对时两侧留黑边，不改游戏逻辑。
**声音**（ADR-041）：撞墙 / 轻·重撞击 / 技能命中与爆开 / KO / 开场与结算都有音效，菜单与对局各有一段可无缝循环的 BGM（自制 CC0，`tools/make_sfx.py` 生成）；主菜单右上角 `SOUND` 按钮循环 `OFF / 33% / 66% / 100%`，对局里按 `M` 一键静音，音量存到 `%LOCALAPPDATA%\OrbDuel\sound.json`；8 倍速下音效按 1x 节奏限流；没声卡或内容缺音频文件时自动静音照常玩（`SDL2_mixer.dll` 和其他 SDL2 DLL 一样必须跟 exe 同目录，CMake 会自动拷）。

![screenshot](docs/screenshot.png)

| 参数                           | 作用                       |
| ------------------------------ | -------------------------- |
| `--char <id>` / `--enemy <id>` | 菜单里的预选角色（默认前两个） |
| `--map <id>`                   | 指定地图                   |
| `--seed <n>`                   | 固定随机种子，同一局可复现 |
| `--seconds <n>`                | 游戏时间跑满 n 秒后自动退出（一局打完也会退） |
| `--speed <n>`                  | 起始倍速 1/2/4/8（默认 1）；对局中还能点底部按钮切档 |
| `--fullscreen`                 | 启动即无边框全屏（游戏内 F11 也能切） |
| `--screenshot <file>`          | 游戏时间第 2 秒存一张 PNG 后退出（当时在菜单就截菜单） |
| `--shot-at <sec>`              | 配合 `--screenshot`：改成游戏时间第 N 秒截图（默认 2） |
| `--headless`                   | 隐藏窗口跑逻辑（跳过菜单；仍需图形/渲染驱动，CI 无显卡会失败） |
| `--no-menu`                    | 跳过主菜单，直接开局（脚本用） |
| `--lang <en\|zh>`              | 界面语言（菜单 / HUD / 名字），默认 `en`；`zh` 需要系统中文字体；菜单右上角按钮可热切换 |
| `--no-audio`                   | 静音启动（不初始化音频，录屏 / 排查用） |
| `--audio-log`                  | 每放一次音效打一行日志（回归 / 调音量用） |

## 内容长什么样 / What content looks like

```
content/characters/lancer/
  character.json      # 皮肤、碰撞半径、质量、HP、技能列表
  skin.png            # 贴图（建议 256×256，透明背景）
```

```json
{
  "format": 1,
  "id": "lancer",
  "name": { "en": "Lancer", "zh": "疾锋" },
  "skin":   { "texture": "skin.png", "scale": 1.0 },
  "hitbox": { "shape": "circle", "radius": 24.0 },
  "stats":  { "mass": 1.0, "restitution": 0.95, "maxHp": 150.0, "startSpeed": 420.0 },
  "skills": ["dash", "pierce"]
}
```

完整字段见 [`docs/CONTENT_FORMAT.md`](docs/CONTENT_FORMAT.md)。

## 文档 / Docs

| 文档                                               | 内容                             |
| -------------------------------------------------- | -------------------------------- |
| [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)     | 分层、数据流、防僵局与缩圈设计   |
| [`docs/CONTENT_FORMAT.md`](docs/CONTENT_FORMAT.md) | 角色 / 技能 / 地图 JSON 规范     |
| [`docs/DECISIONS.md`](docs/DECISIONS.md)           | 关键技术决策与理由（ADR）        |
| [`docs/DEMO_SCRIPT.md`](docs/DEMO_SCRIPT.md)       | 1 分钟演示分镜                   |
| [`docs/STATUS.md`](docs/STATUS.md)                 | 实现状态 + 路线图（AI 靠它找落点） |
| [`AGENTS.md`](AGENTS.md)                           | 给 AI 的工程规则                 |

## 技术栈 / Stack

- C++17，CMake + Ninja
- SDL2 2.32.10 + SDL2_image + SDL2_ttf + SDL2_mixer（动态链接，MinGW / MSVC 两套预编译包，DLL 自动拷贝；MSVC 那套是 32 位）
- 自研圆-圆物理（无重力、固定步长 120 Hz、seeded 随机）

## 作者 / Author

个人项目，Lee Pak Ho。 / A solo project by Lee Pak Ho.

## 许可证 / License

代码 MIT。第三方：SDL2 / SDL2_image / SDL2_ttf（zlib），见 `third_party/sdl2/*/LICENSE-*.txt`。
游戏素材逐个登记在 `content/ASSETS.md`，**只收 CC0 或自制**。
