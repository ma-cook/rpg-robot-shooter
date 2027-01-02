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

/**
 * Shared weapons-lock tracker for shoulder-mounted homing missile launchers
 * (used identically by both the player and AI robots).
 *
 * Rules:
 *   - Maintain reticle on target for `lockDuration` (default 1.0s) to achieve lock.
 *   - If the reticle leaves the target, a grace window (`kGraceWindow = 3.0s`)
 *     opens; weapons lock is lost when the grace window expires UNLESS the
 *     shooter keeps the reticle back on the target for at least
 *     `kReacquireRequired` (1.0s) within that window.
 */
struct MissileLockTracker {
    static constexpr float kDefaultLockDuration = 0.5f;
    static constexpr float kGraceWindow = 3.0f;
    static constexpr float kReacquireRequired = 1.0f;
    static constexpr float kMaxLockRange = 500.0f;

    const Damageable* target = nullptr;
    float lockProgress = 0.0f;     // 0 .. lockDuration
    bool locked = false;
    bool losingLock = false;       // true while off-target grace/re-acquire is active
    float graceElapsed = 0.0f;     // 0 .. kGraceWindow
    float reacquireHold = 0.0f;    // accumulated on-target time during grace (needs >= 1.0s)

    void reset() {
        target = nullptr;
        lockProgress = 0.0f;
        locked = false;
        losingLock = false;
        graceElapsed = 0.0f;
        reacquireHold = 0.0f;
    }

    void update(float dt, const Damageable* reticleTarget, bool trackedTargetValid,
                float lockDuration = kDefaultLockDuration) {
        if (dt <= 0.0f) return;
        const float req = std::max(0.1f, lockDuration);
        if (target != nullptr && !trackedTargetValid) {
            reset();
        }
        if (target == nullptr) {
            if (reticleTarget != nullptr) {
                target = reticleTarget;
                lockProgress = std::min(req, dt);
                locked = (lockProgress >= req);
                losingLock = false;
                graceElapsed = 0.0f;
                reacquireHold = 0.0f;
            }
            return;
        }

        if (reticleTarget == target) {
            if (!losingLock) {
                lockProgress = std::min(req, lockProgress + dt);
                if (lockProgress >= req) locked = true;
            } else {
                reacquireHold += dt;
                graceElapsed += dt;
                if (reacquireHold >= kReacquireRequired) {
                    // Held reticle back on target for >= 1.0s within the grace window:
                    // weapons lock is preserved and resumes advancing!
                    losingLock = false;
                    graceElapsed = 0.0f;
                    reacquireHold = 0.0f;
                    lockProgress = std::min(req, lockProgress + dt);
                    if (lockProgress >= req) locked = true;
                } else if (graceElapsed >= kGraceWindow) {
                    reset();
                    target = reticleTarget;
                    lockProgress = std::min(req, dt);
                    locked = (lockProgress >= req);
                }
            }
        } else {
            if (!losingLock) {
                losingLock = true;
                graceElapsed = 0.0f;
                reacquireHold = 0.0f;
            }
            graceElapsed += dt;
            if (graceElapsed >= kGraceWindow) {
                reset();
                if (reticleTarget != nullptr) {
                    target = reticleTarget;
                    lockProgress = std::min(req, dt);
                    locked = (lockProgress >= req);
                }
            }
        }
    }

    [[nodiscard]] bool isActive() const { return target != nullptr && lockProgress > 0.0f; }
    [[nodiscard]] bool isLocked() const { return target != nullptr && locked; }
    [[nodiscard]] float lockFraction(float lockDuration = kDefaultLockDuration) const {
        return std::clamp(lockProgress / std::max(0.1f, lockDuration), 0.0f, 1.0f);
    }
    [[nodiscard]] float graceRemainingFraction() const {
        if (!losingLock) return 1.0f;
        return std::clamp(1.0f - (graceElapsed / kGraceWindow), 0.0f, 1.0f);
    }
    [[nodiscard]] float reacquireFraction() const {
        if (!losingLock) return 0.0f;
        return std::clamp(reacquireHold / kReacquireRequired, 0.0f, 1.0f);
    }
};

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
    static constexpr float kSplashRadius = 12.0f;
    /** Rockets deal +50% damage (1.5x) to building pieces (direct & splash). */
    static constexpr float kRocketBuildingDamageMult = 1.5f;
    /** Seconds between launches. */
    static constexpr float kCooldown = 3.0f;
    /** Tier 2 Rocket Pod (+20% direct, +20% splash, +20% cruise range, -20% reload). */
    static constexpr float kT2DirectDamage = 36.0f;
    static constexpr float kT2SplashDamage = 12.0f;
    static constexpr float kT2CruiseDistance = 90.0f;
    static constexpr float kT2Cooldown = 2.4f;
    /** Mk-II Siege Rocket Pod upgraded stats (+33% direct, +40% splash/cruise, faster reload). */
    static constexpr float kMk2DirectDamage = 40.0f;
    static constexpr float kMk2SplashDamage = 14.0f;
    static constexpr float kMk2CruiseDistance = 105.0f;
    static constexpr float kMk2Cooldown = 2.5f;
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
    static constexpr float kArtillerySplashRadius = 16.0f;
    /** Artillery shells deal +100% damage (2.0x) to building pieces (direct & splash). */
    static constexpr float kArtilleryBuildingDamageMult = 2.0f;
    /** Shoulder-mounted 3-cell homing missile launcher tuning (500u range, 3-missile salvo). */
    static constexpr float kMissileMaxRange = 500.0f;
    static constexpr float kMissileSpeed = 76.0f;
    static constexpr float kMissileDirectDamage = 18.0f;
    static constexpr float kMissileSplashDamage = 8.0f;
    static constexpr float kMissileSplashRadius = 6.0f;
    static constexpr float kMissileCooldown = 6.0f;
    /** Tier 2 Missile Pod (+20% damage, +20% splash, +20% range = 600u, -20% reload = 4.8s). */
    static constexpr float kMissileT2MaxRange = 600.0f;
    static constexpr float kMissileT2DirectDamage = 21.6f;
    static constexpr float kMissileT2SplashDamage = 9.6f;
    static constexpr float kMissileT2Cooldown = 4.8f;
    static constexpr int kMissileSalvoCount = 3;
    static constexpr float kMissileSalvoStagger = 0.09f;
    static constexpr float kMissileTurnRate = 3.9f;  // rad/s agile homing turn rate
    static constexpr float kMissileLockDuration = MissileLockTracker::kDefaultLockDuration;

    RocketSystem(DamageSystem& damageSystem, const Arena* arena, DebrisSystem* debris,
                 LightingSystem* lighting = nullptr);
    ~RocketSystem();

    RocketSystem(const RocketSystem&) = delete;
    RocketSystem& operator=(const RocketSystem&) = delete;

    void setSoundSystem(SoundSystem* sound) { sound_ = sound; }
    /** Bind the shared weapon alloy texture to the rocket/missile/shell mesh. */
    void setWeaponTexture(const Texture2D& texture);

    /**
     * Launch a rocket from `origin` along `direction` (normalized internally;
     * may point up or down — full 3D). The shooter is immune to its own
     * splash.
     * @returns false while the pod is cooling down (no rocket spawned)
     */
    bool fire(const Vector3& origin, const Vector3& direction, Damageable* source,
              bool upgradedMk2 = false, float extraDamageMult = 1.0f,
              int powerChargeTier = 0, bool tier2 = false);

    /**
     * Launch an AI-owned rocket (e.g. from a Large robot's shoulder pod)
     * without consuming or gating on the player's HUD rocket cooldown.
     */
    bool fireIndependent(const Vector3& origin, const Vector3& direction, Damageable* source,
                         float damageMult = 1.0f, int powerChargeTier = 0,
                         bool tier2 = false);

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
                            Damageable* source, float damageMult = 1.0f,
                            int powerChargeTier = 0);

    /**
     * Launch a 3-missile homing salvo from the 3 forward tubes of a shoulder
     * missile pod along `launchDirection` (carrying the shooter's upward/downward
     * aim pitch so lofted shots arc cleanly over buildings before homing onto
     * `homingTarget` up to 500u). When `isPlayer` is true, gates on the player's
     * missile cooldown and applies player skill damage multipliers.
     */
    bool fireMissileSalvo(const Vector3 origins[3], const Vector3& launchDirection,
                          Damageable* source, const Damageable* homingTarget,
                          const Vector3& initialTargetPos, float targetAimHeight,
                          bool isPlayer, float extraDamageMult = 1.0f,
                          int powerChargeTier = 0, bool tier2 = false);

    /** Integrate flight, resolve impacts, decay bursts. Call once per frame. */
    void update(float dt);

    /** Apply RPG skill multipliers (Energy Burst damage, Kinetic Weapon Finesse reload). */
    void setSkillMultipliers(float damageMult, float reloadTimeMult) {
        playerDamageMult_ = std::max(0.1f, damageMult);
        cooldownScale_ = std::clamp(reloadTimeMult, 0.1f, 2.0f);
    }

    void setRocketPodUpgraded(bool mk2) { rocketPodMk2_ = mk2; }
    void setRocketPodTier2(bool tier2) { rocketPodTier2_ = tier2; }
    void setMissilePodTier2(bool tier2) { missilePodTier2_ = tier2; }
    [[nodiscard]] float activeCooldown() const {
        const float base = rocketPodMk2_ ? kMk2Cooldown
                                         : (rocketPodTier2_ ? kT2Cooldown : kCooldown);
        return base * cooldownScale_;
    }
    [[nodiscard]] float activeMissileCooldown() const {
        return (missilePodTier2_ ? kMissileT2Cooldown : kMissileCooldown) * cooldownScale_;
    }

    /** 1 = ready to fire, 0 = just fired (HUD RKT bar). */
    [[nodiscard]] float cooldownReady() const {
        const float cd = std::max(0.05f, activeCooldown());
        return 1.0f - std::clamp(cooldownTimer_ / cd, 0.0f, 1.0f);
    }
    /** 1 = ready to fire, 0 = just fired (HUD MSL bar). */
    [[nodiscard]] float missileCooldownReady() const {
        const float cd = std::max(0.05f, activeMissileCooldown());
        return 1.0f - std::clamp(missileCooldownTimer_ / cd, 0.0f, 1.0f);
    }

    /** Live rocket/missile count including staged salvo tubes (diagnostics/tests). */
    [[nodiscard]] int rocketCount() const { return static_cast<int>(rockets_.size()); }
    /** Live homing missile count (diagnostics/tests). */
    [[nodiscard]] int homingMissileCount() const;
    /** Live explosion burst count (diagnostics/tests). */
    [[nodiscard]] int explosionCount() const {
        return static_cast<int>(explosions_.size());
    }

    /** Read-only flight state for one live rocket (diagnostics/tests). */
    struct RocketState {
        Vector3 position{};
        Vector3 velocity{};
        float traveled = 0.0f;
        bool isHomingMissile = false;
        int powerChargeTier = 0;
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
        float launchDelay = 0.0f;       // stagger delay for 3-missile salvo tubes
        Damageable* source = nullptr;
        float directDamage = kDirectDamage;
        float splashDamage = kSplashDamage;
        float splashRadius = kSplashRadius;
        float cruiseDistance = kCruiseDistance;
        float gravity = kGravity;
        bool isArtillery = false;
        bool isHomingMissile = false;
        const Damageable* homingTarget = nullptr;
        Vector3 lastTargetPos{};
        float targetAimHeight = 3.5f;
        float climbDuration = 0.14f;    // initial launch-angle climb before homing pitch-over
        float maxRange = kMissileMaxRange;
        float speed = kMissileSpeed;
        bool launchedSound = true;
        int powerChargeTier = 0;        // 0 = normal, 1 = Orange glow, 2 = Purple glow
    };

    /** Expanding blast sphere at an impact point. */
    struct Explosion {
        Vector3 position{};
        float age = 0.0f;
        float maxRadius = kSplashRadius;
        int powerChargeTier = 0;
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
                 bool isArtillery = false, int powerChargeTier = 0);

    void drawRocketBody(const Rocket& rocket) const;
    void drawSphereBurst(const Vector3& position, float radius, const Color& color) const;

    DamageSystem& damageSystem_;
    const Arena* arena_;
    DebrisSystem* debris_;
    LightingSystem* lighting_ = nullptr;  // explosion flash lights (may be null)
    SoundSystem* sound_ = nullptr;        // rocket & artillery explosion SFX (may be null)
    float cooldownTimer_ = 0.0f;
    float missileCooldownTimer_ = 0.0f;
    float cooldownScale_ = 1.0f;
    bool rocketPodMk2_ = false;
    bool rocketPodTier2_ = false;
    bool missilePodTier2_ = false;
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
