// tools/probes/status_probe.cpp —— 状态层（ADR-047）：毒层自己会烧、会增殖、会溢出。
//
// 覆盖：光环叠层封顶 / 每层独立 DoT / 中毒期间自我增殖 / 离场溢出成毒雾（半径随层数）/
//       毒雾只伤害对手（自己站在里面不掉血）/ 满层引爆额外减速
//
// 编译（不链 SDL）：
//   g++ -std=c++17 -Wall -Wextra -Iinclude tools/probes/status_probe.cpp ^
//       src/match/Match.cpp src/match/Skill.cpp src/match/Meteor.cpp src/match/Trail.cpp ^
//       src/match/Zone.cpp src/match/Hazard.cpp src/match/StallGuard.cpp src/match/MatchRule.cpp ^
//       src/physics/Arena.cpp src/physics/World.cpp src/physics/Collision.cpp ^
//       src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp -o tools/probes/status_probe.exe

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

// 光环 + 状态层：半径 200、每秒叠 1 层、离场 0.5 s 清层、每层 2 血每秒、每 1 s 自增殖、
// 满层减速、溢出毒雾 base 30 + 25/层。
SkillDef auraSkill() {
    SkillDef skill;
    skill.id = "probe-aura";
    skill.name.en = "Probe Aura";
    skill.trigger.kind = TriggerKind::Passive;
    skill.aura.enabled = true;
    skill.aura.radius = 200.0f;
    skill.aura.dps = 0.0f;
    skill.aura.stackInterval = 1.0f;
    skill.aura.stackMax = 6;
    skill.aura.stackClear = 0.5f;
    skill.status.enabled = true;
    skill.status.stackMax = 6;
    skill.status.stackDot = 2.0f;
    skill.status.regrowSeconds = 1.0f;
    skill.status.slowSeconds = 1.2f;
    skill.status.slowScale = 0.6f;
    skill.status.overflowBaseRadius = 30.0f;
    skill.status.overflowPerStack = 25.0f;
    skill.status.overflowLife = 3.0f;
    skill.status.overflowDps = 2.5f;
    skill.status.overflowSlowScale = 0.85f;
    return skill;
}

SkillDef detonateSkill() {
    SkillDef skill;
    skill.id = "probe-detonate";
    skill.name.en = "Probe Detonate";
    skill.trigger.kind = TriggerKind::Cooldown;
    skill.trigger.cooldown = 5.0f;
    skill.detonate.enabled = true;
    skill.detonate.radius = 200.0f;
    skill.detonate.damagePerStack = 8.0f;
    skill.detonate.maxStacks = 6;
    return skill;
}

struct Harness {
    EventBus events;
    Arena arena;
    World world;
    Match match;
    Rng rng{11};
    MapDef map = makeMap();
    Vec2 origin{300.0f, 360.0f};
    Vec2 foePos{300.0f + 120.0f, 360.0f};

    Harness() : world(events, arena), match(events, world, arena) {}

    void setup(ContentPack& pack, CharacterDef& left, CharacterDef& right) {
        match.setup({&left, &right}, map, pack, rng);
        match.start();
        if (Body* self = body(0)) {
            self->pos = origin;
            self->vel = Vec2{0.0f, 0.0f};
        }
        if (Body* foe = body(1)) {
            foe->pos = foePos;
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
    void moveFoe(Vec2 pos) {
        if (Body* foe = body(1)) {
            foe->pos = pos;
            foe->vel = Vec2{0.0f, 0.0f};
        }
    }
};

struct Fixture {
    ContentPack pack;
    CharacterDef plague;
    CharacterDef target;
    SkillDef aura;
    SkillDef detonate;
    Harness harness;

    explicit Fixture(bool withDetonate)
        : plague(makeCharacter("probe-plague", 26.0f, 400.0f,
                               withDetonate ? std::vector<std::string>{"probe-aura", "probe-detonate"}
                                            : std::vector<std::string>{"probe-aura"})),
          target(makeCharacter("probe-target", 26.0f, 400.0f, {})),
          aura(auraSkill()),
          detonate(detonateSkill()) {
        pack.skills.push_back(aura);
        if (withDetonate) {
            pack.skills.push_back(detonate);
        }
        harness.setup(pack, plague, target);
    }
};

void testStackCapIsStatusMax() {
    Fixture f(false);
    f.harness.seconds(7.0f);   // 每秒 1 层，7 秒也只到 6 层
    check(f.harness.fighter(1).poisonStacks == 6, "光环叠层封顶在 status.stackMax = 6");
}

void testStackDotBurnsPerStack() {
    Fixture f(false);
    f.harness.seconds(2.1f);   // 2 层
    // 把对手挪出光环：只吃状态层 DoT（每层 2 血/秒），余毒 0.5 s 后清空
    f.harness.moveFoe(Vec2{300.0f + 400.0f, 360.0f});
    const int stacks = f.harness.fighter(1).poisonStacks;
    const float hpBefore = f.harness.fighter(1).hp;
    f.harness.seconds(0.4f);
    const float lost = hpBefore - f.harness.fighter(1).hp;
    // 0.4 s × stacks × 2 血/秒（自我增殖要在 1 s 后才触发，这里还没到）
    const float want = 0.4f * 2.0f * static_cast<float>(stacks);
    check(std::fabs(lost - want) < 0.15f, "每层独立的 DoT：0.4 s 的掉血 = 层数 × 2 血/秒 × 0.4 s");
}

void testSelfRegrow() {
    Fixture f(false);
    f.harness.seconds(1.1f);   // 1 层
    f.harness.moveFoe(Vec2{300.0f + 400.0f, 360.0f});
    const int before = f.harness.fighter(1).poisonStacks;
    f.harness.seconds(0.2f);   // 余毒期内（stackClear = 0.5）不增殖
    check(f.harness.fighter(1).poisonStacks == before, "余毒窗口内不增殖");
    // 重新进毒：靠自我增殖把层数顶上去（regrowSeconds = 1.0）
    f.harness.moveFoe(f.harness.foePos);
    f.harness.seconds(1.0f);
    const int grown = f.harness.fighter(1).poisonStacks;
    check(grown > before, "中毒期间自我增殖：层数会自己往上长");
}

void testOverflowCloud() {
    Fixture f(false);
    f.harness.seconds(3.1f);   // 光环 3 层 + 增殖若干层
    const int stacks = f.harness.fighter(1).poisonStacks;
    check(stacks >= 3, "前置：已经叠上多层毒");
    check(f.harness.match.fields().empty(), "毒没散之前没有毒雾");

    f.harness.moveFoe(Vec2{300.0f + 400.0f, 360.0f});
    f.harness.seconds(0.7f);   // 余毒 0.5 s 结束后溢出
    const auto& fields = f.harness.match.fields();
    check(fields.size() == 1, "离开光环后按层数溢出 1 片毒雾");
    if (!fields.empty()) {
        const float want = 30.0f + 25.0f * static_cast<float>(stacks);
        check(std::fabs(fields.front().radius - want) < 0.01f,
              "毒雾半径 = base + 每层增量（30 + 25×3 = 105）");
        check(std::fabs(fields.front().dps - 2.5f) < 0.01f, "毒雾每秒 2.5 伤");
    }
    check(f.harness.fighter(1).poisonStacks == 0, "溢出后毒层清零");
}

void testOverflowHarmsOnlyFoes() {
    Fixture f(false);
    f.harness.seconds(1.1f);   // 1 层
    f.harness.moveFoe(Vec2{300.0f + 400.0f, 360.0f});
    f.harness.seconds(0.7f);
    check(f.harness.match.fields().size() == 1, "前置：有毒雾");
    if (f.harness.match.fields().empty()) {
        return;
    }
    const Vec2 cloudPos = f.harness.match.fields().front().pos;

    // 自己站进毒雾：毒雾是「只伤害对手」的，主人不该掉血
    if (Body* self = f.harness.body(0)) {
        self->pos = cloudPos;
    }
    const float selfHpBefore = f.harness.fighter(0).hp;
    f.harness.seconds(0.5f);
    check(std::fabs(f.harness.fighter(0).hp - selfHpBefore) < 0.01f, "毒雾对主人无害");

    // 对手站进去：掉血 + 减速
    f.harness.moveFoe(cloudPos);
    const float foeHpBefore = f.harness.fighter(1).hp;
    f.harness.seconds(0.5f);
    check(f.harness.fighter(1).hp < foeHpBefore, "毒雾对对手造成持续伤害");
    check(f.harness.body(1)->speedScale < 1.0f, "毒雾给对手减速");
}

void testDetonateFullStackSlow() {
    Fixture f(true);
    f.harness.seconds(4.8f);   // 光环 1/s + 增殖 1/s：5 s 前就顶到 6 层
    const int stacks = f.harness.fighter(1).poisonStacks;
    check(stacks == 6, "前置：满层 6");
    const float hpBefore = f.harness.fighter(1).hp;
    f.harness.seconds(0.35f);  // 第一发疫爆在 5.0 s
    const float lost = hpBefore - f.harness.fighter(1).hp;
    check(lost >= 48.0f, "满层引爆按 6 层 × 8 伤结算");
    check(f.harness.fighter(1).statusSlowLeft > 0.0f, "满层引爆附带减速");
    check(f.harness.fighter(1).statusSlowScale < 1.0f, "减速倍率来自 status.slowScale");
}

void testDetonateWaitsForPoison() {
    Fixture f(true);
    // 对手一直待在光环外：没有毒层，疫爆不该放（冷却保持 0）
    f.harness.moveFoe(Vec2{300.0f + 900.0f, 360.0f});
    f.harness.seconds(8.0f);
    check(f.harness.fighter(1).poisonStacks == 0, "前置：场上没有毒层");
    const std::vector<SkillState>& states = f.harness.match.skills(0).states();
    float detonateCd = -1.0f;
    for (const SkillState& state : states) {
        if (state.def != nullptr && state.def->id == "probe-detonate") {
            detonateCd = state.cooldownLeft;
        }
    }
    check(detonateCd >= 0.0f && detonateCd <= 0.05f, "没毒层时疫爆不进冷却（保持 0，等下一帧）");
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
    testStackCapIsStatusMax();
    testStackDotBurnsPerStack();
    testSelfRegrow();
    testOverflowCloud();
    testOverflowHarmsOnlyFoes();
    testDetonateFullStackSlow();
    testDetonateWaitsForPoison();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
