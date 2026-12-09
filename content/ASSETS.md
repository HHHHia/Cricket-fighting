# 素材登记 / Asset register

> 公开仓库，**只收 CC0、公有领域或自制素材**。每加一个文件就在这里登记一行。
> 从游戏里抠的图、来源不明的网图一律不许进仓库。

## 当前素材

> `audio/kenney/` 那 9 个 Kenney 原包 **不在仓库里**（`.gitignore` 挡着，13 MB / 711 个 OGG）。
> 下表列出它们只为记录来源——引擎实际播放的是 `audio/orbduel/` 里的精选副本；
> 原包随时能从 kenney.nl 免费重新下载（CC0）。所以克隆后看不到那几个目录是正常的。

| 文件 | 类型 | 来源 | 许可证 | 备注 |
|---|---|---|---|---|
| `characters/lancer/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 橙金矛头：亮边三角 + 中线 + 尖端高光；32×32 像素（高清源 128×128） | 
| `characters/singularity/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 黑洞：黑核 + 粉紫吸积盘（贴核最亮）+ 两道斜切高光弧；32×32 像素（高清源 128×128） |
| `characters/wooden-dummy/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 木人桩：深棕外圈 + 木色 + 三道年轮 + 红靶心；32×32 像素（高清源 128×128） |
| `characters/cryo/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 冰球：六棱冰晶 + 六个交替明暗棱面 + 白冰核；32×32 像素（高清源 128×128） |
| `characters/magma/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 熔岩球：玄武岩壳 + 三道三层裂缝（暗橙→亮橙→近白）+ 中心熔核；32×32 像素（高清源 128×128） |
| `characters/lumen/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 闪光：白金光球（白心 → 暖金 → 金边）+ 八道短光芒；32×32 像素（高清源 128×128） |
| `characters/bastion/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 堡垒：深钢六边装甲壳 + 六颗铆钉 + 琥珀色核心；32×32 像素（高清源 128×128） |
| `characters/urchin/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 刺球：深紫球体 + 八根尖刺 + 洋红核心；32×32 像素（高清源 128×128） |
| `characters/leeches/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 血蛭：暗红球体 + 三圈环节 + 亮红吸盘；32×32 像素（高清源 128×128） |
| `characters/colossus/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 巨像：八边形石壳 + 三道熔缝 + 琥珀核；32×32 像素（高清源 128×128） |
| `characters/prism/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 棱镜：菱形晶体 + 三条棱线 + 白光心；32×32 像素（高清源 128×128） |
| `characters/sapper/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 工兵：橄榄绿球 + 黄黑警示条 + 引信帽；32×32 像素（高清源 128×128） |
| `characters/hunter/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 猎手：深青球 + 回旋弧线 + 亮眼；32×32 像素（高清源 128×128） |
| `characters/plague/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 疫医：苍绿面具 + 黑喙 + 两点暗眼；32×32 像素（高清源 128×128） |
| `characters/judge/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 审判：深蓝球 + 金环 + 白色闪电；32×32 像素（高清源 128×128） |
| `audio/orbduel/sfx/` | 音效 | Kenney（从下面几个包里**精选 19 个**改名后拷进来，见 `content/audio/README.md`） | CC0 | 引擎实际播放的音效：`hit_light_*` / `hit_heavy_*` / `wall_*` / `skill_impact_0` / `skill_burst_0` / `ko` / `round_start` / `round_win` / `round_lose` / `cast_laser` / `cast_energy` / `cast_dark` / `ui_volume` / `ui_select` / `char_select` / `damage` |
| `audio/orbduel/bgm/` | 音效（BGM） | 本项目生成（`tools/make_sfx.py`） | CC0（自制） | 两段可无缝循环的 chiptune：`bgm_menu.wav`（20.0 s）、`bgm_match.wav`（14.55 s），22.05 kHz 单声道；合成器确定性，重跑同一个文件 |
| `audio/orbduel/*.wav`（14 个，`sfx/` 与 `bgm/` 之外） | 音效（备用） | 本项目生成（`tools/make_sfx.py`） | CC0（自制） | 16-bit 44.1 kHz 单声道，`SDL_LoadWAV` 直读；**引擎现在不播放它们**（打击/回弹/KO 已换成 Kenney 的 OGG），留作备用素材 |
| `audio/kenney/impact-sounds/` | 音效 | Kenney — https://kenney.nl/assets/impact-sounds | CC0 | 131 个 OGG：撞击/金属/脚步；许可证见包内 `License.txt` |
| `audio/kenney/interface-sounds/` | 音效 | Kenney — https://kenney.nl/assets/interface-sounds | CC0 | 101 个 OGG：按钮/确认/返回 |
| `audio/kenney/sci-fi-sounds/` | 音效 | Kenney — https://kenney.nl/assets/sci-fi-sounds | CC0 | 74 个 OGG：激光/充能/引擎；5.7 MB，目前只作备选 |
| `audio/kenney/music-jingles/` | 音效 | Kenney — https://kenney.nl/assets/music-jingles | CC0 | 86 个 OGG：短旋律，回合起止/胜负 |
| `audio/kenney/ui-audio/` | 音效 | Kenney — https://kenney.nl/assets/ui-audio | CC0 | 52 个 OGG：按钮/切换 |
| `audio/kenney/rpg-audio/` | 音效 | Kenney — https://kenney.nl/assets/rpg-audio | CC0 | 52 个 OGG：翻书/腰带/轻金属 |
| `audio/kenney/digital-audio/` | 音效 | Kenney — https://kenney.nl/assets/digital-audio | CC0 | 63 个 OGG：激光/升降音 |
| `audio/kenney/casino-audio/` | 音效 | Kenney — https://kenney.nl/assets/casino-audio | CC0 | 55 个 OGG：洗牌/摆放 |
| `audio/kenney/voiceover-pack/` | 音效 | Kenney — https://kenney.nl/assets/voiceover-pack | CC0 | 95 个 OGG（Female/Male 分目录）：数字/单词播报 |
| `fonts/PressStart2P-Regular.ttf` | 字体 | https://github.com/google/fonts/tree/main/ofl/pressstart2p | SIL OFL 1.1 | HUD 文字；许可证全文见 `fonts/OFL.txt` |

## 推荐素材站（都是 CC0 / 免费商用）

> `audio/kenney/` 里那 9 个**原包不进 git**（`.gitignore` 里挡着，13 MB / 711 个 OGG）：
> 引擎只播 `audio/orbduel/` 里的精选副本，原包随时能从 kenney.nl 重新下载（CC0）。

- https://kenney.nl/assets — 2D/UI 全套，CC0，风格统一
- https://opengameart.org — 筛选 License: CC0
- https://itch.io/game-assets/free — 注意逐个看许可证

## 登记格式

新增一行：`| 相对路径 | 贴图/音效/字体 | 作者 + 链接 | 许可证 | 备注 |`

导入前确认三件事：
1. 许可证允许**再分发**（CC0、CC-BY 可以；CC-BY-NC 不行，公开仓库也算分发）；
2. 署名要求（CC-BY 必须在 README 或本文件里署名）；
3. 图片尺寸与透明通道符合 `docs/CONTENT_FORMAT.md`。

### 随机事件图标（像素风，2026-11-18）

生成脚本：`tools/make_hazard_icons.py`（16×16，硬边 + 1px 描边，调色板 ≤6 色）。像素模式下
`drawHazardGlyph` 用它们替掉几何线条拼的标志；`--smooth` 仍走原来的程序化画法。

| 文件 | 类型 | 来源 | 许可证 | 备注 |
|---|---|---|---|---|
| `hazards/icons/heal.png` | 事件图标 | 本项目生成（`tools/make_hazard_icons.py`） | CC0（自制） | 回血：绿十字 |
| `hazards/icons/shield.png` | 事件图标 | 同上 | CC0（自制） | 护盾：蓝六边 |
| `hazards/icons/cooldown.png` | 事件图标 | 同上 | CC0（自制） | 减 CD：金环 + 箭头 |
| `hazards/icons/bounce.png` | 事件图标 | 同上 | CC0（自制） | 反弹糖：橙双箭头 |
| `hazards/icons/damage.png` | 事件图标 | 同上 | CC0（自制） | 炮击：红星芒 |
| `hazards/icons/portal.png` | 事件图标 | 同上 | CC0（自制） | 传送门：紫同心环 |
| `hazards/icons/launcher.png` | 事件图标 | 同上 | CC0（自制） | 弹射板：黄向上箭头 |
| `hazards/icons/block.png` | 事件图标 | 同上 | CC0（自制） | 可破坏掩体：灰砖墙 |
| `hazards/icons/meteor.png` | 事件图标 | 同上 | CC0（自制） | 陨石雨：橙火球 + 尾迹 |
| `hazards/icons/swap.png` | 事件图标 | 同上 | CC0（自制） | 换位：青双向环箭头 |
