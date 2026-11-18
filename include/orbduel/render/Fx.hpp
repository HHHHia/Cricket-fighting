#pragma once

// 表现层：粒子、圆环、拖尾、震屏、hit-stop。
// 只订阅事件，不读游戏状态，不改任何 Body（render 契约）。
//
// hit-stop 只是「标记」，由 game 读取后决定本帧是否跳过物理推进。

#include <vector>

#include "orbduel/core/Types.hpp"

namespace orbduel {

class EventBus;
class Renderer;

struct Particle {
    Vec2 pos{};
    Vec2 vel{};
    float life = 0.0f;
    float maxLife = 1.0f;
    float size = 2.0f;
    Rgba color{};
};

struct RingFx {
    Vec2 pos{};
    float elapsed = 0.0f;
    float duration = 0.35f;
    float maxRadius = 40.0f;
    Rgba color{};
};

struct TrailFx {
    Vec2 pos{};
    float life = 0.0f;
    float maxLife = 0.35f;
    float size = 6.0f;
    Rgba color{};
};

class Fx {
public:
    Fx();
    ~Fx() = default;

    void bind(EventBus& events);
    void update(float dt);
    void draw(Renderer& renderer);
    void clear();

    void spawnBurst(Vec2 pos, int count, float speed, Rgba color);
    // 扇形爆散（ADR-060）：沿 dir 张开 ±spreadRad 喷 count 颗快速火花，
    // backCount 颗沿反方向慢慢回溅 —— 「从哪边挨的打」一眼能看出来。
    // dir 是零向量时退化成各向同性（和 spawnBurst 一样）。
    void spawnBurstDir(Vec2 pos, int count, float speed, Rgba color, Vec2 dir, float spreadRad,
                       int backCount);
    void spawnRing(Vec2 pos, float maxRadius, Rgba color);
    void spawnTrail(Vec2 pos, float size, Rgba color);

    // 普通震屏：各方向等幅随机（爆炸、地形碎这类没有方向的冲击）。
    void addShake(float amount);
    // 方向化震屏（ADR-060）：主抖沿 dir，垂直方向只抖三成 —— 撞击的方向感靠它。
    void addShakeDir(float amount, Vec2 dir);
    // 顿帧：取历史最大值，不会叠加变长。连撞时由 Hit 订阅里的冷却挡掉重复调用。
    void addHitStop(float seconds);

    bool hitStopActive() const;

    // 每帧读一次，读后清零；返回这次要冻结的秒数（0 = 没有 hit-stop）。
    float consumeHitStop();

    float shakeOffsetX() const;
    float shakeOffsetY() const;

    static constexpr int kMaxParticles = 2048;
    static constexpr int kMaxRings = 64;
    static constexpr int kMaxTrails = 512;

private:
    std::vector<Particle> particles_;
    std::vector<RingFx> rings_;
    std::vector<TrailFx> trails_;

    float shake_ = 0.0f;
    float shakeTime_ = 0.0f;
    float hitStop_ = 0.0f;
    // 方向化震屏（ADR-060）：shakeDirected_ = false 时退回各向同性。
    Vec2 shakeDir_{};
    bool shakeDirected_ = false;
    // 顿帧冷却：连续撞击时别把整场比赛冻成 0.5 倍速。
    float hitStopCd_ = 0.0f;
};

} // namespace orbduel
