/**
 * WeaponsFactorySystem — Expanded Run-Down Destructible East Weapons Factory
 * Compound (New Game / Survival).
 *
 * Located on the East (-X) side of the 1200x1200 survival map (x in [-422, -202],
 * z in [-146, +146]) cleanly inside the 4-lane oval highway:
 *   - Half-collapsed, fully DESTRUCTIBLE concrete & rusted-steel perimeter walls
 *     (~50% standing detailed wall panels, ~50% collapsed breaches & rubble)
 *   - 3 expanded, different-sized, fully DESTRUCTIBLE multi-story weapons
 *     production halls with 13.0u-tall floors (12.2u clear > Medium Heavy robot),
 *     wide 9.0u unobstructed interior ramps, 2 extra ground-floor rooms and
 *     1 extra 2nd-floor room per building, and city-grade architectural detail
 *     (square-framed industrial windows, recessed wall-panel reliefs, rounded
 *     corner columns, bullnose cornices, exterior pipes, HVAC louvers, vents):
 *       1. Handgun Assembly Plant      (76u x 86u,  2 stories, 1 ramp, 3 extra rooms)
 *       2. Rifle Manufacturing Arsenal (86u x 106u, 3 stories, 2 ramps, 3 extra rooms)
 *       3. Shoulder Rocket Foundry     (98u x 166u, 3 stories, 2 ramps, 3 extra rooms)
 *   - Per-zone baked StaticCubeMeshCaches (4 zones: perimeter + 3 halls) that
 *     dynamically re-bake only the damaged zone when walls/slabs are shot out.
 */

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "robot/RobotFactory.hpp"
#include "world/BuildingFactory.hpp"
#include "world/CityLayout.hpp"
#include "world/LightingSystem.hpp"

namespace geom {
struct Frustum;
}

class WeaponsFactorySystem {
public:
    static constexpr float kFloorHeight = 13.0f;    // 12.2u clear > Medium (9.9u)
    static constexpr float kSlabThickness = 0.8f;
    static constexpr float kDoorWidth = 10.6f;
    static constexpr float kDoorHeight = 11.2f;
    static constexpr int kZoneCount = 5;            // 0=walls, 1=handgun, 2=rifle, 3=rocket, 4=yard

    struct SolidBox {
        Vector3 min{};
        Vector3 max{};
        bool blocksNav = true;
        bool walkableTop = false;
        bool ceilingBlock = false;
        int pieceIndex = -1;  // index into destructiblePieces_ (-1 = indestructible)
    };

    struct SolidZone {
        BoundingBox bounds{};
        size_t beginIdx = 0;
        size_t endIdx = 0;
    };

    struct RampSlab {
        int buildingIndex = 0;
        float xMin = 0.0f;
        float xMax = 0.0f;
        float zStart = 0.0f;
        float zEnd = 0.0f;
        float yStart = 0.0f;
        float yEnd = 0.0f;
    };

    struct VisualBox {
        Vector3 center{};
        Vector3 size{};
        Color color{};
        float yaw = 0.0f;
        float pitch = 0.0f;
        float roll = 0.0f;
        bool emissive = false;
        float emissiveScale = 1.0f;
        SurfaceKind surface = SurfaceKind::Concrete;
        bool isPrism = false;
        bool isHorizCyl = false;
        float taper = 1.0f;
        int zoneIndex = 0;
        int parentPieceIndex = -1;  // hides & darkens with parent BuildingPiece
    };

    struct FacilityFootprint {
        Vector2 minXZ{};
        Vector2 maxXZ{};
        const char* label = "";
        Color tint{};
        int floors = 2;
        int groundExtraRooms = 2;
        int secondFloorExtraRooms = 1;
    };

    struct PatrolAssignment {
        int buildingIndex = 0;
        RobotClass robotClass = RobotClass::Standard;
        Vector3 spawnPosition{};
        std::vector<Vector3> waypoints;
    };

    WeaponsFactorySystem() = default;
    ~WeaponsFactorySystem();

    WeaponsFactorySystem(const WeaponsFactorySystem&) = delete;
    WeaponsFactorySystem& operator=(const WeaponsFactorySystem&) = delete;

    /** Build the expanded destructible compound, extra rooms, ramps, patrols, and lights. */
    void configure(const WeaponsFactorySpec& spec, DamageSystem* damageSystem,
                   LightingSystem* lighting);
    void shutdown(LightingSystem* lighting);

    [[nodiscard]] bool enabled() const { return spec_.enabled; }
    [[nodiscard]] const WeaponsFactorySpec& spec() const { return spec_; }
    [[nodiscard]] bool inCompoundBoundsXZ(float x, float z, float margin = 0.0f) const;

    // --- Collision, multi-floor / interior ramp height, ceiling, and raycast ---
    /** Resolves XZ collision and returns the contacted destructible BuildingPiece (if any). */
    BuildingPiece* collide(Vector3& pos, float radius,
                           float bodyTop = kRobotTopHeight) const;
    [[nodiscard]] bool isBlockedXZ(const Vector3& pos, float radius,
                                   float levelY = 0.0f,
                                   float bodyTop = kRobotTopHeight) const;
    [[nodiscard]] float groundHeight(const Vector3& pos, float bodyY,
                                     float stepUp,
                                     bool* blockedOut = nullptr) const;
    [[nodiscard]] float ceilingAbove(const Vector3& pos, float fromY) const;
    [[nodiscard]] bool rayHit(const Ray& ray, float maxDistance,
                              float& hitDistOut,
                              Vector3* normalOut = nullptr) const;

    /** Render per-zone baked compound meshes (re-baking dirty zones on destruction). */
    void draw(const LightingSystem& lighting, const geom::Frustum* frustum,
              const Vector3& cameraPos, float timeSec) const;

    /** Pre-bake all Weapons Factory zone VAOs during match loading. */
    void prewarmDrawCaches() const;

    [[nodiscard]] const std::vector<std::unique_ptr<BuildingPiece>>& destructiblePieces() const {
        return destructiblePieces_;
    }
    [[nodiscard]] const std::vector<FacilityFootprint>& facilityFootprints() const {
        return footprints_;
    }
    [[nodiscard]] const std::vector<RampSlab>& ramps() const { return ramps_; }
    [[nodiscard]] const std::vector<PatrolAssignment>& patrolAssignments() const {
        return patrols_;
    }
    [[nodiscard]] int standingWallSegments() const { return standingWallSegments_; }
    [[nodiscard]] int collapsedWallSegments() const { return collapsedWallSegments_; }
    [[nodiscard]] int destructibleWallPieceCount() const { return wallPieceCount_; }
    [[nodiscard]] int destructibleBuildingPieceCount() const { return buildingPieceCount_; }

private:
    struct ZoneCache {
        Vector3 boundsMin{};
        Vector3 boundsMax{};
        Vector3 boundsCenter{};
        float boundsRadius = 0.0f;
        std::unique_ptr<StaticCubeMeshCache> cache;
        std::unique_ptr<bool> dirtyFlag;
        double lastBakeTime = -10.0;
        int lastAliveCount = 0;
        bool built = false;
    };

    void buildGeometry(DamageSystem* damageSystem, LightingSystem* lighting);
    void buildHalfCollapsedPerimeterWalls(LightingSystem* lighting);
    void buildHandgunPlant(LightingSystem* lighting);
    void buildRifleArsenal(LightingSystem* lighting);
    void buildRocketFoundry(LightingSystem* lighting);
    void buildExteriorYardDetails(LightingSystem* lighting);
    void buildPatrolRoutes();

    /** Create a shootable, destructible structural solid + linked visual box.
     *  Returns the index into `destructiblePieces_` (or -1 if damageSystem is null). */
    int addDestructibleSolid(const Vector3& minPt, const Vector3& maxPt, Color color,
                             SurfaceKind surface, PieceType pieceType, float maxHealth,
                             bool blocksNav = true, bool walkableTop = false,
                             bool ceilingBlock = false);
    /** Add an exterior architectural wall bay (1 floor tall) with recessed panel
     *  moldings or a square-framed industrial window opening (no floating frames). */
    void addDetailedExteriorBay(float x0, float x1, float y0, float y1,
                                float z0, float z1, bool alongX, float outSign,
                                bool withWindow, Color wallCol, Color trimCol,
                                Color windowGlow, bool blocksNav);
    /** Add a destructible interior room partition wall (optionally with an open doorway). */
    void addPartitionWallZ(float xWall, float wallT, float z0, float z1,
                           float y0, float y1, float doorZ, float doorW,
                           Color wallCol, Color trimCol, bool blocksNav);
    void addPartitionWallX(float zWall, float wallT, float x0, float x1,
                           float y0, float y1, float doorX, float doorW,
                           Color wallCol, Color trimCol, bool blocksNav);

    void addSolidVisual(const Vector3& minPt, const Vector3& maxPt, Color color,
                        SurfaceKind surface = SurfaceKind::Concrete,
                        bool blocksNav = true, bool walkableTop = false,
                        bool ceilingBlock = false);
    void addDecorBox(const Vector3& center, const Vector3& size, Color color,
                     SurfaceKind surface = SurfaceKind::Concrete,
                     bool emissive = false, float emissiveScale = 1.0f,
                     float yaw = 0.0f, float pitch = 0.0f, float roll = 0.0f,
                     float taper = 1.0f, int parentPiece = -1);
    void addDecorPrism(const Vector3& center, const Vector3& size, Color color,
                       SurfaceKind surface = SurfaceKind::Metal,
                       float taper = 1.0f, float yaw = 0.0f, int parentPiece = -1);
    void addDecorHorizCyl(const Vector3& center, const Vector3& size, Color color,
                          SurfaceKind surface = SurfaceKind::FacadeTrim,
                          float yaw = 0.0f, int parentPiece = -1);

    struct RoomSpec {
        float annexX0 = 0.0f;
        float annexX1 = 0.0f;  // partition wall line separating annex from main hall
        float splitZ = 0.0f;   // splits ground annex into 2 ground-floor rooms
        float doorRoom0Z = 0.0f;
        float doorRoom1Z = 0.0f;
        float floor1Z0 = 0.0f; // 1 extra room on 2nd floor: z in [floor1Z0, floor1Z1]
        float floor1Z1 = 0.0f;
        float doorFloor1Z = 0.0f;
    };

    void addRampedBuildingShell(int buildingIndex,
                                float x0, float x1, float z0, float z1,
                                int floors,
                                const std::vector<RampSlab>& bldRamps,
                                const RoomSpec& rooms,
                                float doorSouthX, float doorNorthX,
                                float doorWestZ,
                                Color wallCol, Color trimCol, Color floorCol,
                                Color accentGlow,
                                LightingSystem* lighting,
                                float highwayGapHalfZ = 0.0f);
    void bakeZoneCache(int zoneIdx) const;
    [[nodiscard]] bool pieceAlive(int pieceIndex) const;

    WeaponsFactorySpec spec_{};
    DamageSystem* damageSystem_ = nullptr;
    int currentZone_ = 0;

    std::vector<SolidBox> solids_;
    std::vector<SolidZone> solidZones_;
    std::vector<RampSlab> ramps_;
    std::vector<VisualBox> staticVisuals_;
    std::vector<std::unique_ptr<BuildingPiece>> destructiblePieces_;
    std::vector<FacilityFootprint> footprints_;
    std::vector<PatrolAssignment> patrols_;
    std::vector<int> lightIds_;
    int standingWallSegments_ = 0;
    int collapsedWallSegments_ = 0;
    int wallPieceCount_ = 0;
    int buildingPieceCount_ = 0;

    mutable std::vector<ZoneCache> zoneCaches_;
};
