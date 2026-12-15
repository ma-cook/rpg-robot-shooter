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
 */

#pragma once

#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "robot/RobotFactory.hpp"

class Arena;
class DebrisSystem;
class InputManager;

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
    static constexpr float kJumpHeight = 1.45f;
    static constexpr float kJumpGravity = 22.0f;
    static constexpr float kJumpTerminalFall = 30.0f;
    /** Jumpjet fuel/acceleration tuning. */
    static constexpr float kJumpjetFuelMax = 5.0f;
    static constexpr float kJumpjetRegenDelay = 20.0f;
    static constexpr float kJumpjetRegenRate = 0.25f;
    static constexpr float kJumpjetThrust = 34.0f;
    static constexpr float kJumpjetMaxRise = 8.0f;
    /** Grounded walking speed multiplier while holding C. */
    static constexpr float kCrouchSpeedScale = 0.25f;
    /**
     * Grounded walking speed multiplier while aiming (Shift). Applies only to
     * the un-crouched walk: the crouch multiplier is not stacked with it, so
     * crouch-walking stays at kCrouchSpeedScale whether aiming or not.
     */
    static constexpr float kAimWalkSpeedScale = 0.75f;

    PlayerRobot(DamageSystem& damageSystem, const Arena* arena, DebrisSystem* debris);

    /**
     * Advance the player one frame: aim, move, collide, animate.
     * @param dt seconds since the previous frame
     * @param input WASD + Shift + jump/crouch state
     * @param aimYaw camera-controller yaw that turns the whole robot
     * @param aimPoint camera-controller target point the arms point at
     */
    void update(float dt, const InputManager& input, float aimYaw, const Vector3& aimPoint);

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

    /**
     * Movement multiplier from leg damage: 1.0 healthy, 0.5 with one
     * destroyed leg, 0.0 when both are destroyed (immobilized).
     */
    [[nodiscard]] float speedScale() const;

    /** Aggregate remaining sectional health (HUD targeting bookkeeping). */
    [[nodiscard]] float totalPartsHealth() const;

    [[nodiscard]] bool grounded() const { return grounded_; }
    [[nodiscard]] bool crouched() const { return crouched_; }
    [[nodiscard]] bool jumpjetActive() const { return jumpjetActive_; }
    [[nodiscard]] float jumpjetFuel() const { return jumpjetFuel_; }
    [[nodiscard]] bool jumpjetRegenerating() const {
        return !jumpjetActive_ && jumpjetFuel_ < kJumpjetFuelMax &&
               jumpjetRegenTimer_ > 0.0f;
    }

    RobotRig rig;
    Vector3 position{0.0f, 0.0f, -40.0f};  // south spawn
    float yaw = 0.0f;                      // facing +Z (toward the arena center)
    PartVitals parts[static_cast<int>(RobotPart::Count)]{};  // sectional health

private:
    bool tryJump();
    bool tryActivateJumpjet();
    [[nodiscard]] bool canJump() const;
    [[nodiscard]] bool canActivateJumpjet() const;
    void updateVerticalMotion(float dt);
    void updateJumpjetFuel(float dt);

    const Arena* arena_;
    DebrisSystem* debris_;

    // Animation / damage state.
    float walkPhase_ = 0.0f;
    float raiseBlend_ = 0.0f;

    // Vertical jump/jet state.
    bool grounded_ = true;
    bool crouched_ = false;
    bool jumpjetActive_ = false;
    float verticalVelocity_ = 0.0f;
    float jumpjetFuel_ = kJumpjetFuelMax;
    float jumpjetRegenTimer_ = 0.0f;
};
