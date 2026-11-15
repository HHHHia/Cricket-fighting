# 契约：editor

**Owner**：B　**依赖**：`content`、`render`（含 `render/ui`）、`core`　**被依赖**：`game`

## 职责

- 地图编辑器整屏：全屏画布 + 左侧工具栏（放圆 / 横条 / 竖条）、拖动、右键删
- 3 档场地尺寸 × 4 套配色 × 3 档缩圈节奏的切换
- 把编辑结果交给 `content/MapWriter` 落盘（只写 `custom-*`）、删除自建图

> 出生点不归编辑器管：2026-11-16 起由引擎在开局随机生成（见 `content.md` 不变量 17）。

## 不负责

- 不切屏：页面切换由 `Game` 根据 `finish()` 决定
- 不推进时钟与物理
- 不读 / 不写 JSON 的字段语义（`MapDraft` / `MapWriter` 在 `content`）
- 不画对局：编辑器里的预览只有网格与障碍物

## 公开接口

| 文件 | 内容 |
|---|---|
| `editor/MapEditor.hpp` | `openNew(pack, contentRoot)` / `openExisting(map, contentRoot)`（只吃 `custom-*`）/ `update(renderer, chinese)` / `draw(renderer, chinese)` / `requestBack()` / `finish()`（`None` / `Saved` / `Canceled` / `Deleted`）/ `savedId()` / `background()`；`Tool` 枚举（选择 / 圆 / 横条 / 竖条） |

## 不变量

1. 只改内存里的 `MapDraft`；落盘只发生在点名 `trySave()` / `doDelete()` 时，走 `content/MapWriter`。
2. 内置地图永远只读：`openExisting` 收到非 `custom-` 的 id 时当成新建，不覆盖原图；「删除此图」只对 `custom-*` 出现。
3. 不推进时钟与物理：编辑器帧不算对局时间，`Clock` 归 `Game`。
4. `update` / `draw` 只吃 `Renderer&` 与语言开关；页面切换由 `Game` 读 `finish()` 决定，编辑器自己不切屏。
5. 障碍物中心任何时候都吸附在格线交点上（除非被 `clampObstacle` 夹回场地内）——放置、拖动、改尺寸都走同一条 `snapToGrid`；吸附先于 clamp，贴边时可能被夹出格点（ADR-019）。
6. 网格严格均分场地：横向 16 列，纵向行数 = `round(高 / 格宽)`，三档预设都是 16×9（ADR-019）。
7. 画布等比居中：`layoutFor(w, h)` 每帧按窗口重算，`update` 与 `draw` 用同一份 `Layout`；屏幕↔世界坐标只走 `toWorld` / `toScreen`。
8. 卡片 / 工具栏胶囊 / 按钮一律走 `render/ui/GlassCard.hpp`（小格子关阴影），配色 / 命中走 `render/ui/Widgets.hpp`，文案走 `render/ui/UiText.hpp`（ADR-021 / ADR-035）。

## 禁止

- 在编辑器里改 `Match` / `Body` / 对局状态
- 直接 `std::ofstream` 写 `map.json`（必须走 `MapWriter`，校验和解压逻辑在那边）
- 内置图（非 `custom-`）走保存路径

## 验收

- 地图页右下角「新建地图」→ 放三种障碍物（中心吸到格线交点）→ 拖动 → 右键删 → 切尺寸 / 配色 / 缩圈 → 保存后回地图页，列表里多一张带 `CUSTOM` 角标的新图并自动选中
- 选中自建图时地图页出现「编辑」；编辑器左上「删除此图」要过一次确认框
- 删掉 / 改坏 `map.json` 后重新打开，`DraftIssue` 报错但不崩
- `tools/probes/editor_snap_probe.cpp`（网格均分 + 吸附 + resize 居中）与 `save_probe.cpp`（走完整 `trySave`）通过
