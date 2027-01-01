#pragma once

#include <algorithm>
#include <array>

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
    SR3 = 2,  // Heavy armored siege mech (+30% HP/shield, -30% speed/dash, dual shoulder missiles)
};

/** Selectable AI robot classes in Skirmish (Team & FFA) slots. */
enum class SkirmishRobotClass : int {
    SR1 = 0,
    SR2 = 1,
    Medium = 2,
    Large = 3,
    Titan = 4,
};

inline constexpr int kSkirmishRobotClassCount = 5;

[[nodiscard]] inline const char* skirmishRobotClassLabel(SkirmishRobotClass cls) {
    switch (cls) {
        case SkirmishRobotClass::SR1:    return "SR1";
        case SkirmishRobotClass::SR2:    return "SR2";
        case SkirmishRobotClass::Medium: return "MR2";
        case SkirmishRobotClass::Large:  return "LARGE";
        case SkirmishRobotClass::Titan:  return "TITAN";
    }
    return "SR2";
}

inline constexpr int kPlayerTeam = 0;
inline constexpr int kEnemyTeam = 1;
inline constexpr int kNeutralTeam = -1;
/** Skirmish configuration caps (7 FFA opponents; up to 6 Allied AI + 7 Enemy AI in Teams). */
inline constexpr int kMaxAiRobots = 7;
inline constexpr int kMaxTeamAlliedAi = 6;
inline constexpr int kMaxTeamEnemyAi = 7;
inline constexpr int kMaxSurvivalAiRobots = 52;  // 47 + MR1/MR3 North Base guards + 3 wasteland SR3 patrols

struct MatchConfig {
    MatchMode mode = MatchMode::Duel;
    int ffaAiCount = 3;
    int alliedAiCount = 1;
    int enemyAiCount = 2;
    int survivalAiCount = kMaxSurvivalAiRobots;
    StarterMech starterMech = StarterMech::SR2;

    std::array<SkirmishRobotClass, kMaxTeamAlliedAi> alliedClasses = {
        SkirmishRobotClass::SR2, SkirmishRobotClass::SR2, SkirmishRobotClass::SR2,
        SkirmishRobotClass::SR2, SkirmishRobotClass::SR2, SkirmishRobotClass::SR2,
    };
    std::array<SkirmishRobotClass, kMaxTeamEnemyAi> enemyClasses = {
        SkirmishRobotClass::SR2, SkirmishRobotClass::SR2, SkirmishRobotClass::SR2,
        SkirmishRobotClass::SR2, SkirmishRobotClass::SR2, SkirmishRobotClass::SR2,
        SkirmishRobotClass::SR2,
    };
    std::array<SkirmishRobotClass, kMaxAiRobots> ffaClasses = {
        SkirmishRobotClass::SR2, SkirmishRobotClass::SR2, SkirmishRobotClass::SR2,
        SkirmishRobotClass::SR2, SkirmishRobotClass::SR2, SkirmishRobotClass::SR2,
        SkirmishRobotClass::SR2,
    };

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
        result.enemyAiCount = std::clamp(result.enemyAiCount, 1, kMaxTeamEnemyAi);
        result.alliedAiCount = std::clamp(result.alliedAiCount, 0, kMaxTeamAlliedAi);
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

    [[nodiscard]] SkirmishRobotClass aiRobotType(int index) const {
        if (mode == MatchMode::Team) {
            if (index >= 0 && index < alliedAiCount && index < kMaxTeamAlliedAi) {
                return alliedClasses[static_cast<size_t>(index)];
            }
            const int enemyIdx = index - alliedAiCount;
            if (enemyIdx >= 0 && enemyIdx < enemyAiCount && enemyIdx < kMaxTeamEnemyAi) {
                return enemyClasses[static_cast<size_t>(enemyIdx)];
            }
            return SkirmishRobotClass::SR2;
        }
        if (mode == MatchMode::FFA) {
            if (index >= 0 && index < ffaAiCount && index < kMaxAiRobots) {
                return ffaClasses[static_cast<size_t>(index)];
            }
        }
        return SkirmishRobotClass::SR2;
    }

    [[nodiscard]] bool isTeamMode() const { return mode == MatchMode::Team; }
    [[nodiscard]] bool isFfa() const { return mode == MatchMode::FFA; }
    [[nodiscard]] bool isDuel() const { return mode == MatchMode::Duel; }
    [[nodiscard]] bool isSurvival() const { return mode == MatchMode::Survival; }
};
