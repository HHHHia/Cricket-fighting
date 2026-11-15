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
| `content/DataModel.hpp` | `SkinDef` `HitboxDef` `StatsDef` `TriggerDef` `ModifierDef` `VfxDef` `SkillDef` `CharacterDef` `ObstacleDef` `SpawnDef` `ChargeDef` `GravityDef` `OmnipullDef` `TrailDef` `BurstDef` `MeteorDef` `OrbitDef` `ShrinkDef` `HazardKind` `HazardDef` `HazardSettings` `MapDef` `ContentPack`；`isActiveSkill()` 判定主动/被动；出生点规则常量 `kSpawnDirJitterDeg` / `kSpawnPickRetries` / `kSpawnMinDistanceRatio` / `kSpawnWallMargin` / `kSpawnObstacleClearance` |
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
9. `hitbox.ghost` 是纯载体属性（这具身体能不能被穿过去），不绑定任何技能。
10. **一个角色最多带 1 个主动技能**：`isActiveSkill()` 为真的技能（`trigger.kind` 是 `cooldown` / `manual`）在一个角色的 `skills` 里最多出现 1 次；被动技能（`passive` / `on_hit` / `on_hit_by` / `on_low_hp` / `on_wall_bounce`）不限个数。违反时记 `error`。
11. `loadAll()` 只在「至少一个角色 + 至少一个地图」且 `hasFatal() == false` 时返回 true；任何 `error`（含第 10 条）都会让 `Game` 打印错误并以退出码 3 拒绝启动。
12. 枚举写错（kind / op / curve / vfx.type / vfx.on）记 **error**，不再静默回落成另一个枚举；角色引用不存在的技能也记 **error**。
13. 数组元素类型错（`"pos": ["a","b"]`）记 **warn** 并退回默认值，不许让异常穿出 `loadAll()`（外层还有一层 `try/catch` 兜底）。
14. `MapWriter` 的写盘顺序固定：先 `validateDraft()`，通过才落盘；失败只返回 `false` + 错误串（带系统错误码与**绝对路径**），不抛异常、不留下半截文件。
15. 写盘先试 `<contentRoot>/maps/<id>`，**失败再退到** `%LOCALAPPDATA%/OrbDuel/maps/<id>`（`userMapsRoot()`）；`ContentLoader` 两处都扫，同 id 以 content 里的为准。`draft.savedTo` 记录实际落点。
16. 只有 `custom-` 前缀的 id 能被写 / 删（`isCustomMapId`）；内置图永远只读——`validateDraft` 对内置 id 返回 `IdNotCustom`，`deleteCustomMap` 直接拒绝。删除时两处目录都会找。
16. 写出的 `map.json` 只含 `format 1` 的字段，尺寸 / 配色 / 缩圈全部来自预设常量表（3 档尺寸 × 3 档缩圈 × 4 套配色），所以同一张图读回来再存是**字节稳定**的，不会再被 `draftFromMap()` 猜歪。
17. 出生点与任何障碍物的距离不足 30 px（球半径 24 + 6）算 `SpawnBlocked`；出生点距墙不足 30 px 算 `SpawnOutOfBounds`——两者都禁止保存。
18. `MapDef.hazards` 里只有**模板**，没有坐标：`HazardDef` 不解析任何 `pos` 字段。`kind` 写错记 **error**（`hazards[].kind`），
    `pickup` 的 `op` 写错记 **error**（`hazards[].op`，和 `modifiers[].op` 是同一套枚举，含 `cooldown_reset`）；数值范围交给 `validate_content.ps1`，
    加载器只保默认值不拦。
18a. `loadAll()` 先读 `content/hazards/default.json`（`loadDefaultHazards()`），把同一份
    `std::vector<HazardDef>` 传给 `loadMaps()`。地图**没有** `hazards` 键 → 整套继承；有键 →
    整体覆盖（`[]` 表示主动关掉）。`parseHazardList()` 是两条路径共用的解析函数，字段默认值只写一处。
    默认表缺失记 **warning**（地图仍然能加载，只是继承不到事件），`validate_content.ps1` 把它当 error。
19. `MapDef.crush` 不写就是关的（`enabled = false`）。`MapWriter` 只写编辑器认识的那批字段，但保存前会把**旧 map.json 里的
    `hazards` 原样搬回来** —— 随机事件是手写内容，不搬的话在编辑器里存一次就丢了。`spawns` 第 3 个之后的
    候选点与 `spawnMinDistanceRatio` 同理（编辑器只画前两个点）：搬回来之后如果和改过的障碍/尺寸冲突，
    加载期会报 error，改法是手改 JSON，不是让写盘静默丢掉。**旧文件没有 `hazards` 时不要凭空写一个空数组**：
    空数组的语义是「显式关掉所有事件」，会把默认表继承也一起关掉。
20. `spawns` 是候选池（≥ 2 个）：加载期按**全体角色的最大半径** `+ kSpawnWallMargin` 查离墙、
    按 `kSpawnObstacleClearance` 查是否压在障碍上，并检查池里至少有一对点间距 ≥
    `场地短边 × MapDef.spawnMinDistanceRatio`；任一不满足记 **error**，整张图不进包。
    抽样（不放回抽 2 个 + 重抽 / 回退）是 `match` 的活，`content` 只保证「池里存在合法组合」。

## 禁止

- 在解析代码里写死任何具体角色/技能名
- 用 `assert` 处理内容错误（要能带错误信息继续跑）
- 直接 `LoadTexture`（渲染层的事）

## 验收

- `validate_content.ps1` 与运行期加载的主要规则一致（都是 error）；细节差异见 `CONTENT_FORMAT.md` §4（两套规则，schema 不参与）
- 故意写坏一个 JSON：加载报明确 error，游戏以退出码 3 拒绝启动（不崩、不带着半坏内容跑）
- 给一个角色配 2 个 `cooldown` 技能：`validate_content.ps1` 和游戏加载都报同一条规则错误
- 重命名一个角色目录：重启后列表自动更新
- 编辑器存出来的图：`validate_content.ps1` 认（maps 计数 +1）、`--map custom-N` 能开局、删掉目录后列表里消失
