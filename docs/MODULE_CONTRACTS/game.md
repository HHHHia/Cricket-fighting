# 契约：game

**Owner**：B　**依赖**：全部　**被依赖**：无（可执行入口）

## 职责

- 解析命令行（`--seed` / `--char` / `--enemy` / `--map` / `--no-menu` / `--headless` / `--seconds` / `--screenshot` / `--shot-at` / `--lang` / `--speed` / `--fullscreen` / `--selftest`）
- 装配：`ContentLoader` → `World` → `Match` → `Renderer` → `Fx`
- 主循环：帧计时 → `Clock` → 固定步推进 → 渲染
- 场景切换：主菜单 / 选角页 / 图鉴页 / 地图页（`Menu` 的四个 `Page`）/ 对局 / 结算；结算 5 秒后自动回选角页
- 读 `hit_stop` 状态决定本帧是否跳过物理推进

## 不负责

- 不实现游戏规则（全部委托 `match`）
- 不实现渲染细节（委托 `render`）
- 不解析内容（委托 `content`）

## 公开接口

| 文件 | 内容 |
|---|---|
| `game/Game.hpp` | `Game::run(const Options&)`、`Options`（含 `startInMenu` / `headless` / `language` / `screenshotPath` + `shotAtSeconds` / `speed` / `fullscreen`） |
| `game/Menu.hpp` | `Menu::open/update/draw/...`，`Page` 决定画哪一页（`Main` / `Select` / `Roster` / `Maps`）；`draw(..., bool chineseLabels)` 决定界面语言；`wantsLanguageToggle()` 是右上角语言按钮的请求，`wantsStart` / `wantsRoster` / `wantsMaps` / `wantsBegin` / `wantsBack` 是页面切换请求 |
| `game/UiText.hpp` | `ui(UiKey, chinese)` 返回界面固定文案；`speedButtonText` / `returningText` 拼带数字的句子。角色名/技能名不在里面（走 content 的 `name.zh`） |
| `game/Input.hpp` | `Input::sample()`；现阶段返回全零 —— 观战型没有玩家输入（ADR-016），接口只是预留 |

## 不变量

1. 主循环里**物理步数只由 `Clock` 决定**，渲染帧率不影响结果。
2. 场景切换不重建 `ContentLoader`（热重载跨场景保持）。
3. `--autotest` 不创建窗口，输出机器可读的一行汇总（碰撞数、最长静默、总伤害、用时）——**未实现**，现在用 `--headless --seconds N` + 日志回归。
4. `Options::seed == 0` 时用地图 `seed`；地图也没有才用固定值 `20261124`（**不是时间戳**），并打印实际 seed。
5. 退出码：`0` 正常，`2` 初始化失败，`3` 内容致命错误。
6. 菜单帧**不推进** `Clock` 与物理：四个非对局页（主菜单 / 选角 / 图鉴 / 地图）只跑 `Menu::update/draw`，停留时间不计入对局。
7. `ESC` 不退出进程：对局内回选角页，选角页 / 图鉴页 / 地图页回主菜单，主菜单里只关闭「退出确认框」。退出只有两条路——菜单里 `QUIT GAME` → `YES`，或关闭窗口。
8. `--headless` 一律不进菜单（没有输入来源，停在菜单等于空转）；`--no-menu` 直接开局；`--char/--enemy` 只作为菜单的预选项。
9. 左右两侧各自选角，允许同一个角色互打；同角色时右侧整体偏蓝以便区分。
10. `Options::language` 默认 `"en"`：角色名/技能名画英文；`"zh"`（`--lang zh`）且系统有中文字体时才画中文。字体始终加载，缺字体只降级文字，不报错。
11. `--screenshot` 在游戏时间达到 `shotAtSeconds`（默认 2 s，`--shot-at` 可改）时存一张 PNG 后退出；这个开关只影响截图，不改任何游戏逻辑。菜单里的游戏时间就是真实秒，所以默认行为仍是「2 秒后截菜单」。
12. 倍速只缩放「每帧喂给 `Clock` 的模拟时间」：固定步长仍是 1/120，每帧步数上限 16（8x × 60fps 的余量）。同一 seed 在任意倍速下推过的物理步序列一致，结算数值不变。入口有 `--speed` 和对局底部按钮（1x→2x→4x→8x 循环）；结算画面仍按真实秒（5 s），对局中按 `R` 重开或回菜单再开局都保留当前倍速，不写盘。
13. 窗口可自由缩放，`F11` 切换无边框全屏；`--fullscreen` 启动即全屏（`--headless` 时忽略）。逻辑分辨率固定为地图尺寸，所有绘制与 HUD 坐标不随窗口变化。
14. 语言状态（`chinese`）由 `Game` 持有，菜单只通过 `wantsLanguageToggle()` 发请求；切换在当帧生效，不写盘。语言覆盖菜单、HUD、结算的所有固定文案（`UiText.hpp`）和 content 里的角色/技能名；系统没有中文字体时不允许切到中文。
15. hit-stop：`Fx::consumeHitStop()` 返回剩余秒数，`Game` 用**真实秒**计时；期间不喂 `Clock`、不跑物理，也不丢时间。不要用负的 `Clock::tick`（会被丢弃）。
16. `--screenshot` 在 `endFrame()`（`SDL_RenderPresent`）**之前**读 backbuffer，之后才 break；截图不改变游戏逻辑。
17. 菜单只响应鼠标；键盘只有 `ESC`（主菜单关确认框）和 `F11`（全屏）。没有 Enter / 方向键导航。

## 禁止

- 在 `Game` 里写伤害公式、碰撞公式
- 用 `std::this_thread::sleep` 控制帧率（用 `SDL_RENDERER_PRESENTVSYNC` 或 `SDL_GetTicks`）
- 把 `main()` 写成 300 行

## 验收

- 干净 clone + `build.ps1` + 双击 exe 能跑
- 主菜单可点：开始游戏 / 查看角色 / 查看地图 / 退出（确认框）；选角页左右各切角色、`FIGHT` 开局；图鉴页/地图页点左侧网格换当前项；结算 5 秒自动回选角页
- 同 seed 下 `--headless --seconds 60` 与 `--headless --seconds 60 --speed 8` 的日志 `elapsed` / `hits` / `hp0` / `hp1` 完全一致
- `--autotest 600` 在 10 秒内跑完（120 Hz × 600 s 的物理，允许加速）——**未实现**：`Options::autotestSeconds` 还没有解析入口
- 关闭窗口不崩溃
