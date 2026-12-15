/**
 * AiTactics — the game-thread tactical brain.
 *
 * Replaces the old AiWorker shared-state loop. Each update receives read-only
 * snapshots of the AI and player, refreshes perception through TacticalMap,
 * picks a tactical state, and returns an AiIntent:
 *
 *   Search    -> investigate the player's last-known position / sweep
 *   Advance   -> target visible but far: close the distance
 *   Engage    -> orbit at fighting distance and fire in bursts
 *   TakeCover -> low shield/health: path to a concealed cover point
 *   Peek      -> alternate exposure/fire with hiding at cover
 *   Flank     -> approach from 60-120 degrees off the player's aim direction
 *   Recharge  -> retreat while the shield recharges, if no usable cover
 *
 * It deliberately does not read the player through walls: exact player data
 * is used only while TacticalMap reports line of sight; otherwise the AI
 * navigates to the last-known position.
 */

#pragma once

#include <vector>

#include "ai/AiTypes.hpp"
#include "ai/TacticalMap.hpp"

class Arena;
struct Building;

class AiTactics {
public:
    void setWorld(const Arena* arena, const std::vector<Building>* buildings);

    /** Gunfire is audible: use the shot origin as a last-known threat position. */
    void notePlayerShot(const Vector3& position);

    /** Fallback destination for Search before the player has been seen or heard. */
    void setSearchAnchor(const Vector3& position);

    AiIntent update(float dt, const AiSelfSnapshot& self, const AiPlayerSnapshot& player);

    [[nodiscard]] const AiDebugInfo& debug() const { return debug_; }
    [[nodiscard]] const std::vector<Vector3>& path() const { return path_; }

private:
    void enterState(AiState state, const AiSelfSnapshot& self, const AiPlayerSnapshot& player);
    [[nodiscard]] bool findCover(const AiSelfSnapshot& self, const AiPlayerSnapshot& player);
    [[nodiscard]] bool findFlank(const AiSelfSnapshot& self, const AiPlayerSnapshot& player);
    [[nodiscard]] bool refreshPeek(const AiPlayerSnapshot& player);

    [[nodiscard]] Vector3 navigateTo(const Vector3& destination, const AiSelfSnapshot& self);
    [[nodiscard]] Vector3 followPath(const AiSelfSnapshot& self) const;
    void clearPath();

    [[nodiscard]] static float distanceXz(const Vector3& a, const Vector3& b);
    [[nodiscard]] static Vector3 normalizeXz(const Vector3& v);
    [[nodiscard]] static Vector3 flatten(const Vector3& v);

    TacticalMap map_;
    AiState state_ = AiState::Search;
    AiIntent intent_{};
    AiDebugInfo debug_{};

    Vector3 lastKnown_{};
    Vector3 searchAnchor_{};
    bool hasLastKnown_ = false;
    float timeSinceSeen_ = 999.0f;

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
    Vector3 searchSweepTarget_{};
    Vector3 searchSweepAnchor_{};
    bool hasSearchSweepTarget_ = false;
    float searchSweepTimer_ = 0.0f;
    float searchSweepAngle_ = 0.0f;

    float fireCooldown_ = 0.7f;
    int burstRemaining_ = 0;
    float aimTime_ = 0.0f;
};
