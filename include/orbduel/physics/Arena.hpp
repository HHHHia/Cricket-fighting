#pragma once

// 场地：可缩放的矩形边界 + 静态障碍。
//
// 三态矩形：
//   base    原始边界（由 map.size 决定）
//   current 球真正反弹的边界（缩圈时被插值）
//   target  缩圈目标
//
// 不变量：只能用 setShrinkTarget() 改尺寸，不要直接写 bounds（见 AGENTS 常见坑）。

#include <vector>

#include "orbduel/core/Types.hpp"
#include "orbduel/physics/Body.hpp"

namespace orbduel {

enum class ObstacleShape {
    Rect = 0,
    Circle
};

struct Obstacle {
    int id = -1;
    ObstacleShape shape = ObstacleShape::Rect;
    Vec2 pos{};            // Rect 用中心；Circle 用圆心
    Vec2 size{};           // 仅 Rect：宽高
    float radius = 0.0f;   // 仅 Circle
    float restitution = 1.0f;

    // 运行时生成的障碍（ADR-048：巨像的石柱）。物理层只关心「它是不是临时加的」：
    // 缩圈把它压出场外时，调用方据此跳过 ObstacleCrushed（临时障碍不该触发压碎爆伤）。
    bool dynamic = false;

    // 仅 Rect：把中心 + 宽高展开成轴对齐矩形。碰撞和绘制共用一个定义。
    Rect rect() const {
        return Rect{pos.x - size.x * 0.5f, pos.y - size.y * 0.5f, size.x, size.y};
    }
};

// 一条射线打到东西的结果。normal 一律是**单位向量、指向入射的那一侧**，
// 所以反射公式处处都是 d' = d - 2(d·n)n，不用分类讨论。
struct RayHit {
    bool hit = false;
    Vec2 point{};
    Vec2 normal{};
    float dist = 0.0f;
    int obstacleId = -1;   // -1 = 场地边界（四壁）
};

class Arena {
public:
    Arena();
    ~Arena() = default;

    void configure(Rect baseBounds, float maxSpeed);

    void addObstacle(const Obstacle& obstacle);
    void clearObstacles();

    // 运行时障碍（ADR-048）：id 由 Arena 分配（从 1000 起，不与地图障碍的序号冲突），
    // 返回新 id，用 removeObstacle(id) 拆掉。同一 id 已经存在时不会重复添加。
    int addDynamicObstacle(const Obstacle& obstacle);
    bool removeObstacle(int id);
    bool hasObstacle(int id) const;

    Rect bounds() const;
    Rect baseBounds() const;
    Rect targetBounds() const;
    float maxSpeed() const;

    // inset01：相对原始尺寸的内缩比例，[0, 0.9]；duration 秒内平滑过渡。
    void setShrinkTarget(float inset01, float duration);

    bool isShrinking() const;
    float inset01() const;

    // 每步调用，推进缩圈插值；返回本步被压出边界的障碍**副本**（已经从场地移除）。
    // 副本里带 id 与位置 —— 调用方要用它发 ObstacleCrushed（压碎爆伤需要爆炸中心）。
    // 调用方（Zone / World / Game）负责把副本转成 ObstacleCrushed 事件。
    std::vector<Obstacle> update(float dt);

    // 球是否完整落在当前边界内。
    bool contains(Vec2 point, float radius) const;

    // 从 from 沿 dir 走 maxDist，找最近的一个「会挡光的面」：四壁或障碍物边界。
    // 只做几何查询，不知道谁在打谁（伤害由 match 按结果自己结算）。
    // dir 不必是单位向量，内部会归一化；从 inside 出发时一定能在 maxDist 内打到某一面。
    RayHit raycast(Vec2 from, Vec2 dir, float maxDist) const;

    // 把越界的球推回并反射（恢复系数 ×0.9，不加能量）。返回是否触发。
    bool resolveOverlaps(Body& body, float wallRestitution);

    std::vector<Obstacle>& obstacles();
    const std::vector<Obstacle>& obstacles() const;

private:
    Rect base_{};
    Rect current_{};
    Rect target_{};

    float inset01_ = 0.0f;
    float shrinkFrom_ = 0.0f;
    float shrinkTo_ = 0.0f;
    float shrinkTime_ = 0.0f;
    float shrinkDuration_ = 0.0f;
    bool shrinking_ = false;

    float maxSpeed_ = 1800.0f;
    int nextObstacleId_ = 1000;
    std::vector<Obstacle> obstacles_;
};

} // namespace orbduel
