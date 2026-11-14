#pragma once

// 菜单背景球（game 层）：两个纯物理球在 1280×720 的空场地里互撞、撞墙反弹，
// 没有 HP、没有伤害、没有技能，也不读 content —— 它只负责给菜单页当氛围背景。
//
// 不变量：
//   1. 自带 EventBus / Arena / World，绝不碰对局的物理世界。
//   2. 自带 Rng，seed 由调用方给；不消耗对局的 Rng，所以 `--seed` 的对局回归不受影响。
//   3. 固定步长 1/120（Clock），单帧最多补 4 步：拖窗口或切页面时不会一次补一大段。
//   4. draw() 只读：不改世界、不推进时钟；update() 只推进自己的世界。

#include <cstdint>

#include "orbduel/core/Event.hpp"
#include "orbduel/core/Rng.hpp"
#include "orbduel/core/Time.hpp"
#include "orbduel/core/Types.hpp"
#include "orbduel/physics/Arena.hpp"
#include "orbduel/physics/World.hpp"
#include "orbduel/render/Renderer.hpp"

namespace orbduel {

class BackgroundBalls {
public:
    // 背景场地固定为菜单的逻辑分辨率，坐标直接就是菜单坐标。
    static constexpr float kWidth = 1280.0f;
    static constexpr float kHeight = 720.0f;

    BackgroundBalls();

    // 随机生成一对新球：半径、位置、颜色、初速度都由 seed 决定。同一个 seed 给出同一对球。
    void reset(std::uint64_t seed);
    bool ready() const;

    // 推进背景物理。frameSeconds 是这一帧的真实耗时（秒）。
    void update(double frameSeconds);

    // 画在 (0,0)-(kWidth,kHeight) 里；调用方负责 beginFrame / endFrame。
    void draw(Renderer& renderer) const;

    std::uint64_t seed() const;

private:
    EventBus events_;
    Arena arena_;
    World world_;
    Clock clock_{1.0f / 120.0f, 4};
    Rng rng_;

    struct Ball {
        float radius = 20.0f;
        Rgba fill{};
        Rgba edge{};
    };
    Ball balls_[2];
    int ids_[2] = {-1, -1};
    std::uint64_t seed_ = 0;
    bool ready_ = false;
};

} // namespace orbduel
