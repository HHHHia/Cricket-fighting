# tools/probes — 一次性探针

`build.ps1` / CMake **不编译**这里。这些是回归和排查用的手工探针：改物理、改事件、调平衡时
临时跑一次，跑完把结论抄进 `docs/STATUS.md` 的验证表。

> **2026-12-10 清理**：项目冻结后删掉了 25 个只用于排查 `render/` / SDL 窗口现象的探针
> （letterbox / offset / clip / line / ring / resize / stress / background / 截图与点击类）。
> 那些层由 Godot 重写承接，探针随之作废。源码仍在 git 历史里，需要时按 commit 取回。

## 约定

- **工作目录必须是仓库根**：探针里的 `content/`、`build/bin/orbduel.exe`、`-Iinclude`、`src/...`
  全是相对仓库根的路径。
- **源码进仓库，产物不进**：`*.exe` / `*.png` / 日志都在 `.gitignore` 里。
- C++ 探针尽量**不链 SDL**：只编用到的 `src/*.cpp` + `-Iinclude`。部分探针的完整命令写在文件头上；
  链 `src/editor/MapEditor.cpp` 的两个编辑器探针还要加 `-Isrc`。
- 只在 Windows + g++（w64devkit）上实测过，MSVC 没试。
- 一次性探针不保证一直能编过。

## C++ 探针（规则层，迁移 Godot 时仍可作对照）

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
| `editor_probe.cpp` | 编辑器写盘：`custom-N` 分配、JSON 读回、校验拒绝、删除、出生点候选池 |
| `editor_snap_probe.cpp` | 编辑器网格均分 + 格线交点吸附 + resize 后居中 |
| `save_probe.cpp` | 模拟点 SAVE，走完整的 `trySave → saveDraft` |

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
`plate_probe`（17 项）、`default_probe`（9 项）在 2026-11-16 的 HEAD 上重新编过并跑通，其余没复核。

## Python 探针

需要 Python 3 + `Pillow`；截图 / 交互类还依赖 Windows 的 `user32`，只能在本机跑。

| 文件 | 用途 |
|---|---|
| `balance.py` | 串行跑对局做平衡测量（**必须串行**，并行会丢物理步） |
| `winrate_matrix.py` | 跑 1v1 / FFA 胜率矩阵，`tools/winrate.ps1` 的底层 |
| `events_shot.py` / `events_interact.py` | 抓菜单页截图、点事件页开关 |
| `d3d_shot.py` | 对局截图（D3D 窗口） |

```powershell
python tools\probes\balance.py magma lancer,singularity,cryo 6    # 从仓库根跑
```

## 已知缺口

- `gravity_probe`：源码没留下来，编译产物也在 2026-11-16 整理目录时删了；
  `docs/STATUS.md` 里那 24 项只能当历史结论看。
- `make_skins.py` 不在本目录：贴图生成脚本在 `tools/make_skins.py`。
