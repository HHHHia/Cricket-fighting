// tools/probes/plate_probe.cpp —— 验证装甲板「齐射 + 接触冷却」（ADR-039），源码进仓库、产物不进。
//
// 覆盖：到点把亮着的板全部射出去 / 沿各自绕身角度直线飞 / 命中对手扣血并消失 /
//       飞完射程消失 / launchInterval = 0 时纯环绕 / 接触伤害仍然生效 /
//       contactCooldown > 0 时接触不再消耗板、只进冷却 / contactCooldown = 0 时保持老行为（碰一次就消失）
//
// 编译（不链 SDL，只编需要的那几个 .cpp）：
//   g++ -std=c++17 -Wall -Wextra -Iinclude tools/probes/plate_probe.cpp ^
//       src/match/Match.cpp src/match/Skill.cpp src/match/Meteor.cpp src/match/Trail.cpp ^
//       src/match/Zone.cpp src/match/Hazard.cpp src/match/StallGuard.cpp src/match/MatchRule.cpp ^
//       src/physics/Arena.cpp src/physics/World.cpp src/physics/Collision.cpp ^
//       src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp -o tools/probes/plate_probe.exe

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
    map.physics.damageScale = 0.0f;    // 撞了不掉血：伤害只来自装甲板
    map.physics.escapeSeconds = 0.0f;  // 关掉低速脱困
    return map;
}

// 环形板：转速 0，4 个槽位固定在 0° / 90° / 180° / 270°，断言才能直接对坐标。
SkillDef plateSkill(float launchInterval, float contactCooldown) {
    SkillDef skill;
    skill.id = "probe-plates";
    skill.name.en = "Probe Plates";
    skill.trigger.kind = TriggerKind::Passive;
    skill.orbit.enabled = true;
    skill.orbit.count = 4;
    skill.orbit.countMax = 4;
    skill.orbit.growthSeconds = 1.0f;
    skill.orbit.radius = 56.0f;
    skill.orbit.orbRadius = 11.0f;
    skill.orbit.spinDeg = 0.0f;
    skill.orbit.damage = 3.0f;
    skill.orbit.push = 0.0f;
    skill.orbit.respawn = 2.0f;
    skill.orbit.contactCooldown = contactCooldown;
    skill.orbit.launchInterval = launchInterval;
    skill.orbit.launchSpeed = 800.0f;
    skill.orbit.launchRange = 200.0f;
    skill.orbit.launchDamage = 5.5f;
    skill.orbit.launchRadius = 10.0f;
    return skill;
}

struct Harness {
    EventBus events;
    Arena arena;
    World world;
    Match match;
    Rng rng{7};
    MapDef map = makeMap();
    Vec2 origin{300.0f, 360.0f};
    Vec2 foePos{300.0f + 150.0f, 360.0f};

    Harness() : world(events, arena), match(events, world, arena) {}

    void setup(ContentPack& pack, CharacterDef& left, CharacterDef& right) {
        match.setup({&left, &right}, map, pack, rng);
        match.start();
        // 只推进 Match、不跑物理：位置由用例摆好，断言才稳定
        Body* self = body(0);
        Body* foe = body(1);
        if (self != nullptr) {
            self->pos = origin;
            self->vel = Vec2{0.0f, 0.0f};
        }
        if (foe != nullptr) {
            foe->pos = foePos;
            foe->vel = Vec2{0.0f, 0.0f};
        }
    }

    void step(int steps) {
        for (int i = 0; i < steps; ++i) {
            match.update(kDt);
            events.dispatch();
        }
    }
    void seconds(float s) { step(static_cast<int>(s / kDt + 0.5f)); }

    Body* body(int index) { return world.body(match.fighter(index).bodyId); }
    const Fighter& fighter(int index) { return match.fighter(index); }
};

struct Fixture {
    ContentPack pack;
    CharacterDef bastion;
    CharacterDef target;
    SkillDef plates;
    Harness harness;

    Fixture(float launchInterval, float contactCooldown, Vec2 foeStart)
        : bastion(makeCharacter("probe-plates", 38.0f, 300.0f, {"probe-plates"})),
          target(makeCharacter("probe-target", 26.0f, 300.0f, {})),
          plates(plateSkill(launchInterval, contactCooldown)) {
        pack.skills.push_back(plates);
        harness.setup(pack, bastion, target);
        if (Body* foeBody = harness.body(1)) {
            foeBody->pos = foeStart;
        }
    }
};

void testVolleyFiresAllSlots() {
    Fixture f(1.0f, 0.0f, {300.0f + 400.0f, 360.0f});
    f.harness.seconds(0.9f);
    check(f.harness.match.plateShots().empty(), "间隔没到时不发射");

    f.harness.seconds(0.2f);
    const auto& shots = f.harness.match.plateShots();
    check(shots.size() == 4, "到点把 4 块板全部射出去");
    check(f.harness.fighter(0).orbSpent[0] && f.harness.fighter(0).orbSpent[3],
          "射出去的槽位进入补位状态");
    if (shots.size() == 4) {
        bool radial = true;
        for (int i = 0; i < 4; ++i) {
            const Vec2 dir = normalized(shots[static_cast<std::size_t>(i)].pos - f.harness.origin);
            radial = radial && lengthOf(dir - fromAngle(degToRad(90.0f * static_cast<float>(i)))) < 0.05f;
            radial = radial && std::fabs(lengthOf(shots[static_cast<std::size_t>(i)].vel) - 800.0f) < 1.0f;
        }
        check(radial, "4 块板沿各自绕身角度（0/90/180/270°）射出、初速 = launchSpeed");
    }
}

void testShotsExpireAtRange() {
    Fixture f(1.0f, 0.0f, {300.0f + 900.0f, 360.0f});
    f.harness.seconds(1.1f);
    check(!f.harness.match.plateShots().empty(), "前置：已经齐射");
    f.harness.seconds(0.5f);  // 200 / 800 = 0.25 s
    check(f.harness.match.plateShots().empty(), "飞完射程的板消失");
}

void testShotHitsAndDisappears() {
    // 对手在 +X 方向 150 px，0° 那块板正好穿过它
    Fixture f(1.0f, 0.0f, {300.0f + 150.0f, 360.0f});
    f.harness.seconds(0.95f);
    const float hpBefore = f.harness.fighter(1).hp;
    f.harness.seconds(0.2f);
    check(std::fabs((hpBefore - f.harness.fighter(1).hp) - 5.5f) < 0.01f,
          "飞出去的板命中对手扣 launchDamage");
    check(f.harness.match.plateShots().size() == 3, "命中那块板消失，其余三块还在");
}

void testNoLaunchWithoutInterval() {
    Fixture f(0.0f, 0.0f, {300.0f + 400.0f, 360.0f});
    f.harness.seconds(2.0f);
    check(f.harness.match.plateShots().empty(), "launchInterval = 0 时纯环绕、不齐射");
}

void testContactCooldownKeepsPlates() {
    // 对手贴在 0° 那块板上（圆心距 91，板在 56，判定半径和 37）
    Fixture f(0.0f, 1.0f, {300.0f + 91.0f, 360.0f});
    const float hpBefore = f.harness.fighter(1).hp;
    f.harness.seconds(0.1f);
    check(std::fabs((hpBefore - f.harness.fighter(1).hp) - 3.0f) < 0.01f,
          "接触照样扣伤害");
    check(!f.harness.fighter(0).orbSpent[0], "有接触冷却时板不会消失");
    check(f.harness.fighter(0).orbRespawn[0] > 0.0f, "撞完进入接触冷却");

    const float hpAfterFirst = f.harness.fighter(1).hp;
    f.harness.seconds(0.5f);
    check(std::fabs(f.harness.fighter(1).hp - hpAfterFirst) < 0.01f, "冷却期间不重复结算");
    f.harness.seconds(0.7f);
    check(f.harness.fighter(1).hp < hpAfterFirst, "冷却结束后能再次接触伤害");
}

void testContactConsumesWithoutCooldown() {
    Fixture f(0.0f, 0.0f, {300.0f + 91.0f, 360.0f});
    f.harness.seconds(0.1f);
    check(f.harness.fighter(0).orbSpent[0], "contactCooldown = 0 时保持老行为：撞一次就消失");
}

void testPlatesRespawn() {
    Fixture f(10.0f, 0.0f, {300.0f + 900.0f, 360.0f});
    f.harness.seconds(10.1f);
    check(f.harness.fighter(0).orbSpent[0], "前置：齐射后槽位已空");
    f.harness.seconds(2.2f);  // respawn = 2.0
    check(!f.harness.fighter(0).orbSpent[0], "respawn 秒后板补回来");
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
    testVolleyFiresAllSlots();
    testShotsExpireAtRange();
    testShotHitsAndDisappears();
    testNoLaunchWithoutInterval();
    testContactCooldownKeepsPlates();
    testContactConsumesWithoutCooldown();
    testPlatesRespawn();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
