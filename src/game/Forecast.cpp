#include "Forecast.hpp"

#include <algorithm>
#include <array>
#include <vector>

#include "orbduel/core/Event.hpp"
#include "orbduel/core/Log.hpp"
#include "orbduel/core/Rng.hpp"
#include "orbduel/match/Limits.hpp"
#include "orbduel/match/Match.hpp"
#include "orbduel/physics/Arena.hpp"
#include "orbduel/physics/World.hpp"

namespace orbduel {

namespace {

// 和主循环同一个固定步长；模拟的时间线与正式对局逐字节一致。
constexpr float kStep = 1.0f / 120.0f;
// 保险丝：防僵局逻辑失效时把主线程卡死。
constexpr float kMaxSeconds = 600.0f;

// 旁路一局会把 info 打两遍（setup 里的出生点、死亡、结算都在里面），
// 不静音的话正式对局那半日志就被淹了。warn / error 照常放出来。
struct QuietScope {
    QuietScope() { log::setQuiet(true); }
    ~QuietScope() { log::setQuiet(false); }
    QuietScope(const QuietScope&) = delete;
    QuietScope& operator=(const QuietScope&) = delete;
};

} // namespace

ForecastResult Forecast::run(const std::vector<const CharacterDef*>& lineup, const MapDef& map,
                             const ContentPack& pack, std::uint64_t rngState,
                             const HazardSettings& hazardSettings,
                             const std::vector<float>& alphas) {
    ForecastResult result;

    Rng rng = Rng::fromState(rngState); // 副本：从正式对局那一刻的流接着跑，不推进原来那条

    EventBus events;
    Arena arena;
    World world(events, arena);
    Match match(events, world, arena);

    // 正式对局在 Game::run 里就订阅这三条。少一条伤害不结算，模拟出来的冠军立刻不对，
    // 所以这里必须和那边保持一致。
    events.subscribe(EventType::Hit, [&match](const Event& event) { match.onEvent(event); });
    events.subscribe(EventType::ObstacleCrushed,
                     [&match](const Event& event) { match.onEvent(event); });
    events.subscribe(EventType::WallBounce,
                     [&match](const Event& event) { match.onEvent(event); });

    match.hazards().setSettings(hazardSettings);
    // 终结方式也要一致：否则模拟出来的是缩圈局，和正式的毒物局冠军对不上。
    match.setPoisonEndgame(hazardSettings.poisonEndgame);

    std::vector<std::array<float, kMaxFighters>> hpTrace;
    hpTrace.reserve(256);
    int sampled = 0;

    {
        QuietScope quiet;
        match.setup(lineup, map, pack, rng);
        match.start();

        while (match.phase() != MatchPhase::Finished && match.elapsed() < kMaxSeconds) {
            match.update(kStep);
            world.step(kStep);

            // 和主循环同序：压碎事件要用障碍的真实位置当爆炸中心。
            const std::vector<Obstacle> crushed = arena.update(kStep);
            for (const Obstacle& obstacle : crushed) {
                // 运行时障碍（ADR-048 的石柱）被缩圈吞掉时只是消失，不触发压碎爆伤
                if (obstacle.dynamic) {
                    continue;
                }
                Event event;
                event.type = EventType::ObstacleCrushed;
                event.a = obstacle.id;
                event.pos = obstacle.pos;
                event.value = obstacle.shape == ObstacleShape::Circle
                                  ? obstacle.radius
                                  : std::max(obstacle.size.x, obstacle.size.y) * 0.5f;
                events.publish(event);
            }
            events.dispatch();

            // 每秒存一帧血比例：alpha 视线要回查「那时候谁领先」。
            while (sampled <= static_cast<int>(match.elapsed())) {
                std::array<float, kMaxFighters> row{};
                for (int i = 0; i < match.fighterCount() && i < kMaxFighters; ++i) {
                    const Fighter& fighter = match.fighter(i);
                    row[static_cast<std::size_t>(i)] =
                        fighter.maxHp > 0.0f ? fighter.hp / fighter.maxHp : 0.0f;
                }
                hpTrace.push_back(row);
                sampled += 1;
            }
        }
    }

    result.seconds = match.elapsed();
    result.valid = match.phase() == MatchPhase::Finished;
    if (!result.valid) {
        return result;
    }

    const int winnerId = match.result().winnerId;
    for (int i = 0; i < match.fighterCount(); ++i) {
        if (match.fighter(i).bodyId == winnerId) {
            result.truth = i;
            break;
        }
    }

    result.guesses.reserve(alphas.size());
    for (const float alpha : alphas) {
        if (hpTrace.empty()) {
            result.guesses.push_back(-1);
            continue;
        }
        int index = static_cast<int>(result.seconds * alpha);
        if (index < 0) {
            index = 0;
        }
        if (index >= static_cast<int>(hpTrace.size())) {
            index = static_cast<int>(hpTrace.size()) - 1;
        }
        const std::array<float, kMaxFighters>& row = hpTrace[static_cast<std::size_t>(index)];
        float bestRatio = 0.0f;
        int best = -1;
        for (int i = 0; i < kMaxFighters; ++i) {
            if (row[i] <= 0.0f) {
                continue;
            }
            if (row[i] > bestRatio) {
                bestRatio = row[i];
                best = i;
            }
        }
        result.guesses.push_back(best);
    }

    return result;
}

} // namespace orbduel
