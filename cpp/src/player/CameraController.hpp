/**
 * CameraController — pointer-lock FPS/third-person camera and aim raycasting.
 *
 * Port of src/player/CameraController.js. Owns the look angles (yaw/pitch)
 * driven by InputManager's accumulated mouse deltas while the pointer is
 * locked, and toggles between first-person and third-person view with KeyV.
 *
 * Each update(dt):
 *   1. drains the mouse deltas and integrates yaw/pitch,
 *   2. positions the camera at the robot's head (first person, using
 *      kRobotEyeHeight plus the rig's crouch height offset) or behind and
 *      above it (third person); the player rig
 *      is hidden in first person so its own boxes don't fill the view
 *      (enemy lasers still hit — the rig is just not drawn),
 *   3. raycasts from the camera through the screen center against the arena
 *      obstacles and all AI hit boxes to compute the aim point. The ray (not
 *      the camera view) is rotated by the rig's walk-swagger aim angles while
 *      hip-firing, so the crosshair (reticle offset) and the shots follow the
 *      swayed ray; holding Shift settles the swagger and the ray.
 *
 * Conventions (mirroring RobotFactory / PlayerRobot):
 *   - yaw = atan2(dx, dz): the robot faces local +Z, so yaw 0 looks toward +Z.
 *   - aimDirection is the normalized camera-to-target ray; in third person it
 *     differs from the look-angle direction because the camera sits behind
 *     and above the robot.
 *
 * Exposed state: { yaw, pitch, aimPoint, aimDirection, firstPerson, hitEnemy,
 * hitAlly }. In spectator mode the camera follows a living allied AI.
 */

#pragma once

#include <vector>

#include "common.hpp"

class PlayerRobot;
class InputManager;
class Arena;
class AIRobot;
struct Building;

/** Default aim height used before the first raycast (JS: ROBOT_EYE_HEIGHT). */
constexpr float kRobotEyeHeightDefault = 2.9f;

class CameraController {
public:
    /** Mouse sensitivity: radians of look rotation per pixel of mouse movement. */
    static constexpr float kLookSensitivity = 0.0022f;
    /** Clamp for pitch so the camera can never flip over. */
    static constexpr float kMaxPitch = PI / 2.0f - 0.05f;
    /** Third-person orbit: distance behind the robot and boom height above eye level
     *  so the entire mech (head/shoulder pods down to grounded feet) stays in view. */
    static constexpr float kThirdPersonDistance = 15.5f;
    static constexpr float kThirdPersonHeight = 2.6f;
    /** Upward offset of the third-person look target from the robot origin. */
    static constexpr float kThirdPersonLookHeight = 2.4f;

    CameraController(Camera3D& camera, PlayerRobot& player, const InputManager& input,
                     const Arena& arena, const std::vector<AIRobot*>* targets,
                     const std::vector<Building>* buildings);

    void setSpectatorTarget(const AIRobot* target);
    [[nodiscard]] const AIRobot* spectatorTarget() const { return spectatorTarget_; }
    [[nodiscard]] bool spectating() const { return spectatorTarget_ != nullptr; }

    /**
     * Advance the camera one frame: read input, integrate look angles, place
     * the camera, then raycast to refresh aimPoint/aimDirection/hitEnemy.
     */
    void update(float dt);

    /**
     * Phase 1 of a frame: drain mouse deltas, integrate yaw/pitch, and handle
     * FP/TP toggling before the player moves.
     */
    void updateLook(float dt);

    /**
     * Phase 2 of a frame: snap camera position/target/up to the focus rig's
     * current-frame eyeWorld() and refresh aimPoint/aimDirection via raycast.
     */
    void syncTransformAndAim();

    float yaw = 0.0f;      // radians; 0 faces +Z, matching the robot rig
    float pitch = 0.0f;
    bool firstPerson = true;

    /** World point the crosshair is over (last raycast). */
    Vector3 aimPoint{0.0f, kRobotEyeHeightDefault, 10.0f};
    /** Unit direction of the current center-screen aim ray. */
    Vector3 aimDirection{0.0f, 0.0f, 1.0f};
    /**
     * Walk-swagger aim drift in screen pixels: where the swayed aim ray
     * crosses the screen relative to the (steady) view center. Feeds the
     * reticle so the crosshair sits exactly on the ray the shots follow.
     */
    Vector2 aimSwayPixels{0.0f, 0.0f};
    /** True when the current aim raycast hit a hostile robot before anything else. */
    bool hitEnemy = false;
    /** True when the current aim raycast hit a same-team robot. */
    bool hitAlly = false;
    [[nodiscard]] const AIRobot* hitRobot() const { return hitRobot_; }

private:
    /** Refresh aimPoint/aimDirection/hitEnemy/hitAlly via a center-screen raycast. */
    void updateAim();

    Camera3D& camera_;
    PlayerRobot& player_;
    const InputManager& input_;
    const Arena& arena_;
    const std::vector<AIRobot*>* targets_;
    const AIRobot* hitRobot_ = nullptr;
    const AIRobot* spectatorTarget_ = nullptr;
    const std::vector<Building>* buildings_;
};
