#include "rpg/ExperienceSystem.hpp"

#include <algorithm>

int ExperienceSystem::expForRobotClass(RobotClass robotClass) {
    switch (robotClass) {
        case RobotClass::ScoutSR1:  return kSmallRobotExp;
        case RobotClass::Standard:  return kSmallRobotExp;
        case RobotClass::SmallSR3:  return kSmallRobotExp + 5;
        case RobotClass::MediumMR1: return kMediumRobotExp;
        case RobotClass::Heavy:     return kMediumRobotExp;
        case RobotClass::MediumMR3: return kMediumRobotExp + 10;
        case RobotClass::Large:     return kLargeRobotExp;
        case RobotClass::Titan:     return kTitanRobotExp;
    }
    return kSmallRobotExp;
}

int ExperienceSystem::expRequiredForNextLevel(int level) {
    if (level < kMinLevel) level = kMinLevel;
    if (level >= kMaxLevel) return 0;
    const int k = level - 1;
    // L1->2: 200, L2->3: 500, L3->4: 900, L4->5: 1400, ... strictly increasing
    // every level all the way to L49->50 (127,400 EXP).
    return 200 + 250 * k + 50 * k * k;
}

ExperienceSystem::GainResult ExperienceSystem::awardExp(int amount) {
    GainResult res;
    res.newLevel = level_;
    if (amount <= 0) return res;

    if (level_ >= kMaxLevel) {
        res.reachedMaxLevel = true;
        return res;
    }

    res.expAwarded = amount;
    totalExp_ += amount;
    currentExp_ += amount;

    while (level_ < kMaxLevel) {
        const int needed = expRequiredForNextLevel(level_);
        if (needed <= 0 || currentExp_ < needed) break;
        currentExp_ -= needed;
        ++level_;
        ++res.levelsGained;
    }

    if (level_ >= kMaxLevel) {
        level_ = kMaxLevel;
        currentExp_ = 0;
        res.reachedMaxLevel = true;
    }
    res.newLevel = level_;
    return res;
}

ExperienceSystem::GainResult ExperienceSystem::awardForRobotKill(RobotClass robotClass) {
    return awardExp(expForRobotClass(robotClass));
}

int ExperienceSystem::applyDeathPenalty(float fraction) {
    if (fraction <= 0.0f || currentExp_ <= 0 || level_ >= kMaxLevel) return 0;
    const float clampedFrac = std::clamp(fraction, 0.0f, 1.0f);
    const int penalty = std::min(
        currentExp_,
        static_cast<int>(std::lround(static_cast<float>(currentExp_) * clampedFrac)));
    if (penalty <= 0) return 0;
    currentExp_ = std::max(0, currentExp_ - penalty);
    totalExp_ = std::max(0, totalExp_ - penalty);
    return penalty;
}

void ExperienceSystem::reset() {
    level_ = kMinLevel;
    currentExp_ = 0;
    totalExp_ = 0;
}

void ExperienceSystem::restore(int level, int currentExp, int totalExp) {
    level_ = std::clamp(level, kMinLevel, kMaxLevel);
    totalExp_ = std::max(0, totalExp);
    if (level_ >= kMaxLevel) {
        currentExp_ = 0;
    } else {
        const int needed = expRequiredForNextLevel(level_);
        currentExp_ = std::clamp(currentExp, 0, std::max(0, needed - 1));
    }
}

float ExperienceSystem::progressFraction() const {
    if (level_ >= kMaxLevel) return 1.0f;
    const int needed = expRequiredForNextLevel(level_);
    if (needed <= 0) return 1.0f;
    return std::clamp(static_cast<float>(currentExp_) / static_cast<float>(needed),
                      0.0f, 1.0f);
}
