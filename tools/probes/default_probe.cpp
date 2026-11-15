// tools/probes/default_probe.cpp —— 验证「所有地图默认继承 content/hazards/default.json」，
// 源码进仓库、产物不进（编译产物不进）。
//
// 编译（读 content/ 要 nlohmann，所以要 -Ithird_party）：
//   g++ -std=c++17 -Wall -Wextra -Iinclude -Ithird_party tools/probes/default_probe.cpp ^
//       src/content/ContentLoader.cpp src/content/MapWriter.cpp ^
//       src/match/Hazard.cpp src/match/Match.cpp src/match/Meteor.cpp src/match/Skill.cpp ^
//       src/match/Zone.cpp src/match/StallGuard.cpp src/match/MatchRule.cpp src/match/Trail.cpp ^
//       src/physics/Arena.cpp src/physics/World.cpp src/physics/Collision.cpp ^
//       src/core/Event.cpp src/core/Log.cpp src/core/Rng.cpp -o tools/probes/default_probe.exe

#include <cstdio>
#include <string>
#include <vector>

#include "orbduel/content/ContentLoader.hpp"

using namespace orbduel;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "[ok   ]" : "[FAIL ]", what.c_str());
    if (ok) {
        ++g_pass;
    } else {
        ++g_fail;
    }
}

int countKind(const std::vector<HazardDef>& list, HazardKind kind) {
    int n = 0;
    for (const HazardDef& def : list) {
        if (def.kind == kind) {
            ++n;
        }
    }
    return n;
}

} // namespace

int main() {
    ContentLoader loader("content");
    check(loader.loadAll(), "内容包加载成功");

    const ContentPack& pack = loader.pack();
    const MapDef* basic = pack.findMap("duel-basic");
    const MapDef* custom = pack.findMap("custom-1");

    check(basic != nullptr, "找到 duel-basic");
    check(custom != nullptr, "找到 custom-1");

    if (basic != nullptr) {
        check(basic->hazards.size() == 10,
              "duel-basic 没写 hazards，继承 10 条默认事件（实测 " +
                  std::to_string(basic->hazards.size()) + "）");
        check(countKind(basic->hazards, HazardKind::ZoneDamage) == 1, "继承到炮击区");
        check(countKind(basic->hazards, HazardKind::Launcher) == 2, "继承到两块弹射板");
        check(countKind(basic->hazards, HazardKind::Portal) == 1, "继承到传送门");

        int withAngle = 0;
        int withoutAngle = 0;
        for (const HazardDef& def : basic->hazards) {
            if (def.kind != HazardKind::Launcher) {
                continue;
            }
            if (def.hasAngle) {
                ++withAngle;
            } else {
                ++withoutAngle;
            }
        }
        check(withAngle == 1 && withoutAngle == 1,
              "一块板配了角度、一块没配（没配的朝场地中心）");
    }

    if (custom != nullptr) {
        check(custom->hazards.size() == 10, "custom-1 没有 hazards 字段，同样继承 10 条");
    }

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
