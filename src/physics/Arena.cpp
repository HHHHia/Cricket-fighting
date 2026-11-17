#include "orbduel/physics/Arena.hpp"

#include <algorithm>
#include <cmath>

namespace orbduel {

namespace {

// 射线求交时判定「贴着面」的容差：太小会把反射点算回自己身上，太大又会漏掉薄障碍。
constexpr float kRayEps = 1e-4f;
constexpr float kRayAxisEps = 1e-6f;

Rect insetRect(const Rect& base, float inset01) {
    const float minSide = std::min(base.w, base.h);
    const float px = clampf(inset01, 0.0f, 1.0f) * 0.5f * minSide;
    Rect out;
    out.x = base.x + px;
    out.y = base.y + px;
    out.w = base.w - px * 2.0f;
    out.h = base.h - px * 2.0f;
    return out;
}

} // namespace

Arena::Arena() = default;

void Arena::configure(Rect baseBounds, float maxSpeed) {
    base_ = baseBounds;
    current_ = baseBounds;
    target_ = baseBounds;
    inset01_ = 0.0f;
    shrinkFrom_ = 0.0f;
    shrinkTo_ = 0.0f;
    shrinkTime_ = 0.0f;
    shrinkDuration_ = 0.0f;
    shrinking_ = false;
    maxSpeed_ = maxSpeed;
}

void Arena::addObstacle(const Obstacle& obstacle) {
    obstacles_.push_back(obstacle);
}

void Arena::clearObstacles() {
    obstacles_.clear();
    nextObstacleId_ = 1000;
}

int Arena::addDynamicObstacle(const Obstacle& obstacle) {
    Obstacle copy = obstacle;
    copy.dynamic = true;
    copy.id = nextObstacleId_;
    ++nextObstacleId_;
    obstacles_.push_back(copy);
    return copy.id;
}

bool Arena::removeObstacle(int id) {
    for (std::size_t i = 0; i < obstacles_.size(); ++i) {
        if (obstacles_[i].id != id) {
            continue;
        }
        obstacles_.erase(obstacles_.begin() + static_cast<std::ptrdiff_t>(i));
        return true;
    }
    return false;
}

bool Arena::hasObstacle(int id) const {
    for (const Obstacle& obstacle : obstacles_) {
        if (obstacle.id == id) {
            return true;
        }
    }
    return false;
}

Rect Arena::bounds() const { return current_; }
Rect Arena::baseBounds() const { return base_; }
Rect Arena::targetBounds() const { return target_; }
float Arena::maxSpeed() const { return maxSpeed_; }
bool Arena::isShrinking() const { return shrinking_; }
float Arena::inset01() const { return inset01_; }

void Arena::setShrinkTarget(float inset01, float duration) {
    const float clamped = clampf(inset01, 0.0f, 1.0f);
    shrinkFrom_ = inset01_;
    shrinkTo_ = clamped;
    shrinkTime_ = 0.0f;
    shrinkDuration_ = duration > 0.0f ? duration : 0.0f;
    shrinking_ = shrinkDuration_ > 0.0f;
    target_ = insetRect(base_, clamped);
    if (!shrinking_) {
        inset01_ = clamped;
        current_ = target_;
    }
}

std::vector<Obstacle> Arena::update(float dt) {
    std::vector<Obstacle> crushed;

    if (shrinking_) {
        shrinkTime_ += dt;
        float t = 1.0f;
        if (shrinkDuration_ > 0.0f) {
            t = clampf(shrinkTime_ / shrinkDuration_, 0.0f, 1.0f);
        }
        const float smooth = t * t * (3.0f - 2.0f * t);
        inset01_ = shrinkFrom_ + (shrinkTo_ - shrinkFrom_) * smooth;
        current_ = insetRect(base_, inset01_);
        if (t >= 1.0f) {
            shrinking_ = false;
            inset01_ = shrinkTo_;
            current_ = target_;
        }
    }

    // 缩圈压出边界的障碍直接碎掉
    for (std::size_t i = 0; i < obstacles_.size();) {
        const Obstacle& obstacle = obstacles_[i];
        bool inside = true;
        if (obstacle.shape == ObstacleShape::Rect) {
            const float halfW = obstacle.size.x * 0.5f;
            const float halfH = obstacle.size.y * 0.5f;
            inside = obstacle.pos.x - halfW >= current_.left() &&
                     obstacle.pos.x + halfW <= current_.right() &&
                     obstacle.pos.y - halfH >= current_.top() &&
                     obstacle.pos.y + halfH <= current_.bottom();
        } else {
            inside = obstacle.pos.x - obstacle.radius >= current_.left() &&
                     obstacle.pos.x + obstacle.radius <= current_.right() &&
                     obstacle.pos.y - obstacle.radius >= current_.top() &&
                     obstacle.pos.y + obstacle.radius <= current_.bottom();
        }

        if (inside) {
            ++i;
            continue;
        }

        crushed.push_back(obstacle);
        obstacles_.erase(obstacles_.begin() + static_cast<std::ptrdiff_t>(i));
    }

    return crushed;
}

bool Arena::contains(Vec2 point, float radius) const {
    return point.x - radius >= current_.left() &&
           point.x + radius <= current_.right() &&
           point.y - radius >= current_.top() &&
           point.y + radius <= current_.bottom();
}

RayHit Arena::raycast(Vec2 from, Vec2 dir, float maxDist) const {
    RayHit best;
    if (maxDist <= 0.0f) {
        return best;
    }
    const Vec2 d = normalized(dir);
    if (lengthSq(d) < 0.5f) {
        return best;
    }

    float bestT = maxDist;

    // ---- 四壁：从场内出发，每根轴最多只有一个方向能出去 ----
    if (d.x > kRayAxisEps) {
        const float t = (current_.right() - from.x) / d.x;
        if (t > kRayEps && t < bestT) {
            bestT = t;
            best.hit = true;
            best.obstacleId = -1;
            best.normal = Vec2{-1.0f, 0.0f};
        }
    } else if (d.x < -kRayAxisEps) {
        const float t = (current_.left() - from.x) / d.x;
        if (t > kRayEps && t < bestT) {
            bestT = t;
            best.hit = true;
            best.obstacleId = -1;
            best.normal = Vec2{1.0f, 0.0f};
        }
    }
    if (d.y > kRayAxisEps) {
        const float t = (current_.bottom() - from.y) / d.y;
        if (t > kRayEps && t < bestT) {
            bestT = t;
            best.hit = true;
            best.obstacleId = -1;
            best.normal = Vec2{0.0f, -1.0f};
        }
    } else if (d.y < -kRayAxisEps) {
        const float t = (current_.top() - from.y) / d.y;
        if (t > kRayEps && t < bestT) {
            bestT = t;
            best.hit = true;
            best.obstacleId = -1;
            best.normal = Vec2{0.0f, 1.0f};
        }
    }

    // ---- 障碍物 ----
    for (const Obstacle& obstacle : obstacles_) {
        Vec2 entryNormal{};
        float entry = 0.0f;
        bool hit = false;

        if (obstacle.shape == ObstacleShape::Rect) {
            const Rect rect = obstacle.rect();
            float tEnter = 0.0f;
            float tExit = bestT;
            bool alive = true;
            Vec2 normal{};

            // x 方向的两块板
            if (std::fabs(d.x) < kRayAxisEps) {
                alive = from.x >= rect.x && from.x <= rect.x + rect.w;
            } else {
                float tNear = (rect.x - from.x) / d.x;
                float tFar = (rect.x + rect.w - from.x) / d.x;
                Vec2 nNear{-1.0f, 0.0f};
                Vec2 nFar{1.0f, 0.0f};
                if (tNear > tFar) {
                    std::swap(tNear, tFar);
                    const Vec2 tmp = nNear;
                    nNear = nFar;
                    nFar = tmp;
                }
                if (tNear > tEnter) {
                    tEnter = tNear;
                    normal = nNear;
                }
                if (tFar < tExit) {
                    tExit = tFar;
                }
            }
            // y 方向的两块板
            if (alive) {
                if (std::fabs(d.y) < kRayAxisEps) {
                    alive = from.y >= rect.y && from.y <= rect.y + rect.h;
                } else {
                    float tNear = (rect.y - from.y) / d.y;
                    float tFar = (rect.y + rect.h - from.y) / d.y;
                    Vec2 nNear{0.0f, -1.0f};
                    Vec2 nFar{0.0f, 1.0f};
                    if (tNear > tFar) {
                        std::swap(tNear, tFar);
                        const Vec2 tmp = nNear;
                        nNear = nFar;
                        nFar = tmp;
                    }
                    if (tNear > tEnter) {
                        tEnter = tNear;
                        normal = nNear;
                    }
                    if (tFar < tExit) {
                        tExit = tFar;
                    }
                }
            }
            // 起点已经在矩形里（tEnter 一直是 0、法线没被填过）就不算命中：
            // 光束是从球心出发的，起点落在障碍里说明两个几何已经叠在一起了，交给物理去推。
            if (alive && tEnter > kRayEps && tEnter < tExit && tEnter < bestT) {
                hit = true;
                entry = tEnter;
                entryNormal = normal;
            }
        } else if (obstacle.radius > 0.0f) {
            const Vec2 offset = from - obstacle.pos;
            const float b = dot(offset, d);
            const float c = dot(offset, offset) - obstacle.radius * obstacle.radius;
            const float disc = b * b - c;
            if (disc >= 0.0f) {
                const float t = -b - std::sqrt(disc);
                if (t > kRayEps && t < bestT) {
                    hit = true;
                    entry = t;
                    entryNormal = normalized(from + d * t - obstacle.pos);
                }
            }
        }

        if (hit) {
            bestT = entry;
            best.hit = true;
            best.obstacleId = obstacle.id;
            best.normal = entryNormal;
        }
    }

    if (best.hit) {
        best.dist = bestT;
        best.point = from + d * bestT;
    }
    return best;
}

bool Arena::resolveOverlaps(Body& body, float wallRestitution) {
    bool moved = false;
    const float r = body.radius;

    if (body.pos.x - r < current_.left()) {
        body.pos.x = current_.left() + r;
        if (body.vel.x < 0.0f) {
            body.vel.x = -body.vel.x * wallRestitution;
        }
        moved = true;
    }
    if (body.pos.x + r > current_.right()) {
        body.pos.x = current_.right() - r;
        if (body.vel.x > 0.0f) {
            body.vel.x = -body.vel.x * wallRestitution;
        }
        moved = true;
    }
    if (body.pos.y - r < current_.top()) {
        body.pos.y = current_.top() + r;
        if (body.vel.y < 0.0f) {
            body.vel.y = -body.vel.y * wallRestitution;
        }
        moved = true;
    }
    if (body.pos.y + r > current_.bottom()) {
        body.pos.y = current_.bottom() - r;
        if (body.vel.y > 0.0f) {
            body.vel.y = -body.vel.y * wallRestitution;
        }
        moved = true;
    }

    return moved;
}

std::vector<Obstacle>& Arena::obstacles() { return obstacles_; }
const std::vector<Obstacle>& Arena::obstacles() const { return obstacles_; }

} // namespace orbduel
