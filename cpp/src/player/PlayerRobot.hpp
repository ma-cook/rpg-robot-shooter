/**
 * PlayerRobot — the human-controlled mech.
 *
 * Port of src/player/PlayerRobot.js. Owns the player's kinematic state
 * (position, yaw, health) and animates the blocky rig built by RobotRig. The
 * AI now reads the player state directly on the game thread through
 * AiTactics, so no cross-thread publishing happens here.
 *
 * Conventions (mirroring RobotFactory):
 *   - The robot faces local +Z; `yaw = atan2(dx, dz)` turns it toward (dx, dz).
 *   - Arms aim at the camera's aim point; the shoulder/elbow bend keeps the
 *     guns at hip level by default, and holding Shift raises them to a
 *     straight shoulder-level aim.
 *   - The walk cycle swings the thighs and flexes the knees.
 *
 * Movement is WASD relative to yaw:
 *   forward = (sin yaw, 0, cos yaw)
 *   right   = forward x up = (-cos yaw, 0, sin yaw)
 * and the resulting position is resolved against the level with
 * `arena.collide(position, kRobotRadius)`. While moving, the lower torso and
 * legs (the pelvis) twist toward the movement direction, lagging behind the
 * aim-facing upper body. While aiming (Shift) the pelvis instead faces the
 * aim direction (also when idle), so the aiming walk reads as a lateral
 * side-step shuffle; aiming slows walking by 25% (not stacked with the
 * crouch multiplier).
 *
 * Health is sectional (see RobotPart): head, torso, both arms and both legs
 * each carry their own pool. Destroying the torso or the head destroys the
 * robot (Damageable::health mirrors torso integrity for that); a destroyed
 * arm shatters into debris and cannot fire; a destroyed leg freezes and
 * halves movement speed and jump height (both legs = immobilized). A
 * robot-wide shield sits in front of every section: it absorbs laser damage
 * until depleted, then overflows into the struck section. After 10s without
 * damage it recharges.
 *
 * Jumping: Space launches a ballistic jump on the ground. Pressing Space
 * again while airborne starts the jumpjets; holding sustains thrust, and
 * releasing lets them be re-triggered for bursts. Fuel is 5s, starts
 * recharging 20s after the last jet use, and jets are unavailable with a
 * destroyed leg. Air control uses the normal WASD movement.
 *
 * Crouching: the brief launch crouch only happens on a ground Space press.
 * Holding C on the ground keeps the robot crouched and slows walking to one
 * quarter speed (stacked with the leg-damage multiplier); crouch is suppressed
 * while airborne, including when Space ignites the jumpjets.
 *
 * Dashing: pressing Ctrl while a movement key is held ignites a dash —
 * grounded or airborne — that carries the robot along the locked movement
 * direction at 2.5x its base speed (scaled to half speed when one or both
 * legs are destroyed) for the dash duration. A dash spends 30% of the dash
 * charge bar, which refills once the dash ends (shown as the HUD DASH bar).
 * While dashing the crouch/aim walk modifiers are bypassed, Space jumps are
 * suppressed, and the rig holds a static lunge stance (front leg forward with
 * a bent knee, back leg trailing toe-down); dashing into building pieces
 * obliterates them on the first contact frame.
 *
 * Elevation: with a Highway attached, the ground under the robot is the
 * highway's walkable surface (deck, ramps, rails) instead of the flat arena
 * floor. Moves that would need to climb more than kMaxStepUp are walls
 * (ramp sides, deck rails) — the movement retries axis-separated so the
 * robot slides along them; walking off a deck edge starts a natural fall;
 * jumps and jumpjets land on the surface below instead of y = 0; rising
 * into the deck underside bonks the climb.
 */

#pragma once

#include <functional>

#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "robot/RobotFactory.hpp"

class Arena;
class DebrisSystem;
class Highway;
class InputManager;
class SkillSystem;

class PlayerRobot : public Damageable {
public:
    /** Movement speed in world units per second (healthy robot). */
    static constexpr float kPlayerSpeed = kRobotBaseSpeed;
    /** Pelvis twist rate toward the movement direction (rad/s blend). */
    static constexpr float kPelvisTurnRate = 10.0f;
    /** Starting torso health and shield capacity (shared robot baseline). */
    static constexpr float kPlayerHealth = kRobotTorsoHealth;
    static constexpr float kPlayerShield = kRobotShield;
    /** Shield flash duration when hit (seconds). */
    static constexpr float kShieldFlashTime = RobotRig::kShieldFlashDuration;

    /** Healthy jump apex (world units) and the gravity used by the jump arc. */
    static constexpr float kJumpHeight = robotMove::kJumpHeight;
    static constexpr float kJumpGravity = robotMove::kJumpGravity;
    static constexpr float kJumpTerminalFall = robotMove::kJumpTerminalFall;
    /** Jumpjet fuel/acceleration tuning. */
    static constexpr float kJumpjetFuelMax = robotMove::kJumpjetFuelMax;
    static constexpr float kJumpjetRegenDelay = robotMove::kJumpjetRegenDelay;
    static constexpr float kJumpjetRegenRate = robotMove::kJumpjetRegenRate;
    static constexpr float kJumpjetThrust = robotMove::kJumpjetThrust;
    static constexpr float kJumpjetMaxRise = robotMove::kJumpjetMaxRise;
    /** Grounded walking speed multiplier while holding C. */
    static constexpr float kCrouchSpeedScale = robotMove::kCrouchSpeedScale;
    /**
     * Grounded walking speed multiplier while aiming (Shift). Applies only to
     * the un-crouched walk: the crouch multiplier is not stacked with it, so
     * crouch-walking stays at kCrouchSpeedScale whether aiming or not.
     */
    static constexpr float kAimWalkSpeedScale = 0.75f;
    /**
     * Dash tuning (shared with the AI, see robotMove): 2.5x base speed for 1 s
     * (half the earlier 5x travel). The single charge is spent at ignition and
     * refills over kDashCooldown once the dash ends; the HUD DASH bar shows
     * dashFuel_ / kDashFuelMax.
     */
    static constexpr float kDashSpeedScale = robotMove::kDashSpeedScale;
    static constexpr float kDashDuration = robotMove::kDashDuration;
    static constexpr float kDashFuelMax = robotMove::kDashFuelMax;
    static constexpr float kDashFuelCost = robotMove::kDashFuelCost;
    static constexpr float kDashCooldown = robotMove::kDashCooldown;
    /** Max height change the robot can step/climb without a jump. */
    static constexpr float kMaxStepUp = robotMove::kMaxStepUp;

    /** Attach the raised highway for ground-height movement (null = flat). */
    void setHighway(const Highway* highway) { highway_ = highway; }

    PlayerRobot(DamageSystem& damageSystem, const Arena* arena, DebrisSystem* debris,
                RobotClass robotClass = RobotClass::Standard);

    /**
     * Advance the player one frame: aim, move, collide, animate.
     * @param dt seconds since the previous frame
     * @param input WASD + Shift + jump/crouch state
     * @param aimYaw camera-controller yaw that turns the whole robot
     * @param aimPoint camera-controller target point the arms point at
     */
    void update(float dt, const InputManager& input, float aimYaw, const Vector3& aimPoint);

    /** Refresh arm aim pitch against the post-move camera aim point. */
    void syncAimPitch(const Vector3& aimPoint);

    /** Draw the rig (skipped while hidden for the first-person camera). */
    void draw() const;

    /**
     * Hit-feedback hook for whole-body damage and for hits fully absorbed by
     * the shield (flash only; section damage goes through takePartDamage).
     */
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

    /** Aggregate remaining sectional health (HUD targeting bookkeeping). */
    [[nodiscard]] float totalPartsHealth() const;

    [[nodiscard]] bool grounded() const { return grounded_; }
    [[nodiscard]] bool crouched() const { return crouched_; }
    [[nodiscard]] float walkPhase() const { return walkPhase_; }
    /** Register a callback fired on every grounded foot strike during walking. */
    void onFootstep(std::function<void(const Vector3& footPos)> callback) {
        footstepCallback_ = std::move(callback);
    }
    /** Actual horizontal travel speed computed from units moved this frame. */
    [[nodiscard]] float currentSpeedUnitsPerSec() const { return actualSpeedUnitsPerSec_; }
    [[nodiscard]] float currentSpeedKmh() const {
        return actualSpeedUnitsPerSec_ * kUnitsPerSecToKmh;
    }
    /** Lightly smoothed speed in km/h for jitter-free HUD speedometer display. */
    [[nodiscard]] float displaySpeedKmh() const {
        return displaySpeedUnitsPerSec_ * kUnitsPerSecToKmh;
    }
    [[nodiscard]] bool jumpJetsInstalled() const { return jumpJetsInstalled_; }
    void setJumpJetsInstalled(bool installed) {
        jumpJetsInstalled_ = installed;
        if (!jumpJetsInstalled_) {
            jumpjetActive_ = false;
            jumpjetFuel_ = 0.0f;
            maxJumpjetFuel_ = 0.0f;
        }
    }
    [[nodiscard]] bool jumpjetActive() const { return jumpjetActive_; }
    [[nodiscard]] float jumpjetFuel() const { return jumpjetFuel_; }
    [[nodiscard]] float maxJumpjetFuel() const { return maxJumpjetFuel_; }
    [[nodiscard]] float moveSpeedMultiplier() const {
        return speedBonusScale_ * legTierSpeedScale_;
    }
    [[nodiscard]] float dashRegenSpeedMultiplier() const { return dashRegenSpeedScale_; }
    /** Apply installed Tier 1 / Tier 2 (+20% all stats) chassis & internal part bonuses. */
    void setPartTierBonuses(const RobotPartTiers& tiers, bool preserveCurrentHp = true);
    [[nodiscard]] const RobotPartTiers& partTiers() const { return partTiers_; }
    /** Apply RPG skill multipliers (Leg/Arm/Fuel/Dash/Energy/Brace). */
    void applySkills(const SkillSystem& skills, bool preserveCurrentHp = false);
    /** Revive the player at a fresh factory chassis spawn with full HP/parts/shield/fuel. */
    void respawnAt(const Vector3& spawnPos, float facingYaw, const SkillSystem& skills);
    /** Restore jumpjet and dash fuel charges when loading a saved game. */
    void restoreMobilityFuel(float jumpjet, float dash) {
        jumpjetFuel_ = std::clamp(jumpjet, 0.0f, maxJumpjetFuel_);
        dashFuel_ = std::clamp(dash, 0.0f, maxDashFuel_);
    }
    [[nodiscard]] bool jumpjetRegenerating() const {
        return !jumpjetActive_ && jumpjetFuel_ < maxJumpjetFuel_ &&
               jumpjetRegenTimer_ > 0.0f;
    }
    [[nodiscard]] bool dashing() const { return dashing_; }
    /** True when an operational Dash Drive part is installed in the Dash Unit slot. */
    [[nodiscard]] bool canDash() const {
        return dashPart_.enabled && dashPart_.speedUnitsPerSec > 0.0f &&
               dashPart_.maxDistanceUnits > 0.0f;
    }
    /** Screen-edge translucent hit glow intensities (0..1): green when shields absorb
     *  weapons fire, red when shields are down and the robot body itself is hit. */
    [[nodiscard]] float shieldEdgeGlow() const { return shieldEdgeGlow_; }
    [[nodiscard]] float bodyEdgeGlow() const { return bodyEdgeGlow_; }

    /** Active Dash Drive part specification (sets dash speed, max distance, & energy cost). */
    [[nodiscard]] const DashPartSpec& dashPart() const { return dashPart_; }
    void setDashPart(const DashPartSpec& spec) {
        dashPart_ = spec;
        if (!canDash()) {
            dashing_ = false;
            dashDistTraveled_ = 0.0f;
            dashEnergySpent_ = 0.0f;
        }
    }
    [[nodiscard]] float dashSpeed() const {
        return canDash() ? (dashPart_.speedUnitsPerSec * speedBonusScale_ * dashSpeedScale()) : 0.0f;
    }
    [[nodiscard]] float dashMaxDistance() const {
        return canDash() ? (dashPart_.maxDistanceUnits * speedBonusScale_ * dashSpeedScale()) : 0.0f;
    }
    [[nodiscard]] float dashEnergyCost() const {
        return canDash() ? dashPart_.energyCost : 0.0f;
    }
    /** Dash speed multiplier from leg status: 1.0 healthy, 0.5 with one or both legs destroyed. */
    [[nodiscard]] float dashSpeedScale() const;
    /** Ignition direction while dashing, zero otherwise (effects/nav hooks). */
    [[nodiscard]] Vector3 dashDirection() const { return dashing_ ? dashDir_ : Vector3{}; }
    /** Immediately end an active dash (e.g. on slamming into another robot). */
    void cancelDash();
    /** Apply directional stagger/stumble impulse & upper-body lurch from a dash impact. */
    void applyDashStumble(const Vector3& worldDir, float speed, float duration,
                          float localPitchRad, float localRollRad);
    [[nodiscard]] bool isStumbling() const { return stumbleTimer_ > 0.0f; }
    [[nodiscard]] Vector3 stumbleVelocity() const { return stumbleVel_; }
    [[nodiscard]] float dashFuel() const { return dashFuel_; }
    [[nodiscard]] float maxDashFuel() const { return maxDashFuel_; }
    [[nodiscard]] bool dashRegenerating() const {
        return canDash() && !dashing_ && dashFuel_ < dashPart_.energyCost;
    }

    RobotRig rig;
    Vector3 position{0.0f, 0.0f, -40.0f};  // south spawn
    float yaw = 0.0f;                      // facing +Z (toward the arena center)
    PartVitals parts[static_cast<int>(RobotPart::Count)]{};  // sectional health
    PowerChargeState powerCharge{};        // reactor crouch-charge damage buffs

private:
    bool tryJump();
    bool tryActivateJumpjet();
    [[nodiscard]] bool canJump() const;
    [[nodiscard]] bool canActivateJumpjet() const;
    void updateVerticalMotion(float dt);
    void updateJumpjetFuel(float dt);
    void updateDashFuel(float dt);

    const Arena* arena_;
    const Highway* highway_ = nullptr;
    DebrisSystem* debris_;
    DamageSystem& damageSystem_;

    // Animation / damage state.
    float walkPhase_ = 0.0f;
    float raiseBlend_ = 0.0f;
    std::function<void(const Vector3&)> footstepCallback_;
    float actualSpeedUnitsPerSec_ = 0.0f;
    float displaySpeedUnitsPerSec_ = 0.0f;
    float shieldEdgeGlow_ = 0.0f;
    float bodyEdgeGlow_ = 0.0f;

    // Vertical jump/jet state.
    bool grounded_ = true;
    bool crouched_ = false;
    bool turningAround_ = false;
    bool jumpJetsInstalled_ = true;
    bool jumpjetActive_ = false;
    float verticalVelocity_ = 0.0f;
    float jumpjetFuel_ = kJumpjetFuelMax;
    float jumpjetRegenTimer_ = 0.0f;

    // Skill-driven performance multipliers (default 1.0 = unupgraded).
    float speedBonusScale_ = 1.0f;
    float swayScale_ = 1.0f;
    float maxJumpjetFuel_ = kJumpjetFuelMax;
    float dashRegenSpeedScale_ = 1.0f;
    float skillHpMult_ = 1.0f;
    float skillJumpFuelMult_ = 1.0f;
    float skillEnergyRegenMult_ = 1.0f;

    // Tiered chassis/internal part bonuses (Tier 2 = +20% better in all stats).
    RobotPartTiers partTiers_{};
    float legTierSpeedScale_ = 1.0f;
    float jumpjetThrustScale_ = 1.0f;

    // Dash state: direction locks at ignition and stays active while the dash
    // button is held until reaching the equipped Dash Part's max distance
    // (draining dash energy proportionally to distance traveled).
    DashPartSpec dashPart_ = dashPartSpecSR2();
    bool dashing_ = false;
    float dashDistTraveled_ = 0.0f;
    float dashEnergySpent_ = 0.0f;
    Vector3 dashDir_{};
    float dashFuel_ = kDashFuelMax;
    float maxDashFuel_ = kDashFuelMax;
    float dashRegenTimer_ = 0.0f;

    // Dash-ram stumble state (push impulse + directional upper-body stagger lean).
    Vector3 stumbleVel_{};
    float stumbleTimer_ = 0.0f;
    float stumbleDuration_ = 0.55f;
    float stumbleLocalPitch_ = 0.0f;
    float stumbleLocalRoll_ = 0.0f;
};
