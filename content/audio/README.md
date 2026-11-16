# 音效 / Audio

引擎只读 **`orbduel/` 这一个目录**（路径在 `src/audio/Audio.cpp` 里写死相对 `content/`）。
`kenney/` 是下载下来的原始包，留作备选素材，运行时**不读**。

| 目录 | 内容 | 谁生成 |
|---|---|---|
| `orbduel/sfx/` | 引擎实际播放的 19 个 OGG（Kenney 原包精选后改名） | 手工拷贝，见下表 |
| `orbduel/bgm/` | 两段循环 BGM：`bgm_menu.wav` / `bgm_match.wav` | `python tools/make_sfx.py` |
| `orbduel/*.wav` | 合成器早期做的 14 个音效，现在**没被引用**（备用） | `python tools/make_sfx.py` |
| `kenney/*/` | 9 个 Kenney CC0 原包（700 个 OGG） | 直接下载 |

## 音效 → 文件对照

| 触发 | 文件 | 原包 |
|---|---|---|
| 轻撞击（`Hit`，伤害/速度小） | `hit_light_0/1.ogg` | impact-sounds `impactSoft_medium_00x` |
| 重撞击（`Hit`，伤害/速度大） | `hit_heavy_0/1.ogg` | impact-sounds `impactPunch_heavy_00x` |
| 撞墙（`WallBounce`） | `wall_0/1.ogg` | impact-sounds `impactMetal_light_00x` |
| 技能命中 / 落点（`SkillImpact`） | `skill_impact_0.ogg` | sci-fi-sounds `explosionCrunch_000` |
| 技能爆开（`SkillExpire`） | `skill_burst_0.ogg` | sci-fi-sounds `forceField_000` |
| KO（`Death`） | `ko.ogg` | impact-sounds `impactBell_heavy_000` |
| 开打 | `round_start.ogg` | music-jingles `jingles_NES05` |
| 结算：有胜者 | `round_win.ogg` | music-jingles `jingles_NES12` |
| 结算：平局 | `round_lose.ogg` | music-jingles `jingles_NES11` |
| 技能 `sfx: "laser"` | `cast_laser.ogg` | sci-fi-sounds `laserSmall_000` |
| 技能 `sfx: "energy"` | `cast_energy.ogg` | sci-fi-sounds `forceField_002` |
| 技能 `sfx: "dark"` | `cast_dark.ogg` | sci-fi-sounds `lowFrequency_explosion_001` |
| 菜单里点 SOUND 换档 | `ui_volume.ogg` | ui-audio `click1` |
| 菜单里选中某一项（`UiSelect`） | `ui_select.ogg` | ui-audio `click2` |
| 选角 / 图鉴换角色（`CharSelect`） | `char_select.ogg` | ui-audio `switch3` |
| 受击掉血（`Damage`） | `damage.ogg` | impact-sounds `impactSoft_heavy_002` |

还有 4 个**故意留空**的槽位（`ui_click` / `ui_page` / `obstacle_crush` / `skill_cast`）：`kSfxFiles` 里没有条目，
默认不出声，等用户在游戏里的 `SOUND LAB` 页挑文件绑上去（绑定存 `%LOCALAPPDATA%\OrbDuel\sound_map.json`）。

改映射只动 `src/audio/Audio.cpp` 里的 `kSfxFiles` 那张表；换文件就覆盖同名文件，**不用改代码**。

## 格式要点

- `orbduel/sfx/` 是 **OGG Vorbis**：靠 SDL2_mixer 解码（Vorbis 已静态编进那个 DLL）。
- `orbduel/bgm/` 是 **16-bit 单声道 22.05 kHz WAV**：芯片音乐不需要 44.1k，体积减半，Mix 加载时重采样。
- 两段 BGM 的**首尾样本都接近 0**、长度是整数小节，所以 `Mix` 的 loop 接回去听不出接缝。
- 重跑 `python tools/make_sfx.py` 会原样重建 `orbduel/*.wav` 和 `bgm/`（合成器是确定性的），
  但**不会**碰 `orbduel/sfx/`（那是拷进来的 Kenney 文件）。

## 许可证

- `kenney/` 和 `orbduel/sfx/` 里的 Kenney 文件：**CC0**，原名与声明见各包内 `License.txt`，
  登记在 `content/ASSETS.md`。
- `orbduel/` 里的 WAV：本项目自制（`tools/make_sfx.py`），CC0。
