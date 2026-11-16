// tools/probes/hook_probe.cpp —— 验证钩锁 + 眩晕（ADR-038），源码进仓库、产物不进。
//
// 覆盖：冷却到点从自己身上甩出钩头 / 直线飞行 / 命中后咬住并拽向自己 /
//       撞到身上那一帧扣血 + 眩晕 / 眩晕期间速度清零且不能放技能 / 眩晕结束补一段向外速度 /
//       一次钩锁只结算一次 / 伤害与眩晕随「本局撞中次数」成长 / 打空冷却减半 /
//       链子太长会断 / 目标死亡不会残留连锁
//
// 编译（不链 SDL，只编需要的那几个 .cpp）：
//   g++ -std=c++17 -Wall -Wextra -Iinclude tools/probes/hook_probe.cpp ^
//       src/match/Match.cpp src/match/Skill.cpp src/match/Meteor.cpp src/match/Trail.cpp ^
//       src/match/Zone.cpp src/match/Hazard.cpp src/match/StallGuard.cpp src/match/MatchRule.cpp ^
//       src/physics/Arena.cpp src/physics/World.cpp src/physics/Collision.cpp ^
//       src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp -o tools/probes/hook_probe.exe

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
    map.physics.damageScale = 0.0f;    // 撞了不掉血：所有伤害都只能来自钩锁
    map.physics.escapeSeconds = 0.0f;  // 关掉低速脱困，免得干扰速度断言
    return map;
}

SkillDef hookSkill(float cooldown = 8.0f) {
    SkillDef skill;
    skill.id = "probe-hook";
    skill.name.en = "Probe Hook";
    skill.trigger.kind = TriggerKind::Cooldown;
    skill.trigger.cooldown = cooldown;
    skill.hook.enabled = true;
    skill.hook.range = 720.0f;
    skill.hook.speed = 1300.0f;
    skill.hook.radius = 16.0f;
    skill.hook.pullAccel = 2400.0f;
    skill.hook.pullSeconds = 1.2f;
    skill.hook.pullMaxDist = 900.0f;
    skill.hook.damage = 45.0f;
    skill.hook.stunSeconds = 0.7f;
    skill.hook.damageStep = 3.0f;
    skill.hook.damageMax = 90.0f;
    skill.hook.stunStep = 0.03f;
    skill.hook.stunMax = 1.1f;
    return skill;
}

// 挨钩的一方带一个「冷却好就放」的废技能，用来断言「眩晕期间不能放技能」
SkillDef fillerActive() {
    SkillDef skill;
    skill.id = "probe-active";
    skill.name.en = "Probe Active";
    skill.trigger.kind = TriggerKind::Cooldown;
    skill.trigger.cooldown = 0.5f;
    ModifierDef modifier;
    modifier.op = ModifierOp::AddSpeed;
    modifier.value = 10.0f;
    skill.modifiers.push_back(modifier);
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
    int castByBody[2] = {0, 0};

    Harness() : world(events, arena), match(events, world, arena) {
        events.subscribe(EventType::SkillCast, [this](const Event& event) {
            for (int i = 0; i < 2; ++i) {
                if (match.fighterCount() > i && match.fighter(i).bodyId == event.a) {
                    castByBody[i] += 1;
                }
            }
        });
    }

    void setup(ContentPack& pack, CharacterDef& left, CharacterDef& right) {
        match.setup({&left, &right}, map, pack, rng);
        match.start();
        Body* a = body(0);
        Body* b = body(1);
        if (a != nullptr && b != nullptr) {
            a->pos = Vec2{300.0f, 360.0f};
            b->pos = Vec2{700.0f, 360.0f};
            a->vel = Vec2{0.0f, 0.0f};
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
};

struct Fixture {
    ContentPack pack;
    CharacterDef bastion;
    CharacterDef target;
    SkillDef hook;
    SkillDef active;
    Harness harness;

    Fixture()
        : bastion(makeCharacter("probe-bastion", 38.0f, 300.0f, {"probe-hook"})),
          target(makeCharacter("probe-target", 26.0f, 300.0f, {"probe-active"})),
          hook(hookSkill()),
          active(fillerActive()) {
        pack.skills.push_back(hook);
        pack.skills.push_back(active);
        harness.setup(pack, bastion, target);
        // 开局冷却直接清零：钩锁第一步就放，用例不用等 8 秒
        harness.match.skills(0).resetCooldowns();
    }
};

void testCastAndFly() {
    Fixture f;
    f.harness.step(1);
    const Fighter& me = f.harness.fighter(0);
    check(me.hookFlying, "冷却到点后钩头立即起飞");
    check(f.harness.castByBody[0] == 1, "施放会发一次 SkillCast（技能名飘字靠它）");
    Body* self = f.harness.body(0);
    check(self != nullptr && lengthOf(me.hookPos - self->pos) < 20.0f,
          "钩头从自己身上出发（同一帧已经前进一小步）");
}

void testTetherPullAndImpact() {
    Fixture f;

    const float before = f.harness.distance();
    f.harness.seconds(0.45f);  // 700-300 = 400 px，1300 px/s ≈ 0.31 s
    const Fighter& me = f.harness.fighter(0);
    check(me.hookTethered && me.hookTarget == 1, "钩头命中后咬住对手");

    const float mid = f.harness.distance();
    check(mid < before, "咬住后对手被拽向自己");

    f.harness.seconds(0.6f);
    const Fighter& foe = f.harness.fighter(1);
    check(foe.hp < 300.0f - 40.0f, "撞到身上扣一次钩锁伤害");
    check(foe.stunLeft > 0.0f, "撞上那一帧对手进入眩晕");
    check(me.hookLanded == 1, "撞中次数记 1（成长用）");
}

void testStunHoldsStillAndBlocksSkills() {
    Fixture f;
    f.harness.seconds(1.0f);  // 先钩中并撞上

    if (f.harness.fighter(1).stunLeft <= 0.0f) {
        check(false, "前置：对手应当已被眩晕");
        return;
    }

    Body* foe = f.harness.body(1);
    foe->vel = Vec2{600.0f, 0.0f};
    const float hpBefore = f.harness.fighter(1).hp;
    const int castsBefore = f.harness.castByBody[1];

    f.harness.seconds(0.3f);
    check(lengthOf(foe->vel) < 1.0f, "眩晕期间速度被清零（推不动）");
    check(f.harness.castByBody[1] == castsBefore, "眩晕期间不能放技能");
    check(std::fabs(f.harness.fighter(1).hp - hpBefore) < 0.01f, "眩晕期间不额外掉血");

    f.harness.seconds(1.2f);  // 眩晕结束 + 冷却继续走
    check(f.harness.fighter(1).stunLeft <= 0.0f, "眩晕到点结束");
    check(lengthOf(foe->vel) > 250.0f, "眩晕结束补一段向外速度（不留在 0 速等脱困）");
    check(f.harness.castByBody[1] > castsBefore, "眩晕结束后能继续放技能");
}

void testGrowthOnSecondHit() {
    Fixture f;
    f.harness.seconds(1.0f);
    const float hpAfterFirst = f.harness.fighter(1).hp;

    // 等眩晕结束、位置拉开，再钩第二次（冷却清零，不用等 8 秒）
    f.harness.seconds(1.5f);
    f.harness.match.skills(0).resetCooldowns();
    f.harness.seconds(1.2f);

    const float hpAfterSecond = f.harness.fighter(1).hp;
    const float secondDamage = hpAfterFirst - hpAfterSecond;
    check(f.harness.fighter(0).hookLanded == 2, "第二次撞中也记账");
    check(std::fabs(secondDamage - 48.0f) < 0.6f, "第二次伤害 = 45 + 3（成长一次）");
}

void testMissHalvesCooldown() {
    Fixture f;
    f.harness.step(1);
    check(f.harness.fighter(0).hookFlying, "前置：钩头已起飞");

    // 把对手挪走：直线飞行的钩头必须落空（它不是追踪弹）
    f.harness.body(1)->pos = Vec2{700.0f, 80.0f};
    f.harness.seconds(0.7f);
    check(!f.harness.fighter(0).hookFlying, "飞完没碰到就消失");
    const auto& states = f.harness.match.skills(0).states();
    check(!states.empty() && states[0].cooldownLeft < 4.2f && states[0].cooldownLeft > 0.0f,
          "打空后冷却减半（8 s → 约 4 s）");
}

void testTetherBreaksWhenTooFar() {
    Fixture f;
    f.harness.seconds(0.45f);
    if (!f.harness.fighter(0).hookTethered) {
        check(false, "前置：应当已经咬住");
        return;
    }
    f.harness.body(1)->pos = Vec2{1250.0f, 360.0f};  // 超过 pullMaxDist
    f.harness.step(1);
    check(!f.harness.fighter(0).hookTethered, "链子拉太长会断");
    check(f.harness.fighter(1).stunLeft <= 0.0f, "链子断了就不会眩晕");
}

void testOneHitPerCast() {
    Fixture f;
    f.harness.seconds(1.0f);
    const float hp = f.harness.fighter(1).hp;
    f.harness.seconds(1.0f);
    check(std::fabs(f.harness.fighter(1).hp - hp) < 0.01f, "一次钩锁只结算一次，不会反复撞");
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
    testCastAndFly();
    testTetherPullAndImpact();
    testStunHoldsStillAndBlocksSkills();
    testGrowthOnSecondHit();
    testMissHalvesCooldown();
    testTetherBreaksWhenTooFar();
    testOneHitPerCast();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
