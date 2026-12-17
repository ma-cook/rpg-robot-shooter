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

/** Per-section health record for a robot. */
struct PartVitals {
    float health = 0.0f;
    float max = 0.0f;
    bool destroyed = false;
};

/**
 * Sensor/awareness tuning shared by the player HUD and the AI: both read the
 * world at this range, and both only register robots that are moving.
 */
constexpr float kSensorRange = 150.0f;      // world units
constexpr float kMovingThreshold = 0.5f;    // speed (u/s) that counts as moving
