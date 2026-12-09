# Cricket-fighting

Two orbs, one arena, zero gravity. Character / skill / map are **data folders** you can drop in without recompiling.

两个球、一块场地、没有重力。角色 / 技能 / 地图都是**外部文件夹**，改完不用重编译。

> 内部代号 `OrbDuel`：可执行文件叫 `orbduel.exe`，文档与 ADR 里沿用这个名字。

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

两球自动对撞（**无玩家输入，这是设计**，见 ADR-016）：碰撞本身不掉血（`damageScale = 0`），伤害只来自技能与缩圈。
15 个角色，数值取自 `content/characters/*/character.json`：

| 角色 | 血 | 半径 | 技能（★主动） | 特点 |
|---|---|---|---|---|
| Leeches 血蛭 | 110 | 24 | ★血管 · 血债 · 护膜 | 射一根血管硬连住对手 2.5 秒，吸 30 血；被吸者脚下掉血包 |
| Cryo 冰冰冰 | 126 | 26 | ★冰封领域 · 霜痕 · 冰爆 · 霜壳 | 走一路铺冰痕冰场，冻住的人受伤 ×2 |
| Hunter 猎手 | 138 | 22 | ★回旋镖 · 双刀 | 远程回旋镖，接住返冷却；进 250 px 自动切双刀贴身 |
| Prism 棱镜 | 154 | 20 | ★贯穿光束 · 余晖 · 反射 | 光束遇墙折射，走过的路径留灼伤碎片 |
| Magma 熔岩 | 155 | 26 | ★陨火天降 · 熔火环 · 熔火回震 | 4→8 颗火球绕身；全场随机撒火球，砸中自己回血 |
| Lancer 疾锋 | 175 | 24 | ★冲刺 · 贯穿 | 蓄力沿虚线冲出，够快时直接穿过对手不弹开 |
| Urchin 刺球 | 180 | 26 | 刺环 · 刺爆 · 刺阵 · 刺环回弹 | 全被动：绕身尖刺 + 高速自爆 + 脚下钉刺 |
| Judge 审判 | 201 | 24 | ★落雷 · 定罪 | 落雷追着对手落脚；永久标记 3 个目标减伤 + 增伤 |
| Plague 疫医 | 206 | 26 | ★疫爆 · 腐蚀光环 | 光环每秒叠毒，满 6 层引爆 |
| Sapper 工兵 | 238 | 22 | ★导弹弹幕 · 布雷 · 结构松动 | 布雷 + 16 枚导弹圈；每次碰撞方向随机偏 ±10° |
| Lumen 闪光 | 255 | 24 | ★滑行冲刺 · 贯穿 · 光子回弹 | 边滑边蓄力；撞墙不低于原速，反而 +12% |
| Singularity 黑洞 | 270 | 30 | ★万向天引 · 吸引 | 对手能穿进身体；吸成螺旋 + 核心爆炸，大招期间无敌 |
| Colossus 巨像 | 328 | 34 | ★崩地 · 硬壁 | 砸地留石柱 + 碎石带；撞墙只留 80% 速度并掉石柱 |
| Bastion 堡垒 | 381 | 38 | ★钩锁 · 装甲板 | 5→8 块装甲板绕身并定期齐射；钩锁拽人撞出眩晕 |
| Wooden Dummy 木人桩 | 1000 | 30 | 无 | 陪练靶，不还手 |

默认阵容 Lancer vs Singularity（`--char` / `--enemy` 可改）。

**节奏**：25 秒开始缩圈，每 10 秒缩一档直到 0；场地装不下两球的那一步按 HP 高者结算。5 秒无碰撞触发极弱的「静默吸引」。

### 操作与设置

| 位置 | 操作 | 效果 |
|---|---|---|
| 主菜单 · 右上 | 语言按钮 | 中文 / English 热切换（不写盘，下次启动仍看 `--lang`） |
| 主菜单 · 右上 | `SOUND` 按钮 | 音量循环 `OFF / 33% / 66% / 100%`，存 `%LOCALAPPDATA%\OrbDuel\sound.json` |
| 主菜单 · `EVENTS` 页 | 点整行开关 / `[-] 数量 [+]` | 六类随机物（炮击 / 泥沼 / 传送门 / 拾取物 / 弹射板 / 尖刺）开关与每局总数（0 = 不限）。默认 3 个全开，存 `events.json`，**下一局**生效 |
| 对局 · 底部中央 | `SPEED` 按钮 | 1x → 2x → 4x → 8x 循环，物理 / 冷却 / 缩圈 / 特技一起快进；结算仍停 5 秒真实时间 |
| 对局 · 键盘 | `M` / `F11` / `ESC` | 静音 / 全屏 / 回选角页 |

**声音**（ADR-041）：撞墙、撞击、技能命中与爆开、KO、开场与结算都有音效，菜单与对局各有一段循环 BGM（自制 CC0，`tools/make_sfx.py` 生成）。8 倍速下音效按 1x 节奏限流；没声卡或缺音频文件时自动静音照常玩。

**显示**：窗口可任意缩放，画面始终按 16:9 等比居中，比例不对时两侧留黑边。角色名与技能名默认英文，加 `--lang zh` 且系统有中文字体时显示中文（`SDL2_mixer.dll` 等 DLL 必须跟 exe 同目录，CMake 会自动拷）。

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
| [`FROZEN.md`](FROZEN.md)                           | **项目冻结说明**：基准数据、复现命令 |
| [`docs/STATUS.md`](docs/STATUS.md)                 | 实现状态 + 路线图（AI 靠它找落点） |
| [`AGENTS.md`](AGENTS.md)                           | 给 AI 的工程规则                 |

## 技术栈 / Stack

- C++17，CMake + Ninja
- SDL2 2.32.10 + SDL2_image + SDL2_ttf + SDL2_mixer（动态链接，MinGW / MSVC 两套预编译包，DLL 自动拷贝；MSVC 那套是 32 位）
- 自研圆-圆物理（无重力、固定步长 120 Hz、seeded 随机）

## 作者 / Author

个人项目，Lee Pak Ho。 / A solo project by Lee Pak Ho.

## 许可证 / License

代码 MIT，见 [`LICENSE`](LICENSE)。第三方：SDL2 / SDL2_image / SDL2_ttf / SDL2_mixer（zlib）、
nlohmann/json（MIT）、Press Start 2P 字体（SIL OFL 1.1）。
游戏素材逐个登记在 `content/ASSETS.md`，**只收 CC0 或自制**。
