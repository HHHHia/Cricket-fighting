# 契约：game

**Owner**：B　**依赖**：全部　**被依赖**：无（可执行入口）

## 职责

- 解析命令行（`--seed` / `--char` / `--enemy` / `--map` / `--ffa` / `--no-menu` / `--headless` / `--seconds` / `--screenshot` / `--shot-at` / `--lang` / `--speed` / `--fullscreen` / `--selftest`）
- 装配：`ContentLoader` → `World` → `Match` → `Renderer` → `Fx`
- 主循环：帧计时 → `Clock` → 固定步推进 → 渲染
- 场景切换：主菜单 / 选角页 / 图鉴页 / 地图页 / 随机事件页（`Menu` 的六个 `Page`）/ 地图编辑器 / 对局 / 结算；结算 5 秒后自动回选角页（多球混战开的局回多球混战页）
- 随机事件设置的持有与落盘（`io/UserSettings.hpp`：`%LOCALAPPDATA%\OrbDuel\events.json`，写不进去退到 `<cwd>\user\events.json`）
- 读 `hit_stop` 状态决定本帧是否跳过物理推进
- 编辑器保存 / 删除后重新 `loadAll()`，并把所有指向 `ContentPack` 内部元素的指针重新绑定

## 不负责

- 不实现游戏规则（全部委托 `match`）
- 不实现渲染细节（委托 `render`）
- 不解析内容（委托 `content`）
- 不直接写地图文件（委托 `content/MapWriter`）

## 公开接口

| 文件 | 内容 |
|---|---|
| `game/Game.hpp` | `Game::run(const Options&)`、`Options`（含 `startInMenu` / `headless` / `language` / `screenshotPath` + `shotAtSeconds` / `speed` / `fullscreen` / `fighters`） |
| `game/Menu.hpp` | `Menu::open/update/draw/...`，`Page` 决定画哪一页（`Main` / `Ffa` / `Select` / `Roster` / `Maps` / `Events`）；`draw(..., bool chineseLabels)` 决定界面语言；`wantsLanguageToggle()` 是右上角语言按钮的请求，`wantsFfa` / `wantsStart` / `wantsRoster` / `wantsMaps` / `wantsEvents` / `wantsBegin` / `wantsBack` 是页面切换请求（`ffaSelected()` 给多球混战页的勾选状态）；`setHazardSettings` / `hazardSettings` / `wantsHazardChange` / `clearHazardChange` 是随机事件页的设置读写（Menu 只拿副本，落盘归 Game）；`wantsNewMap` / `wantsEditMap` / `selectedMapId` / `selectMap` 是地图编辑器入口 |
| `game/BackgroundBalls.hpp` | `reset(seed)` / `ready()` / `update(seconds)` / `draw(renderer)` / `seed()`；两个纯物理球在 1280×720 空场里对撞，自带 `EventBus` / `Arena` / `World` / `Rng`，只给菜单当背景（ADR-020） |
| `game/Input.hpp` | `Input::sample()`；现阶段返回全零 —— 观战型没有玩家输入（ADR-016），接口只是预留 |
| `src/game/Forecast.hpp`（私有头，不进 `include/`） | `Forecast::run(lineup, map, pack, rngState, hazardSettings, alphas)` → `ForecastResult{ valid, truth, seconds, guesses }`；开局旁路重跑一整局拿真实冠军，并按每个 alpha 给一个「那一刻的领先者」（见不变量 28） |
| `src/game/Predictor.hpp`（私有头，不进 `include/`） | `PredictorBoard::reset()` / `observe(event, match, world, arena)` / `settle(match)` / `lines()` / `bestIndex()` / `totalTrials()`；五个只读模型的押注记录，只打日志、不画面板（见不变量 29） |

> 2026-11-15 拆出去的三个邻居：编辑器 → `editor.md`，控件箱（`GlassCard` / `UiText` / `Widgets`）→ `render.md`，用户偏好落盘 → `io.md`（ADR-035）。

## 不变量

1. 主循环里**物理步数只由 `Clock` 决定**，渲染帧率不影响结果。
2. 场景切换不重建 `ContentLoader`（热重载跨场景保持）。
3. `--autotest` 不创建窗口，输出机器可读的一行汇总（碰撞数、最长静默、总伤害、用时）——**未实现**，现在用 `--headless --seconds N` + 日志回归。
4. `Options::seed == 0` 时：`--headless` / `--screenshot` 用地图 `seed`（没有才用固定值 `20261124`，**不是时间戳**）；正常开窗口用时钟，所以每局出生与事件位置都不同。实际 seed 永远打一行 `seed = N` 日志，抄下来用 `--seed N` 能重放同一局。
5. 退出码：`0` 正常，`2` 初始化失败，`3` 内容致命错误。
6. 菜单帧**不推进**对局的 `Clock` 与物理：七个非对局页（主菜单 / 多球混战 / 选角 / 图鉴 / 地图 / 随机事件 / 编辑器）只跑 `Menu::update/draw` 或 `MapEditor::update/draw`（外加背景球自己的物理，见第 21 条），停留时间不计入对局。
7. `ESC` 不退出进程：对局内回选角页，编辑器中取消本次编辑（确认框开着就只关确认框），选角页 / 图鉴页 / 地图页回主菜单，主菜单里只关闭「退出确认框」。退出只有两条路——菜单里 `QUIT GAME` → `YES`，或关闭窗口。
8. `--headless` 一律不进菜单（没有输入来源，停在菜单等于空转）；`--no-menu` 直接开局；`--char/--enemy` 只作为菜单的预选项。
9. 左右两侧各自选角，允许同一个角色互打；同角色时右侧整体偏蓝以便区分。多球（`--ffa N`）时：
   前两个球用选中的左右角色，其余按 `ContentPack::characters` 的顺序补（不写死角色名）；
   同一个角色出现多次时，后出现的那个整体偏蓝。菜单仍然只能选两个，N > 2 只能从命令行进。
10. `Options::language` 默认 `"en"`：角色名/技能名画英文；`"zh"`（`--lang zh`）且系统有中文字体时才画中文。字体始终加载，缺字体只降级文字，不报错。
11. `--screenshot` 在游戏时间达到 `shotAtSeconds`（默认 2 s，`--shot-at` 可改）时存一张 PNG 后退出；这个开关只影响截图，不改任何游戏逻辑。菜单里的游戏时间就是真实秒，所以默认行为仍是「2 秒后截菜单」。
12. 倍速只缩放「每帧喂给 `Clock` 的模拟时间」：固定步长仍是 1/120，每帧步数上限 16（8x × 60fps 的余量）。同一 seed 在任意倍速下推过的物理步序列一致，结算数值不变。入口有 `--speed` 和对局底部按钮（1x→2x→4x→8x 循环）；结算画面仍按真实秒（5 s），对局中按 `R` 重开或回菜单再开局都保留当前倍速，不写盘。
13. 窗口可自由缩放，`F11` 切换无边框全屏；`--fullscreen` 启动即全屏（`--headless` 时忽略）。**菜单固定 1280×720 逻辑分辨率**（所有页面布局按它写死）；**对局**用地图自己的逻辑分辨率，进出对局时调 `Renderer::setLogicalSize()` 切换。所有绘制与 HUD 坐标不随窗口变化。
14. 语言状态（`chinese`）由 `Game` 持有，菜单只通过 `wantsLanguageToggle()` 发请求；切换在当帧生效，不写盘。语言覆盖菜单、HUD、结算的所有固定文案（`render/ui/UiText.hpp`）和 content 里的角色/技能名；系统没有中文字体时不允许切到中文。
15. hit-stop：`Fx::consumeHitStop()` 返回剩余秒数，`Game` 用**真实秒**计时；期间不喂 `Clock`、不跑物理，也不丢时间。不要用负的 `Clock::tick`（会被丢弃）。
16. `--screenshot` 在 `endFrame()`（`SDL_RenderPresent`）**之前**读 backbuffer，之后才 break；截图不改变游戏逻辑。
17. 菜单只响应鼠标；键盘只有 `ESC`（主菜单关确认框 / 编辑器取消）和 `F11`（全屏）。没有 Enter / 方向键导航。
18. 地图编辑器只在 `Editor` 屏跑：`update` 收输入、`draw` 画；页面切换由 `Game` 根据 `MapEditor::finish()` 决定，编辑器自己不切屏。编辑器内部的规则（只有点保存才写盘、内置图只读、网格吸附）见 `editor.md`。
19. 保存 / 删除成功后必须 `loader.loadAll()`，并且**重新绑定** `left` / `right` / `map` 三个裸指针（它们指向 `ContentPack` 内部元素，`loadAll()` 之后全部悬空）。保存成功还要 `menu.selectMap(savedId)`，让地图页停在新图上。
20. 地图选择在**选角页**（`Menu` 的 `Select` 页底部那条），和地图页共用 `Menu::mapIndex_`；`FIGHT` 时 `Game` 用 `menu.selectedMapId()` 找 `MapDef`，找不到就拒绝开局。没指定 `--map` 时默认取第一个非 `custom-*` 的地图（ADR-018）。
21. 菜单背景球（`BackgroundBalls`）只画在**主菜单 / 选角 / 图鉴 / 地图 / 随机事件**五页，编辑器和对局不画；它有自己的 `World` 与 `Rng`（固定 seed），**不消耗对局 Rng**，也不进 `Clock` 的对局时间。画在 `beginFrame()` 之后、`Menu::draw()` 之前，面板压在球上面（ADR-020）。
22. 所有卡片 / 面板 / 按钮统一用 `render/ui/GlassCard.hpp` 的 `glass::drawCard` 画，不要再用 `drawRect + drawRectLines` 拼直角卡片。小格子（tile、工具栏胶囊）关掉阴影（`Style::shadowOn = false`），它们挨得近，阴影会糊到邻居上（ADR-021）。
23. 随机事件设置（`HazardSettings`）归 `Game` 持有：`menu.setHazardSettings()` 给界面一份副本，界面改完置 `wantsHazardChange()`，`Game` 取回后 `usersettings::saveHazardSettings()` 落盘，并在下一次 `setupMatch()` 里 `match.hazards().setSettings()`。**不让 `Menu` 碰文件、也不让设置影响正在打的那一局**（下一局才生效）。
24. 设置文件坏了 / 写不进去不能挡住游戏：读失败就退回默认（每局 3 个、全开），写失败只 `warn`。落盘位置按 `%LOCALAPPDATA%\OrbDuel\events.json` → `<cwd>\user\events.json` 的顺序找第一个能写的。
25. `--ffa N` 把一局改成 N 球自由混战（夹到 `[2, kMaxFighters]`，默认 2）。N = 2 的代码路径与加这个开关之前逐行等价（血条、技能条、脱困点全都不变）；N > 2 时 HUD 换成顶部一排等宽血条（名字在条下、血量在条内），技能冷却条与脱困点不画。
26. 多球混战页（主菜单第二个按钮 `FREE FOR ALL`）是 `--ffa` 的可视化入口：左边角色网格点一下加入 / 移出（每个角色最多一次，最多 `kMaxFighters` 个），右边按 P1..Pn 列出已选，底部地图条与选角页共用 `mapIndex_`；**选不够 2 个时 FIGHT 画成灰的、点了不开**。勾选状态跨 `menu.open()` 保留（只按角色数量重建），所以打完一局回来还是刚才那套阵容。从这一页开的局，`ESC` 和结算返回都回这一页，不回落选角页。
27. 开场动画（`kIntroSeconds = 1.2`，两拍 `kIntroBlinkPeriod = 0.6`）：`setupMatch()` 把 `introLeft` 置满并立刻放第一拍，之后每拍在出生点放一圈扩散环 + 粒子；球体每拍前半段实心、后半段压暗，并画一条指向初速方向的短线 + 端点。
    期间**不喂 `Clock`、不调 `match.update()` / `world.step()`**，所以 `match.elapsed()` 停在 0.0、缩圈 / 冷却 / 随机事件都没开始——「开场动画不占对局时间」。特效靠 `fx.update(frameSeconds)` 自己推进（`frozen` 分支不推）。
    按**真实秒**走，不受倍速影响；`--headless` 不放（`introEnabled = !options.headless`）；每次 `setupMatch()`（含 `R` 重开、换图开局）都重放。
28. 开局旁路模拟（`src/game/Forecast.hpp`，game 私有类）：`setupMatch()` 在正式 `match.setup()` **之前**取 `rng.state()`，用 `Rng::fromState()` 复制一条流（**不能** `Rng(state)`，那会再 mixSeed 一次，两条流就岔了），自己造一套 `EventBus` / `Arena` / `World` / `Match` 把整局重跑一遍。
    因为 OrbDuel 是确定性的（无玩家输入 + 固定 1/120 s 步长 + 唯一 `Rng`），跑出来的冠军**就是**这一局的结局，不是统计预测；正式对局结束时自检，模拟冠军 ≠ 实际冠军就 `warn`（说明旁路漏配了东西，比预测不准严重）。
    旁路期间 `log::setQuiet(true)` 跑完恢复；`--headless` 下同样跑；重跑不动正式对局那条 `Rng`。
    顺带：`--headless` 的结算不再等 `kReturnToSelectSeconds` 那 5 秒（没有画面，等了白等），回归跑得更快。
    `ForecastResult::guesses` 按传入的 alphas 各给一个「那一刻血比例领先者」：alpha 越小越不准，命中率随 alpha 单调上升 —— 这是给「需要会猜错的模型」准备的难度旋钮，标定表见 `docs/STATUS.md`。
29. 夺冠预测器（`src/game/Predictor.hpp`）：订阅除 `RoundEnd` 外的全部事件，**每个事件之后**让五个模型各押一次「谁会赢」，所以押注次数 = 事件条数（一局几千次，不是几千秒）。
    五个模型只看公开状态：`BASELINE` 永远押 1 号球、`HP` 押血比例最高、`MOMENTUM` 押最近 3 秒血掉得最少、`SURVIVAL` 押血过半且离场地中心最近、`ANTI-LEAD` 押领先者之外的第二名。
    只读 `Match` / `World` / `Arena`，不写任何状态，也不消耗 `Rng` —— 同 seed 的物理与伤害序列必须逐字节不变。
    **不画面板**：成绩只走 `log`（每个模型一行 `predict <NAME>: hits/trials (%), early %, winner=#i`），结算页仍然只有名字 + WINS + 倒计时。

## 禁止

- 在 `Game` 里写伤害公式、碰撞公式
- 用 `std::this_thread::sleep` 控制帧率（用 `SDL_RENDERER_PRESENTVSYNC` 或 `SDL_GetTicks`）
- 把 `main()` 写成 300 行

## 验收

- 干净 clone + `build.ps1` + 双击 exe 能跑
- 主菜单可点：开始游戏 / 查看角色 / 查看地图 / 随机事件 / 退出（确认框）；选角页左右各切角色、`FIGHT` 开局；图鉴页/地图页点左侧网格换当前项；随机事件页点整行开关 + 两个步进器（`PER MATCH` 每局数量、`INTERVAL` 间隔）改一改，改完立刻落盘；结算 5 秒自动回选角页
- 地图页右下角「新建地图」→ 编辑器：放圆 / 横条 / 竖条（中心吸到格线交点）、拖动、右键删、拖出生点与箭头、切尺寸/配色/缩圈 → 保存后回地图页，列表里多一张带 `CUSTOM` 角标的新图并自动选中
- 选中自建图时地图页出现「编辑」；编辑器左上「删除此图」要过一次确认框
- 同 seed 下 `--headless --seconds 60` 与 `--headless --seconds 60 --speed 8` 的日志 `elapsed` / `hits` / `hp0` / `hp1` 完全一致
- `--autotest 600` 在 10 秒内跑完（120 Hz × 600 s 的物理，允许加速）——**未实现**：`Options::autotestSeconds` 还没有解析入口
- 关闭窗口不崩溃
