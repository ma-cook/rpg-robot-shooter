#include "rpg/SkillSystem.hpp"

#include <algorithm>
#include <cstdio>

namespace {
constexpr std::array<SkillDef, SkillSystem::kSkillCount> kSkillDefs = {{
    {SkillId::LegCircuits, "Leg Circuits",
     "Increase movement speed (+10% per point)", 50},
    {SkillId::ArmCircuits, "Arm Circuits",
     "Reduce hip arm sway (-10%) & boost aimed range (+10%)", 50},
    {SkillId::FuelOptimisation, "Fuel Optimisation",
     "Increase jump jet fuel capacity (+10% per point)", 50},
    {SkillId::DashFinesse, "Dash Finesse",
     "Increase dash recharge speed (+10% per point)", 50},
    {SkillId::EnergyCircuits, "Energy Circuits",
     "Increase energy recharge speed (+10% per point)", 50},
    {SkillId::EnergyBurst, "Energy Burst",
     "Increase weapon damage (+10% per point)", 50},
    {SkillId::LaserWeaponFinesse, "Laser Weapon Finesse",
     "Decrease laser energy cost (-10% per point)", 9},
    {SkillId::KineticWeaponFinesse, "Kinetic Weapon Finesse",
     "Decrease weapon loading time (-10% per point)", 9},
    {SkillId::BraceDefence, "Brace Defence",
     "Increase chassis health (+10% per point)", 50},
}};
}  // namespace

const SkillDef& SkillSystem::skillDef(SkillId id) {
    const int idx = std::clamp(static_cast<int>(id), 0, kSkillCount - 1);
    return kSkillDefs[static_cast<size_t>(idx)];
}

void SkillSystem::reset() {
    unspentPoints_ = 0;
    points_.fill(0);
}

void SkillSystem::addSkillPoints(int amount) {
    if (amount > 0) unspentPoints_ += amount;
}

bool SkillSystem::canInvest(SkillId id) const {
    const int idx = static_cast<int>(id);
    if (idx < 0 || idx >= kSkillCount) return false;
    return unspentPoints_ > 0 &&
           points_[static_cast<size_t>(idx)] < skillDef(id).maxPoints;
}

bool SkillSystem::investPoint(SkillId id) {
    if (!canInvest(id)) return false;
    const size_t idx = static_cast<size_t>(static_cast<int>(id));
    --unspentPoints_;
    ++points_[idx];
    return true;
}

void SkillSystem::restore(int unspentPoints, const std::array<int, kSkillCount>& points) {
    unspentPoints_ = std::max(0, unspentPoints);
    for (int i = 0; i < kSkillCount; ++i) {
        const int maxPts = skillDef(static_cast<SkillId>(i)).maxPoints;
        points_[static_cast<size_t>(i)] =
            std::clamp(points[static_cast<size_t>(i)], 0, maxPts);
    }
}

float SkillSystem::speedMultiplier() const {
    return 1.0f + kStepFraction * static_cast<float>(points(SkillId::LegCircuits));
}

float SkillSystem::armSwayMultiplier() const {
    return std::max(0.0f, 1.0f - kStepFraction * static_cast<float>(points(SkillId::ArmCircuits)));
}

float SkillSystem::aimedRangeMultiplier() const {
    return 1.0f + kStepFraction * static_cast<float>(points(SkillId::ArmCircuits));
}

float SkillSystem::jumpFuelMultiplier() const {
    return 1.0f + kStepFraction * static_cast<float>(points(SkillId::FuelOptimisation));
}

float SkillSystem::dashRegenMultiplier() const {
    return 1.0f + kStepFraction * static_cast<float>(points(SkillId::DashFinesse));
}

float SkillSystem::energyRegenMultiplier() const {
    return 1.0f + kStepFraction * static_cast<float>(points(SkillId::EnergyCircuits));
}

float SkillSystem::weaponDamageMultiplier() const {
    return 1.0f + kStepFraction * static_cast<float>(points(SkillId::EnergyBurst));
}

float SkillSystem::laserEnergyCostMultiplier() const {
    return std::max(0.10f,
                    1.0f - kStepFraction * static_cast<float>(points(SkillId::LaserWeaponFinesse)));
}

float SkillSystem::kineticReloadMultiplier() const {
    return std::max(0.10f,
                    1.0f - kStepFraction * static_cast<float>(points(SkillId::KineticWeaponFinesse)));
}

float SkillSystem::healthMultiplier() const {
    return 1.0f + kStepFraction * static_cast<float>(points(SkillId::BraceDefence));
}

std::string SkillSystem::formatBonus(SkillId id) const {
    const int pts = points(id);
    const int pct = pts * 10;
    char buf[64];
    switch (id) {
        case SkillId::LegCircuits:
            std::snprintf(buf, sizeof(buf), "+%d%% SPEED", pct);
            break;
        case SkillId::ArmCircuits: {
            const int swayRed = std::min(100, pct);
            std::snprintf(buf, sizeof(buf), "-%d%% SWAY  |  +%d%% AIM RNG", swayRed, pct);
            break;
        }
        case SkillId::FuelOptimisation:
            std::snprintf(buf, sizeof(buf), "+%d%% JUMP FUEL", pct);
            break;
        case SkillId::DashFinesse:
            std::snprintf(buf, sizeof(buf), "+%d%% DASH REGEN", pct);
            break;
        case SkillId::EnergyCircuits:
            std::snprintf(buf, sizeof(buf), "+%d%% ENERGY REGEN", pct);
            break;
        case SkillId::EnergyBurst:
            std::snprintf(buf, sizeof(buf), "+%d%% DAMAGE", pct);
            break;
        case SkillId::LaserWeaponFinesse:
            std::snprintf(buf, sizeof(buf), "-%d%% ENERGY COST", std::min(90, pct));
            break;
        case SkillId::KineticWeaponFinesse:
            std::snprintf(buf, sizeof(buf), "-%d%% LOAD TIME", std::min(90, pct));
            break;
        case SkillId::BraceDefence:
            std::snprintf(buf, sizeof(buf), "+%d%% HEALTH", pct);
            break;
        case SkillId::Count:
            buf[0] = '\0';
            break;
    }
    return std::string(buf);
}
