# 契约：core

**Owner**：A　**依赖**：无（只依赖标准库）　**被依赖**：全部

## 职责

- 基础数学类型：`Vec2` / `Rgba` / `Rect`
- 固定步长时钟 `Clock`
- 可复现随机数 `Rng`
- 队列式事件总线 `EventBus`
- 日志 `log::*`

## 不负责

- 不知道"球""技能""HP"是什么
- 不 include SDL
- 不做文件 IO（那是 `content`）

## 公开接口

| 文件 | 内容 |
|---|---|
| `core/Types.hpp` | `Vec2`（含 + - * /、dot、length、normalize）、`Rgba`、`Rect`、`degToRad`、`clampf` |
| `core/Time.hpp` | `Clock::tick(double)`、`Clock::consumeSteps()`、`Clock::alpha()`、`Clock::fixedDt()` |
| `core/Rng.hpp` | `Rng(seed)`、`Rng::fromState(state)`（从另一条流的当前状态接着跑，**不再 mixSeed**）、`nextU32()`、`nextFloat()`、`range(lo,hi)`、`rangeInt(lo,hi)`、`unitVector()`、`state()` |
| `core/Event.hpp` | `EventType`、`Event{ type, a, b, pos, normal, value, value2, tag }`（字段含义由 `type` 决定；`tag` 只有 `Damage` 使用）、`EventBus::subscribe/publish/dispatch` |
| `core/Log.hpp` | `log::info/warn/error`、`log::clear()`、`log::recentLines()`（**目前没有消费者**，屏幕控制台未实现）、`log::setQuiet(bool)`（只压 `info`，`warn`/`error` 照打；旁路模拟重跑一整局时用）；每行同时写 `orbduel.log`，位置依次尝试 `%LOCALAPPDATA%/OrbDuel` → 临时目录 → 当前目录，全失败就只写控制台 |

## 不变量

1. `Clock` 每帧最多消费 `maxSteps` 个固定步；超出部分**丢弃**，不许无限补步。
2. `EventBus::publish` 只入队；只有在 `dispatch()` 里才调用订阅者。
3. `dispatch()` 期间新 publish 的事件留到下一次 dispatch（不递归）。
4. `Rng` 同一 seed 同一序列；`nextFloat()` 返回 `[0,1)`。
5. 所有函数对空/零向量有定义行为（`normalize` 返回 `{0,0}`）。
6. `Event::tag` 的含义由 `type` 决定，没有定义的事件保持 `0`；目前只有 `Damage` 用它承载伤害来源编号（由 `match` 的 `DamageSource` 定义），`core` 不解释它的取值。

## 禁止

- `rand()`、`std::random_device`、`<random>` 默认引擎
- 在 core 里 `#include <SDL.h>`
- 在事件订阅回调里 `publish`

## 验收

- 同一 seed 连续跑两次 `--headless --seconds 60`，日志里的 `hits` / `hp0` / `hp1` 一致（`--autotest` 尚未实现）
- `Damage` 事件的 `(b, tag)` 与 `Match` 的 `Fighter::damageBySource` 对账一致（探针 `tools/probes/damage_source_probe.cpp`）
- Debug 构建下 `EventBus` 单步最多派发 1024 条，超出丢弃并记 warning（是运行时上限，不是 assert）
