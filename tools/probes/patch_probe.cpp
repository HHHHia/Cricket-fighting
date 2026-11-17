// tools/probes/patch_probe.cpp —— 铺场（ADR-049）：地面刺。
//
// 覆盖：每 interval 秒在脚下钉一根 / 不限总量 / 对手踩上去掉血 + 减速 + 那根被碾掉 /
//       自己踩自己的刺不消、也不掉血
//
// 编译（不链 SDL）：
//   g++ -std=c++17 -Wall -Wextra -Iinclude tools/probes/patch_probe.cpp ^
//       src/match/Match.cpp src/match/Skill.cpp src/match/Meteor.cpp src/match/Trail.cpp ^
//       src/match/Zone.cpp src/match/Hazard.cpp src/match/StallGuard.cpp src/match/MatchRule.cpp ^
//       src/physics/Arena.cpp src/physics/World.cpp src/physics/Collision.cpp ^
//       src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp -o tools/probes/patch_probe.exe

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

// 地面刺：每 1 s 一根、半径 30、踩到 4 伤 + 减速、无寿命。
SkillDef patchSkill() {
    SkillDef skill;
    skill.id = "probe-patch";
    skill.name.en = "Probe Patch";
    skill.trigger.kind = TriggerKind::Passive;
    skill.patch.enabled = true;
    skill.patch.interval = 1.0f;
    skill.patch.radius = 30.0f;
    skill.patch.damage = 4.0f;
    skill.patch.slowScale = 0.5f;
    skill.patch.slowSeconds = 1.0f;
    return skill;
}

struct Harness {
    EventBus events;
    Arena arena;
    World world;
    Match match;
    Rng rng{17};
    MapDef map = makeMap();

    Harness() : world(events, arena), match(events, world, arena) {
        events.subscribe(EventType::Hit, [this](const Event& event) { match.onEvent(event); });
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
            match.update(kDt);
            events.dispatch();
        }
    }
    void seconds(float s) { step(static_cast<int>(s / kDt + 0.5f)); }

    Body* body(int index) { return world.body(match.fighter(index).bodyId); }
    Fighter& fighter(int index) { return const_cast<Fighter&>(match.fighter(index)); }
};

struct Fixture {
    ContentPack pack;
    CharacterDef urchin;
    CharacterDef target;
    SkillDef patch;
    Harness harness;

    Fixture()
        : urchin(makeCharacter("probe-urchin", 26.0f, 400.0f, {"probe-patch"})),
          target(makeCharacter("probe-target", 26.0f, 400.0f, {})),
          patch(patchSkill()) {
        pack.skills.push_back(patch);
        harness.setup(pack, urchin, target);
    }
};

void testDropsOnInterval() {
    Fixture f;
    f.harness.seconds(0.6f);
    check(f.harness.match.groundPatches().empty(), "不到 interval 不钉");
    f.harness.seconds(0.6f);   // 累计 1.2 s
    check(f.harness.match.groundPatches().size() == 1, "到 interval 钉下第一根");
    if (!f.harness.match.groundPatches().empty()) {
        const Vec2 pos = f.harness.match.groundPatches().front().pos;
        check(lengthOf(pos - f.harness.body(0)->pos) < 1.0f, "钉在自己脚下");
    }
}

void testNoTotalCap() {
    Fixture f;
    f.harness.seconds(4.2f);   // 每秒一根
    check(f.harness.match.groundPatches().size() >= 4, "不设总量上限：4 秒后至少 4 根");
}

void testFoeCrushesAndGetsSlowed() {
    Fixture f;
    f.harness.seconds(1.2f);
    if (f.harness.match.groundPatches().empty()) {
        check(false, "前置：地面刺已生成");
        return;
    }
    const GroundPatch patch = f.harness.match.groundPatches().front();
    Body* foe = f.harness.body(1);
    foe->pos = patch.pos;
    foe->vel = Vec2{0.0f, 0.0f};
    const float hpBefore = f.harness.fighter(1).hp;
    f.harness.step(1);
    check(std::fabs((hpBefore - f.harness.fighter(1).hp) - 4.0f) < 0.01f, "踩上去吃 4 伤");
    // 减速写进 statusSlow 通道，Body.speedScale 要到下一步的 updateMarks 才合成
    f.harness.step(1);
    check(foe->speedScale < 1.0f, "踩上去被减速");
    bool stillThere = false;
    for (const GroundPatch& left : f.harness.match.groundPatches()) {
        if (lengthOf(left.pos - patch.pos) < 0.5f) {
            stillThere = true;
        }
    }
    check(!stillThere, "对手碾过之后那一根消失");
}

void testOwnerDoesNotCrush() {
    Fixture f;
    f.harness.seconds(1.2f);
    if (f.harness.match.groundPatches().empty()) {
        check(false, "前置：地面刺已生成");
        return;
    }
    const float hpBefore = f.harness.fighter(0).hp;
    const std::size_t countBefore = f.harness.match.groundPatches().size();
    f.harness.seconds(0.5f);   // 自己一直站在自己的刺上
    check(f.harness.fighter(0).hp >= hpBefore - 0.01f, "自己踩自己的刺不掉血");
    check(f.harness.match.groundPatches().size() >= countBefore,
          "自己踩不消：刺只会按间隔继续变多");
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
    testDropsOnInterval();
    testNoTotalCap();
    testFoeCrushesAndGetsSlowed();
    testOwnerDoesNotCrush();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
