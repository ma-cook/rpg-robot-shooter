/**
 * Highway — the raised freeway structure: deck, edge rails and support
 * pillars, in two flavours:
 *   - legacy straight north-south span (createHighway(center, halfLength, ds))
 *     kept for isolated tests, and
 *   - the city's oval ring (createHighway(HighwaySpec, ds)) with four diagonal
 *     on/off ramps and destroyed deck sections left as rubble gaps.
 *
 * The structure is built as a Building so every piece is a registered
 * Damageable for free (laser raycasts, ram damage, debris-on-death) and the
 * existing CollapseSystem tears it down: the highway Building uses floors = 1,
 * putting deck/ramps/rails above the collapse roof line, so destroying >40%
 * of the pillars (PieceType::Pillar feeds the ratio) drops the whole elevated
 * structure onto whatever is underneath.
 *
 * It also provides the elevation queries the player's ground-height movement
 * needs: groundHeight() resolves walkable surfaces (deck tops, rail tops and
 * ramp slopes — ramps behave as solid wedges so their sides wall the player
 * off, while the deck itself is overhead and never blocks) and ceilingAbove()
 * finds the deck underside for jumpjet bonks. Only Standing pieces count, so
 * fallen rubble stops providing ground and a collapse carries anyone standing
 * on the deck down with it.
 */

#pragma once

#include "common.hpp"
#include "world/BuildingFactory.hpp"
#include "world/CityLayout.hpp"

class DamageSystem;

class Highway {
public:
    /** All highway pieces (registered Damageables; collapse-integrated). */
    Building building;

    /**
     * One analytic ramp segment: a straight chord from p0 to p1 (x/z) whose
     * walkable top rises linearly from h0 to h1 and is halfWidth wide on each
     * side. `piece` is the matching HighwayRamp slab (null only if missing).
     */
    struct RampSurface {
        Vector3 p0{};
        Vector3 p1{};
        float h0 = 0.0f;
        float h1 = 0.0f;
        float halfWidth = 0.0f;
        const BuildingPiece* piece = nullptr;
    };

    Highway() = default;
    Highway(Highway&&) = default;
    Highway& operator=(Highway&&) = default;
    Highway(const Highway&) = delete;
    Highway& operator=(const Highway&) = delete;

    /**
     * Walkable-surface query for a body whose feet are at `bodyY`.
     * @returns the highest Standing surface top at (x, z) that is at or below
     *          bodyY + stepUp (0.0f when only bare ground qualifies). When
     *          `blockedOut` is non-null it is set to true when a solid surface
     *          walls the position off instead (top above the step limit with
     *          its underside at/below it — ramps are solid from the ground up,
     *          rails sit on the deck; the deck itself is overhead and never
     *          blocks a ground-level body).
     */
    [[nodiscard]] float groundHeight(const Vector3& pos, float bodyY, float stepUp,
                                     bool* blockedOut = nullptr) const;

    /** Lowest Standing deck underside above fromY at (x,z) (1e30f when clear). */
    [[nodiscard]] float ceilingAbove(const Vector3& pos, float fromY) const;

    /** Analytic ramp segments (used by TacticalMap to rasterize the elevated layer). */
    [[nodiscard]] const std::vector<RampSurface>& ramps() const { return ramps_; }

    /** Deck top height for this highway (world units). */
    [[nodiscard]] float deckTop() const { return deckTop_; }

    /**
     * Draw the highway using 8 frustum/fog-culled angular sector caches when
     * intact (falling back cleanly to Building::draw during active collapse).
     */
    void draw(const LightingSystem* lighting, const geom::Frustum* frustum,
              const Vector3* cameraPos) const;

    /** Pre-bake all 8 angular highway sector VAOs during match loading. */
    void prewarmDrawCaches() const;

private:
    struct SectorCache {
        Vector3 boundsMin{};
        Vector3 boundsMax{};
        Vector3 boundsCenter{};
        float boundsRadius = 0.0f;
        std::unique_ptr<StaticCubeMeshCache> cache;
        std::unique_ptr<bool> dirtyFlag;
        double lastBakeTime = -10.0;
        int aliveCount = 0;
        bool built = false;
    };
    static constexpr int kSectorCount = 8;

    struct SurfaceEntry {
        const BuildingPiece* piece = nullptr;
        float cx = 0.0f;
        float cz = 0.0f;
        float hx = 0.0f;
        float hz = 0.0f;
        float cosYaw = 1.0f;
        float sinYaw = 0.0f;
        float top = 0.0f;
        float bottom = 0.0f;
        bool isDeck = false;
    };

    [[nodiscard]] bool nearHighwayFootprint(const Vector3& pos) const;
    [[nodiscard]] int sectorIndexFor(const Vector3& pt) const;
    void buildSurfaceGrid();
    void initSectorCaches() const;
    void bakeSector(int sectorIdx) const;

    std::vector<RampSurface> ramps_;
    std::vector<const BuildingPiece*> surfacePieces_;  // pre-filtered HighwayDeck + HighwayRail
    std::vector<const BuildingPiece*> deckPieces_;     // pre-filtered HighwayDeck only
    std::vector<SurfaceEntry> surfaceEntries_;
    static constexpr float kSurfaceCellSize = 32.0f;
    float surfGridMinX_ = 0.0f;
    float surfGridMinZ_ = 0.0f;
    int surfGridCols_ = 0;
    int surfGridRows_ = 0;
    std::vector<std::vector<uint16_t>> surfaceGrid_;
    std::vector<std::vector<uint16_t>> rampGrid_;
    float deckTop_ = 9.6f;
    // Fast oval-ring / AABB early-out parameters.
    bool isOval_ = false;
    bool hasCrossBranch_ = false;
    float crossBranchHalfW_ = 9.0f;
    std::vector<HighwaySpurSpec> spurs_;
    Vector3 ringCenter_{};
    float ringRadiusX_ = 0.0f;
    float ringRadiusZ_ = 0.0f;
    float ringBandPad_ = 32.0f;
    mutable BakedSurfaceBuffers sectorBakeScratch_;
    mutable std::vector<SectorCache> sectorCaches_;
    mutable bool sectorCachesBuilt_ = false;

    friend Highway createHighway(const Vector3& center, float halfLength,
                                 DamageSystem& damageSystem);
    friend Highway createHighway(const HighwaySpec& spec, DamageSystem& damageSystem,
                                 const std::vector<CityRoad>* roads,
                                 const CircularRoadSpec* circularRoad);
};

/**
 * Legacy straight raised highway: deck along z = -halfLength + rampRun ..
 * +halfLength - rampRun at deck-top height, tilted end ramps down to the
 * ground, edge rails and support pillars every kPillarSpacing. `center` is
 * the deck centerline (x matters; z is the span midpoint).
 */
Highway createHighway(const Vector3& center, float halfLength, DamageSystem& damageSystem);

/**
 * City oval highway: 96-chord elliptical ring with four damaged deck gaps
 * (rubble piles on the ground), adjacent pillar stubs, and four diagonal
 * on/off ramps whose surfaces blend into the deck. When `roads` / `circularRoad`
 * are provided, support piers straddle or step clear of every road underneath.
 */
Highway createHighway(const HighwaySpec& spec, DamageSystem& damageSystem,
                      const std::vector<CityRoad>* roads = nullptr,
                      const CircularRoadSpec* circularRoad = nullptr);
