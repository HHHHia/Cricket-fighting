# tools/tournament —— 批量胜率采集器

`orbduel.exe --headless` 仍然是「按帧喂时钟」的循环：一局 60 s 游戏时间至少等 7.5 s（8x 的上限，
再高会丢物理步）。这里把同一个固定步长循环连续跑完，不建窗口、不链 SDL、不等时间——实测约
**3 ms 一局**，所以「1v1 全对阵 + FFA 全组合」从几小时降到几十秒。

循环顺序与 `Game.cpp` 的对局分支、`src/game/Forecast.cpp` 的旁路模拟一致：
`match.update → world.step → arena.update → 压碎事件 → dispatch`。

## 跑

```powershell
.\tools\winrate.ps1 -Quick            # 每格 96 局（±10%），约 20~40 秒
.\tools\winrate.ps1                   # 每格 384 局（±5%），约 1~3 分钟
.\tools\winrate.ps1 -Mode 1v1 -Quick  # 只测 1v1
.\tools\winrate.ps1 -Map all -Quick   # 三张图都测
.\tools\winrate.ps1 -Resume           # 续跑：跳过结果文件里已有的格
.\tools\winrate.ps1 -ReportOnly       # 不跑对局，只把最新结果重新出表
.\tools\winrate.ps1 -Verify           # 抽 14 局和 orbduel.exe --headless 对账
```

直接调采集器：

```powershell
.\build\bin\orbduel_tournament.exe --mode 1v1 --seeds 384
.\build\bin\orbduel_tournament.exe --mode ffa --sizes 3,4 --seeds 96 --map all
.\build\bin\orbduel_tournament.exe --list        # 角色 / 地图 / 组合数 / 内容哈希
```

默认口径（和 `docs/STATUS.md` 里的矩阵一致）：地图 `duel-basic`、每局 3 个随机事件（游戏默认）、
单局上限 180 s、1v1 两个顺序都跑 + 同角色镜像、FFA 每局按种子洗牌球序。
`--hazards 0` / `--hazard-kinds none` 可以关掉随机事件单独看角色强度。

## 调平衡：`tools/tune.py`

一条命令 = 一轮「改数值 → 分片并行跑 1v1 → 打印每角色边际」，也可以让它自己找数值：

```powershell
python tools\tune.py --baseline                        # 只测当前内容
python tools\tune.py --hp "colossus=316,hunter=-5%"    # 绝对值 / 相对值都行
python tools\tune.py --set "skills\vessel.json:damage=30"
python tools\tune.py --auto                            # 坐标下降，自己调 maxHp 到 50% 附近
```

默认 96 seed、按 CPU 核数分片（本机 12 核 → 6 片，全量约 8.6 秒；单进程约 35 秒）。
**只改 `maxHp` 时走增量**：只重跑「阵容里含这个角色」的 25 个格（2 400 局，约 1.8 秒），
其余格复用上一轮结果；判据是「内容指纹」（`character.json` 去掉 `maxHp` 后的哈希），
改了技能 / 地图就自动回全量。表里给胜率 / 与上轮差 / 镜像胜率 / 局数 / 当前 `maxHp`，
历史写 `build/winrate/tune/history.csv`。收尾复核用 `--seeds 384 --shard 8`（约 29 秒）。

`--auto` 的判据是「边际胜率与 50% 的平方偏差和」，一次只动一个角色、±6% 起、整轮无进展就减半；
`PROTECTED` 里列的克制（猎手→血蛭、堡垒→黑洞…）一旦跌破 60% 的候选直接丢弃。
**它只调血量**，技能数值仍要人定。

**改 `match` / `physics` / 本采集器之后先跑 `.\tools\winrate.ps1 -Verify`**：
这条对账会逐局比「采集器 vs `orbduel --headless`」，2026-11-18 就是它抓出采集器漏订阅
`WallBounce`（巨像的石柱在采集器里永远不生成）。

## 产物

`build/winrate/<内容哈希>/rows.jsonl`，第一行 meta，之后每局一行：

```json
{"kind":"row","mode":"ffa","map":"duel-basic","lineup":["cryo","bastion","lumen"],
 "seed":1000,"winner":1,"finished":true,"draw":false,"seconds":40.08,
 "hp":[0.0,15.5,0.0],"reason":"hp_zero"}
```

- `lineup` 是**实际球序**（FFA 洗过牌）；`winner` 是它的小标（`-1` 平局，`null` 没打完）。
- 内容哈希是 `content/` 所有文件的相对路径 + 大小 + 修改时间，所以别的会话改完内容会自动换目录，
  新旧结果不会混。
- `--resume` 按 `(模式, 阵容, 地图, 种子)` 去重；meta 里的哈希和当前内容不一致时**拒绝续跑**。

## 统计（`tools/tournament_report.py`）

- 1v1：有序对矩阵 + 边序偏置 + 镜像格（应≈50%）+ 每角色边际（Wilson / 按 seed 的 bootstrap）。
- FFA：每套阵容的夺冠概率向量 + 每角色按人数分层的边际（基线 `1/k`）。
- 平局算半胜；**没打完的局（超时）从分母里剔除**并单独报数，不悄悄算给任何一方。
- 木人桩默认从「每角色边际」里排除（它 1000 血又没有伤害源，对局基本靠缩圈判 HP），
  矩阵和阵容表里仍然显示。`--include-dummy` 可以把它放回来。

```powershell
python tools/tournament_report.py --rows build/winrate/<hash>/rows.jsonl --json out.json
```

## 对账（改了引擎必跑）

```powershell
.\tools\winrate.ps1 -Verify
```

同一颗种子，采集器结果必须和 `orbduel --headless` 的 `round.end winner=` / `t=` 逐项一致。
2026-11-16 实测 14/14 通过（12 局 1v1 + 2 局 FFA 前缀阵容）。

FFA 任意阵容没法用 CLI 复现（`--char/--enemy` 只决定前两个球，P3 之后由内容包顺序补），
所以对账只覆盖「内容包顺序前缀」的阵容；采集器自己的 FFA 走的是 `--no-shuffle` 那条路径。

## 编译

CMake target 叫 `orbduel_tournament`，正常 `.\build.ps1` 会一起编。没跑 CMake 时按
`main.cpp` 文件头的手动 `g++` 命令编一次即可（只链引擎源码，不需要 SDL）。

## 已知限制

- 采集器**不读** `%LOCALAPPDATA%\OrbDuel\events.json`（随机事件设置显式传参），
  `--headless` 会读——所以同一颗种子两边对不上时，先看这个文件在不在。
- 并行不内置：单进程已经 3 ms/局，全量矩阵一分钟级；要并行就自己按 `--shard i/N` 分片，
  每片写自己的 `--out`。
- `--cap` 到了还没结算的局记 `finished=false`；`duel-basic` 缩圈到 0 约 115 s，
  `custom-1` 约 123 s，所以 180 s 足够，真出现超时说明有对局卡住了。
