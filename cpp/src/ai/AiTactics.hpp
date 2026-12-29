/**
 * AiTactics — the game-thread tactical brain.
 *
 * Replaces the old AiWorker shared-state loop. Each update receives read-only
 * snapshots of all robots, filters out teammates, refreshes perception through
 * TacticalMap, picks a tactical state, and returns an AiIntent:
 *
 *   Search    -> investigate the target's last-known position / sweep
 *   Advance   -> target visible but far: close the distance
 *   Engage    -> orbit at fighting distance and fire in bursts
 *   TakeCover -> low shield/health: path to a concealed cover point
 *   Peek      -> alternate exposure/fire with hiding at cover
 *   Flank     -> approach from 60-120 degrees off the target's aim direction
 *   Reposition-> an ally blocks the firing line: move until it is clear
 *   Recharge  -> retreat while the shield recharges, if no usable cover
 *
 * It deliberately does not read hostiles through walls: exact target data is
 * used only while TacticalMap reports line of sight; otherwise the AI
 * navigates to the last-known position. Teammates are ignored for targeting
 * but tracked for firing-line safety: an AI never fires through an ally.
 */

#pragma once

#include <vector>

#include "ai/AiTypes.hpp"
#include "ai/TacticalMap.hpp"

class Arena;
struct Building;

class AiTactics {
public:
    void setMap(TacticalMap* map);

    /** Gunfire is audible: use the shot origin as a last-known threat position. */
    void noteHostileShot(const Vector3& position);

    /** Fired upon by an attacker: immediately lock onto and counter-attack them. */
    void noteAttackedBy(const Damageable* attacker, const Vector3& position);

    /** Fallback destination for Search before a hostile has been seen or heard. */
    void setSearchAnchor(const Vector3& position);

    /**
     * Set the area the AI wanders while searching: it randomly moves and
     * stops within the search radius of this center (the team shares one).
     */
    void setSearchCenter(const Vector3& center);
    [[nodiscard]] const Vector3& searchCenter() const { return searchCenter_; }

    /**
     * Wander radius around the search center. Defaults to
     * kDefaultSearchRadius, which is independent of the kSensorRange
     * detection distance; modes that want localized sentries can narrow it.
     */
    void setSearchRadius(float radius) { searchRadius_ = std::max(1.0f, radius); }

    /** Default search-wander radius (kept independent of kSensorRange). */
    static constexpr float kDefaultSearchRadius = 150.0f;

    /**
     * The authoritative muzzle raycast found an ally in the firing line even
     * though the coarse tactical test missed it. Force a short reposition so
     * the AI does not stand still repeatedly attempting a blocked volley.
     */
    void noteAllyBlockedShot();

    /**
     * Advance the brain one step. `lod` is the robot's spatial activity tier:
     * Coarse/Dormant robots run sensor-only perception (no LOS raycasts) and
     * Dormant robots reduce to Search wander, skipping all cover/flank/engage
     * machinery and its A* storms (see AiLod).
     */
    AiIntent update(float dt, const AiSelfSnapshot& self,
                    const std::vector<AiTargetSnapshot>& targets,
                    AiLod lod = AiLod::Active);

    [[nodiscard]] const AiDebugInfo& debug() const { return debug_; }
    [[nodiscard]] const std::vector<Vector3>& path() const { return path_; }

private:
    void enterState(AiState state, const AiSelfSnapshot& self, const AiTargetSnapshot& target);
    [[nodiscard]] bool findCover(const AiSelfSnapshot& self, const AiTargetSnapshot& target);
    [[nodiscard]] bool findFlank(const AiSelfSnapshot& self, const AiTargetSnapshot& target);
    [[nodiscard]] bool refreshPeek(const AiTargetSnapshot& target);

    [[nodiscard]] bool allyBlocksShot(
        const AiSelfSnapshot& self, const Vector3& from, const Vector3& targetPosition,
        const std::vector<AiTargetSnapshot>& targets,
        const AiTargetSnapshot** blockerOut = nullptr) const;
    [[nodiscard]] std::optional<Vector3> findClearShotPoint(
        const AiSelfSnapshot& self, const Vector3& targetPosition,
        const std::vector<AiTargetSnapshot>& targets,
        const AiTargetSnapshot* blocker) const;

    [[nodiscard]] Vector3 navigateTo(const Vector3& destination, const AiSelfSnapshot& self);
    [[nodiscard]] Vector3 followPath(const AiSelfSnapshot& self) const;
    [[nodiscard]] bool updateHighGroundSeek(const AiSelfSnapshot& self, Vector3& move);
    void clearPath();
    [[nodiscard]] RobotPart chooseTargetPart(const AiSelfSnapshot& self,
                                             const AiTargetSnapshot& target,
                                             float distance, float dt);
    [[nodiscard]] static Vector3 targetPartAimPoint(const AiTargetSnapshot& target,
                                                    RobotPart part);

    [[nodiscard]] static float distanceXz(const Vector3& a, const Vector3& b);
    [[nodiscard]] static Vector3 normalizeXz(const Vector3& v);
    [[nodiscard]] static Vector3 flatten(const Vector3& v);

    TacticalMap* map_ = nullptr;
    AiState state_ = AiState::Search;
    AiLod lod_ = AiLod::Active;
    AiIntent intent_{};
    AiDebugInfo debug_{};
    const Damageable* targetEntity_ = nullptr;
    const Damageable* provokedTarget_ = nullptr;
    float provokedTimer_ = 0.0f;

    Vector3 lastKnown_{};
    Vector3 searchAnchor_{};
    bool hasLastKnown_ = false;
    float timeSinceSeen_ = 999.0f;

    // Search wander: random moves and stops within searchRadius_ of the center.
    Vector3 searchCenter_{};
    float searchRadius_ = kDefaultSearchRadius;
    bool hasSearchCenter_ = false;
    float searchPauseTimer_ = 0.0f;
    float investigateTimer_ = 0.0f;  // path to lastKnown before wandering

    Vector3 cover_{};
    Vector3 peek_{};
    Vector3 flank_{};
    bool hasCover_ = false;
    bool hasPeek_ = false;
    bool hasFlank_ = false;

    std::vector<Vector3> path_;
    mutable size_t pathIndex_ = 0;
    Vector3 pathDestination_{};
    bool hasPathDestination_ = false;
    bool pathValid_ = false;
    float repathTimer_ = 0.0f;

    float stateTimer_ = 0.0f;
    float peekCycle_ = 0.0f;
    float evadeTimer_ = 0.0f;
    float evadeCooldown_ = 0.0f;
    int evadeSide_ = 1;
    Vector3 evadeDirection_{};

    float strafeTimer_ = 0.0f;
    int strafeSide_ = 1;
    float flankCooldown_ = 4.0f;
    Vector3 searchSweepTarget_{};  // current wander destination
    bool hasSearchSweepTarget_ = false;

    Vector3 repositionTarget_{};
    bool hasRepositionTarget_ = false;
    float repositionSearchTimer_ = 0.0f;
    float allyBlockedTimer_ = 0.0f;

    float fireCooldown_ = 0.7f;
    int burstRemaining_ = 0;
    float aimTime_ = 0.0f;

    // Multi-part target selection (cycles across all intact parts & retargets off destroyed parts).
    RobotPart aimedPart_ = RobotPart::Torso;
    float aimedPartTimer_ = 0.9f;
    uint32_t partAimRng_ = 0x51a7c3u;
    bool partAimSeeded_ = false;

    // Strategic mobility triggers (dash/jump/jet/crouch + aim discipline).
    float targetStationaryTime_ = 0.0f;  // head-hunt window on still targets
    float dashTriggerCooldown_ = 0.0f;   // paces tactical (non-dodge) dashes
    bool jetRetreating_ = false;         // currently rocket-boosting away
    float jetRetreatTimer_ = 0.0f;       // remaining jet-thrust time
    float jetRetreatCooldown_ = 0.0f;
    bool seekingHighGround_ = false;     // pathing to the highway deck
    float highGroundTimer_ = 0.0f;       // opportunism cooldown
    Vector3 highGroundTarget_{};

    // Short-lived LOS cache for the locked target + reusable scratch buffers
    // to eliminate per-think heap allocations during heavy firefights.
    const Damageable* cachedLosEntity_ = nullptr;
    bool cachedLosResult_ = false;
    float cachedLosTimer_ = 0.0f;
    struct CoverCandidate {
        Vector3 point;
        float score;
    };
    mutable std::vector<TacticalMap::CoverPoint> coverQueryScratch_;
    mutable std::vector<CoverCandidate> coverCandidatesScratch_;
    mutable std::vector<Vector3> testPathScratch_;
};
