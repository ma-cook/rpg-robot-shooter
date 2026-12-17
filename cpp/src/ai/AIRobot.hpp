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
#include <vector>

#include "ai/AiTactics.hpp"
#include "ai/AiTypes.hpp"
#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "core/LaserShot.hpp"
#include "robot/RobotFactory.hpp"

class Arena;
class DebrisSystem;
class Highway;
struct Building;

class AIRobot : public Damageable {
public:
    /** AI torso (overall) starting health, matching the player. */
    static constexpr float kAiHealth = kRobotTorsoHealth;
    /** Starting shield capacity, matching the player. */
    static constexpr float kAiShield = kRobotShield;
    /** Movement speed in world units per second, matching the player. */
    static constexpr float kAiSpeed = kRobotBaseSpeed;
    /** Shield flash duration when hit (seconds). */
    static constexpr float kShieldFlashTime = RobotRig::kShieldFlashDuration;

    AIRobot(DamageSystem& damageSystem, DebrisSystem* debris);
    ~AIRobot() override = default;

    /** Supply the static world and shared tactical map. */
    void setWorld(const Arena* arena, TacticalMap* map);

    /** Attach the raised highway for ground-height movement (null = flat). */
    void setHighway(const Highway* highway) { highway_ = highway; }

    /** Set the area searched before a hostile has been seen or heard. */
    void setSearchAnchor(const Vector3& position);

    /** Set the area the AI wanders while searching (team matches share one). */
    void setSearchCenter(const Vector3& center) { tactics_.setSearchCenter(center); }
    [[nodiscard]] const Vector3& searchCenter() const { return tactics_.searchCenter(); }

    /** Register a callback invoked whenever the AI fires a laser volley. */
    void onFire(std::function<void(const LaserShot&)> callback);

    /** Report an audible hostile volley; nearby shots update the last-known threat. */
    void notifyHostileShot(const Vector3& shotPosition, int sourceTeam);

    /** Tell the tactics layer its last volley was stopped by a teammate. */
    void noteAllyBlockedShot();

    /**
     * Advance the AI one frame: ask AiTactics for an intent, then apply it.
     * @param dt seconds since the previous frame
     * @param targets read-only robot states for perception and targeting
     */
    void update(float dt, const std::vector<AiTargetSnapshot>& targets);

    /** Draw the rig. */
    void draw() const;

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

    /**
     * Movement multiplier from leg damage: 1.0 healthy, 0.5 with one
     * destroyed leg, 0.0 when both are destroyed (immobilized).
     */
    [[nodiscard]] float speedScale() const;

    // Mobility state (player parity; used by the tactics triggers and tests).
    [[nodiscard]] bool grounded() const { return grounded_; }
    [[nodiscard]] bool dashing() const { return dashing_; }
    [[nodiscard]] bool jumpjetActive() const { return jumpjetActive_; }
    [[nodiscard]] float dashFuel() const { return dashFuel_; }
    [[nodiscard]] float jumpjetFuel() const { return jumpjetFuel_; }
    [[nodiscard]] bool crouching() const { return crouching_; }
    /** Smoke-test hook: force the dash charge gauge (0..kDashFuelMax). */
    void debugSetDashFuel(float fuel) { dashFuel_ = fuel; }

    /** Aggregate remaining sectional health (HUD targeting bookkeeping). */
    [[nodiscard]] float totalPartsHealth() const;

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

private:
    /** Apply a movement/aim/fire intent produced by AiTactics. */
    void applyIntent(const AiIntent& intent, float dt);

    /** Invoke the registered onFire callbacks with a LaserShot. */
    void fire();

    // Mobility helpers (player-parity physics, see PlayerRobot).
    bool tryJump();
    bool tryActivateJumpjet();
    void updateVerticalMotion(float dt);
    void updateJumpjetFuel(float dt);
    void updateDashFuel(float dt);

    const Arena* arena_ = nullptr;
    const Highway* highway_ = nullptr;
    DebrisSystem* debris_ = nullptr;
    DamageSystem& damageSystem_;
    AiTactics tactics_;

    Vector3 aimTarget_{0.0f, 2.0f, 0.0f};
    float pelvisYaw_ = -2.498f;
    float walkPhase_ = 0.0f;
    float raiseBlend_ = 0.0f;  // shoulder-aim pose blend
    std::vector<std::function<void(const LaserShot&)>> fireCallbacks_;

    // Jump/jet state.
    bool grounded_ = true;
    bool jumpjetActive_ = false;
    float verticalVelocity_ = 0.0f;
    float jumpjetFuel_ = robotMove::kJumpjetFuelMax;
    float jumpjetRegenTimer_ = 0.0f;

    // Dash state (direction locks at ignition, like the player).
    bool dashing_ = false;
    float dashTimer_ = 0.0f;
    Vector3 dashDir_{};
    float dashFuel_ = robotMove::kDashFuelMax;
    float dashRegenTimer_ = 0.0f;

    // Held crouch stance this frame (suppressed while dashing/airborne).
    bool crouching_ = false;
};
