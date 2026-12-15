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
 *      kRobotEyeHeight) or behind and above it (third person); the player rig
 *      is hidden in first person so its own boxes don't fill the view
 *      (enemy lasers still hit — the rig is just not drawn),
 *   3. raycasts from the camera through the screen center against the arena
 *      obstacles and the AI robot's hit boxes to compute the aim point.
 *
 * Conventions (mirroring RobotFactory / PlayerRobot):
 *   - yaw = atan2(dx, dz): the robot faces local +Z, so yaw 0 looks toward +Z.
 *   - aimDirection is the normalized camera-to-target ray; in third person it
 *     differs from the look-angle direction because the camera sits behind
 *     and above the robot.
 *
 * Exposed state: { yaw, pitch, aimPoint, aimDirection, firstPerson, hitEnemy }.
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
    /** Third-person orbit: distance behind the robot and height above it. */
    static constexpr float kThirdPersonDistance = 7.0f;
    static constexpr float kThirdPersonHeight = 3.2f;
    /** Upward offset of the third-person look target from the robot origin. */
    static constexpr float kThirdPersonLookHeight = 2.4f;

    CameraController(Camera3D& camera, PlayerRobot& player, const InputManager& input,
                     const Arena& arena, const AIRobot* target,
                     const std::vector<Building>* buildings);

    /**
     * Advance the camera one frame: read input, integrate look angles, place
     * the camera, then raycast to refresh aimPoint/aimDirection/hitEnemy.
     */
    void update(float dt);

    float yaw = 0.0f;      // radians; 0 faces +Z, matching the robot rig
    float pitch = 0.0f;
    bool firstPerson = true;

    /** World point the crosshair is over (last raycast). */
    Vector3 aimPoint{0.0f, kRobotEyeHeightDefault, 10.0f};
    /** Unit direction of the current center-screen aim ray. */
    Vector3 aimDirection{0.0f, 0.0f, 1.0f};
    /** True when the current aim raycast hit the AI robot before anything else. */
    bool hitEnemy = false;

private:
    /** Refresh aimPoint/aimDirection/hitEnemy via a center-screen raycast. */
    void updateAim();

    Camera3D& camera_;
    PlayerRobot& player_;
    const InputManager& input_;
    const Arena& arena_;
    const AIRobot* target_;  // AI robot hit boxes the aim raycast should hit
    const std::vector<Building>* buildings_;  // standing pieces block the crosshair
};
