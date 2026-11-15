#pragma once

// 结算页的「谁夺冠」预测器组（思路来自 legacy-mindreader，不共享代码）。
//
// 五个只会数数的模型同时盯着对局，**每个事件之后各押一次冠军**；对错要等到对局结束
// 才知道，所以每次押注都要连「第几秒押的」一起记下来，结束时才能算命中率。
//
// 为什么结算页给两栏：一局里事件最密集的时候就是临死前那几秒，全程命中率会被那一段
// 灌水（押血少的一方几乎必错、押血多的一方几乎必对）。前半程的命中率才是「读得准不准」。
//
// 不变量：
//   1. 只读 Match / World / Arena，不改任何对局状态（所以不影响物理可复现性）
//   2. 只在 MatchPhase::Fighting 下押注；RoundEnd 不押
//   3. 一次事件 = 一排押注，不合并、不抽样：同一步里来三个事件就是三次押注

#include <array>
#include <cstdint>
#include <vector>

#include "orbduel/core/Event.hpp"
#include "orbduel/match/Limits.hpp"

namespace orbduel {

class Match;
class World;
class Arena;

// 一个模型的成绩单。名字固定英文：它们像 MARKOV-1 那样的技术名，中文界面也照显示。
struct PredictorLine {
    const char* name = "";
    int hits = 0;        // 押中冠军的次数
    int trials = 0;      // 押注总次数
    int earlyHits = 0;   // 其中「前半程」押中的次数
    int earlyTrials = 0; // 「前半程」押注次数（时间 < 总时长的一半）
};

class PredictorBoard {
public:
    static constexpr int kModelCount = 5;
    // 按秒分桶：一局最多记这么久（秒）。超出的押注并进最后一桶。
    // 定 240 是因为 6 球混战偶尔会拖到三四分钟；桶号存在 uint8 里，别再往上加。
    static constexpr int kBuckets = 240;
    // 势头模型回看多少秒的血量变化。
    static constexpr float kMomentumWindow = 3.0f;

    // 开局（含按 R 重开、换图）都要调一次：清空所有押注与血量快照。
    void reset();

    // 每个事件之后调一次，让五个模型各押一次。
    void observe(const Event& event, const Match& match, World& world, const Arena& arena);

    // 对局结束后调一次：定冠军、算命中率。幂等（结算页每帧都会调）。
    void settle(const Match& match);

    const std::array<PredictorLine, kModelCount>& lines() const { return lines_; }
    // 押中次数最多的模型序号；一次都没押过（平局 / 空局）返回 -1。
    // BASELINE 不参加排名：它是对照组（永远押 1 号球），2 球时命中率非 0 即 100%，
    // 靠抛硬币也能霸榜，把它算进去就没人看得见真正读得准的模型。
    int bestIndex() const;
    int totalTrials() const;
    bool settled() const { return settled_; }

private:
    int bucketOf(const Match& match) const;
    // 某个模型此刻押几号球；-1 = 这一拍给不出答案（不下注）。
    int pickFor(int model, const Match& match, World& world, const Arena& arena,
                int bucket) const;
    // 进入某个秒桶时记一次血量快照（只有第一次进入才记）。
    void noteHp(int bucket, const Match& match);

    struct Model {
        std::vector<std::uint8_t> picks;   // 每次押注押的球序号
        std::vector<std::uint8_t> buckets; // 对应第几秒押的
    };

    Model models_[kModelCount];
    float hpAt[kBuckets][kMaxFighters] = {}; // 每桶首次见到时的血比例
    bool hpAtSet[kBuckets] = {};
    std::array<PredictorLine, kModelCount> lines_{};
    bool settled_ = false;
    float settledSeconds_ = 0.0f;
};

} // namespace orbduel
