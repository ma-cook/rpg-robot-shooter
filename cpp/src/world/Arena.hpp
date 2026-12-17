/**
 * Arena — city level geometry with roads, grass patches, and boundary walls.
 *
 * The arena is a 600x600 square. Layout data (roads, grass, buildings, highway)
 * comes from CityLayout; a default-constructed Arena only carries the boundary
 * walls so isolated smoke tests stay self-contained.
 *
 * Collision uses oriented footprints for rotated building pieces plus a coarse
 * uniform XZ grid so queries over thousands of ground pieces stay cheap.
 */

#pragma once

#include "common.hpp"
#include "core/DamageSystem.hpp"

class BuildingPiece;
class CityLayout;
class LightingSystem;

class Arena {
public:
    /** Full side length of the square arena (extends from -300 to +300 on x/z). */
    static constexpr float kArenaSize = 600.0f;
    /** Height of the four boundary walls. */
    static constexpr float kWallHeight = 8.0f;
    /** Thickness of the four boundary walls. */
    static constexpr float kWallThickness = 1.5f;

    Arena();
    ~Arena();

    /**
     * Initialize arena geometry and register with LightingSystem.
     * Must be called after OpenGL context is available.
     */
    void init(LightingSystem* lighting);

    /** Copy roads and grass patches from the deterministic city layout. */
    void configureLayout(const CityLayout& layout);

    /**
     * Register building pieces as movement obstacles. Only pieces that stand
     * on the ground (foundation, pillars, ground-floor panels) block a walking
     * robot. Footprints are captured once at registration — buildings never move.
     */
    void addBuildingPieces(const std::vector<std::unique_ptr<class BuildingPiece>>& pieces);

    /**
     * Resolve a body (circle of `radius` on x/z) against walls and standing
     * building pieces. Walls clamp; pieces push out along the local axis of
     * least penetration. Mutates position.
     * @returns the live standing piece the push-out contacted (null when the
     * body touched nothing or only walls) — callers use it for ram damage.
     */
    [[nodiscard]] BuildingPiece* collide(Vector3& position, float radius) const;

    /**
     * True when a circle at `position` would overlap a boundary wall or a
     * standing building piece (including nav-only ramps). Pure query.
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
        Vector3 center;  // x/z footprint center (y ignored)
        Vector3 half;    // local x/z half extents
        float yaw = 0.0f;
        float cosYaw = 1.0f;
        float sinYaw = 0.0f;
        float top = 0.0f;      // piece top (y) at registration
        bool navOnly = false;  // blocks nav only; bodies pass (walkable via ground height)
    };

    static constexpr float kGridCellSize = 24.0f;
    static constexpr int kGridDim = 25;  // 25 * 24 = 600

    void rebuildGrid();
    void registerBoxInGrid(size_t index);
    [[nodiscard]] const std::vector<size_t>& queryCandidates(const Vector3& pos,
                                                             float radius) const;
    [[nodiscard]] static bool circleTouchesObb(const Vector3& pos, float radius,
                                               const PieceBox& box);

    std::vector<BoundingBox> obstacles_;  // boundary walls, for raycasts
    std::vector<PieceBox> buildingBoxes_;  // standing building pieces
    std::vector<std::vector<size_t>> grid_;
    mutable std::vector<size_t> queryScratch_;
    mutable std::vector<int> visitStamp_;
    mutable int queryStamp_ = 0;

    std::vector<RoadSegment> roads_;
    std::vector<GrassPatch> grassPatches_;
};
