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
