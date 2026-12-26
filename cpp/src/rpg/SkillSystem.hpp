/**
 * SkillSystem — RPG pilot/mech skill allocation (9 skills, 5 skill points
 * awarded per level-up, +/-10% effect per point).
 */

#pragma once

#include <array>
#include <string>

enum class SkillId {
    LegCircuits = 0,          // +10% movement speed
    ArmCircuits,              // -10% hip arm sway, +10% aimed weapon range
    FuelOptimisation,         // +10% jump jet fuel capacity
    DashFinesse,              // +10% dash regen speed
    EnergyCircuits,           // +10% energy regen speed
    EnergyBurst,              // +10% weapon damage
    LaserWeaponFinesse,       // -10% laser energy cost
    KineticWeaponFinesse,     // -10% kinetic / rocket loading time
    BraceDefence,             // +10% part & chassis health
    Count
};

struct SkillDef {
    SkillId id = SkillId::LegCircuits;
    const char* name = "";
    const char* description = "";
    int maxPoints = 50;
};

class SkillSystem {
public:
    static constexpr int kSkillCount = static_cast<int>(SkillId::Count);
    static constexpr int kPointsPerLevel = 5;
    static constexpr float kStepFraction = 0.10f;

    [[nodiscard]] static const SkillDef& skillDef(SkillId id);

    void reset();
    void addSkillPoints(int amount);

    /** Spend 1 unspent point on `id`. Returns true on success. */
    bool investPoint(SkillId id);

    void restore(int unspentPoints, const std::array<int, kSkillCount>& points);

    [[nodiscard]] int unspentPoints() const { return unspentPoints_; }
    [[nodiscard]] int points(SkillId id) const {
        const int idx = static_cast<int>(id);
        return (idx >= 0 && idx < kSkillCount) ? points_[static_cast<size_t>(idx)] : 0;
    }
    [[nodiscard]] const std::array<int, kSkillCount>& allPoints() const { return points_; }
    [[nodiscard]] bool canInvest(SkillId id) const;

    // --- Effective gameplay multipliers (+/-10% per invested point) ---
    [[nodiscard]] float speedMultiplier() const;
    [[nodiscard]] float armSwayMultiplier() const;
    [[nodiscard]] float aimedRangeMultiplier() const;
    [[nodiscard]] float jumpFuelMultiplier() const;
    [[nodiscard]] float dashRegenMultiplier() const;
    [[nodiscard]] float energyRegenMultiplier() const;
    [[nodiscard]] float weaponDamageMultiplier() const;
    [[nodiscard]] float laserEnergyCostMultiplier() const;
    [[nodiscard]] float kineticReloadMultiplier() const;
    [[nodiscard]] float healthMultiplier() const;

    /** Short live bonus readout string for the Skills UI row. */
    [[nodiscard]] std::string formatBonus(SkillId id) const;

private:
    int unspentPoints_ = 0;
    std::array<int, kSkillCount> points_{};
};
