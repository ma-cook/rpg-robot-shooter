/**
 * LaserShot — the argument shape handed to fire callbacks and passed to
 * LaserSystem::fire (the JS object literal { muzzleLeft, muzzleRight,
 * aimPoint, source }), extended with per-arm enable flags so destroyed arms
 * stop firing.
 */

#pragma once

#include <cstdint>

#include "common.hpp"
#include "core/DamageSystem.hpp"

enum class LaserWeaponKind : uint8_t {
    Handgun = 0,
    Rifle,
    Gatling
};

struct LaserShot {
    Vector3 muzzleLeft{};
    Vector3 muzzleRight{};
    Vector3 aimPoint{};
    Damageable* source = nullptr;
    bool fireLeft = true;           // false when the left arm is destroyed
    bool fireRight = true;          // false when the right arm is destroyed
    Vector3 muzzleShoulderLeft{};   // dorsal left laser cannon (Large class)
    Vector3 muzzleShoulderRight{};  // dorsal right laser cannon (Large class)
    bool fireShoulderLeft = false;  // true on 4-laser Large mechs
    bool fireShoulderRight = false; // true on 4-laser Large mechs
    float range = 200.0f;           // 200u for pistols, 350u for rifles
    float damage = 5.0f;            // 5 for pistols, 8 (+3) for rifles
    float energyCost = -1.0f;       // < 0 uses default kLaserCostPerBolt
    LaserWeaponKind weaponKind = LaserWeaponKind::Handgun;
    int powerChargeTier = 0;        // 0 = normal, 1 = Orange glow (+30%), 2 = Purple glow (+60%)
};
