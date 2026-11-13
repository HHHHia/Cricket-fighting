# 契约：render

**Owner**：B　**依赖**：`core`、SDL2　**被依赖**：`game`

## 职责

- 窗口与主渲染循环（`Renderer`）
- 纹理加载与缓存（`AssetCache`；`reload()` / `reloadAll()` 接口在，热重载调用还没接）
- 粒子 / 拖尾 / 震屏 / hit-stop（`Fx`）
- 调试绘制（`DebugDraw`，**未实现**）

## 不负责

- 不推进物理、不改任何游戏状态
- 不读 JSON、不认识 `CharacterDef`
- 不决定"要不要播特效" → 由事件驱动

## 公开接口

| 文件 | 内容 |
|---|---|
| `render/Renderer.hpp` | `init/shutdown/beginFrame/endFrame`、`pumpEvents`、`wasKeyPressed`、`mousePosition`、`wasMouseClicked`、`shouldClose`、`setFullscreen/isFullscreen`、`drawSprite`、`drawCircle`、`drawRing`、`drawLine`、`drawConvexPoly`、`loadFont/loadFallbackFont/hasFallbackFont`、`drawText`、`measureText`、`saveScreenshot`、`width/height` |
| `render/AssetCache.hpp` | `get(path)`、`reload(path)`、`reloadAll()`、`clear()`、`errors()` |
| `render/Fx.hpp` | `bind(EventBus&)`、`update(dt)`、`draw(Renderer&)`、`spawnBurst/spawnRing/spawnTrail`、`addShake/addHitStop`、`hitStopActive()`、`consumeHitStop()`（返回剩余秒数） |
| `render/DebugDraw.hpp` | **未实现**：只有头文件，没有 `.cpp` 也没有调用点（见 `STATUS.md`） |

## 不变量

1. `Renderer` 实例全局唯一（SDL 的渲染器限制），由 `Game` 持有。
2. `AssetCache::reload` 失败时保留旧纹理，不返回空指针。
3. `Fx` 的粒子数上限固定（默认 2048），满了覆盖最老的。
4. hit-stop 只是标记：`Fx` 记录时长，由 `Game` 调 `consumeHitStop()` 取走秒数并用**真实秒**冻结物理；`Fx` 不碰时钟。
5. 所有绘制调用必须在 `beginFrame` / `endFrame` 之间。
6. 输入状态（按下的键、鼠标位置、本帧是否点击）由 `pumpEvents()` 每帧刷新，**只反映当前帧**；不调用就等于没有输入。
7. 鼠标坐标是**逻辑坐标**（左上原点，与绘制坐标同一坐标系）：窗口缩放或全屏时按 `viewport` 偏移与缩放比例换算回来；命中检测由调用方（`game/Menu`）负责。
8. `drawConvexPoly` 的顶点是**世界坐标**，必须凸、不自交；渲染器不做三角化检查，顶点由调用方（`game/BodyShape.hpp`）算好。
9. 文本含非 ASCII 字节时 `drawText/measureText` 用 fallback 字体；fallback 没加载就退回主字体。两者测量必须用同一个字体，否则居中会歪。
10. 字体一律 `TTF_HINTING_MONO`（对齐整像素）。**像素字体（`PressStart2P`）走 `TTF_RenderUTF8_Solid` 关掉抗锯齿，只在 8/16/24 这些整数倍字号下调用**；中文字体走 `Blended`，12px 以下别用。`drawText` 的落点向下取整，字距才不会因浮点坐标抖。
11. 逻辑分辨率固定为 `init()` 传入的 `width×height`（= 地图尺寸）。窗口可任意缩放、可切无边框全屏；viewport 由 `updateViewport()` 每帧按当前窗口尺寸重算（等比缩放 + 居中，比例不是 16:9 时留黑边）。不用 `SDL_RenderSetLogicalSize`：它在 D3D 全屏下会把居中算成贴顶。`width()`/`height()` 始终返回逻辑尺寸，不随窗口变化，绘制与 HUD 全部按逻辑坐标写。
12. `SDL_RenderClear` 会忽略 viewport 清整个窗口，所以 letterbox 区域拿到的是 `beginFrame()` 的背景色，不是纯黑；要纯黑边得自己画四条矩形。
13. 截图必须在 `endFrame()`（`SDL_RenderPresent`）之前调用 `saveScreenshot()`：`SDL_RenderReadPixels` 读的是 backbuffer，`Present` 之后内容未定义。

## 禁止

- 在 `draw*` 里修改任何 `Body` / `Match`
- 让 `physics` / `content` / `match` include `<SDL.h>`
- 在 `Fx` 里做碰撞检测

## 验收

- `--selftest` 能创建隐藏窗口并干净退出（`--window` 模式）
- 拖动改变窗口大小、按 F11 全屏/还原后，画面保持 16:9 居中；鼠标点 SPEED 按钮仍能命中
- 连续热重载 20 次贴图无泄漏（任务管理器看内存不涨）
- 关闭窗口后无 SDL 报错；exe 旁边必须有 `SDL2.dll` 等 3 个 DLL
