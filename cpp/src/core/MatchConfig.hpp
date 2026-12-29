#pragma once

#include <algorithm>

enum class MatchMode {
    Duel,
    FFA,
    Team,
    Survival,
};

/** Selectable starting small mech chassis for New Game (Survival). */
enum class StarterMech {
    SR2 = 0,  // Original balanced small mech (dual pistols + shoulder rocket)
    SR1 = 1,  // Thinner agile recon scout (-30% HP/shield, +30% speed/dash/jumpjet, 2H pistol)
};

inline constexpr int kPlayerTeam = 0;
inline constexpr int kEnemyTeam = 1;
inline constexpr int kNeutralTeam = -1;
/** Skirmish configuration cap. The dedicated New Game mode has its own cap. */
inline constexpr int kMaxAiRobots = 7;
inline constexpr int kMaxSurvivalAiRobots = 45;  // 40 baseline + 5 extra SR1 recon scouts

struct MatchConfig {
    MatchMode mode = MatchMode::Duel;
    int ffaAiCount = 3;
    int alliedAiCount = 1;
    int enemyAiCount = 2;
    int survivalAiCount = kMaxSurvivalAiRobots;
    StarterMech starterMech = StarterMech::SR2;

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

    [[nodiscard]] static MatchConfig survival(int aiCount = kMaxSurvivalAiRobots,
                                              StarterMech starter = StarterMech::SR2) {
        MatchConfig config;
        config.mode = MatchMode::Survival;
        config.survivalAiCount = aiCount;
        config.starterMech = starter;
        return config.normalized();
    }

    [[nodiscard]] MatchConfig normalized() const {
        MatchConfig result = *this;
        result.ffaAiCount = std::clamp(result.ffaAiCount, 1, kMaxAiRobots);
        result.survivalAiCount =
            std::clamp(result.survivalAiCount, 1, kMaxSurvivalAiRobots);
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
            case MatchMode::Duel: return 4;  // heavy + small + 2 wandering large titans
            case MatchMode::FFA: return ffaAiCount;
            case MatchMode::Team: return alliedAiCount + enemyAiCount;
            case MatchMode::Survival: return survivalAiCount;
        }
        return 1;
    }

    [[nodiscard]] int aiTeam(int index) const {
        switch (mode) {
            case MatchMode::Duel: return kEnemyTeam;
            case MatchMode::FFA: return index + 1;
            case MatchMode::Team: return index < alliedAiCount ? kPlayerTeam : kEnemyTeam;
            case MatchMode::Survival: return kEnemyTeam;
        }
        return kEnemyTeam;
    }

    [[nodiscard]] bool isTeamMode() const { return mode == MatchMode::Team; }
    [[nodiscard]] bool isFfa() const { return mode == MatchMode::FFA; }
    [[nodiscard]] bool isDuel() const { return mode == MatchMode::Duel; }
    [[nodiscard]] bool isSurvival() const { return mode == MatchMode::Survival; }
};
