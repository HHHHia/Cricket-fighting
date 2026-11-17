#include "orbduel/physics/World.hpp"

#include <algorithm>
#include <cmath>

#include "orbduel/core/Event.hpp"
#include "orbduel/core/Rng.hpp"
#include "orbduel/physics/Arena.hpp"
#include "orbduel/physics/Collision.hpp"

namespace orbduel {

namespace {

Vec2 applyJitter(Vec2 velocity, float degrees, Rng* rng) {
    if (rng == nullptr || degrees <= 0.0f) {
        return velocity;
    }
    const float radians = degToRad(rng->range(-degrees, degrees));
    return rotated(velocity, radians);
}

// 配对键：小 id 放高位、大 id 放低位，和 phaseContacts_ 同一套约定。
std::uint64_t pairKey(int a, int b) {
    const int low = std::min(a, b);
    const int high = std::max(a, b);
    return (static_cast<std::uint64_t>(low) << 32) | static_cast<std::uint32_t>(high);
}

} // namespace

World::World(EventBus& events, Arena& arena)
    : events_(events), arena_(arena) {}

void World::setRng(Rng& rng) { rng_ = &rng; }

void World::setWallParams(float restitution, float jitterDeg) {
    wallRestitution_ = restitution;
    jitterDeg_ = jitterDeg;
}

int World::addBody(const Body& body) {
    Body copy = body;
    copy.id = static_cast<int>(bodies_.size());
    copy.invMass = copy.mass > 0.0f ? 1.0f / copy.mass : 0.0f;
    bodies_.push_back(copy);
    return copy.id;
}

void World::clear() {
    bodies_.clear();
    phaseContacts_.clear();
    ignoredPairs_.clear();
}

void World::ignorePair(int a, int b, bool ignore) {
    if (a < 0 || b < 0 || a == b) {
        return;
    }
    const std::uint64_t key = pairKey(a, b);
    if (ignore) {
        ignoredPairs_.insert(key);
    } else {
        ignoredPairs_.erase(key);
    }
}

Body* World::body(int id) {
    if (id < 0 || id >= static_cast<int>(bodies_.size())) {
        return nullptr;
    }
    return &bodies_[static_cast<std::size_t>(id)];
}

const Body* World::body(int id) const {
    if (id < 0 || id >= static_cast<int>(bodies_.size())) {
        return nullptr;
    }
    return &bodies_[static_cast<std::size_t>(id)];
}

std::vector<Body>& World::bodies() { return bodies_; }
const std::vector<Body>& World::bodies() const { return bodies_; }

void World::step(float dt) {
    const Rect bounds = arena_.bounds();
    const float maxSpeed = arena_.maxSpeed();

    // 1) 外力（加速度）→ 速度 → 位置
    for (Body& b : bodies_) {
        if (!b.active) {
            continue;
        }
        b.vel += b.force * dt;
        b.force = Vec2{};
        const float speed = lengthOf(b.vel);
        float cap = maxSpeed;
        if (b.speedCap > 0.0f && b.speedCap < cap) {
            cap = b.speedCap;
        }
        if (speed > cap && speed > 0.0f) {
            b.vel *= cap / speed;
        }
        b.pos += b.vel * b.speedScale * dt;
    }

    // 2) 球-球
    std::set<std::uint64_t> phaseContacts;
    for (std::size_t i = 0; i < bodies_.size(); ++i) {
        for (std::size_t j = i + 1; j < bodies_.size(); ++j) {
            Body& a = bodies_[i];
            Body& b = bodies_[j];
            if (!a.active || !b.active) {
                continue;
            }
            // 配对互相透明（血管连接）：不分离、不发 Hit，等于两球之间没有碰撞
            if (!ignoredPairs_.empty() && ignoredPairs_.count(pairKey(a.id, b.id)) != 0) {
                continue;
            }
            const Contact contact = collideCircles(a, b);
            if (!contact.hit) {
                continue;
            }
            const float closing = contact.relSpeed;

            // 贯穿体：不分离、不换速度；对方只在「刚撞上」的那一步被推开一次。
            // 重叠期间会连续命中同一个配对，所以用 phaseContacts_ 记住「这一趟已经算过」。
            const bool aPhases = a.ghost || a.phasePush > 0.0f;
            const bool bPhases = b.ghost || b.phasePush > 0.0f;
            if (aPhases || bPhases) {
                const int low = std::min(a.id, b.id);
                const int high = std::max(a.id, b.id);
                const std::uint64_t key =
                    (static_cast<std::uint64_t>(low) << 32) | static_cast<std::uint32_t>(high);
                const bool firstTouch = phaseContacts_.count(key) == 0;
                phaseContacts.insert(key);
                if (!firstTouch || closing <= 0.0f) {
                    continue;
                }
                // 黑洞（ghost）：谁都不弹、谁都不推，只是穿过去
                if (a.ghost || b.ghost) {
                    // 不推
                } else if (aPhases && !bPhases) {
                    b.vel += contact.normal * a.phasePush;
                } else if (bPhases && !aPhases) {
                    a.vel -= contact.normal * b.phasePush;
                }
            } else {
                resolveCircles(a, b, contact);
            }

            Event event;
            event.type = EventType::Hit;
            event.a = a.id;
            event.b = b.id;
            event.pos = contact.point;
            event.normal = contact.normal;
            event.value = closing > 0.0f ? closing : 0.0f;
            events_.publish(event);
        }
    }
    phaseContacts_.swap(phaseContacts);

    // 3) 障碍
    for (Body& b : bodies_) {
        if (!b.active) {
            continue;
        }
        for (const Obstacle& obstacle : arena_.obstacles()) {
            Contact contact;
            bool hit = false;

            if (obstacle.shape == ObstacleShape::Rect) {
                const Rect rect = obstacle.rect();
                hit = collideCircleRect(b, rect, contact);
                if (hit) {
                    resolveCircleRect(b, rect, contact, obstacle.restitution);
                }
            } else {
                hit = collideCircleStatic(b, obstacle.pos, obstacle.radius, contact);
                if (hit) {
                    resolveCircleStatic(b, obstacle.pos, obstacle.radius, contact, obstacle.restitution);
                }
            }

            if (hit) {
                Event event;
                event.type = EventType::WallBounce;
                event.a = b.id;
                event.pos = contact.point;
                event.normal = contact.normal;
                event.value = lengthOf(b.vel);
                events_.publish(event);
            }
        }
    }

    // 4) 场地边界
    for (Body& b : bodies_) {
        if (!b.active) {
            continue;
        }

        // 反弹糖：每个 Body 可以带一点额外恢复系数（钳到 1.0），所以墙反弹不能直接用全局值
        const float wallRest = clampf(wallRestitution_ + b.wallBounceBoost, 0.0f, 1.0f);

        bool bounced = false;
        Vec2 normal{0.0f, 0.0f};

        if (b.pos.x - b.radius < bounds.left()) {
            b.pos.x = bounds.left() + b.radius;
            if (b.vel.x < 0.0f) {
                b.vel.x = -b.vel.x * wallRest;
                bounced = true;
                normal = Vec2{1.0f, 0.0f};
            }
        }
        if (b.pos.x + b.radius > bounds.right()) {
            b.pos.x = bounds.right() - b.radius;
            if (b.vel.x > 0.0f) {
                b.vel.x = -b.vel.x * wallRest;
                bounced = true;
                normal = Vec2{-1.0f, 0.0f};
            }
        }
        if (b.pos.y - b.radius < bounds.top()) {
            b.pos.y = bounds.top() + b.radius;
            if (b.vel.y < 0.0f) {
                b.vel.y = -b.vel.y * wallRest;
                bounced = true;
                normal = Vec2{0.0f, 1.0f};
            }
        }
        if (b.pos.y + b.radius > bounds.bottom()) {
            b.pos.y = bounds.bottom() - b.radius;
            if (b.vel.y > 0.0f) {
                b.vel.y = -b.vel.y * wallRest;
                bounced = true;
                normal = Vec2{0.0f, -1.0f};
            }
        }

        if (bounced) {
            // 撞墙增益 / 撞墙掉速：反射之后再把整体速度乘 (1 + wallGain)，
            // 正数是「撞墙加速」（光系被动），负数是「撞墙掉速」（巨像的硬壁）。
            // 上限靠每步开头那次 maxSpeed 夹紧兜住，所以这里不另做钳制。
            if (b.wallGain != 0.0f) {
                b.vel = b.vel * std::max(0.05f, 1.0f + b.wallGain);
            }
            b.vel = applyJitter(b.vel, jitterDeg_, rng_);
            Event event;
            event.type = EventType::WallBounce;
            event.a = b.id;
            event.pos = b.pos;
            event.normal = normal;
            event.value = lengthOf(b.vel);
            events_.publish(event);
        }
    }
}

} // namespace orbduel
