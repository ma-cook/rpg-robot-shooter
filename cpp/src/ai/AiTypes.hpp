/**
 * AiTypes — shared data shapes for the game-thread tactical AI.
 *
 * The old worker bridge published a tiny fixed snapshot of the AI's pose and
 * fire pulse. The game-thread AI instead receives a full-but-read-only view of
 * every robot and returns an intent: where to move, what to aim at, whether to
 * pull the trigger, and which tactical state produced it.
 */

#pragma once

#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "robot/RobotFactory.hpp"

/** Tactical states shown by the debug overlay and used for transitions. */
enum class AiState {
    Search,     // no recent sighting: move to the last-known position / sweep
    Advance,    // target visible but far away: close the distance
    Engage,     // target visible at fighting distance: orbit, strafe, fire
    TakeCover,  // low shield/health: move to a cover point
    Peek,       // at cover: alternate exposure and hiding to trade shots
    Flank,      // move to a position off the target's aim direction
    Reposition, // ally blocks the firing line: move until the shot is clear
    Recharge,   // low and no usable cover: retreat while the shield recovers
    Panic,      // shield dropped to 0 (20% chance in New Game): attack nearby AI or crouch still
};

/** Human-readable state name for diagnostics and the debug overlay. */
inline const char* aiStateName(AiState state) {
    switch (state) {
        case AiState::Search: return "Search";
        case AiState::Advance: return "Advance";
        case AiState::Engage: return "Engage";
        case AiState::TakeCover: return "TakeCover";
        case AiState::Peek: return "Peek";
        case AiState::Flank: return "Flank";
        case AiState::Reposition: return "Reposition";
        case AiState::Recharge: return "Recharge";
        case AiState::Panic: return "Panic";
    }
    return "Unknown";
}

/**
 * Spatial activity tier for one AI robot — how much simulation it receives.
 * Computed per frame from the distance to the player (plus a combat memory
 * timer, see AIRobot::updateLod): far robots think rarely, skip LOS raycasts
 * and heavy machinery (cover/flank searches, A* storms), and skip rig
 * animation. Anything that drags a robot into a fight promotes it back to
 * Active: approach, taking damage, hearing gunfire, or entering a combat
 * state.
 */
enum class AiLod {
    Active,   // full-rate think + full perception (close, or in combat)
    Coarse,   // slow think, sensor-only perception (mid range)
    Dormant,  // minimal think, wander-only (far away and idle)
};

/** Human-readable tier name for diagnostics and the debug overlay. */
inline const char* aiLodName(AiLod lod) {
    switch (lod) {
        case AiLod::Active: return "Active";
        case AiLod::Coarse: return "Coarse";
        case AiLod::Dormant: return "Dormant";
    }
    return "Unknown";
}

/** Read-only AI self-state supplied by AIRobot each update. */
struct AiSelfSnapshot {
    Vector3 position{};
    float yaw = 0.0f;
    float health = 0.0f;
    float maxHealth = 0.0f;
    float shield = 0.0f;
    float maxShield = 0.0f;
    float speedScale = 1.0f;
    int teamId = -1;
    const Damageable* entity = nullptr;
    // Mobility readiness (drives the strategic dash/jump/crouch triggers).
    bool grounded = true;
    bool dashing = false;
    bool elevated = false;  // standing on the highway deck/ramps
    float dashFuel = 0.0f;  // 0..kDashFuelMax
    float jetFuel = 0.0f;   // 0..kJumpjetFuelMax
    float radius = kRobotRadius;  // body circle radius (robot class)
    float weaponRange = 200.0f;   // max weapon range (200u pistol, 350u rifle)
    RobotClass robotClass = RobotClass::Standard;
    bool hasShoulderRockets = false;
    bool hasArtillery = false;
    bool panicking = false;
};

/** Read-only robot state supplied by the game shell each update. */
struct AiTargetSnapshot {
    const Damageable* entity = nullptr;
    Vector3 position{};
    float yaw = 0.0f;
    Vector3 aimDirection{0.0f, 0.0f, 1.0f};
    Vector3 velocity{};  // x/z movement speed (units/s) for aim leading
    float health = 0.0f;
    float maxHealth = 0.0f;
    float shield = 0.0f;
    float maxShield = 0.0f;
    bool dead = false;
    int teamId = -1;
    bool isPlayer = false;
    // Actual robot proportions + live per-part aim centers and destruction state
    // so AI robots aim accurately across ALL intact parts and immediately switch
    // away from destroyed limbs instead of shooting knees or dead parts.
    float torsoHeight = 4.5f;
    float headHeight = 5.45f;
    float legHeight = 2.98f;
    float shoulderX = 1.15f;
    float legOffsetX = 0.55f;
    bool partDestroyed[kRobotPartCount]{};
    Vector3 partCenters[kRobotPartCount]{};
    bool hasPartCenters = false;
};

/** What the AI wants the physical robot to do this frame. */
struct AiIntent {
    Vector3 moveDir{};  // normalized x/z direction, or zero to stand still
    Vector3 aimPoint{}; // world-space point the arms track
    RobotPart aimedPart = RobotPart::Torso;
    bool fire = false;
    bool fireRocket = false;
    bool fireArtillery = false;
    Vector3 artilleryTarget{};
    bool evading = false;
    // Mobility commands (executed with player-parity physics by AIRobot).
    bool dash = false;      // ignite a dash along moveDir this frame
    bool jump = false;      // jump edge (grounded) / hop command
    bool jetting = false;   // sustain the jumpjets while airborne
    bool crouch = false;    // hold the crouched stance when stationary
    float armRaise = 0.0f;  // 0 = hip-fire pose, 1 = raised shoulder aim
    AiState state = AiState::Search;
};

/** Snapshot used by the F3 debug overlay. */
struct AiDebugInfo {
    AiState state = AiState::Search;
    AiLod lod = AiLod::Active;
    bool targetVisible = false;
    bool hasTarget = false;
    bool targetIsPlayer = false;
    int targetTeam = -1;
    bool hasLastKnown = false;
    bool hasCover = false;
    bool hasPeek = false;
    bool hasFlank = false;
    bool pathValid = false;
    bool evading = false;
    bool shotBlocked = false;
    bool dashing = false;
    bool jetting = false;
    bool crouching = false;
    bool elevated = false;
    Vector3 lastKnown{};
    Vector3 cover{};
    Vector3 peek{};
    Vector3 flank{};
    Vector3 destination{};
    int pathNodes = 0;
    float distanceToTarget = 0.0f;
    float timeSinceSeen = 0.0f;
};
