// tools/probes/damage_source_probe.cpp —— 伤害来源（ADR-062 阶段 0）。
//
// 覆盖：Damage 事件带 b（攻击者 bodyId）与 tag（DamageSource 整数值，0 撞击 / 1 技能 / 2 环境）/
//       三类来源分得开、互不串账 / 普通 Fighter 也累计（不再只限 testTarget）/
//       护盾吸收的部分不进 damageBySource / testTarget 仍不吃环境伤害
//
// 编译（不链 SDL，工作目录必须是仓库根）：
//   g++ -std=c++17 -Wall -Wextra -Iinclude tools/probes/damage_source_probe.cpp ^
//       src/match/Match.cpp src/match/Skill.cpp src/match/Meteor.cpp src/match/Trail.cpp ^
//       src/match/Zone.cpp src/match/Hazard.cpp src/match/StallGuard.cpp src/match/MatchRule.cpp ^
//       src/physics/Arena.cpp src/physics/World.cpp src/physics/Collision.cpp ^
//       src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp -o tools/probes/damage_source_probe.exe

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

void checkNear(float actual, float expected, const std::string& what) {
    if (std::fabs(actual - expected) < 0.01f) {
        ++g_pass;
        std::printf("[ok   ] %s (%.3f)\n", what.c_str(), static_cast<double>(actual));
    } else {
        ++g_fail;
        std::printf("[FAIL ] %s: expected %.3f, got %.3f\n", what.c_str(),
                    static_cast<double>(expected), static_cast<double>(actual));
    }
}

constexpr float kDt = 1.0f / 120.0f;

CharacterDef makeCharacter(const std::string& id, float radius, float hp, bool testTarget = false) {
    CharacterDef def;
    def.id = id;
    def.name.en = id;
    def.hitbox.radius = radius;
    def.stats.mass = 1.0f;
    def.stats.restitution = 0.9f;
    def.stats.maxHp = hp;
    def.stats.startSpeed = 0.0f;
    def.testTarget = testTarget;
    return def;
}

MapDef makeMap(float damageScale) {
    MapDef map;
    map.id = "probe";
    map.size = Vec2{1280.0f, 720.0f};
    map.theme.wallThickness = 6.0f;
    map.shrink.firstAt = 999.0f;
    map.shrink.interval = 999.0f;
    map.shrink.lullTrigger = 999.0f;
    map.physics.damageScale = damageScale;
    map.physics.escapeSeconds = 0.0f;
    return map;
}

struct Harness {
    EventBus events;
    Arena arena;
    World world;
    Match match;
    Rng rng{23};
    MapDef map = makeMap(0.0f);
    std::vector<Event> damageEvents;

    explicit Harness(float damageScale) : world(events, arena), match(events, world, arena) {
        map.physics.damageScale = damageScale;
        events.subscribe(EventType::Hit, [this](const Event& event) { match.onEvent(event); });
        events.subscribe(EventType::Damage,
                         [this](const Event& event) { damageEvents.push_back(event); });
    }

    void setup(ContentPack& pack, CharacterDef& left, CharacterDef& right) {
        match.setup({&left, &right}, map, pack, rng);
        match.start();
        if (Body* self = body(0)) {
            self->pos = Vec2{300.0f, 360.0f};
            self->vel = Vec2{0.0f, 0.0f};
        }
        if (Body* foe = body(1)) {
            foe->pos = Vec2{900.0f, 360.0f};
            foe->vel = Vec2{0.0f, 0.0f};
        }
        events.dispatch();
    }

    void step(int steps) {
        for (int i = 0; i < steps; ++i) {
            // 和 Game 的固定步顺序一致：先 match（改力 / 状态），再物理，最后派发事件。
            match.update(kDt);
            world.step(kDt);
            events.dispatch();
        }
    }
    void seconds(float s) { step(static_cast<int>(s / kDt + 0.5f)); }

    void flush() { events.dispatch(); }

    Body* body(int index) { return world.body(match.fighter(index).bodyId); }
    Fighter& fighter(int index) { return const_cast<Fighter&>(match.fighter(index)); }

    float sourceSum(int index) {
        const Fighter& f = match.fighter(index);
        return f.damageBySource[0] + f.damageBySource[1] + f.damageBySource[2];
    }
};

struct Fixture {
    ContentPack pack;
    CharacterDef left;
    CharacterDef right;
    Harness harness;

    explicit Fixture(float damageScale = 0.0f, bool rightIsDummy = false)
        : left(makeCharacter("probe-a", 26.0f, 400.0f)),
          right(makeCharacter("probe-b", 26.0f, 400.0f, rightIsDummy)),
          harness(damageScale) {
        harness.setup(pack, left, right);
    }
};

// 1. 撞击：真实两球对撞，事件 tag=0、b=对方 bodyId，统计落在 damageBySource[0]。
void testImpactSource() {
    Fixture f(1.0f);
    Body* a = f.harness.body(0);
    Body* b = f.harness.body(1);
    a->pos = Vec2{400.0f, 360.0f};
    b->pos = Vec2{880.0f, 360.0f};
    a->vel = Vec2{400.0f, 0.0f};
    b->vel = Vec2{-400.0f, 0.0f};

    for (int i = 0; i < 240 && f.harness.damageEvents.empty(); ++i) {
        f.harness.step(1);
    }
    check(!f.harness.damageEvents.empty(), "撞击：两球对撞发出 Damage 事件");

    const int body0 = f.harness.match.fighter(0).bodyId;
    const int body1 = f.harness.match.fighter(1).bodyId;
    bool sawHitOnBody1 = false;
    for (const Event& event : f.harness.damageEvents) {
        if (event.a == body1) {
            sawHitOnBody1 = true;
            check(event.tag == static_cast<int>(DamageSource::Impact), "撞击：tag = Impact(0)");
            check(event.b == body0, "撞击：b = 对方 bodyId");
        }
    }
    check(sawHitOnBody1, "撞击：受害者 body1 收到事件");

    const Fighter& victim = f.harness.match.fighter(1);
    check(victim.damageBySource[0] > 0.0f, "撞击：damageBySource[0] 有累计");
    checkNear(victim.damageBySource[1], 0.0f, "撞击：不串到技能");
    checkNear(victim.damageBySource[2], 0.0f, "撞击：不串到环境");
    checkNear(f.harness.sourceSum(1), victim.takenDamage, "撞击：三项之和 == takenDamage");
    check(victim.takenHits >= 1, "撞击：普通 Fighter 也累计 takenHits");
}

// 2. 技能：带归属的一发。
void testSkillSource() {
    Fixture f;
    const int body0 = f.harness.match.fighter(0).bodyId;
    const int body1 = f.harness.match.fighter(1).bodyId;
    const float hpBefore = f.harness.fighter(1).hp;

    f.harness.match.applyDamage(body1, 7.0f, true, DamageSource::Skill, body0);
    f.harness.flush();

    check(f.harness.damageEvents.size() == 1, "技能：发一次 Damage 事件");
    if (!f.harness.damageEvents.empty()) {
        const Event& event = f.harness.damageEvents.front();
        check(event.tag == static_cast<int>(DamageSource::Skill), "技能：tag = Skill(1)");
        check(event.b == body0, "技能：b = 攻击者 bodyId");
        checkNear(event.value, 7.0f, "技能：value = 实扣伤害");
        checkNear(event.value2, hpBefore - 7.0f, "技能：value2 = 结算后 HP");
    }
    checkNear(f.harness.fighter(1).damageBySource[1], 7.0f, "技能：damageBySource[1] 累计");
    checkNear(f.harness.fighter(1).damageBySource[0], 0.0f, "技能：不串到撞击");
    checkNear(f.harness.fighter(1).damageBySource[2], 0.0f, "技能：不串到环境");
}

// 3. 环境：无主，b = -1。
void testEnvironmentSource() {
    Fixture f;
    const int body1 = f.harness.match.fighter(1).bodyId;

    f.harness.match.applyDamage(body1, 3.0f, false, DamageSource::Environment);
    f.harness.flush();

    check(f.harness.damageEvents.size() == 1, "环境：发一次 Damage 事件");
    if (!f.harness.damageEvents.empty()) {
        const Event& event = f.harness.damageEvents.front();
        check(event.tag == static_cast<int>(DamageSource::Environment), "环境：tag = Environment(2)");
        check(event.b == -1, "环境：b = -1（无主）");
    }
    checkNear(f.harness.fighter(1).damageBySource[2], 3.0f, "环境：damageBySource[2] 累计");
    checkNear(f.harness.fighter(1).damageBySource[1], 0.0f, "环境：不串到技能");
}

// 4. 三类混着打：各自只涨自己的，三项之和 == takenDamage。
void testSourcesDoNotMix() {
    Fixture f;
    const int body0 = f.harness.match.fighter(0).bodyId;
    const int body1 = f.harness.match.fighter(1).bodyId;

    f.harness.match.applyDamage(body1, 7.0f, true, DamageSource::Skill, body0);
    f.harness.match.applyDamage(body1, 3.0f, false, DamageSource::Environment);
    f.harness.match.applyDamage(body1, 2.0f, true, DamageSource::Skill, body0);
    f.harness.flush();

    const Fighter& victim = f.harness.match.fighter(1);
    checkNear(victim.damageBySource[0], 0.0f, "混合：撞击 0");
    checkNear(victim.damageBySource[1], 9.0f, "混合：技能 9");
    checkNear(victim.damageBySource[2], 3.0f, "混合：环境 3");
    checkNear(victim.takenDamage, 12.0f, "混合：总伤害 12");
    checkNear(f.harness.sourceSum(1), victim.takenDamage, "混合：三项之和 == takenDamage");
    check(victim.takenHits == 3, "混合：每次 ≥1 点算一次命中");
}

// 5. 护盾：吸收的部分不记账，也不进事件 value。
void testShieldNotCounted() {
    Fixture f;
    const int body0 = f.harness.match.fighter(0).bodyId;
    const int body1 = f.harness.match.fighter(1).bodyId;

    f.harness.fighter(1).shield = 5.0f;
    f.harness.match.applyDamage(body1, 8.0f, true, DamageSource::Skill, body0);
    f.harness.flush();

    checkNear(f.harness.fighter(1).damageBySource[1], 3.0f, "护盾：只记实扣的 3 点");
    checkNear(f.harness.fighter(1).absorbed, 5.0f, "护盾：吸收 5 点另记");
    if (!f.harness.damageEvents.empty()) {
        checkNear(f.harness.damageEvents.back().value, 3.0f, "护盾：事件 value 只报实扣");
    }

    // 全吸收：不发事件、不涨来源统计。
    const std::size_t eventsBefore = f.harness.damageEvents.size();
    const float sourceBefore = f.harness.fighter(1).damageBySource[1];
    const float hpBefore = f.harness.fighter(1).hp;
    f.harness.fighter(1).shield = 100.0f;
    f.harness.match.applyDamage(body1, 5.0f, true, DamageSource::Skill, body0);
    f.harness.flush();
    check(f.harness.damageEvents.size() == eventsBefore, "护盾：全吸收不发 Damage 事件");
    checkNear(f.harness.fighter(1).damageBySource[1], sourceBefore, "护盾：全吸收不涨来源统计");
    checkNear(f.harness.fighter(1).hp, hpBefore, "护盾：全吸收不掉血");
}

// 6. 回归：testTarget 仍然不吃环境伤害，技能照打并记账。
void testTestTargetStillImmuneToEnvironment() {
    Fixture f(0.0f, true);
    const int body0 = f.harness.match.fighter(0).bodyId;
    const int body1 = f.harness.match.fighter(1).bodyId;
    check(f.harness.match.fighter(1).testTarget, "前置：右边是测试靶");

    const float hpBefore = f.harness.fighter(1).hp;
    f.harness.match.applyDamage(body1, 5.0f, false, DamageSource::Environment);
    f.harness.flush();
    checkNear(f.harness.fighter(1).hp, hpBefore, "测试靶：环境伤害仍被拦住");
    checkNear(f.harness.fighter(1).damageBySource[2], 0.0f, "测试靶：环境统计为 0");

    f.harness.match.applyDamage(body1, 4.0f, true, DamageSource::Skill, body0);
    f.harness.flush();
    checkNear(f.harness.fighter(1).damageBySource[1], 4.0f, "测试靶：技能伤害照打并记账");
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
    testImpactSource();
    testSkillSource();
    testEnvironmentSource();
    testSourcesDoNotMix();
    testShieldNotCounted();
    testTestTargetStillImmuneToEnvironment();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
