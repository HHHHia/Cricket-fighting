// tools/probes/bestiary_probe.cpp —— 验证 ADR-040 的九个新原语（源码进仓库、产物不进）。
//
// 覆盖：虹吸（范围伤害 + 自回血）/ 血债（吸血 + 每窗口封顶）/ 护膜（挨打开盾 + 到点消失）/
//       崩地（前摇 → 范围伤害 + 击退 + 体型放大与还原）/ 贯穿光束（线段判定 + 路径灼烧带）/
//       布雷（上限 3 颗 / 只认对手 / 0.4 s 引信 / 连锁）/ 回旋镖（去程回程各一次 / 接回返 CD + 下一发加成 /
//       撞障碍消失）/ 腐蚀光环（每秒掉血 + 毒层 + 离场 2 s 清零）/ 疫爆（按层数结算）/
//       落雷（跟人 vs 钉点）/ 定罪（受到伤害 +20%）
//
// 编译（不链 SDL，只编需要的那几个 .cpp）：
//   g++ -std=c++17 -Wall -Wextra -Iinclude tools/probes/bestiary_probe.cpp ^
//       src/match/Match.cpp src/match/Skill.cpp src/match/Meteor.cpp src/match/Trail.cpp ^
//       src/match/Zone.cpp src/match/Hazard.cpp src/match/StallGuard.cpp src/match/MatchRule.cpp ^
//       src/physics/Arena.cpp src/physics/World.cpp src/physics/Collision.cpp ^
//       src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp -o tools/probes/bestiary_probe.exe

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
    map.physics.damageScale = 0.0f;    // 撞了不掉血：伤害只能来自技能
    map.physics.escapeSeconds = 0.0f;  // 关掉低速脱困，免得干扰速度断言
    return map;
}

SkillDef makeSkill(const std::string& id, TriggerKind kind, float cooldown) {
    SkillDef skill;
    skill.id = id;
    skill.name.en = id;
    skill.trigger.kind = kind;
    skill.trigger.cooldown = cooldown;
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

    Harness() : world(events, arena), match(events, world, arena) {}

    void setup(ContentPack& pack, CharacterDef& left, CharacterDef& right) {
        match.setup({&left, &right}, map, pack, rng);
        match.start();
        Body* a = world.body(match.fighter(0).bodyId);
        Body* b = world.body(match.fighter(1).bodyId);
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
    Fighter& fighterRef(int index) { return const_cast<Fighter&>(match.fighter(index)); }
};

// 一个用例：一个角色带若干技能，对手什么都不会；开局把主动性技能的冷却清零。
struct Case {
    ContentPack pack;
    CharacterDef me;
    CharacterDef foe;
    Harness harness;

    Case(std::vector<SkillDef> skills, float myHp = 300.0f, float foeHp = 400.0f,
         std::vector<ObstacleDef> obstacles = {})
        : me(makeCharacter("probe-me", 26.0f, myHp, {})),
          foe(makeCharacter("probe-foe", 24.0f, foeHp, {})) {
        for (SkillDef& skill : skills) {
            me.skills.push_back(skill.id);
            pack.skills.push_back(skill);
        }
        harness.map.obstacles = std::move(obstacles);
        harness.setup(pack, me, foe);
    }

    void resetCooldowns() { harness.match.skills(0).resetCooldowns(); }
};

// ---------------------------------------------------------------- 虹吸

void testSiphon() {
    SkillDef skill = makeSkill("probe-siphon", TriggerKind::Cooldown, 8.0f);
    skill.siphon.enabled = true;
    skill.siphon.radius = 200.0f;
    skill.siphon.damage = 16.0f;
    skill.siphon.selfHeal = 16.0f;

    Case c({skill});
    c.resetCooldowns();
    c.harness.body(1)->pos = Vec2{450.0f, 360.0f};  // 距离 150 < 200
    c.harness.fighterRef(0).hp = 200.0f;
    c.harness.step(1);

    check(std::fabs(c.harness.fighter(1).hp - (400.0f - 16.0f)) < 0.01f, "虹吸：200 px 内对手掉 16");
    check(std::fabs(c.harness.fighter(0).hp - (200.0f + 16.0f)) < 0.01f, "虹吸：自己回 16");

    Case far({skill});
    far.resetCooldowns();
    far.harness.body(1)->pos = Vec2{700.0f, 360.0f};  // 距离 400 > 200
    far.harness.step(1);
    check(std::fabs(far.harness.fighter(1).hp - 400.0f) < 0.01f, "虹吸：范围外不掉血");
}

// ---------------------------------------------------------------- 血债

void testLifesteal() {
    SkillDef skill = makeSkill("probe-blood-debt", TriggerKind::Passive, 0.0f);
    ModifierDef steal;
    steal.op = ModifierOp::Lifesteal;
    steal.value = 0.3f;
    steal.cap = 0.2f;
    steal.capWindow = 3.0f;
    skill.modifiers.push_back(steal);

    Case c({skill});
    c.harness.fighterRef(0).hp = 100.0f;
    c.harness.match.applyDamage(c.harness.fighter(1).bodyId, 100.0f, true,
                                 DamageSource::Skill, c.harness.fighter(0).bodyId);
    check(std::fabs(c.harness.fighter(0).hp - 130.0f) < 0.01f, "血债：造成 100 伤害回 30");

    c.harness.match.applyDamage(c.harness.fighter(1).bodyId, 100.0f, true,
                                 DamageSource::Skill, c.harness.fighter(0).bodyId);
    check(std::fabs(c.harness.fighter(0).hp - 160.0f) < 0.01f,
          "血债：窗口内最多回 20% 最大生命（第二次只补到 60）");
}

// ---------------------------------------------------------------- 护膜

void testMembrane() {
    SkillDef skill = makeSkill("probe-membrane", TriggerKind::OnHitBy, 6.0f);
    ModifierDef shield;
    shield.op = ModifierOp::Shield;
    shield.value = 40.0f;
    shield.duration = 4.0f;
    skill.modifiers.push_back(shield);

    Case c({skill});
    c.resetCooldowns();
    Event hit;
    hit.type = EventType::Hit;
    hit.a = c.harness.fighter(1).bodyId;  // 对手撞我
    hit.b = c.harness.fighter(0).bodyId;
    hit.value = 400.0f;
    c.harness.match.onEvent(hit);
    c.harness.step(1);  // 护盾在 Match::update 里从 pending 落地

    check(std::fabs(c.harness.fighter(0).shield - 40.0f) < 0.01f, "护膜：挨撞张开 40 点护盾");
    check(c.harness.fighter(0).shieldLeft > 3.9f, "护膜：护盾时限 4 秒");

    c.harness.match.applyDamage(c.harness.fighter(0).bodyId, 15.0f, false,
                                 DamageSource::Skill, c.harness.fighter(1).bodyId);
    check(std::fabs(c.harness.fighter(0).hp - 300.0f) < 0.01f, "护膜：护盾先吃伤害，HP 不掉");

    c.harness.seconds(4.1f);
    check(std::fabs(c.harness.fighter(0).shield) < 0.01f, "护膜：4 秒到点护盾消失");
}

// ---------------------------------------------------------------- 崩地

void testSlam() {
    SkillDef skill = makeSkill("probe-slam", TriggerKind::Cooldown, 9.0f);
    skill.slam.enabled = true;
    skill.slam.windup = 0.8f;
    skill.slam.radius = 180.0f;
    skill.slam.damage = 25.0f;
    skill.slam.push = 240.0f;
    skill.slam.selfScale = 1.5f;
    skill.slam.selfScaleSeconds = 2.0f;

    Case c({skill});
    c.resetCooldowns();
    c.harness.body(1)->pos = Vec2{450.0f, 360.0f};  // 距离 150 < 180
    c.harness.body(0)->vel = Vec2{300.0f, 0.0f};
    c.harness.step(1);
    check(lengthOf(c.harness.body(0)->vel) < 1.0f, "崩地：前摇期间速度清零");
    check(c.harness.fighter(1).hp > 399.0f, "崩地：前摇期间不结算伤害");

    c.harness.seconds(0.85f);
    check(std::fabs(c.harness.fighter(1).hp - (400.0f - 25.0f)) < 0.5f, "崩地：落地 25 伤害");
    check(lengthOf(c.harness.body(1)->vel) > 200.0f, "崩地：落地把人推开");
    check(std::fabs(c.harness.body(0)->radius - 39.0f) < 0.01f, "崩地：身体膨胀到 1.5 倍");
    c.harness.seconds(2.1f);
    check(std::fabs(c.harness.body(0)->radius - 26.0f) < 0.01f, "崩地：2 秒后体型还原");
}

// ---------------------------------------------------------------- 贯穿光束

void testBeam() {
    SkillDef skill = makeSkill("probe-beam", TriggerKind::Cooldown, 8.0f);
    skill.beam.enabled = true;
    skill.beam.windup = 1.2f;
    skill.beam.length = 900.0f;
    skill.beam.width = 36.0f;
    skill.beam.damage = 30.0f;
    skill.beam.push = 180.0f;
    skill.trail.enabled = true;
    skill.trail.radius = 20.0f;
    skill.trail.life = 1.5f;
    skill.trail.lifeMax = 1.5f;
    skill.trail.growthSeconds = 90.0f;
    skill.trail.spacing = 0.0f;
    skill.trail.maxPatches = 32;
    skill.trail.selfScale = 1.0f;
    skill.trail.foeScale = 1.0f;
    skill.trail.foeSpeedFloor = 0.0f;
    skill.trail.chillSeconds = 0.0f;
    skill.trail.frozenSeconds = 0.0f;
    skill.trail.dps = 5.0f;

    Case c({skill});
    c.resetCooldowns();
    c.harness.body(1)->pos = Vec2{700.0f, 360.0f};  // 正对光束
    c.harness.seconds(1.25f);

    check(std::fabs(c.harness.fighter(1).hp - (400.0f - 30.0f)) < 0.6f, "光束：线上对手吃 30");
    check(c.harness.body(1)->vel.x > 100.0f, "光束：沿光束方向推开");
    check(c.harness.match.trails().patches().size() > 10, "光束：路径留下灼烧带");

    // 超出射程就吃不到
    Case off({skill});
    off.resetCooldowns();
    off.harness.body(1)->pos = Vec2{1250.0f, 360.0f};  // 900 px 射程之外
    off.harness.seconds(1.25f);
    check(std::fabs(off.harness.fighter(1).hp - 400.0f) < 0.01f, "光束：线外不掉血");
}

// ---------------------------------------------------------------- 布雷

void testMines() {
    SkillDef skill = makeSkill("probe-mine", TriggerKind::Cooldown, 3.0f);
    skill.mine.enabled = true;
    skill.mine.maxAlive = 3;
    skill.mine.triggerRadius = 90.0f;
    skill.mine.fuse = 0.4f;
    skill.mine.blastRadius = 140.0f;
    skill.mine.damage = 35.0f;
    skill.mine.push = 200.0f;
    skill.mine.chainRadius = 120.0f;

    Case c({skill});
    c.resetCooldowns();
    c.harness.step(1);
    check(c.harness.match.mines().size() == 1, "布雷：放一次埋一颗");

    // 最多 3 颗：连放 4 次，第 4 次拆掉最老的那颗
    for (int i = 0; i < 3; ++i) {
        c.resetCooldowns();
        c.harness.step(1);
        c.harness.body(0)->pos.x += 30.0f;
    }
    check(c.harness.match.mines().size() == 3, "布雷：同时最多 3 颗");

    // 自己踩不炸：把自己放在雷上，走 1 秒
    c.harness.step(120);
    check(c.harness.match.mines().size() == 3, "布雷：自己踩上去不点火");

    // 对手踩进来：点火 → 0.4 s 后爆
    c.harness.body(1)->pos = c.harness.match.mines()[0].pos + Vec2{10.0f, 0.0f};
    const float hpBefore = c.harness.fighter(1).hp;
    c.harness.seconds(0.5f);
    check(c.harness.fighter(1).hp < hpBefore - 30.0f, "布雷：对手踩进来吃爆炸伤害");
    check(c.harness.match.mines().size() < 3, "布雷：爆炸后那颗消失");
}

void testMineChain() {
    SkillDef skill = makeSkill("probe-chain", TriggerKind::Cooldown, 3.0f);
    skill.mine.enabled = true;
    skill.mine.maxAlive = 3;
    skill.mine.triggerRadius = 90.0f;
    skill.mine.fuse = 0.4f;
    skill.mine.blastRadius = 140.0f;
    skill.mine.damage = 35.0f;
    skill.mine.push = 0.0f;
    skill.mine.chainRadius = 120.0f;

    Case c({skill});
    c.resetCooldowns();
    c.harness.step(1);
    c.resetCooldowns();
    c.harness.body(0)->pos.x += 100.0f;  // 两颗相距 100 < chainRadius 120
    c.harness.step(1);
    check(c.harness.match.mines().size() == 2, "连锁：埋下两颗");

    const float hpBefore = c.harness.fighter(1).hp;
    c.harness.body(1)->pos = c.harness.match.mines()[0].pos + Vec2{5.0f, 0.0f};
    c.harness.seconds(0.8f);
    check(c.harness.match.mines().empty(), "连锁：一颗炸了把另一颗也带走");
    check(c.harness.fighter(1).hp < hpBefore - 60.0f, "连锁：对手被两颗雷各结算一次");
}

// ---------------------------------------------------------------- 回旋镖

void testBoomerang() {
    SkillDef skill = makeSkill("probe-boomerang", TriggerKind::Cooldown, 7.0f);
    skill.boomerang.enabled = true;
    skill.boomerang.range = 500.0f;
    skill.boomerang.speed = 900.0f;
    skill.boomerang.radius = 18.0f;
    skill.boomerang.damage = 25.0f;
    skill.boomerang.catchBonus = 0.4f;
    skill.boomerang.catchRefund = 0.4f;

    Case c({skill});
    c.resetCooldowns();
    c.harness.body(1)->pos = Vec2{500.0f, 360.0f};  // 去程路上
    c.harness.step(1);
    check(c.harness.fighter(0).boomerangActive, "回旋镖：施放后起飞");

    // 去程命中一次就折返（不会被同一个目标吃两次）
    c.harness.seconds(0.3f);
    check(std::fabs(c.harness.fighter(1).hp - (400.0f - 25.0f)) < 0.6f, "回旋镖：去程 25 伤");

    // 飞完 500 px 再飞回来，自己接住
    c.harness.seconds(1.3f);
    check(!c.harness.fighter(0).boomerangActive, "回旋镖：飞回后消失");
    check(std::fabs(c.harness.fighter(0).boomerangBonus - 0.4f) < 0.01f,
          "回旋镖：自己接回，下一发 +40%");

    c.resetCooldowns();
    c.harness.body(1)->pos = Vec2{500.0f, 360.0f};
    c.harness.step(1);
    check(std::fabs(c.harness.fighter(0).boomerangShotBonus - 0.4f) < 0.01f,
          "回旋镖：加成在下一发生效");
    c.harness.seconds(0.3f);
    check(std::fabs(c.harness.fighter(1).hp - (375.0f - 35.0f)) < 0.8f,
          "回旋镖：加成后去程 35 伤");

    // 回程也能打：目标在去程不在线上，等镖折返后再挡到回程路径上
    Case back({skill});
    back.resetCooldowns();
    back.harness.body(1)->pos = Vec2{400.0f, 520.0f};  // 不在去程线上
    back.harness.step(1);
    back.harness.seconds(0.6f);                       // 镖已经飞到最远点并折返
    back.harness.body(1)->pos = Vec2{500.0f, 360.0f};  // 挡在回程路上
    back.harness.seconds(0.4f);
    check(std::fabs(back.harness.fighter(1).hp - (400.0f - 25.0f)) < 0.6f,
          "回旋镖：回程再 25 伤");
}

void testBoomerangBlocked() {
    SkillDef skill = makeSkill("probe-blocked", TriggerKind::Cooldown, 7.0f);
    skill.boomerang.enabled = true;
    skill.boomerang.range = 500.0f;
    skill.boomerang.speed = 900.0f;
    skill.boomerang.radius = 18.0f;
    skill.boomerang.damage = 25.0f;
    skill.boomerang.catchBonus = 0.4f;
    skill.boomerang.catchRefund = 0.4f;

    // 在去程正前方放一个障碍（必须在 setup 之前塞进去，arena 只读一次地图）
    ObstacleDef wall;
    wall.shape = "circle";
    wall.pos = Vec2{420.0f, 360.0f};
    wall.radius = 30.0f;

    Case c({skill}, 300.0f, 400.0f, std::vector<ObstacleDef>{wall});
    c.resetCooldowns();
    c.harness.step(1);
    c.harness.seconds(0.5f);
    check(!c.harness.fighter(0).boomerangActive, "回旋镖：撞到障碍直接消失");
    check(std::fabs(c.harness.fighter(1).hp - 400.0f) < 0.01f, "回旋镖：被挡掉不会伤到人");
    check(std::fabs(c.harness.fighter(0).boomerangBonus) < 0.01f, "回旋镖：被挡掉不给下一发加成");
}

// ---------------------------------------------------------------- 腐蚀光环 + 疫爆

void testAuraAndDetonate() {
    SkillDef aura = makeSkill("probe-aura", TriggerKind::Passive, 0.0f);
    aura.aura.enabled = true;
    aura.aura.radius = 200.0f;
    aura.aura.dps = 6.0f;
    aura.aura.stackInterval = 1.0f;
    aura.aura.stackMax = 4;
    aura.aura.stackClear = 2.0f;

    SkillDef burst = makeSkill("probe-detonate", TriggerKind::Cooldown, 10.0f);
    burst.detonate.enabled = true;
    burst.detonate.radius = 200.0f;
    burst.detonate.damagePerStack = 8.0f;
    burst.detonate.maxStacks = 4;

    Case c({aura, burst});
    c.harness.body(1)->pos = Vec2{420.0f, 360.0f};  // 距离 120 < 200
    c.harness.seconds(2.1f);
    check(c.harness.fighter(1).hp < 400.0f - 12.0f, "光环：范围内每秒掉 6");
    check(c.harness.fighter(1).poisonStacks >= 2, "光环：每秒叠一层毒");

    // 离开光环：2 秒后毒层清零
    c.harness.body(1)->pos = Vec2{900.0f, 360.0f};
    c.harness.seconds(2.1f);
    check(c.harness.fighter(1).poisonStacks == 0, "光环：离开 2 秒后毒层清空");

    // 重新叠 3~4 层再引爆
    c.harness.body(1)->pos = Vec2{420.0f, 360.0f};
    c.harness.seconds(3.1f);
    const float hpBeforeBurst = c.harness.fighter(1).hp;
    const int stacks = c.harness.fighter(1).poisonStacks;
    check(stacks >= 3 && stacks <= 4, "光环：3 秒叠 3~4 层（上限 4）");
    c.resetCooldowns();
    c.harness.step(1);
    const float expect = static_cast<float>(stacks) * 8.0f;
    check(c.harness.fighter(1).poisonStacks == 0, "疫爆：引爆后毒层清空");
    // 引爆那一步还会吃到光环的一跳伤害，所以只看「至少扣了这么多」
    check(c.harness.fighter(1).hp < hpBeforeBurst - expect, "疫爆：每层 8 伤");
}

// ---------------------------------------------------------------- 落雷

void testStrikeFollow() {
    SkillDef skill = makeSkill("probe-strike", TriggerKind::Passive, 0.0f);
    skill.strike.enabled = true;
    skill.strike.interval = 5.0f;
    skill.strike.warnTime = 0.8f;
    skill.strike.radius = 90.0f;
    skill.strike.damage = 28.0f;
    skill.strike.follow = true;

    Case c({skill});
    c.harness.seconds(5.1f);
    Vec2 pos{};
    float radius = 0.0f;
    float ratio = 0.0f;
    check(c.harness.match.strikeWarning(0, pos, radius, ratio), "落雷：5 秒后亮预警圈");
    check(std::fabs(radius - 90.0f) < 0.01f, "落雷：预警圈半径 90");

    c.harness.seconds(0.85f);
    check(std::fabs(c.harness.fighter(1).hp - (400.0f - 28.0f)) < 0.5f, "落雷：跟人，落地 28 伤");

    // follow = false：亮圈之后跑开就能躲
    SkillDef fixed = skill;
    fixed.id = "probe-strike-fixed";
    fixed.strike.follow = false;

    Case d({fixed});
    d.harness.seconds(5.1f);
    d.harness.body(1)->pos = Vec2{1000.0f, 360.0f};
    d.harness.seconds(0.85f);
    check(std::fabs(d.harness.fighter(1).hp - 400.0f) < 0.01f, "落雷（不跟人）：跑开就躲掉");
}

// ---------------------------------------------------------------- 定罪（主动款）

void testMark() {
    SkillDef skill = makeSkill("probe-mark", TriggerKind::Cooldown, 12.0f);
    skill.mark.enabled = true;
    skill.mark.seconds = 4.0f;
    skill.mark.damageScale = 1.2f;
    skill.mark.targets = 1;

    Case c({skill});
    c.resetCooldowns();
    c.harness.step(1);
    check(c.harness.fighter(1).markLeft > 3.9f, "定罪：标记 4 秒");
    check(c.harness.fighter(1).markBy == 0, "定罪：记下是谁标的（画连线用）");

    c.harness.match.applyDamage(c.harness.fighter(1).bodyId, 100.0f, true,
                                 DamageSource::Skill, c.harness.fighter(0).bodyId);
    check(std::fabs(c.harness.fighter(1).hp - (400.0f - 120.0f)) < 0.01f, "定罪：受到伤害 +20%");

    c.harness.seconds(4.1f);
    c.harness.match.applyDamage(c.harness.fighter(1).bodyId, 100.0f, true,
                                 DamageSource::Skill, c.harness.fighter(0).bodyId);
    check(std::fabs(c.harness.fighter(1).hp - (280.0f - 100.0f)) < 0.01f, "定罪：标记过期后恢复正常");
}

// ---------------------------------------------------------------- 定罪（被动款，ADR-045）

// 5 个球：审判 + 4 个对手。最近 3 个被永久标记，第 4 个不标；被标的人倒下就立刻补位。
void testCondemnPassive() {
    SkillDef skill = makeSkill("probe-condemn", TriggerKind::Passive, 0.0f);
    skill.mark.enabled = true;
    skill.mark.seconds = 0.0f;  // 0 = 不过期
    skill.mark.damageScale = 1.1f;
    skill.mark.targets = 3;
    skill.mark.slowScale = 0.7f;
    skill.mark.dealtScale = 0.7f;

    ContentPack pack;
    CharacterDef judge = makeCharacter("probe-judge", 24.0f, 300.0f, {skill.id});
    pack.skills.push_back(skill);
    CharacterDef f1 = makeCharacter("probe-f1", 22.0f, 300.0f, {});
    CharacterDef f2 = makeCharacter("probe-f2", 22.0f, 300.0f, {});
    CharacterDef f3 = makeCharacter("probe-f3", 22.0f, 300.0f, {});
    CharacterDef f4 = makeCharacter("probe-f4", 22.0f, 300.0f, {});

    Harness h;
    h.match.setup({&judge, &f1, &f2, &f3, &f4}, h.map, pack, h.rng);
    h.match.start();
    // 距离：100 / 200 / 300 / 400 / 500，按远近排 f1 < f2 < f3 < f4
    Body* judgeBody = h.world.body(h.match.fighter(0).bodyId);
    if (judgeBody != nullptr) {
        judgeBody->pos = Vec2{100.0f, 360.0f};
        judgeBody->vel = Vec2{0.0f, 0.0f};
    }
    for (int k = 0; k < 4; ++k) {
        Body* body = h.world.body(h.match.fighter(k + 1).bodyId);
        if (body != nullptr) {
            body->pos = Vec2{200.0f + 100.0f * static_cast<float>(k), 360.0f};
            body->vel = Vec2{0.0f, 0.0f};
        }
    }

    h.step(2);
    check(h.match.fighter(1).markLeft > 1.0f, "被动定罪：最近的对手被标");
    check(h.match.fighter(2).markLeft > 1.0f, "被动定罪：第 2 近也被标");
    check(h.match.fighter(3).markLeft > 1.0f, "被动定罪：第 3 近也被标");
    check(h.match.fighter(4).markLeft <= 0.0f, "被动定罪：第 4 近不标（上限 3 个）");
    check(h.match.fighter(1).markBy == 0, "被动定罪：记下标记者");

    check(std::fabs(h.world.body(h.match.fighter(1).bodyId)->speedScale - 0.7f) < 0.001f,
          "被动定罪：被标记者位移倍率 0.7");
    check(std::fabs(h.world.body(h.match.fighter(4).bodyId)->speedScale - 1.0f) < 0.001f,
          "被动定罪：没被标的速度不变");

    // 出伤减益：被标记者打审判只吃 70%
    const float hpBefore = h.match.fighter(0).hp;
    h.match.applyDamage(h.match.fighter(0).bodyId, 100.0f, true, DamageSource::Skill,
                        h.match.fighter(1).bodyId);
    check(std::fabs(hpBefore - h.match.fighter(0).hp - 70.0f) < 0.01f,
          "被动定罪：被标记者打审判 -30%");

    // 打第三方：既不在审判队里、也不被标 —— 照常满伤害
    const float thirdHp = h.match.fighter(4).hp;
    h.match.applyDamage(h.match.fighter(4).bodyId, 100.0f, true, DamageSource::Skill,
                        h.match.fighter(1).bodyId);
    check(std::fabs(thirdHp - h.match.fighter(4).hp - 100.0f) < 0.01f,
          "被动定罪：打第三方不打折");

    // 补位：杀掉 f1，第 4 近的 f4 立刻补上
    h.match.applyDamage(h.match.fighter(1).bodyId, 9999.0f, true, DamageSource::Skill,
                        h.match.fighter(0).bodyId);
    h.step(2);
    check(h.match.fighter(4).markLeft > 1.0f, "被动定罪：有人倒下，第 4 近自动补位");
    check(h.match.fighter(4).markBy == 0, "被动定罪：补位后标记者仍是审判");
}

// ---------------------------------------------------------------- 落雷（主动款，ADR-045）

void testStrikeActive() {
    SkillDef skill = makeSkill("probe-strike-active", TriggerKind::Cooldown, 6.0f);
    skill.strike.enabled = true;
    skill.strike.warnTime = 0.5f;
    skill.strike.radius = 90.0f;
    skill.strike.damage = 16.0f;
    skill.strike.follow = false;

    Case c({skill});
    Vec2 pos{};
    float radius = 0.0f;
    float ratio = 0.0f;
    c.harness.seconds(1.0f);
    check(!c.harness.match.strikeWarning(0, pos, radius, ratio),
          "落雷（主动）：冷却还没好，不亮圈");

    c.resetCooldowns();
    c.harness.step(1);
    check(c.harness.match.strikeWarning(0, pos, radius, ratio),
          "落雷（主动）：冷却好立刻亮圈");

    c.harness.seconds(0.55f);
    check(std::fabs(c.harness.fighter(1).hp - (400.0f - 16.0f)) < 0.5f,
          "落雷（主动）：预警结束砸 16");

    c.harness.step(1);
    check(!c.harness.match.strikeWarning(0, pos, radius, ratio),
          "落雷（主动）：砸完就收圈，等下一次冷却");
}

// ---------------------------------------------------------------- 被动地雷（ADR-044）

void testPassiveMine() {
    SkillDef skill = makeSkill("probe-mine-passive", TriggerKind::Passive, 5.0f);
    skill.mine.enabled = true;
    skill.mine.maxAlive = 2;
    skill.mine.triggerRadius = 30.0f;  // 对手在 400 px 外，不会引燃
    skill.mine.fuse = 0.4f;
    skill.mine.blastRadius = 60.0f;
    skill.mine.damage = 20.0f;
    skill.mine.push = 160.0f;
    skill.mine.chainRadius = 0.0f;

    Case c({skill});
    c.harness.seconds(5.1f);
    check(c.harness.match.mines().size() == 1, "被动地雷：5 秒自己埋下 1 颗（不需要施放）");
    c.harness.seconds(5.1f);
    check(c.harness.match.mines().size() == 2, "被动地雷：10 秒后 2 颗");
    c.harness.seconds(5.1f);
    check(c.harness.match.mines().size() == 2, "被动地雷：上限 2 颗（超了拆最老的）");
}

// ---------------------------------------------------------------- 导弹弹幕（ADR-044）

void testMissile() {
    SkillDef skill = makeSkill("probe-missile", TriggerKind::Cooldown, 25.0f);
    skill.missile.enabled = true;
    skill.missile.count = 1;
    skill.missile.spread = 0.0f;
    skill.missile.fallTime = 0.1f;
    skill.missile.radius = 60.0f;
    skill.missile.damage = 30.0f;
    skill.missile.selfDamageScale = 0.75f;
    skill.missile.areaRadius = 150.0f;
    skill.missile.center = MissileCenter::Foe;
    skill.missile.repelSpeed = 0.0f;  // 本用例只看伤害，先把弹墙关掉
    skill.missile.repelOnce = true;

    Case c({skill});
    c.resetCooldowns();
    c.harness.step(1);
    check(c.harness.match.missileZones().size() == 1, "导弹：施放后建立一道圈");
    const MissileZone zone = c.harness.match.missileZones()[0];
    check(std::fabs(zone.center.x - 700.0f) < 0.01f, "导弹：圈心在对手位置");
    check(c.harness.match.meteors().rocks().size() == 1, "导弹：一次排 1 枚");

    const Vec2 rockPos = c.harness.match.meteors().rocks()[0].pos;
    check(lengthOf(rockPos - zone.center) <= zone.radius + 0.01f, "导弹：落点在圈里");

    // 自己站到落点上：吃 75% 的自伤（30 × 0.75 = 22.5）
    c.harness.body(0)->pos = rockPos;
    c.harness.seconds(0.2f);
    check(std::fabs(c.harness.fighter(0).hp - (300.0f - 22.5f)) < 0.01f,
          "导弹：砸到自己按 75% 掉血（22.5）");

    // 对手站在落点上：吃满 30
    SkillDef foeCase = skill;
    foeCase.id = "probe-missile-foe";
    Case g({foeCase});
    g.resetCooldowns();
    g.harness.step(1);
    g.harness.body(1)->pos = g.harness.match.meteors().rocks()[0].pos;
    g.harness.seconds(0.2f);
    check(std::fabs(g.harness.fighter(1).hp - (400.0f - 30.0f)) < 0.01f, "导弹：对手站在落点吃 30");

    // 圈半径被场地短边夹住（1280×720 的场地，上限 ≈ 354）
    SkillDef big = skill;
    big.id = "probe-missile-big";
    big.missile.areaRadius = 5000.0f;
    Case e({big});
    e.resetCooldowns();
    e.harness.step(1);
    const float clamped = e.harness.match.missileZones()[0].radius;
    check(clamped > 300.0f && clamped < 400.0f, "导弹：圈半径不超过场地短边的一半");
}

void testMissileRepel() {
    SkillDef skill = makeSkill("probe-missile-repel", TriggerKind::Cooldown, 25.0f);
    skill.missile.enabled = true;
    skill.missile.count = 1;
    skill.missile.spread = 0.0f;
    skill.missile.fallTime = 5.0f;  // 落得很慢，本用例不关心伤害
    skill.missile.radius = 40.0f;
    skill.missile.damage = 10.0f;
    skill.missile.areaRadius = 150.0f;
    skill.missile.center = MissileCenter::Foe;
    skill.missile.repelSpeed = 700.0f;
    skill.missile.repelOnce = true;

    Case c({skill});
    c.resetCooldowns();
    c.harness.step(1);

    // 自己走进圈里（圈心在对手身上，距离 50 < 150）：第一次碰边界被弹开
    c.harness.body(0)->pos = Vec2{650.0f, 360.0f};
    c.harness.step(1);
    check(lengthOf(c.harness.body(0)->vel) > 600.0f, "导弹：第一次进圈被弹开（700 px/s）");
    check(c.harness.match.missileZones()[0].repelled, "导弹：记下已经弹过一次");

    // 再进一次：once = true，不再弹
    c.harness.body(0)->vel = Vec2{0.0f, 0.0f};
    c.harness.step(1);
    check(lengthOf(c.harness.body(0)->vel) < 1.0f, "导弹：只弹一次，第二次进圈不再弹");
}

// ---------------------------------------------------------------- 混沌碰撞（ADR-044）

void testChaos() {
    SkillDef skill = makeSkill("probe-chaos", TriggerKind::Passive, 0.0f);
    skill.chaos.enabled = true;
    skill.chaos.jitterDeg = 10.0f;
    skill.chaos.affectWall = true;
    skill.chaos.affectBall = false;

    Case c({skill});
    Body* me = c.harness.body(0);
    me->vel = Vec2{400.0f, 0.0f};

    Event wall;
    wall.type = EventType::WallBounce;
    wall.a = me->id;
    c.harness.match.onEvent(wall);
    check(std::fabs(lengthOf(me->vel) - 400.0f) < 0.5f, "混沌：只旋转方向，不改速度大小");
    const float deg = radToDeg(std::atan2(me->vel.y, me->vel.x));
    check(std::fabs(deg) <= 10.01f, "混沌：撞墙偏移不超过 ±10°");

    // affectBall = false：撞球那一路不扰动
    me->vel = Vec2{400.0f, 0.0f};
    Event hit;
    hit.type = EventType::Hit;
    hit.a = me->id;
    hit.b = c.harness.body(1)->id;
    hit.value = 400.0f;
    c.harness.match.onEvent(hit);
    check(std::fabs(me->vel.y) < 0.01f, "混沌：affectBall = false 时撞球不扰动");

    // 打开撞球那一路，同一事件应当改变方向
    skill.chaos.affectBall = true;
    Case d({skill});
    Body* other = d.harness.body(0);
    other->vel = Vec2{400.0f, 0.0f};
    Event hit2;
    hit2.type = EventType::Hit;
    hit2.a = other->id;
    hit2.b = d.harness.body(1)->id;
    hit2.value = 400.0f;
    d.harness.match.onEvent(hit2);
    check(std::fabs(lengthOf(other->vel) - 400.0f) < 0.5f, "混沌：撞球也保持速度大小");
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
    testSiphon();
    testLifesteal();
    testMembrane();
    testSlam();
    testBeam();
    testMines();
    testMineChain();
    testBoomerang();
    testBoomerangBlocked();
    testAuraAndDetonate();
    testStrikeFollow();
    testStrikeActive();
    testMark();
    testCondemnPassive();
    testPassiveMine();
    testMissile();
    testMissileRepel();
    testChaos();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
