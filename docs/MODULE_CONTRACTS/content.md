# 契约：content

**Owner**：C　**依赖**：`core` + nlohmann/json　**被依赖**：`game`、`match`

## 职责

- 定义数据模型（`CharacterDef` / `SkillDef` / `MapDef` 等）
- 扫描 `content/` 目录，解析 JSON，做结构与交叉校验
- 构建 `ContentPack`；提供 `LoadIssue` 错误列表
- 把玩家在编辑器里画的地图写回 `content/maps/<id>/map.json`，以及删除自建地图（`MapWriter`）
- 轮询文件修改时间，热重载变化的包（**未实现**，`poll()` 是空壳，见不变量 3）

## 不负责

- 不创建 `Body`、不决定伤害（`match` 的活）
- 不碰 SDL2、不加载贴图（只给出路径）
- 不写角色 / 技能文件：写盘只限 `MapWriter` 写地图（且只写 `custom-` 前缀的图）
- 不拼 UI 文案：草稿校验失败返回枚举（`DraftIssue`），中英文提示由 `game` 决定

## 公开接口

| 文件 | 内容 |
|---|---|
| `content/DataModel.hpp` | `SkinDef` `HitboxDef` `StatsDef` `TriggerDef` `ModifierDef` `VfxDef` `SkillDef` `CharacterDef` `ObstacleDef` `ChargeDef` `GravityDef` `OmnipullDef` `TrailDef` `BurstDef` `MeteorDef` `MissileDef` `MissileCenter` `ChaosDef` `OrbitDef` `StatusDef` `HazardSpec` `PatchDef` `StanceDef` `ShrinkDef` `HazardKind` `HazardDef` `HazardSettings` `MapDef` `BettingEconomy` `ContentPack`；`isActiveSkill()` 判定主动/被动；随机出生规则常量 `kSpawnDirJitterDeg` / `kSpawnPickRetries` / `kSpawnMinDistanceRatio` / `kSpawnWallMargin` / `kSpawnObstacleClearance` |
| `content/ContentLoader.hpp` | `ContentLoader(root)`、`loadAll()`、`poll()`、`pack()`、`issues()`、`hasFatal()`、`root()` |
| `content/MapWriter.hpp` | `MapDraft`（编辑器草稿）、`draftFromMap()`、`validateDraft()` → `DraftIssue`、`buildMap()`、`saveDraft()`、`deleteCustomMap()`、`isCustomMapId()`；预设表：`mapSizeForTier` / `sizeTierOf` / `paletteAt` / `shrinkFor` / `circleRadiusForTier` / `barSizeForTier` |

## 不变量

1. 加载失败**永远不抛异常给调用方**；失败信息进 `issues()`（`severity = error|warn`）。
2. 坏包不进入 `ContentPack`；`loadAll()` 先清空再加载，所以一次失败的加载不会留下「旧版本继续可用」（热重载接上时再定这条规则）。
3. `poll()` 设计为每 0.5 s 最多执行一次、只在文件时间戳变化时重载——**目前是空实现（热重载未接）**。
4. `id` 原样保留（不转小写、不校验字符集）；`sourceDir` 形如 `characters/lancer`，贴图路径由 `game` 拼成 `<contentRoot>/<sourceDir>/<texture>`。
5. 贴图路径不做 POSIX 化：Windows 下直接拼 `/`，跨平台时由 `std::filesystem` 接受。
6. `SkinDef.shape` 只存形状名（`sprite` 默认 / `triangle`），不认识几何细节；比例归 `game`。
7. `TriggerKind::Passive` 的技能不进冷却循环，由 `match` 在开局读一次；`ModifierOp::Pierce` 的 `minSpeed` / `push` 只对它有意义。
8. `gravity` / `omnipull` / `trail` / `meteor` / `orbit` 是独立的参数块（不是 `modifiers` 里的 op）：`SkillDef.gravity/omnipull/trail/meteor/orbit.enabled` 只有 JSON 里出现该块时才为真；
   `*From` → `*To` 的成长曲线归 `match`，`content` 只负责把数读对。有 `gravity` / `omnipull` / `trail` / `meteor` / `orbit` 的技能允许 `modifiers` 为空。`trail.spacing > 0` 表示移动留痕，`= 0` 表示只在施放时铺，`life = 0` 表示永久（见 CONTENT_FORMAT §2.9）；`burst` 是超速自爆的参数块（§2.10）；`meteor`（§2.11）与 `orbit`（§2.12）是熔岩的两个块。另外 `PhysicsDef.escape` 是地图级的低速脱困参数（所有球通用）。
   `missile`（导弹弹幕）与 `chaos`（混沌碰撞）是 ADR-044 补的两个块：`missile` 是主动块，只能配 `cooldown`，
   `chaos` 是纯被动，只能配 `passive`；`mine` 从 ADR-044 起**两种都允许**（工兵的地雷改成了常驻被动）。
   `beam.segments` / `beam.falloff`（ADR-046）只是折射参数（总长仍由 `length` 决定），
   `TrailDef.style` 只是渲染风格（`patch` / `shard`），两者都不改变 `content` 的职责边界。
   ADR-047~050 又补了四个块：`status`（状态层，§2.16）、`hazardOnCast` / `hazardOnWall`（危险物，
   `HazardSpec` 数组，各自一个）、`patch`（铺场）、`stance`（形态）。四者都允许 `modifiers` 为空；
   `hazardOnCast` 只能挂在主动技能上（它由施放触发），`hazardOnWall` / `patch` / `stance` / `status`
   都是被动。`HazardSpec.group = 0` 表示按数组序号分组，显式同值才共享 `maxAlive` 名额。
9. `hitbox.ghost` 是纯载体属性（这具身体能不能被穿过去），不绑定任何技能。
10. **一个角色最多带 1 个主动技能**：`isActiveSkill()` 为真的技能（`trigger.kind` 是 `cooldown` / `manual`）在一个角色的 `skills` 里最多出现 1 次；被动技能（`passive` / `on_hit` / `on_hit_by` / `on_low_hp` / `on_wall_bounce`）不限个数。违反时记 `error`。
11. `loadAll()` 只在「至少一个角色 + 至少一个地图」且 `hasFatal() == false` 时返回 true；任何 `error`（含第 10 条）都会让 `Game` 打印错误并以退出码 3 拒绝启动。
12. 枚举写错（kind / op / curve / vfx.type / vfx.on）记 **error**，不再静默回落成另一个枚举；角色引用不存在的技能也记 **error**。
13. 数组元素类型错（`"pos": ["a","b"]`）记 **warn** 并退回默认值，不许让异常穿出 `loadAll()`（外层还有一层 `try/catch` 兜底）。
14. `MapWriter` 的写盘顺序固定：先 `validateDraft()`，通过才落盘；失败只返回 `false` + 错误串（带系统错误码与**绝对路径**），不抛异常、不留下半截文件。
15. 写盘先试 `<contentRoot>/maps/<id>`，**失败再退到** `%LOCALAPPDATA%/OrbDuel/maps/<id>`（`userMapsRoot()`）；`ContentLoader` 两处都扫，同 id 以 content 里的为准。`draft.savedTo` 记录实际落点。
16. 只有 `custom-` 前缀的 id 能被写 / 删（`isCustomMapId`）；内置图永远只读——`validateDraft` 对内置 id 返回 `IdNotCustom`，`deleteCustomMap` 直接拒绝。删除时两处目录都会找。
16. 写出的 `map.json` 只含 `format 1` 的字段，尺寸 / 配色 / 缩圈全部来自预设常量表（3 档尺寸 × 3 档缩圈 × 4 套配色），所以同一张图读回来再存是**字节稳定**的，不会再被 `draftFromMap()` 猜歪。
17. 出生点**不再写进地图**（2026-11-16 起）：`MapDef` 没有 `spawns`，加载器也不解析这个字段——旧 `map.json` 里残留的 `spawns` 被静默忽略。生成是 `match` 的活（`Match::setup` 随机撒点），`content` 只查场地放不放得下。
18. `MapDef.hazards` 里只有**模板**，没有坐标：`HazardDef` 不解析任何 `pos` 字段。`kind` 写错记 **error**（`hazards[].kind`），
    `pickup` 的 `op` 写错记 **error**（`hazards[].op`，和 `modifiers[].op` 是同一套枚举，含 `cooldown_reset`）；数值范围交给 `validate_content.ps1`，
    加载器只保默认值不拦。
18a. `loadAll()` 先读 `content/hazards/default.json`（`loadDefaultHazards()`），把同一份
    `std::vector<HazardDef>` 传给 `loadMaps()`。地图**没有** `hazards` 键 → 整套继承；有键 →
    整体覆盖（`[]` 表示主动关掉）。`parseHazardList()` 是两条路径共用的解析函数，字段默认值只写一处。
    默认表缺失记 **warning**（地图仍然能加载，只是继承不到事件），`validate_content.ps1` 把它当 error。
18b. `HazardKind` 有 9 个值（ADR-059 加了 `block` / `meteor` / `swap`）。新增字段：
    `width`（block：0 = 圆，> 0 = 长条的短边）、`hp` + `impactScale`（block：总血量 / 每 1 px/s 撞击速度扣多少血，
    `hp = 0` 在加载器里被换成「撞不碎」）、`count` + `fallTime`（meteor：一轮几颗 / 下落秒数）。
    这三种一次性事件**不用** `warnTime` / `maxAlive`（不吃预警、也不占存续名额）。
    `HazardSettings` 另有两段运行时字段（不进内容文件）：`pickupEnabled[4]`（按 `pickupOpSlot(op)` 的拾取物细分）
    与 `randomOffKinds`（每局随机关几类，0–3）；它们由 `io/UserSettings` 落盘，`content` 只提供结构。
19. `MapDef.crush` 不写就是关的（`enabled = false`）。`MapWriter` 只写编辑器认识的那批字段，但保存前会把**旧 map.json 里的
    `hazards` 原样搬回来** —— 随机事件是手写内容，不搬的话在编辑器里存一次就丢了。`spawnMinDistanceRatio` 同理
    （出生点本身已经不在地图里了，那个字段仍然生效）。**旧文件没有 `hazards` 时不要凭空写一个空数组**：
    空数组的语义是「显式关掉所有事件」，会把默认表继承也一起关掉。
20. 随机出生点的可行性检查：加载期按**全体角色的最大半径** `+ kSpawnWallMargin` 算出可落点区域，
    要求它的**对角线** ≥ `场地短边 × MapDef.spawnMinDistanceRatio`；不满足记 **error**，整张图不进包。
    具体怎么撒点（拒绝采样 / 网格回退 / 对角兜底）是 `match` 的活，`content` 只管「场地够不够大」。
21. `content/betting/economy.json` 是竞猜数值（`BettingEconomy`）的唯一来源。缺文件时加载器记 **warning**
    并退回内置默认值（第三方内容目录照样能跑）；`validate_content.ps1` 则按 **error** 拒绝。
    范围 / 交叉检查只在脚本里做，loader 只负责把数读对（和 `hazards/default.json` 同一条策略）。

## 禁止

- 在解析代码里写死任何具体角色/技能名
- 用 `assert` 处理内容错误（要能带错误信息继续跑）
- 直接 `LoadTexture`（渲染层的事）

## 验收

- `validate_content.ps1` 与运行期加载的主要规则一致（都是 error）；细节差异见 `CONTENT_FORMAT.md` §5（两套规则，schema 不参与）
- 故意写坏一个 JSON：加载报明确 error，游戏以退出码 3 拒绝启动（不崩、不带着半坏内容跑）
- 给一个角色配 2 个 `cooldown` 技能：`validate_content.ps1` 和游戏加载都报同一条规则错误
- 重命名一个角色目录：重启后列表自动更新
- 编辑器存出来的图：`validate_content.ps1` 认（maps 计数 +1）、`--map custom-N` 能开局、删掉目录后列表里消失
