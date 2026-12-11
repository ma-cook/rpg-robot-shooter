/**
 * LaserSystem — instant-hit laser weapons for both robots.
 *
 * Port of src/weapons/LaserSystem.js. fire() spawns one glowing additive beam
 * per arm. Each beam starts at its muzzle's world position and travels toward
 * `aimPoint`. A ray test determines the endpoint: the first intersection
 * against the opposing robot's hit boxes, the arena obstacles (walls + boxes),
 * or any other registered damageable entity — BuildingFactory's building
 * pieces and DebrisSystem's rubble chunks both register themselves, so lasers
 * hit, damage and destroy individual pieces (and can shoot rubble out of the
 * air). If a live entity is hit, damageSystem.applyDamage(hit, 10, point) is
 * called per beam.
 *
 * Beams fade out over kBeamLifetime (0.12s) in update(dt). The JS beams faded
 * via material opacity; the port fades by shrinking the beam's radius, which
 * needs no per-beam materials and reads the same at 0.12s.
 *
 * Beam color is keyed off the source: the player robot shoots blue beams,
 * anything else (the AI robot) red.
 */

#pragma once

#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "core/LaserShot.hpp"
#include "world/Arena.hpp"

class LaserSystem {
public:
    /** Seconds a beam stays visible before being removed. */
    static constexpr float kBeamLifetime = 0.12f;
    /** Damage dealt per beam that hits the opposing robot. */
    static constexpr float kBeamDamage = 10.0f;
    /** Max raycast distance (arena is 100x100, so this always leaves the box). */
    static constexpr float kBeamRange = 200.0f;
    /** Beam visuals. */
    static constexpr float kBeamRadius = 0.035f;

    LaserSystem(DamageSystem& damageSystem, const Arena* arena);
    ~LaserSystem();

    LaserSystem(const LaserSystem&) = delete;
    LaserSystem& operator=(const LaserSystem&) = delete;

    /**
     * Fire one beam per arm. Each beam runs muzzle -> aimPoint, clipped to
     * the first obstacle or opposing-entity intersection.
     * @returns total damage actually dealt to the opposing robot
     */
    float fire(const LaserShot& shot);

    /** Advance beam fade-out. Call once per frame. */
    void update(float dt);

    /** Draw live beams (call inside BeginMode3D, after scene geometry). */
    void draw() const;

private:
    struct Beam {
        Vector3 origin{};
        Vector3 end{};
        bool fromPlayer = false;
        float age = 0.0f;
    };

    /**
     * Spawn a single beam from `muzzle` toward `aimPoint` and resolve its hit.
     * @returns damage dealt by this beam (0 or kBeamDamage)
     */
    float fireBeam(const Vector3& muzzle, const Vector3& aimPoint, const Damageable* source);

    DamageSystem& damageSystem_;
    const Arena* arena_;
    std::vector<Beam> beams_;

    /** Shared +Y unit cylinder stretched per beam (radius scale x/z, length y). */
    Mesh cylinder_{};
    Material playerBeamMaterial_{};
    Material aiBeamMaterial_{};
};
