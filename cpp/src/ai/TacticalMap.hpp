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
class Highway;

class TacticalMap {
public:
    static constexpr float kCellSize = 1.5f;
    static constexpr float kAgentRadius = 0.75f;
    static constexpr float kNavHalfExtent = 300.0f;  // matches the 600x600 arena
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

    /** Rebuild only when the set of live ground blockers changes. */
    void refreshIfNeeded();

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

    /** A* path in world space. Returns false when no route exists. */
    bool findPath(const Vector3& from, const Vector3& to,
                  std::vector<Vector3>& pathOut) const;

    /** Candidate positions just outside building edges, with durability scores. */
    [[nodiscard]] const std::vector<CoverPoint>& coverPoints() const { return coverPoints_; }

    /**
     * Find a nearby exposed point around `cover` with a clear line of sight to
     * the player. Used to alternate Peek exposure with TakeCover concealment.
     */
    [[nodiscard]] std::optional<Vector3> findPeekPoint(const Vector3& cover,
                                                       const Vector3& playerPosition) const;

private:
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
    void rebuildCoverPoints();
    [[nodiscard]] int countGroundBlockers() const;
    [[nodiscard]] int countHighwayStructure() const;
    [[nodiscard]] bool buildingBoundsHit(const BoundingBox& bounds, const Vector3& from,
                                         const Vector3& dir, float maxDist) const;

    const Arena* arena_ = nullptr;
    const std::vector<Building>* buildings_ = nullptr;
    const Highway* highway_ = nullptr;

    bool ready_ = false;
    int groundBlockerCount_ = -1;
    int cellsX_ = 0;
    int cellsZ_ = 0;
    std::vector<uint8_t> walkable_;
    /** Elevated layer: cells carrying a standable highway surface. */
    std::vector<uint8_t> deckWalkable_;
    /** Surface height per cell for the elevated layer (0 = none). */
    std::vector<float> cellHeight_;
    bool hasElevated_ = false;
    std::vector<CoverPoint> coverPoints_;
};
