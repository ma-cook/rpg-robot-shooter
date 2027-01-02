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
#include "robot/RobotFactory.hpp"
#include "world/CityLayout.hpp"
#include "world/LightingSystem.hpp"

class BuildingPiece;
class CentralTowerSystem;
class CityLayout;
class LightingSystem;
class MilitaryBaseSystem;
class NorthFrontierSystem;
class RaisedRailwaySystem;
class ShippingContainerSystem;
class WeaponsFactorySystem;

class Arena {
public:
    /** Default full side length retained by skirmish and isolated tests. */
    static constexpr float kArenaSize = 600.0f;
    /** Height of the four boundary walls. */
    static constexpr float kWallHeight = 8.0f;
    /** Thickness of the four boundary walls. */
    static constexpr float kWallThickness = 1.5f;

    explicit Arena(float arenaSize = kArenaSize, float northExtension = 0.0f,
                   float southExtension = 0.0f, float eastExtension = 0.0f,
                   float westExtension = 0.0f);
    ~Arena();

    [[nodiscard]] float size() const { return arenaSize_; }
    [[nodiscard]] float northExtension() const { return northExtension_; }
    [[nodiscard]] float southExtension() const { return southExtension_; }
    [[nodiscard]] float eastExtension() const { return eastExtension_; }
    [[nodiscard]] float westExtension() const { return westExtension_; }
    [[nodiscard]] float minX() const { return -arenaSize_ * 0.5f - eastExtension_; }
    [[nodiscard]] float maxX() const { return arenaSize_ * 0.5f + westExtension_; }
    [[nodiscard]] float minZ() const { return -arenaSize_ * 0.5f - southExtension_; }
    [[nodiscard]] float maxZ() const { return arenaSize_ * 0.5f + northExtension_; }

    /**
     * Initialize arena geometry and register with LightingSystem.
     * Must be called after OpenGL context is available.
     */
    void init(LightingSystem* lighting);

    /** Copy roads, terrain hills, and basement layout from CityLayout. */
    void configureLayout(const CityLayout& layout);

    /** Attach the North AI Military Base for collision, HQ floors/ramps, and raycasts. */
    void setMilitaryBase(const MilitaryBaseSystem* base) { militaryBase_ = base; }
    /** Attach the South Robot Base (ruined in New Game, operational in Skirmish). */
    void setSouthMilitaryBase(const MilitaryBaseSystem* base) { southMilitaryBase_ = base; }
    /** Attach the 6-story Central Landmark Tower for collision, floors/ramps, and raycasts. */
    void setCentralTower(const CentralTowerSystem* tower) { centralTower_ = tower; }
    /** Attach the East Run-Down Weapons Factory for collision, multi-floor ramps, and raycasts. */
    void setWeaponsFactory(const WeaponsFactorySystem* factory) { weaponsFactory_ = factory; }
    /** Attach the South East-to-West Raised Railway for pier collision, viaduct deck, and raycasts. */
    void setRaisedRailway(const RaisedRailwaySystem* railway) { raisedRailway_ = railway; }
    /** Attach the North Canyon, Futuristic Bridge, Mountain Range & Blocked Tunnel. */
    void setNorthFrontier(const NorthFrontierSystem* frontier) { northFrontier_ = frontier; }
    /** Attach scattered open & factory lootable shipping containers for collision/nav/raycasts. */
    void setShippingContainers(const ShippingContainerSystem* containers) {
        shippingContainers_ = containers;
    }

    /** Central underground basement specification (disabled on isolated arenas). */
    [[nodiscard]] const BasementSpec& basement() const { return basement_; }

    /** Advance animated fortified basement blast gate based on nearby robot positions. */
    void updateBasement(float dt, const std::vector<Vector3>& robotPositions);
    [[nodiscard]] float basementGateOpenFrac() const { return basementGateOpenFrac_; }
    /** Permanently blow open the fortified basement blast doors inward into the basement. */
    void explodeBasementDoors();
    [[nodiscard]] bool basementDoorsDestroyed() const { return basementGateDestroyed_; }
    [[nodiscard]] bool inBasementSideRoom(float x, float z, float margin = 0.0f) const;
    [[nodiscard]] bool inBasementAllySideRoom(float x, float z, float margin = 0.0f) const;
    [[nodiscard]] bool inBasementStorageRoom(float x, float z, float margin = 0.0f) const;
    [[nodiscard]] bool inBasementCommandRoom(float x, float z, float margin = 0.0f) const;
    [[nodiscard]] bool inBasementMediumFactoryRoom(float x, float z, float margin = 0.0f) const;
    /** True when (x, z) lies inside the horizontal footprint of the main basement,
     *  any excavated side room, or the ramp trench (prevents negative-Y craters/canyons
     *  elsewhere on the map from triggering underground basement logic). */
    [[nodiscard]] bool inBasementHorizontalBounds(float x, float z, float margin = 0.0f) const;

    /** True when (x, z) falls inside the open street ramp trench into the basement. */
    [[nodiscard]] bool inBasementRampOpening(float x, float z,
                                             float margin = 0.0f) const;

    /** Linear elevation of the basement ramp roadway at world x. */
    [[nodiscard]] float basementRampY(float x) const;

    /**
     * Walkable ground height considering the underground basement and its single
     * access ramp. Returns 0 on normal street ground, the sloped ramp height
     * inside the trench, or `basement.floorY` when already underground.
     * Sets `*blockedOut` true if a body attempts to clip into the underside of
     * the ramp from below.
     */
    [[nodiscard]] float basementGroundHeight(const Vector3& pos, float bodyY,
                                             float stepUp,
                                             bool* blockedOut = nullptr) const;

    /**
     * Lowest basement ceiling underside above `fromY` at `(pos.x, pos.z)`
     * (`1e30f` when above ground or inside the open ramp trench).
     */
    [[nodiscard]] float basementCeilingAbove(const Vector3& pos,
                                             float fromY) const;

    /**
     * Raycast against basement floor, ceiling slab (respecting the ramp cutout),
     * perimeter walls, support pillars, ramp roadway, and ramp retaining walls.
     */
    [[nodiscard]] bool rayHitBasement(const Ray& ray, float maxDistance,
                                      float& hitDistOut,
                                      Vector3* normalOut = nullptr) const;

    /**
     * Terrain height of the traversable hills at `pos` (0 away from hills).
     * Piecewise-constant over a 2 m cell grid sampled at cell centers — the
     * exact surface the baked terrain cubes render.
     */
    [[nodiscard]] float hillGroundHeight(const Vector3& pos) const;

    /**
     * Signed terrain elevation combining sand hills (positive) and blasted
     * traversable craters (negative bowls down to -22.2u + raised blast rims).
     */
    [[nodiscard]] float craterGroundDelta(const Vector3& pos) const;
    [[nodiscard]] float terrainGroundHeight(const Vector3& pos) const;

    /** Analytical heightfield raycast against the East Wasteland cratered ground. */
    [[nodiscard]] bool rayHitTerrain(const Ray& ray, float maxDistance,
                                     float& hitDistOut,
                                     Vector3* normalOut = nullptr) const;

    /** Blasted impact craters placed in the East Wasteland extension. */
    [[nodiscard]] const std::vector<CraterSpec>& craters() const { return craters_; }

    /**
     * Register building pieces for movement and floor support. Ground-standing
     * pieces (foundation, pillars, ground rubble) block bodies; every
     * FloorPanel is registered as an elevated slab that can be stood on,
     * landed on, rammed from the side, or jumped through from below; upright
     * facade pieces (walls, glass, frames, doors) block bodies over their own
     * vertical span and can be rammed/destroyed to open a real gap.
     * Footprints are captured once at registration — buildings never move.
     */
    void addBuildingPieces(const std::vector<std::unique_ptr<class BuildingPiece>>& pieces);
    /** Overload taking the DamageSystem for call-site symmetry with markRaySpatiallyIndexed. */
    void addBuildingPieces(const std::vector<std::unique_ptr<class BuildingPiece>>& pieces,
                           DamageSystem& damageSystem);
    /** Index destructible pieces in Arena's ray/splash grid only (for facilities
     *  like WeaponsFactorySystem that own their own multi-floor collision/ramps). */
    void addRayOnlyPieces(const std::vector<std::unique_ptr<class BuildingPiece>>& pieces,
                          DamageSystem& damageSystem);

    /** Static geometry candidates along a ray; exact hits remain caller-owned. */
    [[nodiscard]] const std::vector<BuildingPiece*>& rayCandidates(
        const Vector3& origin, const Vector3& direction, float maxDistance) const;

    /** Static building pieces overlapping an XZ radius (for rocket splash). */
    [[nodiscard]] const std::vector<BuildingPiece*>& piecesInRadius(
        const Vector3& center, float radius) const;

    /**
     * Resolve a body (circle of `radius` on x/z) against walls and standing
     * building pieces. Walls clamp; ground pieces push out along the local
     * axis of least penetration. Elevated FloorPanel slabs only push a body
     * that vertically overlaps them while standing outside their footprint
     * (side contact); standing/landing on top and passing underneath are left
     * to the surface queries. Upright facade pieces push while the body's
     * vertical span overlaps them. Mutates position.
     * @returns the live standing piece the push-out contacted (null when the
     * body touched nothing or only walls) — callers use it for ram damage.
     * @param bodyTop height of the body's top above its feet (robot class).
     */
    [[nodiscard]] BuildingPiece* collide(Vector3& position, float radius,
                                         float bodyTop = kRobotTopHeight) const;

    /**
     * Instantly shatter any fragile walk-through pieces (such as overhead
     * raised-highway sign panels and gantry trusses) overlapped by a robot's
     * body cylinder, spawning flying debris without pushing the robot back.
     */
    void shatterFragileAt(const Vector3& position, float radius, float bodyTop,
                          DamageSystem& damageSystem) const;

    /**
     * Highest Standing FloorPanel top at (x,z) at or below bodyY + stepUp
     * (0 when no slab supports the body). The body stays supported within a
     * small margin past the slab edge. Pure query; never damages pieces.
     */
    [[nodiscard]] float floorGroundHeight(const Vector3& pos, float bodyY,
                                          float stepUp) const;

    /**
     * Lowest Standing FloorPanel underside above fromY at (x,z) within a
     * small footprint margin (1e30f when clear). `pieceOut` receives the slab
     * to break, or null when clear.
     */
    [[nodiscard]] float floorUndersideAbove(const Vector3& pos, float fromY,
                                             BuildingPiece** pieceOut = nullptr) const;

    /**
     * True when a ground-level body circle at `position` would overlap a
     * boundary wall, a standing ground piece, or a standing upright facade
     * piece overlapping the body's vertical span (nav-only ramps included).
     * Pure query.
     */
    [[nodiscard]] bool isBlockedXZ(const Vector3& position, float radius,
                                   float bodyTop = kRobotTopHeight) const;

    /**
     * Level-aware variant for elevated navigation: ignores nav-only pieces
     * (ramps are the walkable surface at their own level) and pieces whose
     * vertical span does not overlap the body standing at `levelY` (e.g.
     * pillars under the highway deck, or ground-floor walls below the deck).
     */
    [[nodiscard]] bool isBlockedXZAt(const Vector3& position, float radius,
                                     float levelY, float bodyTop = kRobotTopHeight) const;

    /**
     * Fast bulk ground-layer walkability rasterizer for TacticalMap::rebuildGrid().
     * Produces identical results to testing isBlockedXZ() on every cell center,
     * but rasterizes building pieces and shipping containers directly onto only
     * their overlapped cells and evaluates facility bounds in parallel rows.
     */
    void fillGroundWalkableGrid(std::vector<uint8_t>& walkable,
                                int cellsX, int cellsZ,
                                float navMinX, float navMinZ, float cellSize,
                                float radius, float bodyTop = kRobotTopHeight) const;

    /** Pre-build the static spatial ground & basement VAO caches during load. */
    void prewarmDrawCaches(const LightingSystem* lighting) const;

    /** Update a piece's contiguous ray-broadphase AABB after collapse motion. */
    void syncRayPieceBounds(const BuildingPiece& piece);
    /** Mark a destroyed piece as skipped in contiguous ray-broadphase queries. */
    void markRayPieceDead(const BuildingPiece& piece);

    /** Boundary walls that block aim/laser raycasts. */
    [[nodiscard]] const std::vector<BoundingBox>& obstacles() const { return obstacles_; }

    /** Draw ground, roads, boundary walls, and basement (frustum/fog-culled by tile). */
    void draw(const LightingSystem* lighting = nullptr,
              const Vector3* cameraPos = nullptr,
              const geom::Frustum* frustum = nullptr,
              bool flushImmediately = true) const;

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
        float top = 0.0f;       // piece top (y) at registration
        float bottom = 0.0f;    // piece bottom (y) at registration
        bool navOnly = false;     // blocks nav only; bodies pass (walkable via ground height)
        bool floorSlab = false;   // elevated FloorPanel: support/side only, never a ground wall
        bool walkableTop = false; // walkable top surface (FloorPanel, Foundation, FoundationStep)
        bool sideSolid = false;   // upright facade piece: blocks bodies over its y span
    };

    [[nodiscard]] float roadSidewalkHeight(const Vector3& pos) const;

    static constexpr float kGridCellSize = 24.0f;

    void rebuildGrid();
    void ensureDrawCaches(const LightingSystem* lighting) const;
    void registerBoxInGrid(size_t index);
    [[nodiscard]] const std::vector<size_t>& queryCandidates(const Vector3& pos,
                                                             float radius) const;
    [[nodiscard]] static bool circleTouchesObb(const Vector3& pos, float radius,
                                               const PieceBox& box);

    std::vector<BoundingBox> obstacles_;  // boundary walls, for raycasts
    std::vector<PieceBox> buildingBoxes_;  // standing building pieces
    float arenaSize_ = kArenaSize;
    float northExtension_ = 0.0f;
    float southExtension_ = 0.0f;
    float eastExtension_ = 0.0f;
    float westExtension_ = 0.0f;
    int gridCols_ = 25;
    int gridRows_ = 25;
    float gridOriginX_ = -300.0f;
    float gridOriginZ_ = -300.0f;
    std::vector<std::vector<size_t>> grid_;
    struct RayPieceBounds {
        float minX = 0.0f;
        float maxX = 0.0f;
        float minY = 0.0f;
        float maxY = 0.0f;
        float minZ = 0.0f;
        float maxZ = 0.0f;
    };

    std::vector<BuildingPiece*> rayPieces_;
    std::vector<RayPieceBounds> rayBounds_;
    std::vector<std::vector<size_t>> rayGrid_;
    std::vector<BuildingPiece*> fragilePieces_;
    float fragileMinY_ = 1e30f;
    mutable std::vector<size_t> rayVisitStamp_;
    mutable std::vector<BuildingPiece*> rayScratch_;
    mutable uint32_t rayQueryStamp_ = 0;
    mutable std::vector<size_t> queryScratch_;
    mutable std::vector<int> visitStamp_;
    mutable int queryStamp_ = 0;

    struct BuildingPathFootprint {
        Vector3 position{};
        float yaw = 0.0f;
        float halfX = 6.0f;
        float halfZ = 6.0f;
        uint32_t seed = 0u;
    };

    std::vector<RoadSegment> roads_;
    std::vector<GrassPatch> grassPatches_;
    std::vector<BuildingPathFootprint> buildingPathFootprints_;

    /**
     * Static ground cover split into frustum/fog-culled ~300u spatial tiles
     * plus a dedicated underground basement cache (skipped when far from the
     * central ramp above ground). Built lazily on the first lit draw.
     */
    struct GroundTile {
        Vector3 boundsMin{};
        Vector3 boundsMax{};
        Vector3 boundsCenter{};
        float boundsRadius = 0.0f;
        std::unique_ptr<StaticCubeMeshCache> cache;
    };
    mutable std::vector<GroundTile> groundTiles_;
    mutable std::unique_ptr<StaticCubeMeshCache> basementCache_;
    mutable bool drawCachesBuilt_ = false;

    /** Traversable terrain hills (from the city layout). */
    std::vector<HillSpec> hills_;
    /** Traversable blasted impact craters in the East, West, and South Wasteland zones. */
    std::vector<CraterSpec> craters_;
    /** Uniform 64u XZ spatial acceleration grid for O(1) craterGroundDelta queries. */
    static constexpr float kCraterCellSize = 64.0f;
    int craterGridCols_ = 0;
    int craterGridRows_ = 0;
    float craterOriginX_ = 0.0f;
    float craterOriginZ_ = 0.0f;
    bool hasCityInteriorCraters_ = false;
    std::vector<std::vector<uint16_t>> craterGrid_;
    /** Per-64u cell max terrain elevation (craters + hills); < -1e20f means flat y=0. */
    std::vector<float> terrainCellMaxY_;
    void rebuildCraterSpatialGrid();
    /** Central underground basement with ramp, fortified gate, and side room. */
    BasementSpec basement_;
    float basementGateOpenFrac_ = 0.0f;
    bool basementGateDestroyed_ = false;
    /** Circular central ring road rendered smoothly around (0, 0). */
    CircularRoadSpec circularRoad_{};
    /** Non-owning pointer to North AI Military Base (optional). */
    const MilitaryBaseSystem* militaryBase_ = nullptr;
    /** Non-owning pointer to South Robot Base (optional). */
    const MilitaryBaseSystem* southMilitaryBase_ = nullptr;
    /** Non-owning pointer to 6-story Central Landmark Tower (optional). */
    const CentralTowerSystem* centralTower_ = nullptr;
    /** Non-owning pointer to East Run-Down Weapons Factory Compound (optional). */
    const WeaponsFactorySystem* weaponsFactory_ = nullptr;
    /** Non-owning pointer to South East-to-West Raised Railway Viaduct (optional). */
    const RaisedRailwaySystem* raisedRailway_ = nullptr;
    /** Non-owning pointer to North Canyon, Bridge, Mountains & Blocked Tunnel (optional). */
    const NorthFrontierSystem* northFrontier_ = nullptr;
    /** Non-owning pointer to scattered open & factory lootable shipping containers (optional). */
    const ShippingContainerSystem* shippingContainers_ = nullptr;
    /** North frontier canyon spec cached from CityLayout for sand ground cutout. */
    NorthFrontierSpec northFrontierSpec_{};
    /** Terrain cell size: physical ground and rendered cubes share it. */
    static constexpr float kHillCellSize = 2.0f;
};
