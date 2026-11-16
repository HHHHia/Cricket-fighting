# 契约：audio

**Owner**：B　**依赖**：`core`（`EventBus` / `Rng` / `log`）、SDL2 + SDL2_mixer、`<filesystem>`　**被依赖**：`game`

## 职责

- 对战音效的播放与限流：撞墙、轻/重撞击、技能命中、技能爆开、KO、开场、结算、障碍压碎、技能施放、菜单点击 / 页面切换
- 循环 BGM 的切换与淡入淡出：菜单曲 / 对局曲 / 静音
- 音量（0–100）与 BGM 相对音量的套用
- 施放音色：按技能 JSON 的 `sfx` 字段播一段内置音色
- 音效试听：按 `game` 传进来的绝对路径现载现播任意 `.ogg` / `.wav`（清单由 `game` 扫盘，`audio` 不扫目录）
- 数据来源固定为内容包：`<content>/audio/orbduel/sfx/*.ogg`、`<content>/audio/orbduel/bgm/*.wav`

## 不负责

- 不认识 `Match` / 技能规则 / 角色：只吃 `Event` 和显式的 `playSfx()` / `playCast()`
- 不决定「该不该有声音」「音量存多少」：那是 `game` 的活（`UserSettings` 落盘、菜单按钮、M 键）
- 不画任何东西，也不推进任何时钟（限流用的是墙上时钟，不影响物理）
- 不做空间化 / 混响 / 压缩：本版是「有就响」的极简层

## 公开接口

`include/orbduel/audio/` 没有公开头；实现在 `src/audio/Audio.hpp`（私有头）。

| 符号 | 说明 |
|---|---|
| `enum class Sfx` | 引擎内置音效 id：`HitLight / HitHeavy / WallBounce / SkillImpact / SkillBurst / Ko / RoundStart / RoundWin / RoundLose / VolumeSample / UiClick / UiPage / ObstacleCrush / SkillCast / UiSelect / CharSelect / Damage / CastLaser / CastEnergy / CastDark`。`UiClick / UiPage / ObstacleCrush / SkillCast` **没有默认文件 = 静音**，留给用户在试听页绑；其余都有 Kenney 默认素材 |
| `enum class Bgm` | `None / Menu / Match` |
| `Audio::init(contentRoot, volume)` | 起音频；返回「真的起来了」。`false` 之后所有调用都是空操作 |
| `Audio::shutdown()` | 停所有通道、释放 chunk、关设备（析构也会调，重复调用安全） |
| `Audio::setVolume(int)` / `volume()` | 0–100；0 = 静音但不卸载资源 |
| `Audio::setBgm(Bgm)` | 幂等；旧曲淡出、新曲淡入；缺文件当成 `None` |
| `Audio::playSfx(Sfx, gain)` | `gain` 0–1，用来做「撞得越狠越响」；空槽位（没文件）直接返回 |
| `Audio::playCast(const std::string&)` | 技能 `sfx` 字段：`laser` / `energy` / `dark` → 内部映射到 `CastLaser` 等槽位；空串不出声，未知 id 记一次 `warn` |
| `Audio::previewFile(const std::string& path)` | 音效试听页：按路径现载现播任意 `.ogg` / `.wav`；只保留最近一段预览资源，同一路径连点不重读；不走间隔限流 |
| `Audio::bindOverride(Sfx, const std::string& relativePath)` | 音效绑定：把某个内置槽位换成任意文件（相对 content 根）；空串 = 回内置默认；立刻重载，失败自动回退并返回 `false` |
| `Audio::bind(EventBus&)` | 订阅 `Hit / WallBounce / SkillImpact / SkillExpire / ObstacleCrushed / Death / Damage / RoundEnd`；`Damage` 单独映射到 `Sfx::Damage`（受击音，和撞击音分开） |
| `Audio::setLogging(bool)` / `playedCount()` | `--audio-log` 与回归统计 |

## 不变量

1. **声音永远不是启动失败的原因**：没声卡、设备被独占、内容里缺音效文件 —— 一律降级为静音，
   只记 `warn`，不抛异常、不返回失败码、不拖慢主循环。
   **例外**：`SDL2_mixer.dll` 本身缺失时进程压根起不来（`0xC0000135`）——那是链接期的导入表要求，
   和缺 `SDL2.dll` 同级，不是这一层能处理的；DLL 由 CMake 拷到 exe 旁边。
2. **`Audio.hpp` 里不出现 SDL 类型**：换后端只改 `Audio.cpp`；`game` 也不该直接 `#include <SDL_mixer.h>`。
3. **限流按墙上时钟**：同一段音效在 `gapMs` 内不重放（表在 `Audio.cpp`）；8 倍速灌进来的事件串
   不会变成噪音。被挡掉的不计入 `playedCount()`。
4. **不抢 BGM 的通道**：`Mix_ReserveChannels(2)` + 24 条通道；`playSfx` 拿不到空闲通道时直接丢弃。
5. **音效 id 是引擎词汇**：内容只能通过技能 JSON 的 `sfx` 选内置音色（ADR-041），不能塞路径。
6. **BGM 相对音量固定 45%**：改音量时音效与 BGM 一起变，BGM 始终低一档。
7. **试听与对局音效分离**：`previewFile()` 只保留最近一段预览资源（换文件时释放旧的，`shutdown()` 一并释放），
   不进限流表，也不占 BGM 的预留通道；文件缺失只 `warn` 一次，返回 `false`，不抛异常。
8. **绑定不换限流节奏**：`bindOverride()` 换的是素材，`gapMs` 仍取该槽位默认表里的值；绑定文件读不到时
   清掉绑定、回退内置默认（这个槽位绝不静音），`loadSfxTrack()` 返回 `false` 让 `game` 知道要清存档。
9. **留空的槽位保持沉默**：`UiClick / UiPage / ObstacleCrush / SkillCast` 在 `kSfxFiles` 里没有条目，
   `playSfx()` 遇到空 `chunks` 直接返回——没绑东西就不出声，不算错误、不 warn。

## 禁止

- 从 `match` / `physics` / `content` 里 include 这个头（会破坏「核心不碰 SDL」的分层）
- 在 `audio/` 里读内容 JSON、查角色名、算伤害
- 把 `playSfx` 塞进物理步的循环里绕开限流
- 硬编码新的音效文件名而不改本文件与 `content/ASSETS.md`

## 验收

- 把 `content/audio/orbduel/sfx/` 里某个文件改名 → 启动照常，日志一行 `audio: 读不到 …（这一段静音）`，其余音效正常
- 声卡被独占 / 没有输出设备 → 日志一行 `audio: 打不开音频设备，静音继续`，游戏本身照常
- `--headless` / `--screenshot` / `--no-audio` → 日志里没有任何 `audio:` 行
- `--audio-log` 跑 60 秒 8 倍速：出声次数在几十到几百的量级，不随倍速线性膨胀
- 主菜单 SOUND 按钮点到 100 → `sound.json` 里 `volume` 变 100；重开一局音量还是 100
- 对局里按 `M` → 立刻静音；再按一次回到原档位
