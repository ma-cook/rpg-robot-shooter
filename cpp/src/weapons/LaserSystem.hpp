/**
 * LaserSystem — laser cannons for robots and world targets, drawn as energy
 * bolts.
 *
 * Port of src/weapons/LaserSystem.js. fire() resolves each surviving arm's
 * shot with an instant ray test — the same authoritative hit the gameplay has
 * always used: the first intersection against the opposing robot's hit boxes,
 * the arena boundary walls, or any other registered damageable entity —
 * BuildingFactory's building pieces and DebrisSystem's rubble chunks both
 * register themselves, so lasers hit, damage and destroy individual pieces
 * (and can shoot rubble out of the air). If a live entity is hit,
 * damageSystem.applyDamage(hit, 5, point, part) is called per shot — robot
 * hits carry the struck body section (torso/head/arm/leg) so damage lands in
 * that section's health pool. Destroyed arms fire nothing (LaserShot's
 * fireLeft/fireRight flags).
 *
 * Visually the shot is a bolt, not a beam: a short glowing slug that leaves
 * the muzzle exactly at the barrel tip and flies along the resolved ray at
 * kBoltSpeed, growing out of the barrel and ending in a small impact burst
 * where the ray was clipped. Because bolts fly forward instead of hanging in
 * the air, the shot visuals stay glued to the muzzles while a robot moves —
 * the old static beam trailed up to ~2.6 units behind a 12 u/s robot over its
 * 0.22s lifetime. A brief muzzle flash marks the barrel the instant each bolt
 * leaves.
 *
 * Bolt color is keyed off the source team: the player's team shoots blue
 * bolts, hostile teams shoot red.
 */

#pragma once

#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "core/LaserShot.hpp"
#include "world/Arena.hpp"

class LightingSystem;
class SoundSystem;

class LaserSystem {
public:
    /** Bolt flight speed (units/second; +50% faster than 120 u/s). */
    static constexpr float kBoltSpeed = 180.0f;
    /** Rifle laser bolt flight speed (+30% faster than standard 180 u/s bolts). */
    static constexpr float kRifleBoltSpeed = kBoltSpeed * 1.30f;

    [[nodiscard]] static constexpr float boltSpeedFor(LaserWeaponKind kind) {
        return (kind == LaserWeaponKind::Rifle) ? kRifleBoltSpeed : kBoltSpeed;
    }
    /** Default / per-weapon visible lengths of the glowing bolt slug. */
    static constexpr float kBoltLength = 1.25f;
    static constexpr float kHandgunBoltLength = 0.90f;
    static constexpr float kGatlingBoltLength = 0.96f;
    static constexpr float kRifleBoltLength = 1.48f;
    /** Damage dealt per pistol laser bolt. */
    static constexpr float kBeamDamage = 5.0f;
    static constexpr float kPistolDamage = kBeamDamage;
    /** Damage dealt per rifle laser bolt (+3 over pistol). */
    static constexpr float kRifleDamage = kBeamDamage + 3.0f;
    /** Max raycast distance for pistols (200u) and rifles (350u). */
    static constexpr float kPistolRange = 200.0f;
    static constexpr float kRifleRange = 350.0f;
    static constexpr float kBeamRange = kPistolRange;
    /** Bolt visuals: per-weapon outer coloured glow and bright inner core radii. */
    static constexpr float kBoltGlowRadius = 0.075f;
    static constexpr float kBoltCoreRadius = 0.026f;
    static constexpr float kHandgunGlowRadius = 0.054f;
    static constexpr float kHandgunCoreRadius = 0.019f;
    static constexpr float kGatlingGlowRadius = 0.060f;
    static constexpr float kGatlingCoreRadius = 0.021f;
    static constexpr float kRifleGlowRadius = 0.084f;
    static constexpr float kRifleCoreRadius = 0.029f;
    /** Impact burst where a bolt is consumed. */
    static constexpr float kImpactLifetime = 0.22f;
    static constexpr float kImpactRadius = 0.68f;
    /** Brief flash at the barrel tip when a bolt leaves. */
    static constexpr float kMuzzleFlashLifetime = 0.075f;
    static constexpr float kMuzzleFlashRadius = 0.26f;

    struct BoltDimensions {
        float length = kBoltLength;
        float coreRadius = kBoltCoreRadius;
        float glowRadius = kBoltGlowRadius;
        float flashScale = 1.0f;
    };

    [[nodiscard]] static BoltDimensions dimensionsFor(LaserWeaponKind kind) {
        switch (kind) {
            case LaserWeaponKind::Handgun:
                return BoltDimensions{kHandgunBoltLength, kHandgunCoreRadius,
                                      kHandgunGlowRadius, 0.78f};
            case LaserWeaponKind::Gatling:
                return BoltDimensions{kGatlingBoltLength, kGatlingCoreRadius,
                                      kGatlingGlowRadius, 0.84f};
            case LaserWeaponKind::Rifle:
                return BoltDimensions{kRifleBoltLength, kRifleCoreRadius,
                                      kRifleGlowRadius, 1.14f};
        }
        return BoltDimensions{};
    }

    LaserSystem(DamageSystem& damageSystem, const Arena* arena,
                LightingSystem* lighting = nullptr);
    ~LaserSystem();

    LaserSystem(const LaserSystem&) = delete;
    LaserSystem& operator=(const LaserSystem&) = delete;

    void setSoundSystem(SoundSystem* sound) { sound_ = sound; }

    /** Result of the authoritative muzzle -> aim raycast used by fire(). */
    struct BeamTrace {
        Vector3 end{};
        Damageable* entity = nullptr;
        RobotPart part = RobotPart::None;
        float distance = 0.0f;
    };

    /**
     * Trace a single shot exactly as fire() resolves it: first live entity,
     * arena boundary, or full range. Destroyed pieces are skipped, leaving
     * their opening passable. Public so AI and smoke diagnostics can share the
     * authoritative hit test.
     */
    [[nodiscard]] BeamTrace traceBeam(const Vector3& muzzle, const Vector3& aimPoint,
                                      const Damageable* source,
                                      float rangeOverride = -1.0f,
                                      bool includeDebris = true) const;

    /**
     * True when either firing arm's authoritative trace would hit a live
     * teammate. Used to suppress AI volleys; player friendly fire is untouched.
     */
    [[nodiscard]] bool wouldHitFriendly(const LaserShot& shot) const;

    /**
     * Fire one shot per arm. Each runs muzzle -> aimPoint, clipped to the
     * first obstacle or opposing-entity intersection; damage is applied
     * immediately (hitscan) and the bolt is the shot's traveling visual.
     *
     * Energy: each bolt spends kLaserCostPerBolt from the source's pool. Arms
     * the source cannot afford are skipped (partial volleys); sources with
     * no energy pool (maxEnergy <= 0, e.g. test fixtures) fire free.
     * @returns total damage actually dealt to the opposing robot
     */
    float fire(const LaserShot& shot);

    /**
     * Fire physical traveling laser bolts (used by tower turrets): no instant
     * hitscan damage at fire time — each bolt checks live segment collisions
     * per frame as it flies so moving or dodging out of its path avoids hits.
     */
    void fireProjectile(const LaserShot& shot);

    /** Advance bolt flight + flash decay. Call once per frame. */
    void update(float dt);

    /** Live bolt count (diagnostics/tests). */
    [[nodiscard]] int boltCount() const { return static_cast<int>(bolts_.size()); }
    /** Power charge glow tier (0/1/2) of the most recently spawned bolt (diagnostics/tests). */
    [[nodiscard]] int lastBoltPowerTier() const {
        return bolts_.empty() ? lastSpawnedPowerTier_ : bolts_.back().powerChargeTier;
    }

    /** Draw live bolts and flashes (call inside BeginMode3D, after lighting.endLighting()). */
    void draw(const Vector3& cameraPos = Vector3{0.0f, 5.0f, -10.0f}) const;

private:
    struct Bolt {
        Vector3 origin{};      // muzzle tip at fire time
        Vector3 direction{};   // normalized flight direction
        Vector3 end{};         // resolved hit point (impact burst location)
        float distance = 0.0f; // distance the bolt travels
        float traveled = 0.0f; // distance covered so far
        bool friendly = false;
        bool impact = false;   // burst at `end` when the bolt arrives
        bool projectile = false; // true = physical bolt: hit-tests per frame in flight
        float damage = kBeamDamage;
        const Damageable* source = nullptr;
        LaserWeaponKind weaponKind = LaserWeaponKind::Handgun;
        int powerChargeTier = 0;  // 0 = team color, 1 = Orange, 2 = Purple
    };

    /** Expanding radial bloom burst; `muzzle` variants are the crisp barrel pop. */
    struct Flash {
        Vector3 position{};
        bool friendly = false;
        bool muzzle = false;
        float age = 0.0f;
        LaserWeaponKind weaponKind = LaserWeaponKind::Handgun;
        int powerChargeTier = 0;
    };

    /**
     * Spawn a single bolt from `muzzle` toward `aimPoint` and resolve its hit
     * (damage applies immediately — the bolt is the shot's visual).
     * @returns damage dealt by this shot (0 or kBeamDamage)
     */
    float fireBolt(const Vector3& muzzle, const Vector3& aimPoint,
                   const Damageable* source, float range = kBeamRange,
                   float damage = kBeamDamage,
                   LaserWeaponKind weaponKind = LaserWeaponKind::Handgun,
                   int powerChargeTier = 0);
    void spawnProjectileBolt(const Vector3& muzzle, const Vector3& aimPoint,
                             const Damageable* source, float range = kBeamRange,
                             float damage = kBeamDamage,
                             LaserWeaponKind weaponKind = LaserWeaponKind::Handgun,
                             int powerChargeTier = 0);
    void playImpactSound(const Damageable& target, RobotPart part, bool hadShield,
                         LaserWeaponKind weaponKind, const Vector3& impactPoint) const;

    /** Draw one glowing cylinder from `tail` to `head` with the given radius. */
    void drawSlug(const Vector3& tail, const Vector3& head, float length, float radius,
                  const Material& material) const;
    /** Emit a camera-aligned soft glow ribbon stretched from `tail` to `head`. */
    static void emitBeamRibbon(const Vector3& tail, const Vector3& head,
                               const Vector3& cameraPos, float halfWidth,
                               const Color& color);
    /** Emit a camera-facing soft radial bloom quad centered at `position`. */
    static void emitBillboardQuad(const Vector3& position, const Vector3& right,
                                  const Vector3& up, float halfW, float halfH,
                                  const Color& color);

    DamageSystem& damageSystem_;
    const Arena* arena_;
    LightingSystem* lighting_ = nullptr;  // muzzle/impact flash lights (may be null)
    SoundSystem* sound_ = nullptr;        // shield/robot impact SFX (may be null)
    float beamRange_ = kBeamRange;
    float muzzleFlashLightCooldown_ = 0.0f;
    float impactFlashLightCooldown_ = 0.0f;
    int lastSpawnedPowerTier_ = 0;
    std::vector<Bolt> bolts_;
    std::vector<Flash> flashes_;

    /** Shared +Y unit cylinder stretched per bolt (radius scale x/z, length y). */
    Mesh cylinder_{};
    /** Procedural soft radial bloom sprite (head flares, muzzle & impact halos). */
    Texture2D radialGlowTex_{};
    /** Procedural soft volumetric plasma-streak sprite (outer beam aura ribbon). */
    Texture2D beamGlowTex_{};
    Material playerOuterMaterial_{};
    Material aiOuterMaterial_{};
    Material playerMidMaterial_{};
    Material aiMidMaterial_{};
    Material playerCoreMaterial_{};
    Material aiCoreMaterial_{};
};
