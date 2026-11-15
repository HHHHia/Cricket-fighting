# 素材登记 / Asset register

> 公开仓库，**只收 CC0、公有领域或自制素材**。每加一个文件就在这里登记一行。
> 从游戏里抠的图、来源不明的网图一律不许进仓库。

## 当前素材

| 文件 | 类型 | 来源 | 许可证 | 备注 |
|---|---|---|---|---|
| `characters/lancer/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 橙金矛头：亮边三角 + 中线 + 尖端高光；128×128 | 
| `characters/singularity/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 黑洞：黑核 + 粉紫吸积盘（贴核最亮）+ 两道斜切高光弧；128×128 |
| `characters/wooden-dummy/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 木人桩：深棕外圈 + 木色 + 三道年轮 + 红靶心；128×128 |
| `characters/cryo/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 冰球：六棱冰晶 + 六个交替明暗棱面 + 白冰核；128×128 |
| `characters/magma/skin.png` | 球体贴图 | 本项目生成（`tools/make_skins.py`） | CC0（自制） | 熔岩球：玄武岩壳 + 三道三层裂缝（暗橙→亮橙→近白）+ 中心熔核；128×128 |
| `fonts/PressStart2P-Regular.ttf` | 字体 | https://github.com/google/fonts/tree/main/ofl/pressstart2p | SIL OFL 1.1 | HUD 文字；许可证全文见 `fonts/OFL.txt` |

## 推荐素材站（都是 CC0 / 免费商用）

- https://kenney.nl/assets — 2D/UI 全套，CC0，风格统一
- https://opengameart.org — 筛选 License: CC0
- https://itch.io/game-assets/free — 注意逐个看许可证

## 登记格式

新增一行：`| 相对路径 | 贴图/音效/字体 | 作者 + 链接 | 许可证 | 备注 |`

导入前确认三件事：
1. 许可证允许**再分发**（CC0、CC-BY 可以；CC-BY-NC 不行，公开仓库也算分发）；
2. 署名要求（CC-BY 必须在 README 或本文件里署名）；
3. 图片尺寸与透明通道符合 `docs/CONTENT_FORMAT.md`。
