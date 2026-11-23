# 契约：game

**Owner**：B　**依赖**：全部　**被依赖**：无（可执行入口）

## 职责

- 解析命令行（`--seed` / `--char` / `--enemy` / `--map` / `--ffa` / `--no-menu` / `--headless` / `--seconds` / `--screenshot` / `--shot-at` / `--lang` / `--speed` / `--fullscreen` / `--no-audio` / `--audio-log` / `--selftest`）
- 装配：`ContentLoader` → `World` → `Match` → `Renderer` → `Fx` → `Audio`
- 主循环：帧计时 → `Clock` → 固定步推进 → 渲染
- 场景切换：主菜单 / 竞猜赛前面板 / 选角页 / 图鉴页 / 地图页 / 多球混战页 / 团队作战页 / 设置页（随机事件 / 音效两个页签）（`Menu` 的十个 `Page`）/ 地图编辑器 / 对局 / 结算；观战结算 5 秒后自动回选角页（多球混战 / 团队作战开的局回原页）；竞猜结算停住等按钮
- 随机事件设置的持有与落盘（`io/UserSettings.hpp`：`%LOCALAPPDATA%\OrbDuel\events.json`，写不进去退到 `<cwd>\user\events.json`）
- 音量设置的持有与落盘（同一套目录，`sound.json`）+ 音频层的生命周期、BGM 跟随屏幕、`M` 键静音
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
| `game/Game.hpp` | `Game::run(const Options&)`、`Options`（含 `startInMenu` / `headless` / `language` / `screenshotPath` + `shotAtSeconds` / `speed` / `fullscreen` / `fighters` / `relaySpec` / `noAudio` / `audioLog`） |
| `game/Menu.hpp` | `Menu::open/update/draw/...`，`Page` 决定画哪一页（`Main` / `Betting` / `Ffa` / `Teams` / `Select` / `Roster` / `Maps` / `Events` / `SoundLab` / `Settings`）；`draw(..., bool chineseLabels)` 决定界面语言；`wantsLanguageToggle()` 是右上角语言按钮的请求，`wantsFfa` / `wantsTeams` / `wantsStart` / `wantsBetting` / `wantsRoster` / `wantsMaps` / `wantsSettings` / `wantsBegin` / `wantsBack` 是页面切换请求（`ffaSelected()` 给多球混战页的勾选状态，`teamCount()` / `teamOrder(k)` / `relayEnabled()` 给团队作战页：队数 2~4、每队一份**按入场顺序**排好的角色下标名单，同一角色可同时在多队；`relayEnabled()` 打开时锁 2 队、每队同时只上 1 个）；`setSettingsTab` / `settingsTab` / `clearSettingsRequest` 是设置页的页签（0 = 随机事件，1 = 音效）；`setHazardSettings` / `hazardSettings` / `wantsHazardChange` / `clearHazardChange` 是随机事件页的设置读写（Menu 只拿副本，落盘归 Game）；`wantsNewMap` / `wantsEditMap` / `selectedMapId` / `selectMap` 是地图编辑器入口；`setSoundVolume` / `soundVolume` / `wantsSoundChange` / `clearSoundChange` 是右上角 SOUND 按钮的请求（真音量与落盘归 Game）；`setSoundFiles` / `setAudioAvailable` / `wantsPreview` / `previewPath` / `clearPreview` / `bgmRequest` / `clearBgmRequest` 是音效页签（清单由 Game 扫盘后灌入，Menu 不碰文件系统；试听与换曲由 Game 调 `Audio` 完成）；`setSoundBindings` / `wantsBind` / `bindSlot` / `bindClear` / `clearBind` / `selectedSoundPath` 是音效绑定（绑定表归 Game，落盘 `sound_map.json`） |
| `game/Menu.hpp`（竞猜面板） | `Page::Betting`；`openBetting(leftId, rightId, balance)` 由 Game 灌双方与余额；`wantsBettingStart()`；`bettingSide()`（0 = A / 1 = B / -1 未选）、`bettingStake()`（10/50/100/200 四档）、`bettingInsured()`、`bettingPremium()`（50/50 精算价）、`bettingLeftId()` / `bettingRightId()`；Game 用这些值调 `BetBook::placeMain()`，Menu 不碰钱包 |
| `game/BackgroundBalls.hpp` | `reset(seed, pack)` / `ready()` / `update(seconds)` / `draw(renderer, assets, contentRoot)` / `seed()`；两个随机角色在 1280×720 空场里真打（`Match` demo 模式：不吃伤害 / 不缩圈 / 不结算），自带 `EventBus` / `Arena` / `World` / `Match` / `Rng`，只给菜单当背景（ADR-057，取代 ADR-020 的纯物理球） |
| `game/Input.hpp` | `Input::sample()`；现阶段返回全零 —— 对局内零输入（ADR-016），接口只是预留；竞猜模式的下注是局外输入，不走这里（ADR-062） |
| `src/game/Forecast.hpp`（私有头，不进 `include/`） | `Forecast::run(lineup, map, pack, rngState, hazardSettings, alphas)` → `ForecastResult{ valid, truth, seconds, guesses }`；开局旁路重跑一整局拿真实冠军，并按每个 alpha 给一个「那一刻的领先者」（见不变量 28） |
| `src/game/Predictor.hpp`（私有头，不进 `include/`） | `PredictorBoard::reset()` / `observe(event, match, world, arena)` / `settle(match)` / `lines()` / `bestIndex()` / `totalTrials()`；五个只读模型的押注记录，只打日志、不画面板（见不变量 29） |

> 2026-11-15 拆出去的三个邻居：编辑器 → `editor.md`，控件箱（`GlassCard` / `UiText` / `Widgets`）→ `render.md`，用户偏好落盘 → `io.md`（ADR-035）。

## 不变量

1. 主循环里**物理步数只由 `Clock` 决定**，渲染帧率不影响结果。
2. 场景切换不重建 `ContentLoader`（热重载跨场景保持）。
3. `--autotest` 不创建窗口，输出机器可读的一行汇总（碰撞数、最长静默、总伤害、用时）——**未实现**，现在用 `--headless --seconds N` + 日志回归。
4. `Options::seed == 0` 时：`--headless` / `--screenshot` 用地图 `seed`（没有才用固定值 `20261124`，**不是时间戳**）；正常开窗口用时钟，所以每局出生与事件位置都不同。非竞猜局打一行 `seed = N` 日志（从菜单启动的运行推迟到玩家开局那一刻打），抄下来用 `--seed N` 能重放同一局；**竞猜局不打**（`BETTING_MODE.md` §11）。
5. 退出码：`0` 正常，`2` 初始化失败，`3` 内容致命错误。
6. 菜单帧**不推进**对局的 `Clock` 与物理：十个非对局页（主菜单 / 竞猜赛前面板 / 多球混战 / 团队作战 / 选角 / 图鉴 / 地图 / 设置 / 编辑器；设置页内部再分随机事件 / 对局规则 / 音效三个页签）只跑 `Menu::update/draw` 或 `MapEditor::update/draw`（外加背景球自己的物理，见第 21 条），停留时间不计入对局。
7. `ESC` 不退出进程：对局内回开局的页面（选角页 / 多球混战页 / 团队作战页）；**竞猜对局**先弹确认框，确认后注单作废、钱不退，回主菜单；竞猜赛前面板回主菜单；编辑器中取消本次编辑（确认框开着就只关确认框），选角页 / 图鉴页 / 地图页 / 团队作战页 / 设置页回主菜单，主菜单里只关闭「退出确认框」。退出只有两条路——菜单里 `QUIT GAME` → `YES`，或关闭窗口。
8. `--headless` 一律不进菜单（没有输入来源，停在菜单等于空转）；`--no-menu` 直接开局；`--char/--enemy` 只作为菜单的预选项。
9. 左右两侧各自选角，允许同一个角色互打；同角色时右侧整体偏蓝以便区分。多球（`--ffa N`）时：
   前两个球用选中的左右角色，其余按 `ContentPack::characters` 的顺序补（不写死角色名）；
   同一个角色出现多次时，后出现的那个整体偏蓝。菜单仍然只能选两个，N > 2 只能从命令行进。
10. `Options::language` 默认 `"en"`：角色名/技能名画英文；`"zh"`（`--lang zh`）且系统有中文字体时才画中文。字体始终加载，缺字体只降级文字，不报错。
11. `--screenshot` 在游戏时间达到 `shotAtSeconds`（默认 2 s，`--shot-at` 可改）时存一张 PNG 后退出；这个开关只影响截图，不改任何游戏逻辑。菜单里的游戏时间就是真实秒，所以默认行为仍是「2 秒后截菜单」。
12. 倍速只缩放「每帧喂给 `Clock` 的模拟时间」：固定步长仍是 1/120，每帧步数上限 16（8x × 60fps 的余量）。同一 seed 在任意倍速下推过的物理步序列一致，结算数值不变。入口有 `--speed` 和对局底部按钮（1x→2x→4x→8x 循环）；观战结算画面按真实秒（5 s），对局中按 `R` 重开或回菜单再开局都保留当前倍速，不写盘。**竞猜对局禁用 `R`**（设计稿 §11），结算页也不走 5 秒自动返回。
13. 窗口可自由缩放，`F11` 切换无边框全屏；`--fullscreen` 启动即全屏（`--headless` 时忽略）。**菜单固定 1280×720 逻辑分辨率**（所有页面布局按它写死）；**对局**用地图自己的逻辑分辨率，进出对局时调 `Renderer::setLogicalSize()` 切换。所有绘制与 HUD 坐标不随窗口变化。
14. 语言状态（`chinese`）由 `Game` 持有，菜单只通过 `wantsLanguageToggle()` 发请求；切换在当帧生效，不写盘。语言覆盖菜单、HUD、结算的所有固定文案（`render/ui/UiText.hpp`）和 content 里的角色/技能名；系统没有中文字体时不允许切到中文。
15. hit-stop：`Fx::consumeHitStop()` 返回剩余秒数，`Game` 用**真实秒**计时；期间不喂 `Clock`、不跑物理，也不丢时间。不要用负的 `Clock::tick`（会被丢弃）。
16. `--screenshot` 在 `endFrame()`（`SDL_RenderPresent`）**之前**读 backbuffer，之后才 break；截图不改变游戏逻辑。
17. 菜单只响应鼠标；键盘只有 `ESC`（主菜单关确认框 / 编辑器取消）和 `F11`（全屏）。没有 Enter / 方向键导航。
18. 地图编辑器只在 `Editor` 屏跑：`update` 收输入、`draw` 画；页面切换由 `Game` 根据 `MapEditor::finish()` 决定，编辑器自己不切屏。编辑器内部的规则（只有点保存才写盘、内置图只读、网格吸附）见 `editor.md`。
19. 保存 / 删除成功后必须 `loader.loadAll()`，并且**重新绑定** `left` / `right` / `map` 三个裸指针（它们指向 `ContentPack` 内部元素，`loadAll()` 之后全部悬空）。保存成功还要 `menu.selectMap(savedId)`，让地图页停在新图上。
20. 地图选择在**选角页**（`Menu` 的 `Select` 页底部那条），和地图页共用 `Menu::mapIndex_`；`FIGHT` 时 `Game` 用 `menu.selectedMapId()` 找 `MapDef`，找不到就拒绝开局。没指定 `--map` 时默认取第一个非 `custom-*` 的地图（ADR-018）。
21. 菜单背景（`BackgroundBalls`）只画在**主菜单 / 选角 / 图鉴 / 地图 / 多球混战 / 团队作战 / 设置**这些非编辑器、非对局的页面，编辑器和对局不画；它有自己的 `World` / `Match` / `Rng`（固定 seed），**不消耗对局 Rng**，也不进对局 `Clock` 的时间；`Match` 是 demo 模式（`setDemoMode(true)`）：不吃伤害、不缩圈、不结算，所以角色永远打不死。画在 `beginFrame()` 之后、`Menu::draw()` 之前，最后压一层半透明（ADR-057）。
22. 所有卡片 / 面板 / 按钮统一用 `render/ui/GlassCard.hpp` 的 `glass::drawCard` 画，不要再用 `drawRect + drawRectLines` 拼直角卡片。小格子（tile、工具栏胶囊）关掉阴影（`Style::shadowOn = false`），它们挨得近，阴影会糊到邻居上（ADR-021）。
23. 随机事件设置（`HazardSettings`）归 `Game` 持有：`menu.setHazardSettings()` 给界面一份副本，界面改完置 `wantsHazardChange()`，`Game` 取回后 `usersettings::saveHazardSettings()` 落盘，并在下一次 `setupMatch()` 里 `match.hazards().setSettings()`。**不让 `Menu` 碰文件、也不让设置影响正在打的那一局**（下一局才生效）。
24. 设置文件坏了 / 写不进去不能挡住游戏：读失败就退回默认（每局 3 个、全开），写失败只 `warn`。落盘位置按 `%LOCALAPPDATA%\OrbDuel\events.json` → `<cwd>\user\events.json` 的顺序找第一个能写的。
25. `--ffa N` 把一局改成 N 球自由混战（夹到 `[2, kMaxFighters]`，默认 2）。N = 2 的代码路径与加这个开关之前逐行等价（血条、技能条、脱困点全都不变）；N > 2 时 HUD 换成顶部一排等宽血条（名字在条下、血量在条内），技能冷却条与脱困点不画。
26. 多球混战页（主菜单第二个按钮 `FREE FOR ALL`）是 `--ffa` 的可视化入口：左边角色网格点一下加入 / 移出（每个角色最多一次，最多 `kMaxFighters` 个），右边按 P1..Pn 列出已选，底部地图条与选角页共用 `mapIndex_`；**选不够 2 个时 FIGHT 画成灰的、点了不开**。勾选状态跨 `menu.open()` 保留（只按角色数量重建），所以打完一局回来还是刚才那套阵容。从这一页开的局，`ESC` 和结算返回都回这一页，不回落选角页。
26b. 团队作战页（主菜单第三个按钮 `TEAM BATTLE`，`Screen::Teams` / `Page::Teams`）：顶部 2/3/4 三颗按钮定队伍数（默认 2，只画启用中的框），下面每个队一个框、框里**列出全部角色**，点一下加入 / 移出该队；**同一个角色可以同时在多个队**（镜像对战），所以名单是每队一份、互不排斥。底部 BACK + 地图条（和混战页共用 `mapIndex_`）+ FIGHT。
    `FIGHT` 的条件是**每个启用中的队都 ≥ 1 人**且总数 ≤ `kMaxFighters`（不满足就画灰、点了不开）；减队时被砍掉那几队的名单清空（角色退回未分配）。
    开局的球序号 = 依次遍历 0..队数-1、每队按角色顺序；`Game` 同时把队号表交给 `Match::setup(..., teams)`，队号 0..3 对应 RED / BLUE / GREEN / YELLOW。从这一页开的局，`ESC` 和结算返回都回这一页。
    对局里每个球外面套一圈队伍色（画在身体循环之后，三条绘制路径都能看到）；结算报队名（`TEAM RED WINS`）而不是角色名。**团队战不跑旁路预测**（见第 28 条）。
    26c. 接力（车轮战，ADR-051）：Teams 页顶部多一颗 `RELAY` 开关（打开锁 2 队），角色卡点一下入**队尾**、左上角标序号、卡面左下角 ↑↓ 调顺序。`Game` 把每队的 `teamOrder()` 按「队 0 全部 → 队 1 全部、队内保序」拼成 `lineup`，把球序号表交给 `Match::setRelayPlan()`；名单不完整就退回普通对局。对局 HUD 强制走 1v1 左右布局（`fighterCount > 2 && !relay` 才画多球条），顶部两排 20px 头像徽章（在场亮 / 待命半透明 / 阵亡红叉）、`ROUND n`、`NEXT: 名字`、`SUDDEN DEATH`；结算报「剩 2 / 3」。接力不跑旁路预测（团队战一样）。
    入口还有 `--relay "a,b|c,d"`：竖线分队、逗号是入场顺序、元素是角色 id；给了就直接开局并跳过主菜单，配合 `--headless --seconds N` 做回归。
27. 开场动画（`kIntroSeconds = 1.2`，两拍 `kIntroBlinkPeriod = 0.6`）：`setupMatch()` 把 `introLeft` 置满并立刻放第一拍，之后每拍在出生点放一圈扩散环 + 粒子；球体每拍前半段实心、后半段压暗，并画一条指向初速方向的短线 + 端点。
    期间**不喂 `Clock`、不调 `match.update()` / `world.step()`**，所以 `match.elapsed()` 停在 0.0、缩圈 / 冷却 / 随机事件都没开始——「开场动画不占对局时间」。特效靠 `fx.update(frameSeconds)` 自己推进（`frozen` 分支不推）。
    按**真实秒**走，不受倍速影响；`--headless` 不放（`introEnabled = !options.headless`）；每次 `setupMatch()`（含 `R` 重开、换图开局）都重放。
28. 开局旁路模拟（`src/game/Forecast.hpp`，game 私有类）：`setupMatch()` 在正式 `match.setup()` **之前**取 `rng.state()`，用 `Rng::fromState()` 复制一条流（**不能** `Rng(state)`，那会再 mixSeed 一次，两条流就岔了），自己造一套 `EventBus` / `Arena` / `World` / `Match` 把整局重跑一遍。
    因为 OrbDuel 是确定性的（无玩家输入 + 固定 1/120 s 步长 + 唯一 `Rng`），跑出来的冠军**就是**这一局的结局，不是统计预测；正式对局结束时自检，模拟冠军 ≠ 实际冠军就 `warn`（说明旁路漏配了东西，比预测不准严重）。
    旁路期间 `log::setQuiet(true)` 跑完恢复；`--headless` 下同样跑；重跑不动正式对局那条 `Rng`。
    **团队战不跑**：`Forecast` 内部每个球自成一队，算出来的冠军和按队判的终局对不上，`lineupTeams` 非空时直接跳过并打一行 `forecast: 团队战不预测`。
     **竞猜局不跑**（`BETTING_MODE.md` §11）：旁路模拟能把整局重跑一遍，等于提前看答案；`bettingMatch` 为真时既不调 `Forecast::run()`，也不写任何 `forecast:` 行。
     菜单启动的运行会在菜单出来之前做一次空转装配（玩家真开局会重建），那一次也不跑旁路，所以竞猜运行的日志里不会混进 `forecast:` 行。
    顺带：`--headless` 的结算不再等 `kReturnToSelectSeconds` 那 5 秒（没有画面，等了白等），回归跑得更快。
    `ForecastResult::guesses` 按传入的 alphas 各给一个「那一刻血比例领先者」：alpha 越小越不准，命中率随 alpha 单调上升 —— 这是给「需要会猜错的模型」准备的难度旋钮，标定表见 `docs/STATUS.md`。
29. 夺冠预测器（`src/game/Predictor.hpp`）：订阅除 `RoundEnd` 外的全部事件，**每个事件之后**让五个模型各押一次「谁会赢」，所以押注次数 = 事件条数（一局几千次，不是几千秒）。
    五个模型只看公开状态：`BASELINE` 永远押 1 号球、`HP` 押血比例最高、`MOMENTUM` 押最近 3 秒血掉得最少、`SURVIVAL` 押血过半且离场地中心最近、`ANTI-LEAD` 押领先者之外的第二名。
    只读 `Match` / `World` / `Arena`，不写任何状态，也不消耗 `Rng` —— 同 seed 的物理与伤害序列必须逐字节不变。
    **不画面板**：成绩只走 `log`（每个模型一行 `predict <NAME>: hits/trials (%), early %, winner=#i`），结算页仍然只有名字 + WINS + 倒计时。

30. 音频（`src/audio/Audio.hpp`，ADR-041）：`Game` 持有唯一的 `Audio`，`init(loader.root(), volume)` 之后 `bind(events)`，
    每帧按屏幕推 `setBgm()`（菜单类页面 → `Menu`；对局中 → `Match`；结算 → `None`）。菜单曲 / 对局曲 / 静音都是同一条幂等调用。
31. 音频起不来（没声卡、缺 `SDL2_mixer.dll`、内容缺文件）**不能影响任何玩法**：`init()` 返回 `false` 后所有调用都是空操作，
    日志里只有 `warn`。`--headless`、`--screenshot`、`--no-audio` 三种模式**不初始化**音频。
32. 音量所有权在 `Game`：主菜单右上 `SOUND` 按钮循环 `0 → 33 → 66 → 100 → 0`，对局中 `M` 键在原档位与 0 之间切；
    两条路都走同一份状态，并立刻落盘到 `%LOCALAPPDATA%\OrbDuel\sound.json`（照 `io/UserSettings` 的候选目录）。
    改音量时先 `setVolume` 再放试听音，**不能**为了试听临时改全局音量。
    BGM 总开关也在同一份存档里（`bgm` 字段）：主菜单右上的 `BGM ON/OFF` 和试听页顶栏那颗是同一个状态，
    关掉后每帧推 `Bgm::None`（音效照放），开回来下一帧按屏幕重新推曲；试听页里点 `MENU BGM / MATCH BGM`
    属于显式请求，**关着 BGM 也能试听**（那一页本来就不跑每帧兜底）。
33. 技能施放音色只认内容里的 `SkillDef::sfx`（`laser` / `energy` / `dark`，空 = 不出声）；
    `Game` 在 `SkillCast` 订阅里连同技能名飘字一起转给 `Audio::playCast()`，具体音效文件归 `audio` 管。
34. 设置页（`Screen::Settings`，主菜单第六个按钮 `SETTINGS` 进）：顶部两个页签，`settingsTab()` 0 = 随机事件、
    1 = 音效；`Menu` 的 `update/draw` 收到 `Page::Settings` 时先画 / 先判页签，再把内容转发给 `Page::Events` /
    `Page::SoundLab` 那两块逻辑（这两页不再有独立入口，也不再有主菜单右上角的 `SOUND LAB` 按钮）。
    音效页签的清单：`Game` 在**启动时和每次进设置页前**用 `<filesystem>` 递归扫 `<content>/audio/` 下的
    `.ogg` / `.wav`，按「目录 → 文件名」排序后 `menu.setSoundFiles()`（重扫时尽量停在原来的目录上，
    方便一边往目录里塞文件一边试听）；`Menu` 只显示文件名 / 目录名并发出请求，`Game` 收到 `wantsPreview()`
    后调 `Audio::previewFile()` 现载现播（不做间隔限流：试听要的是「点了就响」）。`bgmRequest()` 0/1/2 =
    菜单曲 / 对局曲 / 关，允许打断菜单曲且**离开页面不恢复**。
    **音效页签不跑每帧的 `setBgm()` 兜底**——否则菜单曲会立刻把点出来的对局曲顶回去；回到别的页面后
    照常按屏幕推 BGM。
    绑定：中间一列是 16 个游戏音效槽位（`kSfxSlotCount`，顺序 = `Game` 的 `kSfxSlots` = `UiText` 的槽位文案，
    `static_assert` 兜着）：12 个有内置默认（轻/重撞击、撞墙、技能命中、技能爆开、KO、开场、胜利、失败、
    选择、换角色、受击），4 个是**留空的位置**——`UI CLICK`（菜单里任何控件被点中）、`PAGE SWITCH`
    （菜单类页面之间切换）、`OBSTACLE`（缩圈压碎障碍）、`SKILL CAST`（任意技能施放），在绑定之前它们**不出声**。
    选槽位 + 选文件 → `wantsBind()`：`Game` 把绝对路径换成相对 content 根的路径，
    调 `Audio::bindOverride()` 立刻生效，成功才写 `sound_map.json`（`usersettings::saveSoundMap`）；
    `bindClear()` = 清掉该槽位、回内置默认。启动时读 `sound_map.json` 逐条套上，文件已不存在的项
    清掉并回写——宁可回到默认音，也不要那个槽位静音。
    点击 / 切页的判定都在 `Game`：`menu.update()` 之后把全部请求标志 OR 成一次「点击」，处理完请求再
    `playSfx(Sfx::UiClick)`；`lastFrameScreen` 与当前 `screen` 不同且两端都不是对局时 `playSfx(Sfx::UiPage)`。
    `Sfx::SkillCast` 在 `SkillCast` 订阅里无条件先放一次，再按内容 `sfx` 放 `playCast()`。
    选择音分两级：`wantsSelect()` = 任一列表项被选中（角色格子、地图格子/箭头、混战勾选、试听页目录/槽位），
    `wantsCharSelect()` = 选中的角色变了（选角页左右两侧、图鉴页）；两者都只在本帧真的变了时置位，
    由 `Game` 放 `Sfx::UiSelect` / `Sfx::CharSelect` 后 `clearSelectionSounds()`。
    试听页的清单**排除** `kenney/voiceover-pack/`（念单词的人声，挑拟音时容易混淆），文件本身仍留在 content 里。
35. 竞猜模式（ADR-062 阶段 2）：主菜单 `BETTING` 进 `Screen::Betting` / `Page::Betting`，`Game` 从内容包随机挑两个不同角色，钱包与注单只在本次运行内保留（**不落盘**）。
    赛前赔率固定 50/50（`vig` 来自 `content/betting/economy.json`，两边 `1/(0.5×(1+vig))`）；押 A/B 由 `BetBook::placeMain()` 扣注金与保费，保险只保主注。
    对局中 `Match::elapsed()` 落在两段窗口（`window1At` 起 `windowSeconds`、再 +15 s 起同样长）时 HUD 出现 ADD，**每段窗口只能加一次**、只能加同一边；当前赔率按 `liveProbability()` + `oddsFromProbability()` 实时算。
    竞猜对局**禁用 `R`**；ESC 先弹确认框，确认后 `BetBook::reset()`（钱不退）回主菜单。对局结束时按 `winnerId` 调一次 `BetBook::settle()`；结算页停住等 `NEXT ROUND` / `MAIN MENU`，不走观战的 5 秒自动返回。
    阶段 2 不做：情报 / 商店、`winrates.json`、钱包落盘。阶段 2.5（反作弊）已做：竞猜局隐藏 seed、禁用 `Forecast`。
    注额六颗按钮：`10/50/100/200` 四档 + `ALL IN`（`Odds::allInStake()` 解方程、向下取整到 1 币）+ `HALF`（余额一半，向下取整到 10）；
    两个都是"改注额"而不是直接下注，算出来低于 `minStake` 时不生效；全押 / 半押的注额可以超过 `maxStake`（`placeMain(..., allowAboveMax = true)`），
    ADD 窗口仍只用当前注额且受 `maxStake` 限制。初始资金由 `content/betting/economy.json` 的 `startingCash`（现在 200）决定。
    终结方式在设置页的 `MATCH` 页签（缩圈 / 全图毒物），存在 `events.json` 的 `endgame` 字段；默认缩圈，观战回归靠这个默认值保持不变。
    全图毒物时 HUD 顶部显示 `TOXIC -N/s` 并在世界层盖一层淡紫，`Match::setPoisonEndgame()` 生效。

## 禁止

- 在 `Game` 里写伤害公式、碰撞公式
- 用 `std::this_thread::sleep` 控制帧率（用 `SDL_RENDERER_PRESENTVSYNC` 或 `SDL_GetTicks`）
- 把 `main()` 写成 300 行

## 验收

- 干净 clone + `build.ps1` + 双击 exe 能跑
- 主菜单可点：开始游戏 / 竞猜 / 多球混战 / 团队作战 / 查看角色 / 查看地图 / 设置 / 退出（确认框）；右上角 SOUND 按钮点一下换一档并试听、`BGM` 开关关背景音乐、对局里 `M` 静音；设置页两个页签可来回切（随机事件改完立刻落盘、音效页签点文件名即播）；选角页左右各切角色、`FIGHT` 开局；图鉴页/地图页点左侧网格换当前项；观战结算 5 秒自动回选角页
- 竞猜：主菜单 `BETTING` → 赛前面板（两张球卡 / 1.90 / 四档注额 / 押 A/B / 保险保费）→ START 扣钱开局；15–20 s、30–35 s 出现 `ADD` 且只能同边；ESC 确认后回主菜单、余额不退；结算页显示押注 / 输赢 / 返还 / 盈亏 / 余额，`NEXT ROUND` 回赛前面板且余额保留
- 团队作战页：2/3/4 切队伍数（只画启用的框）、点框里的角色加入/移出该队（同一角色可跨队）、每队都有人时 `FIGHT` 可点；开局后场上每球带一圈队伍色，队友互撞不掉血，结算显示队名且两个队友都活着时会正常结束
- 设置页 → 音效页签：点文件名立刻出声、`PREV` / `NEXT` 翻页；选槽位 → 选文件 → `BIND` 后 `sound_map.json` 出现该槽位；重开游戏绑定还在；把绑定的文件删掉再启动 → 日志一行「绑定文件读不到，回退内置默认」，`sound_map.json` 里那条被清掉，槽位回到默认音
- 地图页右下角「新建地图」→ 编辑器：放圆 / 横条 / 竖条（中心吸到格线交点）、拖动、右键删、拖出生点与箭头、切尺寸/配色/缩圈 → 保存后回地图页，列表里多一张带 `CUSTOM` 角标的新图并自动选中
- 选中自建图时地图页出现「编辑」；编辑器左上「删除此图」要过一次确认框
- 同 seed 下 `--headless --seconds 60` 与 `--headless --seconds 60 --speed 8` 的日志 `elapsed` / `hits` / `hp0` / `hp1` 完全一致
- `--autotest 600` 在 10 秒内跑完（120 Hz × 600 s 的物理，允许加速）——**未实现**：`Options::autotestSeconds` 还没有解析入口
- 关闭窗口不崩溃
