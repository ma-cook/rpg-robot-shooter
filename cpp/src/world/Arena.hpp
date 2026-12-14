/**
 * Arena — static level geometry for the robot duel.
 *
 * Port of src/world/Arena.js. Builds a 100x100 ground plane and four boundary
 * walls. Exposes:
 *
 *   - obstacles(): the four boundary walls so raycasters (camera aim, laser
 *     beams) are stopped by the arena edge, not just the robots.
 *   - addBuildingPieces(pieces): registers building pieces as dynamic AABB
 *     obstacles. Standing pieces block robot movement; destroyed ones stop
 *     blocking immediately (pruned lazily from collide()).
 *   - collide(position, radius): resolves a circle/AABB body against the
 *     level. Walls are handled by clamping to the inner edge; standing
 *     building pieces by least-penetration-axis AABB push-out. Mutates the
 *     passed position (x/z only — y is never touched).
 */

#pragma once

#include "common.hpp"
#include "core/DamageSystem.hpp"

class BuildingPiece;

class Arena {
public:
    /** Full side length of the square arena (extends from -50 to +50 on x/z). */
    static constexpr float kArenaSize = 100.0f;
    /** Height of the four boundary walls. */
    static constexpr float kWallHeight = 6.0f;
    /** Thickness of the four boundary walls. */
    static constexpr float kWallThickness = 1.0f;

    Arena();

    /**
     * Register building pieces as movement obstacles. Only pieces that stand
     * on the ground (pillars + ground-floor panels) block a walking robot.
     * AABBs are captured once at registration — buildings never move.
     */
    void addBuildingPieces(const std::vector<std::unique_ptr<class BuildingPiece>>& pieces);

    /**
     * Resolve a body (circle of `radius` on x/z) against walls and standing
     * building pieces. Walls clamp; pieces push out along the axis of least
     * penetration. Mutates position.
     */
    void collide(Vector3& position, float radius) const;

    /** Boundary walls that block aim/laser raycasts. */
    [[nodiscard]] const std::vector<BoundingBox>& obstacles() const { return obstacles_; }

    /** Draw ground, grid and boundary walls. */
    void draw() const;

private:
    struct PieceBox {
        const BuildingPiece* piece;
        Vector3 min;  // footprint (y ignored)
        Vector3 max;
    };

    std::vector<BoundingBox> obstacles_;  // boundary walls, for raycasts
    mutable std::vector<PieceBox> buildingBoxes_;  // standing building pieces
};
