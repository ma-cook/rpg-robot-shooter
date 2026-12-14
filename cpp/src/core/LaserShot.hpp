/**
 * LaserShot — the argument shape handed to fire callbacks and passed to
 * LaserSystem::fire (the JS object literal { muzzleLeft, muzzleRight,
 * aimPoint, source }), extended with per-arm enable flags so destroyed arms
 * stop firing.
 */

#pragma once

#include "common.hpp"
#include "core/DamageSystem.hpp"

struct LaserShot {
    Vector3 muzzleLeft{};
    Vector3 muzzleRight{};
    Vector3 aimPoint{};
    Damageable* source = nullptr;
    bool fireLeft = true;   // false when the left arm is destroyed
    bool fireRight = true;  // false when the right arm is destroyed
};
