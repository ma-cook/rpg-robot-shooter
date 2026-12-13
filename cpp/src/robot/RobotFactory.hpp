/**
 * RobotFactory — builds the blocky humanoid robot rig shared by the player
 * robot and the AI opponent.
 *
 * Port of src/robot/RobotFactory.js, extended with articulated limbs. The rig
 * is assembled from boxes drawn with computed transform matrices (there is no
 * scene graph):
 *
 *   - torso: 1.4 x 1.2 x 0.8 box standing on the hips
 *   - head:  0.6 box with an accent visor on the front face
 *   - arms: shoulder joint -> upper arm -> elbow joint -> lower arm ->
 *     weapon mount + barrel. The shoulder and elbow pitch are driven by
 *     aimArms(): hip-fire keeps the upper arm low with a bent elbow while the
 *     forearm/weapon still points at the aim target; raising (Shift) straightens
 *     both segments into a shoulder-level aim.
 *   - legs: hip joint -> thigh -> knee joint -> shin -> ankle -> foot. poseWalk()
 *     swings the thighs and flexes the knees; the feet counter-rotate to stay
 *     level with the ground.
 *
 * Conventions the rest of the game relies on:
 *
 *   Facing — the robot faces local +Z. With `yaw` the robot looks along
 *   (sin(yaw), 0, cos(yaw)), so `yaw = atan2(dx, dz)` turns it toward (dx, dz).
 *
 *   Aiming — arm pitch is stored as an elevation (positive = up). The upper
 *   arm elevation is `aimPitch - hipDroop * (1 - armRaise)` and the forearm
 *   always points at `aimPitch`, so raising the stance to 1 gives a straight
 *   arm with no elbow bend.
 *
 *   Walk cycle — hip angles use sin(phase); knees bend during the forward
 *   swing and settle when idle.
 *
 * The rig's origin is at ground level between the feet, so
 * `position = (x, 0, z)` plants the robot on the arena floor. Every robot
 * gets its own material instances (body + accent) so damage-flash effects
 * tint them independently.
 *
 * Matrix note: raymath's MatrixMultiply(a, b) computes b * a in column-vector
 * terms, so a part rotated about X and then translated to `center` is
 * MatrixMultiply(MatrixRotateX(angle), MatrixTranslate(center)).
 */

#pragma once

#include "common.hpp"

/** Body radius used for arena collision: arena.collide(position, ROBOT_RADIUS). */
constexpr float kRobotRadius = 0.7f;

/** Height of the head/eyes above the group origin (first-person camera height). */
constexpr float kRobotEyeHeight = 2.9f;

/** Distance from a shoulder pivot to the muzzle tip, along the arm. */
constexpr float kRobotMuzzleReach = 1.18f;

/** Height of the shoulder pivots above the group origin. */
constexpr float kRobotShoulderHeight = 2.4f;

/** Rig colors passed to buildRobot (JS: { color, accentColor }). */
struct RobotColors {
    unsigned int body = 0x9aa3b2;
    unsigned int accent = 0x4da3ff;
};

class RobotRig {
public:
    /** Clamp for the arm aim pitch (positive = up), so arms never fold in. */
    static constexpr float kMaxArmPitch = 1.25f;

    explicit RobotRig(const RobotColors& colors = {});
    ~RobotRig();

    RobotRig(const RobotRig&) = delete;
    RobotRig& operator=(const RobotRig&) = delete;

    // --- Simulated pose ------------------------------------------------------
    Vector3 position{0.0f, 0.0f, 0.0f};  // feet, world space
    float yaw = 0.0f;                    // facing: +Z at yaw 0

    /** Forearm + weapon aim elevation (positive up), updated via aimArms(). */
    float armAimPitch = 0.0f;
    /** 0 = hip-fire (bent elbows), 1 = raised straight shoulder aim. */
    float armRaise = 0.0f;

    // Walk pose: hip (thigh) X rotations and knee flex (>= 0).
    float legLeftX = 0.0f;
    float legRightX = 0.0f;
    float kneeLeftX = 0.0f;
    float kneeRightX = 0.0f;

    bool visible = true;  // hidden while the FP camera sits in the head

    // --- Damage flash -------------------------------------------------------
    float flashTimer = 0.0f;

    /** Draw the full rig at the current pose (third person / AI). */
    void draw() const;

    /**
     * Draw a camera-space first-person viewmodel of the arm/weapon chain.
     * The world rig stays hidden in first person; the viewmodel sits just in
     * front of the camera and draws with depth testing enabled.
     */
    void drawFirstPerson(const Camera3D& camera) const;

    /** Shared walk animation helpers (used by PlayerRobot and AIRobot). */
    void poseWalk(float phase);
    void settleWalk(float dt);

    /** Set the arm aim elevation and raise blend (clamped). */
    void aimArms(float aimPitch, float raiseBlend);

    /** World-space muzzle tip for `left` (true) or right arm (body rig). */
    [[nodiscard]] Vector3 muzzleWorld(bool left) const;

    /** World-space muzzle tip of the first-person viewmodel. */
    [[nodiscard]] Vector3 viewMuzzleWorld(bool left, const Camera3D& camera) const;

    /**
     * Ray vs the rig's hit boxes (torso, head and articulated limb segments,
     * yaw-oriented). Returns the distance along the ray or -1.0f.
     */
    [[nodiscard]] float rayHit(const Ray& ray, float maxDist) const;

private:
    struct LegPose {
        Vector3 hip;
        Vector3 knee;
        Vector3 ankle;
        Vector3 footCenter;
        float thighPitch = 0.0f;  // X rotation of the thigh
        float shinPitch = 0.0f;   // X rotation of the shin (hip + knee)
        float footPitch = 0.0f;   // X rotation of the foot in group space
    };

    struct ArmPose {
        Vector3 shoulder;
        Vector3 elbow;
        Vector3 wrist;
        Vector3 muzzle;
        float upperPitch = 0.0f;  // X rotation of the upper arm
        float lowerPitch = 0.0f;  // X rotation of the lower arm
        float upperYaw = 0.0f;    // Y rotation of the upper arm (FP converge)
        float lowerYaw = 0.0f;    // Y rotation of the lower arm (FP converge)
    };

    void unload();

    [[nodiscard]] Vector3 localToWorld(const Vector3& local) const;
    [[nodiscard]] float shoulderElevation() const;
    [[nodiscard]] LegPose legPose(bool left) const;
    [[nodiscard]] ArmPose armPose(bool left) const;
    [[nodiscard]] ArmPose fpArmPose(bool left) const;
    void applyMaterialColors() const;

    // Skeleton dimensions.
    static constexpr float kLegHeight = 1.4f;  // hip pivot height
    static constexpr float kLegOffsetX = 0.35f;
    static constexpr float kThighLen = 0.65f;
    static constexpr float kThighWidth = 0.36f;
    static constexpr float kShinLen = 0.55f;
    static constexpr float kShinWidth = 0.30f;
    static constexpr float kFootWidth = 0.34f;
    static constexpr float kFootHeight = 0.18f;
    static constexpr float kFootLength = 0.6f;
    static constexpr float kFootForward = 0.08f;

    static constexpr float kShoulderX = 0.84f;  // (torsoW + armW) / 2
    static constexpr float kShoulderY = kRobotShoulderHeight;
    static constexpr float kShoulderZ = 0.2f;
    static constexpr float kUpperArmLen = 0.55f;
    static constexpr float kUpperArmWidth = 0.26f;
    static constexpr float kLowerArmLen = 0.45f;
    static constexpr float kLowerArmWidth = 0.22f;
    static constexpr float kBarrelLength = 0.18f;

    // Hip-fire bend applied to the shoulder (the forearm still aims exactly).
    static constexpr float kHipDroop = 0.9f;
    static constexpr float kMaxShoulderElev = 1.4f;

    // Walk-cycle tuning (shared by both robots).
    static constexpr float kWalkHipAmplitude = 0.55f;
    static constexpr float kWalkKneeAmplitude = 0.9f;
    static constexpr float kWalkSettleRate = 10.0f;

    // First-person viewmodel framing: forearms enter from the lower screen
    // corners, elbows just off-screen in hip-fire (so no shoulder/upper arm
    // bulk is visible), muzzles converging toward the crosshair. Raising the
    // arms with Shift lifts the elbows into view.
    static constexpr float kFpScale = 0.55f;
    static constexpr float kFpForwardOffset = 0.55f;
    static constexpr float kFpShoulderDrop = 0.45f;
    static constexpr float kFpShoulderX = 1.05f;
    static constexpr float kFpHipDroop = 0.45f;
    // Inward yaw and fixed upward tilt so the foreshortened forearms read as guns.
    static constexpr float kFpConverge = 0.22f;
    static constexpr float kFpForearmPitch = 0.10f;

    Color baseBody_{};
    Color baseAccent_{};
    Material bodyMaterial_{};
    Material accentMaterial_{};

    // Shared part meshes (sized at construction, transformed per frame).
    Mesh thigh_{}, shin_{}, foot_{}, joint_{}, torso_{}, head_{}, visor_{}, chest_{}, pad_{},
        upperArm_{}, lowerArm_{}, gunMount_{}, barrel_{};
};
