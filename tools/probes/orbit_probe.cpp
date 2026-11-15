// tools/probes/orbit_probe.cpp —— 验证天降火球（meteor）与环绕小球（orbit），ADR-034，源码进仓库、产物不进。
//
// 覆盖：火雨一次撒几颗 / 落点抽定后不追人 / 落地那一步从 rocks 移到 landed /
//       砸中对手扣血 / 砸中自己只回血且不超过上限 / 冷却按 trigger.cooldown /
//       小球开局 4 个、到点涨到 8 / 撞到对手扣血 + 推开 + 该槽位消失 / 到点补回 /
//       对手不在环上什么都不发生
//
// 编译（不链 SDL，只编需要的那几个 .cpp）：
//   g++ -std=c++17 -Wall -Wextra -Iinclude tools/probes/orbit_probe.cpp ^
//       src/match/Meteor.cpp src/match/Trail.cpp src/match/Match.cpp src/match/Skill.cpp ^
//       src/match/Zone.cpp src/match/Hazard.cpp src/match/StallGuard.cpp src/match/MatchRule.cpp ^
//       src/physics/Arena.cpp src/physics/World.cpp src/physics/Collision.cpp ^
//       src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp -o tools/probes/orbit_probe.exe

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

CharacterDef dummy(const std::string& id, float radius, float hp) {
    CharacterDef def;
    def.id = id;
    def.name.en = id;
    def.hitbox.radius = radius;
    def.stats.mass = 1.0f;
    def.stats.restitution = 0.9f;
    def.stats.maxHp = hp;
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
    map.physics.damageScale = 0.0f;    // 撞了不掉血，伤害只来自被测的原语
    map.physics.escapeSeconds = 0.0f;  // 关掉低速脱困，免得球被弹走
    return map;
}

// 只推进 Match，不跑物理：用例要自己摆位置，被物理改掉就没法断言了。
// 注意 map 必须活到 harness 销毁：Match 只存了它的指针（地图级参数每步都要读）。
struct Harness {
    EventBus events;
    Arena arena;
    World world;
    Match match;
    Rng rng{99};
    MapDef map = makeMap();
    int casts = 0;

    Harness() : world(events, arena), match(events, world, arena) {
        events.subscribe(EventType::SkillCast, [this](const Event&) { ++casts; });
    }

    void setup(const ContentPack& pack, CharacterDef& left, const CharacterDef& right) {
        match.setup({&left, &right}, map, pack, rng);
        match.start();
    }

    void step(int steps) {
        for (int i = 0; i < steps; ++i) {
            match.update(kDt);
            events.dispatch();
        }
    }
    void seconds(float s) { step(static_cast<int>(s / kDt + 0.5f)); }

    Body* body(int index) { return world.body(match.fighter(index).bodyId); }
};

// 一颗火球、无错开：位置能直接对上，才好断言「砸中 / 没砸中」
SkillDef singleMeteor(float cooldown) {
    SkillDef skill;
    skill.id = "probe-meteor";
    skill.name.en = "Probe Meteor";
    skill.trigger.kind = TriggerKind::Cooldown;
    skill.trigger.cooldown = cooldown;
    skill.meteor.enabled = true;
    skill.meteor.count = 1;
    skill.meteor.spread = 0.0f;
    skill.meteor.fallTime = 0.5f;
    skill.meteor.radius = 30.0f;
    skill.meteor.damage = 30.0f;
    skill.meteor.selfHeal = 12.0f;
    return skill;
}

SkillDef manyMeteor(int count) {
    SkillDef skill = singleMeteor(0.5f);
    skill.meteor.count = count;
    skill.meteor.spread = 2.4f;
    skill.meteor.radius = 110.0f;
    return skill;
}

SkillDef orbitSkill(int count, int countMax, float growthSeconds) {
    SkillDef skill;
    skill.id = "probe-orbit";
    skill.name.en = "Probe Orbit";
    skill.trigger.kind = TriggerKind::Passive;
    skill.orbit.enabled = true;
    skill.orbit.count = count;
    skill.orbit.countMax = countMax;
    skill.orbit.growthSeconds = growthSeconds;
    skill.orbit.radius = 46.0f;
    skill.orbit.orbRadius = 8.0f;
    skill.orbit.spinDeg = 120.0f;
    skill.orbit.damage = 14.0f;
    skill.orbit.push = 140.0f;
    skill.orbit.respawn = 2.5f;
    return skill;
}

void setup(Harness& h, const ContentPack& pack, CharacterDef& left, const CharacterDef& right) {
    h.setup(pack, left, right);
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
    const CharacterDef plain = dummy("plain", 20.0f, 400.0f);

    // ---- 1. 一次施放撒 count 颗，落点全在场地内 ----
    {
        ContentPack pack;
        pack.skills.push_back(manyMeteor(20));
        CharacterDef left = dummy("caster", 20.0f, 400.0f);
        left.skills = {"probe-meteor"};

        Harness h;
        setup(h, pack, left, plain);
        check(h.match.meteors().rocks().empty(), "开局场上没有火球");

        h.seconds(0.6f);
        const std::size_t count = h.match.meteors().rocks().size();
        check(count == 20, "施放一次排出 20 颗火球，实际 " + std::to_string(count));

        bool inside = true;
        for (const MeteorRock& rock : h.match.meteors().rocks()) {
            if (rock.pos.x < 0.0f || rock.pos.x > 1280.0f || rock.pos.y < 0.0f ||
                rock.pos.y > 720.0f) {
                inside = false;
            }
        }
        check(inside, "所有落点都落在场地内");
    }

    // ---- 2. 落点抽定之后不追人 ----
    {
        ContentPack pack;
        pack.skills.push_back(singleMeteor(0.5f));
        CharacterDef left = dummy("caster", 20.0f, 400.0f);
        left.skills = {"probe-meteor"};

        Harness h;
        setup(h, pack, left, plain);
        h.seconds(0.6f);
        check(h.match.meteors().rocks().size() == 1, "单发火雨排出 1 颗");

        const Vec2 before = h.match.meteors().rocks()[0].pos;
        h.body(1)->pos = Vec2{1200.0f, 80.0f};  // 把对手挪到场地另一头
        h.body(1)->vel = Vec2{0.0f, 0.0f};
        h.seconds(0.2f);                         // 还没落地

        const std::vector<MeteorRock>& after = h.match.meteors().rocks();
        check(after.size() == 1 && lengthOf(after[0].pos - before) < 0.01f,
              "对手跑开也不会改落点（火球不追人）");
    }

    // ---- 3. 砸中对手扣 damage，且落地后从 rocks 移到 landed ----
    {
        ContentPack pack;
        pack.skills.push_back(singleMeteor(0.5f));
        CharacterDef left = dummy("caster", 20.0f, 400.0f);
        left.skills = {"probe-meteor"};

        Harness h;
        setup(h, pack, left, plain);
        h.seconds(0.6f);  // 0.5 s 冷却 → 已经放出去了
        check(h.match.meteors().rocks().size() == 1, "单发火雨排出 1 颗");

        const Vec2 landing = h.match.meteors().rocks()[0].pos;
        h.body(1)->pos = landing;  // 对手站到落点上
        const float before = h.match.fighter(1).hp;

        // 推进到落地（下落 0.5 s，多给一点余量）
        bool sawLanded = false;
        for (int i = 0; i < 200; ++i) {
            h.step(1);
            if (!h.match.meteors().landed().empty()) {
                sawLanded = true;
                break;
            }
        }
        check(sawLanded, "落地那一步能在 landed() 里读到");
        check(h.match.meteors().rocks().empty(), "落地之后已从 rocks() 移除");

        const float diff = before - h.match.fighter(1).hp;
        check(std::fabs(diff - 30.0f) < 0.01f,
              "砸中对手扣 30 血，实际 " + std::to_string(diff));
    }

    // ---- 4. 砸中自己只回血、不扣血 ----
    {
        ContentPack pack;
        pack.skills.push_back(singleMeteor(0.5f));
        CharacterDef left = dummy("caster", 20.0f, 400.0f);
        left.skills = {"probe-meteor"};

        Harness h;
        setup(h, pack, left, plain);
        h.match.applyDamage(h.match.fighter(0).bodyId, 100.0f, false);
        check(std::fabs(h.match.fighter(0).hp - 300.0f) < 0.01f, "先扣 100 血做铺垫");

        h.seconds(0.6f);
        const Vec2 landing = h.match.meteors().rocks()[0].pos;
        h.body(0)->pos = landing;  // 自己站到落点上
        h.seconds(0.6f);

        const float hp = h.match.fighter(0).hp;
        check(std::fabs(hp - 312.0f) < 0.01f, "砸中自己回 12 血，实际 " + std::to_string(hp));
        check(h.match.fighter(1).hp == 400.0f, "对手没被这颗火球砸到");
    }

    // ---- 5. 冷却按 trigger.cooldown 走 ----
    {
        ContentPack pack;
        pack.skills.push_back(singleMeteor(3.0f));
        CharacterDef left = dummy("caster", 20.0f, 400.0f);
        left.skills = {"probe-meteor"};

        Harness h;
        setup(h, pack, left, plain);
        h.seconds(0.2f);
        check(h.casts == 0, "技能开局就在冷却里，0.2 s 还没放");
        h.seconds(3.0f);
        check(h.casts == 1, "3 s 冷却到点放第一次，实际 " + std::to_string(h.casts));
        h.seconds(2.0f);
        check(h.casts == 1, "过 2 s 还没到冷却，仍然 1 次");
        h.seconds(1.2f);
        check(h.casts == 2, "过 3 s 再放一次，实际 " + std::to_string(h.casts));
    }

    // ---- 6. 环绕小球：开局槽位数 / 随时间涨到上限 ----
    {
        ContentPack pack;
        pack.skills.push_back(orbitSkill(4, 8, 8.0f));
        CharacterDef left = dummy("orbiter", 20.0f, 400.0f);
        left.skills = {"probe-orbit"};

        Harness h;
        setup(h, pack, left, plain);
        check(h.match.fighter(0).orbitEnabled, "被动读进来了");
        check(h.match.fighter(0).orbCap == 4, "开局 4 个槽位，实际 " +
                                                  std::to_string(h.match.fighter(0).orbCap));
        h.seconds(4.0f);
        const int mid = h.match.fighter(0).orbCap;
        check(mid > 4 && mid < 8, "半程长到 5~7 个，实际 " + std::to_string(mid));
        h.seconds(4.5f);
        check(h.match.fighter(0).orbCap == 8, "8 s 长到 8 个，实际 " +
                                                  std::to_string(h.match.fighter(0).orbCap));
    }

    // ---- 7. 小球撞到对手：扣血 + 推开 + 该槽位消失 ----
    {
        ContentPack pack;
        pack.skills.push_back(orbitSkill(4, 4, 90.0f));
        CharacterDef left = dummy("orbiter", 20.0f, 400.0f);
        left.skills = {"probe-orbit"};

        Harness h;
        setup(h, pack, left, plain);
        Body* self = h.body(0);
        Body* foe = h.body(1);
        self->pos = Vec2{640.0f, 360.0f};
        self->vel = Vec2{0.0f, 0.0f};
        // 角度 0 的槽位就在正右方 46 px
        foe->pos = self->pos + Vec2{46.0f, 0.0f};
        foe->vel = Vec2{0.0f, 0.0f};

        const float hpBefore = h.match.fighter(1).hp;
        h.step(1);

        const float dealt = hpBefore - h.match.fighter(1).hp;
        check(std::fabs(dealt - 14.0f) < 0.01f, "小球撞到对手扣 14 血，实际 " +
                                                    std::to_string(dealt));
        // 方向取「从小球指向对手」的法线；小球每步转 1°，所以这里只断言大小
        const float pushed = lengthOf(foe->vel);
        check(std::fabs(pushed - 140.0f) < 1.5f,
              "沿法线推开 140，实际速度 " + std::to_string(pushed));
        check(h.match.fighter(0).orbSpent[0], "撞掉的那个槽位变成「已消耗」");
        check(!h.match.fighter(0).orbSpent[1], "其它槽位没被牵连");

        // 2.5 s 之后补回来
        foe->pos = Vec2{1200.0f, 80.0f};  // 挪开，免得补回来又立刻撞上
        h.seconds(1.5f);
        check(h.match.fighter(0).orbSpent[0], "1.5 s 还没补回");
        h.seconds(1.2f);
        check(!h.match.fighter(0).orbSpent[0], "2.5 s 之后补回同一个槽位");
    }

    // ---- 8. 对手不在环上：不掉血、不消耗 ----
    {
        ContentPack pack;
        pack.skills.push_back(orbitSkill(4, 4, 90.0f));
        CharacterDef left = dummy("orbiter", 20.0f, 400.0f);
        left.skills = {"probe-orbit"};

        Harness h;
        setup(h, pack, left, plain);
        h.body(0)->pos = Vec2{300.0f, 360.0f};
        h.body(1)->pos = Vec2{1000.0f, 360.0f};
        h.seconds(2.0f);

        bool untouched = h.match.fighter(1).hp == 400.0f;
        for (int slot = 0; slot < kMaxOrbitSlots; ++slot) {
            if (h.match.fighter(0).orbSpent[slot]) {
                untouched = false;
            }
        }
        check(untouched, "对手离得远时既不掉血也不消耗小球");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
