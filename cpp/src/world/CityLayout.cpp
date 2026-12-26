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

float smoothstep01(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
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

float buildingFootprintRadius(const BuildingSpec& spec) {
    const float sx = spec.footprintScaleX > 0.1f ? spec.footprintScaleX : 1.0f;
    const float sz = spec.footprintScaleZ > 0.1f ? spec.footprintScaleZ : 1.0f;
    const float hx = 6.5f * sx;
    const float hz = 6.5f * sz;
    return std::sqrt(hx * hx + hz * hz);
}

bool buildingOverlapsRoads(const BuildingSpec& spec,
                           const std::vector<CityRoad>& roads,
                           float sidewalkMargin = 3.6f) {
    const float sx = spec.footprintScaleX > 0.1f ? spec.footprintScaleX : 1.0f;
    const float sz = spec.footprintScaleZ > 0.1f ? spec.footprintScaleZ : 1.0f;
    const float pad = std::max(6.5f * sx, 6.5f * sz) + sidewalkMargin;
    for (const CityRoad& road : roads) {
        if (geom::pointNearObbXz(spec.position, pad, road.center, road.half, road.yaw)) {
            return true;
        }
    }
    return false;
}

bool buildingOverlapsOthers(const BuildingSpec& candidate,
                            const std::vector<BuildingSpec>& existing,
                            float extraGap = 4.0f) {
    const float rA = buildingFootprintRadius(candidate);
    for (const BuildingSpec& other : existing) {
        const float rB = buildingFootprintRadius(other);
        const float dx = candidate.position.x - other.position.x;
        const float dz = candidate.position.z - other.position.z;
        const float minD = rA + rB + extraGap;
        if (dx * dx + dz * dz < minD * minD) return true;
    }
    return false;
}

/**
 * Single colossal 10-story landmark tower at the center of the map:
 * footprint is half a standard 6x2 city block (~54u x 36u), and each of its
 * 10 storeys is twice the height of a standard building floor (6.0u/floor).
 */
BuildingSpec makeCentralLandmarkSpec() {
    BuildingSpec spec;
    spec.position = Vector3{0.0f, 0.0f, 0.0f};
    spec.yaw = 0.0f;
    spec.shape = BuildingShape::Square;
    spec.variant = 0;
    spec.seed = 7777;
    spec.decay = BuildingDecay::None;
    spec.floorsOverride = 10;
    spec.footprintScaleX = 4.5f;  // 54u wide (half of 6-column block)
    spec.footprintScaleZ = 3.0f;  // 36u deep (2-row block depth)
    spec.floorHeight = kFloorHeight * 2.0f;
    spec.isLandmark = true;
    return spec;
}

void addBlock(CityLayout& layout, float blockX, float blockZ, int blockIndex,
              int& buildingIndex, const HighwaySpec* highway = nullptr) {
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
            ++buildingIndex;

            if (highway != nullptr && buildingOverlapsHighway(spec, *highway)) {
                continue;
            }
            if (buildingOverlapsRoads(spec, layout.roads, 2.5f)) continue;
            if (buildingOverlapsOthers(spec, layout.buildings, 2.5f)) continue;
            layout.buildings.push_back(spec);
        }
    }
}

void buildRoads(CityLayout& layout, bool withCentralPlaza) {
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

    if (withCentralPlaza) {
        // Central cross avenues split cleanly around the 54x36 central 10-story
        // landmark and merge into a grand plaza ring boulevard framing all 4
        // sides of the tower. On the east approach (x in [38, 96]), the avenue
        // splits in 2 around the basement ramp island so traffic passes cleanly
        // along the North (z=+12.8) and South (z=-12.8) sides of the ramp.
        addX(0.0f, 8.0f, -kHalf, -38.0f);
        addX(12.8f, 4.4f, 38.0f, 98.0f);   // North split bypass alongside ramp
        addX(-12.8f, 4.4f, 38.0f, 98.0f);  // South split bypass alongside ramp
        addZ(94.0f, 5.5f, -17.2f, 17.2f);  // East merge connector past ramp mouth
        addX(0.0f, 5.0f, 84.0f, 94.0f);    // Paved ramp entry apron
        addX(0.0f, 8.0f, 94.0f, kHalf);    // East avenue continuing past split
        addZ(0.0f, 8.0f, -kHalf, -28.0f);
        addZ(0.0f, 8.0f, 28.0f, kHalf);

        // Plaza ring framing the central landmark (x in [-27, 27], z in [-18, 18]).
        addX(-31.0f, 6.5f, -45.0f, 45.0f);
        addX(31.0f, 6.5f, -45.0f, 45.0f);
        addZ(-38.0f, 6.5f, -37.5f, 37.5f);
        addZ(38.0f, 6.5f, -37.5f, 37.5f);
    } else {
        // Standard cross avenues (used for tiled outer survival districts).
        addX(0.0f, 8.0f, -kHalf, kHalf);
        addZ(0.0f, 8.0f, -kHalf, kHalf);
    }

    // Team spawn avenues: clear east-west streets at z = +/-110.
    addX(-110.0f, 6.0f, -kHalf, kHalf);
    addX(110.0f, 6.0f, -kHalf, kHalf);

    // Inner district ring: roads around the four 6x2 blocks.
    addX(-70.0f, 6.0f, -184.0f, 184.0f);
    addX(70.0f, 6.0f, -184.0f, 184.0f);
    addZ(-178.0f, 6.0f, -110.0f, 110.0f);
    addZ(178.0f, 6.0f, -110.0f, 110.0f);

    // Outer standard blocks: inner street, cross streets and outer lane.
    addX(-202.0f, 6.0f, -280.0f, 280.0f);
    addX(202.0f, 6.0f, -280.0f, 280.0f);
    addZ(-100.0f, 6.0f, -298.0f, -190.0f);
    addZ(-100.0f, 6.0f, 190.0f, 298.0f);
    addZ(100.0f, 6.0f, -298.0f, -190.0f);
    addZ(100.0f, 6.0f, 190.0f, 298.0f);
    addZ(-252.0f, 4.5f, -296.0f, 296.0f);
    addZ(252.0f, 4.5f, -296.0f, 296.0f);

    // Perimeter ring inside the boundary walls.
    addX(-292.0f, 5.0f, -298.0f, 298.0f);
    addX(292.0f, 5.0f, -298.0f, 298.0f);
    addZ(-292.0f, 5.0f, -298.0f, 298.0f);
    addZ(292.0f, 5.0f, -298.0f, 298.0f);
}

/**
 * Fill open sandy pockets between the main blocks with varied mid/low-rise
 * urban infill buildings while strictly respecting roads, sidewalks, the
 * overhead highway corridor, existing buildings, and spawn zones.
 */
void addInfillBuildings(CityLayout& layout, int& buildingIndex,
                        const HighwaySpec& highway, uint32_t seed,
                        int targetAdded) {
    const float bound = layout.arenaSize * 0.5f - 28.0f;
    static constexpr float kYaws[4] = {0.0f, PI * 0.5f, PI, -PI * 0.5f};

    // Regular grid sweep + deterministic jitter fills open lots cleanly
    // without clumping or leaving bare desert voids inside the city.
    int added = 0;
    const float step = 28.0f;
    for (float gz = -bound; gz <= bound && added < targetAdded; gz += step) {
        for (float gx = -bound; gx <= bound && added < targetAdded; gx += step) {
            const uint32_t s = hash32(
                seed ^ static_cast<uint32_t>(std::lround(gx + 2000.0f) * 73) ^
                static_cast<uint32_t>(std::lround(gz + 2000.0f) * 977));
            if (randFromSeed(s, 0.0f, 1.0f) > 0.58f) continue;

            BuildingSpec spec;
            spec.position = Vector3{gx + randFromSeed(s ^ 0x11u, -5.0f, 5.0f), 0.0f,
                                    gz + randFromSeed(s ^ 0x22u, -5.0f, 5.0f)};
            int variant = 0;
            spec.shape = shapeForCode(static_cast<int>(s >> 3), variant);
            spec.variant = variant;
            spec.yaw = kYaws[(s >> 7) & 3u];
            spec.seed = 50000 + buildingIndex * 41;
            spec.decay = decayForStandard(buildingIndex);
            // Varied low/mid-rise infill heights (2-6 floors) so the central
            // 10-story double-height landmark towers dramatically above all.
            spec.floorsOverride = 2 + static_cast<int>((s >> 11) % 5u);

            if (buildingOverlapsHighway(spec, highway, 4.0f)) continue;
            if (buildingOverlapsRoads(spec, layout.roads, 3.8f)) continue;
            if (buildingOverlapsOthers(spec, layout.buildings, 5.5f)) continue;

            layout.buildings.push_back(spec);
            ++buildingIndex;
            ++added;
        }
    }
}

}  // namespace

bool buildingOverlapsHighway(const BuildingSpec& spec, const HighwaySpec& highway,
                             float margin) {
    const float bRad = buildingFootprintRadius(spec);
    const float deckClear = highway.deckWidth * 0.5f + bRad + margin;
    const float deckClearSq = deckClear * deckClear;

    const int samples = std::max(96, highway.segmentCount * 2);
    const float step = 2.0f * PI / static_cast<float>(samples);
    const float cx = highway.center.x;
    const float cz = highway.center.z;
    const float rx = highway.radiusX;
    const float rz = highway.radiusZ;

    // 1. Check elliptical overhead deck corridor.
    for (int i = 0; i < samples; ++i) {
        const float theta = step * static_cast<float>(i);
        const float hx = cx + rx * std::cos(theta);
        const float hz = cz + rz * std::sin(theta);
        const float dx = spec.position.x - hx;
        const float dz = spec.position.z - hz;
        if (dx * dx + dz * dz < deckClearSq) return true;
    }

    // 2. Check all diagonal on/off ramp arcs.
    const auto outwardNormal = [&](float angle) {
        const float nx = rz * std::cos(angle);
        const float nz = rx * std::sin(angle);
        const float len = std::sqrt(nx * nx + nz * nz);
        if (len < 1.0e-5f) return Vector3{1.0f, 0.0f, 0.0f};
        return Vector3{nx / len, 0.0f, nz / len};
    };
    for (const HighwayRampSpec& ramp : highway.ramps) {
        const float rampClear = ramp.width * 0.5f + bRad + margin;
        const float rampClearSq = rampClear * rampClear;
        const float sideSign = ramp.side >= 0 ? 1.0f : -1.0f;
        const float sinM = std::sin(ramp.angle);
        const float cosM = std::cos(ramp.angle);
        float localRadius = std::sqrt((rx * sinM) * (rx * sinM) + (rz * cosM) * (rz * cosM));
        if (localRadius < 1.0e-3f) localRadius = 1.0f;
        const float deltaTheta = ramp.arcLength / localRadius;
        const float thetaBase = ramp.angle - deltaTheta;
        const int steps = std::max(8, ramp.segments);
        for (int k = 0; k <= steps; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(steps);
            const float s = smoothstep01(t);
            const float theta = thetaBase + deltaTheta * t;
            const Vector3 n = outwardNormal(theta);
            const float lateral =
                sideSign * (ramp.startLateral + (ramp.mergeLateral - ramp.startLateral) * s);
            const float px = cx + rx * std::cos(theta) + n.x * lateral;
            const float pz = cz + rz * std::sin(theta) + n.z * lateral;
            const float dx = spec.position.x - px;
            const float dz = spec.position.z - pz;
            if (dx * dx + dz * dz < rampClearSq) return true;
        }
    }
    return false;
}

// --- Street prop placement ------------------------------------------------------
// Deterministic per-district urban/wasteland cover: shipping containers,
// concrete jersey barriers, sandstone rocks, dead trees, scorched craters,
// and wrecked vehicles. Continuous concrete sidewalks and flush road markings
// are now baked directly into Arena so props focus on 3D cover & detail.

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
        const float sx = spec.footprintScaleX > 0.1f ? spec.footprintScaleX : 1.0f;
        const float sz = spec.footprintScaleZ > 0.1f ? spec.footprintScaleZ : 1.0f;
        const float hx = 7.5f * sx + margin;
        const float hz = 7.5f * sz + margin;
        if (std::fabs(x - spec.position.x) < hx &&
            std::fabs(z - spec.position.z) < hz) {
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
    const float outerBound = arenaSize * 0.34f;

    const auto hillClear = [&](float x, float z, float radius) {
        for (const BuildingSpec& spec : buildings) {
            const float sx = spec.footprintScaleX > 0.1f ? spec.footprintScaleX : 1.0f;
            const float sz = spec.footprintScaleZ > 0.1f ? spec.footprintScaleZ : 1.0f;
            if (std::fabs(x - spec.position.x) < radius + 8.5f * sx + 2.0f &&
                std::fabs(z - spec.position.z) < radius + 8.5f * sz + 2.0f) {
                return false;
            }
        }
        for (const CityRoad& road : roads) {
            if (std::fabs(x - road.center.x) < road.half.x + radius + 4.5f &&
                std::fabs(z - road.center.z) < road.half.z + radius + 4.5f) {
                return false;
            }
        }
        for (const HillSpec& hill : hills) {
            if (Vector3Distance(hill.position, Vector3{x, 0.0f, z}) <
                hill.radius + radius + 8.0f) {
                return false;
            }
        }
        return true;
    };

    for (int attempt = 0; attempt < 320 && static_cast<int>(hills.size()) < targetCount;
         ++attempt) {
        const uint32_t s = hash32(seed ^ (0xE1u + static_cast<uint32_t>(attempt) * 3571u));
        const float angle = randFromSeed(s, 0.0f, 2.0f * PI);
        const float radius = 15.0f + randFromSeed(s ^ 0x11u, 0.0f, 6.0f);
        const float ring = 55.0f + outerBound * std::sqrt(
            static_cast<float>((attempt % 80) + 1) / 80.0f);
        const float x = std::clamp(std::sin(angle) * ring, -outerBound, outerBound);
        const float z = std::clamp(std::cos(angle) * ring, -outerBound, outerBound);
        if (!hillClear(x, z, radius)) continue;

        HillSpec hill;
        hill.position = Vector3{x, 0.0f, z};
        hill.radius = radius;
        hill.height = std::min(3.0f, radius * 0.145f) *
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
    const float bound = std::min(285.0f, arenaSize * 0.5f - 14.0f);
    const auto add = [&](PropSpec::Kind kind, float x, float z, float yaw, float pitch,
                         float scale, unsigned int s) {
        const float wx = x + offset.x;
        const float wz = z + offset.z;
        // Keep the central basement ramp entrance and North/South repair bays clear.
        if (wx >= 42.0f && wx <= 90.0f && std::fabs(wz) <= 9.5f) return;
        if (std::fabs(wx - 26.0f) <= 16.0f &&
            (std::fabs(wz - 118.0f) <= 14.0f || std::fabs(wz + 118.0f) <= 14.0f)) {
            return;
        }
        PropSpec prop;
        prop.kind = kind;
        prop.position = Vector3{wx, 0.0f, wz};
        prop.yaw = yaw;
        prop.pitch = pitch;
        prop.scale = scale;
        prop.seed = s;
        props.push_back(prop);
    };

    const auto onHill = [&](float x, float z) {
        for (const HillSpec& hill : hills) {
            if (Vector3Distance(hill.position, Vector3Add(Vector3{x, 0.0f, z}, offset)) <
                hill.radius + 1.5f) {
                return true;
            }
        }
        return false;
    };

    // --- Shipping containers (industrial cover in open sandy lots) -----------
    int containers = 0;
    for (int attempt = 0; attempt < 240 && containers < 24; ++attempt) {
        const uint32_t s = hash32(seed ^ (0x51u + static_cast<uint32_t>(attempt) * 5237u));
        const float x = randFromSeed(s, -bound, bound);
        const float z = randFromSeed(s ^ 0x11u, -bound, bound);
        if (roadContains(roads, x, z, 5.8f, nullptr)) continue;
        if (!propClearOfBuildings(buildings, x, z, 4.5f)) continue;
        if (onHill(x, z)) continue;
        bool tooClose = false;
        for (const PropSpec& p : props) {
            if (p.kind == PropSpec::Kind::Container &&
                Vector3Distance(p.position, Vector3Add(Vector3{x, 0.0f, z}, offset)) < 11.0f) {
                tooClose = true;
                break;
            }
        }
        if (tooClose) continue;
        const float yaw = ((s >> 4) % 4u) * (PI * 0.5f) + randFromSeed(s ^ 0x22u, -0.18f, 0.18f);
        add(PropSpec::Kind::Container, x, z, yaw, 0.0f,
            randFromSeed(s ^ 0x33u, 0.9f, 1.15f), s);
        ++containers;
    }

    // --- Concrete jersey barriers along curbs & lot edges --------------------
    int barriers = 0;
    for (const CityRoad& road : roads) {
        if (barriers >= 36) break;
        const bool alongX = road.half.x >= road.half.z;
        const float length = (alongX ? road.half.x : road.half.z) * 2.0f;
        const float halfWidth = alongX ? road.half.z : road.half.x;
        if (length < 36.0f) continue;
        for (int slot = 0; slot < 3 && barriers < 36; ++slot) {
            const uint32_t s = hash32(seed ^ (0x61u + static_cast<uint32_t>(slot) * 811u +
                                              static_cast<uint32_t>(std::lround(road.center.x + road.center.z)) * 131u));
            if (randBoolFromSeed(s, 0.45f)) continue;
            const float along = randFromSeed(s ^ 0x11u, -length * 0.42f, length * 0.42f);
            const int side = randBoolFromSeed(s ^ 0x22u, 0.5f) ? -1 : 1;
            const float px = alongX ? road.center.x + along
                                    : road.center.x + static_cast<float>(side) * (halfWidth + 2.8f);
            const float pz = alongX ? road.center.z + static_cast<float>(side) * (halfWidth + 2.8f)
                                    : road.center.z + along;
            if (roadContains(roads, px, pz, 2.8f, &road)) continue;
            if (!propClearOfBuildings(buildings, px, pz, 1.8f)) continue;
            if (onHill(px, pz)) continue;
            add(PropSpec::Kind::Barrier, px, pz,
                (alongX ? 0.0f : PI * 0.5f) + randFromSeed(s ^ 0x33u, -0.15f, 0.15f),
                0.0f, randFromSeed(s ^ 0x44u, 0.9f, 1.15f), s);
            ++barriers;
        }
    }

    // --- Rocks: scattered singles and small clusters on the sandy ground -----
    int rocks = 0;
    for (int attempt = 0; attempt < 260 && rocks < 70; ++attempt) {
        const uint32_t s = hash32(seed ^ (0xA1u + static_cast<uint32_t>(attempt) * 7919u));
        const float x = randFromSeed(s, -bound, bound);
        const float z = randFromSeed(s ^ 0x11u, -bound, bound);
        if (roadContains(roads, x, z, 3.8f, nullptr)) continue;
        if (!propClearOfBuildings(buildings, x, z, 2.2f)) continue;
        if (onHill(x, z)) continue;
        const int cluster = 1 + static_cast<int>(randFromSeed(s ^ 0x22u, 0.0f, 2.9f));
        for (int c = 0; c < cluster && rocks < 70; ++c) {
            const uint32_t cs = hash32(s ^ (0x33u + static_cast<uint32_t>(c) * 131u));
            const float cx = x + randFromSeed(cs, -2.2f, 2.2f);
            const float cz = z + randFromSeed(cs ^ 0x44u, -2.2f, 2.2f);
            if (roadContains(roads, cx, cz, 3.4f, nullptr)) continue;
            add(PropSpec::Kind::Rock, cx, cz, randFromSeed(cs, 0.0f, PI), 0.0f,
                randFromSeed(cs ^ 0x55u, 0.65f, 1.6f), cs);
            ++rocks;
        }
    }

    // --- Dead trees ----------------------------------------------------------
    int trees = 0;
    for (int attempt = 0; attempt < 180 && trees < 24; ++attempt) {
        const uint32_t s = hash32(seed ^ (0xB1u + static_cast<uint32_t>(attempt) * 6007u));
        const float x = randFromSeed(s, -bound, bound);
        const float z = randFromSeed(s ^ 0x11u, -bound, bound);
        if (roadContains(roads, x, z, 4.4f, nullptr)) continue;
        if (!propClearOfBuildings(buildings, x, z, 2.8f)) continue;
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
    for (int attempt = 0; attempt < 90 && craters < 12; ++attempt) {
        const uint32_t s = hash32(seed ^ (0xC1u + static_cast<uint32_t>(attempt) * 4201u));
        const float x = randFromSeed(s, -bound, bound);
        const float z = randFromSeed(s ^ 0x11u, -bound, bound);
        if (roadContains(roads, x, z, 6.2f, nullptr)) continue;
        if (!propClearOfBuildings(buildings, x, z, 4.2f)) continue;
        if (onHill(x, z)) continue;
        bool tooClose = false;
        for (const PropSpec& prop : props) {
            if (prop.kind != PropSpec::Kind::Crater) continue;
            if (Vector3Distance(prop.position,
                                Vector3Add(Vector3{x, 0.0f, z}, offset)) < 26.0f) {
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
        if (cars >= 18) break;
        const bool alongX = road.half.x >= road.half.z;
        const float length = (alongX ? road.half.x : road.half.z) * 2.0f;
        const float halfWidth = alongX ? road.half.z : road.half.x;
        if (length < 40.0f) continue;
        const int slots = 2 + static_cast<int>(
                                  hash32(seed ^ static_cast<unsigned int>(
                                                    std::lround(road.center.x))) %
                                  3u);
        for (int slot = 0; slot < slots && cars < 18; ++slot) {
            const uint32_t s = hash32(seed ^ (0xD1u + static_cast<uint32_t>(slot) * 977u +
                                               static_cast<uint32_t>(
                                                   std::lround(road.center.z)) * 131u));
            const float along = randFromSeed(s, -length * 0.45f, length * 0.45f);
            const int side = randBoolFromSeed(s ^ 0x11u, 0.5f) ? -1 : 1;
            const float px = alongX ? road.center.x + along
                                    : road.center.x + static_cast<float>(side) *
                                                          (halfWidth - 1.35f);
            const float pz = alongX ? road.center.z + static_cast<float>(side) *
                                                          (halfWidth - 1.35f)
                                    : road.center.z + along;
            if (roadContains(roads, px, pz, 2.2f, &road)) continue;
            if (!propClearOfBuildings(buildings, px, pz, 1.2f)) continue;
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

void addMidMapFuturisticRuins(CityLayout& layout, int& buildingIndex,
                              const HighwaySpec& highway, unsigned int seed,
                              float minRadius, float maxRadius, int targetCount) {
    int placed = 0;
    for (int attempt = 0; attempt < targetCount * 35 && placed < targetCount; ++attempt) {
        const uint32_t s = hash32(seed ^ (static_cast<uint32_t>(attempt) * 4099u + 0x51F1u));
        const float angle = randFromSeed(s, 0.0f, 2.0f * PI);
        const float rFrac = std::sqrt(randFromSeed(s ^ 0x11u, 0.0f, 1.0f));
        const float radius = minRadius + rFrac * (maxRadius - minRadius);
        const float x = std::cos(angle) * radius;
        const float z = std::sin(angle) * radius;

        // Keep central landmark plaza, basement ramp mouth, North/South repair
        // bays, NE highway ramp approach, and main spawn sightlines strictly clear.
        if (std::fabs(x) < 48.0f && std::fabs(z) < 44.0f) continue;
        if (x >= 34.0f && x <= 100.0f && std::fabs(z) <= 20.0f) continue;
        if (std::fabs(x - 26.0f) <= 22.0f &&
            (std::fabs(z - 118.0f) <= 22.0f || std::fabs(z + 118.0f) <= 22.0f)) {
            continue;
        }
        if (std::fabs(x + 38.0f) <= 18.0f && z >= -50.0f && z <= 70.0f) continue;
        if (x >= 155.0f && x <= 250.0f && z >= 50.0f && z <= 140.0f) continue;

        bool onHill = false;
        for (const HillSpec& hill : layout.hills) {
            if (Vector3Distance(hill.position, Vector3{x, 0.0f, z}) < hill.radius + 14.0f) {
                onHill = true;
                break;
            }
        }
        if (onHill) continue;

        BuildingSpec spec;
        spec.position = Vector3{x, 0.0f, z};
        const uint32_t shapePick = (s >> 3) % 4u;
        if (shapePick == 0u) spec.shape = BuildingShape::Octagon;
        else if (shapePick == 1u) spec.shape = BuildingShape::HalfSquareHalfOctagon;
        else if (shapePick == 2u) spec.shape = BuildingShape::Quadrilateral;
        else spec.shape = BuildingShape::Square;
        spec.variant = static_cast<int>((s >> 7) % 3u);
        spec.yaw = ((s >> 10) % 4u) * (PI * 0.25f);
        spec.seed = 40000 + buildingIndex * 1103;
        spec.style = BuildingStyle::Futuristic;
        spec.decay = BuildingDecay::TopHalfLost;  // futuristic half-destroyed structure
        spec.floorsOverride = 5 + static_cast<int>((s >> 14) % 4u);  // 5-8 planned -> 2-4 standing
        spec.footprintScaleX = 1.0f + randFromSeed(s ^ 0x22u, 0.0f, 0.30f);
        spec.footprintScaleZ = 1.0f + randFromSeed(s ^ 0x33u, 0.0f, 0.30f);

        if (buildingOverlapsHighway(spec, highway, 5.0f)) continue;
        if (buildingOverlapsRoads(spec, layout.roads, 3.2f)) continue;
        if (buildingOverlapsOthers(spec, layout.buildings, 5.0f)) continue;

        layout.buildings.push_back(spec);
        ++buildingIndex;
        ++placed;
    }

    // Clear any previously generated street props overlapping the newly placed ruins.
    for (std::vector<PropSpec>& group : layout.props) {
        group.erase(
            std::remove_if(group.begin(), group.end(),
                           [&](const PropSpec& p) {
                               for (size_t i = layout.buildings.size() - static_cast<size_t>(placed);
                                    i < layout.buildings.size(); ++i) {
                                   const BuildingSpec& b = layout.buildings[i];
                                   const float sx = b.footprintScaleX > 0.1f ? b.footprintScaleX : 1.0f;
                                   const float sz = b.footprintScaleZ > 0.1f ? b.footprintScaleZ : 1.0f;
                                   if (std::fabs(p.position.x - b.position.x) < 9.5f * sx &&
                                       std::fabs(p.position.z - b.position.z) < 9.5f * sz) {
                                       return true;
                                   }
                               }
                               return false;
                           }),
            group.end());
    }
}

BasementSpec makeCentralBasementSpec() {
    BasementSpec b;
    b.enabled = true;
    b.center = Vector3{0.0f, 0.0f, 0.0f};
    b.halfX = 100.0f;                 // 200u x 200u square underground hall (40,000 u^2)
    b.halfZ = 100.0f;
    b.floorY = -kFloorHeight * 4.0f * 1.2f;  // -14.4u (+20% taller than 12u)
    b.ceilingY = -0.8f;
    b.rampTopX = 84.0f;               // smooth street entrance inside split East Avenue median
    b.rampBottomX = 46.0f;            // 38u ramp down to -14.4u floor
    b.rampZ = 0.0f;
    b.rampHalfWidth = 5.0f;
    b.pillarSize = 2.4f;

    // Evenly spaced 6x6 support pillars across the 200x200 square hall
    // (keeping clear lanes for the ramp landing and west-side repair bay).
    static constexpr float kPillarCoords[6] = {
        -76.0f, -46.0f, -16.0f, 16.0f, 46.0f, 76.0f};
    for (float px : kPillarCoords) {
        for (float pz : kPillarCoords) {
            // Keep the ramp trench and landing corridor wide open.
            if (px >= 36.0f && px <= 94.0f && std::fabs(pz - b.rampZ) < 18.0f) continue;
            // Keep the west-side basement repair bay (-76, -36) and portals clear.
            if (px <= -58.0f && pz >= -58.0f && pz <= -14.0f) continue;
            b.pillars.push_back(Vector3{px, 0.0f, pz});
        }
    }

    // Overhead industrial lights illuminating the 200x200 square basement chamber.
    static constexpr float kLightCoords[5] = {-76.0f, -38.0f, 0.0f, 38.0f, 76.0f};
    for (float lx : kLightCoords) {
        for (float lz : kLightCoords) {
            // Avoid floating inside the ramp cutout opening.
            if (lx >= b.rampBottomX - 2.0f && lx <= b.rampTopX + 2.0f &&
                std::fabs(lz - b.rampZ) <= b.rampHalfWidth + 3.0f) {
                continue;
            }
            b.lights.push_back(Vector3{lx, b.ceilingY - 0.35f, lz});
        }
    }
    // Ramp approach beacons & wall-mounted descent sconce lights along the trench.
    b.lights.push_back(Vector3{84.4f, 2.0f, b.rampZ - b.rampHalfWidth - 0.6f});
    b.lights.push_back(Vector3{84.4f, 2.0f, b.rampZ + b.rampHalfWidth + 0.6f});
    b.lights.push_back(Vector3{71.0f, -2.6f, b.rampZ - b.rampHalfWidth + 0.14f});
    b.lights.push_back(Vector3{71.0f, -2.6f, b.rampZ + b.rampHalfWidth - 0.14f});
    b.lights.push_back(Vector3{56.0f, -8.2f, b.rampZ - b.rampHalfWidth + 0.14f});
    b.lights.push_back(Vector3{56.0f, -8.2f, b.rampZ + b.rampHalfWidth - 0.14f});
    return b;
}

std::vector<RepairBaySpec> makeCityRepairBays(const BasementSpec& basement,
                                              bool initiallyDamaged) {
    return {
        RepairBaySpec{Vector3{26.0f, 0.0f, 118.0f}, PI * 0.5f, initiallyDamaged,
                      "North Repair Bay"},
        RepairBaySpec{Vector3{26.0f, 0.0f, -118.0f}, PI * 0.5f, initiallyDamaged,
                      "South Repair Bay"},
        RepairBaySpec{Vector3{-76.0f, basement.floorY, -36.0f}, 0.0f, initiallyDamaged,
                      "Basement Repair Bay"},
    };
}

void removeBuildingsNearRepairBays(std::vector<BuildingSpec>& buildings,
                                   const std::vector<RepairBaySpec>& bays) {
    buildings.erase(
        std::remove_if(buildings.begin(), buildings.end(),
                       [&](const BuildingSpec& b) {
                           if (b.isLandmark) return false;
                           for (const RepairBaySpec& bay : bays) {
                               if (bay.position.y < -1.0f) continue;  // underground
                               if (std::fabs(b.position.x - bay.position.x) < 20.0f &&
                                   std::fabs(b.position.z - bay.position.z) < 18.0f) {
                                   return true;
                               }
                           }
                           return false;
                       }),
        buildings.end());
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

    // Build highway & road network FIRST so every building respects both.
    layout.highway = makeOvalHighwaySpec();
    buildRoads(layout, /*withCentralPlaza=*/true);

    // --- Single colossal 10-story double-height landmark at map center -------
    int buildingIndex = 0;
    layout.buildings.reserve(160);
    layout.buildings.push_back(makeCentralLandmarkSpec());
    ++buildingIndex;

    // --- Inner & outer city blocks (cleared of overhead highway & plaza) -----
    const float blockCenters[4][2] = {{-110.0f, -34.0f},
                                      {110.0f, -34.0f},
                                      {-110.0f, 34.0f},
                                      {110.0f, 34.0f}};
    for (int b = 0; b < 4; ++b) {
        addBlock(layout, blockCenters[b][0], blockCenters[b][1], b, buildingIndex,
                 &layout.highway);
    }
    const float outerCenters[4][2] = {{-175.0f, -230.0f},
                                      {175.0f, -230.0f},
                                      {-175.0f, 230.0f},
                                      {175.0f, 230.0f}};
    for (int b = 0; b < 4; ++b) {
        addBlock(layout, outerCenters[b][0], outerCenters[b][1], 4 + b, buildingIndex,
                 &layout.highway);
    }

    // --- Fill in open bands between inner blocks, outer blocks & perimeter ---
    addInfillBuildings(layout, buildingIndex, layout.highway, 0xA417u, 52);

    // --- No green grass patches (open terrain is brownish sand) --------------
    layout.grass.clear();

    // --- Smooth brownish sand dunes in remaining open pockets ----------------
    layout.hills = buildHills(layout.roads, layout.buildings, layout.arenaSize,
                              0x71D2u, 4);

    // --- Street props (one district group) -----------------------------------
    layout.props.push_back(
        buildDistrictProps(layout.roads, layout.buildings, Vector3{0.0f, 0.0f, 0.0f},
                           0xC1F0u, layout.arenaSize, layout.hills));

    // --- Futuristic half-destroyed buildings in remaining open mid-map areas -
    addMidMapFuturisticRuins(layout, buildingIndex, layout.highway, 0xF711u,
                             58.0f, 155.0f, 14);

    // --- Expanded central basement + 3 walk-through repair bays --------------
    layout.basement = makeCentralBasementSpec();
    layout.repairBays = makeCityRepairBays(layout.basement, /*initiallyDamaged=*/true);
    removeBuildingsNearRepairBays(layout.buildings, layout.repairBays);

    // --- Spawns --------------------------------------------------------------
    // Duel spawns sit on the wide West Plaza Boulevard beside the central
    // 10-story landmark, 70 m apart with an unobstructed sightline inside the
    // AI's 75 m sensor range so the duel engages immediately.
    layout.duelPlayerSpawn = Vector3{-38.0f, 0.0f, -35.0f};
    layout.duelOpponentSpawn = Vector3{-38.0f, 0.0f, 35.0f};
    layout.duelOpponentSpawn2 = Vector3{-38.0f, 0.0f, 55.0f};
    layout.duelLargeSpawn1 = Vector3{120.0f, 0.0f, 0.0f};
    layout.duelLargeSpawn2 = Vector3{0.0f, 0.0f, 120.0f};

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

    layout.survivalPlayerSpawn = Vector3{0.0f, 0.0f, -44.0f};

    return layout;
}

CityLayout makeSurvivalCityLayout() {
    CityLayout layout;
    layout.arenaSize = CityLayout::kSurvivalArenaSize;

    // 1. Scaled oval highway FIRST so every building across all four districts
    //    is strictly cleared from the overhead highway & ramp paths.
    layout.highway = makeOvalHighwaySpec();
    layout.highway.radiusX *= 2.0f;
    layout.highway.radiusZ *= 2.0f;
    layout.highway.segmentCount *= 2;
    layout.highway.destroyedSegments =
        makeHighwayDestroyedSegments(layout.highway.segmentCount);
    for (HighwayRampSpec& ramp : layout.highway.ramps) {
        ramp.arcLength *= 2.0f;
        ramp.segments *= 2;
    }

    // 2. Build base quadrant template (without central landmark — only ONE
    //    colossal 10-story tower stands at the true center (0, 0) of the map).
    CityLayout district;
    buildRoads(district, /*withCentralPlaza=*/false);
    int distIdx = 0;
    const float blockCenters[4][2] = {{-102.0f, -34.0f},
                                      {102.0f, -34.0f},
                                      {-102.0f, 34.0f},
                                      {102.0f, 34.0f}};
    for (int b = 0; b < 4; ++b) {
        addBlock(district, blockCenters[b][0], blockCenters[b][1], b, distIdx);
    }
    const float outerCenters[4][2] = {{-175.0f, -230.0f},
                                      {175.0f, -230.0f},
                                      {-175.0f, 230.0f},
                                      {175.0f, 230.0f}};
    for (int b = 0; b < 4; ++b) {
        addBlock(district, outerCenters[b][0], outerCenters[b][1], 4 + b, distIdx);
    }

    // 3. Central plaza ring roads at (0, 0) + tiled quadrant road networks.
    const auto addRoad = [&](float cx, float cz, float hx, float hz) {
        CityRoad r;
        r.center = Vector3{cx, 0.02f, cz};
        r.half = Vector3{hx, 0.01f, hz};
        r.yaw = 0.0f;
        layout.roads.push_back(r);
    };
    addRoad(0.0f, -31.0f, 45.0f, 6.5f);
    addRoad(0.0f, 31.0f, 45.0f, 6.5f);
    addRoad(-38.0f, 0.0f, 6.5f, 37.5f);
    addRoad(38.0f, 0.0f, 6.5f, 37.5f);
    addRoad(0.0f, -315.0f, 8.0f, 285.0f);
    addRoad(0.0f, 315.0f, 8.0f, 285.0f);
    addRoad(-319.0f, 0.0f, 281.0f, 8.0f);
    // Split East Central Avenue cleanly into North & South bypass lanes around
    // the basement ramp island (x in [46, 84], z in [-5, +5]), merging back at x = 94.
    addRoad(68.0f, 12.8f, 30.0f, 4.4f);   // North bypass lane alongside ramp
    addRoad(68.0f, -12.8f, 30.0f, 4.4f);  // South bypass lane alongside ramp
    addRoad(94.0f, 0.0f, 5.5f, 17.2f);    // East merge connector past ramp mouth
    addRoad(89.0f, 0.0f, 5.0f, 5.0f);     // Paved entry apron to ramp mouth
    addRoad(347.0f, 0.0f, 253.0f, 8.0f);  // East avenue continuing from x=94 to +600

    for (const float offsetZ : {-300.0f, 300.0f}) {
        for (const float offsetX : {-300.0f, 300.0f}) {
            const Vector3 offset{offsetX, 0.0f, offsetZ};
            for (CityRoad road : district.roads) {
                // Skip the quadrant's inner-seam perimeter strips (which would
                // land at world x = +/-8 or z = +/-8 right on top of the
                // central avenues and the split basement ramp median).
                const float wx = road.center.x + offsetX;
                const float wz = road.center.z + offsetZ;
                if (road.half.x > 100.0f && std::fabs(wz) < 12.0f) continue;
                if (road.half.z > 100.0f && std::fabs(wx) < 12.0f) continue;
                road.center = Vector3Add(road.center, offset);
                // Trim north-south cross streets (e.g. x = +48) cleanly at the
                // North/South split bypass lanes (z = +/-8.4) so they never
                // poke into the basement ramp island [42..86] x [-8.4..+8.4].
                if (road.center.x + road.half.x > 42.0f &&
                    road.center.x - road.half.x < 86.0f) {
                    float zMin = road.center.z - road.half.z;
                    float zMax = road.center.z + road.half.z;
                    if (offsetZ < 0.0f && zMax > -8.4f) {
                        zMax = -8.4f;
                    } else if (offsetZ > 0.0f && zMin < 8.4f) {
                        zMin = 8.4f;
                    }
                    if (zMax - zMin < 2.0f) continue;
                    road.center.z = (zMin + zMax) * 0.5f;
                    road.half.z = (zMax - zMin) * 0.5f;
                }
                layout.roads.push_back(road);
            }
        }
    }

    // 4. Single central 10-story double-height landmark tower at (0, 0, 0).
    layout.buildings.reserve(460);
    layout.buildings.push_back(makeCentralLandmarkSpec());

    // 5. Place quadrant buildings, filtering out anything intersecting the
    //    overhead highway, roads, or central landmark plaza.
    int districtIndex = 0;
    for (const float offsetZ : {-300.0f, 300.0f}) {
        for (const float offsetX : {-300.0f, 300.0f}) {
            const Vector3 offset{offsetX, 0.0f, offsetZ};
            for (BuildingSpec building : district.buildings) {
                building.position = Vector3Add(building.position, offset);
                building.seed += districtIndex * 100003;
                if (buildingOverlapsHighway(building, layout.highway, 4.0f)) continue;
                if (buildingOverlapsRoads(building, layout.roads, 2.5f)) continue;
                if (buildingOverlapsOthers(building, layout.buildings, 2.5f)) continue;
                layout.buildings.push_back(building);
            }
            ++districtIndex;
        }
    }

    // 6. Fill in open areas across the 1200x1200 survival map (including along
    //    the previously empty central district seams) while keeping the
    //    highway corridor and central landmark plaza clear.
    int infillIdx = static_cast<int>(layout.buildings.size());
    addInfillBuildings(layout, infillIdx, layout.highway, 0xB913u, 140);

    // 6b. Populate remaining open pockets around the middle sections of the
    //     map with futuristic half-destroyed buildings (TopHalfLost + alloy/neon).
    addMidMapFuturisticRuins(layout, infillIdx, layout.highway, 0xF823u,
                             62.0f, 275.0f, 28);

    // 7. Smooth brownish sand dunes (before props, which avoid hills).
    layout.hills = buildHills(layout.roads, layout.buildings, layout.arenaSize,
                              0x71D2u, 8);

    // 8. Street props per quadrant (containers, barriers, rocks, wrecks, etc.).
    districtIndex = 0;
    for (const float offsetZ : {-300.0f, 300.0f}) {
        for (const float offsetX : {-300.0f, 300.0f}) {
            const Vector3 offset{offsetX, 0.0f, offsetZ};
            layout.props.push_back(
                buildDistrictProps(district.roads, district.buildings, offset,
                                   static_cast<unsigned int>(0xC1F0u +
                                                             districtIndex * 7919u),
                                   600.0f, layout.hills));
            ++districtIndex;
        }
    }

    // 9. Expanded central underground basement + 3 half-destroyed repair bays.
    layout.basement = makeCentralBasementSpec();
    layout.repairBays = makeCityRepairBays(layout.basement, /*initiallyDamaged=*/true);
    removeBuildingsNearRepairBays(layout.buildings, layout.repairBays);

    // 9b. Fortified North AI Robot Military Base (320u x 220u walled compound
    //     spanning x in [-160, +160], z in [+358, +578], centered on North
    //     Central Avenue so the approach runs straight into the front gate).
    layout.militaryBase = MilitaryBaseSpec{};
    layout.militaryBase.enabled = true;
    {
        const MilitaryBaseSpec& mb = layout.militaryBase;
        const float bxMin = mb.center.x - mb.halfX - 16.0f;
        const float bxMax = mb.center.x + mb.halfX + 16.0f;
        const float bzMin = mb.center.z - mb.halfZ - 16.0f;
        const float bzMax = mb.center.z + mb.halfZ + 22.0f;  // keep rear gate road open

        // Clear ordinary city buildings, hills, and street props inside the base zone.
        layout.buildings.erase(
            std::remove_if(layout.buildings.begin(), layout.buildings.end(),
                           [&](const BuildingSpec& b) {
                               if (b.isLandmark) return false;
                               const float sx = b.footprintScaleX > 0.1f ? b.footprintScaleX : 1.0f;
                               const float sz = b.footprintScaleZ > 0.1f ? b.footprintScaleZ : 1.0f;
                               return b.position.x + 7.5f * sx >= bxMin &&
                                      b.position.x - 7.5f * sx <= bxMax &&
                                      b.position.z + 7.5f * sz >= bzMin &&
                                      b.position.z - 7.5f * sz <= bzMax;
                           }),
            layout.buildings.end());

        layout.hills.erase(
            std::remove_if(layout.hills.begin(), layout.hills.end(),
                           [&](const HillSpec& h) {
                               return h.position.x + h.radius >= bxMin &&
                                      h.position.x - h.radius <= bxMax &&
                                      h.position.z + h.radius >= bzMin &&
                                      h.position.z - h.radius <= bzMax;
                           }),
            layout.hills.end());

        for (std::vector<PropSpec>& group : layout.props) {
            group.erase(
                std::remove_if(group.begin(), group.end(),
                               [&](const PropSpec& p) {
                                   return p.position.x >= bxMin && p.position.x <= bxMax &&
                                          p.position.z >= bzMin && p.position.z <= bzMax;
                               }),
                group.end());
        }

        // Add dedicated military approach apron connecting North Avenue cleanly
        // into the Front Gate and a rear perimeter tactical road behind the Rear Gate.
        addRoad(0.0f, mb.center.z - mb.halfZ - 10.0f, 14.0f, 16.0f);
        addRoad(0.0f, mb.center.z + mb.halfZ + 11.0f, mb.halfX + 18.0f, 8.5f);
    }

    // 9c. Run-down East Weapons Factory Compound (180u x 240u half-collapsed
    //     walled compound spanning x in [-440, -260], z in [-120, +120] on the
    //     East (-X) side of the map, cleanly inside the oval highway).
    layout.weaponsFactory = WeaponsFactorySpec{};
    layout.weaponsFactory.enabled = true;
    {
        const WeaponsFactorySpec& wf = layout.weaponsFactory;
        const float fxMin = wf.center.x - wf.halfX - 12.0f;
        const float fxMax = wf.center.x + wf.halfX + 12.0f;
        const float fzMin = wf.center.z - wf.halfZ - 12.0f;
        const float fzMax = wf.center.z + wf.halfZ + 12.0f;

        layout.buildings.erase(
            std::remove_if(layout.buildings.begin(), layout.buildings.end(),
                           [&](const BuildingSpec& b) {
                               if (b.isLandmark) return false;
                               const float sx = b.footprintScaleX > 0.1f ? b.footprintScaleX : 1.0f;
                               const float sz = b.footprintScaleZ > 0.1f ? b.footprintScaleZ : 1.0f;
                               return b.position.x + 7.5f * sx >= fxMin &&
                                      b.position.x - 7.5f * sx <= fxMax &&
                                      b.position.z + 7.5f * sz >= fzMin &&
                                      b.position.z - 7.5f * sz <= fzMax;
                           }),
            layout.buildings.end());

        layout.hills.erase(
            std::remove_if(layout.hills.begin(), layout.hills.end(),
                           [&](const HillSpec& h) {
                               return h.position.x + h.radius >= fxMin &&
                                      h.position.x - h.radius <= fxMax &&
                                      h.position.z + h.radius >= fzMin &&
                                      h.position.z - h.radius <= fzMax;
                           }),
            layout.hills.end());

        for (std::vector<PropSpec>& group : layout.props) {
            group.erase(
                std::remove_if(group.begin(), group.end(),
                               [&](const PropSpec& p) {
                                   return p.position.x >= fxMin && p.position.x <= fxMax &&
                                          p.position.z >= fzMin && p.position.z <= fzMax;
                               }),
                group.end());
        }
    }

    // 10. Survival spawns: 40 hostile AI robots total — 31 distributed around
    //     the city ring (nudged clear of the North Military Base & East Weapons
    //     Factory compound) + 9 dedicated Small & Medium patrol robots inside
    //     the 3 East Weapons Factory buildings!
    layout.survivalPlayerSpawn = Vector3{0.0f, 0.0f, -44.0f};
    layout.survivalAiSpawns.reserve(kMaxSurvivalAiRobots);
    const MilitaryBaseSpec& mb = layout.militaryBase;
    const WeaponsFactorySpec& wf = layout.weaponsFactory;
    constexpr int kFactoryPatrolCount = 9;
    const int ringCount = kMaxSurvivalAiRobots - kFactoryPatrolCount;  // 31
    for (int i = 0; i < ringCount; ++i) {
        const float angle = (2.0f * PI * static_cast<float>(i)) /
                            static_cast<float>(ringCount);
        const float radius = 470.0f + static_cast<float>((i * 37) % 71);
        Vector3 sp{std::sin(angle) * radius, 0.0f, std::cos(angle) * radius};
        // Keep city-ring spawns outside the North Military Base.
        if (sp.x >= mb.center.x - mb.halfX - 14.0f &&
            sp.x <= mb.center.x + mb.halfX + 14.0f &&
            sp.z >= mb.center.z - mb.halfZ - 14.0f &&
            sp.z <= mb.center.z + mb.halfZ + 14.0f) {
            if (std::fabs(sp.x) < 40.0f) {
                sp.z = mb.center.z - mb.halfZ - 26.0f;
            } else {
                sp.x = (sp.x >= 0.0f ? 1.0f : -1.0f) * (mb.halfX + 28.0f);
            }
        }
        // Keep city-ring spawns outside the East Weapons Factory compound.
        if (sp.x >= wf.center.x - wf.halfX - 14.0f &&
            sp.x <= wf.center.x + wf.halfX + 14.0f &&
            sp.z >= wf.center.z - wf.halfZ - 14.0f &&
            sp.z <= wf.center.z + wf.halfZ + 14.0f) {
            sp.x = wf.center.x - wf.halfX - 28.0f;
        }
        layout.survivalAiSpawns.push_back(sp);
    }
    // 9 East Weapons Factory patrol spawns (3 per building, > 25u apart):
    const Vector3 factorySpawns[kFactoryPatrolCount] = {
        Vector3{-286.0f, 0.0f, -44.0f},   // Handgun Plant (Small)
        Vector3{-286.0f, 0.0f, -87.0f},   // Handgun Plant (Small)
        Vector3{-315.8f, 0.0f, -87.0f},   // Handgun Plant (Medium)
        Vector3{-288.0f, 0.0f,  34.0f},   // Rifle Arsenal (Medium)
        Vector3{-288.0f, 0.0f,  92.0f},   // Rifle Arsenal (Small)
        Vector3{-323.8f, 0.0f,  34.0f},   // Rifle Arsenal (Medium)
        Vector3{-370.0f, 0.0f,   8.0f},   // Rocket Foundry (Small)
        Vector3{-370.0f, 0.0f, -76.0f},   // Rocket Foundry (Medium)
        Vector3{-421.6f, 0.0f, -76.0f},   // Rocket Foundry (Small)
    };
    for (int i = 0; i < kFactoryPatrolCount; ++i) {
        layout.survivalAiSpawns.push_back(factorySpawns[i]);
    }
    return layout;
}
