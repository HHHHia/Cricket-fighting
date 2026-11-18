# 契约：render

**Owner**：B　**依赖**：`core`、SDL2　**被依赖**：`game`、`editor`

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
| `render/Renderer.hpp` | `init/shutdown/beginFrame/endFrame`、`pumpEvents`、`wasKeyPressed`、`mousePosition`、`wasMouseClicked`、`isMouseDown/wasMousePressed/wasMouseReleased(SDL_BUTTON_*)`、`shouldClose`、`setFullscreen/isFullscreen`、`setPixelDivisor/pixelDivisor`、`setPixelWorld/flushPixelWorld`（像素画布，ADR-056）、`drawSprite/drawSpriteEx`（等比 / 非等比缩放，后者给挤压形变，ADR-061）、`drawCircle`、`drawRing`、`drawLine`、`drawConvexPoly`、`loadFont/loadFallbackFont/hasFallbackFont`、`drawText`、`measureText`、`saveScreenshot`、`width/height` |
| `render/AssetCache.hpp` | `get(path)`、`reload(path)`、`reloadAll()`、`clear()`、`errors()` |
| `render/Fx.hpp` | `bind(EventBus&)`、`update(dt)`、`draw(Renderer&)`、`spawnBurst/spawnBurstDir/spawnRing/spawnTrail`、`addShake/addShakeDir/addHitStop`、`hitStopActive()`、`consumeHitStop()`（返回剩余秒数） |
| `render/DebugDraw.hpp` | **未实现**：只有头文件，没有 `.cpp` 也没有调用点（见 `STATUS.md`） |
| `render/ui/GlassCard.hpp` | 私有头（`src/render/ui/`，不进 `include/orbduel`）：`glass::drawCard(renderer, box, fill, Style)` / `Style` / `tint` / `lift` / `roundedRectPoints`；圆角 + 顶部高光 + 亮边 + 阴影的玻璃观感（ADR-021） |
| `render/ui/UiText.hpp` | 私有头：`ui(UiKey, chinese)` 返回界面固定文案；`speedButtonText` / `returningText` 拼带数字的句子。角色名 / 技能名不在这里（走 content 的 `name.zh`，由 `game/Names.hpp` 选） |
| `render/ui/Widgets.hpp` | 私有头：配色常量（`kText` / `kPanel` / `kAccent*` / `kDangerHot` …）+ `widgets::inside` / `textAtCenterX` / `textIn` / `buttonCard` / `button` / `confirmDialog`；菜单与编辑器共用同一套，改颜色只改这里 |

> `render/ui/` 下的三个是**私有头**：`src/` 是引擎 target 的私有 include 根，写 `#include "render/ui/Widgets.hpp"`。
> 它们只画、不读文件、不碰 `match` / `game` 的状态（ADR-035）。

## 不变量

1. `Renderer` 实例全局唯一（SDL 的渲染器限制），由 `Game` 持有。
2. `AssetCache::reload` 失败时保留旧纹理，不返回空指针。
3. `Fx` 的粒子数上限固定（默认 2048），满了覆盖最老的。
4. hit-stop 只是标记：`Fx` 记录时长，由 `Game` 调 `consumeHitStop()` 取走秒数并用**真实秒**冻结物理；`Fx` 不碰时钟。
5. 所有绘制调用必须在 `beginFrame` / `endFrame` 之间。
6. 输入状态（按下的键、鼠标位置、本帧是否点击、三个鼠标键的按住/按下/松开边沿）由 `pumpEvents()` 每帧刷新，**只反映当前帧**；不调用就等于没有输入。`wasMouseClicked()` 等价于「本帧左键按下」，拖拽逻辑要用 `isMouseDown(SDL_BUTTON_LEFT)`（跨帧有效）。
7. 鼠标坐标是**逻辑坐标**（左上原点，与绘制坐标同一坐标系）：窗口缩放或全屏时按 `viewport` 偏移与缩放比例换算回来；命中检测由调用方（`game/Menu`、`editor/MapEditor`）负责。偏移与缩放同 `updateViewport()` 里的那一份（`viewport_.x/y` 是像素、`viewportScale_` 是比例）。
8. `drawConvexPoly` 的顶点是**世界坐标**，必须凸、不自交；渲染器不做三角化检查，顶点由调用方（`game/BodyShape.hpp`）算好。
9. 文本含非 ASCII 字节时 `drawText/measureText` 用 fallback 字体；fallback 没加载就退回主字体。两者测量必须用同一个字体，否则居中会歪。
10. 字体一律 `TTF_HINTING_MONO`（对齐整像素）。**像素字体（`PressStart2P`）走 `TTF_RenderUTF8_Solid` 关掉抗锯齿，只在 8/16/24 这些整数倍字号下调用**；中文字体走 `Blended`，12px 以下别用。`drawText` 的落点向下取整，字距才不会因浮点坐标抖。
11. 逻辑分辨率由 `init()` / `setLogicalSize()` 给出（菜单固定 1280×720，对局时切到地图尺寸）。窗口可任意缩放、可切无边框全屏；`updateViewport()` 每帧按当前**输出像素尺寸**重算缩放（等比缩放 + 居中，比例不是 16:9 时留黑边）。centering **不走** `SDL_RenderSetViewport`：SDL 2.32 的 `direct3d` 后端下 viewport 的 x/y 不生效（只有 w/h 参与缩放），连 `SDL_RenderSetLogicalSize` 自己都会贴左上。现在的实现是 `SDL_RenderSetScale(scale)` + `device()` 给每个绘制坐标加 `logicalOffset_`；新增 `draw*` 时必须过 `device()`，否则缩放 ≠ 1 时内容会跑到左上角。`width()`/`height()` 始终返回逻辑尺寸，不随窗口变化，绘制与 HUD 全部按逻辑坐标写。
12. `SDL_RenderClear` 会忽略 viewport 清整个窗口，所以 letterbox 区域拿到的是 `beginFrame()` 的背景色，不是纯黑；要纯黑边得自己画四条矩形。
13. 截图必须在 `endFrame()`（`SDL_RenderPresent`）之前调用 `saveScreenshot()`：`SDL_RenderReadPixels` 读的是 backbuffer，`Present` 之后内容未定义。
14. **只要 `shouldSkipDrawing()` 为真，整帧不画**（`beginFrame` 置 `drawingSuppressed_`，所有 `draw*` 与 `endFrame` 的 present 全部跳过，但物理照常推进）。三种情况会为真：
    - **窗口没有输入焦点**（Alt+Tab 切走 / 被别的窗口盖住）—— D3D9 的 `Present` 会阻塞到窗口重新可见，来回快切几次就累积成好几秒不处理消息；
    - **窗口正在被拖动 / 缩放**（本帧有 `MOVED` / `SIZE_CHANGED`）；
    - 系统 capture 了鼠标（拖动标题栏时 `SDL_WINDOW_MOUSE_CAPTURE`）。
    这是 2026-11-14 那次 `AppHangTransient`（Windows 判「未响应」后恢复）的直接修复：玩家在对局里和 cmd 来回切窗口，每次切走都卡在 `Present` 上。
    注意**拖动窗口时画面冻结仍是 Windows 固有行为**——阻塞发生在 `pumpEvents` 里的系统模态循环，跟渲染无关，代码修不掉。
16. **线一律走 `SDL_RenderGeometry`，不要用 `SDL_RenderDrawLineF` / `SDL_RenderDrawRectF`。**
    SDL 2.32 在 `SDL_RenderSetScale(s<1)` 生效时，会把「线」裁到**窗口大小**的矩形（再做一次缩放判断），
    填充矩形和几何体不受影响。实测：1920×1080 地图画进 1280×720 窗口，线只能画到逻辑 1280×720，
    再往外整段消失——技能范围圈、缩圈框、墙角都会缺。`drawLine` / `drawCircle` / `drawCircleLines` /
    `drawRing` / `drawRectLines` 现在全部用 geometry 提交；`drawRect` 的填充仍用 `SDL_RenderFillRectF`（不裁）。
    细线的最小宽度按 `0.75 / viewportScale_` 取，保证缩放后仍有 1.5 个输出像素，否则圆环会变虚线。
17. **像素画布（ADR-056）**：`setPixelDivisor(n)`（n>1）之后，`setPixelWorld(true)` 的那一帧会把世界层画进
    宽 `1280/n`、16:9 的离屏 texture，`flushPixelWorld()` 再最近邻放大贴回 `viewport_`；之后照常直画窗口。
    - 画布尺寸**只跟 `1280/n` 有关，不跟地图逻辑尺寸走**：同一颗球在三张图上占的屏幕像素一样多；
    - 画布在时 `device()` = `round(逻辑坐标 × canvasScale)`，半径 / 线宽 / 贴图尺寸也乘 `canvasScale`；
      所以世界层的坐标天然落在整像素上，放大后不会半格闪；
    - `minHalfPx()` 在画布模式下是 0.5（画布里 1 像素），细线/圆环不会变虚线；
    - 画布模式下 `drawText` / `measureText` 用 `effectiveFontSize()`：拉丁字保底 8px、中文保底 12px，
      `measureText` 仍返回**逻辑**宽度（除以 `canvasScale`），居中不会歪；
    - `setPixelWorld(false)` / `flushPixelWorld()` 必须成对出现，且 `flushPixelWorld()` 要在切到 HUD 之前调用；
      菜单 / 编辑器 / HUD 一律 `setPixelWorld(false)`，文字保持 1:1；
    - 缩放倍率 = 窗口宽 / 画布宽：1280 / 1920 / 2560 宽的窗口分别是 2× / 3× / 4×（整数），
      1440、1366 这类窗口是小数倍，像素块会有一格宽窄差（和 HUD 的小数字号同一类问题，暂时接受）。
    - 现成档位：`2`（640×360）/ `4`（320×180）/ `8`（160×90）；`8` 之下世界里 8px 的字已经占半屏，
      只适合看像素块，不适合正常玩。

## 禁止

- 在 `draw*` 里修改任何 `Body` / `Match`
- 让 `physics` / `content` / `match` include `<SDL.h>`
- 在 `Fx` 里做碰撞检测

## 验收

- `--selftest` 能创建隐藏窗口并干净退出（`--window` 模式）
- 拖动改变窗口大小、按 F11 全屏/还原后，画面保持 16:9 居中；鼠标点 SPEED 按钮仍能命中
- 地图编辑器里按住左键拖动障碍物，鼠标不松手也要跟着走（验证 `isMouseDown` 跨帧有效），右键能删
- 连续热重载 20 次贴图无泄漏（任务管理器看内存不涨）
- 关闭窗口后无 SDL 报错；exe 旁边必须有 `SDL2.dll` 等 3 个 DLL
