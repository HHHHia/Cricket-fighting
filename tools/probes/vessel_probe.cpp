// tools/probes/vessel_probe.cpp —— 验证血管 + 血包（ADR-042），源码进仓库、产物不进。
//
// 覆盖：范围门控（范围外不发）/ 命中后硬连在一起 / 连接期间两球互不碰撞（不发 Hit）/
//       2.5 秒吸完 24 伤 + 回 12 / 吸完在被吸者脚下掉一个 50% 血包 /
//       生成者自己 2 秒内捡不了、过了能捡 / 队友能立刻捡 / 打空返一半冷却 / 场上最多 4 个
//
// 编译（不链 SDL，只编需要的那几个 .cpp）：
//   g++ -std=c++17 -Wall -Wextra -Iinclude tools/probes/vessel_probe.cpp ^
//       src/match/Match.cpp src/match/Skill.cpp src/match/Meteor.cpp src/match/Trail.cpp ^
//       src/match/Zone.cpp src/match/Hazard.cpp src/match/StallGuard.cpp src/match/MatchRule.cpp ^
//       src/physics/Arena.cpp src/physics/World.cpp src/physics/Collision.cpp ^
//       src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp -o tools/probes/vessel_probe.exe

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

CharacterDef makeCharacter(const std::string& id, float radius, float hp,
                           std::vector<std::string> skills) {
    CharacterDef def;
    def.id = id;
    def.name.en = id;
    def.hitbox.radius = radius;
    def.stats.mass = 1.0f;
    def.stats.restitution = 0.9f;
    def.stats.maxHp = hp;
    def.stats.startSpeed = 0.0f;
    def.skills = std::move(skills);
    return def;
}

MapDef makeMap() {
    MapDef map;
    map.id = "probe";
    map.size = Vec2{1280.0f, 720.0f};
    map.theme.wallThickness = 6.0f;
    map.shrink.firstAt = 999.0f;
    map.shrink.interval = 999.0f;
    map.shrink.lullTrigger = 999.0f;
    map.physics.damageScale = 0.0f;    // 撞了不掉血：所有伤害都只能来自血管
    map.physics.escapeSeconds = 0.0f;  // 关掉低速脱困，免得干扰位置断言
    return map;
}

SkillDef vesselSkill(float cooldown = 6.5f) {
    SkillDef skill;
    skill.id = "probe-vessel";
    skill.name.en = "Probe Vessel";
    skill.trigger.kind = TriggerKind::Cooldown;
    skill.trigger.cooldown = cooldown;
    skill.vessel.enabled = true;
    skill.vessel.castRange = 300.0f;
    skill.vessel.speed = 1300.0f;
    skill.vessel.radius = 16.0f;
    skill.vessel.duration = 2.5f;
    skill.vessel.damage = 24.0f;
    skill.vessel.selfHeal = 12.0f;
    return skill;
}

// 血包被动（对应内容里的 blood-debt）：ratio / 上限 / 寿命 / 自锁
SkillDef packSkill(float ratio = 0.5f, int maxAlive = 4, float life = 30.0f,
                   float selfLock = 2.0f) {
    SkillDef skill;
    skill.id = "probe-pack";
    skill.name.en = "Probe Pack";
    skill.trigger.kind = TriggerKind::Passive;
    skill.pack.enabled = true;
    skill.pack.ratio = ratio;
    skill.pack.maxAlive = maxAlive;
    skill.pack.life = life;
    skill.pack.selfLock = selfLock;
    return skill;
}

// 只推进 Match / 物理 / 事件；用例自己摆位置，断言才不会被出生点随机化掉。
struct Harness {
    EventBus events;
    Arena arena;
    World world;
    Match match;
    Rng rng{2026};
    MapDef map = makeMap();
    int hits = 0;  // 球-球 Hit 事件计数（连接期间应当不涨）

    Harness() : world(events, arena), match(events, world, arena) {
        events.subscribe(EventType::Hit, [this](const Event&) { hits += 1; });
    }

    void setup(ContentPack& pack, std::vector<CharacterDef*> chars,
               std::vector<int> teams = {}) {
        std::vector<const CharacterDef*> defs;
        for (CharacterDef* c : chars) {
            defs.push_back(c);
        }
        match.setup(defs, map, pack, rng, teams);
        match.start();
        for (int i = 0; i < match.fighterCount(); ++i) {
            Body* b = body(i);
            if (b == nullptr) {
                continue;
            }
            b->pos = Vec2{300.0f + 200.0f * static_cast<float>(i), 360.0f};
            b->vel = Vec2{0.0f, 0.0f};
        }
    }

    void step(int steps) {
        for (int i = 0; i < steps; ++i) {
            match.update(kDt);
            world.step(kDt);
            events.dispatch();
        }
    }
    void seconds(float s) { step(static_cast<int>(s / kDt + 0.5f)); }

    Body* body(int index) { return world.body(match.fighter(index).bodyId); }
    const Fighter& fighter(int index) { return match.fighter(index); }
    float distance() {
        Body* a = body(0);
        Body* b = body(1);
        return (a == nullptr || b == nullptr) ? 0.0f : lengthOf(b->pos - a->pos);
    }
    void place(int index, Vec2 pos, Vec2 vel = Vec2{0.0f, 0.0f}) {
        Body* b = body(index);
        if (b != nullptr) {
            b->pos = pos;
            b->vel = vel;
        }
    }
};

struct Fixture {
    ContentPack pack;
    CharacterDef leeches;
    CharacterDef prey;
    SkillDef vessel;
    SkillDef packs;
    Harness harness;

    explicit Fixture(float cooldown = 6.5f, int maxAlive = 4, float selfLock = 2.0f)
        : leeches(makeCharacter("probe-leeches", 24.0f, 180.0f, {"probe-vessel", "probe-pack"})),
          prey(makeCharacter("probe-prey", 26.0f, 300.0f, {})),
          vessel(vesselSkill(cooldown)),
          packs(packSkill(0.5f, maxAlive, 30.0f, selfLock)) {
        pack.skills.push_back(vessel);
        pack.skills.push_back(packs);
        harness.setup(pack, {&leeches, &prey});
        harness.match.skills(0).resetCooldowns();
    }
};

void testRangeGate() {
    Fixture f;
    f.harness.place(0, Vec2{100.0f, 360.0f});
    f.harness.place(1, Vec2{900.0f, 360.0f});  // 800 px > castRange
    f.harness.step(1);
    check(!f.harness.fighter(0).vesselFlying, "射程外不发血管（冷却保持 0，等对手靠近）");

    f.harness.place(1, Vec2{300.0f, 360.0f});  // 200 px
    f.harness.step(1);
    check(f.harness.fighter(0).vesselFlying, "进入射程后立刻发射");
}

void testLinkAndRigidJoint() {
    Fixture f;
    f.harness.place(0, Vec2{400.0f, 360.0f});
    f.harness.place(1, Vec2{600.0f, 360.0f});  // 200 px，血管 1300 px/s ≈ 0.15 s
    f.harness.seconds(0.3f);
    const Fighter& me = f.harness.fighter(0);
    check(me.vesselLinked && me.vesselTarget == 1, "血管命中后咬住对手");

    const int hitsAtLink = f.harness.hits;
    f.harness.seconds(0.5f);
    const float dist = f.harness.distance();
    const float contact = f.harness.body(0)->radius + f.harness.body(1)->radius;
    check(std::fabs(dist - contact) < 6.0f, "刚性约束把两球收拢到贴住（误差 < 6 px）");
    check(f.harness.hits == hitsAtLink, "连接期间两球互相透明：一次 Hit 都不发（不吃撞击伤害）");

    f.harness.seconds(1.0f);
    check(std::fabs(f.harness.distance() - contact) < 6.0f, "连住期间一直保持贴住（不会被弹开）");
}

void testDrainAndHeal() {
    Fixture f;
    f.harness.place(0, Vec2{400.0f, 360.0f});
    f.harness.place(1, Vec2{600.0f, 360.0f});
    // 先把自己打掉 60 血，这样回血看得见（满血时会被上限吃掉）
    f.harness.match.applyDamage(f.harness.fighter(0).bodyId, 60.0f, false,
                                DamageSource::Environment);
    const float selfBefore = f.harness.fighter(0).hp;
    const float preyBefore = f.harness.fighter(1).hp;

    f.harness.seconds(3.0f);  // 0.15 s 飞行 + 2.5 s 连住 + 余量
    const float dealt = preyBefore - f.harness.fighter(1).hp;
    const float healed = f.harness.fighter(0).hp - selfBefore;
    check(std::fabs(dealt - 24.0f) < 1.5f, "2.5 秒吸完 24 伤");
    check(std::fabs(healed - 12.0f) < 1.5f, "同一根血管回 12 血");
    check(!f.harness.fighter(0).vesselLinked, "吸完自动断开");
}

void testPackDropsAndSelfLock() {
    Fixture f;
    f.harness.place(0, Vec2{400.0f, 360.0f});
    f.harness.place(1, Vec2{600.0f, 360.0f});

    f.harness.seconds(2.9f);  // 吸完那一刻
    const std::vector<BloodPack>& packs = f.harness.match.packs();
    check(packs.size() == 1, "吸完在场上留一个血包");
    if (packs.size() == 1) {
        check(std::fabs(packs[0].heal - 12.0f) < 2.0f, "血包点数 = 吸血量的一半（约 12）");
        // 吸的过程已经把对手拽到身边了，所以按「吸完这一刻对手在哪」比
        const float gap = lengthOf(packs[0].pos - f.harness.body(1)->pos);
        check(gap < 40.0f, "血包落在被吸者脚下");
        check(packs[0].ownerLock > 0.0f, "生成者一开始捡不了（自锁 2 秒）");
    }

    // 把自己按在血包上：锁定期内捡不走，过了就能捡
    const Vec2 where = packs.empty() ? Vec2{500.0f, 360.0f} : packs[0].pos;
    f.harness.place(0, where);
    f.harness.seconds(1.2f);
    check(f.harness.match.packs().size() == 1, "自锁 2 秒内捡不起来");
    f.harness.seconds(1.2f);
    check(f.harness.match.packs().empty(), "自锁结束后能捡起来");
}

void testTeammateCanPickImmediately() {
    ContentPack pack;
    CharacterDef leeches = makeCharacter("probe-leeches", 24.0f, 180.0f, {"probe-vessel", "probe-pack"});
    CharacterDef ally = makeCharacter("probe-ally", 24.0f, 180.0f, {});
    CharacterDef prey = makeCharacter("probe-prey", 26.0f, 300.0f, {});
    SkillDef vessel = vesselSkill();
    SkillDef packSkillDef = packSkill();
    pack.skills.push_back(vessel);
    pack.skills.push_back(packSkillDef);

    Harness h;
    h.setup(pack, {&leeches, &ally, &prey}, {0, 0, 1});  // 0 / 1 是队友
    h.match.skills(0).resetCooldowns();
    h.place(0, Vec2{400.0f, 360.0f});
    h.place(1, Vec2{300.0f, 200.0f});  // 队友躲远一点，先别把包站了
    h.place(2, Vec2{600.0f, 360.0f});

    h.seconds(2.9f);
    if (h.match.packs().empty()) {
        check(false, "前置：应当已经掉了一个血包");
        return;
    }
    const Vec2 where = h.match.packs()[0].pos;
    h.place(1, where);  // 队友踩上去
    h.seconds(0.2f);
    check(h.match.packs().empty(), "队友不受自锁限制，立刻能捡");
}

void testMissRefundsHalfCooldown() {
    Fixture f;
    f.harness.place(0, Vec2{400.0f, 360.0f});
    // 对手横向飞 900 px/s：0.15 s 飞行里横移 135 px，足以脱靶
    f.harness.place(1, Vec2{640.0f, 360.0f}, Vec2{0.0f, 900.0f});
    f.harness.step(1);
    if (!f.harness.fighter(0).vesselFlying) {
        check(false, "前置：这一帧应当已经发射");
        return;
    }
    f.harness.seconds(0.35f);  // 飞完 300 px 只要 0.23 s
    const bool missed = !f.harness.fighter(0).vesselLinked;
    check(missed, "高速横向移动的对手能被打空");
    if (missed) {
        const SkillState& state = f.harness.match.skills(0).states().at(0);
        check(state.cooldownLeft < 4.0f && state.cooldownLeft > 2.0f,
              "打空只付一半冷却（约 3.2 / 6.5）");
    }
}

void testPackCap() {
    // 自锁拉满，谁也捡不走，方便数上限
    Fixture f(0.4f, 4, 999.0f);
    for (int i = 0; i < 5; ++i) {
        f.harness.place(0, Vec2{400.0f, 360.0f});
        f.harness.place(1, Vec2{560.0f, 360.0f});
        f.harness.match.skills(0).resetCooldowns();
        f.harness.seconds(2.9f);
    }
    check(f.harness.match.packs().size() == 4,
          "场上最多 4 个血包（第 5 个拆最老的），实际 " +
              std::to_string(f.harness.match.packs().size()));
}

} // namespace

int main() {
    testRangeGate();
    testLinkAndRigidJoint();
    testDrainAndHeal();
    testPackDropsAndSelfLock();
    testTeammateCanPickImmediately();
    testMissRefundsHalfCooldown();
    testPackCap();
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
