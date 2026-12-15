/**
 * AIRobot — the AI opponent's physical body and game-thread controller.
 *
 * The tactical brain now lives in AiTactics on the game thread. AIRobot owns
 * the rig, sectional health, shield, collision, animation and fire callbacks;
 * each update it feeds a read-only self/player snapshot into AiTactics, gets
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
struct Building;

class AIRobot : public Damageable {
public:
    /** AI torso (overall) starting health. */
    static constexpr float kAiHealth = 80.0f;
    /** Starting shield capacity (mirrors the AI's 80 torso health). */
    static constexpr float kAiShield = 80.0f;
    /** Movement speed in world units per second (healthy robot). */
    static constexpr float kAiSpeed = 9.75f;
    /** Shield flash duration when hit (seconds). */
    static constexpr float kShieldFlashTime = RobotRig::kShieldFlashDuration;

    AIRobot(DamageSystem& damageSystem, DebrisSystem* debris);
    ~AIRobot() override = default;

    /** Supply the static world used by navigation and line-of-sight tests. */
    void setWorld(const Arena* arena, const std::vector<Building>* buildings);

    /** Set the area searched before the player has been seen or heard. */
    void setSearchAnchor(const Vector3& position);

    /** Register a callback invoked whenever the AI fires a laser volley. */
    void onFire(std::function<void(const LaserShot&)> callback);

    /** Report an audible player volley; nearby shots update the last-known threat. */
    void notifyPlayerShot(const Vector3& shotPosition);

    /**
     * Advance the AI one frame: ask AiTactics for an intent, then apply it.
     * @param dt seconds since the previous frame
     * @param player read-only player state for perception and targeting
     */
    void update(float dt, const AiPlayerSnapshot& player);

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

    const Arena* arena_ = nullptr;
    DebrisSystem* debris_ = nullptr;
    AiTactics tactics_;

    Vector3 aimTarget_{0.0f, 2.0f, 0.0f};
    float pelvisYaw_ = -2.498f;
    float walkPhase_ = 0.0f;
    std::vector<std::function<void(const LaserShot&)>> fireCallbacks_;
};
