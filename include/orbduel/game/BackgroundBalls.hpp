#pragma once

// 菜单背景演示（ADR-057）：两个**随机角色**在 1280×720 的空场地里真打——技能照放、
// 物理照跑，但开了 Match 的 demo 模式：不吃伤害、不缩圈、不结算，所以永远打不死。
//
// 不变量：
//   1. 自带 EventBus / Arena / World / Match / Rng，绝不碰对局的物理世界与随机流；
//      seed 由调用方给，`--seed` 的对局回归不受影响。
//   2. 固定步长 1/120（Clock），单帧最多补 4 步（拖窗口时不会一次补一大段）。
//   3. draw() 只读：不改世界、不推进时钟；update() 只推进自己的那份 Match。
//   4. 画在 (0,0)-(kWidth,kHeight)，最后自己压一层半透明，别盖过菜单文字。

#include <cstdint>
#include <string>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/core/Event.hpp"
#include "orbduel/core/Rng.hpp"
#include "orbduel/core/Time.hpp"
#include "orbduel/match/Match.hpp"
#include "orbduel/physics/Arena.hpp"
#include "orbduel/physics/World.hpp"
#include "orbduel/render/AssetCache.hpp"
#include "orbduel/render/Renderer.hpp"

namespace orbduel {

class BackgroundBalls {
public:
    // 背景场地固定为菜单的逻辑分辨率，坐标直接就是菜单坐标。
    static constexpr float kWidth = 1280.0f;
    static constexpr float kHeight = 720.0f;

    BackgroundBalls();

    // 随机挑两个角色（不重复）开一局演示。同一个 seed 给出同一对角色与同一套开局。
    void reset(std::uint64_t seed, const ContentPack& pack);
    bool ready() const;

    // 推进背景。frameSeconds 是这一帧的真实耗时（秒）。
    void update(double frameSeconds);

    // 画在 (0,0)-(kWidth,kHeight) 里；调用方负责 beginFrame / endFrame。
    // assets / contentRoot 用来按角色目录找 skin.png。
    void draw(Renderer& renderer, AssetCache& assets, const std::string& contentRoot) const;

    std::uint64_t seed() const;

private:
    EventBus events_;
    Arena arena_;
    World world_;
    Match match_;
    Clock clock_{1.0f / 120.0f, 4};
    Rng rng_;
    MapDef map_{};
    std::uint64_t seed_ = 0;
    bool ready_ = false;
};

} // namespace orbduel
