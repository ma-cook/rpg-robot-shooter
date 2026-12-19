#pragma once

#include <algorithm>

enum class MatchMode {
    Duel,
    FFA,
    Team,
};

inline constexpr int kPlayerTeam = 0;
inline constexpr int kEnemyTeam = 1;
inline constexpr int kNeutralTeam = -1;
inline constexpr int kMaxAiRobots = 7;

struct MatchConfig {
    MatchMode mode = MatchMode::Duel;
    int ffaAiCount = 3;
    int alliedAiCount = 1;
    int enemyAiCount = 2;

    [[nodiscard]] static MatchConfig duel() {
        MatchConfig config;
        config.mode = MatchMode::Duel;
        return config;
    }

    [[nodiscard]] static MatchConfig ffa(int aiCount) {
        MatchConfig config;
        config.mode = MatchMode::FFA;
        config.ffaAiCount = aiCount;
        return config.normalized();
    }

    [[nodiscard]] static MatchConfig team(int allies, int enemies) {
        MatchConfig config;
        config.mode = MatchMode::Team;
        config.alliedAiCount = allies;
        config.enemyAiCount = enemies;
        return config.normalized();
    }

    [[nodiscard]] MatchConfig normalized() const {
        MatchConfig result = *this;
        result.ffaAiCount = std::clamp(result.ffaAiCount, 1, kMaxAiRobots);
        result.enemyAiCount = std::clamp(result.enemyAiCount, 1, kMaxAiRobots);
        if (result.mode == MatchMode::Team) {
            result.alliedAiCount =
                std::clamp(result.alliedAiCount, 0, kMaxAiRobots - result.enemyAiCount);
        } else {
            result.alliedAiCount = std::clamp(result.alliedAiCount, 0, kMaxAiRobots);
        }
        return result;
    }

    [[nodiscard]] int aiCount() const {
        switch (mode) {
            case MatchMode::Duel: return 2;  // heavy bird robot + smaller robot
            case MatchMode::FFA: return ffaAiCount;
            case MatchMode::Team: return alliedAiCount + enemyAiCount;
        }
        return 1;
    }

    [[nodiscard]] int aiTeam(int index) const {
        switch (mode) {
            case MatchMode::Duel: return kEnemyTeam;
            case MatchMode::FFA: return index + 1;
            case MatchMode::Team: return index < alliedAiCount ? kPlayerTeam : kEnemyTeam;
        }
        return kEnemyTeam;
    }

    [[nodiscard]] bool isTeamMode() const { return mode == MatchMode::Team; }
    [[nodiscard]] bool isFfa() const { return mode == MatchMode::FFA; }
    [[nodiscard]] bool isDuel() const { return mode == MatchMode::Duel; }
};
