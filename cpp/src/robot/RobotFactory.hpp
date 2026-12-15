/**
 * RobotFactory — builds the blocky humanoid robot rig shared by the player
 * robot and all AI robots.
 *
 * Port of src/robot/RobotFactory.js, extended with articulated limbs. The rig
 * is assembled from boxes drawn with computed transform matrices (there is no
 * scene graph):
 *
 *   - torso: split into two stacked boxes — a smaller lower piece (1.4 x 0.5 x
 *     0.8) carrying the legs and a larger upper piece (1.4 x 0.7 x 0.8) carrying
 *     the chest, shoulders and head. The two halves share one Torso health
 *     section but rotate independently: the lower piece and the legs pivot with
 *     `pelvisYaw` (the player twists them toward the movement direction), while
 *     the upper piece, head and arms stay on the body `yaw` (the aim direction).
 *   - head:  0.6 box with an accent visor on the front face
 *   - arms: shoulder joint -> upper arm -> elbow joint -> lower arm ->
 *     weapon mount + barrel. The shoulder and elbow pitch are driven by
 *     aimArms(): hip-fire keeps the upper arm low with a bent elbow while the
 *     forearm/weapon still points at the aim target; raising (Shift) straightens
 *     both segments into a shoulder-level aim. Destroyed arms are neither
 *     drawn nor hittable and cannot fire.
 *   - legs: hip joint -> thigh -> knee joint -> shin -> ankle -> foot. poseWalk()
 *     swings the thighs and flexes the knees; the feet counter-rotate to stay
 *     level with the ground. Destroyed legs never swing: they ease back to a
 *     neutral vertical pose and freeze.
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

/** Shared baseline stats for player and AI robots. */
constexpr float kRobotBaseSpeed = 12.0f;
constexpr float kRobotOneLegSpeedScale = 0.5f;
constexpr float kRobotNoLegSpeedScale = 0.0f;
constexpr float kRobotTorsoHealth = 100.0f;
constexpr float kRobotShield = 100.0f;

/** Rig colors passed to buildRobot (JS: { color, accentColor }). */
struct RobotColors {
    unsigned int body = 0x9aa3b2;
    unsigned int accent = 0x4da3ff;
};

/** Sectional health values shared by both robots (torso differs per robot). */
namespace robotVitals {
constexpr float kHeadHealth = 30.0f;
constexpr float kArmHealth = 40.0f;
constexpr float kLegHealth = 50.0f;
}  // namespace robotVitals

class RobotRig {
public:
    /** Clamp for the arm aim pitch (positive = up), so arms never fold in. */
    static constexpr float kMaxArmPitch = 1.25f;

    explicit RobotRig(const RobotColors& colors = {});
    ~RobotRig();

    RobotRig(const RobotRig&) = delete;
    RobotRig& operator=(const RobotRig&) = delete;

    /** Route all rig materials through the point-light shader. */
    void setShader(const Shader& shader);

    // --- Simulated pose ------------------------------------------------------
    Vector3 position{0.0f, 0.0f, 0.0f};  // feet, world space
    float yaw = 0.0f;                    // facing: +Z at yaw 0
    /**
     * Facing of the lower torso + legs (the pelvis). The player twists it
     * toward the movement direction; the upper body keeps tracking `yaw`.
     */
    float pelvisYaw = 0.0f;

    /** Forearm + weapon aim elevation (positive up), updated via aimArms(). */
    float armAimPitch = 0.0f;
    /** 0 = hip-fire (bent elbows), 1 = raised straight shoulder aim. */
    float armRaise = 0.0f;

    // Jump/jet pose blends. Physics lives in PlayerRobot; these drive the
    // shared rig animation and can be reused by AI jumpers later.
    float jumpCrouch = 0.0f;
    float jumpAirborne = 0.0f;
    float jumpjetBlend = 0.0f;
    /** Render-only vertical offset (crouch lowers the torso while feet plant). */
    float visualYOffset = 0.0f;

    // Walk pose: hip (thigh) X rotations and knee flex (>= 0).
    float legLeftX = 0.0f;
    float legRightX = 0.0f;
    float kneeLeftX = 0.0f;
    float kneeRightX = 0.0f;

    // Destroyed limbs (index 0 = left, 1 = right). Destroyed arms vanish in a
    // debris burst; destroyed legs stay visible, frozen in a neutral pose.
    bool armDestroyed[2] = {false, false};
    bool legDestroyed[2] = {false, false};

    bool visible = true;  // hidden while the FP camera sits in the head

    // --- Damage flash -------------------------------------------------------
    /** Seconds a shield-hit overlay stays visible after the last shield hit. */
    static constexpr float kShieldFlashDuration = 0.15f;
    float flashTimer = 0.0f;
    /** Shield hit flash timer (seconds). When > 0, render green shield overlay on pieces. */
    float shieldFlashTimer = 0.0f;

    // Cached shield material for overlay rendering (created once, reused)
    mutable Material shieldMaterial_;
    mutable bool shieldMaterialLoaded_ = false;

    /** Draw the full rig at the current pose (third person / AI). */
    void draw() const;

    /**
     * Draw a camera-space first-person viewmodel of the arm/weapon chain.
     * The world rig stays hidden in first person; the viewmodel sits just in
     * front of the camera and draws with depth testing enabled.
     */
    void drawFirstPerson(const Camera3D& camera) const;

    /**
     * Draw the robot pieces (body, legs, torso, arms, etc.) using the given
     * body and pelvis matrices. Extracted from draw() for reuse.
     */
    void drawRobotPieces(const Matrix& body, const Matrix& pelvis) const;

    /**
     * Draw a translucent green shield overlay on all robot pieces. The
     * overlay is the piece geometry slightly inflated, so it stays see-through
     * while clearly tinting every surviving part.
     */
    void drawShieldOverlay(const Matrix& body, const Matrix& pelvis) const;

    /** Shared walk animation helpers (used by PlayerRobot and AIRobot). */
    void poseWalk(float phase, float dt);
    void settleWalk(float dt);

    /** Jump/jet animation state. */
    void startJumpCrouch();
    void setJumpAirborne(bool airborne);
    void setJumpjetActive(bool active);
    void triggerLanding();
    void updateJumpAnimation(float dt);
    /** Add the active crouch/air/jet offsets on top of the current walk pose. */
    void poseJump();

    /** Set the arm aim elevation and raise blend (clamped). */
    void aimArms(float aimPitch, float raiseBlend);

    /** World-space muzzle tip for `left` (true) or right arm (body rig). */
    [[nodiscard]] Vector3 muzzleWorld(bool left) const;

    /** World-space thruster nozzle above the sole of `left`/right foot. */
    [[nodiscard]] Vector3 footWorld(bool left) const;

    /** World-space muzzle tip of the first-person viewmodel. */
    [[nodiscard]] Vector3 viewMuzzleWorld(bool left, const Camera3D& camera) const;

    /**
     * World-space point between a surviving arm's elbow and wrist — the burst
     * center used when that arm shatters.
     */
    [[nodiscard]] Vector3 armBurstPoint(bool left) const;

    /**
     * Ray vs the rig's hit boxes (torso halves, head and articulated limb
     * segments, oriented by body yaw or pelvis yaw). Returns the distance
     * along the ray or -1.0f; when it hits and `partOut` is non-null, the hit
     * body section is stored there. Destroyed arms are skipped.
     */
    [[nodiscard]] float rayHit(const Ray& ray, float maxDist,
                               RobotPart* partOut = nullptr) const;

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

    /**
     * Shared piece renderer. Uses `overrideMaterial` for every piece when
     * non-null (shield overlay), otherwise the body/accent pair. `scale`
     * enlarges each piece about its own center so overlay shells pass the
     * depth test against the base geometry.
     */
    void drawParts(const Matrix& body, const Matrix& pelvis, const Material* overrideMaterial,
                   float scale) const;

    void unload();

    [[nodiscard]] Vector3 localToWorld(const Vector3& local) const;
    /** Pelvis-space variant: rotates around Y by pelvisYaw instead of yaw. */
    [[nodiscard]] Vector3 localToWorldPelvis(const Vector3& local) const;
    [[nodiscard]] float shoulderElevation() const;
    [[nodiscard]] LegPose legPose(bool left) const;
    [[nodiscard]] ArmPose armPose(bool left) const;
    [[nodiscard]] ArmPose fpArmPose(bool left) const;
    void applyMaterialColors() const;

    /** Overlay shell scale: slightly larger than the body so it is not z-fighting. */
    static constexpr float kShieldOverlayScale = 1.05f;

    // Skeleton dimensions.
    static constexpr float kLegHeight = 1.4f;  // hip pivot height
    static constexpr float kLegOffsetX = 0.40f;  // wider stance
    static constexpr float kThighLen = 0.75f;
    static constexpr float kThighWidth = 0.44f;
    static constexpr float kShinLen = 0.65f;
    static constexpr float kShinWidth = 0.36f;
    static constexpr float kFootWidth = 0.40f;
    static constexpr float kFootHeight = 0.22f;
    static constexpr float kFootLength = 0.70f;
    static constexpr float kFootForward = 0.10f;

    // Split torso: thinner torso - smaller lower piece, larger upper piece
    static constexpr float kTorsoBottomHeight = 0.5f;
    static constexpr float kTorsoTopHeight = 0.7f;
    static constexpr float kTorsoWidth = 1.0f;   // thinner torso (was 1.4)
    static constexpr float kTorsoDepth = 0.6f;   // thinner torso (was 0.8)
    static constexpr float kTorsoBottomY = kLegHeight + kTorsoBottomHeight * 0.5f;   // 1.65
    static constexpr float kTorsoTopY = kLegHeight + kTorsoBottomHeight +
                                        kTorsoTopHeight * 0.5f;                      // 2.25

    // Torso top is narrower than bottom
    static constexpr float kTorsoTopWidth = 0.9f;
    static constexpr float kTorsoTopDepth = 0.55f;

    static constexpr float kShoulderX = 0.65f;  // narrower shoulders
    static constexpr float kShoulderY = kRobotShoulderHeight;
    static constexpr float kShoulderZ = 0.15f;
    static constexpr float kUpperArmLen = 0.65f;
    static constexpr float kUpperArmWidth = 0.32f;
    static constexpr float kLowerArmLen = 0.55f;
    static constexpr float kLowerArmWidth = 0.28f;
    static constexpr float kBarrelLength = 0.18f;

    // Hip-fire bend applied to the shoulder (the forearm still aims exactly).
    static constexpr float kHipDroop = 0.9f;
    static constexpr float kMaxShoulderElev = 1.4f;

    // Walk-cycle tuning (shared by both robots).
    static constexpr float kWalkHipAmplitude = 0.55f;
    static constexpr float kWalkKneeAmplitude = 0.9f;
    static constexpr float kWalkSettleRate = 10.0f;

    // Jump/jet pose tuning.
    static constexpr float kJumpCrouchBend = 0.52f;
    static constexpr float kJumpCrouchDrop = 0.18f;
    static constexpr float kJumpAirTuck = 0.30f;
    static constexpr float kJumpAirKnee = 0.62f;
    static constexpr float kJumpCrouchDecay = 4.5f;
    static constexpr float kJumpAirBlendRate = 10.0f;
    static constexpr float kJumpjetBlendRate = 14.0f;

    bool airborneTarget_ = false;
    bool jumpjetTarget_ = false;

    // First-person viewmodel framing: forearms enter from the lower screen
    // corners, elbows just off-screen in hip-fire (so no shoulder/upper arm
    // bulk is visible), muzzles converging toward the crosshair. Raising the
    // arms with Shift lifts the elbows into view.
    static constexpr float kFpScale = 0.55f;
    static constexpr float kFpForwardOffset = 0.55f;
    static constexpr float kFpShoulderDrop = 0.50f;  // slightly more drop for bigger arms
    static constexpr float kFpShoulderX = 1.15f;    // wider for bigger arms
    static constexpr float kFpHipDroop = 0.50f;
    // Inward yaw and fixed upward tilt so the foreshortened forearms read as guns.
    static constexpr float kFpConverge = 0.25f;     // more convergence for longer arms
    static constexpr float kFpForearmPitch = 0.12f; // slightly more pitch

    Color baseBody_{};
    Color baseAccent_{};
    Shader defaultShader_{};
    Material bodyMaterial_{};
    Material accentMaterial_{};

    // Shared part meshes (sized at construction, transformed per frame).
    Mesh thigh_{}, shin_{}, foot_{}, joint_{}, torsoBottom_{}, torsoTop_{}, head_{}, visor_{},
        chest_{}, pad_{}, upperArm_{}, lowerArm_{}, gunMount_{}, barrel_{};

    // Detail meshes for industrial/mech aesthetic
    Mesh torsoPanel1_{}, torsoPanel2_{}, torsoPanel3_{}, torsoPanel4_{}, torsoPanel5_{}, torsoPanel6_{};
    Mesh vent1_{}, vent2_{}, vent3_{}, vent4_{}, vent5_{}, vent6_{};
    Mesh shoulderPlateL_{}, shoulderPlateR_{};
    Mesh elbowPiston1_{}, elbowPiston2_{}, elbowJoint_{};
    Mesh kneePiston1_{}, kneePiston2_{}, kneeArmor_{};
    Mesh ankleActuator_{};
    Mesh hipServo_{};
    Mesh cableThigh_{}, cableShin_{}, cableUpperArm_{}, cableLowerArm_{};
    Mesh chestDisplay_{};
    Mesh backpack_{};
    Mesh helmetVentL_{}, helmetVentR_{};
    Mesh visorStrip1_{}, visorStrip2_{}, visorStrip3_{};
    Mesh torsoSeam_{};
    Mesh barrelVent1_{}, barrelVent2_{};
    Mesh torsoSidePanel1_{}, torsoSidePanel2_{};
    Mesh torsoHPanel1_{}, torsoHPanel2_{};
    Mesh torsoBottomVent1_{}, torsoBottomVent2_{}, torsoBottomVent3_{}, torsoBottomVent4_{};
};
