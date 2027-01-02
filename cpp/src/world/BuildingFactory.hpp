/**
 * BuildingFactory — builds detailed destructible buildings for the city arena.
 * 
 * Each building is assembled from discrete pieces with tight geometry (no gaps):
 *   - Foundation: ground-level base slab extending slightly beyond footprint
 *   - FoundationStep: stairs/ramps up to door level
 *   - Pillars: continuous corner columns (single piece per corner, full height)
 *   - FloorPanels: 2x2 grid per floor, edges touch exactly
 *   - WallPanels: solid wall sections between window frames
 *   - WindowFrames: frames around window openings (open, with no glass panes)
 *   - DoorFrames/Doors: entryways on ground floor
 *   - Cladding: vertical facade strips
 *   - RoofEdge: parapet/cornice
 *   - RoofFeatures: HVAC units, vents, antennae
 *   - LightFixtures: wall-mounted emissive lights
 *   - Rubble: static pre-collapse debris piles (destructible like any piece)
 * 
 * Variable heights (4-12 floors), procedural details per building. The city
 * preset can hand each building a decay profile (weathered facades, destroyed
 * top floors, or a fully collapsed ruin) while the default profile stays
 * byte-for-byte intact for smoke tests.
 * All pieces register with DamageSystem for individual destruction.
 */

#pragma once

#include <memory>

#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "math/Geom.hpp"
#include "world/LightingSystem.hpp"

class LightingSystem;

/** Height of one storey. */
constexpr float kFloorHeight = 3.0f;

/** Collapse physics tuning for falling pieces (driven by CollapseSystem). */
constexpr float kCollapseDrift = 1.5f;     // max horizontal drift speed (u/s)
constexpr float kCollapseSpinRate = 1.2f;  // max tumble rate (rad/s)
constexpr float kCollapseStagger = 0.35f;  // max per-piece start delay (s)

/** Piece lifecycle: standing -> falling (collapse) -> fallen (resting rubble). */
enum class PieceState {
    Standing = 0,
    Falling,
    Fallen,
};

/** Reset the per-frame render-cache bake budget (call once per draw frame). */
void beginBuildingCacheFrame();

/** Render LOD tiers by camera distance (see buildingLodTier). */
enum class BuildingLodTier {
    Near = 0,   // < 60u: draw every piece
    Mid,        // 60-120u: skip small decoration pieces
    Far,        // 120-200u: structural pieces only
    Silhouette, // > 200u: one precomputed bounding box for the building
};

constexpr float kLodNearDistance = 60.0f;
constexpr float kLodMidDistance = 120.0f;
constexpr float kLodFarDistance = 200.0f;
/** Two-tier textured static-mesh LOD switch distance (Near -> Mid-LOD shell). */
constexpr float kBuildingMidLodDistance = 125.0f;

/** Per-surface vertex/attribute accumulator shared by Building caches & CityChunkRenderer. */
struct BakedSurfaceBuffers {
    std::vector<float> pos[kSurfaceKindCount];
    std::vector<float> nrm[kSurfaceKindCount];
    std::vector<float> uv[kSurfaceKindCount];
    std::vector<unsigned char> col[kSurfaceKindCount];
    int faces[kSurfaceKindCount]{};

    void clear() {
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            pos[s].clear();
            nrm[s].clear();
            uv[s].clear();
            col[s].clear();
            faces[s] = 0;
        }
    }

    void appendBox(SurfaceKind surface, const Vector3& center, const Vector3& size,
                   float yaw, float pitch, float roll, Color color,
                   uint8_t faceMask = LightingSystem::kFaceAll, float taper = 1.0f);
};

/**
 * Decoupled visual-only architectural detail (rounded corner columns, domed
 * rooftop cupolas, cylindrical water tanks, HVAC units, antennas, canopies,
 * drainpipes, wall AC units, exposed ruin rebar). Never registered in
 * DamageSystem or Arena; anchored to `parentPieceIndex` so it automatically
 * vanishes when its supporting wall/floor/pillar is destroyed or collapses.
 */
enum class DecorShape : uint8_t {
    Box = 0,
    OctaPrism = 1,      // 8-sided vertical cylinder / tapered dome with smooth normals
    RoundColumn = 2,    // 12-sided smooth rounded vertical bullnose corner drum
    HorizCylinder = 3,  // 8-sided smooth horizontal rounded molding / pipe along local X
};

struct VisualDecor {
    int parentPieceIndex = -1;
    Vector3 center{};
    Vector3 size{};
    float yaw = 0.0f;
    float pitch = 0.0f;
    float roll = 0.0f;
    Color color{};
    SurfaceKind surface = SurfaceKind::FacadeTrim;
    bool emissive = false;
    uint8_t faceMask = LightingSystem::kFaceNoBottom;
    DecorShape shape = DecorShape::Box;
    float taper = 1.0f;
};

/** Piece kinds — order matters for debris material mapping. */
enum class PieceType {
    // Structural
    Foundation = 0,
    FoundationStep,
    Pillar,
    FloorPanel,
    WallPanel,
    WindowFrame,
    WindowGlass,
    DoorFrame,
    Door,
    Cladding,
    RoofEdge,
    RoofFeature,
    LightFixture,
    Rubble,
    // Raised highway
    HighwayDeck,
    HighwayRamp,
    HighwayRail,
    // Street props (ground detail; big ones block movement and are damageable)
    Footpath,
    RoadMarking,
    Crater,
    Rock,
    DeadTree,
    CarWreck,
    Container,
    Barrier,
    Count
};

/** Street-prop descriptor produced by the CityLayout, baked into a
 *  destructible props Building (see makePropsBuilding). */
struct PropSpec {
    enum class Kind {
        Footpath = 0,
        RoadMarking,
        Crater,
        Rock,
        DeadTree,
        CarWreck,
        Container,
        Barrier,
    };
    Kind kind = Kind::Rock;
    Vector3 position{};
    float yaw = 0.0f;
    float pitch = 0.0f;  // lean / overturn
    float roll = 0.0f;
    float scale = 1.0f;  // size multiplier for the kind's base dimensions
    unsigned int seed = 0;
};

/** Elevated architectural sky bridge spanning between two skyscrapers directly
 *  flanking the North or South 4-lane highways (destructible, baked into static VBO). */
struct SkyBridgeSpec {
    Vector3 start{};        // deck bottom-center anchor at first building wall
    Vector3 end{};          // deck bottom-center anchor at opposite building wall
    float width = 7.4f;     // cross-section width perpendicular to span
    float height = 4.2f;    // enclosed glazed truss height
    bool damaged = false;   // partial battle damage (missing glazing / scorched frame)
    unsigned int seed = 0;
};

/** One damageable building piece. */
struct BuildingPiece : Damageable {
    PieceType type = PieceType::Pillar;
    int floorIndex = -1;  // -1 for foundation/roof pieces

    // World-space box (already includes the building's group position).
    Vector3 center{};
    Vector3 half{};
    float yaw = 0.0f;

    /** Base color before damage tinting. */
    Color baseColor{};
    /** Running scorch multiplier (darkens a little on every hit). */
    float scorch = 1.0f;
    /** Scorch value captured when this piece was last baked into a static VBO. */
    mutable float bakedScorch = 1.0f;
    /**
     * Scorch at creation: weathered rubble is born dark, so damage detection
     * compares against this baseline instead of an absolute value.
     */
    float baseScorch = 1.0f;
    /** Top-face inward scale (1.0 = square box) for tapered roof/trim pieces. */
    float taper = 1.0f;
    /** Optional per-piece surface override (SurfaceKind::Count = use default for type). */
    SurfaceKind surfaceOverride = SurfaceKind::Count;
    /** Unlit glowing architectural neon/energy trim strip (baked with alpha = 0). */
    bool emissiveStrip = false;
    /** Break apart immediately into debris when any robot walks/jumps through it (e.g. overhead highway signs). */
    bool fragileWalkThrough = false;
    /** Skip spawning lingering physical debris remnants when destroyed (vanishes immediately). */
    bool skipDeathDebris = false;
    /** LightFixture render shape: 0 = round orb, 1 = oval lens. */
    int fixtureShape = 0;
    /**
     * LightFixture only: index of the wall piece this light mounts on (in the
     * owning building's piece vector, -1 = free-standing). The light goes out
     * when its wall is destroyed.
     */
    int supportIndex = -1;
    /** LightFixture only: part of the failing half that flickers occasionally. */
    bool flickers = false;
    uint32_t flickerSeed = 0;
    /**
     * LightFixture only: world-space outward normal of the surface the glow
     * sprite mounts on (facade normal for wall lights, up for roof lights).
     * Zero for pieces created before this field — drawLightOrb then falls
     * back to a camera-facing sprite.
     */
    Vector3 orbNormal{0.0f, 0.0f, 0.0f};

    /** Collapse lifecycle (CollapseSystem drives Falling/Fallen). */
    PieceState state = PieceState::Standing;
    /** Fall physics: linear velocity + pitch/roll tumble rates. */
    Vector3 velocity{};
    Vector3 spin{};
    float fallPitch = 0.0f;
    float fallRoll = 0.0f;
    /** Staggered start so a collapse cascades instead of moving as one block. */
    float fallDelay = 0.0f;
    /** Delayed collapse for metal pillars / corner fins (collapses 0.5s after floor collapse). */
    bool pillarCollapsePending = false;
    float pillarCollapseDelay = 0.0f;
    float pillarTargetTopY = 0.0f;
    float pillarCollapseVel = 0.0f;
    /** A falling piece damages a robot at most once. */
    bool hasHitRobot = false;
    /** Index inside Arena::rayPieces_ / rayBounds_ (-1 if not yet registered). */
    int32_t rayGridIndex = -1;
    /** Owning Building index in CollapseSystem (-2 = unassigned, -1 = highway, >= 0 = city building). */
    int32_t ownerBuildingIndex = -2;
    /** Non-owning pointer to the owning Building's heap-stable cache-dirty flag. */
    bool* ownerCacheDirty = nullptr;

    void takeDamage(float amount, const Vector3& hitPoint) override;
    float rayHit(const Ray& ray, float maxDist, RobotPart* partOut) const override;
    bool rayBounds(Vector3& minOut, Vector3& maxOut) const override;
    /** Box center for radial damage queries (rocket splash). */
    [[nodiscard]] Vector3 worldCenter() const override { return center; }
};

/** Tier for a piece's distance from the camera. */
[[nodiscard]] BuildingLodTier buildingLodTier(float distance);

/** Small/thin decorations skipped at mid distance. */
[[nodiscard]] bool isDetailPiece(PieceType type);

/** Upright wall-like facade pieces that block bodies over their own y span. */
[[nodiscard]] bool isUprightFacadePiece(PieceType type);

/** Everything skipped at far distance (detail pieces + frames/doors). */
[[nodiscard]] bool isFarDetailPiece(PieceType type);

/** Whether the piece survives the tier's simplification. */
[[nodiscard]] bool pieceVisibleInTier(const BuildingPiece& piece, BuildingLodTier tier);

/** Optional pre-collapsed decay preset applied when the city is generated. */
enum class BuildingDecay {
    None = 0,     // intact layout (smoke-test baseline)
    Weathered,    // all floors, missing facade pieces, base debris piles
    TopFloorLost, // top floor gone, its rubble piled on the remaining roof
    TopHalfLost,  // top half of the floors gone, rubble piled on remaining roof
    TotalRuin,    // every floor gone, large ground rubble mound remains
};

/** Extruded footprint shapes for the city skyline. */
enum class BuildingShape {
    Square = 0,             // rectangular/square prism (legacy default 12x12)
    Octagon,                // 8-sided chamfered-square prism (octagonal)
    HalfSquareHalfOctagon,  // square half + chamfered octagonal half
    Quadrilateral,          // non-rectangular convex 4-gon (trapezoid/parallelogram/etc.)
    Count
};

/** Architectural style controlling facade materials, exo-fins, and rooftop design. */
enum class BuildingStyle {
    Auto = 0,    // deterministic per-building mix (Classic / Hybrid / Futuristic)
    Classic,     // weathered urban concrete & brick
    Hybrid,      // classic structure retrofitted with futuristic metallic fins & conduits
    Futuristic,  // sleek titanium-alloy arcology with exo-buttresses, visors & neon strips
};

/** Placement + shape description for one city building. */
struct BuildingSpec {
    Vector3 position{};
    float yaw = 0.0f;
    BuildingShape shape = BuildingShape::Square;
    int variant = 0;        // shape sub-variant (e.g. quadrilateral flavour)
    int seed = 0;
    BuildingDecay decay = BuildingDecay::None;
    BuildingStyle style = BuildingStyle::Auto;
    int floorsOverride = 0; // 0 = random 4-12; 2/3 forces a low-rise block; 10 for landmark
    /** Scale multipliers applied to the local 12x12 footprint polygon. */
    float footprintScaleX = 1.0f;
    float footprintScaleZ = 1.0f;
    /** Storey height (default kFloorHeight = 3.0u; 6.0u for double-height landmark). */
    float floorHeight = kFloorHeight;
    /** True for the colossal central 10-story landmark tower. */
    bool isLandmark = false;
    /** Disable all wall/roof LightFixtures, neon strips, and emissive beacons (dark ruins). */
    bool noLights = false;
    /** Optional large banked pile of collapsed debris piled up against one side of
     *  the building up to this height in storeys (0 = none; 1.0..3.0 = 1st..3rd floor). */
    float wallDebrisHeightFloors = 0.0f;
    /** Optional catastrophic sideways lean (radians about world Z: negative leans +X,
     *  positive leans -X) pivoting all storeys at/above `leanHingeFloor` across the
     *  4-lane highway to rest against a skyscraper on the opposite side. */
    float leanRoll = 0.0f;
    int leanHingeFloor = 4;
};

/** One destructible building: origin + its pieces. */
struct Building {
    Vector3 origin{};
    float yaw = 0.0f;
    BuildingShape shape = BuildingShape::Square;
    /** Standing floors (after decay); drives collapse roof line and ratios. */
    int floors = 0;
    /** Floors the building was originally designed with (before decay). */
    int plannedFloors = 0;
    /** Storey height of this building (used by collapse roof line). */
    float floorHeight = kFloorHeight;
    BuildingDecay decay = BuildingDecay::None;
    BuildingStyle style = BuildingStyle::Classic;
    bool noLights = false;
    /** World-space footprint polygon (x/z), CCW, including rotation. */
    std::vector<Vector2> footprint;
    /** World-space AABB of the whole building (padded slightly). */
    Vector3 boundsMin{};
    Vector3 boundsMax{};
    std::vector<std::unique_ptr<BuildingPiece>> pieces;
    /** Visual-only architectural decor anchored to pieces (zero physics/damage cost). */
    std::vector<VisualDecor> visualDecors;
    /** Pre-filtered fixture list so drawFixtureGlows() never scans all pieces. */
    std::vector<const BuildingPiece*> lightFixtures;
    /** Primary facade wall surface + color sampled at creation for Mid-LOD shells. */
    SurfaceKind primaryWallSurface = SurfaceKind::Concrete;
    Color primaryWallColor{184, 190, 194, 255};
    Color primaryAccentColor{66, 228, 245, 255};
    float localHalfX = 6.0f;
    float localHalfZ = 6.0f;
    /** Per-floor flags: floor f already triggered a collapse of everything above. */
    std::vector<char> collapsedFloors;

    /**
     * Static render cache: the intact Standing pieces merged into per-surface
     * GPU meshes (lazily baked, budgeted, freed when the building leaves the
     * silhouette range or takes damage). Any damage/death/collapse drops it
     * and the exact per-piece path takes over, preserving destructibility.
     */
    mutable std::unique_ptr<StaticCubeMeshCache> renderCache;
    /** Textured/normal-mapped 3-4 box architectural shell used at 155-305u. */
    mutable std::unique_ptr<StaticCubeMeshCache> midLodCache;
    /** Heap-stable dirty flag shared with pieces (survives Building moves). */
    mutable std::unique_ptr<bool> cacheDirtyFlag_;
    /** Alive pieces at bake time (stale-cache detection) and diagnostics. */
    mutable int renderCacheAliveCount_ = 0;
    mutable int renderCachePieceCount_ = 0;
    /** Cooldown timestamp after damage/death to avoid re-bake churn during gunfire. */
    mutable double lastCacheDirtyTime_ = -10.0;
    /** Hysteresis state for Mid-LOD shell switching so boundaries never flicker. */
    mutable bool midLodActive_ = false;

    /**
     * True when the current piece set can be baked: every alive piece is
     * Standing and not visibly scorched. Dead pieces are allowed (they bake
     * as gaps); a changed alive set re-bakes.
     */
    [[nodiscard]] bool renderCacheBakeable() const;
    /** True when an existing renderCache no longer matches the piece set. */
    [[nodiscard]] bool renderCacheStale() const;
    /** True when this building may substitute its textured Mid-LOD shell. */
    [[nodiscard]] bool canUseMidLod() const {
        return allowSilhouette && silhouetteValid && !runtimeDamage && floors > 0;
    }
    /** Append near-tier Standing pieces + mounts + VisualDecor into `out`.
     *  When `sectorIdx >= 0 && sectorCount > 0`, includes only pieces/decors
     *  whose XZ angle around `sectorOrigin` falls in that angular sector. */
    int appendNearGeometry(BakedSurfaceBuffers& out,
                           int sectorIdx = -1, int sectorCount = 0,
                           const Vector3& sectorOrigin = Vector3{}) const;
    /** Append 3-4 box textured/normal-mapped Mid-LOD shell into `out`. */
    void appendMidLodGeometry(BakedSurfaceBuffers& out) const;
    /** Defer per-building VAO bake cooldown (prevents double-bake on CityChunkRenderer detach). */
    void deferCacheBakeUntil(double now) const { lastCacheDirtyTime_ = now; }
    /** Merge the intact Standing pieces into renderCache (budgeted caller). */
    void bakeRenderCache() const;
    /** Build the lightweight textured Mid-LOD shell into midLodCache. */
    void bakeMidLodCache() const;
    /** Emit surviving fixture glow orbs (mounts optionally baked into static VBOs). */
    int drawFixtureGlows(const LightingSystem* lighting,
                         const geom::Frustum* frustum,
                         const Vector3* cameraPos,
                         bool mountsBaked = false) const;

    /**
     * Silhouette-tier optimization state. While `allowSilhouette` and
     * `silhouetteValid` are both true, far (> kLodFarDistance) buildings draw
     * as a single precomputed bounds box. Losing any facade piece, a collapse
     * or a pre-decayed layout invalidates it so the real pieces draw with the
     * gaps visible.
     *
     * `runtimeDamage` separates in-game destruction from pre-decayed layouts:
     * a damaged building falls back to full Near-tier geometry (so destroyed
     * frames/walls are actually missing), while pre-decayed layouts only need
     * the cheaper Far tier for their missing structural pieces.
     */
    bool allowSilhouette = true;
    bool silhouetteValid = true;
    bool runtimeDamage = false;
    /** True once this building has scattered its 1 ton of destroyed-building scrap metal. */
    bool scrapSpawned = false;

    /**
     * Mark a piece as destroyed. Lights and ground rubble do not change the
     * facade silhouette; every other piece drops the box and switches the
     * building to full-detail fallback rendering.
     */
    void markPieceLost(const BuildingPiece& piece);
    /** Invalidate the silhouette unconditionally (collapse). */
    void invalidateSilhouette() { silhouetteValid = false; }

    /**
     * Draw the building with view culling and LOD simplification.
     * @param frustum view frustum (null = no view culling)
     * @param cameraPos camera position (null = no LOD: every piece draws)
     * @returns the number of pieces actually drawn (diagnostics/tests)
     */
    int draw(const LightingSystem* lighting = nullptr,
             const geom::Frustum* frustum = nullptr,
             const Vector3* cameraPos = nullptr,
             bool allowStaticCache = true) const;

    /** Pre-bake static per-surface VAOs once during match load so walking into
     *  this building's district never pauses to upload meshes mid-gameplay. */
    void prewarmRenderCache() const;

    /**
     * Destroyed/total ratio of the floor's structural metric pieces (Pillar,
     * WallPanel, WindowFrame, WindowGlass). Pillars are single full-height
     * pieces, so they count toward every floor's ratio.
     */
    [[nodiscard]] float structuralRatio(int floor) const;

    /** Mark every alive standing piece above `floor` (plus the roof) as Falling. */
    void triggerCollapse(int floor);
    /** Schedule standing metal pillars & full-height corner fins to collapse
     *  down to `floor`'s height `delaySec` seconds after the floor collapses. */
    void schedulePillarCollapse(int floor, float delaySec = 0.5f);
};

/**
 * Create one building at `position` (world-space x/z of its center, y = 0)
 * and register every piece with the DamageSystem. Wall fixtures are emissive
 * geometry; street lamps provide the point-light illumination.
 * `decay` applies a pre-collapsed dystopian state; `BuildingDecay::None`
 * preserves the original intact layout.
 */
Building createBuilding(const Vector3& position, DamageSystem& damageSystem,
                        int seed = 0, BuildingDecay decay = BuildingDecay::None);

/** Upload accumulated surface buffers into a StaticCubeMeshCache (shared by Highway sectors). */
void uploadBakedSurfaceBuffers(const BakedSurfaceBuffers& buf, StaticCubeMeshCache& out);

/** Create a building from a full layout spec (shape, yaw, low-rise override). */
Building createBuilding(const BuildingSpec& spec, DamageSystem& damageSystem);

/**
 * Create a slice of buildings [startIdx, endIdx) in parallel across worker
 * threads, then register every generated piece with `damageSystem` on the
 * calling thread and append the finished buildings to `out`.
 */
void createBuildingsRangeParallel(const std::vector<BuildingSpec>& specs,
                                  size_t startIdx, size_t endIdx,
                                  DamageSystem& damageSystem,
                                  std::vector<Building>& out);

/**
 * Build one district's street props (footpaths, road markings, craters, rocks,
 * dead trees, wrecked cars) as a single destructible Building. Pieces register
 * with the DamageSystem and the arena like any building piece; large props
 * (cars, trees, big rocks) block movement and navigation. The building spans
 * the whole district: it never uses the silhouette box and relies on the
 * static render cache for cheap drawing.
 */
Building makePropsBuilding(const std::vector<PropSpec>& props, DamageSystem& damageSystem);

/**
 * Build all elevated architectural sky bridges spanning between opposing
 * highway skyscrapers as a single destructible Building with static VBO caching.
 */
Building makeSkyBridgesBuilding(const std::vector<SkyBridgeSpec>& bridges,
                                DamageSystem& damageSystem);

/** Local-space footprint polygon for a shape variant (x/z, CCW, origin-centered). */
std::vector<Vector2> buildingFootprintLocal(BuildingShape shape, int variant);

/** Transform a local footprint polygon into world space for (origin, yaw). */
std::vector<Vector2> transformFootprint(const std::vector<Vector2>& local,
                                        const Vector3& origin, float yaw);

/** Rotate a local XZ offset into world for a building yaw (rayObb convention). */
Vector3 buildingLocalToWorld(const Vector3& local, float yaw);

/**
 * Add one piece to `building` and register it with the DamageSystem.
 * @returns the raw piece pointer (owned by the building) so callers can tweak
 *          piece state afterwards (e.g. the highway's ramp pitch).
 */
BuildingPiece* addBuildingPiece(Building& building, DamageSystem& damageSystem,
                                PieceType type, int floor, const Vector3& center,
                                const Vector3& size, float yaw, const Color& baseColor);

/** Colors used for building pieces (also reused for debris of the same kind). */
Color pieceColor(PieceType type);

// Rubble helpers (also used by the highway for destroyed-section debris piles).
BuildingPiece* addRubbleChunk(Building& building, DamageSystem& damageSystem,
                              uint32_t seed, const Vector3& center, const Vector3& size,
                              float yaw, float pitch, float roll, int floorIndex);
void addRubbleMound(Building& building, DamageSystem& damageSystem, uint32_t seed,
                    const Vector3& baseCenter, float baseY, float radiusX,
                    float radiusZ, float height, int count, int floorIndex);