// tools/probes/hazard_zone_probe.cpp —— 危险物（ADR-048）：石柱（障碍形态）+ 碎石带（区域形态）。
//
// 覆盖：崩地一次生成「中心石柱 + 外圈碎石带」/ 石柱真的进物理并挡球 /
//       撞 3 次碎 / 同时最多 maxAlive 个（超了拆最老）/ 缩圈后被删且不触发压碎爆伤 /
//       区域形态持续掉血 + 减速 / 区域对主人无害 / 撞边界墙剥落石柱
//
// 编译（不链 SDL）：
//   g++ -std=c++17 -Wall -Wextra -Iinclude tools/probes/hazard_zone_probe.cpp ^
//       src/match/Match.cpp src/match/Skill.cpp src/match/Meteor.cpp src/match/Trail.cpp ^
//       src/match/Zone.cpp src/match/Hazard.cpp src/match/StallGuard.cpp src/match/MatchRule.cpp ^
//       src/physics/Arena.cpp src/physics/World.cpp src/physics/Collision.cpp ^
//       src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp -o tools/probes/hazard_zone_probe.exe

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

HazardSpec pillarSpec() {
    HazardSpec spec;
    spec.solid = true;
    spec.radius = 22.0f;
    spec.life = 8.0f;
    spec.maxAlive = 3;
    spec.contactDamage = 6.0f;
    spec.hitsToBreak = 3;
    spec.group = 1;
    return spec;
}

HazardSpec debrisSpec() {
    HazardSpec spec;
    spec.solid = false;
    spec.radius = 100.0f;
    spec.life = 60.0f;
    spec.maxAlive = 2;
    spec.dps = 5.0f;
    spec.slowScale = 0.5f;
    spec.group = 2;
    return spec;
}

// 崩地 + 两种产物：windup = 0（当帧就砸），冷却 0.2 s 方便连续施放。
SkillDef slamSkill(float cooldown) {
    SkillDef skill;
    skill.id = "probe-slam";
    skill.name.en = "Probe Slam";
    skill.trigger.kind = TriggerKind::Cooldown;
    skill.trigger.cooldown = cooldown;
    skill.slam.enabled = true;
    skill.slam.windup = 0.0f;
    skill.slam.radius = 100.0f;
    skill.slam.damage = 0.0f;
    skill.slam.push = 0.0f;
    skill.slam.selfScale = 1.0f;
    skill.slam.selfScaleSeconds = 0.0f;
    skill.hazardOnCast.push_back(pillarSpec());
    skill.hazardOnCast.push_back(debrisSpec());
    return skill;
}

// 撞墙剥落：只有 hazardOnWall，没有别的效果。
SkillDef wallSkill() {
    SkillDef skill;
    skill.id = "probe-wall";
    skill.name.en = "Probe Wall";
    skill.trigger.kind = TriggerKind::Passive;
    skill.hazardOnWall.push_back(pillarSpec());
    return skill;
}

struct Harness {
    EventBus events;
    Arena arena;
    World world;
    Match match;
    Rng rng{13};
    MapDef map = makeMap();

    Harness() : world(events, arena), match(events, world, arena) {
        // 探针自己把物理事件转给 Match（游戏里由 Game 订阅）
        events.subscribe(EventType::WallBounce, [this](const Event& event) {
            match.onEvent(event);
        });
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
            world.step(kDt);
            arena.update(kDt);
            events.dispatch();
        }
    }
    // 只推进 Match、不跑物理：测区域伤害时球必须留在原地（否则会被碰撞推开）
    void matchStep(int steps) {
        for (int i = 0; i < steps; ++i) {
            match.update(kDt);
            events.dispatch();
        }
    }
    void seconds(float s) { step(static_cast<int>(s / kDt + 0.5f)); }
    void matchSeconds(float s) { matchStep(static_cast<int>(s / kDt + 0.5f)); }

    Body* body(int index) { return world.body(match.fighter(index).bodyId); }
    Fighter& fighter(int index) { return const_cast<Fighter&>(match.fighter(index)); }
};

struct Fixture {
    ContentPack pack;
    CharacterDef colossus;
    CharacterDef target;
    SkillDef slam;
    SkillDef wall;
    Harness harness;

    Fixture(float cooldown, bool withWall)
        : colossus(makeCharacter("probe-colossus", 34.0f, 400.0f,
                                 withWall ? std::vector<std::string>{"probe-slam", "probe-wall"}
                                          : std::vector<std::string>{"probe-slam"})),
          target(makeCharacter("probe-target", 26.0f, 400.0f, {})),
          slam(slamSkill(cooldown)),
          wall(wallSkill()) {
        pack.skills.push_back(slam);
        if (withWall) {
            pack.skills.push_back(wall);
        }
        harness.setup(pack, colossus, target);
    }
};

void testCastSpawnsPillarAndZone() {
    Fixture f(0.2f, false);
    f.harness.seconds(0.4f);
    check(f.harness.match.pillars().size() == 1, "崩地生成 1 根石柱");
    check(f.harness.match.fields().size() == 1, "崩地生成 1 片碎石带");

    int dynamicCount = 0;
    for (const Obstacle& obstacle : f.harness.arena.obstacles()) {
        if (obstacle.dynamic) {
            ++dynamicCount;
        }
    }
    check(dynamicCount == 1, "石柱真的进了物理障碍表（dynamic = true）");
    check(f.harness.match.pillars().front().hitsLeft == 3, "石柱能挨 3 次撞击");
}

void testPillarCapRemovesOldest() {
    Fixture f(0.2f, false);
    f.harness.seconds(2.0f);   // 0.2 / 0.45 / 0.7 / ... 连放多次
    check(f.harness.match.pillars().size() <= 3, "石柱同时最多 3 根（超了拆最老）");
    check(f.harness.match.fields().size() <= 2, "碎石带同时最多 2 片（超了拆最老）");
}

void testPillarBlocksAndBreaks() {
    Fixture f(5.0f, false);   // 冷却拉长：这 3 秒里只会有第 5 s 之前那一次崩地，不会重刷
    f.harness.seconds(5.4f);  // 首次施放在 trigger.cooldown 之后
    if (f.harness.match.pillars().empty()) {
        check(false, "前置：石柱已生成");
        return;
    }
    const Pillar pillar = f.harness.match.pillars().front();

    // 石柱挡路：把对手塞进柱子外侧再朝柱子推，物理必须把它推出来
    Body* foe = f.harness.body(1);
    foe->pos = pillar.pos + Vec2{pillar.radius + foe->radius - 2.0f, 0.0f};
    foe->vel = Vec2{-200.0f, 0.0f};
    f.harness.step(1);
    const float dist = lengthOf(foe->pos - pillar.pos);
    check(dist >= pillar.radius + foe->radius - 1.0f, "石柱挡球：球被物理挡在外面");

    // 撞 3 次碎：每步都重新压上去，靠 hitCd（0.2 s）拉开次数
    int guard = 0;
    while (!f.harness.match.pillars().empty() && guard < 400) {
        foe->pos = pillar.pos + Vec2{pillar.radius + foe->radius - 1.0f, 0.0f};
        foe->vel = Vec2{-240.0f, 0.0f};
        f.harness.step(1);
        ++guard;
    }
    check(f.harness.match.pillars().empty(), "石柱被撞满 3 次后碎裂");
    bool stillThere = false;
    for (const Obstacle& obstacle : f.harness.arena.obstacles()) {
        if (obstacle.id == pillar.obstacleId) {
            stillThere = true;
        }
    }
    check(!stillThere, "碎裂后 Arena 里的障碍也被删掉");
}

void testShrinkDeletesPillarSilently() {
    Fixture f(5.0f, false);
    f.harness.seconds(5.4f);
    check(!f.harness.match.pillars().empty(), "前置：石柱已生成");
    int crushedEvents = 0;
    f.harness.events.subscribe(EventType::ObstacleCrushed,
                               [&crushedEvents](const Event&) { ++crushedEvents; });
    f.harness.arena.setShrinkTarget(0.9f, 0.0f);
    f.harness.seconds(0.1f);
    check(f.harness.match.pillars().empty(), "缩圈把石柱围到场外时直接清掉");
    check(crushedEvents == 0, "临时障碍被缩圈吞掉不触发压碎爆伤事件");
}

void testZoneDamagesAndSlows() {
    Fixture f(5.0f, false);   // 只放一次：避免两片碎石带叠在一起把 DPS 翻倍
    f.harness.seconds(5.4f);
    if (f.harness.match.fields().empty()) {
        check(false, "前置：碎石带已生成");
        return;
    }
    const FieldZone zone = f.harness.match.fields().front();
    Body* foe = f.harness.body(1);
    foe->pos = zone.pos;
    foe->vel = Vec2{0.0f, 0.0f};
    const float hpBefore = f.harness.fighter(1).hp;
    f.harness.matchSeconds(0.5f);
    const float lost = hpBefore - f.harness.fighter(1).hp;
    check(std::fabs(lost - 2.5f) < 0.4f, "碎石带每秒 5 伤（0.5 s ≈ 2.5）");
    f.harness.matchStep(1);
    check(foe->speedScale < 1.0f, "碎石带给区域内对手减速");
}

void testZoneHarmlessToOwner() {
    Fixture f(5.0f, false);
    f.harness.seconds(5.4f);
    if (f.harness.match.fields().empty()) {
        check(false, "前置：碎石带已生成");
        return;
    }
    Body* self = f.harness.body(0);
    self->pos = f.harness.match.fields().front().pos;
    const float hpBefore = f.harness.fighter(0).hp;
    f.harness.matchSeconds(0.6f);
    check(std::fabs(f.harness.fighter(0).hp - hpBefore) < 0.01f, "区域形态对主人无害");
    check(self->speedScale >= 1.0f, "区域形态也不会减速主人");
}

void testWallBounceSpawnsPillar() {
    Fixture f(5.0f, true);   // 主动冷却拉到 5 s：这一局只测撞墙
    Body* self = f.harness.body(0);
    self->pos = Vec2{40.0f, 360.0f};
    self->vel = Vec2{-600.0f, 0.0f};
    const std::size_t before = f.harness.match.pillars().size();
    for (int i = 0; i < 120 && f.harness.match.pillars().size() == before; ++i) {
        f.harness.step(1);
    }
    check(f.harness.match.pillars().size() > before, "撞边界墙剥落一根石柱");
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
    testCastSpawnsPillarAndZone();
    testPillarCapRemovesOldest();
    testPillarBlocksAndBreaks();
    testShrinkDeletesPillarSilently();
    testZoneDamagesAndSlows();
    testZoneHarmlessToOwner();
    testWallBounceSpawnsPillar();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
