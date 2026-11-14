#include "orbduel/game/BackgroundBalls.hpp"

#include <cmath>

namespace orbduel {

namespace {

// 半透明压暗：球只是氛围，不能盖过菜单文字和按钮
constexpr int kFillAlpha = 48;   // 约 19%
constexpr int kEdgeAlpha = 96;   // 约 38%

constexpr float kMinRadius = 16.0f;
constexpr float kMaxRadius = 44.0f;
constexpr float kMinSpeed = 120.0f;
constexpr float kMaxSpeed = 260.0f;

unsigned char toByte(float channel) {
    return static_cast<unsigned char>(clampf(channel, 0.0f, 1.0f) * 255.0f + 0.5f);
}

Rgba hueColor(float hue01, int alpha) {
    const float hue = hue01 - std::floor(hue01);
    const float sector = hue * 6.0f;
    const int index = static_cast<int>(sector) % 6;
    const float f = sector - std::floor(sector);

    constexpr float kValue = 0.98f;
    constexpr float kSaturation = 0.55f;
    const float p = kValue * (1.0f - kSaturation);
    const float q = kValue * (1.0f - kSaturation * f);
    const float t = kValue * (1.0f - kSaturation * (1.0f - f));

    float r = kValue;
    float g = kValue;
    float b = kValue;
    switch (index) {
    case 0:
        r = kValue; g = t; b = p;
        break;
    case 1:
        r = q; g = kValue; b = p;
        break;
    case 2:
        r = p; g = kValue; b = t;
        break;
    case 3:
        r = p; g = q; b = kValue;
        break;
    case 4:
        r = t; g = p; b = kValue;
        break;
    default:
        r = kValue; g = p; b = q;
        break;
    }

    return Rgba{toByte(r), toByte(g), toByte(b), static_cast<unsigned char>(alpha)};
}

} // namespace

BackgroundBalls::BackgroundBalls() : world_(events_, arena_) {}

void BackgroundBalls::reset(std::uint64_t seed) {
    seed_ = seed;
    rng_.reseed(seed);

    arena_.configure(Rect{0.0f, 0.0f, kWidth, kHeight}, 900.0f);
    arena_.clearObstacles();
    world_.clear();
    world_.setRng(rng_);
    // 完全弹性、撞墙不抖：背景不需要随机抖动，也免得每一步都吃随机数
    world_.setWallParams(1.0f, 0.0f);
    clock_.reset();

    Body first;
    first.radius = rng_.range(kMinRadius, kMaxRadius);
    first.mass = first.radius * first.radius;   // 质量按面积，小球撞上大球会被弹开
    first.restitution = 1.0f;
    first.pos = Vec2{rng_.range(first.radius, kWidth - first.radius),
                     rng_.range(first.radius, kHeight - first.radius)};
    first.vel = fromAngle(rng_.range(0.0f, 2.0f * kPi)) * rng_.range(kMinSpeed, kMaxSpeed);
    const float firstHue = rng_.nextFloat();

    Body second;
    second.radius = rng_.range(kMinRadius, kMaxRadius);
    second.mass = second.radius * second.radius;
    second.restitution = 1.0f;

    // 两球不能一出生就叠在一起：留出一个身位以上的空隙
    const float minGap = first.radius + second.radius + 60.0f;
    bool placed = false;
    for (int attempt = 0; attempt < 32; ++attempt) {
        second.pos = Vec2{rng_.range(second.radius, kWidth - second.radius),
                          rng_.range(second.radius, kHeight - second.radius)};
        if (lengthOf(second.pos - first.pos) >= minGap) {
            placed = true;
            break;
        }
    }
    if (!placed) {
        // 场地 1280×720 装两个球绰绰有余，正常走不到这里：退化成对角放
        second.pos = Vec2{kWidth - first.pos.x, kHeight - first.pos.y};
    }

    // 初速度大致朝第一球（±50°），保证开场几秒内一定有一次对撞，
    // 不会出现「同向同速永不碰撞」那种死寂（AGENTS §6 的坑）
    const Vec2 toward = normalized(first.pos - second.pos);
    second.vel = fromAngle(angleOf(toward) + rng_.range(-0.87f, 0.87f)) *
                 rng_.range(kMinSpeed, kMaxSpeed);

    ids_[0] = world_.addBody(first);
    ids_[1] = world_.addBody(second);

    balls_[0].radius = first.radius;
    balls_[0].fill = hueColor(firstHue, kFillAlpha);
    balls_[0].edge = hueColor(firstHue, kEdgeAlpha);

    const float secondHue = rng_.nextFloat();
    balls_[1].radius = second.radius;
    balls_[1].fill = hueColor(secondHue, kFillAlpha);
    balls_[1].edge = hueColor(secondHue, kEdgeAlpha);

    ready_ = true;
}

bool BackgroundBalls::ready() const { return ready_; }

void BackgroundBalls::update(double frameSeconds) {
    if (!ready_) {
        return;
    }
    clock_.tick(frameSeconds);
    const int steps = clock_.consumeSteps();
    for (int i = 0; i < steps; ++i) {
        world_.step(clock_.fixedDt());
        // 背景不关心事件；dispatch 一次只为把队列清空，别让它一路涨到上限
        events_.dispatch();
    }
}

void BackgroundBalls::draw(Renderer& renderer) const {
    if (!ready_) {
        return;
    }
    for (int i = 0; i < 2; ++i) {
        const Body* body = world_.body(ids_[i]);
        if (body == nullptr) {
            continue;
        }
        renderer.drawCircle(body->pos, body->radius, balls_[i].fill);
        renderer.drawCircleLines(body->pos, body->radius, balls_[i].edge);
    }
}

std::uint64_t BackgroundBalls::seed() const { return seed_; }

} // namespace orbduel
