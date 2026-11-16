# 契约：io

**Owner**：B　**依赖**：`core`、`content`（只吃 `DataModel` 里的 `HazardSettings` / `HazardKind` 定义）、`<filesystem>` + `nlohmann/json`　**被依赖**：`game`

## 职责

- 用户偏好的落盘：随机事件设置（每局几个随机物、开哪几类）、音量（0–100）与 BGM 总开关、音效绑定（哪个槽位用哪个音频文件）
- 按顺序在两个候选位置里找第一个能读 / 能写的位置：
  1. `%LOCALAPPDATA%\OrbDuel\{events,sound,sound_map}.json`（正式位置）
  2. `<当前目录>\user\{events,sound,sound_map}.json`（绿色版 / 受限环境的退路；非 Windows 只有这一个）

## 不负责

- 不决定「某一局该不该生成某一类事件」（内容侧的 `HazardDef::enabled` 与运行时 `HazardSettings` 一起决定）
- 不读 `content/` 的任何 JSON（内容加载归 `content/ContentLoader`）
- 不认识界面、不认识对局：只进出一份 `HazardSettings`

## 公开接口

`include/orbduel/io/` 没有公开头；实现在 `src/io/UserSettings.hpp`（私有头，header-only）。

| 文件 | 内容 |
|---|---|
| `io/UserSettings.hpp` | `usersettings::loadHazardSettings()` / `saveHazardSettings(settings)` / `settingsCandidates()` / `kDefaultMaxPerMatch` / `kindKey(HazardKind)` |
| 同上（音频） | `loadSoundSettings()` → `SoundSettings{volume, bgmEnabled}` / `saveSoundSettings(settings)` / `kDefaultSoundVolume` / `kDefaultBgmEnabled`；`loadSoundMap()` / `saveSoundMap(entries)`（`pair<槽位键, 相对 content 根的路径>`，空表 = 全用内置默认） |

## 不变量

1. **没有存档 = 默认值**，且不记日志（第一次启动不该看到 warning）。
2. **坏文件不挡启动**：JSON 解析失败记一行 `warn` 后退回默认值；缺字段 / 类型不对的项单独留默认，能读的照读。
3. **写失败不挡游戏**：两个候选位置都写不进去只记一行 `warn`，设置丢了就丢了。
4. `maxPerMatch` 读进来要夹到 `[0, kHazardMaxPerMatchLimit]`；`0` = 不限（上限仍由 `kHazardMaxPerMatchLimit` 管）。
   `interval` 读进来夹到 `[0, kHazardIntervalMax]`，小于 `kHazardIntervalMin` 的一律当 `0`（AUTO）——
   宁可回到「跟内容走」，也不要一个手滑写进去的 1 秒拍子。写出去的是 `intervalSec` 的原始值。
5. `kindKey()` 的键名与 `HazardKind` 的声明顺序**一一对应**：改枚举必须同步改这个 switch，否则存的是别人的开关。
6. 落盘文件格式带 `"format": 1`；改结构时升版本号并在这里记一笔。
7. 音效绑定（`sound_map.json`）只存**相对 content 根**的路径（如 `audio/kenney/impact-sounds/x.ogg`），
   换机器 / 换盘符还能用；文件不存在的项由 `audio` 回退内置默认，`game` 顺手把失效绑定清掉并回写。
8. `sound.json` 同时放 `volume`（0–100）和 `bgm`（bool，BGM 总开关）；缺 `bgm` 字段的旧存档按「开」处理，
   不要因为加字段就把老用户的存档判成坏的。

## 禁止

- 从 `game` / `editor` / `menu` 里直接 `std::ofstream` 写用户文件
- 把落盘位置再散到第三处（要加新位置先写 ADR）
- 让 `core` / `physics` / `match` / `content` include 这个头

## 验收

- 首次启动（没有 `events.json`）不报错，随机事件页显示默认「每局 3 个、全开」
- 手改 `events.json` 成非法 JSON → 启动照常，日志一行 `events settings unreadable, using defaults`
- 把 `%LOCALAPPDATA%\OrbDuel` 设成只读 → 退到 `<cwd>\user\events.json`；两个都写不进去只 `warn`，游戏照跑
