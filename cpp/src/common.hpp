/**
 * common.hpp — shared includes for the C++ port.
 *
 * Brings in raylib (window/input/2D/3D drawing), raymath (Vector3/Matrix math)
 * and the small set of standard headers the game systems use.
 */

#pragma once

#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"

#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

/** Convert a 0xRRGGBB (or 0xAARRGGBB with alpha in the low byte) hex color. */
constexpr Color ColorHex(unsigned int rgb, unsigned char alpha = 255) {
    return Color{
        static_cast<unsigned char>((rgb >> 16) & 0xFF),
        static_cast<unsigned char>((rgb >> 8) & 0xFF),
        static_cast<unsigned char>(rgb & 0xFF),
        alpha,
    };
}

/**
 * Robot body sections used for sectional health. Both torso halves count as
 * the single Torso section; destroying the torso or the head destroys the
 * robot. `None` marks hits on non-robot entities (parts, debris, level).
 */
enum class RobotPart {
    None = -1,
    Torso = 0,
    Head,
    ArmL,
    ArmR,
    LegL,
    LegR,
    Count,
};

inline constexpr int kRobotPartCount = static_cast<int>(RobotPart::Count);

/** Per-section health record for a robot. */
struct PartVitals {
    float health = 0.0f;
    float max = 0.0f;
    bool destroyed = false;
};

/**
 * Detection distance shared by the player HUD and the AI. Every AI perception
 * channel reaches exactly this far: the through-wall movement sensor (moving
 * robots only), direct line of sight, and gunshot hearing. The player's
 * minimap sensor frame shows the same range. It is independent of the AI's
 * search-wander radius (see AiTactics::kDefaultSearchRadius).
 */
constexpr float kSensorRange = 75.0f;            // world units (minimap & AI-vs-AI sensor)
constexpr float kPlayerDetectionRange = 125.0f;  // world units (AI detection of human players)
constexpr float kMovingThreshold = 0.5f;         // speed (u/s) that counts as moving
/** World distance scale: 1 world unit = 1 meter -> (units/s) * 3.6 = km/h. */
constexpr float kUnitsPerSecToKmh = 3.6f;

/**
 * Laser energy pool shared by every robot (see LaserSystem::fire): bolts cost
 * kLaserCostPerBolt each, the pool regenerates at kLaserEnergyRegen per second
 * with no delay, and kLaserEnergyMax caps it.
 */
constexpr float kLaserEnergyMax = 50.0f;
constexpr float kLaserCostPerBolt = 2.0f;
constexpr float kLaserEnergyRegen = 7.0f;

/** Command mode for the player-assembled SR2 ally built in the Basement Ally Factory. */
enum class AllyCommandMode {
    Docked = 0,          // Powered down & cradled inside Basement Ally Factory
    Follow,              // Following player & attacking player's target or nearby hostiles
    Sentry,              // Holding current position & firing at enemies in range
    ReturningToFactory,  // Navigating back to Basement Ally Factory to dock for part changes
};

/** Exposed reactor core type cracked open on head-destroyed robot wrecks. */
enum class ReactorChargeType : uint8_t {
    None = 0,
    Laser,    // Green reactor -> +30% / +60% laser weapon damage
    Rocket,   // Orange reactor -> +30% / +60% rocket & artillery damage
    Missile,  // Red reactor -> +30% / +60% homing missile damage
};

/** Per-robot active reactor power-charge state (shared by PlayerRobot & AIRobot). */
struct PowerChargeState {
    static constexpr float kChargeHoldTime = 3.0f;  // crouch hold duration (seconds)
    static constexpr float kBuffDuration = 60.0f;   // buff duration (seconds)
    static constexpr float kDamagePerTier = 0.30f;  // +30% Lv1, +60% Lv2
    static constexpr int kMaxTier = 2;

    int tier[3] = {0, 0, 0};            // [0]=Laser, [1]=Rocket, [2]=Missile (0..2)
    float timer[3] = {0.0f, 0.0f, 0.0f};

    bool charging = false;
    ReactorChargeType chargingType = ReactorChargeType::None;
    float chargeProgress = 0.0f;        // 0 .. kChargeHoldTime
    int chargingWreckIndex = -1;

    [[nodiscard]] static int indexFor(ReactorChargeType type) {
        switch (type) {
            case ReactorChargeType::Laser:   return 0;
            case ReactorChargeType::Rocket:  return 1;
            case ReactorChargeType::Missile: return 2;
            case ReactorChargeType::None:    break;
        }
        return -1;
    }

    void update(float dt) {
        if (dt <= 0.0f) return;
        for (int i = 0; i < 3; ++i) {
            if (tier[i] > 0) {
                timer[i] = std::max(0.0f, timer[i] - dt);
                if (timer[i] <= 0.0f) {
                    tier[i] = 0;
                    timer[i] = 0.0f;
                }
            }
        }
    }

    void grantCharge(ReactorChargeType type) {
        const int idx = indexFor(type);
        if (idx < 0) return;
        tier[idx] = std::min(kMaxTier, tier[idx] + 1);
        timer[idx] = kBuffDuration;
    }

    [[nodiscard]] int tierFor(ReactorChargeType type) const {
        const int idx = indexFor(type);
        return (idx >= 0) ? tier[idx] : 0;
    }

    [[nodiscard]] float remainingFor(ReactorChargeType type) const {
        const int idx = indexFor(type);
        return (idx >= 0) ? timer[idx] : 0.0f;
    }

    [[nodiscard]] float damageMultiplierFor(ReactorChargeType type) const {
        return 1.0f + kDamagePerTier * static_cast<float>(tierFor(type));
    }

    [[nodiscard]] float chargeFraction() const {
        return std::clamp(chargeProgress / kChargeHoldTime, 0.0f, 1.0f);
    }

    [[nodiscard]] bool hasAnyBuff() const {
        return tier[0] > 0 || tier[1] > 0 || tier[2] > 0;
    }

    void clearChannel() {
        charging = false;
        chargingType = ReactorChargeType::None;
        chargeProgress = 0.0f;
        chargingWreckIndex = -1;
    }

    void resetAll() {
        for (int i = 0; i < 3; ++i) {
            tier[i] = 0;
            timer[i] = 0.0f;
        }
        clearChannel();
    }
};
