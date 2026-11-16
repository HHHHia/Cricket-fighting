// tools/probes/beam_refract_probe.cpp —— 验证贯穿光束的折射 + 余晖搬进被动（ADR-046）。
// 源码进仓库、产物不进。
//
// 覆盖：Arena::raycast 打到四壁 / 矩形障碍 / 圆形障碍时的距离与法线 /
//       光束总长守恒（撞墙先拐弯，剩余长度接着走）/ 折线顶点数 /
//       同一目标被两段各打一次、第二段按 falloff 衰减 /
//       障碍挡光（segments = 1 时后面的人 0 伤，不再穿墙）/ 一段都不折时不铺多余痕迹 /
//       余晖在被动里照样铺（style = shard）/ 老数据（beam 自带 trail）回退也能铺
//
// 编译（不链 SDL；因为要用 ContentPack::findSkill 和 userMapsRoot，比别的探针多编两个 content 文件，
// 并加 -Ithird_party 找 nlohmann）：
//   g++ -std=c++17 -Wall -Wextra -Iinclude -Ithird_party tools/probes/beam_refract_probe.cpp ^
//       src/match/Match.cpp src/match/Skill.cpp src/match/Meteor.cpp src/match/Trail.cpp ^
//       src/match/Zone.cpp src/match/Hazard.cpp src/match/StallGuard.cpp src/match/MatchRule.cpp ^
//       src/content/ContentLoader.cpp src/content/MapWriter.cpp ^
//       src/physics/Arena.cpp src/physics/World.cpp src/physics/Collision.cpp ^
//       src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp -o tools/probes/beam_refract_probe.exe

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

void checkNear(float got, float want, float eps, const std::string& what) {
    const bool ok = std::fabs(got - want) <= eps;
    if (ok) {
        ++g_pass;
        std::printf("[ok   ] %s（%.2f）\n", what.c_str(), got);
    } else {
        ++g_fail;
        std::printf("[FAIL ] %s：期望 %.2f，实际 %.2f\n", what.c_str(), want, got);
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

MapDef makeMap(Vec2 size) {
    MapDef map;
    map.id = "probe";
    map.size = size;
    map.theme.wallThickness = 6.0f;
    map.shrink.firstAt = 999.0f;
    map.shrink.interval = 999.0f;
    map.shrink.lullTrigger = 999.0f;
    map.physics.damageScale = 0.0f;    // 撞了不掉血：所有伤害都只能来自光束 / 余晖
    map.physics.escapeSeconds = 0.0f;  // 关掉低速脱困，免得球自己走起来
    return map;
}

SkillDef beamSkill(int segments, float length, float damage, float falloff) {
    SkillDef skill;
    skill.id = "probe-beam";
    skill.name.en = "Probe Beam";
    skill.trigger.kind = TriggerKind::Cooldown;
    skill.trigger.cooldown = 8.0f;
    skill.beam.enabled = true;
    skill.beam.windup = 0.05f;  // 探针里把前摇压到最短，省得等 1.1 秒
    skill.beam.length = length;
    skill.beam.width = 36.0f;
    skill.beam.damage = damage;
    skill.beam.push = 0.0f;     // 不推：推了对手位置会变，位置断言就飘了
    skill.beam.segments = segments;
    skill.beam.falloff = falloff;
    return skill;
}

TrailDef afterglowTrail() {
    TrailDef trail;
    trail.enabled = true;
    trail.style = TrailStyle::Shard;
    trail.radius = 20.0f;
    trail.life = 1.5f;
    trail.lifeMax = 1.5f;
    trail.growthSeconds = 90.0f;
    trail.spacing = 0.0f;
    trail.maxPatches = 64;
    trail.selfScale = 1.0f;
    trail.foeScale = 1.0f;
    trail.chillSeconds = 0.0f;
    trail.dps = 5.0f;
    return trail;
}

SkillDef afterglowSkill() {
    SkillDef skill;
    skill.id = "probe-afterglow";
    skill.name.en = "Probe Afterglow";
    skill.trigger.kind = TriggerKind::Passive;
    skill.trail = afterglowTrail();
    return skill;
}

struct Harness {
    EventBus events;
    Arena arena;
    World world;
    Match match;
    Rng rng{2026};
    MapDef map = makeMap(Vec2{1280.0f, 720.0f});

    Harness() : world(events, arena), match(events, world, arena) {}

    void setup(ContentPack& pack, std::vector<CharacterDef*> chars) {
        std::vector<const CharacterDef*> defs;
        for (CharacterDef* c : chars) {
            defs.push_back(c);
        }
        match.setup(defs, map, pack, rng, {});
        match.start();
        // 技能挂上时是「冷却满」状态，探针不等 8 秒，全部清零
        for (int i = 0; i < match.fighterCount(); ++i) {
            match.skills(i).resetCooldowns();
        }
        for (int i = 0; i < match.fighterCount(); ++i) {
            Body* b = body(i);
            if (b == nullptr) {
                continue;
            }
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

    Body* body(int index) {
        if (index < 0 || index >= match.fighterCount()) {
            return nullptr;
        }
        return world.body(match.fighter(index).bodyId);
    }
    void place(int index, Vec2 pos) {
        Body* b = body(index);
        if (b != nullptr) {
            b->pos = pos;
            b->vel = Vec2{0.0f, 0.0f};
        }
    }
    float hp(int index) { return match.fighter(index).hp; }
};

// ---- 1. Arena::raycast 的基础几何（不依赖 Match）----
void testRaycast() {
    Arena arena;
    arena.configure(Rect{0.0f, 0.0f, 1280.0f, 720.0f}, 1800.0f);

    const RayHit right = arena.raycast(Vec2{100.0f, 360.0f}, Vec2{1.0f, 0.0f}, 2000.0f);
    check(right.hit && right.obstacleId == -1, "直射打到场地边界（obstacleId = -1）");
    checkNear(right.dist, 1180.0f, 0.5f, "右壁距离 = 1280 − 100");
    check(right.normal.x < -0.99f && std::fabs(right.normal.y) < 0.01f,
          "右壁法线指向场内（-1, 0）");

    Obstacle rectObstacle;
    rectObstacle.id = 7;
    rectObstacle.shape = ObstacleShape::Rect;
    rectObstacle.pos = Vec2{640.0f, 140.0f};
    rectObstacle.size = Vec2{260.0f, 24.0f};
    arena.addObstacle(rectObstacle);

    const RayHit bar = arena.raycast(Vec2{640.0f, 360.0f}, Vec2{0.0f, -1.0f}, 2000.0f);
    check(bar.hit && bar.obstacleId == 7, "打中矩形障碍并带回它的 id");
    checkNear(bar.dist, 208.0f, 0.5f, "矩形障碍：到 140+12 那条边的距离");
    check(std::fabs(bar.normal.y - 1.0f) < 0.01f, "矩形障碍法线朝入射一侧（0, 1）");

    Obstacle circleObstacle;
    circleObstacle.id = 9;
    circleObstacle.shape = ObstacleShape::Circle;
    circleObstacle.pos = Vec2{640.0f, 640.0f};
    circleObstacle.radius = 40.0f;
    arena.addObstacle(circleObstacle);

    const RayHit circle =
        arena.raycast(Vec2{640.0f, 400.0f}, Vec2{0.0f, 1.0f}, 2000.0f);
    check(circle.hit && circle.obstacleId == 9, "打中圆形障碍并带回它的 id");
    checkNear(circle.dist, 200.0f, 0.5f, "圆形障碍：400 → 600 的切点距离");
    check(std::fabs(circle.normal.y + 1.0f) < 0.01f, "圆形障碍法线朝向圆心外（0, -1）");

    const RayHit shortRay = arena.raycast(Vec2{100.0f, 360.0f}, Vec2{1.0f, 0.0f}, 100.0f);
    check(!shortRay.hit, "射程不够时返回未命中");
}

// ---- 2. 光束折线：总长守恒 + 反射点落在墙上 ----
void testPolylineAndTotalLength() {
    ContentPack pack;
    CharacterDef prism = makeCharacter("probe-prism", 20.0f, 200.0f, {"probe-beam"});
    CharacterDef prey = makeCharacter("probe-prey", 20.0f, 400.0f, {});
    SkillDef beam = beamSkill(3, 900.0f, 31.0f, 0.6f);
    pack.skills.push_back(beam);

    Harness h;
    h.setup(pack, {&prism, &prey});
    // 场地内边界 = map 尺寸各缩进一个墙厚（1280x720 → 6..1274）：球心放在 x=500 朝右打 900，
    // 先走 774 到右壁，再折回来走 126。
    h.place(0, Vec2{500.0f, 360.0f});
    h.place(1, Vec2{1200.0f, 360.0f});
    h.step(12);

    BeamTrailView view;
    const bool has = h.match.beamView(0, view);
    check(has, "出手后 beamView 有折线");
    if (has) {
        check(view.pointCount == 3, "3 段上限、只撞一次墙 → 3 个顶点");
        checkNear(view.points[0].x, 500.0f, 1.0f, "折线起点是球心");
        checkNear(view.points[1].x, 1274.0f, 1.0f, "第二个顶点贴在右壁（内边界）上");
        checkNear(view.points[2].x, 1148.0f, 1.5f, "第三段走完剩余长度（900 − 774）");
        float total = 0.0f;
        for (int i = 0; i + 1 < view.pointCount; ++i) {
            total += lengthOf(view.points[i + 1] - view.points[i]);
        }
        checkNear(total, 900.0f, 2.0f, "折线总长仍然等于 length（900）");
    }
}

// ---- 3. 同一目标被两段各打一次，第二段按 falloff 衰减 ----
void testFalloffOnSecondPiece() {
    ContentPack pack;
    CharacterDef prism = makeCharacter("probe-prism", 20.0f, 200.0f, {"probe-beam"});
    CharacterDef prey = makeCharacter("probe-prey", 20.0f, 400.0f, {});
    SkillDef beam = beamSkill(3, 900.0f, 31.0f, 0.6f);
    pack.skills.push_back(beam);

    Harness h;
    h.setup(pack, {&prism, &prey});
    h.place(0, Vec2{500.0f, 360.0f});
    h.place(1, Vec2{1200.0f, 360.0f});  // 第一段直击 + 折回来那一段又穿一次
    h.step(12);

    // 31 + 31×0.6 = 49.6
    checkNear(400.0f - h.hp(1), 49.6f, 0.6f, "同一次出手打两段：31 + 18.6");
}

// ---- 4. 障碍挡光：segments = 1 不再穿墙 ----
void testObstacleBlocksWhenNoRefraction() {
    ContentPack pack;
    CharacterDef prism = makeCharacter("probe-prism", 20.0f, 200.0f, {"probe-beam"});
    CharacterDef prey = makeCharacter("probe-prey", 20.0f, 400.0f, {});
    SkillDef beam = beamSkill(1, 400.0f, 31.0f, 0.6f);
    pack.skills.push_back(beam);

    Harness h;
    h.map = makeMap(Vec2{600.0f, 400.0f});
    ObstacleDef wall;
    wall.shape = "rect";
    wall.pos = Vec2{380.0f, 200.0f};
    wall.size = Vec2{40.0f, 240.0f};
    wall.restitution = 1.0f;
    h.map.obstacles.push_back(wall);
    h.setup(pack, {&prism, &prey});
    h.place(0, Vec2{220.0f, 200.0f});
    h.place(1, Vec2{520.0f, 200.0f});
    h.step(12);

    checkNear(400.0f - h.hp(1), 0.0f, 0.01f, "障碍后面的对手吃 0 伤（光束不再穿墙）");
    check(h.match.trails().patches().empty(), "这个技能没写 trail → 一块痕迹都不铺");
}

// ---- 5. 余晖在被动里：照样沿光束铺，且 style = shard ----
void testAfterglowFromPassive() {
    ContentPack pack;
    CharacterDef prism =
        makeCharacter("probe-prism", 20.0f, 200.0f, {"probe-beam", "probe-afterglow"});
    CharacterDef prey = makeCharacter("probe-prey", 20.0f, 400.0f, {});
    SkillDef beam = beamSkill(3, 900.0f, 31.0f, 0.6f);
    SkillDef afterglow = afterglowSkill();
    pack.skills.push_back(beam);
    pack.skills.push_back(afterglow);

    Harness h;
    h.setup(pack, {&prism, &prey});
    h.place(0, Vec2{500.0f, 360.0f});
    h.place(1, Vec2{1200.0f, 360.0f});
    h.step(12);

    const std::vector<TrailPatch>& patches = h.match.trails().patches();
    check(!patches.empty(), "余晖写在被动里，光束出手照样铺痕迹");
    bool shard = true;
    for (const TrailPatch& patch : patches) {
        if (patch.spec.style != TrailStyle::Shard) {
            shard = false;
        }
    }
    check(shard, "所有余晖碎片的 style 都是 shard（渲染会画菱形）");
    check(patches.size() <= 40, "一次 3 段光束铺的块数在上限内（≈ 900/30）");
}

// ---- 6. 老数据回退：beam 自己带 trail 也能铺 ----
void testLegacyTrailInBeamSkill() {
    ContentPack pack;
    CharacterDef prism = makeCharacter("probe-prism", 20.0f, 200.0f, {"probe-beam"});
    CharacterDef prey = makeCharacter("probe-prey", 20.0f, 400.0f, {});
    SkillDef beam = beamSkill(1, 900.0f, 31.0f, 0.6f);
    beam.trail = afterglowTrail();  // 老写法：beam + trail 写在一个技能里
    pack.skills.push_back(beam);

    Harness h;
    h.setup(pack, {&prism, &prey});
    h.place(0, Vec2{500.0f, 360.0f});
    h.place(1, Vec2{1200.0f, 360.0f});
    h.step(12);

    check(!h.match.trails().patches().empty(), "没有被动时退回主动自己的 trail（老内容包照样跑）");
}

} // namespace

int main() {
    testRaycast();
    testPolylineAndTotalLength();
    testFalloffOnSecondPiece();
    testObstacleBlocksWhenNoRefraction();
    testAfterglowFromPassive();
    testLegacyTrailInBeamSkill();

    std::printf("\n通过 %d / 失败 %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
