/**
 * AIRobot — an AI robot's physical body and game-thread controller.
 *
 * The tactical brain now lives in AiTactics on the game thread. AIRobot owns
 * the rig, sectional health, shield, collision, animation and fire callbacks;
 * each update it feeds a read-only self/all-robot snapshot into AiTactics, gets
 * back an AiIntent, and applies it:
 *
 *   - move with arena/wall/building collision and leg-damage speed scaling,
 *   - turn the upper body toward the aim point while the pelvis follows the
 *     movement direction,
 *   - animate the walk cycle and damage flash,
 *   - fire on intent.fire, using the current arm muzzles so a shot always
 *     matches the visible pose.
 *
 * Sectional damage and shield behavior are unchanged from the original port:
 * head/torso death kills the robot, destroyed arms stop firing, destroyed legs
 * slow movement, and the robot-wide shield absorbs damage before any section.
 */

#pragma once

#include <functional>
#include <optional>
#include <vector>

#include "ai/AiTactics.hpp"
#include "ai/AiTypes.hpp"
#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "core/LaserShot.hpp"
#include "robot/RobotFactory.hpp"
#include "weapons/RocketSystem.hpp"

class Arena;
class CollapseSystem;
class DebrisSystem;
class Highway;
struct Building;
struct BuildingPiece;

/** How an AI robot was destroyed (drives torso explosion vs head-kill topple). */
enum class RobotDeathCause {
    None = 0,
    TorsoExploded,
    HeadDestroyed,
};

class AIRobot : public Damageable {
public:
    /** Shield flash duration when hit (seconds). */
    static constexpr float kShieldFlashTime = RobotRig::kShieldFlashDuration;

    /** Build the AI robot from a class profile (heavy leads the new game). */
    AIRobot(DamageSystem& damageSystem, DebrisSystem* debris,
            RobotClass robotClass = RobotClass::Standard);
    ~AIRobot() override = default;

    /** Active build profile (stats + skeleton) carried by the rig. */
    [[nodiscard]] const RobotBuild& build() const { return rig.build(); }

    /** Apply Tier 1 (Basic) / Tier 2 (+20% across all stats) part & weapon tiers. */
    void applyTieredLoadout(const RobotPartTiers& tiers);
    [[nodiscard]] const RobotPartTiers& partTiers() const { return partTiers_; }
    [[nodiscard]] bool hasAnyTier2Part() const { return partTiers_.hasAnyTier2(); }
    [[nodiscard]] float legTierSpeedScale() const { return legTierSpeedScale_; }
    [[nodiscard]] float maxJumpjetFuel() const { return maxJumpjetFuel_; }

    /** Supply the static world and shared tactical map. */
    void setWorld(const Arena* arena, TacticalMap* map);

    /** Attach the raised highway for ground-height movement (null = flat). */
    void setHighway(const Highway* highway) { highway_ = highway; }
    /** Attach CollapseSystem so Titan-class robots collapse buildings immediately on contact. */
    void setCollapseSystem(CollapseSystem* collapse) { collapseSystem_ = collapse; }

    /** Set the area searched before a hostile has been seen or heard. */
    void setSearchAnchor(const Vector3& position);

    /** Set the area the AI wanders while searching (team matches share one). */
    void setSearchCenter(const Vector3& center) { tactics_.setSearchCenter(center); }
    [[nodiscard]] const Vector3& searchCenter() const { return tactics_.searchCenter(); }

    /** Narrow the wander radius around the search center (sentry-style AI). */
    void setSearchRadius(float radius) { tactics_.setSearchRadius(radius); }

    /**
     * Assign a factory rollout + march-to-sector route for newly manufactured
     * replacement robots. Once the robot walks out the base gates and reaches
     * the final destination, it automatically takes up `finalSearchCenter`.
     */
    void setMarchWaypoints(std::vector<Vector3> waypoints,
                           const Vector3& finalSearchCenter);
    [[nodiscard]] bool isMarching() const { return marchIndex_ < marchWaypoints_.size(); }

    /** Assign a looping multi-floor interior patrol route (active when not in combat). */
    void setPatrolWaypoints(std::vector<Vector3> waypoints);
    [[nodiscard]] bool hasPatrolRoute() const { return !patrolWaypoints_.empty(); }

    /** Configure player-assembled companion or Skirmish allied AI behavior (Follow / Sentry / ReturningToFactory). */
    void setCompanionMode(bool isCompanion, AllyCommandMode mode,
                          const Vector3& followPos,
                          const Damageable* priorityTarget,
                          const Vector3& factoryHome,
                          float arrivalRadius = 11.5f);
    [[nodiscard]] bool isPlayerCompanion() const { return isCompanion_; }
    [[nodiscard]] AllyCommandMode companionMode() const { return companionMode_; }
    [[nodiscard]] bool hasReachedFactoryHome() const;
    void setJumpJetsInstalled(bool installed);
    /** Steer this AI robot to walk over and crouch above a nearby fallen glowing reactor. */
    void setReactorSeekTarget(std::optional<Vector3> target);
    [[nodiscard]] bool isSeekingReactor() const { return reactorSeekActive_; }
    /** Enable/disable seeking or crouching over fallen glowing reactors. */
    void setAllowReactorCharge(bool allow) {
        allowReactorCharge_ = allow;
        if (!allow) reactorSeekActive_ = false;
    }
    [[nodiscard]] bool allowReactorCharge() const { return allowReactorCharge_; }

    /** Register a callback invoked whenever the AI fires a laser volley. */
    void onFire(std::function<void(const LaserShot&)> callback);

    /** Cooldown (seconds) between Large AI shoulder-mounted rocket salvos. */
    static constexpr float kShoulderRocketCooldown = 5.0f;
    /** Titan dual rotary gatling fire rate (100 laser shots/second total). */
    static constexpr float kGatlingShotsPerSec = 100.0f;
    /** Energy cost per individual Titan gatling laser bolt. */
    static constexpr float kGatlingEnergyCost = 0.35f;
    /** Cooldown (seconds) between Titan right-shoulder 500u artillery shells. */
    static constexpr float kArtilleryCooldown = 6.5f;
    /** Cooldown (seconds) between Titan left-shoulder dual-rifle turret salvos. */
    static constexpr float kShoulderTurretCooldown = 1.15f;

    /** Register a callback invoked whenever a Large AI fires a shoulder rocket. */
    void onFireRocket(std::function<void(const Vector3& origin, const Vector3& dir)> callback);

    /** Register a callback invoked whenever a Titan fires an arcing artillery shell. */
    void onFireArtillery(
        std::function<void(const Vector3& origin, const Vector3& launchVelocity)> callback);

    /** Register a callback invoked whenever a Titan's independent shoulder turret fires. */
    void onFireShoulderTurret(std::function<void(const LaserShot&)> callback);

    /** Data emitted when an AI robot launches a 3-missile homing salvo. */
    struct MissileLaunchEvent {
        Vector3 origins[3]{};
        Vector3 launchDirection{0.0f, 0.0f, 1.0f};
        const Damageable* target = nullptr;
        Vector3 targetPos{};
        float targetAimHeight = 3.5f;
    };

    /** Register a callback invoked whenever an AI fires its shoulder-mounted missile pod. */
    void onFireMissile(std::function<void(const MissileLaunchEvent&)> callback);

    /** Register a callback fired on every grounded foot strike while walking. */
    void onFootstep(std::function<void(const Vector3& footPos)> callback);

    /** Current weapons-lock state for this AI robot's shoulder missile pod. */
    [[nodiscard]] const MissileLockTracker& missileLock() const { return missileLock_; }
    [[nodiscard]] bool hasShoulderMissile() const { return rig.hasAnyShoulderMissile(); }

    /** Report an audible hostile volley; nearby shots update the last-known threat. */
    void notifyHostileShot(const Vector3& shotPosition, int sourceTeam);

    /** Report direct fire / hit from an attacker: wake immediately and attack back. */
    void notifyAttackedBy(const Damageable* attacker, const Vector3& attackerPos);

    /** Tell the tactics layer its last volley was stopped by a teammate. */
    void noteAllyBlockedShot();

    /**
     * Advance the AI one frame: ask AiTactics for an intent, then apply it.
     * @param dt seconds since the previous frame
     * @param targets read-only robot states for perception and targeting
     */
    void update(float dt, const std::vector<AiTargetSnapshot>& targets);
    /** Spread tactical decision work across frames while retaining full-rate physics. */
    void setThinkPhase(float phase);
    /** Crowd-aware think multiplier (>= 1.0): keeps closest fighters at 10 Hz, scales outer crowd. */
    void setCrowdThinkScale(float scale) { crowdThinkScale_ = std::max(1.0f, scale); }

    /**
     * Spatial simulation tier (see AiLod): recomputed each update from the
     * distance to the player. Far robots think slowly, run sensor-only
     * perception and skip heavy machinery; combat (damage, heard shots,
     * non-Search states) pins them to Active for a few seconds.
     */
    [[nodiscard]] AiLod lod() const { return lod_; }

    /** Draw the rig at the given render tier (Box = caller draws a cube). */
    void draw(RigLod lod = RigLod::Full) const;

    /** Hit-feedback hook for whole-body damage and fully absorbed shield hits. */
    void takeDamage(float amount, const Vector3& hitPoint) override;

    /** Trigger the green shield overlay whenever the shield absorbs damage. */
    void takeShieldDamage(float absorbed, const Vector3& hitPoint) override;

    /** Sectional damage hook: routes the post-shield hit into the section. */
    void takePartDamage(RobotPart part, float amount, const Vector3& hitPoint) override;

    /** Ray vs the rig's hit boxes (torso halves, head and articulated limbs). */
    [[nodiscard]] float rayHit(const Ray& ray, float maxDist, RobotPart* partOut) const override {
        return rig.rayHit(ray, maxDist, partOut);
    }

    /** Body center for radial damage queries (rocket splash). */
    [[nodiscard]] Vector3 worldCenter() const override { return position; }

    /**
     * Movement multiplier from leg damage: 1.0 healthy, 0.5 with one
     * destroyed leg, 0.0 when both are destroyed (immobilized).
     */
    [[nodiscard]] float speedScale() const;
    /** Dash speed multiplier from leg status: 1.0 healthy, 0.5 with one or both legs destroyed. */
    [[nodiscard]] float dashSpeedScale() const;

    // Mobility state (player parity; used by the tactics triggers and tests).
    [[nodiscard]] bool grounded() const { return grounded_; }
    [[nodiscard]] bool dashing() const { return dashing_; }
    /** True when this robot class has an operational Dash Drive installed (Titan = false). */
    [[nodiscard]] bool canDash() const {
        return dashPart_.enabled && dashPart_.speedUnitsPerSec > 0.0f &&
               dashPart_.maxDistanceUnits > 0.0f;
    }
    [[nodiscard]] const DashPartSpec& dashPart() const { return dashPart_; }
    /** Ignition direction while dashing, zero otherwise (effects hooks). */
    [[nodiscard]] Vector3 dashDirection() const { return dashing_ ? dashDir_ : Vector3{}; }
    /** Immediately stop an active dash (e.g. on slamming into another robot). */
    void cancelDash();
    /** Apply directional stagger/stumble impulse & upper-body lurch from a dash impact. */
    void applyDashStumble(const Vector3& worldDir, float speed, float duration,
                          float localPitchRad, float localRollRad);
    [[nodiscard]] bool isStumbling() const { return stumbleTimer_ > 0.0f; }
    [[nodiscard]] Vector3 stumbleVelocity() const { return stumbleVel_; }
    [[nodiscard]] bool jumpjetActive() const { return jumpjetActive_; }
    [[nodiscard]] float dashFuel() const { return canDash() ? dashFuel_ : 0.0f; }
    [[nodiscard]] float jumpjetFuel() const { return jumpjetFuel_; }
    [[nodiscard]] bool crouching() const { return crouching_; }
    [[nodiscard]] float walkPhase() const { return walkPhase_; }
    /** True while a Titan is actively relocating to avoid artillery self-blast damage. */
    [[nodiscard]] bool isRepositioningForArtillery() const { return artilleryReposActive_; }
    /** Predict whether an artillery shell fired from `(bodyPos, yawOverride)` toward
     *  `targetWorld` clears all nearby obstacles & target distance without self-blast. */
    [[nodiscard]] bool isArtilleryShotSafeFrom(const Vector3& bodyPos,
                                               const Vector3& targetWorld,
                                               float yawOverride) const;
    /** Smoke-test hook: force the dash charge gauge (0..kDashFuelMax). */
    void debugSetDashFuel(float fuel) { dashFuel_ = fuel; }

    /** New Game panic state: 20% chance for 20s when shields drop to 0. */
    static constexpr float kPanicChance = 0.20f;
    static constexpr float kPanicDuration = 20.0f;
    void setPanicEnabled(bool enabled) { panicEnabled_ = enabled; }
    [[nodiscard]] bool isPanicEnabled() const { return panicEnabled_; }
    [[nodiscard]] bool isPanicking() const { return panicTimer_ > 0.0f; }
    [[nodiscard]] float panicTimeRemaining() const { return panicTimer_; }
    /** Deterministic smoke-test hook: 0 = normal 20% random roll, +1 = force trigger, -1 = never. */
    void setPanicRollOverride(int mode) { panicRollOverride_ = mode; }

    /**
     * Scripted breach hold (used for the 2 opening SR2 basement breachers):
     * while true, forces full Active LOD, marches strictly along `marchWaypoints_`
     * in formation without firing until released at power-surge completion.
     */
    void setScriptedBreachHold(bool hold) {
        scriptedBreachHold_ = hold;
        if (hold) {
            lod_ = AiLod::Active;
            activeTimer_ = std::max(activeTimer_, 12.0f);
        }
    }
    [[nodiscard]] bool isScriptedBreachHold() const { return scriptedBreachHold_; }
    [[nodiscard]] bool hasFinishedMarch() const { return marchIndex_ >= marchWaypoints_.size(); }

    /**
     * Stationary guard post: this robot stays rooted at its assigned position
     * (never walks, dashes, jumps, or follows targets) while freely aiming and
     * firing weapons at hostiles within range and line of sight.
     */
    void setStationaryGuard(bool guard) {
        stationaryGuard_ = guard;
        if (guard) {
            marchWaypoints_.clear();
            marchIndex_ = 0;
            marchNavPath_.clear();
            marchNavIdx_ = 0;
            patrolWaypoints_.clear();
            reactorSeekActive_ = false;
            stationaryGuardMovingToPost_ = false;
            lod_ = AiLod::Active;
            activeTimer_ = std::max(activeTimer_, 8.0f);
        } else {
            stationaryGuardMovingToPost_ = false;
        }
    }
    [[nodiscard]] bool isStationaryGuard() const { return stationaryGuard_; }

    /**
     * Command a stationary guard to march along surface navigation to `postPos`,
     * then stop permanently at `postPos` facing `facePos` while firing at any
     * hostile target in weapon range (never chasing/following the player).
     */
    void moveToStationaryGuardPost(const Vector3& postPos, const Vector3& facePos) {
        stationaryGuard_ = true;
        stationaryGuardMovingToPost_ = true;
        stationaryGuardPostPos_ = postPos;
        stationaryGuardFacePos_ = facePos;
        stationaryGuardHasFacePos_ = true;
        marchWaypoints_.clear();
        marchIndex_ = 0;
        marchNavPath_.clear();
        marchNavIdx_ = 0;
        marchRepathTimer_ = 0.0f;
        patrolWaypoints_.clear();
        reactorSeekActive_ = false;
        lod_ = AiLod::Active;
        activeTimer_ = std::max(activeTimer_, 30.0f);
    }
    [[nodiscard]] bool isMovingToStationaryPost() const {
        return stationaryGuard_ && stationaryGuardMovingToPost_;
    }

    /** Aggregate remaining sectional health (HUD targeting bookkeeping). */
    [[nodiscard]] float totalPartsHealth() const;

    /** Cause of death (TorsoExploded vs HeadDestroyed), or None while alive. */
    [[nodiscard]] RobotDeathCause deathCause() const { return deathCause_; }
    void setDeathCause(RobotDeathCause cause) { deathCause_ = cause; }

    [[nodiscard]] const AiDebugInfo& debugInfo() const { return tactics_.debug(); }
    [[nodiscard]] const std::vector<Vector3>& debugPath() const { return tactics_.path(); }

    /** World-space debug helpers (call inside BeginMode3D when F3 is on). */
    void drawDebug3D() const;
    /** Top-left diagnostic panel (call inside BeginDrawing when F3 is on). */
    void drawDebugHud() const;

    RobotRig rig;
    Vector3 position{60.0f, 0.0f, 80.0f};  // northeast spawn (main.cpp overrides)
    float yaw = -2.498f;                    // facing the southwest player spawn
    PartVitals parts[static_cast<int>(RobotPart::Count)]{};  // sectional health
    PowerChargeState powerCharge{};         // reactor crouch-charge damage buffs

private:
    /** Apply a movement/aim/fire intent produced by AiTactics. */
    void applyIntent(const AiIntent& intent, float dt);

    /** Recompute the spatial tier from the player's position + combat memory. */
    void updateLod(const std::vector<AiTargetSnapshot>& targets, float dt);

    /** Invoke the registered onFire callbacks with a LaserShot. */
    void fire();
    /** Apply realistic per-shot angular/spatial scatter around `rawAim`. */
    [[nodiscard]] Vector3 scatterAimPoint(const Vector3& muzzlePos,
                                          const Vector3& rawAim,
                                          float spreadScale = 1.0f);
    /** Fire one rotary gatling bolt from an alternating surviving hand (Titan). */
    void fireSingleGatlingBolt();
    /** Launch a shoulder-mounted rocket from the alternating right/left pod (Large class). */
    void fireShoulderRocket();
    /** Launch a high-arcing parabolic cannon shell from the right shoulder (Titan class). */
    void fireArtillery(const Vector3& targetWorld);
    /** Search nearby walkable positions for a clear, self-blast-free artillery firing spot. */
    [[nodiscard]] std::optional<Vector3> findSafeArtilleryPosition(
        const Vector3& targetWorld) const;
    /** Track and independently fire the left-shoulder dual-rifle turret (Titan class). */
    void updateShoulderTurret(float dt, const std::vector<AiTargetSnapshot>& targets);
    /** Track 3s weapons lock & fire 3-missile homing salvos (arcing over buildings if blocked). */
    void updateShoulderMissiles(float dt, const std::vector<AiTargetSnapshot>& targets);

    // Mobility helpers (player-parity physics, see PlayerRobot).
    bool tryJump();
    bool tryActivateJumpjet();
    void updateVerticalMotion(float dt);
    void updateJumpjetFuel(float dt);
    void updateDashFuel(float dt);

    const Arena* arena_ = nullptr;
    TacticalMap* tacticalMap_ = nullptr;
    const Highway* highway_ = nullptr;
    CollapseSystem* collapseSystem_ = nullptr;
    DebrisSystem* debris_ = nullptr;
    DamageSystem& damageSystem_;
    AiTactics tactics_;
    std::vector<Vector3> marchWaypoints_;
    size_t marchIndex_ = 0;
    Vector3 marchSearchCenter_{};
    std::vector<Vector3> marchNavPath_;
    size_t marchNavIdx_ = 0;
    float marchRepathTimer_ = 0.0f;
    std::vector<Vector3> patrolWaypoints_;
    size_t patrolIndex_ = 0;
    AiIntent cachedIntent_{};
    float thinkAccumulator_ = 0.0f;
    bool hasThinkIntent_ = false;
    bool phaseScheduled_ = false;
    AiLod lod_ = AiLod::Active;
    float activeTimer_ = 0.0f;  // combat memory: stay Active while > 0
    float thinkPhase_ = 1.0f;   // normalized spawn stagger (0..1]
    float crowdThinkScale_ = 1.0f;
    bool panicEnabled_ = false;
    float panicTimer_ = 0.0f;
    int panicRollOverride_ = 0;  // 0 = normal 20% roll, +1 = force, -1 = suppress
    std::vector<BuildingPiece*> crushScratch_;

    Vector3 aimTarget_{0.0f, 2.0f, 0.0f};
    float pelvisYaw_ = -2.498f;
    float walkPhase_ = 0.0f;
    float raiseBlend_ = 0.0f;  // shoulder-aim pose blend
    std::vector<std::function<void(const LaserShot&)>> fireCallbacks_;
    std::vector<std::function<void(const Vector3&, const Vector3&)>> rocketCallbacks_;
    std::vector<std::function<void(const Vector3&, const Vector3&)>> artilleryCallbacks_;
    std::vector<std::function<void(const LaserShot&)>> shoulderTurretCallbacks_;
    std::vector<std::function<void(const MissileLaunchEvent&)>> missileCallbacks_;
    std::vector<std::function<void(const Vector3&)>> footstepCallbacks_;
    MissileLockTracker missileLock_{};
    float missileCooldownTimer_ = 0.0f;
    float rocketCooldownTimer_ = 0.0f;
    float gatlingFireAccum_ = 0.0f;
    float gatlingBurstHold_ = 0.0f;
    bool gatlingNextLeft_ = true;
    float artilleryCooldownTimer_ = 1.5f;
    float artilleryTargetPitch_ = 0.42f;
    bool artilleryReposActive_ = false;
    Vector3 artilleryReposTarget_{};
    Vector3 artilleryPendingTarget_{};
    float artilleryReposTimer_ = 0.0f;
    float artilleryReposSearchTimer_ = 0.0f;
    float shoulderTurretCooldownTimer_ = 0.8f;

    // Jump/jet state.
    bool grounded_ = true;
    bool jumpjetActive_ = false;
    float verticalVelocity_ = 0.0f;
    float jumpjetFuel_ = robotMove::kJumpjetFuelMax;
    float maxJumpjetFuel_ = robotMove::kJumpjetFuelMax;
    float jumpjetThrustScale_ = 1.0f;
    float jumpjetRegenTimer_ = 0.0f;

    // Tiered equipment profile (1 = Basic, 2 = Tier 2: +20% better in all stats).
    RobotPartTiers partTiers_{};
    float legTierSpeedScale_ = 1.0f;
    float handWeaponEnergyCost_ = -1.0f;  // <0 uses default LaserSystem cost; >0 overrides for T2 (-20% cost)

    // Dash state governed by the class's Dash Part (SR1 = Vector Dash, SR2/Medium/Large =
    // SR2 Dash Drive, Titan = none / cannot dash).
    DashPartSpec dashPart_ = dashPartSpecSR2();
    bool dashing_ = false;
    float dashDistTraveled_ = 0.0f;
    Vector3 dashDir_{};
    float dashFuel_ = robotMove::kDashFuelMax;
    float dashRegenTimer_ = 0.0f;

    // Dash-ram stumble state (push impulse + directional upper-body stagger lean).
    Vector3 stumbleVel_{};
    float stumbleTimer_ = 0.0f;
    float stumbleDuration_ = 0.55f;
    float stumbleLocalPitch_ = 0.0f;
    float stumbleLocalRoll_ = 0.0f;

    /** Held crouch stance this frame (suppressed while dashing/airborne). */
    bool crouching_ = false;
    bool turningAround_ = false;
    RobotDeathCause deathCause_ = RobotDeathCause::None;

    // Player-assembled companion AI state (Basement Ally Factory SR2).
    bool isCompanion_ = false;
    AllyCommandMode companionMode_ = AllyCommandMode::Docked;
    Vector3 companionFollowPos_{};
    float companionArrivalRadius_ = 11.5f;
    const Damageable* companionPriorityTarget_ = nullptr;
    Vector3 companionFactoryHome_{136.0f, -24.0f, 128.0f};
    std::vector<Vector3> companionNavPath_;
    size_t companionNavIdx_ = 0;
    float companionRepathTimer_ = 0.0f;
    float companionFireCooldown_ = 0.0f;
    float companionTargetScanTimer_ = 0.0f;
    const Damageable* companionCachedTarget_ = nullptr;
    float missileLosTimer_ = 0.0f;
    const Damageable* missileCachedReticleTarget_ = nullptr;
    bool jumpJetsInstalled_ = true;

    // Nearby glowing head-kill reactor target for AI crouch-charging.
    bool allowReactorCharge_ = true;
    bool reactorSeekActive_ = false;
    Vector3 reactorSeekPos_{};

    // Scripted opening breach hold (march single-file & fan out without firing).
    bool scriptedBreachHold_ = false;
    // Stationary guard post (aims & fires at hostiles in range, never moves/follows;
    // optionally marches once to `stationaryGuardPostPos_` before locking in place).
    bool stationaryGuard_ = false;
    bool stationaryGuardMovingToPost_ = false;
    bool stationaryGuardHasFacePos_ = false;
    Vector3 stationaryGuardPostPos_{};
    Vector3 stationaryGuardFacePos_{};
    // Per-shot firing dispersion PRNG (scatters AI shots across target chassis).
    uint32_t fireSpreadRng_ = 0x5f3759dfu;
};
