#pragma once

// 一局最多几个球。
//
// match 层里有几张「每个球一份」的定长表（Fighter、SkillSystem、TrailField 的来源表、Hazard 的
// inside 标记、Game 的朝向角/贴图），它们要放在能被 Hazard/Trail 头文件共用的地方，所以单独开这个
// 小头文件，不塞进 Match.hpp（Match.hpp 本身就 include Hazard.hpp 和 Trail.hpp，会成环）。
//
// 改这个数只影响上限：实际数量由 Match::fighterCount() 决定，2 球玩法一行代码都不用动。

namespace orbduel {

constexpr int kMaxFighters = 8;

// 贯穿光束最多切成几段直线（= 最多反射 kMaxBeamPoints-2 次）。渲染按这个长度存折线顶点，
// 所以数据里的 beam.segments 会被夹到这个上限。
constexpr int kMaxBeamPoints = 7;

} // namespace orbduel
