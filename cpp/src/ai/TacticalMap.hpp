/**
 * TacticalMap — navigation grid, line-of-sight tests and cover points for the
 * game-thread AI.
 *
 * The map is built from the Arena's walkable-space query (walls + ground
 * building blockers) and refreshed when a ground blocker is destroyed. It
 * provides:
 *
 *   - a 1.5 m A* grid with diagonal movement and corner-cutting prevention,
 *   - exact static-geometry LOS tests against every live building piece and
 *     the boundary walls,
 *   - a set of cover candidates around each building edge, and
 *   - a peek-point search around a chosen cover point.
 *
 * This class does no perception of its own: callers pass threat/peek positions
 * in, and last-known bookkeeping lives in AiTactics.
 */

#pragma once

#include "common.hpp"

class Arena;
struct Building;
class DamageSystem;
class Highway;

class TacticalMap {
public:
    static constexpr float kCellSize = 1.5f;
    static constexpr float kAgentRadius = 0.75f;
    static constexpr float kChestHeight = 1.9f;
    /** Max surface-height step between connected nav nodes (matches the
     *  robots' climb gate with margin; ramp cells rise 0.36 per cell). */
    static constexpr float kNavMaxStep = 0.45f;

    struct CoverPoint {
        Vector3 position{};
        float quality = 0.0f;
    };

    void configure(const Arena* arena, const std::vector<Building>* buildings,
                   const Highway* highway = nullptr);

    /** Rebuild only when the set of live ground blockers changes. When
     *  `damageSystem` is supplied, destroyed pieces update only their local
     *  grid cells (< 0.05 ms) instead of sweeping all 640k cells. */
    void refreshIfNeeded(uint64_t navigationRevision = 0,
                         DamageSystem* damageSystem = nullptr);

    [[nodiscard]] bool ready() const { return ready_; }

    /** True when the point maps to a walkable grid cell with robot clearance. */
    [[nodiscard]] bool isWalkable(const Vector3& point) const;

    /** True when `point.y` sits on an elevated surface (highway deck/ramps). */
    [[nodiscard]] bool isElevatedPosition(const Vector3& point) const;

    /**
     * Elevated-layer walkability: the cell carries a highway surface the
     * robots can stand on and nothing walls it off at that level.
     */
    [[nodiscard]] bool isWalkableElevated(const Vector3& point) const;

    /** Nearest walkable grid-cell center, or nullopt when none is reachable. */
    [[nodiscard]] std::optional<Vector3> snapToWalkable(const Vector3& point) const;

    /** Elevated-layer variant of snapToWalkable. */
    [[nodiscard]] std::optional<Vector3> snapToWalkableElevated(const Vector3& point) const;

    /**
     * A reachable elevated waypoint near `position` (ramp bases preferred so
     * paths can actually climb). Nullopt when the map has no elevated layer.
     */
    [[nodiscard]] std::optional<Vector3> deckPointNear(const Vector3& position) const;

    /** True when the segment between the two world points is unobstructed. */
    [[nodiscard]] bool lineOfSight(const Vector3& from, const Vector3& to) const;

    /** A* path in world space. Returns false when no route exists or frame budget is spent. */
    bool findPath(const Vector3& from, const Vector3& to,
                  std::vector<Vector3>& pathOut, int maxExpansions = 0) const;

    /** Reset the per-frame A* search budget (negative = unlimited, for tests). */
    void beginFrame(int maxAStarSearches = 4) { framePathBudget_ = maxAStarSearches; }

    /** Fast direct walkability check along the ground segment [a, b]. */
    [[nodiscard]] bool isWalkableLine(const Vector3& a, const Vector3& b) const {
        return ready_ && walkableLine(a, b);
    }

    /** Candidate positions just outside building edges, with durability scores. */
    [[nodiscard]] const std::vector<CoverPoint>& coverPoints() const { return coverPoints_; }

    /** Spatially indexed query of cover points within `radius` XZ of `center`. */
    void queryCoverPoints(const Vector3& center, float radius,
                          std::vector<CoverPoint>& out) const;

    /**
     * Find a nearby exposed point around `cover` with a clear line of sight to
     * the player. Used to alternate Peek exposure with TakeCover concealment.
     */
    [[nodiscard]] std::optional<Vector3> findPeekPoint(const Vector3& cover,
                                                       const Vector3& playerPosition) const;

private:
    struct OpenNode {
        float f = 0.0f;
        int cell = -1;
    };
    [[nodiscard]] bool inBounds(int cx, int cz) const;
    [[nodiscard]] int index(int cx, int cz) const { return cz * cellsX_ + cx; }
    [[nodiscard]] bool walkableCell(int cx, int cz) const;
    [[nodiscard]] bool deckWalkableCell(int cx, int cz) const;
    [[nodiscard]] Vector3 cellCenter(int cx, int cz) const;
    [[nodiscard]] std::optional<int> nearestWalkableCell(int cx, int cz,
                                                         int maxRadius) const;
    [[nodiscard]] std::optional<int> nearestDeckCell(int cx, int cz,
                                                     int maxRadius) const;
    [[nodiscard]] bool walkableLine(const Vector3& a, const Vector3& b) const;

    void rebuildGrid();
    /** Rasterize highway deck/ramp surfaces into the elevated layer (or only a local XZ rect). */
    void rebuildElevatedLayer(const Vector3* dirtyMin = nullptr,
                              const Vector3* dirtyMax = nullptr);
    void rebuildCoverPoints();
    void rebuildCoverIndex();
    /** Per-building cover sampling shared by the full and incremental paths. */
    void appendCoverPoints(const Building& building, std::vector<CoverPoint>& out);
    /** Advance the in-progress incremental rebuild by one budgeted step. */
    void stepRebuild(uint64_t navigationRevision);
    const Arena* arena_ = nullptr;
    const std::vector<Building>* buildings_ = nullptr;
    const Highway* highway_ = nullptr;
    float navMinX_ = -300.0f;
    float navMaxX_ = 300.0f;
    float navMinZ_ = -300.0f;
    float navMaxZ_ = 300.0f;
    float cellSize_ = kCellSize;
    uint64_t navigationRevision_ = 0;

    // Incremental rebuild state. A full grid rebuild costs ~160k blocked-space
    // queries (a multi-ms frame spike under fire), so a navigation change
    // refreshes the grid rows and the cover set across several frames while
    // the previous data stays valid and self-corrects via the exact
    // arena queries inside isWalkable/lineOfSight.
    enum class RebuildPhase { Idle, GridRows, Cover };
    RebuildPhase rebuildPhase_ = RebuildPhase::Idle;
    int rebuildRow_ = 0;
    size_t rebuildBuilding_ = 0;
    std::vector<CoverPoint> coverStaging_;
    static constexpr int kGridRowsPerStep = 40;                    // of ~400 rows
    static constexpr size_t kCoverBuildingsPerStep = 24;

    bool ready_ = false;
    int cellsX_ = 0;
    int cellsZ_ = 0;
    std::vector<uint8_t> walkable_;
    /** Elevated layer: cells carrying a standable highway surface. */
    std::vector<uint8_t> deckWalkable_;
    /** Surface height per cell for the elevated layer (0 = none). */
    std::vector<float> cellHeight_;
    std::vector<int> elevatedCells_;
    bool hasElevated_ = false;
    std::vector<CoverPoint> coverPoints_;
    static constexpr float kCoverCellSize = 60.0f;
    int coverGridCols_ = 0;
    int coverGridRows_ = 0;
    std::vector<std::vector<uint32_t>> coverGrid_;
    mutable int framePathBudget_ = -1;  // -1 = unlimited (tests); set per frame via beginFrame()
    // Reused A* work buffers avoid allocating several map-sized arrays for
    // each AI route request. Searches are serialized on the game thread.
    mutable std::vector<float> pathGScore_;
    mutable std::vector<int> pathParent_;
    mutable std::vector<uint32_t> pathSeenStamp_;
    mutable std::vector<uint32_t> pathClosedStamp_;
    mutable uint32_t pathGeneration_ = 0;
    mutable std::vector<OpenNode> pathOpenHeap_;
    mutable std::vector<Vector3> pathRaw_;
    std::vector<int> dirtyBuildingScratch_;
};
