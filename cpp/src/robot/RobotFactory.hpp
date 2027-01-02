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
 *   - head:  0.6 box on a seated neck block (seals the gap above the torso)
 *     with an accent visor block seated into the front face
 *   - arms: shoulder joint -> upper arm -> elbow joint -> lower arm ->
 *     weapon mount + barrel. The shoulder and elbow pitch are driven by
 *     aimArms(): hip-fire keeps the upper arm low with a bent elbow while the
 *     forearm/weapon still points at the aim target; raising (Shift) straightens
 *     both segments into a shoulder-level aim. Both segments also yaw outward
 *     from the body by kArmSplay. Destroyed arms are neither drawn nor
 *     hittable and cannot fire.
 *   - legs: hip joint -> thigh -> knee joint -> shin -> ankle -> foot. poseWalk()
 *     swings the thighs and flexes the knees; the feet counter-rotate to stay
 *     level with the ground. With aimBlend (Shift stance) the gait blends into
 *     a lateral side-step shuffle: the legs splay out and lift alternately in
 *     the pelvis frame while the pelvis faces the aim direction. Destroyed
 *     legs never swing: they ease back to a neutral vertical pose and freeze.
 *
 *   Walk swagger — while walking, poseWalk also drives a slight upper-body
 *   roll/sway/bob (and matching aim-sway angles, exposed for the camera/aim
 *   ray) scaled by (1 - aimBlend); the legs stay planted and the aim blend
 *   kills all of it for a steady shoulder aim.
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
 * The skeleton dimensions and robot stats come from a `RobotBuild` profile
 * (standardBuild() / heavyBuild()), so the same rig code draws the standard
 * humanoid robot and the heavy squat bird robot (bird profile: short thick
 * legs, broad low torso, beaked head) with class-scaled hit boxes.
 *
 * Matrix note: raymath's MatrixMultiply(a, b) computes b * a in column-vector
 * terms, so a part rotated about X and then translated to `center` is
 * MatrixMultiply(MatrixRotateX(angle), MatrixTranslate(center)).
 */

#pragma once

#include <memory>

#include "common.hpp"

/** Body radius used for arena collision: arena.collide(position, ROBOT_RADIUS). */
constexpr float kRobotRadius = 0.7f;

/** Height of the head/eyes above the group origin (first-person camera height). */
constexpr float kRobotEyeHeight = 2.9f;

/** Max full body height across classes (giant heavy ~9.9u + crest margin):
 *  the conservative body-band cap for arena/collapse broad-phase tests. */
constexpr float kRobotTopHeight = 10.6f;

/** Distance from a shoulder pivot to the muzzle tip, along the arm. */
constexpr float kRobotMuzzleReach = 1.18f;

/** Height of the shoulder pivots above the group origin. */
constexpr float kRobotShoulderHeight = 2.4f;

/** Shared baseline stats for player and AI robots. */
constexpr float kRobotBaseSpeed = 12.0f;
constexpr float kRobotOneLegSpeedScale = 0.5f;
constexpr float kRobotNoLegSpeedScale = 0.0f;
constexpr float kRobotTorsoHealth = 250.0f;  // 2x (was 125)
constexpr float kRobotShield = 200.0f;       // 2x (was 100)

/**
 * Shared movement tuning for player and AI robots: dash, jump/jumpjets,
 * crouch and the ground-height step limit. Both robots run the same mobility
 * state machines with these numbers (player parity).
 */
namespace robotMove {
constexpr float kDashSpeedScale = 2.5f;       // SR2 baseline dash speed multiplier (12 * 2.5 = 30 u/s)
constexpr float kNoLegDashSpeedScale = 0.5f;  // half-speed dash when both legs are destroyed
constexpr float kDashDuration = 0.70f;        // SR2 baseline max dash duration (30 * 0.70 = 21 u)
constexpr float kDashFuelMax = 1.0f;          // full dash energy bar
constexpr float kDashFuelCost = 0.30f;        // 30% of dash bar per full-distance dash
constexpr float kDashCooldown = 3.9f;         // seconds to refill full bar (+30% over 3.0s)
constexpr float kSr2DashSpeed = kRobotBaseSpeed * kDashSpeedScale;         // 30.0 u/s
constexpr float kSr2DashDistance = kSr2DashSpeed * kDashDuration;          // 21.0 u
constexpr float kSr1DashSpeed = kSr2DashSpeed * 1.30f;                     // 39.0 u/s (+30%)
constexpr float kSr1DashDistance = kSr2DashDistance * 1.30f;               // 27.3 u (+30%)
constexpr float kJumpHeight = 1.45f;          // healthy jump apex (world units)
constexpr float kJumpGravity = 22.0f;      // ballistic gravity
constexpr float kJumpTerminalFall = 30.0f; // max fall speed
constexpr float kJumpjetFuelMax = 5.0f;    // jumpjet fuel seconds
constexpr float kJumpjetRegenDelay = 20.0f;
constexpr float kJumpjetRegenRate = 0.25f;
constexpr float kJumpjetThrust = 34.0f;
constexpr float kJumpjetMaxRise = 8.0f;    // max rise speed while jetting
constexpr float kCrouchSpeedScale = 0.25f; // walk multiplier while crouched
constexpr float kBackwardWalkSpeedScale = 0.50f;  // reverse walking is half forward speed
constexpr float kPelvisTurn180Seconds = 1.50f;    // 1.5 s for legs to turn 180 deg (right <-> left)
constexpr float kPelvisTurnSpeed = PI / kPelvisTurn180Seconds;  // ~2.094 rad/s (120 deg/s)
constexpr float kLegTurnaroundTriggerRad = 2.18f; // ~125 deg: only near-opposite reversals (e.g. L <-> R) hold-and-pivot
constexpr float kLegWalkAlignStopRad = 0.56f;     // ~32 deg: hold walk during an active 180-deg turnaround
constexpr float kLegWalkAlignFullRad = 0.22f;     // ~12.6 deg: ramp smoothly into full stride
constexpr float kMaxStepUp = 0.5f;         // climbable height without a jump

/** Shortest absolute angular distance between two yaw angles (in [0, PI]). */
inline float absYawDiff(float a, float b) {
    return std::fabs(std::atan2(std::sin(a - b), std::cos(a - b)));
}

/** Advance pelvis/leg yaw toward `targetYaw` at constant kPelvisTurnSpeed (180 deg in 1.5 s). */
inline float stepPelvisYaw(float currentYaw, float targetYaw, float dt,
                           float* deltaAppliedOut = nullptr) {
    float dyaw = std::atan2(std::sin(targetYaw - currentYaw),
                            std::cos(targetYaw - currentYaw));
    if (std::fabs(std::fabs(dyaw) - PI) < 1e-3f) {
        dyaw = PI;
    }
    const float maxStep = kPelvisTurnSpeed * std::max(0.0f, dt);
    const float step = std::clamp(dyaw, -maxStep, maxStep);
    if (deltaAppliedOut != nullptr) *deltaAppliedOut = step;
    const float next = currentYaw + step;
    return std::atan2(std::sin(next), std::cos(next));
}

/**
 * Walk translation scale based on how closely the legs (`pelvisYaw`) have turned
 * to match `targetPelvisYaw`: 0 while turning around (> ~32 deg), ramping smoothly
 * to 1 once aligned so the robot pivots its legs before walking off.
 */
inline float legWalkAlignmentScale(float pelvisYaw, float targetPelvisYaw) {
    const float err = absYawDiff(targetPelvisYaw, pelvisYaw);
    if (err >= kLegWalkAlignStopRad) return 0.0f;
    if (err <= kLegWalkAlignFullRad) return 1.0f;
    return (kLegWalkAlignStopRad - err) / (kLegWalkAlignStopRad - kLegWalkAlignFullRad);
}

/**
 * Update the reversal-pivot latch and return the grounded walk speed multiplier.
 * Orthogonal/diagonal transitions (W/S <-> A/D, <= ~90 deg) keep moving smoothly
 * at full speed while the legs curve into the new heading. Near-opposite reversals
 * (e.g. Left <-> Right, >= ~125 deg) latch `turningAround` so the robot pivots its
 * legs in place until aligned before striding off in the opposite direction.
 */
inline float updateTurnaroundWalkScale(bool& turningAround, float prevPelvisYaw,
                                       float nextPelvisYaw, float targetPelvisYaw) {
    const float prevErr = absYawDiff(targetPelvisYaw, prevPelvisYaw);
    const float nextErr = absYawDiff(targetPelvisYaw, nextPelvisYaw);
    if (prevErr >= kLegTurnaroundTriggerRad) {
        turningAround = true;
    }
    if (turningAround && nextErr <= kLegWalkAlignFullRad) {
        turningAround = false;
    }
    return turningAround ? legWalkAlignmentScale(nextPelvisYaw, targetPelvisYaw) : 1.0f;
}
}  // namespace robotMove

/**
 * Ram damage rate while a moving robot pushes into a standing building piece:
 * damage per second = intended movement speed (u/s) * this factor. Walking at
 * 12 u/s grinds a 50 hp wall panel in ~1.4 s of pushing. A dashing robot
 * obliterates the contacted piece on the first contact frame.
 * Standing still against a piece deals no damage.
 */
constexpr float kRamDamagePerSpeedSecond = 3.0f;

/** Rig colors passed to buildRobot (JS: { color, accentColor }). */
struct RobotColors {
    unsigned int body = 0x222b38;    // deep polished dark gunmetal-cobalt steel
    unsigned int accent = 0x3ba4ff;  // electric cyan-blue trim
};

/** Sectional health values shared by both robots (doubled across all classes; head +30%). */
namespace robotVitals {
constexpr float kHeadHealth = 97.5f;   // +30% over 75.0 (was 37.5 -> 75.0 -> 97.5)
constexpr float kArmHealth = 100.0f;   // 2x (was 50)
constexpr float kLegHealth = 125.0f;   // 2x (was 62.5)
}  // namespace robotVitals

/** Robot classes: SR1/SR2/SR3 small mechs, MR1/MR2/MR3 medium mechs, Large siege mech, and Titan boss. */
enum class RobotClass {
    Standard,   // SR2 — baseline small mech (dual handguns)
    Heavy,      // MR2 — baseline medium mech (two-handed laser rifle + right shoulder rocket)
    Large,      // Large siege mech (dual rifles + quad lasers + dual rockets)
    Titan,      // Titan boss mech (dual 100/s gatlings + artillery + shoulder turret)
    ScoutSR1,   // SR1 — agile recon small mech (-30% HP/shield, +30% speed/dash/jumpjet)
    SmallSR3,   // SR3 — heavy armored small mech (+30% HP/shield, -30% speed/dash, dual shoulder missiles)
    MediumMR1,  // MR1 — scout medium mech (+30% speed/dash, -30% HP/shield, rifle + left-shoulder rifle)
    MediumMR3,  // MR3 — heavy medium mech (-30% speed/dash, +30% HP/shield, rifle + shoulder rifle + rocket)
};

/** Short class designation for UI, loadouts, and telemetry. */
[[nodiscard]] inline const char* robotClassDesignation(RobotClass cls) {
    switch (cls) {
        case RobotClass::ScoutSR1:  return "SR1";
        case RobotClass::Standard:  return "SR2";
        case RobotClass::SmallSR3:  return "SR3";
        case RobotClass::MediumMR1: return "MR1";
        case RobotClass::Heavy:     return "MR2";
        case RobotClass::MediumMR3: return "MR3";
        case RobotClass::Large:     return "LARGE";
        case RobotClass::Titan:     return "TITAN";
    }
    return "SR2";
}

/** Named chassis & propulsion parts for a robot class.
 *  SR1 and SR2 have distinct named chassis/limb/jumpjet parts, while sharing
 *  the same engine/reactor (`MK-I FUSION CORE`) since their energy pools match. */
struct ChassisPartNames {
    const char* designation = "SR2";
    const char* head = "SR2-V2 TACTICAL HEAD";
    const char* torso = "SR2-C2 ARMORED CORE";
    const char* leftArm = "SR2-A2 SERVO ARM";
    const char* rightArm = "SR2-A2 SERVO ARM";
    const char* leftLeg = "SR2-L2 STRIDE LEG";
    const char* rightLeg = "SR2-L2 STRIDE LEG";
    const char* reactor = "MK-I FUSION CORE";
    const char* jumpJets = "SR2-J2 THRUST PACK";
};

[[nodiscard]] inline ChassisPartNames chassisPartNamesFor(RobotClass cls) {
    switch (cls) {
        case RobotClass::ScoutSR1:
            return ChassisPartNames{
                "SR1",
                "SR1-R1 RECON HEAD",
                "SR1-C1 AERO FRAME",
                "SR1-A1 LIGHT ARM",
                "SR1-A1 LIGHT ARM",
                "SR1-L1 SPRINT LEG",
                "SR1-L1 SPRINT LEG",
                "MK-I FUSION CORE",   // Shared engine/reactor with SR2
                "SR1-J1 VECTOR JETS",
            };
        case RobotClass::Standard:
        default:
            return ChassisPartNames{
                "SR2",
                "SR2-V2 TACTICAL HEAD",
                "SR2-C2 ARMORED CORE",
                "SR2-A2 SERVO ARM",
                "SR2-A2 SERVO ARM",
                "SR2-L2 STRIDE LEG",
                "SR2-L2 STRIDE LEG",
                "MK-I FUSION CORE",   // Shared engine/reactor with SR1
                "SR2-J2 THRUST PACK",
            };
    }
}

/** Handheld weapon loadout carried by each robot class. */
enum class WeaponLoadout {
    DualPistols = 0,  // SR2 Small (Standard): mechanical hands holding pistols in both hands (200u, 5 dmg)
    TwoHandedRifle,   // Medium (Heavy): two-handed rifle at hip (walk/idle) or shoulder (aim) (350u, 8 dmg)
    DualRifles,       // Large: heavy rifles held in both hands + 2 dorsal cannons (350u, 8 dmg)
    DualGatlings,     // Titan: heavy rotary 6-barrel laser gatling guns held in both hands (300u, 100/s)
    TwoHandedPistol,  // SR1 Small Scout: single tactical handgun gripped with both hands (200u, 5 dmg)
};

/** Equippable Dash Drive thruster module specification (sets speed, max distance, & energy cost). */
struct DashPartSpec {
    const char* name = "NONE";
    const char* shortLabel = "NONE";
    float speedUnitsPerSec = 0.0f;   // full healthy dash speed (u/s)
    float maxDistanceUnits = 0.0f;   // max travel distance per hold-dash burst (u)
    float energyCost = 0.0f;         // dash energy bar cost for a full-distance dash
    bool enabled = false;
};

[[nodiscard]] inline DashPartSpec dashPartSpecNone() {
    return DashPartSpec{"NONE", "NONE", 0.0f, 0.0f, 0.0f, false};
}

/** Standard SR2 Dash Drive (also fitted to Medium and Large chassis). */
[[nodiscard]] inline DashPartSpec dashPartSpecSR2() {
    return DashPartSpec{
        "SR2-D2 Dash Drive",
        "SR2 DASH",
        robotMove::kSr2DashSpeed,
        robotMove::kSr2DashDistance,
        robotMove::kDashFuelCost,
        true,
    };
}

/** High-output SR1 Recon Vector Dash (+30% dash speed & +30% max distance over SR2). */
[[nodiscard]] inline DashPartSpec dashPartSpecSR1() {
    return DashPartSpec{
        "SR1-D1 Vector Dash",
        "SR1 DASH",
        robotMove::kSr1DashSpeed,
        robotMove::kSr1DashDistance,
        robotMove::kDashFuelCost,
        true,
    };
}

/** Tier 2 SR2 Dash Drive (+30% speed, +30% max distance, -30% energy cost). */
[[nodiscard]] inline DashPartSpec dashPartSpecSR2T2() {
    return DashPartSpec{
        "SR2-D2 Dash Drive T2",
        "SR2 DASH T2",
        robotMove::kSr2DashSpeed * 1.30f,
        robotMove::kSr2DashDistance * 1.30f,
        robotMove::kDashFuelCost * 0.70f,
        true,
    };
}

/** Tier 2 SR1 Vector Dash (+30% speed, +30% max distance, -30% energy cost). */
[[nodiscard]] inline DashPartSpec dashPartSpecSR1T2() {
    return DashPartSpec{
        "SR1-D1 Vector Dash T2",
        "SR1 DASH T2",
        robotMove::kSr1DashSpeed * 1.30f,
        robotMove::kSr1DashDistance * 1.30f,
        robotMove::kDashFuelCost * 0.70f,
        true,
    };
}

/** Scout MR1 Medium Dash (+30% dash speed & +30% max distance over MR2/SR2). */
[[nodiscard]] inline DashPartSpec dashPartSpecMR1() {
    return DashPartSpec{
        "MR1-D1 Recon Dash",
        "MR1 DASH",
        robotMove::kSr2DashSpeed * 1.30f,
        robotMove::kSr2DashDistance * 1.30f,
        robotMove::kDashFuelCost,
        true,
    };
}

/** Tier 2 MR1 Medium Scout Dash. */
[[nodiscard]] inline DashPartSpec dashPartSpecMR1T2() {
    return DashPartSpec{
        "MR1-D1 Recon Dash T2",
        "MR1 DASH T2",
        robotMove::kSr2DashSpeed * 1.30f * 1.30f,
        robotMove::kSr2DashDistance * 1.30f * 1.30f,
        robotMove::kDashFuelCost * 0.70f,
        true,
    };
}

/** Heavy MR3 Medium Dash (-30% dash speed & -30% max distance vs MR2). */
[[nodiscard]] inline DashPartSpec dashPartSpecMR3() {
    return DashPartSpec{
        "MR3-D3 Heavy Dash",
        "MR3 DASH",
        robotMove::kSr2DashSpeed * 0.70f,
        robotMove::kSr2DashDistance * 0.70f,
        robotMove::kDashFuelCost,
        true,
    };
}

/** Tier 2 MR3 Medium Heavy Dash. */
[[nodiscard]] inline DashPartSpec dashPartSpecMR3T2() {
    return DashPartSpec{
        "MR3-D3 Heavy Dash T2",
        "MR3 DASH T2",
        robotMove::kSr2DashSpeed * 0.70f * 1.30f,
        robotMove::kSr2DashDistance * 0.70f * 1.30f,
        robotMove::kDashFuelCost * 0.70f,
        true,
    };
}

/** Heavy SR3 Small Dash (-30% dash speed & -30% max distance vs SR2). */
[[nodiscard]] inline DashPartSpec dashPartSpecSR3() {
    return DashPartSpec{
        "SR3-D3 Armored Dash",
        "SR3 DASH",
        robotMove::kSr2DashSpeed * 0.70f,
        robotMove::kSr2DashDistance * 0.70f,
        robotMove::kDashFuelCost,
        true,
    };
}

/** Tier 2 SR3 Small Heavy Dash. */
[[nodiscard]] inline DashPartSpec dashPartSpecSR3T2() {
    return DashPartSpec{
        "SR3-D3 Armored Dash T2",
        "SR3 DASH T2",
        robotMove::kSr2DashSpeed * 0.70f * 1.30f,
        robotMove::kSr2DashDistance * 0.70f * 1.30f,
        robotMove::kDashFuelCost * 0.70f,
        true,
    };
}

/**
 * Per-slot equipment tier levels:
 *   - Tier 2 Weapons: +20% better stats / -20% energy & cooldown (kTier2StatMult / kTier2CostMult)
 *   - Tier 2 Robot Chassis & Internal Parts: +30% better stats / -30% dash energy cost
 *     (kTier2PartStatMult / kTier2PartCostMult)
 * Shared by PlayerRobot (from MechLoadout), Ally companion (from AllyFactorySystem),
 * and Small/Medium New Game AI robots (30% chance to spawn/fabricate with Tier 2 parts).
 */
struct RobotPartTiers {
    static constexpr float kTier2StatMult = 1.20f;
    static constexpr float kTier2CostMult = 0.80f;
    static constexpr float kTier2PartStatMult = 1.30f;
    static constexpr float kTier2PartCostMult = 0.70f;

    int head = 1;
    int torso = 1;
    int armL = 1;
    int armR = 1;
    int legL = 1;
    int legR = 1;
    int reactor = 1;
    int jumpJets = 1;
    int dash = 1;
    int handWeapon = 1;
    int shoulderRocket = 1;
    int shoulderMissile = 1;

    [[nodiscard]] int tier2Count() const {
        int n = 0;
        if (head >= 2) ++n;
        if (torso >= 2) ++n;
        if (armL >= 2) ++n;
        if (armR >= 2) ++n;
        if (legL >= 2) ++n;
        if (legR >= 2) ++n;
        if (reactor >= 2) ++n;
        if (jumpJets >= 2) ++n;
        if (dash >= 2) ++n;
        if (handWeapon >= 2) ++n;
        if (shoulderRocket >= 2) ++n;
        if (shoulderMissile >= 2) ++n;
        return n;
    }

    [[nodiscard]] bool hasAnyTier2() const { return tier2Count() > 0; }
};

/**
 * Full skeleton + stat profile for one robot class. Every mesh and hit box in
 * the rig is generated from these numbers, so a class change rescales the
 * whole body. Default construction yields the standard SR2 humanoid build.
 */
struct RobotBuild {
    RobotClass robotClass = RobotClass::Standard;
    WeaponLoadout weaponLoadout = WeaponLoadout::DualPistols;
    RobotColors colors{};
    ChassisPartNames partNames{};
    DashPartSpec dashPart = dashPartSpecSR2();

    // -- Stats --
    float speed = kRobotBaseSpeed;
    float torsoHealth = kRobotTorsoHealth;
    float headHealth = robotVitals::kHeadHealth;
    float armHealth = robotVitals::kArmHealth;
    float legHealth = robotVitals::kLegHealth;
    float shield = kRobotShield;
    float maxEnergy = kLaserEnergyMax;
    float energyRegen = kLaserEnergyRegen;
    float maxDashFuel = robotMove::kDashFuelMax;
    float maxJumpjetFuel = robotMove::kJumpjetFuelMax;
    float weaponRange = 200.0f;       // 200u pistol, 350u rifle
    float weaponDamage = 5.0f;        // 5 pistol, 8 (+3) rifle
    bool shoulderLasers = false;      // true on 4-laser Large robots
    bool shoulderLaserLeft = false;   // left-shoulder mounted laser rifle (MR1 & MR3)
    bool shoulderRocketRight = false; // visible shoulder-mounted rocket on right shoulder
    bool shoulderRocketLeft = false;  // visible shoulder-mounted rocket on left shoulder
    bool shoulderMissileRight = false; // visible 3-cell homing missile pod on right shoulder
    bool shoulderMissileLeft = false;  // visible 3-cell homing missile pod on left shoulder
    bool shoulderArtillery = false;   // Titan right-shoulder heavy arching artillery cannon (500u)
    bool shoulderTurret = false;      // Titan left-shoulder independent dual-rifle tracking turret

    // -- Skeleton dimensions (defaults = sleek standard humanoid build) --
    // Note: thighLen + shinLen == legHeight - footHeight so the standing ankle
    // sits at y = footHeight and the foot sole rests flush at y = 0.0 (never
    // buried below ground/roads/floors).
    float legHeight = 1.4f;     // hip pivot height
    float legOffsetX = 0.38f;   // athletic stance
    float thighLen = 0.64f;
    float thighWidth = 0.38f;
    float shinLen = 0.56f;
    float shinWidth = 0.30f;
    float footWidth = 0.34f;
    float footHeight = 0.20f;
    float footLength = 0.72f;
    float footForward = 0.12f;
    float torsoBottomHeight = 0.5f;
    float torsoTopHeight = 0.7f;
    float torsoWidth = 0.90f;
    float torsoDepth = 0.54f;
    float torsoTopWidth = 1.02f;
    float torsoTopDepth = 0.58f;
    float shoulderX = 0.64f;
    float shoulderY = kRobotShoulderHeight;
    float shoulderZ = 0.12f;
    float upperArmLen = 0.65f;
    float upperArmWidth = 0.28f;
    float lowerArmLen = 0.55f;
    float lowerArmWidth = 0.25f;
    float barrelLength = 0.24f;
    float headWidth = 0.38f;
    float headHeight = 0.40f;
    float headDepth = 0.52f;
    bool bird = false;  // aerodynamic avian cowl/crest head instead of visor helmet

    // -- Derived frame (recomputed by heavyBuild(); standard values here) --
    float radius = kRobotRadius;      // arena collision radius
    float eyeHeight = kRobotEyeHeight;
    float topHeight = kRobotTopHeight;
    float torsoBottomY = 1.65f;  // center of the lower torso box
    float torsoTopY = 2.25f;     // center of the upper torso box
    float headY = kRobotEyeHeight;
};

/** Standard SR2 humanoid skeleton + stats. */
[[nodiscard]] RobotBuild standardBuild();

/** Thinner, agile SR1 scout small robot (-30% HP/shield, +30% speed/dash/jumpjet,
 *  same energy pool, single handgun held with both hands, distinct aero head & visor). */
[[nodiscard]] RobotBuild scoutSR1Build();

/** Heavy armored SR3 small robot (+30% HP/shield, -30% speed/dash energy/dash distance,
 *  dual pistols + shoulder-mounted homing missiles on BOTH shoulders). */
[[nodiscard]] RobotBuild smallSR3Build();

/** Baseline MR2 medium robot (two-handed laser rifle + right shoulder rocket). */
[[nodiscard]] RobotBuild heavyBuild();

/** Scout MR1 medium robot (+30% speed/dash energy/dash distance, -30% HP/shield vs MR2,
 *  laser rifle + left-shoulder mounted laser rifle). */
[[nodiscard]] RobotBuild mediumMR1Build();

/** Heavy MR3 medium robot (-30% speed/dash energy/dash distance, +30% HP/shield vs MR2,
 *  laser rifle + left-shoulder mounted laser rifle + right-shoulder rocket pod). */
[[nodiscard]] RobotBuild mediumMR3Build();

/** Colossal quad-laser Siege Large robot (2x standard height, 0.5x speed, 2x HP/shield/energy, 4 lasers). */
[[nodiscard]] RobotBuild largeBuild();

/** Towering Titan Class warlord (1.5x Large height, 2x Large HP/shield/energy, -30% Large speed,
 *  dual 100/s hand gatlings, right-shoulder 500u arcing artillery cannon, left-shoulder dual-rifle turret). */
[[nodiscard]] RobotBuild titanBuild();

/** Build profile for a robot class. */
[[nodiscard]] inline RobotBuild buildForClass(RobotClass robotClass) {
    switch (robotClass) {
        case RobotClass::ScoutSR1:  return scoutSR1Build();
        case RobotClass::SmallSR3:  return smallSR3Build();
        case RobotClass::MediumMR1: return mediumMR1Build();
        case RobotClass::Heavy:     return heavyBuild();
        case RobotClass::MediumMR3: return mediumMR3Build();
        case RobotClass::Large:     return largeBuild();
        case RobotClass::Titan:     return titanBuild();
        case RobotClass::Standard:  break;
    }
    return standardBuild();
}

/**
 * Render LOD for one rig (see rigLodTier). A full rig issues ~87 individual
 * mesh draws, so distant robots drop detail: Core keeps the skeleton silhouette
 * (~25 draws), Box hands rendering to the caller, which emits a single batched
 * cube through the world pass instead.
 */
enum class RigLod {
    Full,  // every part (< kRigLodMidDistance)
    Core,  // core skeleton only (< kRigLodFarDistance)
    Box,   // no rig draws; caller renders a stand-in cube
};

constexpr float kRigLodMidDistance = 60.0f;   // full detail below this
constexpr float kRigLodFarDistance = 150.0f;  // core detail below this, box above

/** Render tier for a camera-space distance. */
[[nodiscard]] inline RigLod rigLodTier(float distance) {
    if (distance < kRigLodMidDistance) return RigLod::Full;
    if (distance < kRigLodFarDistance) return RigLod::Core;
    return RigLod::Box;
}

class RobotRig {
public:
    /** Clamp for upward arm aim pitch (positive = up, ~72 deg). */
    static constexpr float kMaxArmPitch = 1.25f;
    /** Clamp for downward arm aim pitch (~68 deg down). */
    static constexpr float kMaxArmDownPitch = 1.18f;
    /** Realistic shoulder horizontal ROM: outward swing (~75 deg) & inward cross-chest (~28 deg). */
    static constexpr float kArmMaxOutwardYaw = 1.31f;
    static constexpr float kArmMaxInwardYaw = 0.49f;
    /** Realistic two-handed weapon horizontal sweep ROM (~45 deg rifle, ~52 deg pistol). */
    static constexpr float kTwoHandRifleMaxYaw = 0.78f;
    static constexpr float kTwoHandPistolMaxYaw = 0.91f;
    /** Walk-cycle hip swing amplitude (rad) & weighty mech cadence multiplier. */
    static constexpr float kWalkHipAmplitude = 0.62f;
    static constexpr float kWalkCadenceScale = 0.58f;

    explicit RobotRig(const RobotBuild& build = standardBuild());
    ~RobotRig();

    /** Ensure shared GPU limb/weapon meshes for the current class & palette are resident. */
    void prewarmMeshes() const;

    /** Release process-wide cached SharedMeshes once before CloseWindow(). */
    static void releaseProcessCache();

    /**
     * Lift FastLimbDrawer state (shader, view/proj matrices, texture slot,
     * vertex-color mode) across an entire pass of articulated robots so GL
     * state binds ONCE per frame instead of once per robot.
     */
    static void beginFastBatch(const Shader& shader);
    static void endFastBatch();

    /** The skeleton/stat profile this rig was built from. */
    [[nodiscard]] const RobotBuild& build() const { return build_; }
    /** Height of the shoulder pivots above the origin (aim-pitch reference). */
    [[nodiscard]] float shoulderHeight() const { return build_.shoulderY; }


    RobotRig(const RobotRig&) = delete;
    RobotRig& operator=(const RobotRig&) = delete;

    /** Route all rig materials through the point-light shader. */
    void setShader(const Shader& shader);

    /** Bind a shared, externally owned dual-region armor/trim texture (and optional normal map) to chassis materials. */
    void setMetalTexture(const Texture2D& texture, const Texture2D* normalTexture = nullptr);

    /** Bind a shared, externally owned dedicated weapon alloy texture (and optional normal map) to weapons. */
    void setWeaponTexture(const Texture2D& texture, const Texture2D* normalTexture = nullptr);

    /**
     * Repaint this rig (body + accent) — per-robot variation. Updates the
     * build profile copy and both live materials.
     */
    void setColors(unsigned int body, unsigned int accent);

    /** Override the visor/eye glow color (e.g. AI red). Default: accent. */
    void setVisorColor(Color color);

    /** True when both body and accent diffuse maps reference this shared texture. */
    [[nodiscard]] bool usesMetalTexture(const Texture2D& texture) const {
        return texture.id != 0 &&
               bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id == texture.id &&
               accentMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id == texture.id;
    }

    /** True when the dedicated weapon material references this shared weapon texture. */
    [[nodiscard]] bool usesWeaponTexture(const Texture2D& texture) const {
        return texture.id != 0 &&
               weaponMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id == texture.id;
    }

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
    /** Held C crouch stance blend (0..1); driven by setCrouched(). */
    float crouchBlend = 0.0f;
    /** Dash lunge stance blend (0..1); driven by setDashing(). */
    float dashBlend = 0.0f;
    /**
     * Render-only vertical offset: the knee bend shortens the legs, so the
     * whole rig drops by the lost leg height and the feet stay planted.
     */
    float visualYOffset = 0.0f;

    /** Lowest local Y of both intact foot soles (accounting for pitch/abduction). */
    [[nodiscard]] float minIntactFootBottomLocalY() const;
    /** Effective vertical rig offset: clamps intact feet >= 0 while grounded so
     *  feet never sink below ground/roads/foundations/floors during walk/crouch/dash. */
    [[nodiscard]] float effectiveVisualYOffset() const;

    // Walk pose: hip (thigh) X rotations and knee flex (>= 0), plus lateral
    // (Z-axis) abduction used by the aiming side-step shuffle. poseJump()
    // layers its crouch/air/jet rotations as separate offsets in legPose().
    float legLeftX = 0.0f;
    float legRightX = 0.0f;
    float kneeLeftX = 0.0f;
    float kneeRightX = 0.0f;
    /** Lateral leg splay (rad, Z rotation in the pelvis frame; out = signed). */
    float legLeftZ = 0.0f;
    float legRightZ = 0.0f;

    /**
     * Walk swagger (upper body only; legs stay planted). Driven by poseWalk
     * from the walk phase, scaled by (1 - aimBlend); settleWalk eases all of
     * it to zero when idle/airborne. The aim-sway angles rotate the aim ray
     * (CameraController) so shots follow the swayed aim while the camera
     * view itself stays steady.
     */
    float swaggerRoll = 0.0f;     // upper-body roll (rad, about local Z)
    float swaggerSway = 0.0f;     // lateral offset (units, body-local X)
    float swaggerBob = 0.0f;      // vertical offset (units, negative = dip)
    float swaggerAimYaw = 0.0f;   // aim-sway yaw (rad) for the camera/reticle
    float swaggerAimPitch = 0.0f; // aim-sway pitch (rad) for the camera/reticle
    /** Impact stumble upper-body pitch (+X = lurch forward, -X = lurch back) & roll. */
    float stumblePitch = 0.0f;
    float stumbleRoll = 0.0f;

    // Destroyed limbs (index 0 = left/-X right-visual, 1 = right/+X left-visual).
    bool armDestroyed[2] = {false, false};
    bool legDestroyed[2] = {false, false};
    /** Optional per-part visibility mask (used for half-finished factory assembly rigs). */
    bool partHidden[kRobotPartCount] = {false, false, false, false, false, false};
    /** Per-arm handheld weapon visibility (index 0 = -X right arm, 1 = +X left arm). */
    bool handWeaponVisible[2] = {true, true};

    /** Update equipped handheld weapons dynamically (e.g. from MechLoadout [U]). */
    void setEquippedHandWeapons(bool rightArmWeapon, bool leftArmWeapon, bool twoHandedRifle,
                                float rangeOverride = -1.0f, float damageOverride = -1.0f) {
        handWeaponVisible[0] = rightArmWeapon;
        handWeaponVisible[1] = leftArmWeapon;
        if (twoHandedRifle) {
            build_.weaponLoadout = WeaponLoadout::TwoHandedRifle;
            build_.weaponRange = rangeOverride > 0.0f ? rangeOverride : 350.0f;
            build_.weaponDamage = damageOverride > 0.0f ? damageOverride : 8.0f;
        } else if (build_.robotClass == RobotClass::ScoutSR1 &&
                   (rightArmWeapon != leftArmWeapon)) {
            build_.weaponLoadout = WeaponLoadout::TwoHandedPistol;
            build_.weaponRange = rangeOverride > 0.0f ? rangeOverride : 200.0f;
            build_.weaponDamage = damageOverride > 0.0f ? damageOverride : 5.0f;
        } else {
            build_.weaponLoadout = build_.robotClass == RobotClass::Large
                                       ? WeaponLoadout::DualRifles
                                       : WeaponLoadout::DualPistols;
            build_.weaponRange = rangeOverride > 0.0f
                                     ? rangeOverride
                                     : (build_.robotClass == RobotClass::Large ? 350.0f : 200.0f);
            build_.weaponDamage = damageOverride > 0.0f
                                      ? damageOverride
                                      : (build_.robotClass == RobotClass::Large ? 8.0f : 5.0f);
        }
    }

    bool visible = true;  // hidden while the FP camera sits in the head
    /**
     * First-person face hiding: the camera sits inside the head, so the
     * closed head shell backface-culls away — but the visor block's back
     * wall would still front-face the camera and block the view center.
     * While set, the visor/beak/eyes/strips/vents skip drawing so the player
     * sees through their own face.
     */
    bool hideFace = false;

    // --- Damage flash -------------------------------------------------------
    /** Seconds a shield-hit overlay stays visible after the last shield hit. */
    static constexpr float kShieldFlashDuration = 0.15f;
    float flashTimer = 0.0f;
    /** Shield hit flash timer (seconds). When > 0, render green shield overlay on pieces. */
    float shieldFlashTimer = 0.0f;

    // Cached shield material for overlay rendering (created once, reused)
    mutable Material shieldMaterial_;
    mutable bool shieldMaterialLoaded_ = false;

    /**
     * Draw the rig at the current pose (third person / AI) at the given
     * render tier. Box draws nothing: the caller renders a single batched
     * stand-in cube through the world pass instead.
     */
    void draw(RigLod lod = RigLod::Full) const;

    /** Draw a head-destroyed robot toppled/fallen onto the ground (headless). */
    void drawFallenBody(const Vector3& pos, float bodyYaw, float fallPitch,
                        bool omitHead = true) const;

    /** Draw the detached lower chassis (pelvis + both legs) fallen on the ground. */
    void drawDetachedLegs(const Vector3& pos, float bodyYaw, float fallPitch) const;

    /** Draw one flung detached arm (upper + elbow + forearm + weapon pod) at `pos`. */
    void drawDetachedArm(const Vector3& pos, const Vector3& rotEuler, bool left) const;

    /** Base body colour (used by the far-distance stand-in cube). */
    [[nodiscard]] Color baseColor() const { return baseBody_; }

    /**
     * Draw the robot pieces (body, legs, torso, arms, etc.) using the given
     * body and pelvis matrices. Extracted from draw() for reuse. `lod`
     * selects the full detail set or the core skeleton subset.
     */
    void drawRobotPieces(const Matrix& body, const Matrix& pelvis,
                         RigLod lod = RigLod::Full) const;

    /**
     * Draw a translucent green shield overlay on all robot pieces. The
     * overlay is the piece geometry slightly inflated, so it stays see-through
     * while clearly tinting every surviving part.
     */
    void drawShieldOverlay(const Matrix& body, const Matrix& pelvis,
                           RigLod lod = RigLod::Full) const;

    /**
     * Compute the walk-cycle phase advance (radians) that locks the planted
     * foot's ground travel to the robot's actual horizontal displacement
     * `distXZ`, accounting for leg length, crouch geometry, aiming stride
     * tightening, forward vs lateral strafe gait, and speed-matched stride
     * scaling.
     */
    [[nodiscard]] float walkPhaseDelta(float distXZ, float aimBlend = 0.0f,
                                       float forwardWeight = 1.0f,
                                       float strafeWeight = 0.0f,
                                       float strideScale = 1.0f) const;

    /**
     * Compute a natural stride-amplitude scale from the robot's actual
     * horizontal speed relative to its reference full-input speed for the
     * current stance (1.0 at normal full speed, shorter steps when creeping
     * slowly or limping, modestly longer steps up to 1.18x when speed-boosted).
     */
    [[nodiscard]] static float walkStrideScale(float actualSpeed, float refStanceSpeed);

    /**
     * Shared walk animation helpers (used by PlayerRobot, AIRobot, and
     * RepairBaySystem).
     * `aimBlend` 0 = hip-fire walk swagger, 1 = shoulder-aim steady upper body.
     * `forwardWeight` (-1..1) drives forward/backward leg stride in pelvis
     * space, while `strafeWeight` (-1..1) drives the lateral side-step shuffle
     * (so aiming + walking forward walks forward instead of side-stepping).
     * `strideScale` scales step amplitude (pass the same value to walkPhaseDelta
     * so feet remain locked to actual ground travel).
     */
    void poseWalk(float phase, float dt, float aimBlend = 0.0f,
                  float forwardWeight = 1.0f, float strafeWeight = 0.0f,
                  float strideScale = 1.0f);
    void settleWalk(float dt);

    /** Jump/jet animation state. */
    void startJumpCrouch();
    void setJumpAirborne(bool airborne);
    void setJumpjetActive(bool active);
    /** Hold the crouched stance (C). Crouch is suppressed while airborne. */
    void setCrouched(bool crouched);
    /** Hold the dash lunge stance (Ctrl dash). Works grounded or airborne. */
    void setDashing(bool dashing);
    void triggerLanding();
    void updateJumpAnimation(float dt);
    /** Add the active crouch/air/jet offsets on top of the current walk pose. */
    void poseJump();

    /** Set the arm aim elevation and raise blend (clamped, torso-aligned neutral yaw). */
    void aimArms(float aimPitch, float raiseBlend);

    /**
     * Aim each arm (and two-handed weapon, if equipped) independently of the
     * torso facing toward the exact 3D world-space `targetWorld` point, clamped
     * to realistic biomechanical/mech shoulder articulation limits.
     */
    void aimArmsAt(const Vector3& targetWorld, float raiseBlend);

    /** Current solved body-local yaw (rad) and pitch (rad) for `left` (-X) or right (+X) arm. */
    [[nodiscard]] float armAimYaw(bool left) const { return armAimYaw_[left ? 0 : 1]; }
    [[nodiscard]] float armAimPitchFor(bool left) const { return armAimPitchPerArm_[left ? 0 : 1]; }
    /** Unit world-space direction the forearm/weapon of `left`/right arm is pointing. */
    [[nodiscard]] Vector3 armForwardWorld(bool left) const;

    /** World-space muzzle tip for `left` (true) or right arm (body rig). */
    [[nodiscard]] Vector3 muzzleWorld(bool left) const;

    /** World-space muzzle tip for `left` (true) or right dorsal shoulder laser cannon (Large class). */
    [[nodiscard]] Vector3 muzzleShoulderWorld(bool left) const;

    /** World-space muzzle tip of the left-shoulder-mounted laser rifle (MR1 & MR3). */
    [[nodiscard]] Vector3 shoulderLaserLeftMuzzleWorld() const;

    /** World-space head center, tracking swagger and crouch/jump/dash offsets. */
    [[nodiscard]] Vector3 headCenterWorld() const;

    /**
     * World-space eye anchor in the swaying body frame: the upper-body
     * roll/sway/bob ride exactly like the drawn rig, and crouch/jump/dash
     * dips come via visualYOffset. The first-person camera locks to this.
     */
    [[nodiscard]] Vector3 eyeWorld() const;

    /** World-space front-of-head anchor for visor glows and head-mounted lights. */
    [[nodiscard]] Vector3 headFaceWorld() const;

    /** Enable or disable visible shoulder-mounted rocket pods (right / left shoulder). */
    void setShoulderRockets(bool rightSide, bool leftSide) {
        build_.shoulderRocketRight = rightSide;
        build_.shoulderRocketLeft = leftSide;
    }
    [[nodiscard]] bool hasShoulderRocket(bool rightSide) const {
        return rightSide ? build_.shoulderRocketRight : build_.shoulderRocketLeft;
    }
    /** Enable or disable visible 3-cell homing missile pods (right / left shoulder). */
    void setShoulderMissiles(bool rightSide, bool leftSide) {
        build_.shoulderMissileRight = rightSide;
        build_.shoulderMissileLeft = leftSide;
    }
    [[nodiscard]] bool hasShoulderMissile(bool rightSide) const {
        return rightSide ? build_.shoulderMissileRight : build_.shoulderMissileLeft;
    }
    [[nodiscard]] bool hasAnyShoulderMissile() const {
        return build_.shoulderMissileRight || build_.shoulderMissileLeft;
    }
    /** True while a rocket warhead is seated visibly in the launcher nozzle. */
    bool shoulderRocketLoaded = true;
    /** True while the 3 homing missile warheads are seated visibly in the pod tubes. */
    bool shoulderMissileLoaded = true;
    /** Titan Class animated weapon state (rotary gatling spin, artillery elevation, independent turret). */
    float gatlingSpinAngle = 0.0f;
    float artilleryPitch = 0.42f;       // radians upward from horizon
    float shoulderTurretYaw = 0.0f;     // body-local yaw (radians)
    float shoulderTurretPitch = 0.0f;   // elevation pitch (radians, + = up)

    /** World-space shoulder-rocket pod nozzle tip (`rightSide`=true for player's right pod). */
    [[nodiscard]] Vector3 rocketMuzzleWorld(bool rightSide = true) const;
    /** World-space forward launch tube tip (tubeIndex 0..2) of the 3-cell shoulder missile pod. */
    [[nodiscard]] Vector3 missileMuzzleWorld(bool rightSide, int tubeIndex = 1) const;
    /** World-space muzzle tip of the Titan's right-shoulder large artillery cannon. */
    [[nodiscard]] Vector3 artilleryMuzzleWorld() const;
    /** World-space gimbal pivot of the Titan's left-shoulder independent dual-rifle turret. */
    [[nodiscard]] Vector3 shoulderTurretPivotWorld() const;
    /** World-space barrel tip of the Titan's left-shoulder dual-rifle turret. */
    [[nodiscard]] Vector3 shoulderTurretMuzzleWorld(bool rightBarrel) const;
    /** True when the left-shoulder turret can shoot toward `targetWorld` without clipping the Titan. */
    [[nodiscard]] bool canShoulderTurretFireAt(const Vector3& targetWorld) const;

    /** World-space two-handed rifle grip & buttstock positions (diagnostics/tests). */
    [[nodiscard]] Vector3 rifleGripWorld() const;
    [[nodiscard]] Vector3 rifleButtstockWorld() const;

    /** World-space thruster nozzle above the sole of `left`/right foot. */
    [[nodiscard]] Vector3 footWorld(bool left) const;

    /** World-space exit bell of the left/right rear backpack thruster nozzle. */
    [[nodiscard]] Vector3 backThrusterWorld(bool left) const;
    /** World-space aim center for a specific body part (Head/Torso/Arms/Legs). */
    [[nodiscard]] Vector3 partAimWorld(RobotPart part) const;

    // --- Detail-glow anchors (team-colored emissive strips drawn by the
    // world pass; the player's also carry small point lights) -----------
    /** Front-face strip on `left`/right thigh, tracking the walk swing. */
    [[nodiscard]] Vector3 thighGlowWorld(bool left) const;
    /** Point between the thighs, ahead of the pelvis (leg glow light seat). */
    [[nodiscard]] Vector3 legGlowLightWorld() const;
    /** Back bar on the backpack unit. */
    [[nodiscard]] Vector3 backGlowWorld() const;
    /** Chest glow cube flanking the chest plate (`left`/right of center). */
    [[nodiscard]] Vector3 chestGlowWorld(bool left) const;
    /** Outer-side glow on the upper (`upper`) or lower arm segment. */
    [[nodiscard]] Vector3 armGlowWorld(bool left, bool upper) const;
    /** Outward face normals matching the glow anchors (for light offsets). */
    [[nodiscard]] Vector3 backGlowNormal() const;
    [[nodiscard]] Vector3 chestGlowNormal() const;
    [[nodiscard]] Vector3 armGlowNormal(bool left) const;

    /**
     * World-space point between a surviving arm's elbow and wrist - the burst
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
        float abduct = 0.0f;      // Z rotation (side-step lateral splay)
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
                   float scale, RigLod lod = RigLod::Full, bool omitHead = false) const;

    void unload();

    [[nodiscard]] Vector3 localToWorld(const Vector3& local) const;
    /** Inverse of localToWorld(): converts a world-space point into upper-body local space. */
    [[nodiscard]] Vector3 worldToLocal(const Vector3& world) const;
    /** Pelvis-space variant: rotates around Y by pelvisYaw instead of yaw. */
    [[nodiscard]] Vector3 localToWorldPelvis(const Vector3& local) const;
    [[nodiscard]] Vector3 shoulderRocketPivot(bool rightSide) const;
    [[nodiscard]] float shoulderRocketNozzleZ() const;
    [[nodiscard]] Vector3 shoulderArtilleryPivot() const;
    [[nodiscard]] Vector3 shoulderTurretPivotLocal() const;
    [[nodiscard]] float shoulderElevation() const;
    /** Active grounded crouch blend after airborne suppression. */
    [[nodiscard]] float crouchPoseAmount() const;
    [[nodiscard]] LegPose legPose(bool left) const;
    struct RiflePose {
        Vector3 grip{};      // right hand target (rear pistol grip)
        Vector3 foregrip{};  // left hand target (forward handguard grip)
        Vector3 muzzle{};    // barrel tip in body-local space
        float pitch = 0.0f;  // X rotation
        float yaw = 0.0f;    // Y rotation
        float roll = 0.0f;   // Z rotation
    };

    [[nodiscard]] RiflePose riflePose() const;
    [[nodiscard]] RiflePose pistolTwoHandPose() const;
    [[nodiscard]] ArmPose armPose(bool left) const;
    void applyMaterialColors() const;

    /** Overlay shell scale: slightly larger than the body so it is not z-fighting. */
    static constexpr float kShieldOverlayScale = 1.05f;

    // Skeleton dimensions, stats and paint for this robot class.
    RobotBuild build_{};

    // Hip-fire bend applied to the shoulder (the forearm still aims exactly).
    static constexpr float kHipDroop = 0.9f;
    static constexpr float kMaxShoulderElev = 1.4f;

    // Walk-cycle tuning (shared by both robots).
    static constexpr float kWalkKneeAmplitude = 0.9f;
    static constexpr float kWalkSettleRate = 10.0f;
    /** Walk swing/knee reduction at full crouch (keeps the legs in a squat). */
    static constexpr float kCrouchWalkAmplitudeScale = 0.5f;

    // Walk swagger tuning (upper body + aim sway; starts slight, tuned from
    // --smoke-aim captures). All of it scales with (1 - aimBlend) and with the
    // crouch walk-amplitude scale, and settles to zero when idle/airborne.
    // Small robots (SR1/SR2) use a damped body/camera walk sway so first-person
    // movement feels steady while leaving arm & reticle aim sway untouched.
    static constexpr float kSwaggerRoll = 0.035f;      // body roll (rad)
    static constexpr float kSwaggerSway = 0.10f;       // lateral sway (units)
    static constexpr float kSwaggerBob = 0.05f;        // vertical dip (units)
    static constexpr float kSmallRobotBodySwaggerScale = 0.35f;
    static constexpr float kSwaggerAimYaw = 0.03f;     // aim-sway yaw (rad)
    static constexpr float kSwaggerAimPitch = 0.015f;  // aim-sway pitch (rad)
    // Side-step shuffle (aiming gait): lateral leg abduction + step knee lift.
    static constexpr float kSideStepAbduction = 0.40f;  // rad
    static constexpr float kSideStepKneeLift = 0.45f;   // rad

    // Jump/jet pose tuning.
    static constexpr float kJumpCrouchBend = 0.80f;
    static constexpr float kJumpAirTuck = 0.30f;
    static constexpr float kJumpAirKnee = 0.62f;
    static constexpr float kJumpCrouchDecay = 4.5f;
    static constexpr float kJumpAirBlendRate = 10.0f;
    static constexpr float kJumpjetBlendRate = 14.0f;
    static constexpr float kCrouchBlendRate = 12.0f;

    // Dash lunge pose tuning: a static sprint stance held for the whole dash.
    // Signs follow the thigh convention (positive X pitch swings a leg
    // backward, negative forward); the back foot pitches toe-down.
    static constexpr float kDashBlendInRate = 18.0f;   // snap into the stance
    static constexpr float kDashBlendOutRate = 10.0f;  // ease back to standing
    static constexpr float kDashFrontThigh = -0.55f;   // front leg swings forward
    static constexpr float kDashFrontKnee = 0.35f;     // slightly bent knee
    static constexpr float kDashBackThigh = 0.75f;     // back leg sweeps backward
    static constexpr float kDashBackKnee = 0.08f;      // nearly straight shin
    static constexpr float kDashBackFootPitch = 0.65f; // back foot toe angles down
    static constexpr float kDashCrouchBend = 0.30f;    // slight overall crouch dip

    bool airborneTarget_ = false;
    bool jumpjetTarget_ = false;
    bool crouchTarget_ = false;
    bool dashTarget_ = false;

    // Per-frame jump/crouch/air/jet leg offsets applied on top of the walk
    // pose without mutating the persistent walk-cycle angles.
    float poseThighOffset_ = 0.0f;
    float poseKneeOffset_ = 0.0f;

    // Independent per-arm 3D target tracking (body-local space, clamped to realistic ROM).
    bool hasIndependentAim_ = false;
    Vector3 aimTargetLocal_{0.0f, 2.4f, 40.0f};
    float armAimYaw_[2] = {0.0f, 0.0f};
    float armAimPitchPerArm_[2] = {0.0f, 0.0f};
    float twoHandAimYaw_ = 0.0f;
    float twoHandAimPitch_ = 0.0f;

    /**
     * Outward arm slope for the world rig: scene robots' arm chains (and
     * their drawn meshes) yaw away from the body center by this angle.
     */
    static constexpr float kArmSplay = 0.15f;

    Color baseBody_{};
    Color baseAccent_{};
    Color visorColor_{};
    Shader defaultShader_{};
    Material bodyMaterial_{};
    Material weaponMaterial_{};  // dedicated weapon alloy texture (guns, rockets, missiles, artillery, turrets)
    Material accentMaterial_{};
    Material visorMaterial_{};   // visor/eye glow (setVisorColor)
    Material detailMaterial_{};  // dark gunmetal mechanical armor trim (cached once)
    unsigned int robotNormalTexId_ = 0;   // optional chassis normal map (1024x512 dual armor/trim)
    unsigned int weaponNormalTexId_ = 0;  // optional weapon normal map (512x512 knurled/fluted alloy)
    int useVertexColorLoc_ = -1; // cached location of `useVertexColor` in lighting shader
    int matModelLoc_ = -1;
    int matViewLoc_ = -1;
    int matProjLoc_ = -1;
    int colDiffuseLoc_ = -1;
    int mapDiffuseLoc_ = -1;

    mutable LegPose lastLegPoses_[2]{};
    mutable ArmPose lastArmPoses_[2]{};
    mutable bool lastPoseCached_ = false;

    /**
     * Shared composite meshes per robot class (Standard / Heavy): uploaded
     * once and shared across every RobotRig of the same class, eliminating
     * ~1,700 duplicate VBOs in large matches and merging rigid sub-details
     * onto their parent bone meshes.
     */
    void ensureMeshes() const;

    struct SharedMeshes;
    mutable std::shared_ptr<SharedMeshes> meshes_;
};
