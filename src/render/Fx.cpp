#include "orbduel/render/Fx.hpp"

#include <cmath>
#include <cstdio>

#include "orbduel/core/Event.hpp"
#include "orbduel/render/Renderer.hpp"

namespace orbduel {

namespace {
std::uint8_t fade(std::uint8_t base, float ratio) {
    const float value = static_cast<float>(base) * ratio;
    if (value <= 0.0f) {
        return 0;
    }
    if (value >= 255.0f) {
        return 255;
    }
    return static_cast<std::uint8_t>(value);
}
} // namespace

Fx::Fx() = default;

void Fx::bind(EventBus& events) {
    events.subscribe(EventType::Hit, [this](const Event& event) {
        const float speed = event.value;
        const Vec2 dir = lengthOf(event.normal) > 0.001f ? normalized(event.normal)
                                                         : Vec2{1.0f, 0.0f};
        // 扇形火花（ADR-060）：主要沿法线方向喷，反向回溅几颗慢的。
        // 撞得越快弧越窄、颗数越多，看着像「撞出一条缝」而不是「炸成一团」。
        const bool heavy = speed > 150.0f;
        const float spread = clampf(0.95f - speed * 0.0011f, 0.32f, 0.95f);
        spawnBurstDir(event.pos, heavy ? 12 : 6, 150.0f + speed * 0.45f, Rgba{255, 208, 140, 255},
                      dir, spread, heavy ? 5 : 3);
        // 白芯：短命、贴脸、比外圈快一半，读起来像「撞出一点白热」
        spawnBurstDir(event.pos, heavy ? 4 : 2, 220.0f + speed * 0.5f,
                      Rgba{255, 255, 240, 235}, dir, spread * 0.35f, 0);
        spawnRing(event.pos, 22.0f + speed * 0.06f, Rgba{255, 240, 200, 200});
        addShakeDir(1.5f + speed * 0.008f, dir);
        // 分级顿帧：轻碰不顿（观战会一直在卡帧），越快越久，上限 0.07 s。
        // 冷却 0.16 s：一次接触会连着发好几条 Hit（同一帧多个固定步），别叠加成慢动作。
        if (speed > 120.0f && hitStopCd_ <= 0.0f) {
            addHitStop(clampf(0.02f + (speed - 120.0f) * 0.00012f, 0.02f, 0.07f));
            hitStopCd_ = 0.16f;
        }
    });

    events.subscribe(EventType::WallBounce, [this](const Event& event) {
        if (event.value > 260.0f) {
            spawnBurst(event.pos, 5, 40.0f, Rgba{140, 170, 255, 160});
        }
    });

    events.subscribe(EventType::ObstacleCrushed, [this](const Event& event) {
        spawnBurst(event.pos, 24, 130.0f, Rgba{200, 200, 210, 255});
        spawnRing(event.pos, 40.0f, Rgba{220, 220, 230, 200});
        addShake(3.0f);
    });

    events.subscribe(EventType::SkillCast, [this](const Event& event) {
        spawnRing(event.pos, 34.0f, Rgba{120, 220, 255, 220});
    });

    events.subscribe(EventType::SkillExpire, [this](const Event& event) {
        spawnBurst(event.pos, 28, 240.0f, Rgba{190, 140, 255, 255});
        spawnRing(event.pos, event.value > 8.0f ? event.value : 40.0f, Rgba{200, 160, 255, 220});
        addShake(4.5f);
    });

    // 一次性技能命中（火球落地 / 环绕小球撞人）：橙色小爆散，一次火雨会连发十几下，
    // 所以粒子数和震屏都要比大招小一个量级。
    events.subscribe(EventType::SkillImpact, [this](const Event& event) {
        const float radius = event.value > 4.0f ? event.value : 40.0f;
        spawnBurst(event.pos, 9, 150.0f, Rgba{255, 148, 66, 255});
        spawnRing(event.pos, radius * 0.6f, Rgba{255, 196, 120, 210});
        addShake(0.35f);
    });

    events.subscribe(EventType::Death, [this](const Event&) {
        addShake(6.0f);
        addHitStop(0.08f);
    });
}

void Fx::update(float dt) {
    for (Particle& p : particles_) {
        p.life -= dt;
        p.pos += p.vel * dt;
        p.vel *= 0.985f;
    }

    particles_.erase(
        std::remove_if(particles_.begin(), particles_.end(),
                       [](const Particle& p) { return p.life <= 0.0f; }),
        particles_.end());

    for (RingFx& ring : rings_) {
        ring.elapsed += dt;
    }
    rings_.erase(
        std::remove_if(rings_.begin(), rings_.end(),
                       [](const RingFx& r) { return r.elapsed >= r.duration; }),
        rings_.end());

    for (TrailFx& trail : trails_) {
        trail.life -= dt;
    }
    trails_.erase(
        std::remove_if(trails_.begin(), trails_.end(),
                       [](const TrailFx& t) { return t.life <= 0.0f; }),
        trails_.end());

    if (shake_ > 0.0f) {
        shakeTime_ += dt;
        shake_ = std::max(0.0f, shake_ - dt * 18.0f);
    } else {
        shakeTime_ = 0.0f;
    }

    if (hitStop_ > 0.0f) {
        hitStop_ = std::max(0.0f, hitStop_ - dt);
    }
    if (hitStopCd_ > 0.0f) {
        hitStopCd_ = std::max(0.0f, hitStopCd_ - dt);
    }
}

void Fx::draw(Renderer& renderer) {
    for (const TrailFx& trail : trails_) {
        Rgba color = trail.color;
        color.a = fade(color.a, trail.life / trail.maxLife);
        renderer.drawCircle(trail.pos, trail.size * 0.5f, color);
    }

    for (const Particle& p : particles_) {
        Rgba color = p.color;
        color.a = fade(color.a, p.life / p.maxLife);
        renderer.drawCircle(p.pos, p.size, color);
    }

    for (const RingFx& ring : rings_) {
        const float t = ring.duration > 0.0f ? (ring.elapsed / ring.duration) : 1.0f;
        const float radius = ring.maxRadius * t;
        Rgba color = ring.color;
        color.a = fade(color.a, 1.0f - t);
        renderer.drawCircleLines(ring.pos, radius, color);
    }
}

void Fx::clear() {
    particles_.clear();
    rings_.clear();
    trails_.clear();
    shake_ = 0.0f;
    hitStop_ = 0.0f;
}

void Fx::spawnBurst(Vec2 pos, int count, float speed, Rgba color) {
    if (count <= 0) {
        return;
    }
    for (int i = 0; i < count; ++i) {
        if (particles_.size() >= static_cast<std::size_t>(kMaxParticles)) {
            break;
        }
        // 用索引做确定性的角度与速度扰动，不额外消耗全局 RNG
        const float angle = (2.0f * kPi * static_cast<float>(i)) / static_cast<float>(count) +
                            static_cast<float>((i * 37) % 11) * 0.07f;
        const float speedScale = 0.55f + 0.45f * static_cast<float>((i * 53) % 100) / 100.0f;

        Particle p;
        p.pos = pos;
        p.vel = Vec2{std::cos(angle), std::sin(angle)} * (speed * speedScale);
        p.maxLife = 0.35f + 0.05f * static_cast<float>(i % 4);
        p.life = p.maxLife;
        p.size = 2.0f + static_cast<float>(i % 3);
        p.color = color;
        particles_.push_back(p);
    }
}

void Fx::spawnRing(Vec2 pos, float maxRadius, Rgba color) {
    if (rings_.size() >= static_cast<std::size_t>(kMaxRings)) {
        rings_.erase(rings_.begin());
    }
    RingFx ring;
    ring.pos = pos;
    ring.maxRadius = maxRadius;
    ring.duration = 0.32f;
    ring.color = color;
    rings_.push_back(ring);
}

void Fx::spawnTrail(Vec2 pos, float size, Rgba color) {
    if (trails_.size() >= static_cast<std::size_t>(kMaxTrails)) {
        trails_.erase(trails_.begin());
    }
    TrailFx trail;
    trail.pos = pos;
    trail.size = size;
    trail.maxLife = 0.3f;
    trail.life = trail.maxLife;
    trail.color = color;
    trails_.push_back(trail);
}

void Fx::spawnBurstDir(Vec2 pos, int count, float speed, Rgba color, Vec2 dir, float spreadRad,
                       int backCount) {
    Vec2 unit{1.0f, 0.0f};
    if (lengthOf(dir) > 0.001f) {
        unit = normalized(dir);
    }
    const float base = angleOf(unit);
    const auto push = [&](int index, int total, float angleBase, float spread, float speedMul,
                          float lifeBase, Rgba tint) {
        if (particles_.size() >= static_cast<std::size_t>(kMaxParticles)) {
            return;
        }
        // 扇形内按序号均分，再叠一点固定扰动 —— 不消耗全局 RNG，画面仍然可复现
        const float t = total > 1 ? static_cast<float>(index) / static_cast<float>(total - 1)
                                  : 0.5f;
        const float angle = angleBase + (t * 2.0f - 1.0f) * spread +
                            static_cast<float>((index * 37) % 11) * 0.012f;
        const float speedScale = 0.78f + 0.22f * static_cast<float>((index * 53) % 100) / 100.0f;
        Particle p;
        p.pos = pos;
        p.vel = Vec2{std::cos(angle), std::sin(angle)} * (speed * speedMul * speedScale);
        p.maxLife = lifeBase + 0.02f * static_cast<float>(index % 3);
        p.life = p.maxLife;
        p.size = 2.0f + static_cast<float>(index % 2);
        p.color = tint;
        particles_.push_back(p);
    };
    for (int i = 0; i < count; ++i) {
        push(i, count, base, spreadRad, 1.0f, 0.16f, color);
    }
    // 反向回溅：更慢、更暗、活得更久，读起来像被撞碎的碎屑往回飞
    const Rgba back{color.r, color.g, color.b, static_cast<std::uint8_t>(color.a * 0.55f)};
    for (int i = 0; i < backCount; ++i) {
        push(i, backCount, base + kPi, spreadRad * 0.9f, 0.42f, 0.26f, back);
    }
}

void Fx::addShakeDir(float amount, Vec2 dir) {
    // 先走普通 addShake（它会清掉方向标记），再把这个方向贴上 —— 顺序别反。
    addShake(amount);
    if (lengthOf(dir) > 0.001f) {
        shakeDir_ = normalized(dir);
        shakeDirected_ = true;
    }
}

void Fx::addShake(float amount) {
    shake_ = std::min(14.0f, shake_ + amount);
    // 爆炸 / 地形碎这类没有方向的冲击会把上一次撞击的方向覆盖掉，
    // 否则「先撞一下再炸一下」会变成一直沿旧轴抖。
    shakeDirected_ = false;
}

void Fx::addHitStop(float seconds) {
    hitStop_ = std::max(hitStop_, seconds);
}

bool Fx::hitStopActive() const { return hitStop_ > 0.0f; }
float Fx::consumeHitStop() {
    const float seconds = hitStop_;
    hitStop_ = 0.0f;
    return seconds;
}

float Fx::shakeOffsetX() const {
    if (shake_ <= 0.0f) {
        return 0.0f;
    }
    const float along = std::sin(shakeTime_ * 71.0f) * shake_;
    if (!shakeDirected_) {
        return along;
    }
    // 主抖沿撞击轴；垂直方向只抖三成，方向感才不会被横向抖动冲掉
    const float across = std::cos(shakeTime_ * 57.0f) * shake_ * 0.3f;
    return shakeDir_.x * along - shakeDir_.y * across;
}

float Fx::shakeOffsetY() const {
    if (shake_ <= 0.0f) {
        return 0.0f;
    }
    const float along = std::cos(shakeTime_ * 57.0f) * shake_;
    if (!shakeDirected_) {
        return along;
    }
    const float across = std::sin(shakeTime_ * 71.0f) * shake_ * 0.3f;
    return shakeDir_.y * along + shakeDir_.x * across;
}

} // namespace orbduel
