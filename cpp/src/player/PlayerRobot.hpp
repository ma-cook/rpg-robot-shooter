/**
 * PlayerRobot — the human-controlled mech.
 *
 * Port of src/player/PlayerRobot.js. Owns the player's kinematic state
 * (position, yaw, health), animates the blocky rig built by RobotRig, and
 * publishes its state into the shared state every frame so the AI worker can
 * hunt it.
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
 * `arena.collide(position, kRobotRadius)`.
 */

#pragma once

#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "core/SharedState.hpp"
#include "robot/RobotFactory.hpp"

class Arena;
class InputManager;

class PlayerRobot : public Damageable {
public:
    /** Movement speed in world units per second. */
    static constexpr float kPlayerSpeed = 8.0f;

    PlayerRobot(shared::Writer& writer, DamageSystem& damageSystem, const Arena* arena);

    /**
     * Advance the player one frame: aim, move, collide, animate, publish.
     * @param dt seconds since the previous frame
     * @param input WASD + Shift state
     * @param aimYaw camera-controller yaw that turns the whole robot
     * @param aimPoint camera-controller target point the arms point at
     */
    void update(float dt, const InputManager& input, float aimYaw, const Vector3& aimPoint);

    /** Draw the rig (skipped while hidden for the first-person camera). */
    void draw() const;

    /**
     * Damage hook (health decrement itself is owned by DamageSystem).
     * NOTE: this ports a JS quirk faithfully — PlayerRobot.takeDamage ALSO
     * decrements health after the DamageSystem already did, so the player
     * effectively takes double damage per beam while the AI does not.
     */
    void takeDamage(float amount, const Vector3& hitPoint) override;

    /** Ray vs the rig's hit boxes (torso, head and articulated limbs). */
    [[nodiscard]] float rayHit(const Ray& ray, float maxDist) const override {
        return rig.rayHit(ray, maxDist);
    }

    RobotRig rig;
    Vector3 position{0.0f, 0.0f, -40.0f};  // south spawn
    float yaw = 0.0f;                      // facing +Z (toward the arena center)

private:
    shared::Writer& writer_;
    const Arena* arena_;

    // Animation / damage state.
    float walkPhase_ = 0.0f;
    float raiseBlend_ = 0.0f;
};
