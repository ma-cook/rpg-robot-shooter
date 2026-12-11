/**
 * RobotFactory — builds the blocky humanoid robot rig shared by the player
 * robot and the AI opponent.
 *
 * Port of src/robot/RobotFactory.js. buildRobot() assembles a mech from
 * boxes; in the raylib port each part is a shared unit-size mesh drawn with a
 * computed transform matrix (there is no scene graph):
 *
 *   - torso: 1.4 x 1.2 x 0.8 box standing on the hips
 *   - head:  0.6 box with an accent visor on the front face
 *   - arm pivots at the shoulders, each holding an arm box pointing forward
 *     and a barrel; rotating a pivot on its X axis raises/lowers that arm
 *   - legs hang from hip pivots; rotating on X swings the whole leg for the
 *     walk cycle (feet ride along as children of the legs in JS; here their
 *     world transform is computed from the same hip rotation)
 *
 * Conventions the rest of the game relies on (unchanged from the JS):
 *
 *   Facing — the robot faces local +Z. With `yaw` the robot looks along
 *   (sin(yaw), 0, cos(yaw)), so `yaw = atan2(dx, dz)` turns it toward (dx, dz).
 *
 *   Aiming — the arms point along +Z when the pivot angle is 0, and positive
 *   X rotation tilts them downward, so pivotX = -pitch aims up by `pitch`.
 *
 *   Walk cycle — swing the legs with legLeftX = sin(phase) * amplitude and
 *   the opposite sign on legRight; both rotate around the hip.
 *
 * The rig's origin is at ground level between the feet, so
 * `position = (x, 0, z)` plants the robot on the arena floor. Every robot
 * gets its own material instances (body + accent) so damage-flash effects
 * tint them independently.
 */

#pragma once

#include "common.hpp"

/** Body radius used for arena collision: arena.collide(position, ROBOT_RADIUS). */
constexpr float kRobotRadius = 0.7f;

/** Height of the head/eyes above the group origin (first-person camera height). */
constexpr float kRobotEyeHeight = 2.9f;

/** Distance from a shoulder pivot to the muzzle tip, along the arm. */
constexpr float kRobotMuzzleReach = 1.18f;

/** Rig colors passed to buildRobot (JS: { color, accentColor }). */
struct RobotColors {
    unsigned int body = 0x9aa3b2;
    unsigned int accent = 0x4da3ff;
};

class RobotRig {
public:
    explicit RobotRig(const RobotColors& colors = {});
    ~RobotRig();

    RobotRig(const RobotRig&) = delete;
    RobotRig& operator=(const RobotRig&) = delete;

    // --- Simulated pose (the JS rig's group transform + joint angles) -------
    Vector3 position{0.0f, 0.0f, 0.0f};  // feet, world space
    float yaw = 0.0f;                    // facing: +Z at yaw 0
    float armPivotX = 0.0f;              // shared X rotation of both arm pivots
    float legLeftX = 0.0f;               // walk swing
    float legRightX = 0.0f;
    bool visible = true;                 // hidden while the FP camera sits in the head

    // --- Damage flash -------------------------------------------------------
    float flashTimer = 0.0f;

    /** Draw every part at the current pose. */
    void draw() const;

    /** World-space muzzle tip for `left` (true) or right arm. */
    [[nodiscard]] Vector3 muzzleWorld(bool left) const;

    /**
     * Ray vs the rig's hit boxes (torso + head, yaw-oriented). Returns the
     * distance along the ray or -1.0f. (The JS raycast was triangle-precise;
     * the port approximates the rig with its two main boxes.)
     */
    [[nodiscard]] float rayHit(const Ray& ray, float maxDist) const;

private:
    void unload();

    // Skeleton dimensions (module-private in the JS; exposed here for the
    // transform math).
    static constexpr float kLegHeight = 1.4f;
    static constexpr float kLegOffsetX = 0.35f;
    static constexpr float kShoulderX = 0.84f;  // (torsoW + armW) / 2
    static constexpr float kShoulderY = 2.4f;
    static constexpr float kShoulderZ = 0.2f;
    static constexpr float kArmLen = 1.0f;
    static constexpr float kBarrelLength = 0.18f;

    Color baseBody_{};
    Color baseAccent_{};
    Material bodyMaterial_{};
    Material accentMaterial_{};

    // Shared part meshes (unit shapes scaled by the part matrices).
    Mesh leg_{}, foot_{}, torso_{}, head_{}, visor_{}, chest_{}, pad_{}, arm_{}, barrel_{};
};
