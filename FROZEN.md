# OrbDuel — 冻结说明 / Frozen

> **状态：已冻结（2026-12-10）。** 本仓库不再开发新玩法。
> 玩法与内容将迁往 Godot 重写；这里保留为**可复现的参照基准**与作品集条目。

---

## 1. 为什么冻结

原规划是 C++17 + SDL2 持续迭代。改为 Godot 重写，理由与代价见
`docs/DECISIONS.md`（ADR-015 记录了上一次换引擎的事故）。
本文件只回答一件事：**冻了之后，这个仓库还能用来干什么。**

## 2. 现在仍然有用的四类资产

| 类别 | 位置 | 用途 |
|---|---|---|
| **规则设计** | `src/physics/` `src/match/` `src/core/` | 能跑的设计文档，Godot 版行为对不上时回来读 |
| **内容数据** | `content/`（15 角色 / 40 技能 / 3 地图） | 引擎无关，原样带走 |
| **平衡基准** | `docs/balance/report.json` + `tools/winrate.ps1` | 唯一的量化对照 |
| **决策记录** | `docs/DECISIONS.md`（19 条 ADR）+ `docs/MODULE_CONTRACTS/` | 重写时避免重犯同样的错 |

### 不复用的部分

`src/render/`（2097 行）、`src/audio/`（477 行）、`src/editor/`（655 行）、
`src/game/` 的大部分（7501 行）——共约 1.07 万行，占源码 48%，由 Godot 承接。
`src/game/` 中的状态机与对局流程**值得读**，但代码不搬。

## 3. 平衡基准数据

**文件**：`docs/balance/report.json`（235,682 字节，生成于 2026-11-17 22:40）

| 字段 | 值 |
|---|---|
| `matches` | 160,992 场 |
| `cells_1v1` | 169 格（13 角色 × 13，含镜像） |
| `timeouts` | 0 |
| `draws` | 1,406 |

**原始来源**：`build/winrate/e47addcf07dedf7f/report.json`
（同目录的 `rows.jsonl` 31 MB 逐局明细**未入库**，需要时重跑生成）

**重新生成**：

```powershell
.\build.ps1 -SkipRun
.\tools\winrate.ps1
```

- 默认每格 384 局（±5%），1v1 约 3 分钟
- `-Quick` 每格 96 局（±10%），约 40 秒
- `-ReportOnly` 只出表不跑对局
- `-Resume` 续跑

矩阵的目录名（`e47addcf07dedf7f`）是内容目录的指纹；**改了 `content/` 就不再可比**。

## 4. 复现环境

| 项 | 值 |
|---|---|
| 编译器 | g++ (GCC) 16.2.0（w64devkit） |
| 构建 | CMake 4.4.3 + Ninja |
| 图形/音频 | SDL2 2.32.10 + SDL2_image + SDL2_ttf + SDL2_mixer（离线放在 `third_party/`） |
| 最后一次产出的二进制 | `build/bin/orbduel.exe`，4,177,762 字节，2026-11-24 02:52 |

`build/` 不进 git（见 `.gitignore`）。要留存二进制请自行打包，
或按上面三条命令重建——工具链一致即可复现。

## 5. 迁移到 Godot 的遗留清单

- [ ] 内容加载器：`content/` JSON → Godot Resource（对照 `src/content/`）
- [ ] 物理：零重力圆体、固定步长 1/120 s（对照 `src/physics/`）
- [ ] 对局规则：HP、缩圈、技能冷却（对照 `src/match/`）
- [ ] 竞猜：赔率 / 保险 / 结算不变量（对照 `src/bet/` 与 `docs/MODULE_CONTRACTS/bet.md`）
- [ ] 回放录制器：本仓库原本**没有** `--record`，只有 `tools/tournament/` 的纯逻辑跑分

## 6. 相关

- `mindreader-legacy`：更早的独立项目，已在 2026-12-10 迁出为独立仓库
  （原本位于 `legacy-mindreader/`，从未被追踪）
