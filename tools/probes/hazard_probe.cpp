// tools/probes/hazard_probe.cpp —— 验证 HazardSystem（ADR-023 / 033），源码进仓库、产物不进。
//
// 覆盖：到点生成 / 预警先于生效 / 区域内掉血 / 传送门落点与免疫 /
//       拾取物消失与回血 / 未实现 op 不炸 / 同 seed 位置一致 / 没配 hazards 时零影响 /
//       边刺贴墙生成与固定伤害 / 每局名额（maxPerMatch）用光即停 / kind 全关时名额作废 /
//       手动间隔（intervalSec）覆盖模板 interval、名额不限时一直刷
//
// 编译（不链 SDL，只编需要的那几个 .cpp）：
//   g++ -std=c++17 -Wall -Wextra -Iinclude tools/probes/hazard_probe.cpp ^
//       src/match/Hazard.cpp src/match/Match.cpp src/match/Meteor.cpp src/match/Skill.cpp ^
//       src/match/Zone.cpp src/match/StallGuard.cpp src/match/MatchRule.cpp src/match/Trail.cpp ^
//       src/physics/Arena.cpp src/physics/World.cpp src/physics/Collision.cpp ^
//       src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp -o tools/probes/hazard_probe.exe

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "orbduel/content/DataModel.hpp"
#include "orbduel/core/Event.hpp"
#include "orbduel/core/Rng.hpp"
#include "orbduel/match/Hazard.hpp"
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

struct Harness {
    EventBus events;
    Arena arena;
    World world;
    Match match;
    Rng rng{42};

    Harness() : world(events, arena), match(events, world, arena) {}

    void run(float seconds) {
        const int steps = static_cast<int>(seconds / kDt + 0.5f);
        for (int i = 0; i < steps; ++i) {
            match.update(kDt);
            world.step(kDt);
            arena.update(kDt);
            events.dispatch();
        }
    }
};

CharacterDef dummy() {
    CharacterDef def;
    def.id = "dummy";
    def.name.en = "Dummy";
    def.hitbox.radius = 20.0f;
    def.stats.mass = 1.0f;
    def.stats.restitution = 0.9f;
    def.stats.maxHp = 100.0f;
    def.stats.startSpeed = 100.0f;
    return def;
}

MapDef makeMap(const std::vector<HazardDef>& hazards) {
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
    // 一律不缩圈、不静默吸引：这些用例外面的变量越少越好
    map.shrink.firstAt = 999.0f;
    map.shrink.interval = 999.0f;
    map.shrink.lullTrigger = 999.0f;
    map.physics.damageScale = 0.0f;
    map.hazards = hazards;
    return map;
}

HazardDef zoneDef() {
    HazardDef def;
    def.kind = HazardKind::ZoneDamage;
    def.firstAt = 0.2f;
    def.warnTime = 0.3f;
    def.activeTime = 0.35f;
    def.radius = 130.0f;
    def.value = 20.0f;      // 砸中一次 20（不是每秒）
    def.push = 300.0f;
    def.minPlayerDist = 0.0f;
    return def;
}

HazardDef portalDef() {
    HazardDef def;
    def.kind = HazardKind::Portal;
    def.firstAt = 0.1f;
    def.warnTime = 0.1f;
    def.activeTime = 1.2f;
    def.radius = 80.0f;
    def.pairDist = 320.0f;
    def.minPlayerDist = 0.0f;
    def.portalGuard = 0.5f;
    return def;
}

HazardDef pickupDef(ModifierOp op, float value) {
    HazardDef def;
    def.kind = HazardKind::Pickup;
    def.firstAt = 0.1f;
    def.warnTime = 0.1f;
    def.activeTime = 2.0f;
    def.radius = 60.0f;
    def.value = value;
    def.op = op;
    def.minPlayerDist = 0.0f;
    return def;
}

} // namespace

// 探针不链 ContentLoader（它会把 nlohmann json 和 filesystem 拖进来），
// 但 Match.cpp 用到了 ContentPack::findSkill，这里补一个等价实现。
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
    const CharacterDef def = dummy();
    const ContentPack emptyPack;

    // ---- 1. 炮击区：先预警，落地砸一次（伤害 + 击退），之后不再持续掉血 ----
    {
        Harness h;
        const MapDef map = makeMap({zoneDef()});
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();

        h.run(0.25f);
        check(h.match.hazards().instances().size() == 1, "zone_damage 到点生成 1 个实例");
        if (!h.match.hazards().instances().empty()) {
            check(h.match.hazards().instances()[0].phase == HazardPhase::Warning,
                  "生成时先进入预警阶段");
        }

        const float hpBefore = h.match.fighter(0).hp;
        h.run(0.2f);   // 预警 0.3 s，还差一点
        check(h.match.fighter(0).hp == hpBefore, "预警期间不掉血");

        // 站在落点旁边（别正好在圆心，否则击退方向是随机的）
        const Vec2 center = h.match.hazards().instances()[0].pos;
        h.world.body(0)->pos = center + Vec2{40.0f, 0.0f};
        h.world.body(0)->vel = Vec2{0.0f, 0.0f};

        // 逐帧跑到落地那一步：撞墙之后速度会变，所以要在那一帧立刻断言
        Vec2 velAtBlast{};
        bool landed = false;
        for (int i = 0; i < 240 && !landed; ++i) {
            h.match.update(kDt);
            if (!h.match.hazards().instances().empty() &&
                h.match.hazards().instances()[0].fired) {
                velAtBlast = h.world.body(0)->vel;
                landed = true;
                break;
            }
            h.world.step(kDt);
            h.arena.update(kDt);
            h.events.dispatch();
        }
        check(landed, "炮击在预警结束后落地");
        const float lost = hpBefore - h.match.fighter(0).hp;
        check(std::fabs(lost - 20.0f) < 0.01f,
              "落地只结算一次 value=20（实测 " + std::to_string(lost) + "）");
        check(velAtBlast.x > 100.0f, "被从落点推开：击退速度 +X（实测 " +
                                         std::to_string(velAtBlast.x) + "）");

        const float hpAfter = h.match.fighter(0).hp;
        h.run(0.4f);
        check(h.match.fighter(0).hp == hpAfter, "落地之后不再持续掉血");
        check(h.match.fighter(1).hp == 100.0f, "区外的球不掉血");
    }

    // ---- 2. portal：踩入口从出口出来，且短时间内不会被弹回去 ----
    {
        Harness h;
        const MapDef map = makeMap({portalDef()});
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();

        h.run(0.2f);
        check(!h.match.hazards().instances().empty(), "portal 到点生成实例");
        if (!h.match.hazards().instances().empty()) {
            const HazardInstance inst = h.match.hazards().instances()[0];
            check(inst.hasPartner, "portal 有成对的出口");
            check(lengthOf(inst.partner - inst.pos) > 200.0f, "两个门离得够远");

            Body* body = h.world.body(0);
            body->pos = inst.pos;
            body->vel = Vec2{0.0f, 0.0f};
            h.run(2.0f * kDt);

            const float toExit = lengthOf(body->pos - inst.partner);
            check(toExit < 60.0f, "踩入口后出现在出口附近（实测 " +
                                      std::to_string(toExit) + " px）");
            check(h.arena.contains(h.world.body(0)->pos, h.world.body(0)->radius),
                  "落点在场地内");

            // 站在出口上、而且完全不动：免疫期过了也不能被弹回入口（靠「刚进来」判定）
            const Vec2 afterFirst = h.world.body(0)->pos;
            h.run(1.2f);
            check(lengthOf(h.world.body(0)->pos - afterFirst) < 120.0f,
                  "停在门口不动的球不会被两门来回弹");
        }
    }

    // ---- 3. pickup：拾取即消失，heal 生效 ----
    {
        Harness h;
        const MapDef map = makeMap({pickupDef(ModifierOp::Heal, 30.0f)});
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();

        h.match.applyDamage(h.match.fighter(0).bodyId, 50.0f, false);
        check(std::fabs(h.match.fighter(0).hp - 50.0f) < 0.01f, "前置：先把血打到 50");

        h.run(0.2f);
        check(!h.match.hazards().instances().empty(), "pickup 到点生成实例");
        if (!h.match.hazards().instances().empty()) {
            Body* body = h.world.body(0);
            body->pos = h.match.hazards().instances()[0].pos;
            body->vel = Vec2{0.0f, 0.0f};
            h.run(2.0f * kDt);

            check(std::fabs(h.match.fighter(0).hp - 80.0f) < 0.01f,
                  "heal 拾取回 30 血（实测 " + std::to_string(h.match.fighter(0).hp) + "）");
            check(h.match.hazards().instances().empty(), "拾取后实例消失（不会反复吃）");
        }
    }

    // ---- 4. pickup：没实现的 op 不炸、不改状态 ----
    {
        Harness h;
        const MapDef map = makeMap({pickupDef(ModifierOp::Lifesteal, 0.5f)});
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();

        h.run(0.2f);
        if (!h.match.hazards().instances().empty()) {
            Body* body = h.world.body(0);
            body->pos = h.match.hazards().instances()[0].pos;
            body->vel = Vec2{0.0f, 0.0f};
            h.run(2.0f * kDt);
        }
        check(std::fabs(h.match.fighter(0).hp - 100.0f) < 0.01f,
              "未实现的 pickup op 只提示不生效");
    }

    // ---- 5. 同 seed 位置一致（独立 Rng 必须可复现）----
    {
        std::vector<HazardDef> defs = {zoneDef(), pickupDef(ModifierOp::Heal, 10.0f)};
        defs[1].firstAt = 0.5f;

        Arena arena;
        arena.configure(Rect{0.0f, 0.0f, 1280.0f, 720.0f}, 1800.0f);
        HazardTarget targets[2];
        targets[0].pos = Vec2{300.0f, 360.0f};
        targets[0].radius = 20.0f;
        targets[0].alive = true;
        targets[1].pos = Vec2{980.0f, 360.0f};
        targets[1].radius = 20.0f;
        targets[1].alive = true;

        HazardSystem a;
        HazardSystem b;
        a.configure(defs);
        b.configure(defs);
        a.reset(7);
        b.reset(7);

        bool same = true;
        for (int i = 0; i < 240; ++i) {
            const float t = static_cast<float>(i) * kDt;
            a.update(kDt, t, arena, targets, 2);
            b.update(kDt, t, arena, targets, 2);
            if (a.instances().size() != b.instances().size()) {
                same = false;
                break;
            }
            for (std::size_t k = 0; k < a.instances().size(); ++k) {
                if (a.instances()[k].pos.x != b.instances()[k].pos.x ||
                    a.instances()[k].pos.y != b.instances()[k].pos.y) {
                    same = false;
                }
            }
        }
        check(same, "同 seed 两次运行生成的实例位置完全一致");
        check(!a.instances().empty(), "两次运行都真的生成了实例（不是空跑）");
    }

    // ---- 6. 没配 hazards 的地图：行为完全不变 ----
    {
        Harness h;
        const MapDef map = makeMap({});
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();
        h.run(3.0f);
        check(h.match.hazards().instances().empty(), "没有 hazards 时不生成任何实例");
        check(std::fabs(h.match.fighter(0).hp - 100.0f) < 0.01f, "没有 hazards 时血量不变");
    }

    // ---- 7. zone_slow（泥沼）：区域内速度掉得明显 ----
    {
        HazardDef mud;
        mud.kind = HazardKind::ZoneSlow;
        mud.firstAt = 0.2f;
        mud.warnTime = 0.2f;
        mud.activeTime = 3.0f;
        // 半径 150：场地上障碍不多，生成成功率高；球以 300 px/s 跑 0.4 s 也只走 ~100 px。
        mud.radius = 150.0f;
        mud.factor = 0.4f;
        mud.minPlayerDist = 0.0f;

        Harness h;
        const MapDef map = makeMap({mud});
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();
        h.run(0.25f);

        check(!h.match.hazards().instances().empty(), "zone_slow 到点生成实例");
        if (!h.match.hazards().instances().empty()) {
            Body* body = h.world.body(0);
            body->pos = h.match.hazards().instances()[0].pos;
            body->vel = Vec2{300.0f, 0.0f};
            h.run(0.4f);
            const float speed = lengthOf(h.world.body(0)->vel);
            check(speed < 260.0f, "0.4 s 后速度明显下降（实测 " + std::to_string(speed) + "）");
            check(speed > 60.0f, "泥沼不会把球粘死（还有 " + std::to_string(speed) + "）");
        }
    }

    // ---- 8. pickup cooldown_reset：主动技能冷却清零 ----
    {
        ContentPack pack;
        SkillDef skill;
        skill.id = "probe-dash";
        skill.name.en = "Probe";
        skill.trigger.kind = TriggerKind::Cooldown;
        skill.trigger.cooldown = 6.0f;
        ModifierDef mod;
        mod.op = ModifierOp::AddSpeed;
        mod.value = 60.0f;
        skill.modifiers.push_back(mod);
        pack.skills.push_back(skill);

        CharacterDef caster = def;
        caster.skills = {"probe-dash"};

        HazardDef cd;
        cd.kind = HazardKind::Pickup;
        cd.op = ModifierOp::CooldownReset;
        cd.firstAt = 0.1f;
        cd.warnTime = 0.1f;
        cd.activeTime = 3.0f;
        cd.radius = 60.0f;
        cd.value = 0.0f;
        cd.minPlayerDist = 0.0f;

        Harness h;
        const MapDef map = makeMap({cd});
        h.match.setup({&caster, &def}, map, pack, h.rng);
        h.match.start();
        h.run(0.6f);

        check(!h.match.skills(0).states().empty(), "探测角色挂上了主动技能");
        if (h.match.skills(0).states().empty()) {
            std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
            return g_fail == 0 ? 0 : 1;
        }

        const float before = h.match.skills(0).states()[0].cooldownLeft;
        check(before > 4.0f, "前置：冷却还在走（" + std::to_string(before) + "）");

        // 等拾取物生成，然后把球挪过去静置。冷却被清零之后，下一帧技能会立刻重放并把
        // 冷却重新设成 6 —— 所以「清零」只能在它变 0 的那一帧抓到。
        bool spawned = false;
        for (int i = 0; i < 60 && !spawned; ++i) {
            h.run(kDt);
            spawned = !h.match.hazards().instances().empty();
        }
        check(spawned, "cooldown_reset 拾取物生成了");

        bool sawZero = false;
        if (spawned) {
            Body* body = h.world.body(0);
            body->pos = h.match.hazards().instances()[0].pos;
            body->vel = Vec2{0.0f, 0.0f};
            for (int i = 0; i < 90; ++i) {
                h.run(kDt);
                if (h.match.skills(0).states()[0].cooldownLeft <= 0.0f) {
                    sawZero = true;
                    break;
                }
            }
        }
        check(sawZero, "拾取后冷却被清零（抓到归零那一帧）");
        h.run(2.0f * kDt);   // 再走两步：技能应当立刻重放，冷却重新开始
        check(h.match.skills(0).states()[0].cooldownLeft > 4.0f,
              "技能立刻重放，冷却重新开始走（" +
                  std::to_string(h.match.skills(0).states()[0].cooldownLeft) + "）");
    }

    // ---- 9. pickup bounce_boost：写到 Body 上，到点清零 ----
    {
        HazardDef sugar;
        sugar.kind = HazardKind::Pickup;
        sugar.op = ModifierOp::BounceBoost;
        sugar.firstAt = 0.1f;
        sugar.warnTime = 0.1f;
        sugar.activeTime = 3.0f;
        sugar.radius = 60.0f;
        sugar.value = 0.15f;
        sugar.duration = 1.0f;
        sugar.minPlayerDist = 0.0f;

        Harness h;
        const MapDef map = makeMap({sugar});
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();
        h.run(0.2f);

        if (!h.match.hazards().instances().empty()) {
            Body* body = h.world.body(0);
            body->pos = h.match.hazards().instances()[0].pos;
            body->vel = Vec2{0.0f, 0.0f};
            h.run(2.0f * kDt);
            check(h.world.body(0)->wallBounceBoost > 0.1f,
                  "反弹糖写进了 Body.wallBounceBoost（" +
                      std::to_string(h.world.body(0)->wallBounceBoost) + "）");
            h.run(1.4f);
            check(h.world.body(0)->wallBounceBoost < 0.001f, "糖到期后加成归零");
        }
    }

    // ---- 10. 压碎爆伤：范围内掉血、范围外不掉 ----
    {
        Harness h;
        MapDef map = makeMap({});
        map.crush.enabled = true;
        map.crush.radius = 150.0f;
        map.crush.damage = 40.0f;
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();

        // 0 号球放爆炸中心，1 号球放远处
        h.world.body(0)->pos = Vec2{300.0f, 360.0f};
        h.world.body(1)->pos = Vec2{1000.0f, 360.0f};

        Event crush;
        crush.type = EventType::ObstacleCrushed;
        crush.pos = Vec2{300.0f, 360.0f};
        h.match.onEvent(crush);

        check(std::fabs(h.match.fighter(0).hp - 60.0f) < 0.01f,
              "圆心处吃到满伤 40（实测剩 " + std::to_string(h.match.fighter(0).hp) + "）");
        check(std::fabs(h.match.fighter(1).hp - 100.0f) < 0.01f, "半径外的球不掉血");
    }

    // ---- 11. crush 关掉时没有伤害 ----
    {
        Harness h;
        MapDef map = makeMap({});
        map.crush.enabled = false;
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();
        h.world.body(0)->pos = Vec2{300.0f, 360.0f};

        Event crush;
        crush.type = EventType::ObstacleCrushed;
        crush.pos = Vec2{300.0f, 360.0f};
        h.match.onEvent(crush);
        check(std::fabs(h.match.fighter(0).hp - 100.0f) < 0.01f, "crush.enabled=false 时不掉血");
    }

    // ---- 12. 内容级开关 enabled=false ----
    {
        HazardDef off = zoneDef();
        off.enabled = false;

        Harness h;
        const MapDef map = makeMap({off});
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();
        h.run(3.0f);
        check(h.match.hazards().instances().empty(), "enabled=false 的事件不生成");
    }

    // ---- 13. 运行时按 kind 开关 ----
    {
        Harness h;
        const MapDef map = makeMap({zoneDef()});
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();
        check(h.match.hazards().kindEnabled(HazardKind::ZoneDamage), "默认按 kind 全开");
        h.match.hazards().setKindEnabled(HazardKind::ZoneDamage, false);
        h.run(3.0f);
        check(h.match.hazards().instances().empty(), "setKindEnabled(false) 后不再生成");
        check(std::fabs(h.match.fighter(0).hp - 100.0f) < 0.01f, "关掉之后也不掉血");
    }

    // ---- 14. launcher：踩上去速度被覆盖成板面方向；离开再进能再弹 ----
    {
        HazardDef launcher;
        launcher.kind = HazardKind::Launcher;
        launcher.firstAt = 0.1f;
        launcher.warnTime = 0.1f;
        launcher.activeTime = 5.0f;
        launcher.radius = 70.0f;
        launcher.speed = 700.0f;
        launcher.angle = 180.0f;   // 往 -X 弹
        launcher.hasAngle = true;
        launcher.minPlayerDist = 0.0f;

        Harness h;
        const MapDef map = makeMap({launcher});
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();
        h.run(0.25f);
        check(!h.match.hazards().instances().empty(), "launcher 到点生成实例");
        if (!h.match.hazards().instances().empty()) {
            const Vec2 board = h.match.hazards().instances()[0].pos;
            h.world.body(1)->pos = board;
            h.world.body(1)->vel = Vec2{0.0f, 0.0f};
            h.run(2.0f * kDt);
            check(h.world.body(1)->vel.x < -600.0f,
                  "踩上去被按 angle=180 弹飞（实测 vx=" +
                      std::to_string(h.world.body(1)->vel.x) + "）");

            // 先离开板（让 inside 复位），再放回来应该能再弹一次
            h.world.body(1)->pos = Vec2{1000.0f, 360.0f};
            h.run(kDt);
            h.world.body(1)->pos = board;
            h.world.body(1)->vel = Vec2{0.0f, 0.0f};
            h.run(2.0f * kDt);
            check(h.world.body(1)->vel.x < -600.0f, "离开后再踩能再弹一次");

            // 停在板上不动：inside 一直是 true，不该每帧重置速度
            h.world.body(1)->pos = board;
            h.world.body(1)->vel = Vec2{-200.0f, 0.0f};
            h.run(3.0f * kDt);
            check(h.world.body(1)->vel.x > -700.0f,
                  "停在板上不会被每帧反复弹（实测 vx=" +
                      std::to_string(h.world.body(1)->vel.x) + "）");
        }
    }

    // ---- 15. spike：贴墙生成，扎一次固定 5 点伤害然后消失 ----
    {
        HazardDef spike;
        spike.kind = HazardKind::Spike;
        spike.firstAt = 0.1f;
        spike.warnTime = 0.1f;
        spike.activeTime = 5.0f;
        spike.radius = 40.0f;
        spike.length = 150.0f;
        spike.value = 5.0f;
        spike.minPlayerDist = 0.0f;

        Harness h;
        const MapDef map = makeMap({spike});
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();
        h.run(0.25f);
        check(!h.match.hazards().instances().empty(), "spike 到点生成实例");
        if (!h.match.hazards().instances().empty()) {
            const HazardInstance inst = h.match.hazards().instances()[0];
            const Rect field = h.arena.bounds();
            const float nearest = std::min(std::min(inst.pos.x - field.left(),
                                                    field.right() - inst.pos.x),
                                           std::min(inst.pos.y - field.top(),
                                                    field.bottom() - inst.pos.y));
            check(nearest < spike.radius * 1.2f,
                  "spike 贴着场地边生成（离墙 " + std::to_string(nearest) + "）");
            check(lengthOf(inst.inward) > 0.9f, "spike 记下了刺尖朝向");

            const float hpBefore = h.match.fighter(0).hp;
            h.world.body(0)->pos = inst.pos;
            h.world.body(0)->vel = Vec2{0.0f, 0.0f};
            h.run(3.0f * kDt);
            check(std::fabs(h.match.fighter(0).hp - (hpBefore - 5.0f)) < 0.01f,
                  "踩到地刺固定扣 5 点（实测 " +
                      std::to_string(hpBefore - h.match.fighter(0).hp) + "）");
            check(h.match.hazards().instances().empty(), "扎一次后地刺消失");
        }
    }

    // ---- 16. 每局名额：maxPerMatch 到量就停 ----
    {
        HazardDef artillery = zoneDef();
        artillery.firstAt = 0.2f;
        artillery.interval = 5.0f;
        HazardDef candy = pickupDef(ModifierOp::Heal, 10.0f);
        candy.firstAt = 0.3f;
        candy.interval = 4.0f;

        Harness h;
        const MapDef map = makeMap({artillery, candy});
        HazardSettings settings;
        settings.maxPerMatch = 2;
        h.match.hazards().setSettings(settings);
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();
        check(h.match.hazards().spawnsLeft() == 2, "开局剩余名额 = 每局上限 2");
        h.run(30.0f);
        check(h.match.hazards().spawnsLeft() == 0,
              "跑满 30 s 后名额用光（剩 " + std::to_string(h.match.hazards().spawnsLeft()) + "）");
    }

    // ---- 17. 设置里全关：一个都不生成 ----
    {
        Harness h;
        const MapDef map = makeMap({zoneDef(), pickupDef(ModifierOp::Heal, 10.0f)});
        HazardSettings settings;
        settings.maxPerMatch = 3;
        for (std::size_t k = 0; k < kHazardKindCount; ++k) {
            settings.kindEnabled[k] = false;
        }
        h.match.hazards().setSettings(settings);
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();
        h.run(3.0f);
        check(h.match.hazards().instances().empty(), "kind 全关时一个实例都不生成");
        check(h.match.hazards().spawnsLeft() == 0, "全关时名额直接作废，不会空转");
    }

    // ---- 18. 手动间隔（intervalSec）：拍距由设置决定，不再看模板的 interval ----
    {
        HazardDef artillery = zoneDef();
        artillery.interval = 5.0f;   // 故意和手动间隔不同：设置必须盖过它

        Harness h;
        const MapDef map = makeMap({artillery});
        HazardSettings settings;
        settings.maxPerMatch = 3;
        settings.intervalSec = 10;
        h.match.hazards().setSettings(settings);
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();
        h.run(12.0f);
        check(h.match.hazards().spawnsLeft() == 1,
              "间隔 10 s：12 s 内只打掉 2 个名额（剩 " +
                  std::to_string(h.match.hazards().spawnsLeft()) + "）");
        h.run(11.0f);
        check(h.match.hazards().spawnsLeft() == 0, "间隔 10 s：23 s 时第 3 拍打完");
    }

    // ---- 19. 间隔 + 名额不限：整局一直刷，spawnsLeft 保持 -1 ----
    {
        Harness h;
        const MapDef map = makeMap({zoneDef()});
        HazardSettings settings;
        settings.maxPerMatch = 0;
        settings.intervalSec = 5;
        h.match.hazards().setSettings(settings);
        h.match.setup({&def, &def}, map, emptyPack, h.rng);
        h.match.start();
        h.run(16.0f);
        check(h.match.hazards().spawnsLeft() == -1, "间隔模式下名额不限时 spawnsLeft 仍是 -1");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
