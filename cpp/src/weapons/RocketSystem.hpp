/**
 * RocketSystem — the player's shoulder-mounted rocket pod.
 *
 * Right-click launches a rocket from the shoulder pod straight along the aim
 * direction. The rocket cruises at constant speed for kCruiseDistance units
 * (motor burn), then burns out: drag bleeds momentum and gravity pulls it
 * down, so it arcs into the ground. Any contact — robot, building piece,
 * boundary wall or the ground plane — detonates it:
 *
 *   - the directly struck entity takes kDirectDamage (routed into the struck
 *     body section for robots, straight into the piece otherwise), and
 *   - every OTHER registered damageable inside kSplashRadius of the impact
 *     takes kSplashDamage as whole-body damage (the shooter and the direct
 *     target are excluded, so point-blank wall shots do not self-splash).
 *
 * Splash runs through DamageSystem::applyDamage, so shields absorb first and
 * destroying pieces fires the usual debris/collapse listeners.
 *
 * A single pod means a cooldown: fire() returns false while the pod recharges
 * (kCooldown seconds, shown as the HUD RKT bar).
 */

#pragma once

#include "common.hpp"
#include "core/DamageSystem.hpp"

class Arena;
class DebrisSystem;
class LightingSystem;
class SoundSystem;

class RocketSystem {
public:
    /** Cruise speed (units/second) during the straight motor-burn phase. */
    static constexpr float kCruiseSpeed = 60.0f;
    /** Distance flown before burnout: past this the rocket loses momentum
     *  (exponential drag) and falls under gravity. */
    static constexpr float kCruiseDistance = 75.0f;
    /** Exponential drag rate after burnout (1/s). */
    static constexpr float kBurnoutDrag = 1.5f;
    /** Gravity after burnout (units/s^2, matches debris/collapse). */
    static constexpr float kGravity = 22.0f;
    /** Damage dealt to the directly struck entity at the impact point. */
    static constexpr float kDirectDamage = 30.0f;
    /** Splash damage to every other entity inside the blast radius. */
    static constexpr float kSplashDamage = 10.0f;
    /** Blast radius (units). */
    static constexpr float kSplashRadius = 7.0f;
    /** Rockets deal +50% damage (1.5x) to building pieces (direct & splash). */
    static constexpr float kRocketBuildingDamageMult = 1.5f;
    /** Seconds between launches. */
    static constexpr float kCooldown = 3.0f;
    /** Impact burst visual duration (seconds). */
    static constexpr float kExplosionDuration = 0.4f;
    /** Safety despawn age (seconds) — e.g. a rocket lodged in geometry. */
    static constexpr float kMaxAge = 12.0f;
    /** Rocket body visuals. */
    static constexpr float kRocketLength = 0.9f;
    static constexpr float kRocketRadius = 0.16f;
    /** Titan Class arcing artillery cannon shell tuning (reaches up to 500u). */
    static constexpr float kArtilleryMaxRange = 500.0f;
    static constexpr float kArtilleryGravity = 28.0f;
    static constexpr float kArtilleryDirectDamage = 45.0f;
    static constexpr float kArtillerySplashDamage = 22.0f;
    static constexpr float kArtillerySplashRadius = 12.0f;
    /** Artillery shells deal +100% damage (2.0x) to building pieces (direct & splash). */
    static constexpr float kArtilleryBuildingDamageMult = 2.0f;

    RocketSystem(DamageSystem& damageSystem, const Arena* arena, DebrisSystem* debris,
                 LightingSystem* lighting = nullptr);
    ~RocketSystem();

    RocketSystem(const RocketSystem&) = delete;
    RocketSystem& operator=(const RocketSystem&) = delete;

    void setSoundSystem(SoundSystem* sound) { sound_ = sound; }

    /**
     * Launch a rocket from `origin` along `direction` (normalized internally;
     * may point up or down — full 3D). The shooter is immune to its own
     * splash.
     * @returns false while the pod is cooling down (no rocket spawned)
     */
    bool fire(const Vector3& origin, const Vector3& direction, Damageable* source);

    /**
     * Launch an AI-owned rocket (e.g. from a Large robot's shoulder pod)
     * without consuming or gating on the player's HUD rocket cooldown.
     */
    bool fireIndependent(const Vector3& origin, const Vector3& direction, Damageable* source);

    /**
     * Solve the ballistic launch velocity for an arcing artillery cannon shell
     * from `origin` to `target` (clamped to kArtilleryMaxRange = 500u).
     * Optionally writes the upward launch pitch angle (radians) to `pitchOut`.
     */
    [[nodiscard]] static Vector3 computeArtilleryVelocity(const Vector3& origin,
                                                          const Vector3& target,
                                                          float* pitchOut = nullptr);

    /**
     * Launch a heavy ballistic arching artillery cannon shell (Titan Class
     * shoulder artillery). Follows a pure parabolic gravity arc up to 500u
     * and detonates with a large 12u explosive shockwave.
     */
    bool fireArtilleryShell(const Vector3& origin, const Vector3& launchVelocity,
                            Damageable* source);

    /** Integrate flight, resolve impacts, decay bursts. Call once per frame. */
    void update(float dt);

    /** Apply RPG skill multipliers (Energy Burst damage, Kinetic Weapon Finesse reload). */
    void setSkillMultipliers(float damageMult, float reloadTimeMult) {
        playerDamageMult_ = std::max(0.1f, damageMult);
        cooldownScale_ = std::clamp(reloadTimeMult, 0.1f, 2.0f);
    }

    [[nodiscard]] float activeCooldown() const { return kCooldown * cooldownScale_; }

    /** 1 = ready to fire, 0 = just fired (HUD RKT bar). */
    [[nodiscard]] float cooldownReady() const {
        const float cd = std::max(0.05f, activeCooldown());
        return 1.0f - std::clamp(cooldownTimer_ / cd, 0.0f, 1.0f);
    }

    /** Live rocket count (diagnostics/tests). */
    [[nodiscard]] int rocketCount() const { return static_cast<int>(rockets_.size()); }
    /** Live explosion burst count (diagnostics/tests). */
    [[nodiscard]] int explosionCount() const {
        return static_cast<int>(explosions_.size());
    }

    /** Read-only flight state for one live rocket (diagnostics/tests). */
    struct RocketState {
        Vector3 position{};
        Vector3 velocity{};
        float traveled = 0.0f;
    };
    [[nodiscard]] RocketState rocketState(int index) const;

    /** Draw rockets + explosion bursts (call inside BeginMode3D). */
    void draw() const;

private:
    struct Rocket {
        Vector3 position{};
        Vector3 velocity{};
        float traveled = 0.0f;
        float age = 0.0f;
        Damageable* source = nullptr;
        float directDamage = kDirectDamage;
        float splashDamage = kSplashDamage;
        float splashRadius = kSplashRadius;
        float gravity = kGravity;
        bool isArtillery = false;
    };

    /** Expanding blast sphere at an impact point. */
    struct Explosion {
        Vector3 position{};
        float age = 0.0f;
        float maxRadius = kSplashRadius;
    };

    /** Resolve the first impact along this frame's flight segment. */
    void integrate(Rocket& rocket, float dt);

    /**
     * Detonate at `point`: kDirectDamage into `direct` (when non-null) and
     * kSplashDamage to every other live entity inside the blast radius. The
     * shooter is immune to its own splash.
     */
    void explode(const Vector3& point, Damageable* direct, RobotPart directPart,
                 Damageable* source, float directDamage = kDirectDamage,
                 float splashDamage = kSplashDamage,
                 float splashRadius = kSplashRadius,
                 bool isArtillery = false);

    void drawRocketBody(const Rocket& rocket) const;
    void drawSphereBurst(const Vector3& position, float radius, const Color& color) const;

    DamageSystem& damageSystem_;
    const Arena* arena_;
    DebrisSystem* debris_;
    LightingSystem* lighting_ = nullptr;  // explosion flash lights (may be null)
    SoundSystem* sound_ = nullptr;        // rocket & artillery explosion SFX (may be null)
    float cooldownTimer_ = 0.0f;
    float cooldownScale_ = 1.0f;
    float playerDamageMult_ = 1.0f;
    std::vector<Rocket> rockets_;
    std::vector<Explosion> explosions_;
    std::vector<Damageable*> splashScratch_;

    /** Shared +Y unit cylinder oriented per rocket (radius scale x/z, length y). */
    Mesh bodyMesh_{};
    /** Shared unit sphere scaled per explosion burst. */
    Mesh sphereMesh_{};
    Material bodyMaterial_{};
    /** Diffuse color mutated per burst draw (draw() is const). */
    mutable Material burstMaterial_{};
};
