#include "orbduel/match/MatchRule.hpp"

#include <algorithm>

namespace orbduel {

void HpRule::reset() {
    totalDamage_ = 0.0f;
    environmentDamage_ = 0.0f;
    hitCount_ = 0;
}

void HpRule::onHit(int attackerId, int victimId, float damage) {
    (void)attackerId;
    (void)victimId;
    totalDamage_ += damage;
    ++hitCount_;
}

void HpRule::onEnvironmentDamage(int victimId, float amount) {
    (void)victimId;
    environmentDamage_ += amount;
}

MatchResult HpRule::evaluate(const std::vector<FightStatus>& fighters,
                             float elapsedSeconds) const {
    (void)elapsedSeconds;

    MatchResult result;
    int aliveIndex = -1;
    int aliveTeams = 0;
    int aliveTeamIds[8] = {};   // 一局最多 kMaxFighters = 8 个球，所以最多 8 支队
    for (std::size_t i = 0; i < fighters.size(); ++i) {
        const FightStatus& fighter = fighters[i];
        if (!fighter.alive || fighter.hp <= 0.0f) {
            continue;
        }
        if (aliveIndex < 0) {
            aliveIndex = static_cast<int>(i);
        }
        // 队伍数按「不同的 team」算：团队战里两个队友都活着，这一局照样该结束
        if (std::find(aliveTeamIds, aliveTeamIds + aliveTeams, fighter.team) ==
            aliveTeamIds + aliveTeams) {
            if (aliveTeams < 8) {
                aliveTeamIds[aliveTeams] = fighter.team;
                ++aliveTeams;
            }
        }
    }

    // 还剩两个以上的队：继续打
    if (aliveTeams > 1) {
        return result;
    }

    result.finished = true;
    if (aliveTeams == 1) {
        result.winnerId = fighters[static_cast<std::size_t>(aliveIndex)].id;
        result.reason = "hp_zero";
    } else {
        // 同一步全灭：没有赢家
        result.winnerId = -1;
        result.reason = "draw";
    }
    return result;
}

} // namespace orbduel
