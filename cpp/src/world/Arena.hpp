/**
 * Arena — city level geometry with roads, grass patches, and boundary walls.
 * 
 * Features:
 *   - Dark grey roads (8-unit wide) between building rows/pairs
 *   - Green grass patches in non-building, non-road areas
 *   - Black sky with starfield (rendered via LightingSystem)
 *   - Exponential fog for atmosphere
 *   - Four boundary walls
 *   - Building piece collision registration
 */

#pragma once

#include "common.hpp"
#include "core/DamageSystem.hpp"

class BuildingPiece;
class LightingSystem;

class Arena {
public:
    /** Full side length of the square arena (extends from -150 to +150 on x/z). */
    static constexpr float kArenaSize = 300.0f;
    /** Height of the four boundary walls. */
    static constexpr float kWallHeight = 8.0f;
    /** Thickness of the four boundary walls. */
    static constexpr float kWallThickness = 1.5f;

    Arena();
    ~Arena();

    /**
     * Initialize arena geometry (roads, grass patches) and register with LightingSystem.
     * Must be called after OpenGL context is available.
     */
    void init(LightingSystem* lighting);

    /**
     * Register building pieces as movement obstacles. Only pieces that stand
     * on the ground (foundation, pillars, ground-floor panels) block a walking robot.
     * AABBs are captured once at registration — buildings never move.
     */
    void addBuildingPieces(const std::vector<std::unique_ptr<class BuildingPiece>>& pieces);

    /**
     * Resolve a body (circle of `radius` on x/z) against walls and standing
     * building pieces. Walls clamp; pieces push out along the axis of least
     * penetration. Mutates position.
     * @returns the live standing piece the push-out contacted (null when the
     * body touched nothing or only walls) — callers use it for ram damage.
     */
    [[nodiscard]] BuildingPiece* collide(Vector3& position, float radius) const;

    /**
     * True when a circle at `position` would overlap a boundary wall or a
     * standing building piece. Pure query (does not mutate position).
     */
    [[nodiscard]] bool isBlockedXZ(const Vector3& position, float radius) const;

    /**
     * Level-aware variant for elevated navigation: ignores nav-only pieces
     * (ramps are the walkable surface at their own level) and pieces whose
     * top is at/below `levelY` (e.g. pillars under the highway deck).
     */
    [[nodiscard]] bool isBlockedXZAt(const Vector3& position, float radius,
                                     float levelY) const;

    /** Boundary walls that block aim/laser raycasts. */
    [[nodiscard]] const std::vector<BoundingBox>& obstacles() const { return obstacles_; }

    /** Draw ground, roads, grass, boundary walls. */
    void draw(const LightingSystem* lighting = nullptr) const;

    /** Road network bounds for rendering. */
    struct RoadSegment {
        Vector3 center;
        Vector3 half;  // x/z half-extents, y ignored
        float yaw = 0.0f;
    };
    [[nodiscard]] const std::vector<RoadSegment>& roads() const { return roads_; }

    /** Grass patch bounds for rendering. */
    struct GrassPatch {
        Vector3 center;
        Vector3 half;
    };
    [[nodiscard]] const std::vector<GrassPatch>& grassPatches() const { return grassPatches_; }

private:
    struct PieceBox {
        BuildingPiece* piece;
        Vector3 min;  // footprint (y ignored)
        Vector3 max;
        float top = 0.0f;      // piece top (y) at registration
        bool navOnly = false;  // blocks nav only; bodies pass (walkable via ground height)
    };

    std::vector<BoundingBox> obstacles_;  // boundary walls, for raycasts
    mutable std::vector<PieceBox> buildingBoxes_;  // standing building pieces

    std::vector<RoadSegment> roads_;
    std::vector<GrassPatch> grassPatches_;

    // Road network generation
    void generateRoadNetwork();
    void generateGrassPatches();

    // Fog parameters
    float fogDensity_ = 0.0015f;
    Color fogColor_ = ColorHex(0x0a0a0a);
};