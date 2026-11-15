#include "Predictor.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "orbduel/core/Log.hpp"
#include "orbduel/core/Types.hpp"
#include "orbduel/match/Match.hpp"
#include "orbduel/physics/Arena.hpp"
#include "orbduel/physics/World.hpp"

namespace orbduel {

namespace {

// 模型名固定英文：它们像 MARKOV-1 那样的技术名，翻成中文反而对不上意思。
constexpr const char* kModelNames[PredictorBoard::kModelCount] = {
    "BASELINE",  // 对照组：永远押 1 号球
    "HP",        // 谁血比例最高
    "MOMENTUM",  // 最近 3 秒血掉得最少（势头在这边）
    "SURVIVAL",  // 血过半且离场地中心最近（缩圈站得好的）
    "ANTI-LEAD", // 排除领先者之后的第二名（血多会挨打的逆势假设）
};

float hpRatioOf(const Fighter& fighter) {
    return fighter.maxHp > 0.0f ? fighter.hp / fighter.maxHp : 0.0f;
}

// 还活着的里面血比例最高的；平手取序号小的。-1 = 没有活球了。
int hpLeader(const Match& match) {
    int best = -1;
    float bestRatio = -1.0f;
    float bestMaxHp = -1.0f;
    for (int i = 0; i < match.fighterCount(); ++i) {
        const Fighter& fighter = match.fighter(i);
        if (!fighter.alive) {
            continue;
        }
        const float ratio = hpRatioOf(fighter);
        // 比例相同时比血条厚度：开局大家都满血，不比的话永远押序号最小的那个，
        // 而 2 球里两个角色的血上限经常不同（100 vs 150），那就等于没在比。
        if (ratio > bestRatio || (ratio == bestRatio && fighter.maxHp > bestMaxHp)) {
            bestRatio = ratio;
            bestMaxHp = fighter.maxHp;
            best = i;
        }
    }
    return best;
}

} // namespace

void PredictorBoard::reset() {
    for (Model& model : models_) {
        model.picks.clear();
        model.buckets.clear();
    }
    for (int b = 0; b < kBuckets; ++b) {
        hpAtSet[b] = false;
        for (int i = 0; i < kMaxFighters; ++i) {
            hpAt[b][i] = 0.0f;
        }
    }
    for (int i = 0; i < kModelCount; ++i) {
        lines_[static_cast<std::size_t>(i)] = PredictorLine{};
        lines_[static_cast<std::size_t>(i)].name = kModelNames[i];
    }
    settled_ = false;
    settledSeconds_ = 0.0f;
}

int PredictorBoard::bucketOf(const Match& match) const {
    int bucket = static_cast<int>(match.elapsed());
    if (bucket < 0) {
        bucket = 0;
    }
    if (bucket >= kBuckets) {
        bucket = kBuckets - 1;
    }
    return bucket;
}

void PredictorBoard::noteHp(int bucket, const Match& match) {
    if (hpAtSet[bucket]) {
        return;
    }
    hpAtSet[bucket] = true;
    const int count = std::min(match.fighterCount(), kMaxFighters);
    for (int i = 0; i < count; ++i) {
        hpAt[bucket][i] = hpRatioOf(match.fighter(i));
    }
}

int PredictorBoard::pickFor(int model, const Match& match, World& world, const Arena& arena,
                            int bucket) const {
    switch (model) {
    case 0:
        // 对照组不看好坏，就是一个锚：押 1 号球。它死了也照押，命中率因此永远难看。
        return 0;

    case 1:
        return hpLeader(match);

    case 2: {
        // 开局前 3 秒没有历史可比，退回血量榜。
        if (bucket < static_cast<int>(kMomentumWindow)) {
            return hpLeader(match);
        }
        int ref = bucket - static_cast<int>(kMomentumWindow);
        while (ref > 0 && !hpAtSet[ref]) {
            ref -= 1;
        }
        if (!hpAtSet[ref]) {
            return hpLeader(match);
        }
        int best = -1;
        float bestDelta = -2.0f;
        for (int i = 0; i < match.fighterCount(); ++i) {
            const Fighter& fighter = match.fighter(i);
            if (!fighter.alive) {
                continue;
            }
            const float delta = hpAt[bucket][i] - hpAt[ref][i];
            if (delta > bestDelta) {
                bestDelta = delta;
                best = i;
            }
        }
        return best >= 0 ? best : hpLeader(match);
    }

    case 3: {
        const Rect bounds = arena.bounds();
        const Vec2 center{bounds.x + bounds.w * 0.5f, bounds.y + bounds.h * 0.5f};
        int best = -1;
        float bestDistSq = 3.4e38f;
        for (int i = 0; i < match.fighterCount(); ++i) {
            const Fighter& fighter = match.fighter(i);
            if (!fighter.alive || hpRatioOf(fighter) < 0.5f) {
                continue;
            }
            const Body* body = world.body(fighter.bodyId);
            if (body == nullptr) {
                continue;
            }
            const float dx = body->pos.x - center.x;
            const float dy = body->pos.y - center.y;
            const float distSq = dx * dx + dy * dy;
            if (distSq < bestDistSq) {
                bestDistSq = distSq;
                best = i;
            }
        }
        return best >= 0 ? best : hpLeader(match);
    }

    case 4: {
        const int leader = hpLeader(match);
        int best = -1;
        float bestRatio = -1.0f;
        float bestMaxHp = -1.0f;
        for (int i = 0; i < match.fighterCount(); ++i) {
            if (i == leader) {
                continue;
            }
            const Fighter& fighter = match.fighter(i);
            if (!fighter.alive) {
                continue;
            }
            const float ratio = hpRatioOf(fighter);
            if (ratio > bestRatio || (ratio == bestRatio && fighter.maxHp > bestMaxHp)) {
                bestRatio = ratio;
                bestMaxHp = fighter.maxHp;
                best = i;
            }
        }
        return best >= 0 ? best : leader;
    }

    default:
        break;
    }
    return -1;
}

void PredictorBoard::observe(const Event& event, const Match& match, World& world,
                             const Arena& arena) {
    if (event.type == EventType::RoundEnd) {
        return;
    }
    // 结算那一刻（Death 之后 phase 已经翻成 Finished）不再押注，否则会多记一堆
    // 「已经知道答案」的押注，把命中率抬上去。
    if (match.phase() != MatchPhase::Fighting) {
        return;
    }

    const int bucket = bucketOf(match);
    noteHp(bucket, match);

    for (int model = 0; model < kModelCount; ++model) {
        const int pick = pickFor(model, match, world, arena, bucket);
        if (pick < 0) {
            continue;
        }
        Model& slot = models_[model];
        slot.picks.push_back(static_cast<std::uint8_t>(pick));
        slot.buckets.push_back(static_cast<std::uint8_t>(bucket));
    }
}

void PredictorBoard::settle(const Match& match) {
    if (settled_) {
        return;
    }
    settled_ = true;
    settledSeconds_ = match.elapsed();

    const int winnerId = match.result().winnerId;
    int winnerIndex = -1;
    for (int i = 0; i < match.fighterCount(); ++i) {
        if (match.fighter(i).bodyId == winnerId) {
            winnerIndex = i;
            break;
        }
    }
    if (winnerIndex < 0) {
        // 平局：没有「猜中」这回事，成绩单留空。
        return;
    }

    const int midBucket = static_cast<int>(settledSeconds_ * 0.5f);
    for (int model = 0; model < kModelCount; ++model) {
        PredictorLine& line = lines_[static_cast<std::size_t>(model)];
        line.hits = 0;
        line.trials = 0;
        line.earlyHits = 0;
        line.earlyTrials = 0;
        const Model& slot = models_[model];
        for (std::size_t i = 0; i < slot.picks.size(); ++i) {
            const bool hit = static_cast<int>(slot.picks[i]) == winnerIndex;
            line.trials += 1;
            if (hit) {
                line.hits += 1;
            }
            if (static_cast<int>(slot.buckets[i]) < midBucket) {
                line.earlyTrials += 1;
                if (hit) {
                    line.earlyHits += 1;
                }
            }
        }
    }

    // 日志：--headless 也要能看见，不然回归时这个功能等于不存在。
    for (int model = 0; model < kModelCount; ++model) {
        const PredictorLine& line = lines_[static_cast<std::size_t>(model)];
        if (line.trials == 0) {
            log::info(std::string("predict ") + line.name + ": no bets");
            continue;
        }
        const int pct = line.hits * 100 / line.trials;
        int earlyPct = -1;
        if (line.earlyTrials > 0) {
            earlyPct = line.earlyHits * 100 / line.earlyTrials;
        }
        log::info(std::string("predict ") + line.name + ": " + std::to_string(line.hits) + "/" +
                  std::to_string(line.trials) + " (" + std::to_string(pct) + "%), early " +
                  (earlyPct < 0 ? std::string("n/a")
                                : std::to_string(earlyPct) + "%") +
                  ", winner=#" + std::to_string(winnerIndex) + ", " +
                  std::to_string(static_cast<int>(settledSeconds_)) + "s");
    }
}

int PredictorBoard::bestIndex() const {
    int best = -1;
    int bestHits = -1;
    // 从 1 开始：跳过 BASELINE 这个对照组（见头文件里的说明）。
    for (int i = 1; i < kModelCount; ++i) {
        const PredictorLine& line = lines_[static_cast<std::size_t>(i)];
        if (line.trials == 0) {
            continue;
        }
        if (line.hits > bestHits) {
            bestHits = line.hits;
            best = i;
        }
    }
    return best;
}

int PredictorBoard::totalTrials() const {
    int total = 0;
    for (const PredictorLine& line : lines_) {
        total = std::max(total, line.trials);
    }
    return total;
}

} // namespace orbduel
