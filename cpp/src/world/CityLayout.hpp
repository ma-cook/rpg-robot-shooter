/**
 * CityLayout — deterministic description of a configurable city battlefield.
 *
 * Shared by the arena (roads/grass), main (building creation + spawns) and
 * the raised highway builder. Keeping the layout data in one place means
 * gameplay, navigation and smoke tests agree on where every block, road,
 * spawn and highway ramp sits.
 */

#pragma once

#include "common.hpp"
#include "world/BuildingFactory.hpp"

/** Ground road strip (same fields as Arena::RoadSegment). */
struct CityRoad {
    Vector3 center{};
    Vector3 half{};  // half extents on x/z; y is the thin slab half-height
    float yaw = 0.0f;
};

/** Grass patch drawn flat on the ground. */
struct CityGrassPatch {
    Vector3 center{};
    Vector3 half{};
};

/** Traversable terrain hill: a smooth cos² bell on the open ground. */
struct HillSpec {
    Vector3 position{};
    float radius = 18.0f;
    float height = 2.6f;
};

/**
 * Cavernous underground basement level beneath the center of the map:
 * sized to ~4 city blocks (160u x 120u), 4x normal floor height (12.0u deep),
 * with spaced concrete support pillars and 1 smooth ramp access from street
 * level down to the basement floor.
 */
struct BasementSpec {
    bool enabled = false;
    Vector3 center{0.0f, 0.0f, 0.0f};
    float halfX = 80.0f;          // 160u wide
    float halfZ = 60.0f;          // 120u deep (~4 city blocks area = 19,200 u^2)
    float floorY = -12.0f;        // 4 * kFloorHeight (3.0u) below street level
    float ceilingY = -0.8f;       // concrete roof slab underside (0.8u thick slab)
    // Single ramp descending along -X from street level (rampTopX, y=0) down
    // to basement floor (rampBottomX, y=floorY), centered on rampZ.
    float rampTopX = 82.0f;       // street-level entry mouth (east avenue)
    float rampBottomX = 46.0f;    // meets basement floor at x = +46
    float rampZ = 0.0f;           // centered along east central avenue
    float rampHalfWidth = 5.0f;   // 10u wide ramp carriageway
    float pillarSize = 2.4f;
    std::vector<Vector3> pillars; // pillar centers at (x, 0, z)
    std::vector<Vector3> lights;  // underground ceiling/ramp light positions
};

/** One on/off ramp attached to the oval highway. */
struct HighwayRampSpec {
    /** Angle on the oval where the ramp merges with the deck (radians). */
    float angle = 0.0f;
    /** +1 = outer side of the oval, -1 = inner side. */
    int side = 1;
    float width = 7.5f;
    /** Lateral offset from the oval centerline at the ground base. */
    float startLateral = 12.75f;
    /**
     * Lateral offset at the deck merge. 9.75 puts the slab's inner edge
     * exactly on the deck edge (12.75 - 3 * smoothstep - 3.75 >= 6.0 for all
     * t), so the ramp rises BESIDE the deck — like the legacy straight
     * highway's T-junction ramps — and never underlaps it (an underlapping
     * ramp breaks the nav grid: its cells sit below the deck surface).
     */
    float mergeLateral = 9.75f;
    /** Arc length along the oval centerline from ground to deck. */
    float arcLength = 60.0f;
    int segments = 16;
};

/** Oval highway specification. */
struct HighwaySpec {
    Vector3 center{};
    float radiusX = 252.0f;
    float radiusZ = 160.0f;
    float deckWidth = 12.0f;
    float deckTop = 9.6f;
    float deckThickness = 1.0f;
    float railHeight = 0.8f;
    float railThickness = 0.7f;
    float pillarSize = 1.5f;
    int segmentCount = 96;
    /** Indices of destroyed deck segments (rubble gaps). */
    std::vector<int> destroyedSegments;
    std::vector<HighwayRampSpec> ramps;
};

/** Walk-through robot repair bay placement (surface or underground basement). */
struct RepairBaySpec {
    Vector3 position{};
    float yaw = 0.0f;
    bool initiallyDamaged = true;
    const char* name = "Repair Bay";
};

/**
 * Fortified North AI Robot Military Base specification (New Game / Survival).
 * A massive walled automated robot manufacturing complex with front & rear
 * Titan-width fortified blast gates, 8 guard towers with automated dual-rifle
 * turrets, 3 tiered robot factories (Small / Medium / Large), a Fusion Power
 * Station, and a 4-story ramped Command Headquarters.
 */
struct MilitaryBaseSpec {
    bool enabled = false;
    Vector3 center{0.0f, 0.0f, 468.0f};
    float halfX = 160.0f;           // 320u wide (x in [-160, +160])
    float halfZ = 110.0f;           // 220u deep (z in [+358, +578])
    float wallHeight = 14.0f;
    float wallThickness = 4.5f;
    float gateOpeningHalfW = 9.0f;  // 18u clear gate opening (> 2x Large Titan width)
    float gateClearHeight = 18.5f;  // clears 14.8u-tall Large Titans comfortably
};

/**
 * Run-down East Weapons Factory Compound specification (New Game / Survival).
 * Features half-collapsed perimeter walls and 3 distinct multi-story ramped
 * weapons production buildings (Handgun Plant, Rifle Arsenal, Rocket Foundry)
 * with tall floors clearing Small and Medium robots.
 */
struct WeaponsFactorySpec {
    bool enabled = false;
    Vector3 center{-350.0f, 0.0f, 0.0f};  // East side of 1200x1200 map (-X = East)
    float halfX = 90.0f;                  // 180u wide (x in [-440, -260])
    float halfZ = 120.0f;                 // 240u deep (z in [-120, +120])
    float wallHeight = 11.0f;
    float wallThickness = 3.5f;
};

/** Complete deterministic city description. */
struct CityLayout {
    static constexpr float kDefaultArenaSize = 600.0f;
    static constexpr float kSurvivalArenaSize = 1200.0f;

    float arenaSize = kDefaultArenaSize;

    std::vector<BuildingSpec> buildings;
    std::vector<CityRoad> roads;
    std::vector<CityGrassPatch> grass;
    HighwaySpec highway;
    /**
     * Street props per district (footpaths, road markings, craters, rocks,
     * dead trees, wrecked cars). One group per district — each group bakes
     * into its own destructible props Building (see makePropsBuilding).
     */
    std::vector<std::vector<PropSpec>> props;
    /** Traversable terrain hills in building-free pockets (see HillSpec). */
    std::vector<HillSpec> hills;
    /** Central underground basement arena with 1 ramp access and pillars. */
    BasementSpec basement;
    /** Walk-through robot repair bays (North, South, and Basement side). */
    std::vector<RepairBaySpec> repairBays;
    /** Fortified North AI Robot Military Base (New Game / Survival). */
    MilitaryBaseSpec militaryBase;
    /** Run-down East Weapons Factory Compound (New Game / Survival). */
    WeaponsFactorySpec weaponsFactory;

    Vector3 duelPlayerSpawn{};
    Vector3 duelOpponentSpawn{};
    /** Second new-game opponent (heavy bird robot + smaller standard robot). */
    Vector3 duelOpponentSpawn2{};
    /** Two colossal 4-laser Large Titan robots wandering the city. */
    Vector3 duelLargeSpawn1{};
    Vector3 duelLargeSpawn2{};
    /** South-team positions (index 0 = player). */
    std::vector<Vector3> teamSouthSpawns;
    /** North-team positions (index 0 = first enemy). */
    std::vector<Vector3> teamNorthSpawns;
    /** Legacy 8-point FFA ring positions (index 0 = player). */
    std::vector<Vector3> ffaSpawns;
    /** Survival player starting position and hostile spawn ring. */
    Vector3 survivalPlayerSpawn{};
    std::vector<Vector3> survivalAiSpawns;
};

/** Destroyed segment indices: four cardinal clusters totaling ~20% of the ring. */
std::vector<int> makeHighwayDestroyedSegments(int segmentCount);

/** Default oval highway: deck, rails, pillars and four diagonal ramps. */
HighwaySpec makeOvalHighwaySpec();

/** Central 4-block underground basement specification (12u tall, 1 ramp). */
BasementSpec makeCentralBasementSpec();

/**
 * True when a building's footprint (plus `margin`) intersects the overhead
 * highway deck ellipse or any of its on/off ramps.
 */
[[nodiscard]] bool buildingOverlapsHighway(const BuildingSpec& spec,
                                           const HighwaySpec& highway,
                                           float margin = 3.5f);

/** Build the full deterministic city layout. */
CityLayout makeCityLayout();
/** New Game survival city: 1200x1200 with approximately four times the buildings. */
CityLayout makeSurvivalCityLayout();

/** Deterministic street-prop placement for one district (positions local to
 *  `offset`; the caller re-seeds per district for variation). */
std::vector<PropSpec> buildDistrictProps(const std::vector<CityRoad>& roads,
                                         const std::vector<BuildingSpec>& buildings,
                                         const Vector3& offset, unsigned int seed,
                                         float arenaSize,
                                         const std::vector<HillSpec>& hills = {});

/** Deterministic terrain hills: smooth bells in building-free/road-free
 *  pockets near the map center. Heights keep the per-2u-cell rise under the
 *  robots' 0.5 step gate. */
std::vector<HillSpec> buildHills(const std::vector<CityRoad>& roads,
                                 const std::vector<BuildingSpec>& buildings,
                                 float arenaSize, unsigned int seed,
                                 int targetCount);
