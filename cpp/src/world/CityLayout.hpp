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

/** Traversable blasted impact crater dipping below y = 0 with a raised earthen rim. */
struct CraterSpec {
    Vector3 position{};
    float radius = 24.0f;
    float depth = 8.0f;       // Large craters = 22.2u (Titan Class height)
    float rimHeight = 1.6f;   // Smooth raised blast lip around the perimeter
};

/** Circular 4-lane central roundabout encircling the central landmark building. */
struct CircularRoadSpec {
    bool enabled = false;
    Vector3 center{0.0f, 0.0f, 0.0f};
    float radius = 89.5f;         // centerline radius around (0, 0)
    float halfWidth = 10.0f;      // 20u 4-lane roundabout width (r in [79.5, 99.5])
};

/**
 * 6-story Central Landmark Tower above the underground basement:
 *   - Exact same 13.0u floor height as the East Weapons Factory buildings
 *   - 3 distinct ground-floor rooms & 2 distinct second-floor rooms
 *   - Wide unobstructed internal switchback ramps connecting all 6 levels
 *   - Intersected along Z = 0 by the East-West raised highway cross-branch
 */
/**
 * Expanded 6-story Futuristic Central Landmark Complex in the middle of the map
 * (above the underground basement), intersected by the East-West raised highway:
 *   - Exact same 13.0u floor height as the East Weapons Factory buildings
 *   - 3 bottom-floor rooms, EACH the size of the original 60u x 48u footprint
 *     (South Hall [-72..-24], Center Highway Hall [-24..+24], North Tower Lobby [+24..+72])
 *   - 2 second-floor rooms, EACH 60u x 48u:
 *       * Center Highway Room ([-24..+24]): East-West raised highway passes straight through it
 *       * North Ramp Room ([+24..+72]): houses the wide internal ramps between floors
 *   - Upper Tower (Floors 2..5 + sky crown) rises directly above the North Ramp Room
 */
struct CentralTowerSpec {
    bool enabled = false;
    Vector3 center{0.0f, 0.0f, 0.0f};
    float halfX = 30.0f;          // 60u wide (x in [-30, +30]) — each room width
    float halfZ = 72.0f;          // 144u deep (3 rooms x 48u along Z: [-72, +72])
    float roomDepth = 48.0f;      // 48u deep per room (exact 60u x 48u original footprint)
    float towerCenterZ = 48.0f;   // North Ramp Room & upper tower centered at z = +48
    int floors = 6;               // 6 stories x 13.0u = 78.0u tall (+ spire)
    float floorHeight = 13.0f;    // matches WeaponsFactorySystem::kFloorHeight
    float highwayDeckTop = 9.6f;  // height where E-W raised highway passes through
    float highwayHalfWidth = 9.0f;
};

/**
 * Deep cavernous underground basement level beneath the center of the map:
 *   - Deeper sub-level (-24.0u floor -> 23.2u clear height)
 *   - Enlarged, extended ramp (17u wide, 66u run) with a fortified animated
 *     twin-leaf blast gate at the bottom that opens & closes for robots
 *   - Excavated armored side room branching off the north wall (+Z)
 */
struct BasementSpec {
    bool enabled = false;
    Vector3 center{0.0f, 0.0f, 27.0f};
    float halfX = 100.0f;         // 200u wide
    float halfZ = 127.0f;         // 254u deep (z in [-100, +154]; South wall flush with blast doors at -100)
    float floorY = -24.0f;        // deep underground hall (~23.2u clear headroom)
    float ceilingY = -0.8f;       // concrete roof slab underside (0.8u thick slab)
    // Enlarged, extended ramp on the SOUTH (-Z) side of the larger Central Ring Road:
    // descends going North (+Z) from street level (rampTopZ = -166, y = 0) down
    // to basement floor (rampBottomZ = -100, y = floorY), centered on rampX = 0.
    float rampTopZ = -166.0f;     // street-level entry mouth (south avenue)
    float rampBottomZ = -100.0f;  // 66u run -> ~20 deg smooth slope down to -24.0u (flush with South wall)
    float rampX = 0.0f;           // centered along south central avenue
    float rampHalfWidth = 8.5f;   // 17u wide ramp carriageway
    // Fortified animated blast gate at the bottom of the ramp (z = rampBottomZ).
    bool hasGate = true;
    float gateClearHeight = 16.5f;
    // Excavated fortified side room off the north wall (z in [zMax, sideRoomMaxZ])
    // housing the player's Small Robot Factory (starting spawn & respawn bay).
    bool hasSideRoom = true;
    bool hasSmallRobotFactory = true;
    Vector3 factorySpawnPos{0.0f, -24.0f, 190.0f};
    float sideRoomMinX = -40.0f;
    float sideRoomMaxX = 40.0f;
    float sideRoomMinZ = 154.0f;
    float sideRoomMaxZ = 218.0f;
    float sideDoorHalfW = 12.0f;  // 24u wide reinforced archway into the side room
    // Second fortified side room off the +X wall close to the North side room
    // (same 80u x 64u dimensions) housing the Ally Small Robot Factory!
    bool hasAllySideRoom = true;
    Vector3 allyFactoryPos{136.0f, -24.0f, 114.0f};  // faces -X (yaw = -PI/2) out archway
    float allyRoomMinX = 100.0f;                     // = halfX
    float allyRoomMaxX = 164.0f;                     // 64u deep (same as North side room)
    float allyRoomMinZ = 74.0f;                      // 80u wide (same as North side room)
    float allyRoomMaxZ = 154.0f;                     // adjacent to North side room!
    float allyDoorCenterZ = 114.0f;
    float allyDoorHalfW = 12.0f;                     // 24u wide reinforced archway
    // Third fortified side room off the -X (West) wall housing heavy industrial
    // storage racks along both side walls with 10-slot / 10-ton storage containers!
    bool hasStorageSideRoom = true;
    float storageRoomMinX = -164.0f;                 // 64u deep west of -halfX
    float storageRoomMaxX = -100.0f;                 // = -halfX
    float storageRoomMinZ = 42.0f;                   // 88u wide
    float storageRoomMaxZ = 130.0f;
    float storageDoorCenterZ = 86.0f;
    float storageDoorHalfW = 12.0f;                  // 24u wide reinforced archway
    // Fourth fortified side room off the +X (East) wall South of the Ally Small Factory:
    // Command & Monitoring Room with sloped recessed monitor walls, bottom control
    // panels, and an interactable [E] Journal Console.
    bool hasCommandSideRoom = true;
    float commandRoomMinX = 100.0f;                  // = halfX
    float commandRoomMaxX = 164.0f;                  // 64u deep
    float commandRoomMinZ = -14.0f;                  // 80u wide (8u buffer below Ally room z=74)
    float commandRoomMaxZ = 66.0f;
    float commandDoorCenterZ = 26.0f;
    float commandDoorHalfW = 12.0f;                  // 24u wide reinforced archway
    Vector3 commandConsolePos{150.0f, -24.0f, 26.0f};
    // Fifth fortified side room off the +X (East) wall South of the Command Room:
    // spacious chamber housing an empty Allied Medium Robot Construction Building.
    bool hasMediumFactorySideRoom = true;
    float mediumRoomMinX = 100.0f;                   // = halfX
    float mediumRoomMaxX = 180.0f;                   // 80u deep (oversized for Medium class)
    float mediumRoomMinZ = -98.0f;                   // 76u wide (8u buffer below Command room)
    float mediumRoomMaxZ = -22.0f;
    float mediumDoorCenterZ = -60.0f;
    float mediumDoorHalfW = 14.0f;                   // 28u wide x 18.5u tall archway for Medium mechs
    Vector3 mediumFactoryPos{146.0f, -24.0f, -60.0f};
    float pillarSize = 2.6f;
    std::vector<Vector3> pillars;          // main hall pillar centers at (x, 0, z)
    std::vector<Vector3> sideRoomPillars;  // North side room pillar centers at (x, 0, z)
    std::vector<Vector3> allyRoomPillars;  // Ally side room pillar centers at (x, 0, z)
    std::vector<Vector3> lights;           // underground ceiling/ramp/side-room lights
};

/** One on/off ramp attached to the oval highway. */
struct HighwayRampSpec {
    /** Angle on the oval where the ramp merges flush into the deck (radians). */
    float angle = 0.0f;
    /** +1 = outer side of the oval, -1 = inner side. */
    int side = 1;
    float width = 8.4f;
    /** Lateral offset from the oval centerline at the ground road touchdown. */
    float startLateral = 23.0f;
    /**
     * Lateral offset at the top of the incline (curveSplitT), staying clear of
     * the 24u deck's 12.0u edge (16.4 - 4.2 = 12.2 > 12.0) while climbing so
     * ramp cells never underlap the deck.
     */
    float approachLateral = 16.4f;
    /**
     * Lateral offset at t = 1.0 after curving smoothly inward at full deck
     * elevation so the ramp's outer edge (7.8 + 4.2 = 12.0) meets the 4-lane
     * highway deck flush with zero gap or abrupt stop.
     */
    float mergeLateral = 7.8f;
    /** Fraction of arc spent rising from ground to deckTop before curving in. */
    float curveSplitT = 0.78f;
    /** Arc length along the oval centerline from ground to curved deck merge. */
    float arcLength = 68.0f;
    int segments = 16;
};

/** One outward diagonal raised highway extension branching from the oval ring
 *  to the outer edge of the map, with curved corner merge fillets at the ring
 *  and collapsed broken highway sections where it meets the map boundary. */
struct HighwaySpurSpec {
    /** Junction angle on the oval ring (NW=0.25*PI, NE=0.75*PI, SE=1.25*PI, SW=1.75*PI). */
    float ringAngle = 0.0f;
    /** Outward unit direction in XZ. */
    float dirX = 0.70710678f;
    float dirZ = 0.70710678f;
    /** Start point on the oval centerline. */
    Vector3 start{};
    /** End point at the map outer edge (collapsed terminal end). */
    Vector3 end{};
    /** Full deck width (world units). */
    float width = 20.0f;
    /** Curved trumpet flare radius where the spur merges into the oval ring. */
    float flareRadius = 26.0f;
    /** Length of the collapsed broken highway terminal section at the map edge. */
    float collapsedEndLength = 34.0f;
    /** True when this north-heading spur bridges the North Frontier canyon via a
     *  half-destroyed suspension/truss bridge with missing spans and enters a
     *  blocked mountain tunnel portal at `end`. */
    bool crossesNorthCanyon = false;
    float canyonSouthRimZ = 632.0f;
    float canyonNorthRimZ = 768.0f;
    float canyonFloorY = -42.0f;
};

/** Oval 4-lane raised highway specification. */
struct HighwaySpec {
    Vector3 center{};
    float radiusX = 252.0f;
    float radiusZ = 160.0f;
    float deckWidth = 24.0f;      // 2x width: full 4-lane highway + center median
    float deckTop = 9.6f;
    float deckThickness = 1.0f;
    float railHeight = 1.05f;
    float railThickness = 0.8f;
    float pillarSize = 1.8f;
    int segmentCount = 96;
    /** Indices of destroyed deck segments (rubble gaps). */
    std::vector<int> destroyedSegments;
    std::vector<HighwayRampSpec> ramps;
    /** Outward diagonal extensions from NW, NE, SE, SW on the oval highway to the map edges. */
    std::vector<HighwaySpurSpec> spurs;
    /** East-West elevated cross-branch meeting in the middle & intersecting the central tower. */
    bool hasCentralCrossBranch = true;
    float crossBranchWidth = 18.0f;
    /** Skip outer guardrails across the central building interior (|x| < centralClearHalfX). */
    float centralClearHalfX = 30.0f;
};

/** Sampled point along a curved highway on/off ramp (shared by layout, 3D mesh, and map). */
struct HighwayRampPoint {
    float x = 0.0f;
    float z = 0.0f;
    float h = 0.0f;
    float theta = 0.0f;
    float lateral = 0.0f;
};

/**
 * South East-to-West elevated double-track steel-truss railway viaduct,
 * routed higher than the raised highway and clear of taller buildings.
 */
struct RaisedRailwaySpec {
    bool enabled = false;
    float z = -265.0f;          // south E-W corridor (-148 on 600u map)
    float xMin = -598.0f;
    float xMax = 598.0f;
    float deckTop = 22.8f;      // > 2.3x raised highway deckTop (9.6u)
    float deckBottom = 20.4f;   // clears highway overhead gantries (~16.8u)
    float width = 14.0f;        // twin-track viaduct width
    float pierSpacing = 48.0f;
    std::vector<float> pierXs;  // validated pier X coordinates clear of roads/highway
};

/**
 * Northern map extension past the North Military Base:
 *   - Paved military road extending north from the base's north fortified gates
 *   - Deep East-to-West canyon (-42u deep, 136u wide across full map width)
 *   - Futuristic industrial twin-pylon truss bridge carrying the road across
 *   - Towering northern mountain range sealing off the north boundary
 *   - Fortified concrete/steel tunnel portal blocked off by blast doors & rockfall
 */
struct NorthFrontierSpec {
    bool enabled = false;
    float southRimZ = 632.0f;      // canyon south cliff edge past base north road
    float northRimZ = 768.0f;      // canyon north cliff edge (136u gorge span)
    float canyonFloorY = -42.0f;   // deep rocky canyon floor elevation
    float bridgeHalfWidth = 14.0f; // 28u-wide futuristic bridge deck centered at x=0
    float mountainStartZ = 824.0f; // front foothills of the northern mountain range
    float northLimitZ = 960.0f;    // extended northern map boundary (+360u)
    float tunnelPortalZ = 828.0f;  // blocked mountain tunnel portal at x=0
    float tunnelHalfWidth = 12.0f;
    float tunnelHeight = 18.0f;
    /** Elevated blocked-off mountain tunnels terminating the north-heading raised
     *  highway canyon bridges (NW & NE diagonal spurs). */
    struct MountainTunnelSpec {
        Vector3 portalPos{};
        float yaw = 0.0f;          // bore axis direction (+Z = 0, NW = +PI/4, NE = -PI/4)
        float halfWidth = 11.5f;
        float height = 16.5f;
    };
    std::vector<MountainTunnelSpec> highwayTunnels;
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
    /** Mirror internal Z layout around center.z (Front Gate faces +Z toward city). */
    bool mirrorZ = false;
    /** Half-destroyed non-functional state (New Game South Base: no active buildings or turrets). */
    bool ruined = false;
    /** Include a subterranean small basement level with a Small Robot Factory & inactive SR1. */
    bool hasBasement = false;
    /** Owning team ID for operational turrets & factory replacements (0 = Player/South, 1 = Enemy/North). */
    int teamId = 1;
};

/**
 * Run-down East Weapons Factory Compound specification (New Game / Survival).
 * Features half-collapsed perimeter walls and 3 distinct multi-story ramped
 * weapons production buildings (Handgun Plant, Rifle Arsenal, Rocket Foundry)
 * with tall floors clearing Small and Medium robots.
 */
struct WeaponsFactorySpec {
    bool enabled = false;
    Vector3 center{-312.0f, 0.0f, 0.0f};  // Expanded East compound (-X = East)
    float halfX = 110.0f;                 // 220u wide (x in [-422, -202])
    float halfZ = 146.0f;                 // 292u deep (z in [-146, +146])
    float wallHeight = 11.0f;
    float wallThickness = 3.5f;
};

/** Complete deterministic city description. */
struct CityLayout {
    static constexpr float kDefaultArenaSize = 600.0f;
    static constexpr float kSurvivalArenaSize = 1200.0f;
    static constexpr float kSurvivalNorthExtension = 360.0f;
    static constexpr float kSurvivalSouthExtension = 280.0f;
    static constexpr float kSurvivalEastExtension = 600.0f;
    static constexpr float kSurvivalWestExtension = 600.0f;

    float arenaSize = kDefaultArenaSize;
    /** Asymmetric north (+Z) extension beyond +arenaSize/2 (360u in Survival/Skirmish). */
    float northExtension = 0.0f;
    /** Asymmetric south (-Z) extension beyond -arenaSize/2 (280u for South Robot Base). */
    float southExtension = 0.0f;
    /** Asymmetric east (-X) extension beyond -arenaSize/2 (600u cratered wasteland past Weapons Factory). */
    float eastExtension = 0.0f;
    /** Asymmetric west (+X) extension beyond +arenaSize/2 (600u cratered wasteland with extended railway). */
    float westExtension = 0.0f;

    std::vector<BuildingSpec> buildings;
    std::vector<SkyBridgeSpec> skyBridges;
    std::vector<CityRoad> roads;
    /** Smooth circular central plaza ring road around the central building. */
    CircularRoadSpec circularRoad;
    /** 6-story factory-scale ramped central tower intersected by the E-W highway branch. */
    CentralTowerSpec centralTower;
    std::vector<CityGrassPatch> grass;
    HighwaySpec highway;
    /** South East-to-West raised double-track railway viaduct. */
    RaisedRailwaySpec railway;
    /** North canyon, futuristic bridge, mountain range, and blocked tunnel. */
    NorthFrontierSpec northFrontier;
    /**
     * Street props per district (footpaths, road markings, craters, rocks,
     * dead trees, wrecked cars). One group per district — each group bakes
     * into its own destructible props Building (see makePropsBuilding).
     */
    std::vector<std::vector<PropSpec>> props;
    /** Traversable terrain hills in building-free pockets (see HillSpec). */
    std::vector<HillSpec> hills;
    /** Traversable blasted impact craters in the East Wasteland extension (small/medium/large). */
    std::vector<CraterSpec> craters;
    /** Central underground basement arena with 1 ramp access and pillars. */
    BasementSpec basement;
    /** Walk-through robot repair bays (North, South, and Basement side). */
    std::vector<RepairBaySpec> repairBays;
    /** Fortified North AI Robot Military Base (New Game / Skirmish). */
    MilitaryBaseSpec militaryBase;
    /** Exact copy of the Robot Base in the South (ruined in New Game, functional in Skirmish). */
    MilitaryBaseSpec southMilitaryBase;
    /** Run-down East Weapons Factory Compound (New Game / Skirmish). */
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
    /** Dedicated New Game Titan Class spawn in the center of the East Cratered Wasteland. */
    Vector3 survivalTitanSpawn{-900.0f, 0.0f, 0.0f};
    /** Dedicated New Game Large Robot spawns flanking East & West of the North Robot Base. */
    Vector3 survivalLargeEastSpawn{-212.0f, 0.0f, 468.0f};
    Vector3 survivalLargeWestSpawn{212.0f, 0.0f, 468.0f};
    /** Dedicated New Game Large Robot patrol spawns in the North & South sectors of the West Cratered Wasteland. */
    Vector3 survivalLargeWestWastelandNorthSpawn{900.0f, 0.0f, 295.0f};
    Vector3 survivalLargeWestWastelandSouthSpawn{900.0f, 0.0f, -430.0f};
    /** Stationed MR1 (scout) & MR3 (heavy) Medium guards outside the South gates of the North Robot Base. */
    Vector3 survivalNorthBaseGateMR1Spawn{-24.0f, 0.0f, 344.0f};
    Vector3 survivalNorthBaseGateMR3Spawn{ 24.0f, 0.0f, 344.0f};
    /** Dedicated SR3 heavy-small patrols in the East (2) & West (1) Cratered Wastelands. */
    Vector3 survivalSR3EastNorthSpawn{-845.0f, 0.0f,  285.0f};
    Vector3 survivalSR3EastSouthSpawn{-845.0f, 0.0f, -410.0f};
    Vector3 survivalSR3WestSpawn{ 895.0f, 0.0f,  -45.0f};
};

/** Destroyed segment indices: four cardinal clusters totaling ~20% of the ring. */
std::vector<int> makeHighwayDestroyedSegments(int segmentCount);

/** Default oval highway: deck, rails, pillars and four diagonal ramps. */
HighwaySpec makeOvalHighwaySpec();

/** Central 4-block underground basement specification (12u tall, 1 ramp). */
BasementSpec makeCentralBasementSpec();

/** Evaluate a curved highway on/off ramp at normalized parameter t in [0, 1]. */
[[nodiscard]] HighwayRampPoint sampleHighwayRamp(const HighwaySpec& highway,
                                                 const HighwayRampSpec& ramp,
                                                 float t);

/**
 * True when a building's footprint (plus `margin`) intersects the overhead
 * highway deck ellipse or any of its on/off ramps.
 */
[[nodiscard]] bool buildingOverlapsHighway(const BuildingSpec& spec,
                                           const HighwaySpec& highway,
                                           float margin = 3.5f);

/**
 * True when a building taller than the raised railway intersects its viaduct
 * corridor (plus `margin`).
 */
[[nodiscard]] bool buildingIntersectsRaisedRailway(const BuildingSpec& spec,
                                                   const RaisedRailwaySpec& railway,
                                                   float margin = 3.0f);

/** Build the full deterministic city layout. */
CityLayout makeCityLayout();
/** New Game / Skirmish city: 1200x1200 + North Frontier + South Robot Base extension. */
CityLayout makeSurvivalCityLayout(bool southBaseRuined = true);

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
