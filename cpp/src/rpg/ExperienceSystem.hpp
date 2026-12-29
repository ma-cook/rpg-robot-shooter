/**
 * ExperienceSystem — RPG experience points and level progression (Levels 1-50)
 * for New Game (Survival) matches.
 *
 * Rewards for destroying enemy AI robots:
 *   - Small  (Standard): 25 EXP
 *   - Medium (Heavy):    35 EXP
 *   - Large  (Titan):    50 EXP
 *
 * Leveling curve (max level = 50):
 *   - Level 1 -> 2: 200 EXP
 *   - Level 2 -> 3: 500 EXP
 *   - Level L -> L+1 (k = L - 1): 200 + 250*k + 50*k*k
 *     (strictly increasing every level: 200, 500, 900, 1400, 2000, ... up to L50)
 */

#pragma once

#include "robot/RobotFactory.hpp"

class ExperienceSystem {
public:
    static constexpr int kMinLevel = 1;
    static constexpr int kMaxLevel = 50;

    static constexpr int kSmallRobotExp = 25;
    static constexpr int kMediumRobotExp = 35;
    static constexpr int kLargeRobotExp = 50;
    static constexpr int kTitanRobotExp = 120;

    struct GainResult {
        int expAwarded = 0;
        int levelsGained = 0;
        int newLevel = kMinLevel;
        bool reachedMaxLevel = false;
    };

    /** EXP awarded when destroying an enemy AI robot of `robotClass`. */
    [[nodiscard]] static int expForRobotClass(RobotClass robotClass);

    /**
     * EXP required to advance from `level` to `level + 1`.
     * Returns 0 when already at kMaxLevel (50).
     */
    [[nodiscard]] static int expRequiredForNextLevel(int level);

    /** Award `amount` EXP, applying level-ups (with carry-over) up to Level 50. */
    GainResult awardExp(int amount);

    /** Convenience wrapper for destroying an enemy AI robot. */
    GainResult awardForRobotKill(RobotClass robotClass);

    /**
     * Respawn death penalty: deduct `fraction` (default 20%) of the player's
     * current XP progress toward their next level (clamped at 0, never
     * demoting level). Returns the exact XP deducted.
     */
    int applyDeathPenalty(float fraction = 0.20f);

    void reset();
    void restore(int level, int currentExp, int totalExp);

    [[nodiscard]] int level() const { return level_; }
    [[nodiscard]] int currentExp() const { return currentExp_; }
    [[nodiscard]] int expToNextLevel() const { return expRequiredForNextLevel(level_); }
    [[nodiscard]] int totalExp() const { return totalExp_; }
    [[nodiscard]] bool isMaxLevel() const { return level_ >= kMaxLevel; }
    [[nodiscard]] float progressFraction() const;

private:
    int level_ = kMinLevel;
    int currentExp_ = 0;
    int totalExp_ = 0;
};
