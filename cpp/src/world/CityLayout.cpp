#include "world/CityLayout.hpp"

#include "core/MatchConfig.hpp"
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

bool randBoolFromSeed(uint32_t seed, float prob) {
    return randFromSeed(seed, 0.0f, 1.0f) < prob;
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
    const float kHalf = layout.arenaSize * 0.5f;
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
    const float kHalf = layout.arenaSize * 0.5f;
    constexpr float kCellSize = 25.0f;
    const int gridSize = static_cast<int>(layout.arenaSize / kCellSize);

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

// --- Street prop placement ------------------------------------------------------
// Deterministic per-district clutter: broken footpaths and faded lane markings
// along the roads, rock scatter, dead trees, impact craters and wrecked cars
// on the curbs. All positions are district-local; the caller offsets them.

namespace {

bool roadContains(const std::vector<CityRoad>& roads, float x, float z,
                  float margin, const CityRoad* except) {
    for (const CityRoad& road : roads) {
        if (&road == except) continue;
        if (std::fabs(x - road.center.x) < road.half.x + margin &&
            std::fabs(z - road.center.z) < road.half.z + margin) {
            return true;
        }
    }
    return false;
}

bool propClearOfBuildings(const std::vector<BuildingSpec>& buildings, float x,
                          float z, float margin) {
    for (const BuildingSpec& spec : buildings) {
        if (std::fabs(x - spec.position.x) < 9.0f + margin &&
            std::fabs(z - spec.position.z) < 9.0f + margin) {
            return false;
        }
    }
    return true;
}

}  // namespace

std::vector<HillSpec> buildHills(const std::vector<CityRoad>& roads,
                                 const std::vector<BuildingSpec>& buildings,
                                 float arenaSize, unsigned int seed, int targetCount) {
    std::vector<HillSpec> hills;
    // Hills belong to the middle of the map: the central open pocket(s).
    const float centerBound = arenaSize * 0.12f;

    const auto hillClear = [&](float x, float z, float radius) {
        // Buildings: full footprint clearance.
        for (const BuildingSpec& spec : buildings) {
            if (std::fabs(x - spec.position.x) < radius + 11.0f &&
                std::fabs(z - spec.position.z) < radius + 11.0f) {
                return false;
            }
        }
        // Roads: keep the bell off the asphalt.
        for (const CityRoad& road : roads) {
            if (std::fabs(x - road.center.x) < road.half.x + radius + 4.0f &&
                std::fabs(z - road.center.z) < road.half.z + radius + 4.0f) {
                return false;
            }
        }
        // Room between hills so slopes never merge into plateaus.
        for (const HillSpec& hill : hills) {
            if (Vector3Distance(hill.position, Vector3{x, 0.0f, z}) <
                hill.radius + radius + 8.0f) {
                return false;
            }
        }
        return true;
    };

    // Candidates ring the map center outward so hills land "in the middle".
    for (int attempt = 0; attempt < 240 && static_cast<int>(hills.size()) < targetCount;
         ++attempt) {
        const uint32_t s = hash32(seed ^ (0xE1u + static_cast<uint32_t>(attempt) * 3571u));
        const float angle = randFromSeed(s, 0.0f, 2.0f * PI);
        const float radius = 17.0f + randFromSeed(s ^ 0x11u, 0.0f, 4.0f);
        // Bias early attempts toward the very center.
        const float ring = centerBound * (0.3f + 0.7f * std::sqrt(
            static_cast<float>(attempt % 60) / 60.0f)) + randFromSeed(s ^ 0x22u, 0.0f, 14.0f);
        const float x = std::clamp(std::sin(angle) * ring, -centerBound, centerBound);
        const float z = std::clamp(std::cos(angle) * ring, -centerBound, centerBound);
        if (!hillClear(x, z, radius)) continue;

        HillSpec hill;
        hill.position = Vector3{x, 0.0f, z};
        hill.radius = radius;
        // Keep the per-2u-cell rise under the 0.5 step gate: H <= R * 0.155.
        hill.height = std::min(3.0f, radius * 0.155f) *
                      randFromSeed(s ^ 0x33u, 0.85f, 1.0f);
        hills.push_back(hill);
    }
    return hills;
}

std::vector<PropSpec> buildDistrictProps(const std::vector<CityRoad>& roads,
                                         const std::vector<BuildingSpec>& buildings,
                                         const Vector3& offset, unsigned int seed,
                                         float arenaSize,
                                         const std::vector<HillSpec>& hills) {
    std::vector<PropSpec> props;
    const float bound = arenaSize * 0.5f - 12.0f;
    const auto add = [&](PropSpec::Kind kind, float x, float z, float yaw, float pitch,
                         float scale, unsigned int s) {
        PropSpec prop;
        prop.kind = kind;
        prop.position = Vector3Add(Vector3{x, 0.0f, z}, offset);
        prop.yaw = yaw;
        prop.pitch = pitch;
        prop.scale = scale;
        prop.seed = s;
        props.push_back(prop);
    };

    // --- Footpaths: broken dirt strips paralleling the road edges -----------
    for (const CityRoad& road : roads) {
        const bool alongX = road.half.x >= road.half.z;
        const float length = (alongX ? road.half.x : road.half.z) * 2.0f;
        const float halfWidth = alongX ? road.half.z : road.half.x;
        if (length < 24.0f) continue;
        for (const int side : {-1, 1}) {
            if (!randBoolFromSeed(seed ^ (0x71u + static_cast<unsigned int>(side)), 0.7f)) {
                continue;
            }
            for (float along = -length * 0.5f + 3.0f; along < length * 0.5f - 3.0f;
                 along += 5.6f) {
                const uint32_t s = hash32(
                    seed ^ (0x81u + static_cast<uint32_t>(std::lround(along) * 13) +
                            static_cast<unsigned int>(side) * 101u));
                if (randBoolFromSeed(s ^ 0x1u, 0.22f)) continue;  // worn gaps
                const float px = alongX ? road.center.x + along
                                        : road.center.x + static_cast<float>(side) *
                                                              (halfWidth + 1.7f);
                const float pz = alongX ? road.center.z + static_cast<float>(side) *
                                                              (halfWidth + 1.7f)
                                        : road.center.z + along;
                if (roadContains(roads, px, pz, 2.0f, &road)) continue;
                if (!propClearOfBuildings(buildings, px, pz, 0.0f)) continue;
                add(PropSpec::Kind::Footpath, px, pz, alongX ? 0.0f : PI * 0.5f, 0.0f,
                    randFromSeed(s, 0.7f, 1.3f), s);
            }
        }
    }

    // --- Lane markings: faded dashed centerlines -----------------------------
    for (const CityRoad& road : roads) {
        const bool alongX = road.half.x >= road.half.z;
        const float length = (alongX ? road.half.x : road.half.z) * 2.0f;
        if (length < 30.0f) continue;
        for (float along = -length * 0.5f + 4.0f; along < length * 0.5f - 4.0f;
             along += 4.5f) {
            const uint32_t s = hash32(
                seed ^ (0x91u + static_cast<uint32_t>(std::lround(along) * 17)));
            if (randBoolFromSeed(s ^ 0x2u, 0.2f)) continue;  // missing paint
            const float px = alongX ? road.center.x + along : road.center.x;
            const float pz = alongX ? road.center.z : road.center.z + along;
            if (roadContains(roads, px, pz, 1.5f, &road)) continue;  // intersection
            add(PropSpec::Kind::RoadMarking, px, pz, alongX ? 0.0f : PI * 0.5f, 0.0f,
                randFromSeed(s, 0.85f, 1.2f), s);
        }
    }

    // --- Rocks: scattered singles and small clusters on the open ground ------
    // Props never spawn on (or float against) terrain hills.
    const auto onHill = [&](float x, float z) {
        for (const HillSpec& hill : hills) {
            if (Vector3Distance(hill.position, Vector3Add(Vector3{x, 0.0f, z}, offset)) <
                hill.radius + 1.5f) {
                return true;
            }
        }
        return false;
    };
    int rocks = 0;
    for (int attempt = 0; attempt < 220 && rocks < 55; ++attempt) {
        const uint32_t s = hash32(seed ^ (0xA1u + static_cast<uint32_t>(attempt) * 7919u));
        const float x = randFromSeed(s, -bound, bound);
        const float z = randFromSeed(s ^ 0x11u, -bound, bound);
        if (roadContains(roads, x, z, 2.4f, nullptr)) continue;
        if (!propClearOfBuildings(buildings, x, z, 2.0f)) continue;
        if (onHill(x, z)) continue;
        const int cluster = 1 + static_cast<int>(randFromSeed(s ^ 0x22u, 0.0f, 2.9f));
        for (int c = 0; c < cluster && rocks < 55; ++c) {
            const uint32_t cs = hash32(s ^ (0x33u + static_cast<uint32_t>(c) * 131u));
            const float cx = x + randFromSeed(cs, -2.2f, 2.2f);
            const float cz = z + randFromSeed(cs ^ 0x44u, -2.2f, 2.2f);
            if (roadContains(roads, cx, cz, 2.0f, nullptr)) continue;
            add(PropSpec::Kind::Rock, cx, cz, randFromSeed(cs, 0.0f, PI), 0.0f,
                randFromSeed(cs ^ 0x55u, 0.6f, 1.5f), cs);
            ++rocks;
        }
    }

    // --- Dead trees ----------------------------------------------------------
    int trees = 0;
    for (int attempt = 0; attempt < 160 && trees < 22; ++attempt) {
        const uint32_t s = hash32(seed ^ (0xB1u + static_cast<uint32_t>(attempt) * 6007u));
        const float x = randFromSeed(s, -bound, bound);
        const float z = randFromSeed(s ^ 0x11u, -bound, bound);
        if (roadContains(roads, x, z, 3.2f, nullptr)) continue;
        if (!propClearOfBuildings(buildings, x, z, 2.5f)) continue;
        if (onHill(x, z)) continue;
        bool tooClose = false;
        for (const PropSpec& prop : props) {
            if (prop.kind != PropSpec::Kind::DeadTree) continue;
            if (Vector3Distance(prop.position,
                                Vector3Add(Vector3{x, 0.0f, z}, offset)) < 9.0f) {
                tooClose = true;
                break;
            }
        }
        if (tooClose) continue;
        add(PropSpec::Kind::DeadTree, x, z, randFromSeed(s, 0.0f, PI * 2.0f),
            randFromSeed(s ^ 0x55u, -0.1f, 0.1f), randFromSeed(s ^ 0x66u, 0.8f, 1.3f), s);
        ++trees;
    }

    // --- Craters -------------------------------------------------------------
    int craters = 0;
    for (int attempt = 0; attempt < 80 && craters < 10; ++attempt) {
        const uint32_t s = hash32(seed ^ (0xC1u + static_cast<uint32_t>(attempt) * 4201u));
        const float x = randFromSeed(s, -bound, bound);
        const float z = randFromSeed(s ^ 0x11u, -bound, bound);
        if (roadContains(roads, x, z, 5.5f, nullptr)) continue;
        if (!propClearOfBuildings(buildings, x, z, 4.0f)) continue;
        if (onHill(x, z)) continue;
        bool tooClose = false;
        for (const PropSpec& prop : props) {
            if (prop.kind != PropSpec::Kind::Crater) continue;
            if (Vector3Distance(prop.position,
                                Vector3Add(Vector3{x, 0.0f, z}, offset)) < 28.0f) {
                tooClose = true;
                break;
            }
        }
        if (tooClose) continue;
        add(PropSpec::Kind::Crater, x, z, randFromSeed(s, 0.0f, PI), 0.0f,
            randFromSeed(s ^ 0x77u, 0.8f, 1.4f), s);
        ++craters;
    }

    // --- Wrecked cars along the curbs (some overturned) ----------------------
    int cars = 0;
    for (const CityRoad& road : roads) {
        if (cars >= 14) break;
        const bool alongX = road.half.x >= road.half.z;
        const float length = (alongX ? road.half.x : road.half.z) * 2.0f;
        const float halfWidth = alongX ? road.half.z : road.half.x;
        if (length < 40.0f) continue;
        const int slots = 2 + static_cast<int>(
                                  hash32(seed ^ static_cast<unsigned int>(
                                                    std::lround(road.center.x))) %
                                  3u);
        for (int slot = 0; slot < slots && cars < 14; ++slot) {
            const uint32_t s = hash32(seed ^ (0xD1u + static_cast<uint32_t>(slot) * 977u +
                                               static_cast<uint32_t>(
                                                   std::lround(road.center.z)) * 131u));
            const float along = randFromSeed(s, -length * 0.45f, length * 0.45f);
            const int side = randBoolFromSeed(s ^ 0x11u, 0.5f) ? -1 : 1;
            const float px = alongX ? road.center.x + along
                                    : road.center.x + static_cast<float>(side) *
                                                          (halfWidth - 1.15f);
            const float pz = alongX ? road.center.z + static_cast<float>(side) *
                                                          (halfWidth - 1.15f)
                                    : road.center.z + along;
            if (roadContains(roads, px, pz, 1.6f, &road)) continue;
            if (!propClearOfBuildings(buildings, px, pz, 1.0f)) continue;
            if (onHill(px, pz)) continue;
            const bool overturned = randBoolFromSeed(s ^ 0x22u, 0.25f);
            const float yaw = (alongX ? 0.0f : PI * 0.5f) +
                              randFromSeed(s ^ 0x33u, -0.22f, 0.22f);
            add(PropSpec::Kind::CarWreck, px, pz, yaw,
                overturned ? PI * 0.5f *
                                     (randBoolFromSeed(s ^ 0x44u, 0.5f) ? 1.0f : -1.0f) +
                                 randFromSeed(s ^ 0x55u, -0.12f, 0.12f)
                           : randFromSeed(s ^ 0x55u, -0.05f, 0.05f),
                randFromSeed(s ^ 0x66u, 0.85f, 1.1f), s);
            ++cars;
        }
    }

    return props;
}

std::vector<int> makeHighwayDestroyedSegments(int segmentCount) {
    std::vector<int> destroyed;
    if (segmentCount <= 0) return destroyed;
    // Scale the gap width with the ring so ~20% of the segments stay destroyed
    // at every resolution (5 of 96, 10 of 192, ...).
    const int kGapSegments =
        std::max(1, static_cast<int>(std::lround(segmentCount * 5.0f / 96.0f)));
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

      // --- Terrain hills (before props, which avoid them) ---------------------
      layout.hills = buildHills(layout.roads, layout.buildings, layout.arenaSize,
                                0x71D2u, 3);

      // --- Street props (one district group) -----------------------------------
      layout.props.push_back(
          buildDistrictProps(layout.roads, layout.buildings, Vector3{0.0f, 0.0f, 0.0f},
                             0xC1F0u, layout.arenaSize, layout.hills));

    // --- Highway -------------------------------------------------------------
    layout.highway = makeOvalHighwaySpec();

    // --- Spawns --------------------------------------------------------------
    // Duel spawns sit on the central avenue x inner-ring-road intersections,
    // 70 m apart so the opening sightline is inside the AI's 75 m perception
    // radius (kSensorRange) — the heavy robot detects and engages at spawn.
    layout.duelPlayerSpawn = Vector3{0.0f, 0.0f, -35.0f};
    layout.duelOpponentSpawn = Vector3{0.0f, 0.0f, 35.0f};
    // The second new-game opponent backs up the heavy robot along the same
    // avenue sightline (shared with the team-match north row).
    layout.duelOpponentSpawn2 = Vector3{0.0f, 0.0f, 55.0f};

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

    layout.survivalPlayerSpawn = Vector3{0.0f, 0.0f, 0.0f};

    return layout;
}

CityLayout makeSurvivalCityLayout() {
    CityLayout layout;
    layout.arenaSize = CityLayout::kSurvivalArenaSize;
    const CityLayout district = makeCityLayout();
    layout.buildings.reserve(district.buildings.size() * 4);
    layout.roads.reserve(district.roads.size() * 4);
    layout.grass.reserve(district.grass.size() * 4);

    int districtIndex = 0;
    for (const float offsetZ : {-300.0f, 300.0f}) {
        for (const float offsetX : {-300.0f, 300.0f}) {
            const Vector3 offset{offsetX, 0.0f, offsetZ};
            for (BuildingSpec building : district.buildings) {
                building.position = Vector3Add(building.position, offset);
                building.seed += districtIndex * 100003;
                layout.buildings.push_back(building);
            }
            for (CityRoad road : district.roads) {
                road.center = Vector3Add(road.center, offset);
                layout.roads.push_back(road);
            }
            for (CityGrassPatch patch : district.grass) {
                patch.center = Vector3Add(patch.center, offset);
                layout.grass.push_back(patch);
            }
            // Props are generated per district (offset + district seed) so the
            // four quadrants do not read as identical copies.
            layout.props.push_back(
                buildDistrictProps(district.roads, district.buildings, offset,
                                   static_cast<unsigned int>(0xC1F0u +
                                                             districtIndex * 7919u),
                                   layout.arenaSize, layout.hills));
            ++districtIndex;
        }
    }

    // Terrain hills across the central junction of the four districts (after
    // all roads/buildings exist, before props — which avoid the slopes).
    layout.hills = buildHills(layout.roads, layout.buildings, layout.arenaSize,
                              0x71D2u, 6);

    layout.highway = makeOvalHighwaySpec();
    layout.highway.radiusX *= 2.0f;
    layout.highway.radiusZ *= 2.0f;
    layout.highway.segmentCount *= 2;
    layout.highway.destroyedSegments =
        makeHighwayDestroyedSegments(layout.highway.segmentCount);
    // Lateral offsets stay deck-relative (the deck width is unchanged), so the
    // ramp tops still meet the deck edge exactly. The arc length doubles so
    // the gentler slope keeps the per-cell rise under the 3 m nav grid's step
    // limit (9.6 rise / 120 run = 0.24 per cell < kNavMaxStep 0.45); segments
    // double to keep the same piece density along the longer run.
    for (HighwayRampSpec& ramp : layout.highway.ramps) {
        ramp.arcLength *= 2.0f;
        ramp.segments *= 2;
    }

    // A wide ring keeps the player away from the central meeting point and
    // distributes hostile groups around all four copied city districts.
    layout.survivalPlayerSpawn = Vector3{0.0f, 0.0f, 0.0f};
    layout.survivalAiSpawns.reserve(kMaxSurvivalAiRobots);
    for (int i = 0; i < kMaxSurvivalAiRobots; ++i) {
        const float angle = (2.0f * PI * static_cast<float>(i)) /
                            static_cast<float>(kMaxSurvivalAiRobots);
        const float radius = 470.0f + static_cast<float>((i * 37) % 71);
        layout.survivalAiSpawns.push_back(
            Vector3{std::sin(angle) * radius, 0.0f, std::cos(angle) * radius});
    }
    return layout;
}
