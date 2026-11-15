// tools/probes/trail_probe.cpp —— 验证地面痕迹（ADR-031），源码进仓库、产物不进。
//
// 覆盖：被动按距离铺痕 / 生命期随时间成长 / 数量上限 / 对手减速 / 自己加速 /
//       冰冻累积与触发 / 冻住时撞击伤害翻倍而环境伤害不翻 / 主动技能在脚下铺大块
//
// 编译（不链 SDL，只编需要的那几个 .cpp）：
//   g++ -std=c++17 -Wall -Wextra -Iinclude tools/probes/trail_probe.cpp ^
//       src/match/Trail.cpp src/match/Match.cpp src/match/Meteor.cpp src/match/Skill.cpp ^
//       src/match/Zone.cpp src/match/Hazard.cpp src/match/StallGuard.cpp src/match/MatchRule.cpp ^
//       src/physics/Arena.cpp src/physics/World.cpp src/physics/Collision.cpp ^
//       src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp -o tools/probes/trail_probe.exe

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/core/Event.hpp"
#include "orbduel/core/Rng.hpp"
#include "orbduel/match/Match.hpp"
#include "orbduel/physics/Arena.hpp"
#include "orbduel/physics/World.hpp"

using namespace orbduel;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const std::string& what) {
    if (ok) {
        ++g_pass;
        std::printf("[ok   ] %s\n", what.c_str());
    } else {
        ++g_fail;
        std::printf("[FAIL ] %s\n", what.c_str());
    }
}

constexpr float kDt = 1.0f / 120.0f;

// 只推进 Match，不跑物理：痕迹的用例要自己控制位置，位置被物理改掉就没法断言了。
struct Harness {
    EventBus events;
    Arena arena;
    World world;
    Match match;
    Rng rng{7};

    Harness() : world(events, arena), match(events, world, arena) {}

    void updateOnly(float seconds) {
        const int steps = static_cast<int>(seconds / kDt + 0.5f);
        for (int i = 0; i < steps; ++i) {
            match.update(kDt);
            events.dispatch();
        }
    }

    Body* body(int index) { return world.body(match.fighter(index).bodyId); }
};

CharacterDef dummy() {
    CharacterDef def;
    def.id = "dummy";
    def.name.en = "Dummy";
    def.hitbox.radius = 20.0f;
    def.stats.mass = 1.0f;
    def.stats.restitution = 0.9f;
    def.stats.maxHp = 400.0f;
    def.stats.startSpeed = 0.0f;
    return def;
}

MapDef makeMap() {
    MapDef map;
    map.id = "probe";
    map.size = Vec2{1280.0f, 720.0f};
    map.theme.wallThickness = 6.0f;
    SpawnDef left;
    left.pos = Vec2{300.0f, 360.0f};
    left.dir = Vec2{1.0f, 0.0f};
    SpawnDef right;
    right.pos = Vec2{980.0f, 360.0f};
    right.dir = Vec2{-1.0f, 0.0f};
    map.spawns = {left, right};
    map.shrink.firstAt = 999.0f;
    map.shrink.interval = 999.0f;
    map.shrink.lullTrigger = 999.0f;
    map.physics.damageScale = 0.0f;  // 撞了也不掉血，测伤害只用 applyDamage
    return map;
}

TrailDef trailSpec() {
    TrailDef trail;
    trail.enabled = true;
    trail.radius = 50.0f;
    trail.life = 3.0f;
    trail.lifeMax = 6.0f;
    trail.growthSeconds = 10.0f;
    trail.spacing = 60.0f;
    trail.maxPatches = 4;
    trail.selfScale = 1.25f;
    trail.foeScale = 0.65f;
    trail.chillSeconds = 1.5f;
    trail.chillDecay = 0.5f;
    trail.frozenSeconds = 0.6f;
    trail.frozenScale = 0.05f;
    trail.frozenDamageScale = 2.0f;
    return trail;
}

SkillDef passiveTrail() {
    SkillDef skill;
    skill.id = "frost";
    skill.name.en = "Frost";
    skill.trigger.kind = TriggerKind::Passive;
    skill.trail = trailSpec();
    return skill;
}

// 带磨血 + 碎冰伤害的痕迹：单独一份，免得干扰其它用例的血量断言
SkillDef damageTrail() {
    SkillDef skill;
    skill.id = "damage-frost";
    skill.name.en = "Damage Frost";
    skill.trigger.kind = TriggerKind::Passive;
    TrailDef trail = trailSpec();
    trail.chillSeconds = 0.5f;
    trail.dps = 60.0f;
    trail.burstDamage = 100.0f;
    skill.trail = trail;
    return skill;
}

// 永久痕迹：life = 0，铺一块就一直在（主动技能，只在施放时铺）
SkillDef permanentTrail() {
    SkillDef skill = passiveTrail();
    skill.id = "perma-glacier";
    skill.trigger.kind = TriggerKind::Cooldown;
    skill.trigger.cooldown = 1.0f;
    skill.trail.spacing = 0.0f;
    skill.trail.radius = 150.0f;
    skill.trail.maxPatches = 30;
    skill.trail.life = 0.0f;
    skill.trail.lifeMax = 0.0f;
    return skill;
}

// 超速自爆（冰爆）
SkillDef burstPassive() {
    SkillDef skill;
    skill.id = "test-burst";
    skill.name.en = "Burst";
    skill.trigger.kind = TriggerKind::Passive;
    skill.burst.enabled = true;
    skill.burst.threshold = 400.0f;
    skill.burst.thresholdStep = 40.0f;
    skill.burst.thresholdMax = 800.0f;
    skill.burst.cooldown = 1.5f;
    skill.burst.resetSpeed = 200.0f;
    skill.burst.selfDamage = 0.0f;
    skill.burst.radius = 150.0f;
    skill.burst.damage = 40.0f;
    skill.burst.push = 200.0f;
    return skill;
}

SkillDef activeTrail() {
    SkillDef skill;
    skill.id = "glacier";
    skill.name.en = "Glacier";
    skill.trigger.kind = TriggerKind::Cooldown;
    skill.trigger.cooldown = 1.0f;
    TrailDef trail = trailSpec();
    trail.radius = 150.0f;
    trail.spacing = 0.0f;  // 只有施放时铺
    trail.maxPatches = 3;
    skill.trail = trail;
    return skill;
}

// 左角色带 given 技能，右角色什么都没有
void setup(Harness& h, const ContentPack& pack, CharacterDef& left, const CharacterDef& right) {
    const MapDef map = makeMap();
    h.match.setup({&left, &right}, map, pack, h.rng);
    h.match.start();
}

} // namespace

// 探针不链 ContentLoader，但 Match.cpp 用到 ContentPack::findSkill，这里补等价实现。
namespace orbduel {
const SkillDef* ContentPack::findSkill(const std::string& id) const {
    for (const SkillDef& skill : skills) {
        if (skill.id == id) {
            return &skill;
        }
    }
    return nullptr;
}
} // namespace orbduel

int main() {
    const CharacterDef plain = dummy();

    // ---- 1. 被动：按移动距离铺痕 ----
    {
        ContentPack pack;
        pack.skills.push_back(passiveTrail());
        CharacterDef left = dummy();
        left.skills = {"frost"};

        Harness h;
        setup(h, pack, left, plain);
        check(h.match.trails().patches().empty(), "开局场上没有痕迹");

        Body* me = h.body(0);
        me->pos = Vec2{300.0f, 360.0f};
        me->vel = Vec2{0.0f, 0.0f};
        for (int i = 0; i < 300; ++i) {  // 每步 0.5 px → 150 px
            me->pos.x += 0.5f;
            h.updateOnly(kDt);
        }
        const std::size_t count = h.match.trails().patches().size();
        check(count == 2, "走 150 px（spacing 60）铺出 2 块痕迹，实际 " +
                              std::to_string(count));

        if (!h.match.trails().patches().empty()) {
            const TrailPatch& patch = h.match.trails().patches()[0];
            check(patch.life > 3.0f && patch.life <= 6.0f,
                  "痕迹生命期按对局时间成长（3 → 6 s 之间），实际 " +
                      std::to_string(patch.life));
            check(patch.owner == 0, "痕迹归属铺它的那一边");
            check(std::fabs(patch.radius - 50.0f) < 0.01f, "痕迹半径取自技能数据");
        }
    }

    // ---- 2. 数量上限：走久了不会铺满全图 ----
    {
        ContentPack pack;
        pack.skills.push_back(passiveTrail());
        CharacterDef left = dummy();
        left.skills = {"frost"};

        Harness h;
        setup(h, pack, left, plain);
        Body* me = h.body(0);
        me->pos = Vec2{300.0f, 360.0f};
        for (int i = 0; i < 1200; ++i) {  // 600 px，理论上铺 10 块
            me->pos.x += 0.5f;
            h.updateOnly(kDt);
        }
        check(h.match.trails().patches().size() <= 4,
              "痕迹数量被 maxPatches 卡住，实际 " +
                  std::to_string(h.match.trails().patches().size()));
    }

    // ---- 3. 对手踩在痕迹上减速，自己踩上去加速 ----
    {
        ContentPack pack;
        pack.skills.push_back(passiveTrail());
        CharacterDef left = dummy();
        left.skills = {"frost"};

        Harness h;
        setup(h, pack, left, plain);
        Body* me = h.body(0);
        Body* foe = h.body(1);
        me->pos = Vec2{300.0f, 360.0f};
        me->vel = Vec2{0.0f, 0.0f};
        for (int i = 0; i < 150; ++i) {  // 75 px → 1 块
            me->pos.x += 0.5f;
            h.updateOnly(kDt);
        }
        const bool hasPatch = !h.match.trails().patches().empty();
        check(hasPatch, "减速用例需要至少一块痕迹");
        if (hasPatch) {
            const Vec2 spot = h.match.trails().patches()[0].pos;

            foe->pos = spot;
            foe->vel = Vec2{1000.0f, 0.0f};
            h.updateOnly(0.5f);
            const float foeSpeed = lengthOf(foe->vel);
            check(foeSpeed < 900.0f, "对手踩冰后速度降下来，实际 " +
                                         std::to_string(static_cast<int>(foeSpeed)));

            me->pos = spot;
            me->vel = Vec2{300.0f, 0.0f};
            h.updateOnly(0.5f);
            const float selfSpeed = lengthOf(me->vel);
            check(selfSpeed > 320.0f, "自己踩自己的冰后速度涨上去，实际 " +
                                          std::to_string(static_cast<int>(selfSpeed)));
        }
    }

    // ---- 4. 冰冻：在冰上待够时间会被冻住 ----
    {
        ContentPack pack;
        pack.skills.push_back(passiveTrail());
        CharacterDef left = dummy();
        left.skills = {"frost"};

        Harness h;
        setup(h, pack, left, plain);
        Body* me = h.body(0);
        Body* foe = h.body(1);
        me->pos = Vec2{300.0f, 360.0f};
        for (int i = 0; i < 150; ++i) {
            me->pos.x += 0.5f;
            h.updateOnly(kDt);
        }
        if (!h.match.trails().patches().empty()) {
            foe->pos = h.match.trails().patches()[0].pos;
            foe->vel = Vec2{600.0f, 0.0f};

            h.updateOnly(1.0f);
            check(h.match.fighter(1).frozenLeft <= 0.0f, "待 1.0 s 还没冻住（阈值 1.5 s）");
            check(h.match.fighter(1).chill > 0.7f, "冰冻累积在涨，实际 " +
                                                       std::to_string(h.match.fighter(1).chill));

            h.updateOnly(0.8f);
            check(h.match.fighter(1).frozenLeft > 0.0f, "累计 1.5 s 后进入冰冻");
            check(lengthOf(foe->vel) < 120.0f, "冻住时速度被压到很低，实际 " +
                                                    std::to_string(static_cast<int>(lengthOf(foe->vel))));
        }
    }

    // ---- 5. 冻住时：撞击伤害翻倍，环境伤害不翻 ----
    {
        ContentPack pack;
        pack.skills.push_back(passiveTrail());
        CharacterDef left = dummy();
        left.skills = {"frost"};

        Harness h;
        setup(h, pack, left, plain);
        Body* me = h.body(0);
        Body* foe = h.body(1);
        me->pos = Vec2{300.0f, 360.0f};
        for (int i = 0; i < 150; ++i) {
            me->pos.x += 0.5f;
            h.updateOnly(kDt);
        }
        if (!h.match.trails().patches().empty()) {
            foe->pos = h.match.trails().patches()[0].pos;
            foe->vel = Vec2{0.0f, 0.0f};
            h.updateOnly(1.7f);
            check(h.match.fighter(1).frozenLeft > 0.0f, "翻倍用例先冻住对手");

            const float hpBefore = h.match.fighter(1).hp;
            h.match.applyDamage(h.match.fighter(1).bodyId, 10.0f, true, DamageSource::Impact);
            const float impactLoss = hpBefore - h.match.fighter(1).hp;
            check(std::fabs(impactLoss - 20.0f) < 0.01f, "撞击伤害对冻住目标翻倍（10 → " +
                                                             std::to_string(impactLoss) + "）");

            const float hp2 = h.match.fighter(1).hp;
            h.match.applyDamage(h.match.fighter(1).bodyId, 10.0f, false,
                                DamageSource::Environment);
            const float envLoss = hp2 - h.match.fighter(1).hp;
            check(std::fabs(envLoss - 10.0f) < 0.01f,
                  "环境伤害不翻倍（10 → " + std::to_string(envLoss) + "）");
        }
    }

    // ---- 6. 主动技能：施放时在自己脚下铺一块大痕迹 ----
    {
        ContentPack pack;
        pack.skills.push_back(activeTrail());
        CharacterDef left = dummy();
        left.skills = {"glacier"};

        Harness h;
        setup(h, pack, left, plain);
        Body* me = h.body(0);
        me->pos = Vec2{420.0f, 360.0f};
        me->vel = Vec2{0.0f, 0.0f};

        h.updateOnly(1.2f);
        const auto& patches = h.match.trails().patches();
        check(patches.size() == 1, "放一次主动技能铺 1 块，实际 " + std::to_string(patches.size()));
        if (!patches.empty()) {
            check(std::fabs(patches[0].radius - 150.0f) < 0.01f,
                  "主动技能的痕迹半径用自己的数据（150）");
            check(std::fabs(patches[0].pos.x - 420.0f) < 0.01f,
                  "痕迹铺在施放时自己的位置上");
        }
    }

    // ---- 7. 冰面磨血 + 冻住瞬间的碎冰伤害 ----
    {
        ContentPack pack;
        pack.skills.push_back(damageTrail());
        CharacterDef left = dummy();
        left.skills = {"damage-frost"};

        Harness h;
        setup(h, pack, left, plain);
        Body* me = h.body(0);
        Body* foe = h.body(1);
        me->pos = Vec2{300.0f, 360.0f};
        for (int i = 0; i < 150; ++i) {
            me->pos.x += 0.5f;
            h.updateOnly(kDt);
        }
        check(!h.match.trails().patches().empty(), "磨血用例需要至少一块痕迹");
        if (!h.match.trails().patches().empty()) {
            foe->pos = h.match.trails().patches()[0].pos;
            foe->vel = Vec2{0.0f, 0.0f};
            const float hpBefore = h.match.fighter(1).hp;

            h.updateOnly(0.4f);  // 还没到冻结点（0.5 s）
            const float dotLoss = hpBefore - h.match.fighter(1).hp;
            check(dotLoss > 15.0f && dotLoss < 40.0f,
                  "站在冰痕上按 dps 掉血（0.4 s × 60），实际 " + std::to_string(dotLoss));

            const float hpBeforeBurst = h.match.fighter(1).hp;
            h.updateOnly(0.4f);  // 越过 0.5 s，触发冻住 + 碎冰
            const float burstLoss = hpBeforeBurst - h.match.fighter(1).hp;
            check(burstLoss > 90.0f,
                  "冻住那一帧额外结算 burstDamage，本段掉了 " + std::to_string(burstLoss));
            check(h.match.fighter(1).frozenLeft > 0.0f, "碎冰之后确实进了冰冻状态");
        }
    }

    // ---- 8. 减速有下限：不会被拖到停住 ----
    {
        // 这条用例只看减速地板，所以把冻结阈值抬高，别让冰冻把速度压到 0 干扰断言
        SkillDef floorSkill = passiveTrail();
        floorSkill.id = "frost-floor";
        floorSkill.trail.chillSeconds = 999.0f;

        ContentPack pack;
        pack.skills.push_back(floorSkill);
        CharacterDef left = dummy();
        left.skills = {"frost-floor"};

        Harness h;
        setup(h, pack, left, plain);
        Body* me = h.body(0);
        Body* foe = h.body(1);
        me->pos = Vec2{300.0f, 360.0f};
        for (int i = 0; i < 150; ++i) {
            me->pos.x += 0.5f;
            h.updateOnly(kDt);
        }
        if (!h.match.trails().patches().empty()) {
            foe->pos = h.match.trails().patches()[0].pos;
            foe->vel = Vec2{1000.0f, 0.0f};
            h.updateOnly(4.0f);
            const float speed = lengthOf(foe->vel);
            check(speed >= 250.0f, "踩了很久也不会低于 foeSpeedFloor(260)，实际 " +
                                       std::to_string(static_cast<int>(speed)));
        }
    }

    // ---- 9. 永久痕迹：life = 0 的块不会消失 ----
    {
        ContentPack pack;
        pack.skills.push_back(permanentTrail());
        CharacterDef left = dummy();
        left.skills = {"perma-glacier"};

        Harness h;
        setup(h, pack, left, plain);
        Body* me = h.body(0);
        me->pos = Vec2{420.0f, 360.0f};
        me->vel = Vec2{0.0f, 0.0f};

        h.updateOnly(1.2f);
        check(!h.match.trails().patches().empty(), "永久技能放一次就铺出痕迹");
        h.updateOnly(12.0f);
        bool oldest = false;
        bool marked = false;
        for (const TrailPatch& patch : h.match.trails().patches()) {
            if (patch.age > 11.0f) {
                oldest = true;
            }
            if (patch.permanent) {
                marked = true;
            }
        }
        check(oldest, "12 s 之后还有一块 12 s 前铺的（永久，不会到期消失）");
        check(marked, "痕迹被标记为 permanent");
    }

    // ---- 10. 冰爆：越线就炸、阈值随次数抬高、内置 CD 期间不炸、不扣自己的血 ----
    {
        ContentPack pack;
        pack.skills.push_back(burstPassive());
        CharacterDef left = dummy();
        left.skills = {"test-burst"};

        Harness h;
        setup(h, pack, left, plain);
        Body* me = h.body(0);
        Body* foe = h.body(1);
        me->pos = Vec2{640.0f, 360.0f};
        foe->pos = Vec2{700.0f, 360.0f};
        me->vel = Vec2{500.0f, 0.0f};

        const float hpMe = h.match.fighter(0).hp;
        const float hpFoe = h.match.fighter(1).hp;
        h.updateOnly(kDt * 2.0f);

        check(std::fabs(lengthOf(me->vel) - 200.0f) < 1.0f,
              "炸完速度回到 resetSpeed(200)，实际 " +
                  std::to_string(static_cast<int>(lengthOf(me->vel))));
        check(std::fabs((hpMe - h.match.fighter(0).hp)) < 0.01f,
              "不扣自己的血（selfDamage = 0）");
        check(std::fabs((hpFoe - h.match.fighter(1).hp) - 40.0f) < 0.01f,
              "半径内的对手吃 40 伤害，实际 " +
                  std::to_string(hpFoe - h.match.fighter(1).hp));

        // 阈值已经从 400 抬到 440，且内置 CD 还没走完：450 的速度不该再爆
        me->vel = Vec2{450.0f, 0.0f};
        h.updateOnly(kDt * 2.0f);
        check(std::fabs(lengthOf(me->vel) - 450.0f) < 1.0f,
              "内置 CD 期间不重复爆炸，实际 " +
                  std::to_string(static_cast<int>(lengthOf(me->vel))));

        // CD 走完之后，450 > 新阈值 440，应该再爆一次
        h.updateOnly(1.6f);
        check(std::fabs(lengthOf(me->vel) - 200.0f) < 1.0f,
              "CD 结束且速度超过抬升后的阈值(440)时会再爆，实际 " +
                  std::to_string(static_cast<int>(lengthOf(me->vel))));

        // 阈值上限：连爆到上限后再也不炸（这里只验证它没超过 thresholdMax）
        h.updateOnly(0.1f);
        check(h.match.fighter(0).burstNext <= 800.0f,
              "阈值不会超过 thresholdMax(800)，实际 " +
                  std::to_string(static_cast<int>(h.match.fighter(0).burstNext)));
    }

    // ---- 11. 低速脱困：速度太低持续一段时间会突然弹出去 ----
    {
        ContentPack pack;
        CharacterDef left = dummy();
        left.skills = {};

        Harness h;
        const MapDef map = makeMap();
        h.match.setup({&left, &plain}, map, pack, h.rng);
        h.match.start();

        Body* me = h.body(0);
        me->pos = Vec2{640.0f, 360.0f};
        me->vel = Vec2{20.0f, 0.0f};
        check(h.match.escapeReady(0), "开局脱困是可用状态（白点亮）");

        h.updateOnly(1.0f);
        check(h.match.escapeReady(0), "1 s 还没到 2 s 的阈值，仍然可用");
        check(lengthOf(me->vel) < 100.0f, "1 s 时还没弹出去");

        h.updateOnly(1.2f);
        check(lengthOf(me->vel) > 400.0f, "累计 2 s 后弹到 boost(500)，实际 " +
                                              std::to_string(static_cast<int>(lengthOf(me->vel))));
        check(!h.match.escapeReady(0), "刚用过进入冷却（白点变暗）");

        h.updateOnly(5.2f);
        check(h.match.escapeReady(0), "冷却 5 s 后恢复可用");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
