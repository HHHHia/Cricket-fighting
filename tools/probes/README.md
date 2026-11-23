# tools/probes — 一次性探针

`build.ps1` / CMake **不编译**这里。这些是回归和排查用的手工探针：改物理、改事件、调平衡、
查 SDL 现象时临时跑一次，跑完把结论抄进 `docs/STATUS.md` 的验证表。

## 约定

- **工作目录必须是仓库根**：探针里的 `content/`、`build/bin/orbduel.exe`、`-Iinclude`、`src/...`
  全是相对仓库根的路径。
- **源码进仓库，产物不进**：`*.exe` / `*.png` / 日志都在 `.gitignore` 里。要留证据就挑一张图进
  `docs/`，不要把整批截图塞进仓库。
- C++ 探针尽量**不链 SDL**：只编用到的 `src/*.cpp` + `-Iinclude`。部分探针的完整命令写在文件头上；
  要链 `src/editor/MapEditor.cpp` 的那两个编辑器探针还要加 `-Isrc`（原因见下面「编译模板」末尾）。
- 只在 Windows + g++（w64devkit）上实测过，MSVC 没试。
- 一次性探针（`background_probe` / `editor_snap_probe` / `ring_probe*` …）是当时查一个具体现象用的，
  留着当「怎么复现」的参考，不保证一直能编过。

## C++ 探针

| 文件 | 覆盖什么 |
|---|---|
| `hazard_probe.cpp` | 随机事件全流程：生成 / 预警 / 伤害 / 传送 / 拾取 / 名额 / 间隔 / spike / kind 开关 / 同 seed |
| `trail_probe.cpp` | 地面痕迹（ADR-031）：铺痕、成长、上限、减速、冰冻、翻倍伤害 |
| `orbit_probe.cpp` | 火雨 `meteor` + 环绕小球 `orbit`（ADR-034）：落点、结算、槽位补充 |
| `plate_probe.cpp` | 装甲板齐射 + 接触冷却（ADR-039）：齐射方向、射程、命中、补位、接触冷却 |
| `beam_refract_probe.cpp` | 光束折射 + 余晖搬进被动（ADR-046）：`Arena::raycast` 对四壁/矩形/圆、总长守恒、逐段衰减、障碍挡光、被动余晖与老写法回退 |
| `hook_probe.cpp` | 钩锁 `hook` + 眩晕（ADR-038）：飞行、咬住、拉拽、撞中结算、成长、打空减 CD、眩晕禁技能 |
| `bestiary_probe.cpp` | ADR-040 的九个新块：虹吸 / 血债封顶 / 护膜 / 崩地 / 光束与灼烧带 / 地雷与连锁 / 回旋镖与接回 / 光环毒层与疫爆 / 落雷两种 / 定罪 |
| `status_probe.cpp` | 状态层（ADR-047）：叠层封顶 / 每层 DoT / 自我增殖 / 溢出毒雾（半径随层数）/ 毒雾只伤害对手 / 满层引爆减速 / 没毒层时疫爆不放 |
| `hazard_zone_probe.cpp` | 危险物（ADR-048）：崩地生成石柱 + 碎石带 / 石柱进物理并挡球 / 撞 3 次碎 / 名额拆最老 / 缩圈清场且不发压碎事件 / 区域伤害与减速 / 区域对主人无害 / 撞边界剥落 |
| `patch_probe.cpp` | 铺场（ADR-049）：按间隔钉在脚下 / 不设总量 / 踩到 4 伤 + 减速 + 碾掉 / 主人踩不消也不掉血 |
| `damage_source_probe.cpp` | 伤害来源（ADR-062 阶段 0）：`Damage` 事件的 `b`（攻击者）与 `tag`（0 撞击 / 1 技能 / 2 环境）/ 三来源分账 / 普通 Fighter 也累计 / 护盾吸收不计数 |
| `bet_probe.cpp` | 竞猜纯逻辑（ADR-062 阶段 1）：抽水赔率倒数和 > 1 / 赛中概率与钳制 / 余额拒单 / 加注只能同一边 / 保险退一半且不改方向 / 赢输对账 / 结算幂等 / 平局 push |
| `stance_probe.cpp` | 形态（ADR-050）：250 px 进出形态 / 贴住按 tick 结算 / 范围里没贴住不掉血 / 拉开立即退出 |
| `default_probe.cpp` | 所有地图默认继承 `content/hazards/default.json` |
| `editor_probe.cpp` | 编辑器写盘：`custom-N` 分配、JSON 读回、校验拒绝、删除、出生点候选池（第 3 个之后的点保存时保留） |
| `editor_snap_probe.cpp` | 编辑器网格均分 + 格线交点吸附 + resize 后居中 |
| `letterbox_probe.cpp` | 三种 letterbox 实现在 SDL 2.32 下的实际落点 |
| `offset_probe.cpp` | `setScale + 手动偏移` 的 letterbox 方案 |
| `render_probe.cpp` / `resize_probe.cpp` | `setLogicalSize` + viewport/scale 的落点、resize 后像素 bbox |
| `clip_probe.cpp` / `line_probe.cpp` | 长线在哪被裁剪、哪种画法不被裁 |
| `ring_probe.cpp` / `ring_probe2.cpp` / `ring_probe3.cpp` | 圆环缺口：单环 / 多半径 / 1920 逻辑尺寸 A/B |
| `save_probe.cpp` | 模拟点 SAVE，走完整的 `trySave → saveDraft` |
| `stress_probe.cpp` | resize / 全屏 / 绘制混合压力，找卡死 |
| `background_probe.cpp` | 背景球与菜单各页的实际观感截图 |

编译模板（以 `hazard_probe` 为例，完整命令见文件头）：

```powershell
g++ -std=c++17 -Wall -Wextra -Iinclude tools/probes/hazard_probe.cpp `
    src/match/Hazard.cpp src/match/Match.cpp src/match/Meteor.cpp src/match/Skill.cpp `
    src/match/Zone.cpp src/match/StallGuard.cpp src/match/MatchRule.cpp src/match/Trail.cpp `
    src/physics/Arena.cpp src/physics/World.cpp src/physics/Collision.cpp `
    src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp -o tools/probes/hazard_probe.exe
.\tools\probes\hazard_probe.exe
```

`Match` 现在会引用 `Meteor` / `Trail`，所以链 `Match.cpp` 的探针都要带上这两个；
读 `content/` 的探针（`default_probe`、`editor_probe`）还要 `-Ithird_party` 找 nlohmann。
`beam_refract_probe` 是例外：它要 `ContentPack::findSkill`（`content/ContentLoader.cpp`）和
`userMapsRoot`（`content/MapWriter.cpp`），所以前面这两个文件也得编进去，并加 `-Ithird_party`。
编辑器探针里 `editor_snap_probe` / `save_probe` 额外要 `-Isrc`：它们链 `src/editor/MapEditor.cpp`，
而那份代码 include 的是私有头 `render/ui/*`（不在 `include/` 里，见 ADR-035）。
`hazard_probe`（56 项）、`trail_probe`（39 项）、`orbit_probe`（27 项）、`hook_probe`（22 项）、
`plate_probe`（17 项）、`default_probe`（9 项）在 2026-11-16 的 HEAD 上重新编过并跑通，其余一次性探针没复核。

## Python 探针

需要 Python 3 + `Pillow`；截图 / 交互类还依赖 Windows 的 `user32`，只能在本机跑。

| 文件 | 用途 |
|---|---|
| `balance.py` | 串行跑对局做平衡测量（**必须串行**，并行会丢物理步） |
| `sweep.py` / `ablate.py` | 小网格搜数值 / 关掉某个伤害源看占比 |
| `ui_shot.py` / `events_shot.py` / `events_interact.py` | 抓菜单页截图、点事件页开关 |
| `focus_shot.py` / `d3d_shot.py` / `burst_shot.py` | 对局截图（带焦点、D3D 窗口、连拍） |
| `result_shot.py` | 跑一局直到**结算页**再抓窗（`--screenshot` 会因窗口失焦全黑）；参数透传给 `orbduel`，例：`python tools/probes/result_shot.py 3.0 --seed 4 --speed 8` |
| `click_probe.py` / `mouse_probe.py` / `drag_probe.py` / `ops_probe.py` | 模拟点击 / 拖窗口 / F11 / R，检查无响应 |
| `focus_probe.py` / `minimize_probe.py` / `watch_probe.py` | Alt+Tab、最小化、整局轮询卡顿 |
| `diff_menu.py` | 两张截图的差异像素数与差异图 |

```powershell
python tools\probes\balance.py magma lancer,singularity,cryo 6    # 从仓库根跑
```

## 已知缺口

- `gravity_probe`：源码没留下来，编译产物（原 `build-verify/gravity_probe.exe`）也在 2026-11-16 整理目录时随 `build-verify/` 一起删了；
  `docs/STATUS.md` 里那 24 项只能当历史结论看。
- `make_skins.py` 不在本目录：贴图生成脚本在 `tools/make_skins.py`。
