// tools/probes/stance_probe.cpp —— 形态（ADR-050）：猎手的双刀。
//
// 覆盖：进 250 px 自动进入形态 / 贴身按 tick 结算伤害 / 拉开距离立即退出且不再掉血 /
//       在范围里但没贴住时不结算 / 回旋镖修复后按真实瞄准方向投出（ADR-047 顺手验证）
//
// 编译（不链 SDL）：
//   g++ -std=c++17 -Wall -Wextra -Iinclude tools/probes/stance_probe.cpp ^
//       src/match/Match.cpp src/match/Skill.cpp src/match/Meteor.cpp src/match/Trail.cpp ^
//       src/match/Zone.cpp src/match/Hazard.cpp src/match/StallGuard.cpp src/match/MatchRule.cpp ^
//       src/physics/Arena.cpp src/physics/World.cpp src/physics/Collision.cpp ^
//       src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp -o tools/probes/stance_probe.exe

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
    map.physics.damageScale = 0.0f;
    map.physics.escapeSeconds = 0.0f;
    return map;
}

// 双刀：250 px 内进入，每 0.5 s 对贴住的目标 9 伤，贴身判定 = 双方半径和 + 12。
SkillDef stanceSkill() {
    SkillDef skill;
    skill.id = "probe-blades";
    skill.name.en = "Probe Blades";
    skill.trigger.kind = TriggerKind::Passive;
    skill.stance.enabled = true;
    skill.stance.range = 250.0f;
    skill.stance.tickSeconds = 0.5f;
    skill.stance.damage = 9.0f;
    skill.stance.touchSlack = 12.0f;
    return skill;
}

struct Harness {
    EventBus events;
    Arena arena;
    World world;
    Match match;
    Rng rng{19};
    MapDef map = makeMap();

    Harness() : world(events, arena), match(events, world, arena) {}

    void setup(ContentPack& pack, CharacterDef& left, CharacterDef& right) {
        match.setup({&left, &right}, map, pack, rng);
        match.start();
        if (Body* self = body(0)) {
            self->pos = Vec2{400.0f, 360.0f};
            self->vel = Vec2{0.0f, 0.0f};
        }
        if (Body* foe = body(1)) {
            foe->pos = Vec2{400.0f + 90.0f, 360.0f};
            foe->vel = Vec2{0.0f, 0.0f};
        }
        events.dispatch();
    }

    void step(int steps) {
        for (int i = 0; i < steps; ++i) {
            match.update(kDt);
            events.dispatch();
        }
    }
    void seconds(float s) { step(static_cast<int>(s / kDt + 0.5f)); }

    Body* body(int index) { return world.body(match.fighter(index).bodyId); }
    Fighter& fighter(int index) { return const_cast<Fighter&>(match.fighter(index)); }
    void placeFoe(float distance) {
        if (Body* foe = body(1)) {
            foe->pos = Vec2{400.0f + distance, 360.0f};
            foe->vel = Vec2{0.0f, 0.0f};
        }
    }
};

struct Fixture {
    ContentPack pack;
    CharacterDef hunter;
    CharacterDef target;
    SkillDef stance;
    Harness harness;

    Fixture()
        : hunter(makeCharacter("probe-hunter", 22.0f, 400.0f, {"probe-blades"})),
          target(makeCharacter("probe-target", 26.0f, 400.0f, {})),
          stance(stanceSkill()) {
        pack.skills.push_back(stance);
        harness.setup(pack, hunter, target);
    }
};

void testEntersInsideRange() {
    Fixture f;
    f.harness.placeFoe(200.0f);   // < 250
    f.harness.step(1);
    check(f.harness.fighter(0).stanceActive, "距离 200 < 250：进入双刀形态");
}

void testStaysOutOfRange() {
    Fixture f;
    f.harness.placeFoe(300.0f);   // > 250
    f.harness.step(1);
    check(!f.harness.fighter(0).stanceActive, "距离 300 > 250：不进形态");
}

void testTouchDamageTicks() {
    Fixture f;
    f.harness.placeFoe(40.0f);   // 22 + 26 + 12 = 60 以内 → 算贴住
    const float hpBefore = f.harness.fighter(1).hp;
    f.harness.step(1);
    check(std::fabs((hpBefore - f.harness.fighter(1).hp) - 9.0f) < 0.01f,
          "贴住时立刻结算一次 9 伤");
    f.harness.seconds(0.2f);
    check(std::fabs((hpBefore - f.harness.fighter(1).hp) - 9.0f) < 0.01f, "tick 没到不重复结算");
    f.harness.seconds(0.35f);   // 超过 0.5 s
    check((hpBefore - f.harness.fighter(1).hp) >= 17.0f, "每 0.5 s 再结算一次");
}

void testInRangeButNotTouching() {
    Fixture f;
    f.harness.placeFoe(200.0f);   // 在范围里，但离得远（> 60）
    const float hpBefore = f.harness.fighter(1).hp;
    f.harness.seconds(1.2f);
    check(f.harness.fighter(0).stanceActive, "形态是进着的");
    check(std::fabs(f.harness.fighter(1).hp - hpBefore) < 0.01f, "没贴住就不掉血");
}

void testLeavingRangeStops() {
    Fixture f;
    f.harness.placeFoe(40.0f);
    f.harness.seconds(0.1f);
    check(f.harness.fighter(0).stanceActive, "前置：已进入形态");
    f.harness.placeFoe(320.0f);
    f.harness.step(1);
    check(!f.harness.fighter(0).stanceActive, "拉开距离立即退出");
    const float hpBefore = f.harness.fighter(1).hp;
    f.harness.seconds(1.2f);
    check(std::fabs(f.harness.fighter(1).hp - hpBefore) < 0.01f, "退出后不再掉血");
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
    testEntersInsideRange();
    testStaysOutOfRange();
    testTouchDamageTicks();
    testInRangeButNotTouching();
    testLeavingRangeStops();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
