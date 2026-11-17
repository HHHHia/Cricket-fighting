# 契约：physics

**Owner**：A　**依赖**：`core`　**被依赖**：`match`、`game`、`render`

## 职责

- 圆体运动积分（半隐式欧拉）
- 球-球、球-障碍、球-墙的检测与响应
- 可变场地 `Arena`（缩圈插值、压碎障碍；越界夹回在 `World::step` 里做）
- 产生 `hit` / `wall_bounce` / `obstacle_crushed` 事件

## 不负责

- 不扣血、不算连击、不认识技能 → `match`
- 不加载贴图、不管皮肤半径 → `render` 用 `Body.radius` 画就行
- 不读 JSON

## 公开接口

| 文件 | 内容 |
|---|---|
| `physics/Body.hpp` | `Body{ id, pos, vel, force, radius, mass, invMass, restitution, wallBounceBoost, wallGain, speedScale, speedCap, phasePush, ghost, active }` |
| `physics/Collision.hpp` | `Contact`、`collideCircles`、`resolveCircles`、`collideCircleRect`、`resolveCircleRect`、`collideCircleStatic`、`resolveCircleStatic` |
| `physics/Arena.hpp` | `Arena::bounds()`、`setShrinkTarget()`、`update()`（返回被压碎障碍的**副本**）、`resolveOverlaps()`、`obstacles()`、`addDynamicObstacle()` / `removeObstacle(id)` / `hasObstacle(id)`（运行时障碍，ADR-048）、`raycast()`（射线查询，返回 `RayHit{ hit, point, normal, dist, obstacleId }`）；`Obstacle{ shape, pos, size, radius, restitution, dynamic }`、`Obstacle::rect()`（仅 Rect，中心展开成轴对齐矩形） |
| `physics/World.hpp` | `World(EventBus&, Arena&)`、`addBody`、`step(dt)`、`bodies()`、`ignorePair(a, b, ignore)` |

## 不变量

1. `step()` 只做物理，**不**派发事件；事件入队，由外层 `dispatch()`。
2. 一次 `step(dt)` 内，每个 `Body` 的位置变化只由该步的速度与加速度决定（无隐式多步）。
3. 球速上限 = `min(Arena::maxSpeed(), Body.speedCap)`（`speedCap > 0` 时才参与，默认 0 = 只受地图限制；
   地图默认 1800 px/s），超出即夹紧。`speedCap` 由 `match` 每步按角色数值写入（ADR-054 的巨像限速）。
4. 越界夹回由 `World::step` **每步**做（缩圈期间 `bounds` 每步都变）；`Arena::resolveOverlaps()` 是同一套逻辑的备用实现，**当前没有调用点**。
5. 球被推出场地时，**只推回 + 反射，不加能量**。
6. `Body.mass > 0`；`invMass = 1/mass` 由 `addBody` 计算，外部不要手改。
7. 内缩比例取值范围 `0`–`1`：`1` 表示场地尺寸归零。缩到 0 的胜负由 `match` 决定，`physics` 不参与。
8. `Body.phasePush > 0` 的球**不做球-球分离**：穿过对方，只在刚接触那一步沿法线给对方加 `phasePush` 速度；
   同一个配对的连续重叠只算一次（`World` 内部按 id 配对去重，分开一步即清除）。谁开这个开关由 `match` 每步决定。
9. `phasePush` 不影响障碍与墙：贯穿只作用于球-球。
10. `Body.ghost == true` 的球同样**不做球-球分离**，但也不推人（`phasePush` 的「推开」那一步跳过）；
    `Hit` 事件照发（只算刚接触那一步），所以穿透不是「隐身」，撞击伤害对双方都成立。
11. 墙反弹的恢复系数 = `min(1, 全局 wallRestitution + Body.wallBounceBoost)`；
    只作用于**场地边界**，不影响障碍与球-球碰撞。`wallBounceBoost` 由 `match` 每步写入。
    反弹之后再乘 `max(0.05, 1 + Body.wallGain)`（正数撞墙不衰减反而加速，负数撞墙掉速，
    方向都保持不变；5% 是地板，防止一路乘到停住），
    超出的速度由每步开头的速度上限夹紧兜住。`wallGain` 同样由 `match` 写入（ADR-055）。
12. `Arena::update(dt)` 返回本步被缩圈压出边界的障碍**副本**（已经从场地移除），
    副本带 `id` 与实际位置 —— 调用方要用它发 `ObstacleCrushed`，压碎爆伤靠这个位置当圆心。
    返回 id 是不够的：障碍那一刻已经被 erase 了。
13. `World::ignorePair(a, b, true)` 让这一对 body **互相透明**：不做球-球分离、**不发 `Hit`**，
    对第三者的碰撞、对墙 / 障碍的碰撞都不受影响。`ignore` 传 `false` 恢复，`World::clear()` 一并清空。
    这是给 `match` 的血管连接用的（ADR-042）：两球要硬连在一起，不能再被弹性碰撞弹开或互吃撞击伤害。
    物理层不知道「血管」是什么，只是照着开关执行。
14. 配对透明**不影响** `phasePush` / `ghost` 的判定顺序：忽略检查在碰撞检测之前，两者不会叠加出怪行为。
15. `Body.speedScale`（默认 1.0）只缩**位移**：`step()` 里 `pos += vel × speedScale × dt`，
    `vel` 本身不动 —— 所以撞人 / 反弹仍按真实速度结算。谁开这个开关由 `match` 每步写入
    （定罪标记的减速，ADR-045）。
16. `Arena::raycast(from, dir, maxDist)` 是**纯几何查询**：只回答「沿这条射线最近的挡光面在哪」，
    不改任何状态、不知道谁在打谁。命中面 = 场地内边界四壁 + 每个障碍的轮廓（Rect 与 Circle），
    取最近的 `t > 1e-4`。
    - `RayHit.normal` 一律是**单位向量、指向入射的那一侧**，所以反射处处都是 `d' = d - 2(d·n)n`，
      不需要按墙/矩形/圆分类讨论；
    - `obstacleId = -1` 表示四壁；
    - `maxDist` 走完没撞到就返回 `hit = false`；
    - 起点已经在障碍内部时**不算命中**（几何已经叠在一起了，交给碰撞分离处理）；
    - 反射系数不参与：这是几何查询，折射一律按镜面算，`Obstacle.restitution` 在这里**不读**。
    调用方拿 `point + normal × 0.5` 当下一段的起点就行，别用原 `point`（会再打到自己）。

17. 运行时障碍（ADR-048）：`Arena::addDynamicObstacle()` 分配 id（从 1000 起，和地图障碍的序号不冲突）
    并把 `Obstacle.dynamic` 置 true；`removeObstacle(id)` 按 id 删。它们和地图障碍走**同一套**碰撞与射线
    路径，`Arena::update()` 缩圈时也一视同仁地压出并返回副本 —— 但调用方（`Game` / `Forecast`）
    看到 `dynamic == true` 要**跳过** `ObstacleCrushed`：临时障碍被缩圈吞掉只是消失，不该引爆压碎伤害。
    `clearObstacles()` 会连地图障碍一起清掉，所以 `Match::reset()` 只逐个 `removeObstacle()`。

## 禁止

- 在 `Body` 里加 `hp` / `skillId` / `texture` 字段（那是 `match` / `render` 的职责）
- 在物理里调用 `Renderer`
- 用 `float` 以外的类型做位置（保持一致，别混 `double`）

## 验收

- 两球对撞后总动量和能量在恢复系数 1.0 时守恒（误差 < 1e-3）
- 长跑 `--headless --seconds 600` 内没有球逃出 `Arena.bounds()`（`--autotest 600` 尚未实现）
- 缩圈到最小尺寸时仍无卡墙（场地装不下两个球时 `match` 会先结算，物理不会再跑）
