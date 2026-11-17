#include "orbduel/game/BackgroundBalls.hpp"

#include <cmath>
#include <vector>

namespace orbduel {

namespace {

// 压暗层：背景只是氛围，菜单文字和按钮必须比它亮
constexpr int kDimAlpha = 120;

// 背景里的球比正式对局小一号也糊一点：它们不该抢视线
constexpr float kGlowScale = 1.28f;

float screenAngleDeg(Vec2 vel) {
    return radToDeg(std::atan2(vel.y, vel.x));
}

} // namespace

BackgroundBalls::BackgroundBalls()
    : world_(events_, arena_), match_(events_, world_, arena_) {}

void BackgroundBalls::reset(std::uint64_t seed, const ContentPack& pack) {
    seed_ = seed;
    rng_.reseed(seed);

    // 演示用地图：和 duel-basic 同尺寸，但没障碍、没事件、不缩圈、撞击不掉血
    map_ = MapDef{};
    map_.id = "menu-demo";
    map_.size = Vec2{kWidth, kHeight};
    map_.theme.bgColor = Rgba{16, 17, 24, 255};
    map_.theme.wallColor = Rgba{72, 88, 140, 255};
    map_.theme.wallThickness = 4.0f;
    map_.obstacles.clear();
    map_.hazards.clear();
    map_.physics.damageScale = 0.0f;
    map_.physics.wallRestitution = 0.98f;
    map_.physics.maxSpeed = 1800.0f;
    map_.crush.enabled = false;
    // demo 模式下 Match 不推进 ZoneController，这里只是别让配置看起来像会缩圈
    map_.shrink.firstAt = 1.0e9f;
    map_.shrink.minInset = 0.0f;

    arena_.configure(Rect{0.0f, 0.0f, kWidth, kHeight}, 900.0f);
    arena_.clearObstacles();
    world_.clear();
    world_.setRng(rng_);
    world_.setWallParams(0.98f, 0.0f);
    clock_.reset();

    // 随机挑两个不同的角色。content 里角色不足两个就没法演，直接不画。
    std::vector<const CharacterDef*> defs;
    const auto& chars = pack.characters;
    if (chars.size() >= 2) {
        const int first = rng_.rangeInt(0, static_cast<int>(chars.size()));
        int second = first;
        for (int attempt = 0; attempt < 8 && second == first; ++attempt) {
            second = rng_.rangeInt(0, static_cast<int>(chars.size()));
        }
        if (second != first) {
            defs.push_back(&chars[static_cast<std::size_t>(first)]);
            defs.push_back(&chars[static_cast<std::size_t>(second)]);
        }
    }
    if (defs.size() < 2) {
        ready_ = false;
        return;
    }

    match_.setDemoMode(true);
    match_.setup(defs, map_, pack, rng_);
    match_.start();
    ready_ = true;
}

bool BackgroundBalls::ready() const { return ready_; }

void BackgroundBalls::update(double frameSeconds) {
    if (!ready_) {
        return;
    }
    clock_.tick(frameSeconds);
    const int steps = clock_.consumeSteps();
    const float stepDt = clock_.fixedDt();
    for (int i = 0; i < steps; ++i) {
        // 顺序和对局一致（Game::run）：先结算技能，再推物理，最后派发事件
        match_.update(stepDt);
        world_.step(stepDt);
        events_.dispatch();
    }
}

void BackgroundBalls::draw(Renderer& renderer, AssetCache& assets,
                           const std::string& contentRoot) const {
    if (!ready_) {
        return;
    }

    // 1) 地面：场地框 + 痕迹 / 区域 / 地雷，都画在球下面
    renderer.drawRectLines(Rect{0.0f, 0.0f, kWidth, kHeight}, 4.0f,
                           Rgba{72, 88, 140, 120});
    for (const TrailPatch& patch : match_.trails().patches()) {
        // 和对局里一样按「淡入 + 剩余寿命」调透明度：不然一串不透明的圆叠在菜单后面很抢眼
        float fade = std::min(clampf(patch.age / 0.6f, 0.0f, 1.0f), 1.0f);
        if (patch.life > 0.0f) {
            fade = std::min(fade, clampf(patch.left / patch.life, 0.0f, 1.0f));
        }
        const int fillAlpha = static_cast<int>(30.0f * fade);
        const int edgeAlpha = static_cast<int>(64.0f * fade);
        if (fillAlpha <= 0) {
            continue;
        }
        renderer.drawCircle(patch.pos, patch.radius,
                            Rgba{120, 190, 220, static_cast<unsigned char>(fillAlpha)});
        renderer.drawCircleLines(patch.pos, patch.radius,
                                 Rgba{170, 220, 255, static_cast<unsigned char>(edgeAlpha)});
    }
    for (const FieldZone& zone : match_.fields()) {
        renderer.drawCircle(zone.pos, zone.radius, Rgba{150, 190, 255, 22});
        renderer.drawCircleLines(zone.pos, zone.radius, Rgba{150, 200, 255, 70});
    }
    for (const Mine& mine : match_.mines()) {
        renderer.drawCircle(mine.pos, 12.0f, Rgba{255, 120, 90, 90});
        renderer.drawCircle(mine.pos, 6.0f, Rgba{255, 190, 150, 220});
    }

    // 2) 球：贴图 + 一层假光晕，角度按速度方向（背景没有「尖头朝向」的调参需求）
    for (int i = 0; i < match_.fighterCount(); ++i) {
        const Fighter& fighter = match_.fighter(i);
        if (fighter.def == nullptr || !fighter.alive) {
            continue;
        }
        const Body* body = world_.body(fighter.bodyId);
        if (body == nullptr) {
            continue;
        }
        const SkinDef& skin = fighter.def->skin;
        const std::string path = contentRoot + "/" + fighter.def->sourceDir + "/" + skin.texture;
        SDL_Texture* texture = assets.get(path);
        if (texture == nullptr) {
            renderer.drawCircle(body->pos, body->radius, skin.tint);
            continue;
        }
        int texWidth = 1;
        SDL_QueryTexture(texture, nullptr, nullptr, &texWidth, nullptr);
        const float scale = (body->radius * 2.0f * skin.scale) /
                            static_cast<float>(std::max(1, texWidth));
        const float angle = screenAngleDeg(body->vel);
        renderer.drawSprite(texture, body->pos, angle, scale * kGlowScale,
                            Rgba{skin.tint.r, skin.tint.g, skin.tint.b, 60});
        renderer.drawSprite(texture, body->pos, angle, scale, skin.tint);
    }

    // 3) 技能留下的飞行物：光束 / 回旋镖 / 齐射板
    for (int i = 0; i < match_.fighterCount(); ++i) {
        BeamTrailView beam;
        if (match_.beamView(i, beam) && beam.pointCount >= 2) {
            for (int p = 0; p + 1 < beam.pointCount; ++p) {
                renderer.drawLine(beam.points[p], beam.points[p + 1],
                                  std::max(2.0f, beam.width * 0.5f),
                                  Rgba{210, 240, 255, 160});
            }
        }
        Vec2 boomPos{};
        float boomRadius = 0.0f;
        if (match_.boomerangView(i, boomPos, boomRadius)) {
            renderer.drawCircle(boomPos, boomRadius, Rgba{255, 220, 140, 180});
        }
    }
    for (const PlateShot& plate : match_.plateShots()) {
        renderer.drawCircle(plate.pos, std::max(4.0f, plate.radius), Rgba{226, 232, 244, 210});
    }

    // 4) 压暗：菜单面板压在上面，背景只当氛围
    renderer.drawRect(Rect{0.0f, 0.0f, kWidth, kHeight}, Rgba{10, 11, 16, kDimAlpha});
}

std::uint64_t BackgroundBalls::seed() const { return seed_; }

} // namespace orbduel
