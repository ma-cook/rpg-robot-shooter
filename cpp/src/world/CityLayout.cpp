#include "world/CityLayout.hpp"

#include "math/Geom.hpp"

#include <algorithm>
#include <cmath>

namespace {
uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352d;
    x ^= x >> 15;
    x *= 0x846ca68b;
    x ^= x >> 16;
    return x;
}

float randFromSeed(uint32_t seed, float min, float max) {
    return min + (static_cast<float>(hash32(seed) & 0xFFFFFFu) / 0xFFFFFF) * (max - min);
}

BuildingShape shapeForCode(int code, int& variantOut) {
    variantOut = 0;
    switch (code & 7) {
        case 0:
        case 1: return BuildingShape::Square;
        case 2:
        case 3: return BuildingShape::Octagon;
        case 4:
        case 5: return BuildingShape::HalfSquareHalfOctagon;
        default:
            variantOut = code & 3;
            return BuildingShape::Quadrilateral;
    }
}

BuildingDecay decayForStandard(int index) {
    if (index % 24 == 0) return BuildingDecay::TotalRuin;
    if (index % 8 == 3) return BuildingDecay::TopHalfLost;
    if (index % 8 == 6) return BuildingDecay::TopFloorLost;
    return BuildingDecay::Weathered;
}

void addBlock(CityLayout& layout, float blockX, float blockZ, int blockIndex,
              int& buildingIndex) {
    static constexpr float kColOffsets[6] = {-60.0f, -36.0f, -12.0f, 12.0f, 36.0f, 60.0f};
    static constexpr float kRowOffsets[2] = {-12.0f, 12.0f};
    static constexpr float kYaws[4] = {0.0f, PI * 0.5f, PI, -PI * 0.5f};

    for (int row = 0; row < 2; ++row) {
        for (int col = 6; col-- > 0;) {
            BuildingSpec spec;
            spec.position = Vector3{blockX + kColOffsets[col], 0.0f,
                                    blockZ + kRowOffsets[row]};
            const int index = buildingIndex;
            const int code = (col + row * 2 + blockIndex * 3) & 7;
            int variant = 0;
            spec.shape = shapeForCode(code, variant);
            spec.variant = variant >= 0 ? (variant + blockIndex) % 4 : 0;
            spec.yaw = kYaws[(index + blockIndex) % 4];
            spec.seed = 1000 + index * 37;
            spec.decay = decayForStandard(index);
            spec.floorsOverride = 0;
            layout.buildings.push_back(spec);
            ++buildingIndex;
        }
    }
}

void buildRoads(CityLayout& layout) {
    constexpr float kHalf = CityLayout::kArenaSize * 0.5f;
    const auto addX = [&](float z, float halfWidth, float xMin, float xMax) {
        CityRoad road;
        road.center = Vector3{(xMin + xMax) * 0.5f, 0.02f, z};
        road.half = Vector3{(xMax - xMin) * 0.5f, 0.01f, halfWidth};
        road.yaw = 0.0f;
        layout.roads.push_back(road);
    };
    const auto addZ = [&](float x, float halfWidth, float zMin, float zMax) {
        CityRoad road;
        road.center = Vector3{x, 0.02f, (zMin + zMax) * 0.5f};
        road.half = Vector3{halfWidth, 0.01f, (zMax - zMin) * 0.5f};
        road.yaw = 0.0f;
        layout.roads.push_back(road);
    };

    // Central cross avenues (the duel spawns look down the north-south one).
    addX(0.0f, 8.0f, -kHalf, kHalf);
    addZ(0.0f, 8.0f, -kHalf, kHalf);

    // Team spawn avenues: clear east-west streets at z = +/-110.
    addX(-110.0f, 6.0f, -kHalf, kHalf);
    addX(110.0f, 6.0f, -kHalf, kHalf);

    // Inner district ring: roads around the four 6x2 blocks.
    addX(-70.0f, 6.0f, -166.0f, 166.0f);
    addX(70.0f, 6.0f, -166.0f, 166.0f);
    addZ(-160.0f, 6.0f, -110.0f, 110.0f);
    addZ(160.0f, 6.0f, -110.0f, 110.0f);

    // Outer standard blocks: inner street, cross streets and outer lane.
    addX(-202.0f, 6.0f, -280.0f, 280.0f);
    addX(202.0f, 6.0f, -280.0f, 280.0f);
    addZ(-100.0f, 6.0f, -298.0f, -190.0f);
    addZ(-100.0f, 6.0f, 190.0f, 298.0f);
    addZ(100.0f, 6.0f, -298.0f, -190.0f);
    addZ(100.0f, 6.0f, 190.0f, 298.0f);
    addZ(-252.0f, 4.0f, -296.0f, 296.0f);
    addZ(252.0f, 4.0f, -296.0f, 296.0f);

    // Perimeter ring inside the boundary walls.
    addX(-292.0f, 5.0f, -298.0f, 298.0f);
    addX(292.0f, 5.0f, -298.0f, 298.0f);
    addZ(-292.0f, 5.0f, -298.0f, 298.0f);
    addZ(292.0f, 5.0f, -298.0f, 298.0f);
}

void buildGrass(CityLayout& layout) {
    constexpr float kHalf = CityLayout::kArenaSize * 0.5f;
    constexpr float kCellSize = 25.0f;
    const int gridSize = static_cast<int>(CityLayout::kArenaSize / kCellSize);

    struct FootBox {
        Vector3 center;
        Vector3 half;
        float yaw;
    };
    std::vector<FootBox> footprints;
    footprints.reserve(layout.buildings.size());
    for (const BuildingSpec& spec : layout.buildings) {
        const std::vector<Vector2> poly = buildingFootprintLocal(spec.shape, spec.variant);
        float halfX = 0.0f;
        float halfZ = 0.0f;
        for (const Vector2& p : poly) {
            halfX = std::max(halfX, std::fabs(p.x));
            halfZ = std::max(halfZ, std::fabs(p.y));
        }
        footprints.push_back(
            FootBox{spec.position, Vector3{halfX, 0.0f, halfZ}, spec.yaw});
    }

    for (int gz = 0; gz < gridSize; ++gz) {
        for (int gx = 0; gx < gridSize; ++gx) {
            const Vector3 base{-kHalf + (static_cast<float>(gx) + 0.5f) * kCellSize,
                               0.0f,
                               -kHalf + (static_cast<float>(gz) + 0.5f) * kCellSize};
            bool blocked = false;
            for (const CityRoad& road : layout.roads) {
                if (geom::pointNearObbXz(base, 2.0f, road.center, road.half, road.yaw)) {
                    blocked = true;
                    break;
                }
            }
            if (blocked) continue;
            for (const FootBox& box : footprints) {
                if (geom::pointNearObbXz(base, 2.5f, box.center, box.half, box.yaw)) {
                    blocked = true;
                    break;
                }
            }
            if (blocked) continue;

            const uint32_t seed =
                hash32(static_cast<uint32_t>((base.x + kHalf) * 31.0f +
                                             (base.z + kHalf) * 977.0f + 17.0f));
            if (randFromSeed(seed, 0.0f, 1.0f) > 0.52f) continue;

            CityGrassPatch patch;
            patch.center = {
                std::clamp(base.x + randFromSeed(seed ^ 0x11u, -3.0f, 3.0f), -kHalf + 5.0f,
                           kHalf - 5.0f),
                0.01f,
                std::clamp(base.z + randFromSeed(seed ^ 0x22u, -3.0f, 3.0f), -kHalf + 5.0f,
                           kHalf - 5.0f)};
            const float size = randFromSeed(seed ^ 0x33u, 7.0f, 15.0f);
            patch.half = Vector3{size * 0.5f, 0.01f, size * 0.5f};
            layout.grass.push_back(patch);
        }
    }
}
}  // namespace

std::vector<int> makeHighwayDestroyedSegments(int segmentCount) {
    std::vector<int> destroyed;
    if (segmentCount <= 0) return destroyed;
    constexpr int kGapSegments = 5;
    for (int cluster = 0; cluster < 4; ++cluster) {
        const int center = cluster * segmentCount / 4;
        for (int offset = -(kGapSegments / 2); offset <= kGapSegments / 2; ++offset) {
            int index = (center + offset) % segmentCount;
            if (index < 0) index += segmentCount;
            destroyed.push_back(index);
        }
    }
    std::sort(destroyed.begin(), destroyed.end());
    destroyed.erase(std::unique(destroyed.begin(), destroyed.end()), destroyed.end());
    return destroyed;
}

HighwaySpec makeOvalHighwaySpec() {
    HighwaySpec spec;
    spec.center = Vector3{0.0f, 0.0f, 0.0f};
    spec.radiusX = 252.0f;
    spec.radiusZ = 160.0f;
    spec.deckWidth = 12.0f;
    spec.deckTop = 9.6f;
    spec.deckThickness = 1.0f;
    spec.railHeight = 0.8f;
    spec.railThickness = 0.7f;
    spec.pillarSize = 1.5f;
    spec.segmentCount = 96;
    spec.destroyedSegments = makeHighwayDestroyedSegments(spec.segmentCount);

    // Ramps sit on the diagonal arcs, away from the cardinal rubble gaps:
    // outer on-ramp NE, outer off-ramp SW, inner on-ramp NW, inner off-ramp SE.
    spec.ramps = {
        HighwayRampSpec{PI * 0.25f, 1},
        HighwayRampSpec{PI * 1.25f, 1},
        HighwayRampSpec{PI * 0.75f, -1},
        HighwayRampSpec{PI * 1.75f, -1},
    };
    return spec;
}

CityLayout makeCityLayout() {
    CityLayout layout;

    // --- Buildings: 4 inner blocks + 4 outer blocks (12 each = 96) ----------
    int buildingIndex = 0;
    layout.buildings.reserve(100);
    const float blockCenters[4][2] = {{-82.0f, -34.0f},
                                      {82.0f, -34.0f},
                                      {-82.0f, 34.0f},
                                      {82.0f, 34.0f}};
    for (int b = 0; b < 4; ++b) {
        addBlock(layout, blockCenters[b][0], blockCenters[b][1], b, buildingIndex);
    }
    const float outerCenters[4][2] = {{-175.0f, -230.0f},
                                      {175.0f, -230.0f},
                                      {-175.0f, 230.0f},
                                      {175.0f, 230.0f}};
    for (int b = 0; b < 4; ++b) {
        addBlock(layout, outerCenters[b][0], outerCenters[b][1], 4 + b, buildingIndex);
    }

    // --- Four single low-rise lots near the outer lanes ---------------------
    static constexpr float kSinglePositions[4][2] = {
        {270.0f, 172.0f}, {-270.0f, 172.0f}, {270.0f, -172.0f}, {-270.0f, -172.0f}};
    for (int i = 0; i < 4; ++i) {
        BuildingSpec spec;
        spec.position = Vector3{kSinglePositions[i][0], 0.0f, kSinglePositions[i][1]};
        spec.yaw = (i % 2 == 0) ? 0.0f : PI * 0.5f;
        spec.shape = (i % 2 == 0) ? BuildingShape::Octagon
                                  : BuildingShape::HalfSquareHalfOctagon;
        spec.variant = 0;
        spec.seed = 1000 + buildingIndex * 37;
        spec.decay = BuildingDecay::Weathered;
        spec.floorsOverride = (i % 2 == 0) ? 2 : 3;
        layout.buildings.push_back(spec);
        ++buildingIndex;
    }

    // --- Roads + grass -------------------------------------------------------
    buildRoads(layout);
    buildGrass(layout);

    // --- Highway -------------------------------------------------------------
    layout.highway = makeOvalHighwaySpec();

    // --- Spawns --------------------------------------------------------------
    // Duel spawns sit on the central avenue x inner-ring-road intersections:
    // a clear 140 m sightline down the avenue keeps the duel smoke's
    // close-and-engage timing comfortable.
    layout.duelPlayerSpawn = Vector3{0.0f, 0.0f, -70.0f};
    layout.duelOpponentSpawn = Vector3{0.0f, 0.0f, 70.0f};
    // The second new-game opponent backs up the heavy robot along the same
    // avenue sightline (shared with the team-match north row).
    layout.duelOpponentSpawn2 = Vector3{0.0f, 0.0f, 110.0f};

    static constexpr float kOffsets[7] = {0.0f, -20.0f, 20.0f, -40.0f,
                                          40.0f, -60.0f, 60.0f};
    for (float offset : kOffsets) {
        layout.teamSouthSpawns.push_back(Vector3{offset, 0.0f, -110.0f});
        layout.teamNorthSpawns.push_back(Vector3{offset, 0.0f, 110.0f});
    }

    layout.ffaSpawns = {
        Vector3{0.0f, 0.0f, -120.0f},   Vector3{85.0f, 0.0f, -85.0f},
        Vector3{120.0f, 0.0f, 0.0f},    Vector3{85.0f, 0.0f, 85.0f},
        Vector3{0.0f, 0.0f, 120.0f},    Vector3{-85.0f, 0.0f, 85.0f},
        Vector3{-120.0f, 0.0f, 0.0f},   Vector3{-85.0f, 0.0f, -85.0f},
    };

    return layout;
}
