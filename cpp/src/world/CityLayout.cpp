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
                           float sidewalkMargin = 3.6f,
                           const CircularRoadSpec* circularRoad = nullptr) {
    const float sx = spec.footprintScaleX > 0.1f ? spec.footprintScaleX : 1.0f;
    const float sz = spec.footprintScaleZ > 0.1f ? spec.footprintScaleZ : 1.0f;
    const float pad = std::max(6.5f * sx, 6.5f * sz) + sidewalkMargin;
    if (circularRoad != nullptr && circularRoad->enabled) {
        const float dx = spec.position.x - circularRoad->center.x;
        const float dz = spec.position.z - circularRoad->center.z;
        const float clearR = circularRoad->radius + circularRoad->halfWidth + pad;
        if (dx * dx + dz * dz < clearR * clearR) return true;
    }
    // Also keep the widened & extended SOUTH basement ramp island
    // (z in [-140, -52], |x| <= 21) clear of buildings so surrounding streets &
    // ramp approaches stay unobstructed.
    if (spec.position.z + pad > -140.0f && spec.position.z - pad < -52.0f &&
        std::fabs(spec.position.x) < 21.0f + pad * 0.5f) {
        return true;
    }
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

CircularRoadSpec makeCentralCircularRoadSpec() {
    CircularRoadSpec c;
    c.enabled = true;
    c.center = Vector3{0.0f, 0.0f, 0.0f};
    c.radius = 89.5f;      // 4-lane roundabout (r in [79.5, 99.5]) encircling Central Complex
    c.halfWidth = 10.0f;   // 20u full 4-lane circular carriageway (clears South ramp at z=-100)
    return c;
}

CentralTowerSpec makeCentralTowerSpec() {
    CentralTowerSpec t;
    t.enabled = true;
    t.center = Vector3{0.0f, 0.0f, 0.0f};
    t.halfX = 30.0f;       // 60u room width
    t.halfZ = 72.0f;       // 144u deep (3 full-size 60x48 ground rooms along Z)
    t.roomDepth = 48.0f;   // each ground & 2nd-floor room is 60u x 48u
    t.towerCenterZ = 48.0f;
    t.floors = 6;          // 6 stories x 13.0u = 78.0u tall (+ spire)
    t.floorHeight = 13.0f; // exact factory compound floor height
    t.highwayDeckTop = 9.6f;
    t.highwayHalfWidth = 9.0f;
    return t;
}

/**
 * Upgrade buildings ringing the central circular plaza into sleek futuristic
 * half-destroyed skyscrapers (capped strictly <= 14 floors) and fill remaining
 * pockets around the central plaza with additional sleek futuristic towers.
 */
void styleAndPopulateCentralSkyscrapers(CityLayout& layout, int& buildingIndex,
                                        const HighwaySpec& highway, unsigned int seed,
                                        float maxRadius, int extraCount) {
    // 1. Convert existing buildings surrounding the enlarged central circular road
    //    into sleek futuristic half-destroyed skyscrapers (9..14 planned floors).
    for (size_t i = 0; i < layout.buildings.size(); ++i) {
        BuildingSpec& b = layout.buildings[i];
        const float dist = std::hypot(b.position.x, b.position.z);
        if (dist < 100.0f || dist > maxRadius) continue;
        // Keep railway clearance respected for tall towers near the south railway.
        if (layout.railway.enabled &&
            std::fabs(b.position.z - layout.railway.z) < layout.railway.width + 18.0f) {
            continue;
        }
        const uint32_t s = hash32(seed ^ static_cast<uint32_t>(i * 7919u + 0x5A11u));
        b.style = BuildingStyle::Futuristic;
        b.decay = (s % 3u == 0u) ? BuildingDecay::TopFloorLost : BuildingDecay::TopHalfLost;
        b.floorsOverride = 9 + static_cast<int>((s >> 4) % 6u);  // 9..14 floors (<= 14)
        const uint32_t shapePick = (s >> 8) % 3u;
        if (shapePick == 0u) b.shape = BuildingShape::Octagon;
        else if (shapePick == 1u) b.shape = BuildingShape::HalfSquareHalfOctagon;
        else b.shape = BuildingShape::Square;
    }

    // 2. Populate open downtown pockets right outside the enlarged circular ring road
    //    with additional futuristic half-destroyed sleek skyscrapers (10..14 floors).
    int placed = 0;
    for (int attempt = 0; attempt < extraCount * 40 && placed < extraCount; ++attempt) {
        const uint32_t s = hash32(seed ^ (static_cast<uint32_t>(attempt) * 5381u + 0x7713u));
        const float angle = randFromSeed(s, 0.0f, 2.0f * PI);
        const float rFrac = std::sqrt(randFromSeed(s ^ 0x19u, 0.0f, 1.0f));
        const float radius = 108.0f + rFrac * std::max(10.0f, maxRadius - 108.0f);
        const float x = std::cos(angle) * radius;
        const float z = std::sin(angle) * radius;

        // Keep repair bays, duel boulevard sightline, and South ramp approaches clear.
        if (std::fabs(x - 28.0f) <= 24.0f &&
            (std::fabs(z - 128.0f) <= 24.0f || std::fabs(z + 130.0f) <= 24.0f)) {
            continue;
        }
        if (z <= -88.0f && z >= -184.0f && std::fabs(x) <= 26.0f) continue;
        if (std::fabs(x + 84.0f) <= 18.0f && z >= -52.0f && z <= 72.0f) continue;

        BuildingSpec spec;
        spec.position = Vector3{x, 0.0f, z};
        const uint32_t shapePick = (s >> 3) % 3u;
        spec.shape = shapePick == 0u ? BuildingShape::Octagon
                                     : (shapePick == 1u ? BuildingShape::HalfSquareHalfOctagon
                                                        : BuildingShape::Square);
        spec.variant = static_cast<int>((s >> 7) % 3u);
        spec.yaw = ((s >> 10) % 4u) * (PI * 0.25f);
        spec.seed = 62000 + buildingIndex * 1297;
        spec.style = BuildingStyle::Futuristic;
        spec.decay = (s % 3u == 0u) ? BuildingDecay::TopFloorLost : BuildingDecay::TopHalfLost;
        spec.floorsOverride = 10 + static_cast<int>((s >> 14) % 5u);  // 10..14 floors (<= 14!)
        spec.footprintScaleX = 1.05f + randFromSeed(s ^ 0x22u, 0.0f, 0.30f);
        spec.footprintScaleZ = 1.05f + randFromSeed(s ^ 0x33u, 0.0f, 0.30f);

        if (buildingOverlapsHighway(spec, highway, 5.0f)) continue;
        if (layout.railway.enabled &&
            buildingIntersectsRaisedRailway(spec, layout.railway, 4.5f)) {
            continue;
        }
        if (buildingOverlapsRoads(spec, layout.roads, 3.6f, &layout.circularRoad)) continue;
        if (buildingOverlapsOthers(spec, layout.buildings, 5.0f)) continue;

        layout.buildings.push_back(spec);
        ++buildingIndex;
        ++placed;
    }
}

/**
 * Estimate a building's standing roof height for railway vertical clearance checks.
 */
float estimatedBuildingRoofHeight(const BuildingSpec& spec) {
    int floors = spec.floorsOverride;
    if (floors <= 0) {
        // Matches BuildingFactory's default 3-7 floor deterministic formula.
        const uint32_t h = hash32(static_cast<uint32_t>(spec.seed) ^ 0x45d9f3bu);
        floors = 3 + static_cast<int>(h % 5u);
    }
    if (spec.decay == BuildingDecay::TotalRuin) return 3.2f;
    if (spec.decay == BuildingDecay::TopHalfLost) floors = std::max(2, floors / 2 + 1);
    else if (spec.decay == BuildingDecay::TopFloorLost) floors = std::max(2, floors - 1);
    return 0.6f + static_cast<float>(floors) * spec.floorHeight + 1.8f;
}

/**
 * If a building overlaps the widened 4-lane highway (or raised railway), try
 * nudging it cleanly out of the way along the nearest local normal before
 * giving up, so buildings shift aside rather than leaving bare gaps.
 */
bool tryPlaceBuildingClear(BuildingSpec& spec,
                           const CityLayout& layout,
                           const HighwaySpec* highway,
                           const RaisedRailwaySpec* railway,
                           float highwayMargin = 3.5f,
                           float roadMargin = 2.5f,
                           float otherGap = 2.5f) {
    const float half = layout.arenaSize * 0.5f - 18.0f;
    const auto validAt = [&](const BuildingSpec& cand) {
        if (std::fabs(cand.position.x) > half || std::fabs(cand.position.z) > half) {
            return false;
        }
        if (highway != nullptr && buildingOverlapsHighway(cand, *highway, highwayMargin)) {
            return false;
        }
        if (railway != nullptr && railway->enabled &&
            buildingIntersectsRaisedRailway(cand, *railway, 3.5f)) {
            return false;
        }
        if (buildingOverlapsRoads(cand, layout.roads, roadMargin, &layout.circularRoad)) {
            return false;
        }
        if (buildingOverlapsOthers(cand, layout.buildings, otherGap)) return false;
        return true;
    };

    if (validAt(spec)) return true;

    // Nudge if the obstacle was the highway, railway, or enlarged central ring road.
    const bool hitHighway =
        highway != nullptr && buildingOverlapsHighway(spec, *highway, highwayMargin);
    const bool hitRailway =
        railway != nullptr && railway->enabled &&
        buildingIntersectsRaisedRailway(spec, *railway, 3.5f);
    const bool hitCentralRing =
        layout.circularRoad.enabled &&
        (std::hypot(spec.position.x - layout.circularRoad.center.x,
                    spec.position.z - layout.circularRoad.center.z) <
         layout.circularRoad.radius + layout.circularRoad.halfWidth +
             buildingFootprintRadius(spec) + roadMargin);
    if (!hitHighway && !hitRailway && !hitCentralRing) return false;

    Vector2 pushDir{0.0f, 1.0f};
    if (hitCentralRing && !hitHighway && !hitRailway) {
        const float dx = spec.position.x - layout.circularRoad.center.x;
        const float dz = spec.position.z - layout.circularRoad.center.z;
        const float dLen = std::hypot(dx, dz);
        if (dLen > 1e-4f) {
            pushDir = Vector2{dx / dLen, dz / dLen};
        }
    } else if (hitRailway && !hitHighway) {
        pushDir = Vector2{0.0f, spec.position.z >= railway->z ? 1.0f : -1.0f};
    } else if (highway != nullptr) {
        // If overlapping a diagonal highway spur, push perpendicularly away from
        // the spur centerline so buildings slide cleanly beside the new section!
        bool usedSpurNormal = false;
        for (const HighwaySpurSpec& spur : highway->spurs) {
            const float vx = spur.end.x - spur.start.x;
            const float vz = spur.end.z - spur.start.z;
            const float lenSq = vx * vx + vz * vz;
            if (lenSq < 1e-4f) continue;
            const float t = std::clamp(
                ((spec.position.x - spur.start.x) * vx +
                 (spec.position.z - spur.start.z) * vz) / lenSq,
                0.0f, 1.0f);
            const float cxP = spur.start.x + vx * t;
            const float czP = spur.start.z + vz * t;
            const float px = spec.position.x - cxP;
            const float pz = spec.position.z - czP;
            const float clear = spur.width * 0.5f + buildingFootprintRadius(spec) + highwayMargin + 4.0f;
            if (px * px + pz * pz < clear * clear) {
                float perpX = -spur.dirZ;
                float perpZ =  spur.dirX;
                if (px * perpX + pz * perpZ < 0.0f) {
                    perpX = -perpX;
                    perpZ = -perpZ;
                }
                pushDir = Vector2{perpX, perpZ};
                usedSpurNormal = true;
                break;
            }
        }
        if (!usedSpurNormal) {
            const float rx = std::max(1.0f, highway->radiusX);
            const float rz = std::max(1.0f, highway->radiusZ);
            const float dx = spec.position.x - highway->center.x;
            const float dz = spec.position.z - highway->center.z;
            const float nx = dx / (rx * rx);
            const float nz = dz / (rz * rz);
            const float nLen = std::sqrt(nx * nx + nz * nz);
            if (nLen > 1e-6f) {
                const float normE = std::sqrt((dx / rx) * (dx / rx) + (dz / rz) * (dz / rz));
                const float sign = (normE >= 1.0f) ? 1.0f : -1.0f;
                pushDir = Vector2{sign * nx / nLen, sign * nz / nLen};
            }
        }
    }
    const Vector2 tang{-pushDir.y, pushDir.x};

    static constexpr float kDists[9] = {7.0f, 12.0f, 18.0f, 25.0f, 34.0f, 44.0f, 56.0f, 68.0f, 82.0f};
    static constexpr float kTangOffsets[3] = {0.0f, 7.0f, -7.0f};
    const Vector3 origPos = spec.position;
    for (float dist : kDists) {
        for (float sign : {1.0f, -1.0f}) {
            if (hitCentralRing && sign < 0.0f) continue;  // always push outward from central ring
            for (float tOff : kTangOffsets) {
                BuildingSpec cand = spec;
                cand.position.x = origPos.x + pushDir.x * (dist * sign) + tang.x * tOff;
                cand.position.z = origPos.z + pushDir.y * (dist * sign) + tang.y * tOff;
                if (validAt(cand)) {
                    spec.position = cand.position;
                    return true;
                }
            }
        }
    }
    return false;
}

/**
 * Connect every highway on/off ramp ground touchdown cleanly to the nearest
 * real city avenue using axis-aligned asphalt connector roads so ramps never
 * dump onto bare sand.
 */
void connectHighwayRampsToRoads(CityLayout& layout) {
    const float bound = layout.arenaSize * 0.5f - 10.0f;
    const auto addConn = [&](float x0, float x1, float z0, float z1) {
        x0 = std::clamp(x0, -bound, bound);
        x1 = std::clamp(x1, -bound, bound);
        z0 = std::clamp(z0, -bound, bound);
        z1 = std::clamp(z1, -bound, bound);
        if (x1 - x0 < 2.0f || z1 - z0 < 2.0f) return;
        CityRoad r;
        r.center = Vector3{(x0 + x1) * 0.5f, 0.02f, (z0 + z1) * 0.5f};
        r.half = Vector3{(x1 - x0) * 0.5f, 0.01f, (z1 - z0) * 0.5f};
        r.yaw = 0.0f;
        layout.roads.push_back(r);
    };

    const size_t baseRoadCount = layout.roads.size();
    for (const HighwayRampSpec& ramp : layout.highway.ramps) {
        const HighwayRampPoint base = sampleHighwayRamp(layout.highway, ramp, 0.0f);
        const float halfW = std::max(5.2f, ramp.width * 0.55f);

        // Paved landing apron directly beneath the ramp touchdown mouth.
        addConn(base.x - halfW - 3.5f, base.x + halfW + 3.5f,
                base.z - halfW - 3.5f, base.z + halfW + 3.5f);

        // Find the nearest existing E-W road (along X) and N-S road (along Z)
        // that span near the ramp base, and pave a direct connector spur to
        // whichever is closer (or both if both are close) so every ramp lands
        // squarely on the live road grid.
        float bestEwDist = 1e30f;
        float bestEwZ = base.z;
        float bestNsDist = 1e30f;
        float bestNsX = base.x;
        for (size_t i = 0; i < baseRoadCount; ++i) {
            const CityRoad& rd = layout.roads[i];
            const bool alongX = rd.half.x >= rd.half.z;
            if (alongX) {
                if (base.x >= rd.center.x - rd.half.x - 16.0f &&
                    base.x <= rd.center.x + rd.half.x + 16.0f) {
                    const float d = std::fabs(base.z - rd.center.z);
                    if (d < bestEwDist) {
                        bestEwDist = d;
                        bestEwZ = rd.center.z;
                    }
                }
            } else {
                if (base.z >= rd.center.z - rd.half.z - 16.0f &&
                    base.z <= rd.center.z + rd.half.z + 16.0f) {
                    const float d = std::fabs(base.x - rd.center.x);
                    if (d < bestNsDist) {
                        bestNsDist = d;
                        bestNsX = rd.center.x;
                    }
                }
            }
        }

        if (bestEwDist <= bestNsDist && bestEwDist < 120.0f) {
            const float zMin = std::min(base.z, bestEwZ) - halfW;
            const float zMax = std::max(base.z, bestEwZ) + halfW;
            addConn(base.x - halfW, base.x + halfW, zMin, zMax);
        } else if (bestNsDist < 120.0f) {
            const float xMin = std::min(base.x, bestNsX) - halfW;
            const float xMax = std::max(base.x, bestNsX) + halfW;
            addConn(xMin, xMax, base.z - halfW, base.z + halfW);
        }
    }
}

void addBlock(CityLayout& layout, float blockX, float blockZ, int blockIndex,
              int& buildingIndex, const HighwaySpec* highway = nullptr,
              const RaisedRailwaySpec* railway = nullptr) {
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

            if (!tryPlaceBuildingClear(spec, layout, highway, railway, 3.5f, 2.5f, 2.5f)) {
                continue;
            }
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
        // 4-lane central roundabout (r = 89.5u, halfW = 10.0u -> [79.5..99.5])
        // encircling the expanded Central Complex + 4-lane North/South highways,
        // East/West avenues, and connecting side roads.
        // South (-Z) 4-lane highway splits into twin 2-lane bypasses around the
        // South basement ramp trench (z in [-166, -100], x in [-8.5, +8.5]).
        layout.circularRoad = makeCentralCircularRoadSpec();
        addX(0.0f, 8.0f, -kHalf, -89.5f);       // East cardinal avenue
        addX(0.0f, 8.0f, 89.5f, kHalf);         // West cardinal avenue
        addZ(0.0f, 12.0f, 89.5f, kHalf);        // North 4-lane highway
        addZ(-16.2f, 5.5f, -174.0f, -89.5f);    // East 2-lane bypass alongside South ramp
        addZ( 16.2f, 5.5f, -174.0f, -89.5f);    // West 2-lane bypass alongside South ramp
        addX(-172.0f, 6.5f, -21.7f, 21.7f);     // South merge apron past ramp mouth
        addZ(0.0f, 8.5f, -174.0f, -166.0f);     // Paved entry apron flush with South ramp mouth
        addZ(0.0f, 12.0f, -kHalf, -172.0f);     // South 4-lane highway continuing past split
        // Side-road connectors tying the 4-lane roundabout into surrounding blocks.
        addZ(-48.0f, 4.8f,  75.5f, 146.0f);
        addZ( 48.0f, 4.8f,  75.5f, 146.0f);
        addZ(-48.0f, 4.8f, -146.0f, -75.5f);
        addZ( 48.0f, 4.8f, -146.0f, -75.5f);
        addX(-48.0f, 4.8f, -210.0f, -75.5f);
        addX(-48.0f, 4.8f,   75.5f, 210.0f);
        addX( 48.0f, 4.8f, -210.0f, -75.5f);
        addX( 48.0f, 4.8f,   75.5f, 210.0f);
    } else {
        // Standard cross avenues (used for tiled outer survival districts).
        addX(0.0f, 8.0f, -kHalf, kHalf);
        addZ(0.0f, 8.0f, -kHalf, kHalf);
    }

    // Team spawn avenues & inner district ring (shifted outward around 4-lane roundabout).
    if (withCentralPlaza) {
        addX(-146.0f, 6.0f, -kHalf, -21.5f);
        addX(-146.0f, 6.0f,  21.5f, kHalf);
        addX( 146.0f, 6.0f, -kHalf, kHalf);
        addX(-114.0f, 6.0f, -214.0f, -21.5f);
        addX(-114.0f, 6.0f,  21.5f,  214.0f);
        addX( 114.0f, 6.0f, -214.0f, 214.0f);
        addZ(-210.0f, 6.0f, -146.0f, 146.0f);
        addZ( 210.0f, 6.0f, -146.0f, 146.0f);
    } else {
        addX(-110.0f, 6.0f, -kHalf, kHalf);
        addX( 110.0f, 6.0f, -kHalf, kHalf);
        addX(-70.0f, 6.0f, -184.0f, 184.0f);
        addX( 70.0f, 6.0f, -184.0f, 184.0f);
        addZ(-178.0f, 6.0f, -110.0f, 110.0f);
        addZ( 178.0f, 6.0f, -110.0f, 110.0f);
    }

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
    const float step = 24.0f;
    for (float gz = -bound; gz <= bound && added < targetAdded; gz += step) {
        for (float gx = -bound; gx <= bound && added < targetAdded; gx += step) {
            const uint32_t s = hash32(
                seed ^ static_cast<uint32_t>(std::lround(gx + 2000.0f) * 73) ^
                static_cast<uint32_t>(std::lround(gz + 2000.0f) * 977));
            if (randFromSeed(s, 0.0f, 1.0f) > 0.68f) continue;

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
            if (layout.railway.enabled &&
                buildingIntersectsRaisedRailway(spec, layout.railway, 3.5f)) {
                continue;
            }
            if (buildingOverlapsRoads(spec, layout.roads, 3.8f, &layout.circularRoad)) continue;
            if (buildingOverlapsOthers(spec, layout.buildings, 5.5f)) continue;

            layout.buildings.push_back(spec);
            ++buildingIndex;
            ++added;
        }
    }
}

/**
 * Populate validated support pier X coordinates along the south East-to-West
 * raised railway viaduct so no pier stands in a city road, highway deck/ramp,
 * or building footprint.
 */
void computeRailwayPierPositions(RaisedRailwaySpec& railway,
                                 const CityLayout& layout) {
    railway.pierXs.clear();
    if (!railway.enabled) return;

    const auto pierClear = [&](float px) {
        const Vector3 p{px, 0.0f, railway.z};
        // Avoid roads (stay clear of asphalt carriageways).
        for (const CityRoad& rd : layout.roads) {
            if (geom::pointNearObbXz(p, 3.4f, rd.center, rd.half, rd.yaw)) {
                return false;
            }
        }
        // Avoid the oval highway deck and ramps (let long spans bridge cleanly over it).
        const float rx = std::max(1.0f, layout.highway.radiusX);
        const float rz = std::max(1.0f, layout.highway.radiusZ);
        const int samples = std::max(96, layout.highway.segmentCount * 2);
        const float step = 2.0f * PI / static_cast<float>(samples);
        const float hwClear = layout.highway.deckWidth * 0.5f + 4.5f;
        const float hwClearSq = hwClear * hwClear;
        for (int i = 0; i < samples; ++i) {
            const float th = step * static_cast<float>(i);
            const float hx = layout.highway.center.x + rx * std::cos(th);
            const float hz = layout.highway.center.z + rz * std::sin(th);
            const float dx = px - hx;
            const float dz = railway.z - hz;
            if (dx * dx + dz * dz < hwClearSq) return false;
        }
        for (const HighwayRampSpec& ramp : layout.highway.ramps) {
            const float rClear = ramp.width * 0.5f + 4.0f;
            const float rClearSq = rClear * rClear;
            const int steps = std::max(8, ramp.segments);
            for (int k = 0; k <= steps; ++k) {
                const HighwayRampPoint pt = sampleHighwayRamp(
                    layout.highway, ramp,
                    static_cast<float>(k) / static_cast<float>(steps));
                const float dx = px - pt.x;
                const float dz = railway.z - pt.z;
                if (dx * dx + dz * dz < rClearSq) return false;
            }
        }
        // Avoid all outward diagonal highway spur decks & curved junction flares.
        for (const HighwaySpurSpec& spur : layout.highway.spurs) {
            const float vx = spur.end.x - spur.start.x;
            const float vz = spur.end.z - spur.start.z;
            const float lenSq = vx * vx + vz * vz;
            if (lenSq < 1e-4f) continue;
            const float t = std::clamp(
                ((px - spur.start.x) * vx + (railway.z - spur.start.z) * vz) / lenSq,
                0.0f, 1.0f);
            const float dx = px - (spur.start.x + vx * t);
            const float dz = railway.z - (spur.start.z + vz * t);
            const float sClear = spur.width * 0.5f + 5.0f;
            if (dx * dx + dz * dz < sClear * sClear) return false;
        }
        // Avoid standing building footprints.
        for (const BuildingSpec& b : layout.buildings) {
            const float bRad = buildingFootprintRadius(b) + 3.2f;
            const float dx = px - b.position.x;
            const float dz = railway.z - b.position.z;
            if (dx * dx + dz * dz < bRad * bRad) return false;
        }
        // Strictly keep every railway support pier off any impact crater bowl or rim.
        for (const CraterSpec& c : layout.craters) {
            const float clearR = c.radius * 1.28f + 12.0f;
            const float dx = px - c.position.x;
            const float dz = railway.z - c.position.z;
            if (dx * dx + dz * dz < clearR * clearR) return false;
        }
        return true;
    };

    const float spacing = std::max(24.0f, railway.pierSpacing);
    for (float baseX = railway.xMin + 24.0f; baseX <= railway.xMax - 24.0f;
         baseX += spacing) {
        static constexpr float kNudges[7] = {0.0f, 6.0f, -6.0f, 12.0f, -12.0f, 18.0f, -18.0f};
        for (float off : kNudges) {
            const float cx = baseX + off;
            if (cx < railway.xMin + 14.0f || cx > railway.xMax - 14.0f) continue;
            if (!railway.pierXs.empty() && std::fabs(cx - railway.pierXs.back()) < 22.0f) {
                continue;
            }
            if (pierClear(cx)) {
                railway.pierXs.push_back(cx);
                break;
            }
        }
    }
}

}  // namespace

HighwayRampPoint sampleHighwayRamp(const HighwaySpec& highway,
                                   const HighwayRampSpec& ramp,
                                   float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const float cx = highway.center.x;
    const float cz = highway.center.z;
    const float rx = std::max(1.0f, highway.radiusX);
    const float rz = std::max(1.0f, highway.radiusZ);
    const float sideSign = ramp.side >= 0 ? 1.0f : -1.0f;

    const float sinM = std::sin(ramp.angle);
    const float cosM = std::cos(ramp.angle);
    float localRadius = std::sqrt((rx * sinM) * (rx * sinM) + (rz * cosM) * (rz * cosM));
    if (localRadius < 1.0e-3f) localRadius = 1.0f;
    const float deltaTheta = ramp.arcLength / localRadius;
    const float thetaBase = ramp.angle - deltaTheta;
    const float theta = thetaBase + deltaTheta * t;

    const float nx = rz * std::cos(theta);
    const float nz = rx * std::sin(theta);
    const float nLen = std::sqrt(nx * nx + nz * nz);
    const float outX = (nLen > 1.0e-5f) ? (nx / nLen) : 1.0f;
    const float outZ = (nLen > 1.0e-5f) ? (nz / nLen) : 0.0f;

    // Two-stage curved merge:
    //  - t in [0, split]: climb at a steady, AI-navigable linear grade from
    //    ground to deckTop (peak cell rise ~0.34u < TacticalMap::kNavMaxStep)
    //    while easing smoothly from startLateral to approachLateral.
    //  - t in [split, 1]: at full deckTop elevation, curve smoothly inward so
    //    the ramp's outer edge joins the 4-lane highway flush with zero step!
    const float split = std::clamp(ramp.curveSplitT, 0.45f, 0.95f);
    float h = 0.0f;
    float latMag = ramp.startLateral;
    if (t <= split) {
        const float u = std::clamp(t / split, 0.0f, 1.0f);
        const float sLat = smoothstep01(u);
        // Gentle ease-in at ground touchdown + steady mid-grade (diagonal cell
        // rise <= 0.40u < TacticalMap::kNavMaxStep) + smooth crest into merge.
        h = highway.deckTop * (0.35f * sLat + 0.65f * u);
        latMag = ramp.startLateral + (ramp.approachLateral - ramp.startLateral) * sLat;
    } else {
        const float u = smoothstep01((t - split) / (1.0f - split));
        h = highway.deckTop;
        latMag = ramp.approachLateral + (ramp.mergeLateral - ramp.approachLateral) * u;
    }

    const float lateral = sideSign * latMag;
    HighwayRampPoint out;
    out.x = cx + rx * std::cos(theta) + outX * lateral;
    out.z = cz + rz * std::sin(theta) + outZ * lateral;
    out.h = h;
    out.theta = theta;
    out.lateral = lateral;
    return out;
}

bool buildingIntersectsRaisedRailway(const BuildingSpec& spec,
                                     const RaisedRailwaySpec& railway,
                                     float margin) {
    if (!railway.enabled) return false;
    const float bRad = buildingFootprintRadius(spec);
    if (spec.position.x + bRad < railway.xMin || spec.position.x - bRad > railway.xMax) {
        return false;
    }
    const float corrHalf = railway.width * 0.5f + bRad + margin;
    if (std::fabs(spec.position.z - railway.z) >= corrHalf) return false;
    // Allow very short low-rise ruins well below the viaduct underside only if
    // strictly below deckBottom - 4.0u; reject/nudge any taller building!
    return estimatedBuildingRoofHeight(spec) >= railway.deckBottom - 2.0f;
}

bool buildingOverlapsHighway(const BuildingSpec& spec, const HighwaySpec& highway,
                             float margin) {
    const float bRad = buildingFootprintRadius(spec);
    const float deckClear = highway.deckWidth * 0.5f + bRad + margin;
    const float deckClearSq = deckClear * deckClear;

    const int samples = std::max(96, highway.segmentCount * 2);
    const float cx = highway.center.x;
    const float cz = highway.center.z;
    const float rx = highway.radiusX;
    const float rz = highway.radiusZ;

    // Cache precomputed ellipse & ramp sample points per unique HighwaySpec
    // (eliminates ~9M redundant cos/sin/sqrt evaluations during layout generation!).
    struct HighwaySampleCache {
        float cx = 0.0f, cz = 0.0f, rx = 0.0f, rz = 0.0f;
        int samples = 0;
        size_t rampCount = 0;
        std::vector<Vector2> ellipsePts;
        struct RampPts {
            float halfWidth = 0.0f;
            float minX = 0.0f, maxX = 0.0f, minZ = 0.0f, maxZ = 0.0f;
            std::vector<Vector2> pts;
        };
        std::vector<RampPts> ramps;
    };
    static thread_local HighwaySampleCache sCache;
    if (sCache.samples != samples || sCache.cx != cx || sCache.cz != cz ||
        sCache.rx != rx || sCache.rz != rz ||
        sCache.rampCount != highway.ramps.size()) {
        sCache.cx = cx;
        sCache.cz = cz;
        sCache.rx = rx;
        sCache.rz = rz;
        sCache.samples = samples;
        sCache.rampCount = highway.ramps.size();
        sCache.ellipsePts.resize(static_cast<size_t>(samples));
        const float step = 2.0f * PI / static_cast<float>(samples);
        for (int i = 0; i < samples; ++i) {
            const float theta = step * static_cast<float>(i);
            sCache.ellipsePts[static_cast<size_t>(i)] =
                Vector2{cx + rx * std::cos(theta), cz + rz * std::sin(theta)};
        }
        sCache.ramps.clear();
        sCache.ramps.reserve(highway.ramps.size());
        for (const HighwayRampSpec& ramp : highway.ramps) {
            HighwaySampleCache::RampPts rp;
            rp.halfWidth = ramp.width * 0.5f;
            rp.minX = 1e30f; rp.maxX = -1e30f;
            rp.minZ = 1e30f; rp.maxZ = -1e30f;
            const int steps = std::max(10, ramp.segments);
            rp.pts.reserve(static_cast<size_t>(steps + 1));
            for (int k = 0; k <= steps; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(steps);
                const HighwayRampPoint pt = sampleHighwayRamp(highway, ramp, t);
                rp.pts.push_back(Vector2{pt.x, pt.z});
                rp.minX = std::min(rp.minX, pt.x);
                rp.maxX = std::max(rp.maxX, pt.x);
                rp.minZ = std::min(rp.minZ, pt.z);
                rp.maxZ = std::max(rp.maxZ, pt.z);
            }
            sCache.ramps.push_back(std::move(rp));
        }
    }

    // 1. Check elliptical overhead 4-lane deck corridor (with analytical ellipse-band fast reject!).
    const float minAxis = std::max(1.0f, std::min(rx, rz));
    const float normX = (spec.position.x - cx) / std::max(1.0f, rx);
    const float normZ = (spec.position.z - cz) / std::max(1.0f, rz);
    const float normDistSq = normX * normX + normZ * normZ;
    const float bandPad = (deckClear + 8.0f) / minAxis;
    const float bandLo = std::max(0.0f, 1.0f - bandPad);
    const float bandHi = 1.0f + bandPad;
    if (normDistSq >= bandLo * bandLo && normDistSq <= bandHi * bandHi) {
        for (const Vector2& hp : sCache.ellipsePts) {
            const float dx = spec.position.x - hp.x;
            const float dz = spec.position.z - hp.y;
            if (dx * dx + dz * dz < deckClearSq) return true;
        }
    }

    // 1b. Check East-West central highway cross-branch corridor along z = cz.
    if (highway.hasCentralCrossBranch &&
        std::fabs(spec.position.x - cx) <= rx + bRad &&
        std::fabs(spec.position.z - cz) < highway.crossBranchWidth * 0.5f + bRad + margin) {
        return true;
    }

    // 1c. Check all outward diagonal highway spurs (SE, SW, NE, NW) & their
    //     curved trumpet merge zones where they meet the circular/oval highway.
    for (const HighwaySpurSpec& spur : highway.spurs) {
        const float vx = spur.end.x - spur.start.x;
        const float vz = spur.end.z - spur.start.z;
        const float lenSq = vx * vx + vz * vz;
        if (lenSq < 1e-4f) continue;
        const float len = std::sqrt(lenSq);
        const float proj = ((spec.position.x - spur.start.x) * vx +
                            (spec.position.z - spur.start.z) * vz) / len;
        const float clamped = std::clamp(proj, 0.0f, len);
        const float cxP = spur.start.x + (vx / len) * clamped;
        const float czP = spur.start.z + (vz / len) * clamped;
        const float dx = spec.position.x - cxP;
        const float dz = spec.position.z - czP;
        // Widen clearance smoothly near the curved corner merge flare at the oval ring.
        const float nearJunction =
            (proj >= -6.0f && proj <= highway.deckWidth * 0.5f + spur.flareRadius + 8.0f)
                ? (spur.flareRadius * 0.45f)
                : 0.0f;
        const float clear = spur.width * 0.5f + nearJunction + bRad + margin;
        if (dx * dx + dz * dz < clear * clear) return true;
    }

    // 2. Check all curved on/off ramp arcs using cached AABBs + sample tables.
    for (const auto& rp : sCache.ramps) {
        const float rampClear = rp.halfWidth + bRad + margin;
        if (spec.position.x + rampClear < rp.minX || spec.position.x - rampClear > rp.maxX ||
            spec.position.z + rampClear < rp.minZ || spec.position.z - rampClear > rp.maxZ) {
            continue;
        }
        const float rampClearSq = rampClear * rampClear;
        for (const Vector2& pt : rp.pts) {
            const float dx = spec.position.x - pt.x;
            const float dz = spec.position.z - pt.y;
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

        // Keep enlarged central circular plaza, shifted South basement ramp mouth,
        // North/South repair bays, NE highway ramp approach, and spawn sightlines clear.
        if (x * x + z * z < 108.0f * 108.0f) continue;
        if (z <= -88.0f && z >= -184.0f && std::fabs(x) <= 26.0f) continue;
        if (std::fabs(x - 28.0f) <= 24.0f &&
            (std::fabs(z - 128.0f) <= 24.0f || std::fabs(z + 130.0f) <= 24.0f)) {
            continue;
        }
        if (std::fabs(x + 84.0f) <= 18.0f && z >= -50.0f && z <= 70.0f) continue;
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
        if (layout.railway.enabled &&
            buildingIntersectsRaisedRailway(spec, layout.railway, 4.0f)) {
            continue;
        }
        if (buildingOverlapsRoads(spec, layout.roads, 3.2f, &layout.circularRoad)) continue;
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
    b.center = Vector3{0.0f, 0.0f, 27.0f};
    b.halfX = 100.0f;                 // 200u x 254u compact underground hall (z in [-100, +154])
    b.halfZ = 127.0f;                 // South wall zMin=-100 aligns flush with the basement blast doors!
    b.floorY = -24.0f;                // deep cavern (~23.2u clear headroom underground)
    b.ceilingY = -0.8f;
    b.rampTopZ = -166.0f;             // smooth street entrance south of the larger circular ring road
    b.rampBottomZ = -100.0f;          // 66u extended run -> ~20 deg smooth slope down to -24.0u
    b.rampX = 0.0f;
    b.rampHalfWidth = 8.5f;           // enlarged 17u-wide ramp carriageway
    b.hasGate = true;
    b.gateClearHeight = 16.5f;
    b.hasSideRoom = true;
    b.hasSmallRobotFactory = true;
    b.factorySpawnPos = Vector3{0.0f, b.floorY, 190.0f};
    b.sideRoomMinX = -40.0f;
    b.sideRoomMaxX = 40.0f;
    b.sideRoomMinZ = 154.0f;
    b.sideRoomMaxZ = 218.0f;
    b.sideDoorHalfW = 12.0f;          // 24u wide fortified archway into North side room
    b.hasAllySideRoom = true;
    b.allyFactoryPos = Vector3{136.0f, b.floorY, 114.0f};
    b.allyRoomMinX = 100.0f;
    b.allyRoomMaxX = 164.0f;
    b.allyRoomMinZ = 74.0f;
    b.allyRoomMaxZ = 154.0f;
    b.allyDoorCenterZ = 114.0f;
    b.allyDoorHalfW = 12.0f;
    b.hasStorageSideRoom = true;
    b.storageRoomMinX = -164.0f;
    b.storageRoomMaxX = -100.0f;
    b.storageRoomMinZ = 42.0f;
    b.storageRoomMaxZ = 130.0f;
    b.storageDoorCenterZ = 86.0f;
    b.storageDoorHalfW = 12.0f;
    b.hasCommandSideRoom = true;
    b.commandRoomMinX = 100.0f;
    b.commandRoomMaxX = 164.0f;
    b.commandRoomMinZ = -14.0f;
    b.commandRoomMaxZ = 66.0f;
    b.commandDoorCenterZ = 26.0f;
    b.commandDoorHalfW = 12.0f;
    b.commandConsolePos = Vector3{150.0f, b.floorY, 26.0f};
    b.hasMediumFactorySideRoom = true;
    b.mediumRoomMinX = 100.0f;
    b.mediumRoomMaxX = 180.0f;
    b.mediumRoomMinZ = -98.0f;
    b.mediumRoomMaxZ = -22.0f;
    b.mediumDoorCenterZ = -60.0f;
    b.mediumDoorHalfW = 14.0f;
    b.mediumFactoryPos = Vector3{146.0f, b.floorY, -60.0f};
    b.pillarSize = 2.6f;

    // Sparse concrete support pillars across the compact main hall (13 wide-spaced
    // pillars keeping wide open sightlines and clear corridors for the South blast
    // gate landing, west repair bay, and all five side-room archways).
    static constexpr float kPillarXs[4] = {-74.0f, -26.0f, 26.0f, 74.0f};
    static constexpr float kPillarZs[4] = {-54.0f, 0.0f, 54.0f, 114.0f};
    for (float px : kPillarXs) {
        for (float pz : kPillarZs) {
            // Keep the South blast gate landing corridor wide open.
            if (pz >= b.rampTopZ - 6.0f && pz <= b.rampBottomZ + 20.0f &&
                std::fabs(px - b.rampX) < 30.0f) {
                continue;
            }
            // Keep the west-side basement repair bay (-76, -36) and portals clear.
            if (px <= -58.0f && pz >= -72.0f && pz <= -14.0f) continue;
            // Keep the North, Storage, Ally, Command, and Medium Factory archway approaches clear.
            if (std::fabs(px) < 20.0f && pz > 110.0f) continue;
            if (px < -58.0f && std::fabs(pz - b.storageDoorCenterZ) < 24.0f) continue;
            if (px > 58.0f && std::fabs(pz - b.allyDoorCenterZ) < 24.0f) continue;
            if (px > 58.0f && std::fabs(pz - b.commandDoorCenterZ) < 24.0f) continue;
            if (px > 58.0f && std::fabs(pz - b.mediumDoorCenterZ) < 26.0f) continue;
            b.pillars.push_back(Vector3{px, 0.0f, pz});
        }
    }

    // 2 sparse support pillars inside each excavated 80u x 64u side room.
    b.sideRoomPillars = {
        Vector3{-26.0f, 0.0f, 186.0f},
        Vector3{ 26.0f, 0.0f, 186.0f},
    };
    b.allyRoomPillars = {
        Vector3{132.0f, 0.0f, 90.0f},
        Vector3{132.0f, 0.0f, 138.0f},
    };

    // Overhead industrial lights illuminating main hall, South ramp, and all side rooms.
    static constexpr float kLightXs[5] = {-76.0f, -38.0f, 0.0f, 38.0f, 76.0f};
    static constexpr float kLightZs[6] = {-72.0f, -32.0f, 8.0f, 48.0f, 88.0f, 128.0f};
    for (float lx : kLightXs) {
        for (float lz : kLightZs) {
            if (lz >= b.rampTopZ - 2.0f && lz <= b.rampBottomZ + 4.0f &&
                std::fabs(lx - b.rampX) <= b.rampHalfWidth + 4.0f) {
                continue;
            }
            b.lights.push_back(Vector3{lx, b.ceilingY - 0.35f, lz});
        }
    }
    // North side room & Player Small Robot Factory overhead ceiling strip lights.
    b.lights.push_back(Vector3{-18.0f, b.ceilingY - 0.35f, 186.0f});
    b.lights.push_back(Vector3{ 18.0f, b.ceilingY - 0.35f, 186.0f});
    b.lights.push_back(Vector3{  0.0f, b.ceilingY - 0.35f, 196.0f});
    // Ally side room & Ally Small Robot Factory overhead ceiling strip lights.
    b.lights.push_back(Vector3{132.0f, b.ceilingY - 0.35f, 96.0f});
    b.lights.push_back(Vector3{132.0f, b.ceilingY - 0.35f, 132.0f});
    b.lights.push_back(Vector3{142.0f, b.ceilingY - 0.35f, 114.0f});
    // West Storage Vault overhead lights illuminating both North & South rack walls.
    b.lights.push_back(Vector3{-120.0f, b.ceilingY - 0.35f, 86.0f});
    b.lights.push_back(Vector3{-146.0f, b.ceilingY - 0.35f, 86.0f});
    b.lights.push_back(Vector3{-132.0f, b.ceilingY - 0.35f, 112.0f});
    b.lights.push_back(Vector3{-132.0f, b.ceilingY - 0.35f, 60.0f});
    // East Command & Monitor Room overhead tactical ceiling lights.
    b.lights.push_back(Vector3{120.0f, b.ceilingY - 0.35f, 26.0f});
    b.lights.push_back(Vector3{146.0f, b.ceilingY - 0.35f, 26.0f});
    b.lights.push_back(Vector3{134.0f, b.ceilingY - 0.35f, 50.0f});
    b.lights.push_back(Vector3{134.0f, b.ceilingY - 0.35f, 2.0f});
    // South-East Allied Medium Robot Construction Room overhead industrial lights.
    b.lights.push_back(Vector3{122.0f, b.ceilingY - 0.35f, -60.0f});
    b.lights.push_back(Vector3{148.0f, b.ceilingY - 0.35f, -60.0f});
    b.lights.push_back(Vector3{166.0f, b.ceilingY - 0.35f, -60.0f});
    b.lights.push_back(Vector3{146.0f, b.ceilingY - 0.35f, -34.0f});
    b.lights.push_back(Vector3{146.0f, b.ceilingY - 0.35f, -86.0f});
    // South ramp approach beacons & wall-mounted descent sconce lights along the shifted trench.
    b.lights.push_back(Vector3{b.rampX - b.rampHalfWidth - 0.6f, 2.0f, b.rampTopZ - 0.5f});
    b.lights.push_back(Vector3{b.rampX + b.rampHalfWidth + 0.6f, 2.0f, b.rampTopZ - 0.5f});
    b.lights.push_back(Vector3{b.rampX - b.rampHalfWidth + 0.14f, -4.8f, b.rampTopZ + 20.0f});
    b.lights.push_back(Vector3{b.rampX + b.rampHalfWidth - 0.14f, -4.8f, b.rampTopZ + 20.0f});
    b.lights.push_back(Vector3{b.rampX - b.rampHalfWidth + 0.14f, -12.6f, b.rampTopZ + 44.0f});
    b.lights.push_back(Vector3{b.rampX + b.rampHalfWidth - 0.14f, -12.6f, b.rampTopZ + 44.0f});
    b.lights.push_back(Vector3{b.rampX - b.rampHalfWidth + 0.14f, -19.2f, b.rampBottomZ - 4.0f});
    b.lights.push_back(Vector3{b.rampX + b.rampHalfWidth - 0.14f, -19.2f, b.rampBottomZ - 4.0f});
    return b;
}

std::vector<RepairBaySpec> makeCityRepairBays(const BasementSpec& basement,
                                              bool initiallyDamaged) {
    return {
        RepairBaySpec{Vector3{34.0f, 0.0f, 128.0f}, PI * 0.5f, initiallyDamaged,
                      "North Repair Bay"},
        RepairBaySpec{Vector3{34.0f, 0.0f, -130.0f}, PI * 0.5f, initiallyDamaged,
                      "South Repair Bay"},
        // Basement Repair Bay starts fully repaired and operational for the player.
        RepairBaySpec{Vector3{-76.0f, basement.floorY, -36.0f}, 0.0f, /*initiallyDamaged=*/false,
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
                               if (std::fabs(b.position.x - bay.position.x) < 25.0f &&
                                   std::fabs(b.position.z - bay.position.z) < 22.0f) {
                                   return true;
                               }
                           }
                           return false;
                       }),
        buildings.end());
}

std::vector<HighwaySpurSpec> makeCornerHighwaySpurs(const HighwaySpec& spec,
                                                    float xEastMin, float xWestMax,
                                                    float zSouthMin, float zNorthMax) {
    // Four outward diagonal extensions from the oval highway:
    //   NW (+X, +Z), NE (-X, +Z), SE (-X, -Z), SW (+X, -Z)
    struct CornerDef {
        float ringAngle;
        float dirX;
        float dirZ;
    };
    constexpr float kInvSqrt2 = 0.70710678f;
    static constexpr CornerDef kCorners[4] = {
        {PI * 0.25f,  kInvSqrt2,  kInvSqrt2},  // NW (+X, +Z)
        {PI * 0.75f, -kInvSqrt2,  kInvSqrt2},  // NE (-X, +Z)
        {PI * 1.25f, -kInvSqrt2, -kInvSqrt2},  // SE (-X, -Z)
        {PI * 1.75f,  kInvSqrt2, -kInvSqrt2},  // SW (+X, -Z)
    };
    std::vector<HighwaySpurSpec> spurs;
    spurs.reserve(4);
    for (const CornerDef& c : kCorners) {
        HighwaySpurSpec s{};
        s.ringAngle = c.ringAngle;
        s.dirX = c.dirX;
        s.dirZ = c.dirZ;
        s.start = Vector3{
            spec.center.x + spec.radiusX * std::cos(c.ringAngle),
            0.0f,
            spec.center.z + spec.radiusZ * std::sin(c.ringAngle),
        };
        float tX = 1.0e30f;
        if (c.dirX > 1e-4f) tX = (xWestMax - s.start.x) / c.dirX;
        else if (c.dirX < -1e-4f) tX = (xEastMin - s.start.x) / c.dirX;
        float tZ = 1.0e30f;
        if (c.dirZ > 1e-4f) tZ = (zNorthMax - s.start.z) / c.dirZ;
        else if (c.dirZ < -1e-4f) tZ = (zSouthMin - s.start.z) / c.dirZ;
        const float tHit = std::max(48.0f, std::min(tX, tZ));
        s.end = Vector3{
            s.start.x + c.dirX * tHit,
            0.0f,
            s.start.z + c.dirZ * tHit,
        };
        s.width = 20.0f;
        s.flareRadius = std::min(28.0f, spec.radiusZ * 0.14f);
        s.collapsedEndLength = 34.0f;
        spurs.push_back(s);
    }
    return spurs;
}

HighwaySpec makeOvalHighwaySpec() {
    HighwaySpec spec;
    spec.center = Vector3{0.0f, 0.0f, 0.0f};
    spec.radiusX = 252.0f;
    spec.radiusZ = 160.0f;
    spec.deckWidth = 24.0f;   // 2x previous width -> full 4-lane highway
    spec.deckTop = 9.6f;
    spec.deckThickness = 1.0f;
    spec.railHeight = 1.05f;
    spec.railThickness = 0.8f;
    spec.pillarSize = 1.8f;
    spec.segmentCount = 96;
    spec.destroyedSegments = makeHighwayDestroyedSegments(spec.segmentCount);

    // Outer on/off ramps shifted slightly to 0.14*PI and 1.14*PI so all 4
    // diagonal corners (0.25*PI, 0.75*PI, 1.25*PI, 1.75*PI) stay completely
    // open for the NW/NE/SE/SW outward highway extensions and curved flares.
    spec.ramps = {
        HighwayRampSpec{PI * 0.14f, 1},
        HighwayRampSpec{PI * 1.14f, 1},
        HighwayRampSpec{PI * 0.75f, -1},
        HighwayRampSpec{PI * 1.75f, -1},
    };
    for (HighwayRampSpec& r : spec.ramps) {
        r.arcLength = 74.0f;
        r.curveSplitT = 0.80f;
    }
    spec.spurs = makeCornerHighwaySpurs(spec, -294.0f, 294.0f, -294.0f, 294.0f);
    return spec;
}

namespace {
void assignBuildingWallDebrisPiles(std::vector<BuildingSpec>& buildings) {
    // Select 20% of eligible general standing buildings to receive large banked
    // piles of wreckage rising up against an exterior wall to a random height
    // between the 1st and 3rd floor (1.0 .. 3.0 floors).
    int eligibleCount = 0;
    for (BuildingSpec& b : buildings) {
        if (b.isLandmark || b.decay == BuildingDecay::TotalRuin ||
            std::fabs(b.leanRoll) > 0.01f) {
            b.wallDebrisHeightFloors = 0.0f;
            continue;
        }
        ++eligibleCount;
        // Exact deterministic 20% rate across eligible general buildings
        // (hits on eligible #3, #8, #13, ... -> 20% of every 5-building group).
        if (((eligibleCount + 2) % 5) == 0) {
            const uint32_t s = hash32(static_cast<uint32_t>(b.seed) ^ 0x7A41D3u);
            b.wallDebrisHeightFloors = randFromSeed(s, 1.0f, 3.0f);
        } else {
            b.wallDebrisHeightFloors = 0.0f;
        }
    }
}
}  // namespace

CityLayout makeCityLayout() {
    CityLayout layout;

    // Build 4-lane highway, south E-W raised railway & road network FIRST so
    // every building respects all corridors and shifts cleanly out of the way.
    layout.highway = makeOvalHighwaySpec();
    layout.railway.enabled = true;
    layout.railway.z = -188.0f;
    layout.railway.xMin = -layout.arenaSize * 0.5f + 2.0f;
    layout.railway.xMax = layout.arenaSize * 0.5f - 2.0f;
    layout.railway.deckTop = 22.8f;
    layout.railway.deckBottom = 20.4f;
    layout.railway.width = 14.0f;
    layout.railway.pierSpacing = 44.0f;

    buildRoads(layout, /*withCentralPlaza=*/true);
    connectHighwayRampsToRoads(layout);

    // --- Single Expanded 6-story Central Complex at (0, 0, 0) ---
    int buildingIndex = 0;
    layout.centralTower = makeCentralTowerSpec();
    layout.buildings.reserve(160);

    // --- Inner & outer city blocks (shifted cleanly outward around larger ring road) --
    const float blockCenters[4][2] = {{-152.0f, -64.0f},
                                      { 152.0f, -64.0f},
                                      {-152.0f,  64.0f},
                                      { 152.0f,  64.0f}};
    for (int b = 0; b < 4; ++b) {
        addBlock(layout, blockCenters[b][0], blockCenters[b][1], b, buildingIndex,
                 &layout.highway, &layout.railway);
    }
    const float outerCenters[4][2] = {{-175.0f, -230.0f},
                                      {175.0f, -230.0f},
                                      {-175.0f, 230.0f},
                                      {175.0f, 230.0f}};
    for (int b = 0; b < 4; ++b) {
        addBlock(layout, outerCenters[b][0], outerCenters[b][1], 4 + b, buildingIndex,
                 &layout.highway, &layout.railway);
    }

    // --- Fill in open bands between inner blocks, outer blocks & perimeter ---
    addInfillBuildings(layout, buildingIndex, layout.highway, 0xA417u, 85);

    // --- No green grass patches (open terrain is brownish sand) --------------
    layout.grass.clear();

    // --- Smooth brownish sand dunes in remaining open pockets ----------------
    layout.hills = buildHills(layout.roads, layout.buildings, layout.arenaSize,
                              0x71D2u, 4);

    // --- Street props (one district group) -----------------------------------
    layout.props.push_back(
        buildDistrictProps(layout.roads, layout.buildings, Vector3{0.0f, 0.0f, 0.0f},
                           0xC1F0u, layout.arenaSize, layout.hills));

    // --- Futuristic half-destroyed sleek skyscrapers around larger circular plaza (<= 14 floors) -
    styleAndPopulateCentralSkyscrapers(layout, buildingIndex, layout.highway, 0xF711u,
                                       215.0f, 16);

    // --- Expanded central basement + 3 walk-through repair bays --------------
    layout.basement = makeCentralBasementSpec();
    layout.repairBays = makeCityRepairBays(layout.basement, /*initiallyDamaged=*/true);
    removeBuildingsNearRepairBays(layout.buildings, layout.repairBays);
    computeRailwayPierPositions(layout.railway, layout);

    // --- Spawns --------------------------------------------------------------
    // Duel spawns sit along the wide open North Cardinal Avenue just outside the
    // enlarged circular ring road, 66 m apart with an unobstructed sightline
    // inside the AI's 75 m sensor range so the duel engages immediately.
    layout.duelPlayerSpawn = Vector3{0.0f, 0.0f, 102.0f};
    layout.duelOpponentSpawn = Vector3{0.0f, 0.0f, 168.0f};
    layout.duelOpponentSpawn2 = Vector3{0.0f, 0.0f, 188.0f};
    layout.duelLargeSpawn1 = Vector3{145.0f, 0.0f, 0.0f};
    layout.duelLargeSpawn2 = Vector3{0.0f, 0.0f, 145.0f};

    static constexpr float kOffsets[7] = {24.0f, -24.0f, 40.0f, -40.0f,
                                          56.0f, -56.0f, 72.0f};
    for (float offset : kOffsets) {
        layout.teamSouthSpawns.push_back(Vector3{offset, 0.0f, -146.0f});
        layout.teamNorthSpawns.push_back(Vector3{offset, 0.0f, 146.0f});
    }

    layout.ffaSpawns = {
        Vector3{0.0f, 0.0f, -144.0f},   Vector3{105.0f, 0.0f, -105.0f},
        Vector3{145.0f, 0.0f, 0.0f},    Vector3{105.0f, 0.0f, 105.0f},
        Vector3{0.0f, 0.0f, 145.0f},    Vector3{-105.0f, 0.0f, 105.0f},
        Vector3{-145.0f, 0.0f, 0.0f},   Vector3{-105.0f, 0.0f, -105.0f},
    };

    layout.survivalPlayerSpawn = Vector3{0.0f, 0.0f, -88.0f};
    assignBuildingWallDebrisPiles(layout.buildings);

    return layout;
}

CityLayout makeSurvivalCityLayout(bool southBaseRuined) {
    CityLayout layout;
    layout.arenaSize = CityLayout::kSurvivalArenaSize;
    layout.northExtension = CityLayout::kSurvivalNorthExtension;
    layout.southExtension = CityLayout::kSurvivalSouthExtension;
    layout.eastExtension = CityLayout::kSurvivalEastExtension;
    layout.westExtension = CityLayout::kSurvivalWestExtension;

    // 1. Scaled 4-lane oval highway + South E-W raised railway + North Frontier
    //    canyon/bridge/mountains FIRST so every building respects all corridors.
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
    layout.northFrontier.enabled = true;
    layout.northFrontier.southRimZ = 632.0f;
    layout.northFrontier.northRimZ = 768.0f;
    layout.northFrontier.canyonFloorY = -42.0f;
    layout.northFrontier.bridgeHalfWidth = 14.0f;
    layout.northFrontier.mountainStartZ = 824.0f;
    layout.northFrontier.northLimitZ =
        layout.arenaSize * 0.5f + layout.northExtension;
    layout.northFrontier.tunnelPortalZ = 828.0f;
    layout.northFrontier.tunnelHalfWidth = 12.0f;
    layout.northFrontier.tunnelHeight = 18.0f;

    // Extend all 4 diagonal corner spurs (NW, NE, SE, SW):
    //   - SE & SW run to the outer map boundary walls with collapsed ends.
    //   - NW & NE extend NORTH across the deep North Frontier canyon via
    //     half-destroyed cable-stayed bridges with missing spans and continue
    //     into blocked-off mountain tunnels at z = tunnelPortalZ (828)!
    layout.highway.spurs = makeCornerHighwaySpurs(
        layout.highway,
        -layout.arenaSize * 0.5f - layout.eastExtension + 6.0f,
         layout.arenaSize * 0.5f + layout.westExtension - 6.0f,
        -layout.arenaSize * 0.5f - layout.southExtension + 6.0f,
         layout.northFrontier.tunnelPortalZ);
    for (HighwaySpurSpec& s : layout.highway.spurs) {
        if (s.dirZ > 0.1f) {
            s.crossesNorthCanyon = true;
            s.canyonSouthRimZ = layout.northFrontier.southRimZ;
            s.canyonNorthRimZ = layout.northFrontier.northRimZ;
            s.canyonFloorY = layout.northFrontier.canyonFloorY;
            NorthFrontierSpec::MountainTunnelSpec mt{};
            mt.portalPos = Vector3{s.end.x, layout.highway.deckTop, s.end.z};
            mt.yaw = std::atan2(s.dirX, s.dirZ);
            mt.halfWidth = s.width * 0.5f + 1.5f;
            mt.height = 16.5f;
            layout.northFrontier.highwayTunnels.push_back(mt);
        }
    }

    layout.railway.enabled = true;
    layout.railway.z = -265.0f;
    layout.railway.xMin = -layout.arenaSize * 0.5f - layout.eastExtension + 2.0f;
    layout.railway.xMax = layout.arenaSize * 0.5f + layout.westExtension - 2.0f;
    layout.railway.deckTop = 22.8f;
    layout.railway.deckBottom = 20.4f;
    layout.railway.width = 14.0f;
    layout.railway.pierSpacing = 48.0f;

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

    // 3. 4-lane central roundabout (r = 89.5u, halfW = 10u -> [79.5..99.5]) around
    //    the expanded Central Complex + 4-lane North & South Highways (halfW = 12u, 24u wide)
    //    + East/West avenues + twin 2-lane bypasses around the South basement ramp (z in [-166, -100]).
    layout.circularRoad = makeCentralCircularRoadSpec();
    const auto addRoad = [&](float cx, float cz, float hx, float hz) {
        CityRoad r;
        r.center = Vector3{cx, 0.02f, cz};
        r.half = Vector3{hx, 0.01f, hz};
        r.yaw = 0.0f;
        layout.roads.push_back(r);
    };
    addRoad(0.0f,   344.5f, 12.0f, 255.5f); // North 4-lane highway (+89 .. +600)
    addRoad(-344.5f,  0.0f, 255.5f, 8.0f);  // East cardinal avenue  (-89 .. -600)
    addRoad( 344.5f,  0.0f, 255.5f, 8.0f);  // West cardinal avenue  (+89 .. +600)
    // Split South (-Z) 4-lane highway into twin 2-lane bypasses around the South
    // basement ramp trench (z in [-166, -100], x in [-8.5, +8.5]).
    addRoad(-16.2f, -131.5f, 5.5f, 42.5f);  // East 2-lane bypass alongside South ramp (-174..-89)
    addRoad( 16.2f, -131.5f, 5.5f, 42.5f);  // West 2-lane bypass alongside South ramp (-174..-89)
    addRoad(  0.0f, -172.0f, 21.7f, 6.5f);  // South merge connector past ramp mouth
    addRoad(  0.0f, -170.0f, 8.5f, 4.0f);   // Paved entry apron flush with ramp mouth (-174..-166)
    addRoad(  0.0f, -386.0f, 12.0f, 214.0f);// South 4-lane highway from z=-172 to -600
    // Cross-street bridging the South highway skyscraper blocks at z = -502.
    addRoad(  0.0f, -502.0f, 86.0f, 6.0f);

    for (const float offsetZ : {-300.0f, 300.0f}) {
        for (const float offsetX : {-300.0f, 300.0f}) {
            const Vector3 offset{offsetX, 0.0f, offsetZ};
            for (CityRoad road : district.roads) {
                const float wx = road.center.x + offsetX;
                const float wz = road.center.z + offsetZ;
                if (road.half.x > 100.0f && std::fabs(wz) < 12.0f) continue;
                if (road.half.z > 100.0f && std::fabs(wx) < 16.0f) continue;
                road.center = Vector3Add(road.center, offset);
                // Trim east-west cross streets cleanly at the widened bypass lanes
                // around the shifted South basement ramp island [-12.0..+12.0] x [-180..-88].
                if (road.center.z + road.half.z > -180.0f &&
                    road.center.z - road.half.z < -88.0f) {
                    float xMin = road.center.x - road.half.x;
                    float xMax = road.center.x + road.half.x;
                    if (offsetX < 0.0f && xMax > -10.7f) {
                        xMax = -10.7f;
                    } else if (offsetX > 0.0f && xMin < 10.7f) {
                        xMin = 10.7f;
                    }
                    if (xMax - xMin < 2.0f) continue;
                    road.center.x = (xMin + xMax) * 0.5f;
                    road.half.x = (xMax - xMin) * 0.5f;
                }
                // Trim quadrant side streets flush into the 4-lane central roundabout
                // centerline (r = 89.5u) so side roads (x = +/-48, z = +/-48) connect cleanly!
                const float rConn = layout.circularRoad.radius;
                if (std::fabs(road.center.x) < rConn - 2.0f && road.half.z > road.half.x) {
                    float zMin = road.center.z - road.half.z;
                    float zMax = road.center.z + road.half.z;
                    const float ringCut = std::sqrt(std::max(0.0f, rConn * rConn - road.center.x * road.center.x));
                    if (offsetZ < 0.0f && zMax > -ringCut) zMax = -ringCut;
                    if (offsetZ > 0.0f && zMin <  ringCut) zMin =  ringCut;
                    if (zMax - zMin < 2.0f) continue;
                    road.center.z = (zMin + zMax) * 0.5f;
                    road.half.z = (zMax - zMin) * 0.5f;
                }
                if (std::fabs(road.center.z) < rConn - 2.0f && road.half.x > road.half.z) {
                    float xMin = road.center.x - road.half.x;
                    float xMax = road.center.x + road.half.x;
                    const float ringCut = std::sqrt(std::max(0.0f, rConn * rConn - road.center.z * road.center.z));
                    if (offsetX < 0.0f && xMax > -ringCut) xMax = -ringCut;
                    if (offsetX > 0.0f && xMin <  ringCut) xMin =  ringCut;
                    if (xMax - xMin < 2.0f) continue;
                    road.center.x = (xMin + xMax) * 0.5f;
                    road.half.x = (xMax - xMin) * 0.5f;
                }
                layout.roads.push_back(road);
            }
        }
    }
    // Connect every highway on/off ramp base cleanly onto the city road grid.
    connectHighwayRampsToRoads(layout);

    // 4. Single 6-story factory-height Central Landmark Tower at (0, 0, 0).
    layout.centralTower = makeCentralTowerSpec();
    layout.buildings.reserve(460);

    // 5. Place quadrant buildings, nudging any building overlapping the widened
    //    4-lane highway or south raised railway cleanly out of the way!
    int districtIndex = 0;
    for (const float offsetZ : {-300.0f, 300.0f}) {
        for (const float offsetX : {-300.0f, 300.0f}) {
            const Vector3 offset{offsetX, 0.0f, offsetZ};
            for (BuildingSpec building : district.buildings) {
                building.position = Vector3Add(building.position, offset);
                building.seed += districtIndex * 100003;
                if (!tryPlaceBuildingClear(building, layout, &layout.highway,
                                           &layout.railway, 4.0f, 2.5f, 2.5f)) {
                    continue;
                }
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

    // 6b. Make buildings around the 4-lane central roundabout futuristic
    //     half-destroyed sleek skyscrapers (<= 14 floors) and fill mid-map pockets!
    styleAndPopulateCentralSkyscrapers(layout, infillIdx, layout.highway, 0xF823u,
                                       245.0f, 26);
    addMidMapFuturisticRuins(layout, infillIdx, layout.highway, 0xF899u,
                             235.0f, 320.0f, 16);

    // 6c. Redesigned North & South 4-Lane Highway Skyscraper Corridors:
    //     - Dense blocks of 8-20 story intact & half-destroyed general buildings
    //       (kFloorHeight = 3.0u) flanking BOTH the North (+118..+290) and South
    //       (-576..-204) 4-lane highways (front-row x = +/-25.5 & 2nd-row x = +/-65)
    //     - Elevated architectural sky bridges spanning across the 4-lane highways
    //       between opposing front-row skyscrapers
    //     - One half-destroyed 20-story skyscraper on the South highway (z = -458)
    //       and one on the North highway (z = +238) leaning dramatically across all
    //       4 lanes and resting flush against a 20-story skyscraper on the opposite side!
    {
        // Clear random earlier buildings inside the dedicated North & South highway
        // skyscraper block footprints so the curated urban blocks align cleanly
        // without overlaps (keeping the Central Roundabout & Repair Bays untouched).
        const auto inHighwaySkyscraperStrip = [](float x, float z) {
            if (std::fabs(x) > 78.0f) return false;
            const bool inNorthStrip = (z >= 114.0f && z <= 296.0f);
            const bool inSouthUpper = (z >= -244.0f && z <= -198.0f);
            const bool inSouthMain  = (z >= -584.0f && z <= -350.0f);
            return inNorthStrip || inSouthUpper || inSouthMain;
        };
        layout.buildings.erase(
            std::remove_if(layout.buildings.begin(), layout.buildings.end(),
                           [&](const BuildingSpec& b) {
                               if (b.isLandmark) return false;
                               return inHighwaySkyscraperStrip(b.position.x, b.position.z);
                           }),
            layout.buildings.end());

        int corrSeedIdx = 0;
        const auto placeCorridorTower = [&](float x, float z, int floors, BuildingDecay decay,
                                            BuildingStyle style, BuildingShape shape,
                                            float scaleX, float scaleZ, float yaw,
                                            float leanRoll = 0.0f, int leanHinge = 4) -> bool {
            BuildingSpec spec;
            spec.position = Vector3{x, 0.0f, z};
            spec.yaw = yaw;
            spec.shape = shape;
            spec.variant = corrSeedIdx & 3;
            spec.seed = 71000 + corrSeedIdx * 977;
            spec.decay = decay;
            spec.style = style;
            spec.floorsOverride = floors;
            spec.footprintScaleX = scaleX;
            spec.footprintScaleZ = scaleZ;
            spec.floorHeight = kFloorHeight;  // exact general building floor height (3.0u)
            spec.leanRoll = leanRoll;
            spec.leanHingeFloor = leanHinge;
            ++corrSeedIdx;

            if (buildingOverlapsHighway(spec, layout.highway, 3.2f)) return false;
            if (layout.railway.enabled &&
                buildingIntersectsRaisedRailway(spec, layout.railway, 3.2f)) {
                return false;
            }
            if (buildingOverlapsRoads(spec, layout.roads, 2.4f, &layout.circularRoad)) {
                return false;
            }
            if (buildingOverlapsOthers(spec, layout.buildings, 2.2f)) return false;
            layout.buildings.push_back(spec);
            return true;
        };

        const auto addBridgeAcross = [&](float z, int floorLevel, float width, bool damaged,
                                         unsigned int seed) {
            SkyBridgeSpec br;
            const float deckY = 0.6f + static_cast<float>(floorLevel) * kFloorHeight;
            br.start = Vector3{-18.4f, deckY, z};
            br.end   = Vector3{ 18.4f, deckY, z};
            br.width = width;
            br.height = 4.2f;
            br.damaged = damaged;
            br.seed = seed;
            layout.skyBridges.push_back(br);
        };

        struct RowSpec {
            float z;
            int eastFloors;
            BuildingDecay eastDecay;
            int westFloors;
            BuildingDecay westDecay;
            int eastBackFloors;
            BuildingDecay eastBackDecay;
            int westBackFloors;
            BuildingDecay westBackDecay;
            bool skipWestFront;
        };

        // --- NORTH 4-LANE HIGHWAY SKYSCRAPER BLOCKS (z in [+130 .. +268]) ---
        // Leaning pair sits at z = +238 (West 20F half-destroyed tower leaning -X
        // across all 4 lanes up against the East 20F intact skyscraper!).
        const RowSpec northRows[] = {
            // Block 1 (between 4-lane roundabout and z=+190 cross-avenue)
            {130.0f, 12, BuildingDecay::Weathered,    0, BuildingDecay::None,
                     14, BuildingDecay::TopFloorLost, 10, BuildingDecay::Weathered, true},  // West slot keeps North Repair Bay clear
            {151.0f, 15, BuildingDecay::Weathered,   16, BuildingDecay::TopFloorLost,
                     11, BuildingDecay::Weathered,   17, BuildingDecay::TopHalfLost, false},
            {173.0f, 10, BuildingDecay::TopFloorLost, 13, BuildingDecay::Weathered,
                     18, BuildingDecay::Weathered,    9, BuildingDecay::Weathered, false},
            // Block 2 (between z=+190 cross-avenue and Oval Raised Highway at z=+300/+320)
            {212.0f, 17, BuildingDecay::Weathered,   15, BuildingDecay::Weathered,
                     14, BuildingDecay::TopFloorLost, 12, BuildingDecay::Weathered, false},
            // z = +238 handled explicitly below as the iconic North Leaning Tower pair!
            {268.0f, 14, BuildingDecay::TopFloorLost, 12, BuildingDecay::Weathered,
                     19, BuildingDecay::Weathered,   16, BuildingDecay::TopHalfLost, false},
        };

        // --- SOUTH 4-LANE HIGHWAY SKYSCRAPER BLOCKS (z in [-572 .. -212]) ---
        // Leaning pair sits at z = -458 (East 20F half-destroyed tower leaning +X
        // across all 4 lanes up against the West 20F intact skyscraper!).
        const RowSpec southRows[] = {
            // Block 1 (between South basement ramp merge z=-172 & Raised Railway z=-265)
            {-212.0f, 13, BuildingDecay::Weathered,   15, BuildingDecay::TopFloorLost,
                      11, BuildingDecay::Weathered,   16, BuildingDecay::TopHalfLost, false},
            {-234.0f, 10, BuildingDecay::TopFloorLost, 12, BuildingDecay::Weathered,
                      14, BuildingDecay::Weathered,    9, BuildingDecay::Weathered, false},
            // Block 2 (between Oval Raised Highway z=-320 & cross-avenue z=-410)
            {-362.0f, 16, BuildingDecay::Weathered,   14, BuildingDecay::TopFloorLost,
                      12, BuildingDecay::Weathered,   18, BuildingDecay::Weathered, false},
            {-388.0f, 18, BuildingDecay::Weathered,   17, BuildingDecay::Weathered,
                      15, BuildingDecay::TopFloorLost, 13, BuildingDecay::Weathered, false},
            // Block 3 (between cross-avenue z=-410 & cross-avenue z=-502)
            {-432.0f, 12, BuildingDecay::TopFloorLost, 15, BuildingDecay::Weathered,
                      19, BuildingDecay::Weathered,   11, BuildingDecay::Weathered, false},
            // z = -458 handled explicitly below as the iconic South Leaning Tower pair!
            {-484.0f, 16, BuildingDecay::TopFloorLost, 11, BuildingDecay::Weathered,
                      13, BuildingDecay::Weathered,   17, BuildingDecay::TopHalfLost, false},
            // Block 4 (between cross-avenue z=-502 & South Base Front Gate apron z=-585)
            {-524.0f, 15, BuildingDecay::Weathered,   18, BuildingDecay::TopFloorLost,
                      12, BuildingDecay::Weathered,   14, BuildingDecay::Weathered, false},
            {-550.0f, 13, BuildingDecay::TopFloorLost, 16, BuildingDecay::Weathered,
                      20, BuildingDecay::Weathered,   10, BuildingDecay::Weathered, false},
            {-572.0f,  8, BuildingDecay::Weathered,   10, BuildingDecay::TopFloorLost,
                      11, BuildingDecay::Weathered,    9, BuildingDecay::Weathered, false},
        };

        const auto styleForIdx = [](int idx) {
            const int m = idx % 3;
            return (m == 0) ? BuildingStyle::Futuristic
                            : ((m == 1) ? BuildingStyle::Hybrid : BuildingStyle::Classic);
        };
        const auto shapeForIdx = [](int idx) {
            const int m = idx % 4;
            if (m == 0) return BuildingShape::Square;
            if (m == 1) return BuildingShape::Octagon;
            if (m == 2) return BuildingShape::HalfSquareHalfOctagon;
            return BuildingShape::Square;
        };

        const auto emitRow = [&](const RowSpec& r, int idx) {
            const float sx = 1.12f + static_cast<float>(idx % 3) * 0.06f;
            const float sz = 1.10f + static_cast<float>((idx + 1) % 3) * 0.06f;
            // Front-row towers directly flanking the 4-lane highway (x = +/-25.5)
            placeCorridorTower(-25.5f, r.z, r.eastFloors, r.eastDecay,
                               styleForIdx(idx), shapeForIdx(idx), sx, sz, 0.0f);
            if (!r.skipWestFront && r.westFloors > 0) {
                placeCorridorTower(25.5f, r.z, r.westFloors, r.westDecay,
                                   styleForIdx(idx + 1), shapeForIdx(idx + 2), sx, sz, 0.0f);
            }
            // Second-row block towers across the +/-48 side avenues (x = +/-65.5)
            placeCorridorTower(-65.5f, r.z, r.eastBackFloors, r.eastBackDecay,
                               styleForIdx(idx + 2), shapeForIdx(idx + 1), 1.15f, 1.12f, 0.0f);
            placeCorridorTower(65.5f, r.z, r.westBackFloors, r.westBackDecay,
                               styleForIdx(idx + 1), shapeForIdx(idx + 3), 1.15f, 1.12f, 0.0f);
        };

        int rowCounter = 0;
        for (const RowSpec& r : northRows) emitRow(r, rowCounter++);
        for (const RowSpec& r : southRows) emitRow(r, rowCounter++);

        // --- ICONIC NORTH HIGHWAY LEANING SKYSCRAPER PAIR (z = +238) ---
        // West 20-story half-destroyed skyscraper leans -X (leanRoll = +0.876 rad)
        // across all 4 lanes of the North Highway and rests flush against the
        // towering 20-story East intact skyscraper!
        placeCorridorTower(-25.5f, 238.0f, 20, BuildingDecay::Weathered,
                           BuildingStyle::Futuristic, BuildingShape::Square,
                           1.25f, 1.25f, 0.0f, 0.0f, 4);
        placeCorridorTower( 25.0f, 238.0f, 20, BuildingDecay::TopFloorLost,
                           BuildingStyle::Hybrid, BuildingShape::Square,
                           1.15f, 1.15f, 0.0f, +0.876f, 4);
        placeCorridorTower(-65.5f, 238.0f, 16, BuildingDecay::TopHalfLost,
                           BuildingStyle::Classic, BuildingShape::Octagon, 1.15f, 1.15f, 0.0f);
        placeCorridorTower( 65.5f, 238.0f, 15, BuildingDecay::Weathered,
                           BuildingStyle::Futuristic, BuildingShape::Square, 1.15f, 1.15f, 0.0f);

        // --- ICONIC SOUTH HIGHWAY LEANING SKYSCRAPER PAIR (z = -458) ---
        // East 20-story half-destroyed skyscraper leans +X (leanRoll = -0.876 rad)
        // across all 4 lanes of the South Highway and rests flush against the
        // towering 20-story West intact skyscraper!
        placeCorridorTower(-25.0f, -458.0f, 20, BuildingDecay::TopFloorLost,
                           BuildingStyle::Hybrid, BuildingShape::Square,
                           1.15f, 1.15f, 0.0f, -0.876f, 4);
        placeCorridorTower( 25.5f, -458.0f, 20, BuildingDecay::Weathered,
                           BuildingStyle::Futuristic, BuildingShape::Square,
                           1.25f, 1.25f, 0.0f, 0.0f, 4);
        placeCorridorTower(-65.5f, -458.0f, 14, BuildingDecay::Weathered,
                           BuildingStyle::Futuristic, BuildingShape::Square, 1.15f, 1.15f, 0.0f);
        placeCorridorTower( 65.5f, -458.0f, 18, BuildingDecay::TopHalfLost,
                           BuildingStyle::Classic, BuildingShape::Octagon, 1.15f, 1.15f, 0.0f);

        // --- ARCHITECTURAL SKY BRIDGES CONNECTING OPPOSING HIGHWAY SKYSCRAPERS ---
        // North 4-lane highway sky bridges (all >= 24u high, clearing Small/Medium/Large mechs!)
        addBridgeAcross( 151.0f,  8, 7.6f, false, 0x5B01u);  // Floor 8 (y = 24.6u)
        addBridgeAcross( 212.0f, 11, 8.2f, false, 0x5B02u);  // Floor 11 (y = 33.6u)
        addBridgeAcross( 268.0f,  8, 7.2f, true,  0x5B03u);  // Floor 8 (y = 24.6u, battle-damaged)

        // South 4-lane highway sky bridges (including a double-decker pair at z = -388!)
        addBridgeAcross(-212.0f,  8, 7.6f, false, 0x5B04u);  // Floor 8 (y = 24.6u)
        addBridgeAcross(-388.0f, 10, 8.2f, false, 0x5B05u);  // Floor 10 (y = 30.6u)
        addBridgeAcross(-388.0f, 14, 7.0f, false, 0x5B06u);  // Floor 14 (y = 42.6u, upper twin span!)
        addBridgeAcross(-432.0f,  8, 7.2f, true,  0x5B07u);  // Floor 8 (y = 24.6u, battle-damaged)
        addBridgeAcross(-524.0f,  9, 7.8f, false, 0x5B08u);  // Floor 9 (y = 27.6u)

        infillIdx = static_cast<int>(layout.buildings.size());
    }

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
        // into the Front Gate, a rear perimeter tactical road behind the Rear Gate,
        // and the North Highway leading straight out of the North-facing fortified
        // exit gates across the canyon bridge to the blocked mountain tunnel!
        addRoad(0.0f, mb.center.z - mb.halfZ - 10.0f, 14.0f, 16.0f);
        addRoad(0.0f, mb.center.z + mb.halfZ + 11.0f, mb.halfX + 18.0f, 8.5f);
        if (layout.northFrontier.enabled) {
            const float northGateZ = mb.center.z + mb.halfZ;
            const float southRimZ = layout.northFrontier.southRimZ;
            const float northRimZ = layout.northFrontier.northRimZ;
            const float tunnelZ = layout.northFrontier.tunnelPortalZ;
            // Road from North Gate (+578) straight north to South Canyon Bridgehead (+632).
            addRoad(0.0f, (northGateZ + southRimZ) * 0.5f, 11.0f,
                    (southRimZ - northGateZ) * 0.5f + 2.0f);
            // Road from North Canyon Bridgehead (+768) straight north to Blocked Tunnel (+828).
            addRoad(0.0f, (northRimZ + tunnelZ) * 0.5f, 11.0f,
                    (tunnelZ - northRimZ) * 0.5f + 2.0f);
        }
    }

    // 9b2. Exact copy of the North Robot Base placed in the South map extension
    //      (320u x 220u walled compound spanning x in [-160, +160], z in [-830, -610],
    //      mirrored along Z so its Front Gate faces North toward South Central Avenue).
    //      In New Game (Survival) it is half-destroyed with no functioning buildings
    //      or turrets; in Skirmish (Team / FFA) it is fully functional.
    layout.southMilitaryBase = MilitaryBaseSpec{};
    layout.southMilitaryBase.enabled = true;
    layout.southMilitaryBase.center = Vector3{0.0f, 0.0f, -720.0f};
    layout.southMilitaryBase.mirrorZ = true;
    layout.southMilitaryBase.ruined = southBaseRuined;
    layout.southMilitaryBase.hasBasement = true;
    layout.southMilitaryBase.teamId = southBaseRuined ? 1 : 0;
    {
        const MilitaryBaseSpec& smb = layout.southMilitaryBase;
        // Approach road connecting South Central Avenue (-600) straight into
        // the South Base North-facing Front Gate (-610), plus rear perimeter road.
        addRoad(0.0f, smb.center.z + smb.halfZ + 10.0f, 14.0f, 16.0f);
        addRoad(0.0f, smb.center.z - smb.halfZ - 11.0f, smb.halfX + 18.0f, 8.5f);
    }

    // 9b3. Dedicated Robot Base Repair Bays:
    //      - North Robot Base: functional operational bay in the open West courtyard
    //        between Medium & Large Factories (x = +58, z = +462, portals facing Spine Road).
    //      - South Robot Base: broken/damaged bay in the matching South Base West courtyard
    //        (x = +58, z = -714, clear of factories, Crate #2 at x=+96, and rubble at x=+22).
    layout.repairBays.push_back(RepairBaySpec{
        Vector3{58.0f, 0.0f, 462.0f}, PI * 0.5f, /*initiallyDamaged=*/false,
        "North Base Repair Bay"});
    layout.repairBays.push_back(RepairBaySpec{
        Vector3{58.0f, 0.0f, -714.0f}, PI * 0.5f, /*initiallyDamaged=*/true,
        "South Base Repair Bay"});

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

    // 9d. East Cratered Wasteland Extension (600u past the East edge, x in [-1200, -600],
    //     z in [-600, +600]):
    //     - Small, medium, and Titan-deep (22.2u) traversable impact craters
    //     - Strictly NO craters underneath any extended railway support pier
    //     - Flanking roadways + half-destroyed lightless buildings along BOTH sides
    //       of the extended railway (x in [-1198, -600])
    //     - Destroyed roadways, half-destroyed lightless buildings, and dense debris
    //       covering the blasted terrain between craters
    //     - Titan Class robot relocated to the center of this wasteland (-900, 0, 0)
    {
        const float eastCityEdge = -layout.arenaSize * 0.5f;             // -600
        const float eastOuterEdge = eastCityEdge - layout.eastExtension; // -1200
        const float railZ = layout.railway.z;                            // -265
        const Vector3 titanCenter{eastCityEdge - layout.eastExtension * 0.5f, 0.0f, 0.0f};
        const Vector3 eastSr3NorthPad{-845.0f, 0.0f,  285.0f};
        const Vector3 eastSr3SouthPad{-845.0f, 0.0f, -410.0f};
        layout.survivalTitanSpawn = titanCenter;
        layout.survivalSR3EastNorthSpawn = eastSr3NorthPad;
        layout.survivalSR3EastSouthSpawn = eastSr3SouthPad;

        // 1. Place craters (Large = Titan class height 22.2u, Medium = 9.5..13.5u, Small = 4..6.5u).
        //    Strictly exclude the extended railway corridor (z around -265) so zero
        //    railway support piers ever stand over a crater, and preserve the Titan center pad.
        constexpr float kTitanDepth = 22.2f;
        const auto craterAllowed = [&](float cx, float cz, float radius, float minOverlapScale) {
            if (cx - radius * 1.26f < eastOuterEdge + 12.0f ||
                cx + radius * 1.26f > eastCityEdge - 10.0f) {
                return false;
            }
            if (cz - radius * 1.26f < -572.0f || cz + radius * 1.26f > 572.0f) {
                return false;
            }
            // Keep the railway corridor & flanking roads + piers completely flat & solid.
            if (std::fabs(cz - railZ) < radius * 1.28f + 40.0f) return false;
            // Keep the NE & SE diagonal highway spurs clear of craters so piers stand on solid ground.
            for (const HighwaySpurSpec& spur : layout.highway.spurs) {
                const float vx = spur.end.x - spur.start.x;
                const float vz = spur.end.z - spur.start.z;
                const float lenSq = vx * vx + vz * vz;
                if (lenSq < 1e-4f) continue;
                const float t = std::clamp(
                    ((cx - spur.start.x) * vx + (cz - spur.start.z) * vz) / lenSq,
                    0.0f, 1.0f);
                const float dx = cx - (spur.start.x + vx * t);
                const float dz = cz - (spur.start.z + vz * t);
                const float sc = radius * 1.24f + spur.width * 0.5f + 12.0f;
                if (dx * dx + dz * dz < sc * sc) return false;
            }
            // Keep Titan central wasteland spawn pad & 2 East SR3 patrol pads level and unobstructed.
            for (const Vector3& pad : {titanCenter, eastSr3NorthPad, eastSr3SouthPad}) {
                const float tdx = cx - pad.x;
                const float tdz = cz - pad.z;
                const float tClear = radius * 1.26f + 24.0f;
                if (tdx * tdx + tdz * tdz < tClear * tClear) return false;
            }
            for (const CraterSpec& other : layout.craters) {
                const float dx = cx - other.position.x;
                const float dz = cz - other.position.z;
                const float minD = (radius + other.radius) * minOverlapScale;
                if (dx * dx + dz * dz < minD * minD) return false;
            }
            return true;
        };

        // 7 hand-anchored Titan-depth Large Craters framing the wasteland & central Titan arena.
        struct LargeAnchor { float x, z, r; };
        const LargeAnchor largeAnchors[] = {
            {-900.0f,  122.0f, 64.0f},  // dramatic Titan-deep basin just north of Titan center
            {-748.0f,  218.0f, 66.0f},
            {-1055.0f, 205.0f, 68.0f},
            {-895.0f,  428.0f, 66.0f},
            {-745.0f,  -88.0f, 62.0f},  // north of railway corridor with wide flat clearance
            {-1055.0f, -86.0f, 64.0f},
            {-898.0f, -455.0f, 68.0f},  // south of railway corridor
        };
        for (const LargeAnchor& a : largeAnchors) {
            if (craterAllowed(a.x, a.z, a.r, 1.02f)) {
                layout.craters.push_back(
                    CraterSpec{Vector3{a.x, 0.0f, a.z}, a.r, kTitanDepth, 2.4f});
            }
        }

        // 13 Medium Craters (depth 9.5..13.5u, radius 30..36u) scattered between large basins.
        int medPlaced = 0;
        for (int attempt = 0; attempt < 260 && medPlaced < 13; ++attempt) {
            const uint32_t s = hash32(0xE47A100u + static_cast<uint32_t>(attempt) * 7919u);
            const float cx = randFromSeed(s ^ 0x11u, eastOuterEdge + 58.0f, eastCityEdge - 52.0f);
            const float cz = randFromSeed(s ^ 0x22u, -530.0f, 530.0f);
            const float r = randFromSeed(s ^ 0x33u, 30.0f, 36.0f);
            const float d = randFromSeed(s ^ 0x44u, 9.5f, 13.5f);
            if (!craterAllowed(cx, cz, r, 1.05f)) continue;
            layout.craters.push_back(CraterSpec{Vector3{cx, 0.0f, cz}, r, d, 1.55f});
            ++medPlaced;
        }

        // 24 Small Craters (depth 4.0..6.5u, radius 14..20u) peppering open gaps.
        int smallPlaced = 0;
        for (int attempt = 0; attempt < 420 && smallPlaced < 24; ++attempt) {
            const uint32_t s = hash32(0xE47B200u + static_cast<uint32_t>(attempt) * 6151u);
            const float cx = randFromSeed(s ^ 0x11u, eastOuterEdge + 36.0f, eastCityEdge - 32.0f);
            const float cz = randFromSeed(s ^ 0x22u, -552.0f, 552.0f);
            const float r = randFromSeed(s ^ 0x33u, 14.0f, 20.0f);
            const float d = randFromSeed(s ^ 0x44u, 4.0f, 6.5f);
            if (!craterAllowed(cx, cz, r, 1.06f)) continue;
            layout.craters.push_back(CraterSpec{Vector3{cx, 0.0f, cz}, r, d, 0.95f});
            ++smallPlaced;
        }

        const auto pointInAnyCrater = [&](float x, float z, float pad) {
            for (const CraterSpec& c : layout.craters) {
                const float r = c.radius * 1.24f + pad;
                const float dx = x - c.position.x;
                const float dz = z - c.position.z;
                if (dx * dx + dz * dz < r * r) return true;
            }
            return false;
        };

        // 2. Flanking roads running along BOTH sides of the extended railway
        //    (z = railZ + 22 = -243 and z = railZ - 22 = -287) + destroyed roadways
        //    winding between craters across the East Wasteland!
        const auto addBrokenRoadX = [&](float zCenter, float halfW, float xStart, float xEnd,
                                        uint32_t seedBase, bool keepIntactAlongRail) {
            constexpr float kStep = 14.0f;
            float runStart = 0.0f;
            bool inRun = false;
            int segIdx = 0;
            for (float x = xStart; x < xEnd; x += kStep, ++segIdx) {
                const float xm = std::min(xEnd, x + kStep * 0.5f);
                const uint32_t rs = hash32(seedBase + static_cast<uint32_t>(segIdx) * 97u);
                const bool craterCut = pointInAnyCrater(xm, zCenter, halfW + 4.0f);
                const bool blastGap = keepIntactAlongRail
                                          ? (randFromSeed(rs, 0.0f, 1.0f) < 0.08f)
                                          : (randFromSeed(rs, 0.0f, 1.0f) < 0.30f);
                const bool ok = !craterCut && !blastGap;
                if (ok && !inRun) {
                    runStart = x;
                    inRun = true;
                } else if (!ok && inRun) {
                    const float len = x - runStart;
                    if (len >= 12.0f) {
                        addRoad((runStart + x) * 0.5f, zCenter, len * 0.5f, halfW);
                    }
                    inRun = false;
                }
            }
            if (inRun && xEnd - runStart >= 12.0f) {
                addRoad((runStart + xEnd) * 0.5f, zCenter, (xEnd - runStart) * 0.5f, halfW);
            }
        };

        const auto addBrokenRoadZ = [&](float xCenter, float halfW, float zStart, float zEnd,
                                        uint32_t seedBase) {
            constexpr float kStep = 14.0f;
            float runStart = 0.0f;
            bool inRun = false;
            int segIdx = 0;
            for (float z = zStart; z < zEnd; z += kStep, ++segIdx) {
                const float zm = std::min(zEnd, z + kStep * 0.5f);
                const uint32_t rs = hash32(seedBase + static_cast<uint32_t>(segIdx) * 131u);
                const bool craterCut = pointInAnyCrater(xCenter, zm, halfW + 4.0f);
                const bool blastGap = randFromSeed(rs, 0.0f, 1.0f) < 0.32f;
                const bool ok = !craterCut && !blastGap;
                if (ok && !inRun) {
                    runStart = z;
                    inRun = true;
                } else if (!ok && inRun) {
                    const float len = z - runStart;
                    if (len >= 12.0f) {
                        addRoad(xCenter, (runStart + z) * 0.5f, halfW, len * 0.5f);
                    }
                    inRun = false;
                }
            }
            if (inRun && zEnd - runStart >= 12.0f) {
                addRoad(xCenter, (runStart + zEnd) * 0.5f, halfW, (zEnd - runStart) * 0.5f);
            }
        };

        // Roads flanking BOTH sides of the extended railway viaduct (z = -243 & z = -287).
        addBrokenRoadX(railZ + 22.0f, 5.2f, eastOuterEdge + 12.0f, eastCityEdge + 4.0f, 0xA101u, true);
        addBrokenRoadX(railZ - 22.0f, 5.2f, eastOuterEdge + 12.0f, eastCityEdge + 4.0f, 0xA102u, true);
        // Destroyed roadways crisscrossing between craters across the East Wasteland.
        addBrokenRoadX(   0.0f, 6.2f, eastOuterEdge + 14.0f, eastCityEdge + 4.0f, 0xA103u, false);
        addBrokenRoadX( 295.0f, 5.2f, eastOuterEdge + 18.0f, eastCityEdge - 4.0f, 0xA104u, false);
        addBrokenRoadX( 490.0f, 5.0f, eastOuterEdge + 18.0f, eastCityEdge - 4.0f, 0xA105u, false);
        addBrokenRoadX(-155.0f, 5.0f, eastOuterEdge + 18.0f, eastCityEdge - 4.0f, 0xA106u, false);
        addBrokenRoadX(-365.0f, 5.2f, eastOuterEdge + 18.0f, eastCityEdge - 4.0f, 0xA107u, false);
        addBrokenRoadX(-520.0f, 5.0f, eastOuterEdge + 18.0f, eastCityEdge - 4.0f, 0xA108u, false);
        addBrokenRoadZ( -665.0f, 5.2f, -560.0f, 560.0f, 0xA201u);
        addBrokenRoadZ( -825.0f, 5.2f, -560.0f, 560.0f, 0xA202u);
        addBrokenRoadZ( -975.0f, 5.2f, -560.0f, 560.0f, 0xA203u);
        addBrokenRoadZ(-1125.0f, 5.2f, -560.0f, 560.0f, 0xA204u);

        // 3. Half-destroyed buildings with NO LIGHTS along BOTH sides of the extended
        //    railway AND in the flat pockets in-between craters!
        static constexpr float kRuinsYaws[4] = {0.0f, PI * 0.5f, PI, -PI * 0.5f};
        int ruinIdx = static_cast<int>(layout.buildings.size());
        const auto tryAddWastelandRuin = [&](float x, float z, uint32_t s, bool railRow) {
            if (x < eastOuterEdge + 22.0f || x > eastCityEdge - 20.0f) return false;
            if (z < -560.0f || z > 560.0f) return false;
            for (const Vector3& pad : {titanCenter, eastSr3NorthPad, eastSr3SouthPad}) {
                const float tdx = x - pad.x;
                const float tdz = z - pad.z;
                if (tdx * tdx + tdz * tdz < 34.0f * 34.0f) return false;
            }
            BuildingSpec spec;
            spec.position = Vector3{x, 0.0f, z};
            int variant = 0;
            spec.shape = shapeForCode(static_cast<int>(s >> 3), variant);
            spec.variant = variant;
            spec.yaw = railRow ? ((z > railZ) ? PI : 0.0f) : kRuinsYaws[(s >> 7) & 3u];
            spec.seed = 80000 + ruinIdx * 53;
            const uint32_t dRoll = hash32(s ^ 0x55u) % 10u;
            spec.decay = (dRoll < 5u)
                             ? BuildingDecay::TopHalfLost
                             : (dRoll < 8u ? BuildingDecay::TopFloorLost
                                           : BuildingDecay::TotalRuin);
            spec.style = ((s & 3u) == 0u) ? BuildingStyle::Hybrid : BuildingStyle::Classic;
            spec.floorsOverride = railRow
                                      ? (3 + static_cast<int>((s >> 11) % 4u))  // 3..6 floors
                                      : (3 + static_cast<int>((s >> 11) % 5u)); // 3..7 floors
            spec.noLights = true;  // Strictly dark ruined wasteland buildings!

            const float bRad = buildingFootprintRadius(spec);
            if (pointInAnyCrater(x, z, bRad + 5.0f)) return false;
            if (buildingOverlapsHighway(spec, layout.highway, 4.5f)) return false;
            if (layout.railway.enabled &&
                std::fabs(z - railZ) < layout.railway.width * 0.5f + bRad + 16.0f) {
                return false;
            }
            if (buildingOverlapsRoads(spec, layout.roads, 2.8f, nullptr)) return false;
            if (buildingOverlapsOthers(spec, layout.buildings, 5.5f)) return false;

            layout.buildings.push_back(spec);
            ++ruinIdx;
            return true;
        };

        // Dedicated rows of half-destroyed lightless buildings lining BOTH sides of
        // the extended railway roads (north side z ~ -217, south side z ~ -313).
        int railRowIdx = 0;
        for (float rx = eastOuterEdge + 36.0f; rx <= eastCityEdge - 32.0f; rx += 32.0f, ++railRowIdx) {
            for (const float side : {-1.0f, 1.0f}) {
                const uint32_t rs = hash32(0xE8100u + static_cast<uint32_t>(railRowIdx) * 313u +
                                           (side > 0.0f ? 19u : 73u));
                const float jx = randFromSeed(rs ^ 0x1u, -5.0f, 5.0f);
                const float rz = railZ + side * randFromSeed(rs ^ 0x2u, 42.0f, 48.0f);
                tryAddWastelandRuin(rx + jx, rz, rs, /*railRow=*/true);
            }
        }

        // Half-destroyed lightless buildings scattered across the flat pockets in-between craters.
        int ruinAdded = 0;
        for (float gz = -548.0f; gz <= 548.0f && ruinAdded < 72; gz += 34.0f) {
            for (float gx = eastOuterEdge + 30.0f; gx <= eastCityEdge - 28.0f && ruinAdded < 72;
                 gx += 34.0f) {
                const uint32_t s = hash32(
                    0xE8200u ^ static_cast<uint32_t>(std::lround(gx + 3000.0f) * 89) ^
                    static_cast<uint32_t>(std::lround(gz + 3000.0f) * 991));
                if (randFromSeed(s, 0.0f, 1.0f) > 0.65f) continue;
                const float x = gx + randFromSeed(s ^ 0x11u, -9.0f, 9.0f);
                const float z = gz + randFromSeed(s ^ 0x22u, -9.0f, 9.0f);
                if (tryAddWastelandRuin(x, z, s, /*railRow=*/false)) {
                    ++ruinAdded;
                }
            }
        }

        // 4. Dense wasteland debris props (rubble rocks, shattered barriers, wrecked
        //    vehicles, dead trees, battered containers) covering the ground in-between craters.
        std::vector<PropSpec> wasteProps;
        wasteProps.reserve(260);
        const auto propBlocked = [&](float px, float pz, float rad) {
            // Keep deep crater bowls clear so debris rests solidly on ground / rims.
            for (const CraterSpec& c : layout.craters) {
                const float dx = px - c.position.x;
                const float dz = pz - c.position.z;
                const float r = c.radius * 1.18f + rad;
                if (dx * dx + dz * dz < r * r) return true;
            }
            for (const Vector3& pad : {titanCenter, eastSr3NorthPad, eastSr3SouthPad}) {
                const float tdx = px - pad.x;
                const float tdz = pz - pad.z;
                if (tdx * tdx + tdz * tdz < 26.0f * 26.0f) return true;
            }
            if (std::fabs(pz - railZ) < 12.0f) return true;  // keep railway pier strip clean
            for (const BuildingSpec& b : layout.buildings) {
                if (b.position.x > eastCityEdge + 20.0f) continue;
                const float br = buildingFootprintRadius(b) + rad + 1.8f;
                const float dx = px - b.position.x;
                const float dz = pz - b.position.z;
                if (dx * dx + dz * dz < br * br) return true;
            }
            return false;
        };

        for (int attempt = 0; attempt < 900 && wasteProps.size() < 240; ++attempt) {
            const uint32_t s = hash32(0xE9300u + static_cast<uint32_t>(attempt) * 104729u);
            const float px = randFromSeed(s ^ 0x1u, eastOuterEdge + 18.0f, eastCityEdge - 14.0f);
            const float pz = randFromSeed(s ^ 0x2u, -572.0f, 572.0f);
            const uint32_t roll = hash32(s ^ 0x3u) % 100u;
            PropSpec prop;
            prop.position = Vector3{px, 0.0f, pz};
            prop.yaw = randFromSeed(s ^ 0x4u, 0.0f, 2.0f * PI);
            prop.seed = s;
            float rad = 2.6f;
            if (roll < 36u) {
                prop.kind = PropSpec::Kind::Rock;
                prop.scale = randFromSeed(s ^ 0x5u, 0.9f, 2.3f);
                prop.pitch = randFromSeed(s ^ 0x6u, -0.25f, 0.25f);
                prop.roll = randFromSeed(s ^ 0x7u, -0.25f, 0.25f);
                rad = 2.4f * prop.scale;
            } else if (roll < 58u) {
                prop.kind = PropSpec::Kind::Barrier;
                prop.scale = randFromSeed(s ^ 0x5u, 0.9f, 1.45f);
                prop.pitch = randFromSeed(s ^ 0x6u, -0.18f, 0.18f);
                rad = 2.5f;
            } else if (roll < 74u) {
                prop.kind = PropSpec::Kind::CarWreck;
                prop.scale = randFromSeed(s ^ 0x5u, 0.95f, 1.25f);
                prop.roll = randFromSeed(s ^ 0x6u, -0.22f, 0.22f);
                rad = 3.2f;
            } else if (roll < 86u) {
                prop.kind = PropSpec::Kind::DeadTree;
                prop.scale = randFromSeed(s ^ 0x5u, 0.85f, 1.45f);
                rad = 2.2f;
            } else if (roll < 94u) {
                prop.kind = PropSpec::Kind::Container;
                prop.scale = randFromSeed(s ^ 0x5u, 0.9f, 1.15f);
                rad = 4.2f;
            } else {
                prop.kind = PropSpec::Kind::Crater;
                prop.scale = randFromSeed(s ^ 0x5u, 1.2f, 2.4f);
                rad = 3.5f;
            }
            if (propBlocked(px, pz, rad)) continue;
            wasteProps.push_back(prop);
        }
        if (!wasteProps.empty()) {
            layout.props.push_back(std::move(wasteProps));
        }
    }

    // 9d1. West Cratered Wasteland Extension (600u past the West edge, x in [+600, +1200],
    //      z in [-600, +600]):
    //      - Mirrors the blasted East Wasteland: small, medium, and Titan-deep (22.2u) craters
    //      - Strictly NO craters underneath any extended railway support pier (z = -265)
    //      - Flanking roadways + half-destroyed lightless buildings along BOTH sides of the
    //        extended railway (x in [+600, +1198]) and in flat pockets between craters
    //      - Dense battlefield debris + 2 Large patrol sectors (North & South of the West Wasteland)
    if (layout.westExtension > 1.0f) {
        const float westCityEdge = layout.arenaSize * 0.5f;              // +600
        const float westOuterEdge = westCityEdge + layout.westExtension; // +1200
        const float railZ = layout.railway.z;                            // -265
        const Vector3 northPatrolPad{westCityEdge + layout.westExtension * 0.5f, 0.0f, 295.0f};
        const Vector3 southPatrolPad{westCityEdge + layout.westExtension * 0.5f, 0.0f, -430.0f};
        const Vector3 westSr3Pad{westCityEdge + layout.westExtension * 0.5f - 5.0f, 0.0f, -45.0f};
        layout.survivalLargeWestWastelandNorthSpawn = northPatrolPad;
        layout.survivalLargeWestWastelandSouthSpawn = southPatrolPad;
        layout.survivalSR3WestSpawn = westSr3Pad;

        constexpr float kTitanDepth = 22.2f;
        const auto westCraterAllowed = [&](float cx, float cz, float radius, float minOverlapScale) {
            if (cx - radius * 1.26f < westCityEdge + 10.0f ||
                cx + radius * 1.26f > westOuterEdge - 12.0f) {
                return false;
            }
            if (cz - radius * 1.26f < -572.0f || cz + radius * 1.26f > 572.0f) {
                return false;
            }
            // Keep the extended railway corridor & flanking roads + piers completely flat & solid.
            if (std::fabs(cz - railZ) < radius * 1.28f + 40.0f) return false;
            // Keep NW & SW diagonal highway spurs clear of craters so piers stand on solid ground.
            for (const HighwaySpurSpec& spur : layout.highway.spurs) {
                const float vx = spur.end.x - spur.start.x;
                const float vz = spur.end.z - spur.start.z;
                const float lenSq = vx * vx + vz * vz;
                if (lenSq < 1e-4f) continue;
                const float t = std::clamp(
                    ((cx - spur.start.x) * vx + (cz - spur.start.z) * vz) / lenSq,
                    0.0f, 1.0f);
                const float dx = cx - (spur.start.x + vx * t);
                const float dz = cz - (spur.start.z + vz * t);
                const float sc = radius * 1.24f + spur.width * 0.5f + 12.0f;
                if (dx * dx + dz * dz < sc * sc) return false;
            }
            // Keep West Wasteland Large & SR3 patrol spawn pads level and unobstructed.
            for (const Vector3& pad : {northPatrolPad, southPatrolPad, westSr3Pad}) {
                const float pdx = cx - pad.x;
                const float pdz = cz - pad.z;
                const float pClear = radius * 1.26f + 24.0f;
                if (pdx * pdx + pdz * pdz < pClear * pClear) return false;
            }
            for (const CraterSpec& other : layout.craters) {
                const float dx = cx - other.position.x;
                const float dz = cz - other.position.z;
                const float minD = (radius + other.radius) * minOverlapScale;
                if (dx * dx + dz * dz < minD * minD) return false;
            }
            return true;
        };

        // 7 hand-anchored Titan-depth Large Craters across the West Cratered Wasteland.
        struct WestLargeAnchor { float x, z, r; };
        const WestLargeAnchor westLargeAnchors[] = {
            { 895.0f,   88.0f, 64.0f},
            { 748.0f,  238.0f, 66.0f},
            {1056.0f,  220.0f, 68.0f},
            { 902.0f,  462.0f, 64.0f},
            { 748.0f,  -92.0f, 62.0f},  // north of railway corridor with wide flat clearance
            {1054.0f,  -88.0f, 64.0f},
            { 758.0f, -462.0f, 66.0f},  // south of railway corridor
        };
        for (const WestLargeAnchor& a : westLargeAnchors) {
            if (westCraterAllowed(a.x, a.z, a.r, 1.02f)) {
                layout.craters.push_back(
                    CraterSpec{Vector3{a.x, 0.0f, a.z}, a.r, kTitanDepth, 2.4f});
            }
        }

        // 13 Medium Craters (depth 9.5..13.5u, radius 30..36u) scattered between large basins.
        int medPlaced = 0;
        for (int attempt = 0; attempt < 260 && medPlaced < 13; ++attempt) {
            const uint32_t s = hash32(0xF47A100u + static_cast<uint32_t>(attempt) * 7919u);
            const float cx = randFromSeed(s ^ 0x11u, westCityEdge + 52.0f, westOuterEdge - 58.0f);
            const float cz = randFromSeed(s ^ 0x22u, -530.0f, 530.0f);
            const float r = randFromSeed(s ^ 0x33u, 30.0f, 36.0f);
            const float d = randFromSeed(s ^ 0x44u, 9.5f, 13.5f);
            if (!westCraterAllowed(cx, cz, r, 1.05f)) continue;
            layout.craters.push_back(CraterSpec{Vector3{cx, 0.0f, cz}, r, d, 1.55f});
            ++medPlaced;
        }

        // 24 Small Craters (depth 4.0..6.5u, radius 14..20u) peppering open gaps.
        int smallPlaced = 0;
        for (int attempt = 0; attempt < 420 && smallPlaced < 24; ++attempt) {
            const uint32_t s = hash32(0xF47B200u + static_cast<uint32_t>(attempt) * 6151u);
            const float cx = randFromSeed(s ^ 0x11u, westCityEdge + 32.0f, westOuterEdge - 36.0f);
            const float cz = randFromSeed(s ^ 0x22u, -552.0f, 552.0f);
            const float r = randFromSeed(s ^ 0x33u, 14.0f, 20.0f);
            const float d = randFromSeed(s ^ 0x44u, 4.0f, 6.5f);
            if (!westCraterAllowed(cx, cz, r, 1.06f)) continue;
            layout.craters.push_back(CraterSpec{Vector3{cx, 0.0f, cz}, r, d, 0.95f});
            ++smallPlaced;
        }

        const auto pointInAnyWestCrater = [&](float x, float z, float pad) {
            for (const CraterSpec& c : layout.craters) {
                if (c.position.x < westCityEdge - 90.0f) continue;
                const float r = c.radius * 1.24f + pad;
                const float dx = x - c.position.x;
                const float dz = z - c.position.z;
                if (dx * dx + dz * dz < r * r) return true;
            }
            return false;
        };

        // 2. Flanking roads running along BOTH sides of the extended railway
        //    (z = railZ + 22 = -243 and z = railZ - 22 = -287) + destroyed roadways
        //    winding between craters across the West Wasteland!
        const auto addWestBrokenRoadX = [&](float zCenter, float halfW, float xStart, float xEnd,
                                            uint32_t seedBase, bool keepIntactAlongRail) {
            constexpr float kStep = 14.0f;
            float runStart = 0.0f;
            bool inRun = false;
            int segIdx = 0;
            for (float x = xStart; x < xEnd; x += kStep, ++segIdx) {
                const float xm = std::min(xEnd, x + kStep * 0.5f);
                const uint32_t rs = hash32(seedBase + static_cast<uint32_t>(segIdx) * 97u);
                const bool craterCut = pointInAnyWestCrater(xm, zCenter, halfW + 4.0f);
                const bool blastGap = keepIntactAlongRail
                                          ? (randFromSeed(rs, 0.0f, 1.0f) < 0.08f)
                                          : (randFromSeed(rs, 0.0f, 1.0f) < 0.30f);
                const bool ok = !craterCut && !blastGap;
                if (ok && !inRun) {
                    runStart = x;
                    inRun = true;
                } else if (!ok && inRun) {
                    const float len = x - runStart;
                    if (len >= 12.0f) {
                        addRoad((runStart + x) * 0.5f, zCenter, len * 0.5f, halfW);
                    }
                    inRun = false;
                }
            }
            if (inRun && xEnd - runStart >= 12.0f) {
                addRoad((runStart + xEnd) * 0.5f, zCenter, (xEnd - runStart) * 0.5f, halfW);
            }
        };

        const auto addWestBrokenRoadZ = [&](float xCenter, float halfW, float zStart, float zEnd,
                                            uint32_t seedBase) {
            constexpr float kStep = 14.0f;
            float runStart = 0.0f;
            bool inRun = false;
            int segIdx = 0;
            for (float z = zStart; z < zEnd; z += kStep, ++segIdx) {
                const float zm = std::min(zEnd, z + kStep * 0.5f);
                const uint32_t rs = hash32(seedBase + static_cast<uint32_t>(segIdx) * 131u);
                const bool craterCut = pointInAnyWestCrater(xCenter, zm, halfW + 4.0f);
                const bool blastGap = randFromSeed(rs, 0.0f, 1.0f) < 0.32f;
                const bool ok = !craterCut && !blastGap;
                if (ok && !inRun) {
                    runStart = z;
                    inRun = true;
                } else if (!ok && inRun) {
                    const float len = z - runStart;
                    if (len >= 12.0f) {
                        addRoad(xCenter, (runStart + z) * 0.5f, halfW, len * 0.5f);
                    }
                    inRun = false;
                }
            }
            if (inRun && zEnd - runStart >= 12.0f) {
                addRoad(xCenter, (runStart + zEnd) * 0.5f, halfW, (zEnd - runStart) * 0.5f);
            }
        };

        addWestBrokenRoadX(railZ + 22.0f, 5.2f, westCityEdge - 4.0f, westOuterEdge - 12.0f, 0xB101u, true);
        addWestBrokenRoadX(railZ - 22.0f, 5.2f, westCityEdge - 4.0f, westOuterEdge - 12.0f, 0xB102u, true);
        addWestBrokenRoadX(   0.0f, 6.2f, westCityEdge - 4.0f, westOuterEdge - 14.0f, 0xB103u, false);
        addWestBrokenRoadX( 295.0f, 5.2f, westCityEdge + 4.0f, westOuterEdge - 18.0f, 0xB104u, false);
        addWestBrokenRoadX( 490.0f, 5.0f, westCityEdge + 4.0f, westOuterEdge - 18.0f, 0xB105u, false);
        addWestBrokenRoadX(-155.0f, 5.0f, westCityEdge + 4.0f, westOuterEdge - 18.0f, 0xB106u, false);
        addWestBrokenRoadX(-365.0f, 5.2f, westCityEdge + 4.0f, westOuterEdge - 18.0f, 0xB107u, false);
        addWestBrokenRoadX(-520.0f, 5.0f, westCityEdge + 4.0f, westOuterEdge - 18.0f, 0xB108u, false);
        addWestBrokenRoadZ( 665.0f, 5.2f, -560.0f, 560.0f, 0xB201u);
        addWestBrokenRoadZ( 825.0f, 5.2f, -560.0f, 560.0f, 0xB202u);
        addWestBrokenRoadZ( 975.0f, 5.2f, -560.0f, 560.0f, 0xB203u);
        addWestBrokenRoadZ(1125.0f, 5.2f, -560.0f, 560.0f, 0xB204u);

        // 3. Half-destroyed lightless buildings along BOTH sides of the extended railway
        //    AND in the flat pockets in-between craters!
        static constexpr float kWestRuinsYaws[4] = {0.0f, PI * 0.5f, PI, -PI * 0.5f};
        int ruinIdx = static_cast<int>(layout.buildings.size());
        const auto tryAddWestRuin = [&](float x, float z, uint32_t s, bool railRow) {
            if (x < westCityEdge + 20.0f || x > westOuterEdge - 22.0f) return false;
            if (z < -560.0f || z > 560.0f) return false;
            for (const Vector3& pad : {northPatrolPad, southPatrolPad, westSr3Pad}) {
                const float pdx = x - pad.x;
                const float pdz = z - pad.z;
                if (pdx * pdx + pdz * pdz < 34.0f * 34.0f) return false;
            }
            BuildingSpec spec;
            spec.position = Vector3{x, 0.0f, z};
            int variant = 0;
            spec.shape = shapeForCode(static_cast<int>(s >> 3), variant);
            spec.variant = variant;
            spec.yaw = railRow ? ((z > railZ) ? PI : 0.0f) : kWestRuinsYaws[(s >> 7) & 3u];
            spec.seed = 95000 + ruinIdx * 59;
            const uint32_t dRoll = hash32(s ^ 0x55u) % 10u;
            spec.decay = (dRoll < 5u)
                             ? BuildingDecay::TopHalfLost
                             : (dRoll < 8u ? BuildingDecay::TopFloorLost
                                           : BuildingDecay::TotalRuin);
            spec.style = ((s & 3u) == 0u) ? BuildingStyle::Hybrid : BuildingStyle::Classic;
            spec.floorsOverride = railRow
                                      ? (3 + static_cast<int>((s >> 11) % 4u))
                                      : (3 + static_cast<int>((s >> 11) % 5u));
            spec.noLights = true;  // Strictly dark ruined wasteland buildings!

            const float bRad = buildingFootprintRadius(spec);
            if (pointInAnyWestCrater(x, z, bRad + 5.0f)) return false;
            if (buildingOverlapsHighway(spec, layout.highway, 4.5f)) return false;
            if (layout.railway.enabled &&
                std::fabs(z - railZ) < layout.railway.width * 0.5f + bRad + 16.0f) {
                return false;
            }
            if (buildingOverlapsRoads(spec, layout.roads, 2.8f, nullptr)) return false;
            if (buildingOverlapsOthers(spec, layout.buildings, 5.5f)) return false;

            layout.buildings.push_back(spec);
            ++ruinIdx;
            return true;
        };

        int railRowIdx = 0;
        for (float rx = westCityEdge + 32.0f; rx <= westOuterEdge - 36.0f; rx += 32.0f, ++railRowIdx) {
            for (const float side : {-1.0f, 1.0f}) {
                const uint32_t rs = hash32(0xF8100u + static_cast<uint32_t>(railRowIdx) * 313u +
                                           (side > 0.0f ? 19u : 73u));
                const float jx = randFromSeed(rs ^ 0x1u, -5.0f, 5.0f);
                const float rz = railZ + side * randFromSeed(rs ^ 0x2u, 42.0f, 48.0f);
                tryAddWestRuin(rx + jx, rz, rs, /*railRow=*/true);
            }
        }

        int ruinAdded = 0;
        for (float gz = -548.0f; gz <= 548.0f && ruinAdded < 72; gz += 34.0f) {
            for (float gx = westCityEdge + 28.0f; gx <= westOuterEdge - 30.0f && ruinAdded < 72;
                 gx += 34.0f) {
                const uint32_t s = hash32(
                    0xF8200u ^ static_cast<uint32_t>(std::lround(gx + 3000.0f) * 89) ^
                    static_cast<uint32_t>(std::lround(gz + 3000.0f) * 991));
                if (randFromSeed(s, 0.0f, 1.0f) > 0.65f) continue;
                const float x = gx + randFromSeed(s ^ 0x11u, -9.0f, 9.0f);
                const float z = gz + randFromSeed(s ^ 0x22u, -9.0f, 9.0f);
                if (tryAddWestRuin(x, z, s, /*railRow=*/false)) {
                    ++ruinAdded;
                }
            }
        }

        // 4. Dense wasteland debris props covering the ground in-between craters.
        std::vector<PropSpec> westWasteProps;
        westWasteProps.reserve(260);
        const auto westPropBlocked = [&](float px, float pz, float rad) {
            for (const CraterSpec& c : layout.craters) {
                if (c.position.x < westCityEdge - 90.0f) continue;
                const float dx = px - c.position.x;
                const float dz = pz - c.position.z;
                const float r = c.radius * 1.18f + rad;
                if (dx * dx + dz * dz < r * r) return true;
            }
            for (const Vector3& pad : {northPatrolPad, southPatrolPad, westSr3Pad}) {
                const float pdx = px - pad.x;
                const float pdz = pz - pad.z;
                if (pdx * pdx + pdz * pdz < 26.0f * 26.0f) return true;
            }
            if (std::fabs(pz - railZ) < 12.0f) return true;
            for (const BuildingSpec& b : layout.buildings) {
                if (b.position.x < westCityEdge - 20.0f) continue;
                const float br = buildingFootprintRadius(b) + rad + 1.8f;
                const float dx = px - b.position.x;
                const float dz = pz - b.position.z;
                if (dx * dx + dz * dz < br * br) return true;
            }
            return false;
        };

        for (int attempt = 0; attempt < 900 && westWasteProps.size() < 240; ++attempt) {
            const uint32_t s = hash32(0xF9300u + static_cast<uint32_t>(attempt) * 104729u);
            const float px = randFromSeed(s ^ 0x1u, westCityEdge + 14.0f, westOuterEdge - 18.0f);
            const float pz = randFromSeed(s ^ 0x2u, -572.0f, 572.0f);
            const uint32_t roll = hash32(s ^ 0x3u) % 100u;
            PropSpec prop;
            prop.position = Vector3{px, 0.0f, pz};
            prop.yaw = randFromSeed(s ^ 0x4u, 0.0f, 2.0f * PI);
            prop.seed = s;
            float rad = 2.6f;
            if (roll < 36u) {
                prop.kind = PropSpec::Kind::Rock;
                prop.scale = randFromSeed(s ^ 0x5u, 0.9f, 2.3f);
                prop.pitch = randFromSeed(s ^ 0x6u, -0.25f, 0.25f);
                prop.roll = randFromSeed(s ^ 0x7u, -0.25f, 0.25f);
                rad = 2.4f * prop.scale;
            } else if (roll < 58u) {
                prop.kind = PropSpec::Kind::Barrier;
                prop.scale = randFromSeed(s ^ 0x5u, 0.9f, 1.45f);
                prop.pitch = randFromSeed(s ^ 0x6u, -0.18f, 0.18f);
                rad = 2.5f;
            } else if (roll < 74u) {
                prop.kind = PropSpec::Kind::CarWreck;
                prop.scale = randFromSeed(s ^ 0x5u, 0.95f, 1.25f);
                prop.roll = randFromSeed(s ^ 0x6u, -0.22f, 0.22f);
                rad = 3.2f;
            } else if (roll < 86u) {
                prop.kind = PropSpec::Kind::DeadTree;
                prop.scale = randFromSeed(s ^ 0x5u, 0.85f, 1.45f);
                rad = 2.2f;
            } else if (roll < 94u) {
                prop.kind = PropSpec::Kind::Container;
                prop.scale = randFromSeed(s ^ 0x5u, 0.9f, 1.15f);
                rad = 4.2f;
            } else {
                prop.kind = PropSpec::Kind::Crater;
                prop.scale = randFromSeed(s ^ 0x5u, 1.2f, 2.4f);
                rad = 3.5f;
            }
            if (westPropBlocked(px, pz, rad)) continue;
            westWasteProps.push_back(prop);
        }
        if (!westWasteProps.empty()) {
            layout.props.push_back(std::move(westWasteProps));
        }
    }

    // 9d2. South Robot Base East & West Cratered Ruins Flanks
    //      (z in [-880, -600], East flank x in [-1200, -184] & West flank x in [+184, +1200]):
    //      - Traversable small, medium, and large blast craters on BOTH sides of the South Base
    //      - Half-destroyed unlit buildings framing the solid pockets in-between craters
    //      - Shattered flank road remnants & battlefield debris, keeping the South Base walls,
    //        rear perimeter road, city seam (z = -600), and SE/SW highway spurs cleanly clear.
    {
        const MilitaryBaseSpec& smb = layout.southMilitaryBase;
        const float southCityEdge = -layout.arenaSize * 0.5f;              // -600
        const float southOuterEdge = southCityEdge - layout.southExtension; // -880
        const float eastOuterEdge = -layout.arenaSize * 0.5f - layout.eastExtension; // -1200
        const float westOuterEdge = layout.arenaSize * 0.5f + layout.westExtension;  // +1200
        const float baseClearHalfX = smb.halfX + 24.0f;                    // 184 (clears rear road +/-178)

        const auto nearHighwaySpur = [&](float px, float pz, float pad) {
            for (const HighwaySpurSpec& spur : layout.highway.spurs) {
                const float vx = spur.end.x - spur.start.x;
                const float vz = spur.end.z - spur.start.z;
                const float lenSq = vx * vx + vz * vz;
                if (lenSq < 1e-4f) continue;
                const float t = std::clamp(
                    ((px - spur.start.x) * vx + (pz - spur.start.z) * vz) / lenSq,
                    0.0f, 1.0f);
                const float dx = px - (spur.start.x + vx * t);
                const float dz = pz - (spur.start.z + vz * t);
                const float sc = spur.width * 0.5f + pad;
                if (dx * dx + dz * dz < sc * sc) return true;
            }
            return false;
        };

        const auto southCraterAllowed = [&](float cx, float cz, float radius, float minOverlapScale) {
            const float rimSpan = radius * 1.28f;
            if (cx - rimSpan < eastOuterEdge + 8.0f || cx + rimSpan > westOuterEdge - 8.0f) {
                return false;
            }
            // Keep z = -600 main-city seam and z = -880 south boundary wall flat at y = 0.
            if (cz - rimSpan < southOuterEdge + 6.0f || cz + rimSpan > southCityEdge - 2.0f) {
                return false;
            }
            // Strictly stay outside the South Robot Base perimeter & rear tactical road.
            if (cx + rimSpan > -baseClearHalfX && cx - rimSpan < baseClearHalfX) {
                return false;
            }
            // Keep diagonal SE & SW highway spurs and their piers on solid flat ground.
            if (nearHighwaySpur(cx, cz, rimSpan + 12.0f)) return false;

            for (const CraterSpec& other : layout.craters) {
                const float dx = cx - other.position.x;
                const float dz = cz - other.position.z;
                const float minD = (radius + other.radius) * minOverlapScale;
                if (dx * dx + dz * dz < minD * minD) return false;
            }
            return true;
        };

        // 1. Hand-anchored Large Blast Craters framing BOTH the East and West sides of South Base.
        struct SouthLargeAnchor { float x, z, r, depth, rim; };
        const SouthLargeAnchor southLargeAnchors[] = {
            // West flank (+X, directly west of South Base + continuing into SW wasteland)
            { 312.0f, -752.0f, 48.0f, 19.5f, 2.2f},
            { 488.0f, -714.0f, 46.0f, 18.5f, 2.1f},
            { 648.0f, -778.0f, 44.0f, 17.5f, 2.0f},
            { 978.0f, -736.0f, 52.0f, 22.2f, 2.4f},
            {1108.0f, -718.0f, 44.0f, 17.5f, 2.0f},
            // East flank (-X, directly east of South Base + continuing into SE wasteland)
            {-312.0f, -752.0f, 48.0f, 19.5f, 2.2f},
            {-492.0f, -712.0f, 50.0f, 21.0f, 2.3f},
            {-648.0f, -778.0f, 44.0f, 17.5f, 2.0f},
            {-978.0f, -736.0f, 52.0f, 22.2f, 2.4f},
            {-1108.0f, -718.0f, 44.0f, 17.5f, 2.0f},
        };
        for (const SouthLargeAnchor& a : southLargeAnchors) {
            if (southCraterAllowed(a.x, a.z, a.r, 1.02f)) {
                layout.craters.push_back(
                    CraterSpec{Vector3{a.x, 0.0f, a.z}, a.r, a.depth, a.rim});
            }
        }

        // 2. Medium & Small Craters scattered across BOTH the West flank and East flank.
        const auto scatterSouthCraters = [&](float xMin, float xMax, int targetMed, int targetSmall,
                                             uint32_t seedBase) {
            int medPlaced = 0;
            for (int attempt = 0; attempt < 220 && medPlaced < targetMed; ++attempt) {
                const uint32_t s = hash32(seedBase + static_cast<uint32_t>(attempt) * 7919u);
                const float r = randFromSeed(s ^ 0x33u, 22.0f, 32.0f);
                const float cx = randFromSeed(s ^ 0x11u, xMin + r * 1.28f, xMax - r * 1.28f);
                const float cz = randFromSeed(s ^ 0x22u, southOuterEdge + r * 1.28f + 8.0f,
                                              southCityEdge - r * 1.28f - 4.0f);
                const float d = randFromSeed(s ^ 0x44u, 8.5f, 13.0f);
                if (!southCraterAllowed(cx, cz, r, 1.05f)) continue;
                layout.craters.push_back(CraterSpec{Vector3{cx, 0.0f, cz}, r, d, 1.45f});
                ++medPlaced;
            }
            int smallPlaced = 0;
            for (int attempt = 0; attempt < 320 && smallPlaced < targetSmall; ++attempt) {
                const uint32_t s = hash32((seedBase ^ 0x5A5Au) + static_cast<uint32_t>(attempt) * 6151u);
                const float r = randFromSeed(s ^ 0x33u, 12.0f, 18.5f);
                const float cx = randFromSeed(s ^ 0x11u, xMin + r * 1.28f, xMax - r * 1.28f);
                const float cz = randFromSeed(s ^ 0x22u, southOuterEdge + r * 1.28f + 8.0f,
                                              southCityEdge - r * 1.28f - 4.0f);
                const float d = randFromSeed(s ^ 0x44u, 3.8f, 6.5f);
                if (!southCraterAllowed(cx, cz, r, 1.06f)) continue;
                layout.craters.push_back(CraterSpec{Vector3{cx, 0.0f, cz}, r, d, 0.90f});
                ++smallPlaced;
            }
        };
        // West flank of South Base (+184 .. +1192) and East flank (-1192 .. -184).
        scatterSouthCraters(baseClearHalfX, westOuterEdge - 8.0f, 9, 14, 0x5B100u);
        scatterSouthCraters(eastOuterEdge + 8.0f, -baseClearHalfX, 9, 14, 0x5B200u);

        const auto pointInSouthOrEastCrater = [&](float x, float z, float pad) {
            for (const CraterSpec& c : layout.craters) {
                const float r = c.radius * 1.24f + pad;
                const float dx = x - c.position.x;
                const float dz = z - c.position.z;
                if (dx * dx + dz * dz < r * r) return true;
            }
            return false;
        };

        // 3. Shattered E-W flank roadways weaving around craters on both sides of South Base
        //    (strictly clear of highway spurs so zero spur pillars ever touch a road).
        const auto addSouthBrokenRoadX = [&](float zCenter, float halfW, float xStart, float xEnd,
                                             uint32_t seedBase) {
            constexpr float kStep = 14.0f;
            float runStart = 0.0f;
            bool inRun = false;
            int segIdx = 0;
            for (float x = xStart; x < xEnd; x += kStep, ++segIdx) {
                const float xm = std::min(xEnd, x + kStep * 0.5f);
                const uint32_t rs = hash32(seedBase + static_cast<uint32_t>(segIdx) * 109u);
                const bool blocked =
                    pointInSouthOrEastCrater(xm, zCenter, halfW + 4.5f) ||
                    nearHighwaySpur(xm, zCenter, halfW + 18.0f) ||
                    (randFromSeed(rs, 0.0f, 1.0f) < 0.30f);
                if (!blocked && !inRun) {
                    runStart = x;
                    inRun = true;
                } else if (blocked && inRun) {
                    const float len = x - runStart;
                    if (len >= 12.0f) {
                        addRoad((runStart + x) * 0.5f, zCenter, len * 0.5f, halfW);
                    }
                    inRun = false;
                }
            }
            if (inRun && xEnd - runStart >= 12.0f) {
                addRoad((runStart + xEnd) * 0.5f, zCenter, (xEnd - runStart) * 0.5f, halfW);
            }
        };
        // West flank shattered roadways
        addSouthBrokenRoadX(-672.0f, 5.0f, baseClearHalfX + 12.0f, westOuterEdge - 18.0f, 0x5C101u);
        addSouthBrokenRoadX(-796.0f, 5.0f, baseClearHalfX + 12.0f, westOuterEdge - 18.0f, 0x5C102u);
        // East flank shattered roadways
        addSouthBrokenRoadX(-672.0f, 5.0f, eastOuterEdge + 18.0f, -baseClearHalfX - 12.0f, 0x5C201u);
        addSouthBrokenRoadX(-796.0f, 5.0f, eastOuterEdge + 18.0f, -baseClearHalfX - 12.0f, 0x5C202u);

        // 4. Half-destroyed unlit buildings populating the flat pockets between craters on BOTH
        //    the East and West flanks of the South Robot Base.
        static constexpr float kSouthRuinYaws[4] = {0.0f, PI * 0.5f, PI, -PI * 0.5f};
        int sRuinIdx = static_cast<int>(layout.buildings.size());
        const auto tryAddSouthFlankRuin = [&](float x, float z, uint32_t s) {
            if (x < eastOuterEdge + 22.0f || x > westOuterEdge - 22.0f) return false;
            if (z < southOuterEdge + 22.0f || z > southCityEdge - 20.0f) return false;
            if (std::fabs(x) < baseClearHalfX + 14.0f) return false;

            BuildingSpec spec;
            spec.position = Vector3{x, 0.0f, z};
            int variant = 0;
            spec.shape = shapeForCode(static_cast<int>(s >> 3), variant);
            spec.variant = variant;
            spec.yaw = kSouthRuinYaws[(s >> 7) & 3u];
            spec.seed = 94000 + sRuinIdx * 59;
            const uint32_t dRoll = hash32(s ^ 0x55u) % 10u;
            spec.decay = (dRoll < 5u)
                             ? BuildingDecay::TopHalfLost
                             : (dRoll < 8u ? BuildingDecay::TopFloorLost
                                           : BuildingDecay::TotalRuin);
            spec.style = ((s & 3u) == 0u) ? BuildingStyle::Hybrid : BuildingStyle::Classic;
            spec.floorsOverride = 3 + static_cast<int>((s >> 11) % 4u);  // 3..6 floors
            spec.noLights = true;  // Dark bombed-out shells matching the cratered flanks

            const float bRad = buildingFootprintRadius(spec);
            if (pointInSouthOrEastCrater(x, z, bRad + 5.0f)) return false;
            if (buildingOverlapsHighway(spec, layout.highway, 4.5f)) return false;
            if (buildingOverlapsRoads(spec, layout.roads, 2.8f, nullptr)) return false;
            if (buildingOverlapsOthers(spec, layout.buildings, 5.5f)) return false;

            layout.buildings.push_back(spec);
            ++sRuinIdx;
            return true;
        };

        const auto populateSouthFlankRuins = [&](float xMin, float xMax, int targetMax,
                                                 uint32_t seedBase) {
            int added = 0;
            for (float gz = southOuterEdge + 26.0f; gz <= southCityEdge - 24.0f && added < targetMax;
                 gz += 32.0f) {
                for (float gx = xMin; gx <= xMax && added < targetMax; gx += 32.0f) {
                    const uint32_t s = hash32(
                        seedBase ^ static_cast<uint32_t>(std::lround(gx + 3000.0f) * 97) ^
                        static_cast<uint32_t>(std::lround(gz + 3000.0f) * 983));
                    if (randFromSeed(s, 0.0f, 1.0f) > 0.72f) continue;
                    const float x = gx + randFromSeed(s ^ 0x11u, -8.5f, 8.5f);
                    const float z = gz + randFromSeed(s ^ 0x22u, -8.5f, 8.5f);
                    if (tryAddSouthFlankRuin(x, z, s)) {
                        ++added;
                    }
                }
            }
        };
        // West flank half-destroyed buildings & East flank half-destroyed buildings.
        populateSouthFlankRuins(baseClearHalfX + 18.0f, westOuterEdge - 26.0f, 44, 0x5D100u);
        populateSouthFlankRuins(eastOuterEdge + 26.0f, -baseClearHalfX - 18.0f, 44, 0x5D200u);

        // 5. Battlefield debris props (rubble rocks, concrete barriers, wrecked vehicles,
        //    dead trees, battered containers, scorched patches) on both South Base flanks.
        std::vector<PropSpec> southFlankProps;
        southFlankProps.reserve(190);
        const auto southPropBlocked = [&](float px, float pz, float rad) {
            if (std::fabs(px) < baseClearHalfX + rad + 4.0f) return true;
            for (const CraterSpec& c : layout.craters) {
                const float dx = px - c.position.x;
                const float dz = pz - c.position.z;
                const float r = c.radius * 1.18f + rad;
                if (dx * dx + dz * dz < r * r) return true;
            }
            for (const BuildingSpec& b : layout.buildings) {
                if (b.position.z > southCityEdge + 20.0f) continue;
                const float br = buildingFootprintRadius(b) + rad + 1.8f;
                const float dx = px - b.position.x;
                const float dz = pz - b.position.z;
                if (dx * dx + dz * dz < br * br) return true;
            }
            return false;
        };

        const auto scatterSouthProps = [&](float xMin, float xMax, int targetCount, uint32_t seedBase) {
            int added = 0;
            for (int attempt = 0; attempt < targetCount * 5 && added < targetCount; ++attempt) {
                const uint32_t s = hash32(seedBase + static_cast<uint32_t>(attempt) * 104729u);
                const float px = randFromSeed(s ^ 0x1u, xMin, xMax);
                const float pz = randFromSeed(s ^ 0x2u, southOuterEdge + 16.0f, southCityEdge - 14.0f);
                const uint32_t roll = hash32(s ^ 0x3u) % 100u;
                PropSpec prop;
                prop.position = Vector3{px, 0.0f, pz};
                prop.yaw = randFromSeed(s ^ 0x4u, 0.0f, 2.0f * PI);
                prop.seed = s;
                float rad = 2.6f;
                if (roll < 38u) {
                    prop.kind = PropSpec::Kind::Rock;
                    prop.scale = randFromSeed(s ^ 0x5u, 0.9f, 2.2f);
                    prop.pitch = randFromSeed(s ^ 0x6u, -0.25f, 0.25f);
                    prop.roll = randFromSeed(s ^ 0x7u, -0.25f, 0.25f);
                    rad = 2.4f * prop.scale;
                } else if (roll < 60u) {
                    prop.kind = PropSpec::Kind::Barrier;
                    prop.scale = randFromSeed(s ^ 0x5u, 0.9f, 1.45f);
                    prop.pitch = randFromSeed(s ^ 0x6u, -0.18f, 0.18f);
                    rad = 2.5f;
                } else if (roll < 76u) {
                    prop.kind = PropSpec::Kind::CarWreck;
                    prop.scale = randFromSeed(s ^ 0x5u, 0.95f, 1.25f);
                    prop.roll = randFromSeed(s ^ 0x6u, -0.22f, 0.22f);
                    rad = 3.2f;
                } else if (roll < 86u) {
                    prop.kind = PropSpec::Kind::DeadTree;
                    prop.scale = randFromSeed(s ^ 0x5u, 0.85f, 1.45f);
                    rad = 2.2f;
                } else if (roll < 94u) {
                    prop.kind = PropSpec::Kind::Container;
                    prop.scale = randFromSeed(s ^ 0x5u, 0.9f, 1.15f);
                    rad = 4.2f;
                } else {
                    prop.kind = PropSpec::Kind::Crater;
                    prop.scale = randFromSeed(s ^ 0x5u, 1.2f, 2.4f);
                    rad = 3.5f;
                }
                if (southPropBlocked(px, pz, rad)) continue;
                southFlankProps.push_back(prop);
                ++added;
            }
        };
        scatterSouthProps(baseClearHalfX + 12.0f, westOuterEdge - 14.0f, 115, 0x5E100u);
        scatterSouthProps(eastOuterEdge + 14.0f, -baseClearHalfX - 12.0f, 115, 0x5E200u);
        if (!southFlankProps.empty()) {
            layout.props.push_back(std::move(southFlankProps));
        }
    }

    // 9d3. Blast craters in empty building-free & road-free pockets:
    //      - North of the South Robot Base (z in [-592, -310], x in [-480, +480])
    //      - South of the North Robot Base (z in [+145, +350], x in [-480, +480])
    //      Strictly clear of roads, buildings, both Robot Bases, highway deck/ramps/spurs,
    //      raised railway piers, Weapons Factory, Central Ring, repair bays, hills, and spawns.
    {
        const MilitaryBaseSpec& mb = layout.militaryBase;
        const MilitaryBaseSpec& smb = layout.southMilitaryBase;
        const WeaponsFactorySpec& wf = layout.weaponsFactory;
        const float half = layout.arenaSize * 0.5f;  // 600
        const size_t baseCraterStart = layout.craters.size();

        const auto baseApproachCraterAllowed = [&](float cx, float cz, float radius) {
            const float rimSpan = radius * 1.28f;
            if (cx - rimSpan < -half + 14.0f || cx + rimSpan > half - 14.0f) return false;
            if (cz - rimSpan < -half + 6.0f || cz + rimSpan > half - 14.0f) return false;

            // Keep clear of North & South Robot Base footprints + perimeter walls.
            if (cx + rimSpan > mb.center.x - mb.halfX - 6.0f &&
                cx - rimSpan < mb.center.x + mb.halfX + 6.0f &&
                cz + rimSpan > mb.center.z - mb.halfZ - 6.0f &&
                cz - rimSpan < mb.center.z + mb.halfZ + 8.0f) {
                return false;
            }
            if (cx + rimSpan > smb.center.x - smb.halfX - 6.0f &&
                cx - rimSpan < smb.center.x + smb.halfX + 6.0f &&
                cz + rimSpan > smb.center.z - smb.halfZ - 8.0f &&
                cz - rimSpan < smb.center.z + smb.halfZ + 6.0f) {
                return false;
            }
            // Keep Skirmish South & North team rally points clear right outside front gates.
            if (std::fabs(cx) < 46.0f + rimSpan &&
                (std::fabs(cz - (-568.0f)) < 16.0f + rimSpan ||
                 std::fabs(cz - 330.0f) < 16.0f + rimSpan)) {
                return false;
            }
            // Keep East Weapons Factory compound clear.
            if (wf.enabled &&
                cx + rimSpan > wf.center.x - wf.halfX - 8.0f &&
                cx - rimSpan < wf.center.x + wf.halfX + 8.0f &&
                cz + rimSpan > wf.center.z - wf.halfZ - 8.0f &&
                cz - rimSpan < wf.center.z + wf.halfZ + 8.0f) {
                return false;
            }
            // Keep Central Ring Road, Central Tower, and underground basement ramp clear.
            if (cx * cx + cz * cz < (102.0f + rimSpan) * (102.0f + rimSpan)) return false;
            if (layout.basement.enabled &&
                std::fabs(cx - layout.basement.rampX) < layout.basement.rampHalfWidth + rimSpan + 10.0f &&
                cz > layout.basement.rampTopZ - rimSpan - 12.0f &&
                cz < layout.basement.rampBottomZ + rimSpan + 8.0f) {
                return false;
            }
            // Keep Raised Railway corridor & piers completely flat & solid.
            if (layout.railway.enabled &&
                std::fabs(cz - layout.railway.z) < layout.railway.width * 0.5f + rimSpan + 12.0f) {
                return false;
            }
            // Keep Raised Highway oval deck, ramps, cross-branch, and diagonal spurs clear.
            BuildingSpec probe{};
            probe.position = Vector3{cx, 0.0f, cz};
            probe.footprintScaleX = 0.05f;
            probe.footprintScaleZ = 0.05f;
            if (buildingOverlapsHighway(probe, layout.highway, rimSpan + 2.0f)) return false;

            // Keep all roads & sidewalks flat and uncratered.
            for (const CityRoad& road : layout.roads) {
                const float dx = std::fabs(cx - road.center.x);
                const float dz = std::fabs(cz - road.center.z);
                if (dx < road.half.x + rimSpan + 2.0f &&
                    dz < road.half.z + rimSpan + 2.0f) {
                    return false;
                }
            }
            // Keep all buildings & their foundations solid.
            for (const BuildingSpec& b : layout.buildings) {
                const float clearR = buildingFootprintRadius(b) + rimSpan + 2.5f;
                const float dx = cx - b.position.x;
                const float dz = cz - b.position.z;
                if (dx * dx + dz * dz < clearR * clearR) return false;
            }
            // Keep hills, repair bays, and existing craters non-overlapping.
            for (const HillSpec& h : layout.hills) {
                const float clearR = h.radius + rimSpan + 3.0f;
                const float dx = cx - h.position.x;
                const float dz = cz - h.position.z;
                if (dx * dx + dz * dz < clearR * clearR) return false;
            }
            for (const RepairBaySpec& rb : layout.repairBays) {
                const float clearR = 18.0f + rimSpan;
                const float dx = cx - rb.position.x;
                const float dz = cz - rb.position.z;
                if (dx * dx + dz * dz < clearR * clearR) return false;
            }
            for (const CraterSpec& other : layout.craters) {
                const float minD = (radius + other.radius) * 1.12f + 2.5f;
                const float dx = cx - other.position.x;
                const float dz = cz - other.position.z;
                if (dx * dx + dz * dz < minD * minD) return false;
            }
            return true;
        };

        const auto scatterBufferCraters = [&](float xMin, float xMax, float zMin, float zMax,
                                              int targetLargeMed, int targetMedSmall, int targetSmall,
                                              uint32_t seedBase) {
            int placed = 0;
            for (int attempt = 0; attempt < 1600 && placed < targetLargeMed; ++attempt) {
                const uint32_t s = hash32(seedBase + static_cast<uint32_t>(attempt) * 7919u);
                const float r = randFromSeed(s ^ 0x33u, 17.0f, 26.0f);
                const float cx = randFromSeed(s ^ 0x11u, xMin, xMax);
                const float cz = randFromSeed(s ^ 0x22u, zMin, zMax);
                if (!baseApproachCraterAllowed(cx, cz, r)) continue;
                const float d = randFromSeed(s ^ 0x44u, 6.2f, 11.2f);
                layout.craters.push_back(CraterSpec{Vector3{cx, 0.0f, cz}, r, d, 1.30f});
                ++placed;
            }
            placed = 0;
            for (int attempt = 0; attempt < 2200 && placed < targetMedSmall; ++attempt) {
                const uint32_t s = hash32((seedBase ^ 0x5A3Cu) + static_cast<uint32_t>(attempt) * 6151u);
                const float r = randFromSeed(s ^ 0x33u, 11.0f, 16.5f);
                const float cx = randFromSeed(s ^ 0x11u, xMin, xMax);
                const float cz = randFromSeed(s ^ 0x22u, zMin, zMax);
                if (!baseApproachCraterAllowed(cx, cz, r)) continue;
                const float d = randFromSeed(s ^ 0x44u, 4.0f, 6.8f);
                layout.craters.push_back(CraterSpec{Vector3{cx, 0.0f, cz}, r, d, 0.90f});
                ++placed;
            }
            placed = 0;
            for (int attempt = 0; attempt < 2600 && placed < targetSmall; ++attempt) {
                const uint32_t s = hash32((seedBase ^ 0x9E73u) + static_cast<uint32_t>(attempt) * 4999u);
                const float r = randFromSeed(s ^ 0x33u, 7.0f, 11.0f);
                const float cx = randFromSeed(s ^ 0x11u, xMin, xMax);
                const float cz = randFromSeed(s ^ 0x22u, zMin, zMax);
                if (!baseApproachCraterAllowed(cx, cz, r)) continue;
                const float d = randFromSeed(s ^ 0x44u, 2.8f, 4.6f);
                layout.craters.push_back(CraterSpec{Vector3{cx, 0.0f, cz}, r, d, 0.65f});
                ++placed;
            }
        };

        // 1. Empty pockets NORTH of the South Robot Base (between z = -594 and railway z = -265).
        scatterBufferCraters(-580.0f, 580.0f, -592.0f, -295.0f, 10, 14, 14, 0x6A100u);
        // 2. Empty pockets SOUTH of the North Robot Base (between z = +120 and North Base z = +358).
        scatterBufferCraters(-580.0f, 580.0f, 120.0f, 352.0f, 10, 14, 14, 0x6B200u);

        // Clear any loose street props that would otherwise float over these new crater bowls.
        for (size_t ci = baseCraterStart; ci < layout.craters.size(); ++ci) {
            const CraterSpec& c = layout.craters[ci];
            const float rClear = c.radius * 1.24f + 2.5f;
            for (std::vector<PropSpec>& group : layout.props) {
                group.erase(
                    std::remove_if(group.begin(), group.end(),
                                   [&](const PropSpec& p) {
                                       const float dx = p.position.x - c.position.x;
                                       const float dz = p.position.z - c.position.z;
                                       return dx * dx + dz * dz < rClear * rClear;
                                   }),
                    group.end());
            }
        }
    }

    // 9e. Clear dedicated flanking spawn pads for the two Large Robots on either
    //     side (East & West) of the North Robot Base (x = +/-212, z = +468).
    {
        const MilitaryBaseSpec& mb = layout.militaryBase;
        layout.survivalLargeEastSpawn = Vector3{mb.center.x - mb.halfX - 52.0f, 0.0f, mb.center.z};
        layout.survivalLargeWestSpawn = Vector3{mb.center.x + mb.halfX + 52.0f, 0.0f, mb.center.z};
        const Vector3 largePads[2] = {layout.survivalLargeEastSpawn,
                                      layout.survivalLargeWestSpawn};
        for (const Vector3& pad : largePads) {
            layout.buildings.erase(
                std::remove_if(layout.buildings.begin(), layout.buildings.end(),
                               [&](const BuildingSpec& b) {
                                   if (b.isLandmark) return false;
                                   const float br = buildingFootprintRadius(b) + 22.0f;
                                   const float dx = b.position.x - pad.x;
                                   const float dz = b.position.z - pad.z;
                                   return dx * dx + dz * dz < br * br;
                               }),
                layout.buildings.end());
            layout.hills.erase(
                std::remove_if(layout.hills.begin(), layout.hills.end(),
                               [&](const HillSpec& h) {
                                   const float r = h.radius + 16.0f;
                                   const float dx = h.position.x - pad.x;
                                   const float dz = h.position.z - pad.z;
                                   return dx * dx + dz * dz < r * r;
                               }),
                layout.hills.end());
            for (std::vector<PropSpec>& group : layout.props) {
                group.erase(
                    std::remove_if(group.begin(), group.end(),
                                   [&](const PropSpec& p) {
                                       const float dx = p.position.x - pad.x;
                                       const float dz = p.position.z - pad.z;
                                       return dx * dx + dz * dz < 22.0f * 22.0f;
                                   }),
                    group.end());
            }
        }
    }

    // Finalize non-overlapping support pier locations for the south raised railway.
    computeRailwayPierPositions(layout.railway, layout);

    // 10. Survival spawns: player starts inside the Basement Side Room's Small
    //     Robot Factory (0, -24.0, 168) facing South out toward the main hall!
    layout.survivalPlayerSpawn = layout.basement.factorySpawnPos;
    layout.survivalAiSpawns.reserve(kMaxSurvivalAiRobots);
    const MilitaryBaseSpec& mb = layout.militaryBase;
    const WeaponsFactorySpec& wf = layout.weaponsFactory;
    constexpr int kFactoryPatrolCount = 9;
    const int ringCount = kMaxSurvivalAiRobots - kFactoryPatrolCount;  // 36
    const auto inBaseOrFactory = [&](const Vector3& p) {
        const bool inMb =
            p.x >= mb.center.x - mb.halfX - 14.0f &&
            p.x <= mb.center.x + mb.halfX + 14.0f &&
            p.z >= mb.center.z - mb.halfZ - 14.0f &&
            p.z <= mb.center.z + mb.halfZ + 14.0f;
        const bool inWf =
            p.x >= wf.center.x - wf.halfX - 14.0f &&
            p.x <= wf.center.x + wf.halfX + 14.0f &&
            p.z >= wf.center.z - wf.halfZ - 14.0f &&
            p.z <= wf.center.z + wf.halfZ + 14.0f;
        return inMb || inWf;
    };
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
                // Place directly on the open North Military Base front-gate apron,
                // strictly outside inBaseOrFactory (z < halfZ - 14) and clear of both
                // the Front Gate (z=358) and the raised highway north edge (z=332).
                sp.z = mb.center.z - mb.halfZ - 16.0f;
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
        // Guarantee >= 30u separation from all previously placed ring spawns
        // even when multiple rays get clamped onto a base/compound exterior edge.
        for (int tries = 0; tries < 16; ++tries) {
            bool tooClose = false;
            for (const Vector3& prev : layout.survivalAiSpawns) {
                const float dx = sp.x - prev.x;
                const float dz = sp.z - prev.z;
                if (dx * dx + dz * dz < 30.0f * 30.0f) {
                    tooClose = true;
                    break;
                }
            }
            if (!tooClose && !inBaseOrFactory(sp)) break;
            const float nudgeAng = angle + static_cast<float>(tries + 1) * 0.085f;
            const float nudgeR = 450.0f + static_cast<float>(((i + tries) * 29) % 90);
            sp = Vector3{std::sin(nudgeAng) * nudgeR, 0.0f, std::cos(nudgeAng) * nudgeR};
            sp.x = std::clamp(sp.x, -560.0f, 560.0f);
            sp.z = std::clamp(sp.z, -560.0f, 560.0f);
        }
        layout.survivalAiSpawns.push_back(sp);
    }
    // Pin Titan Class (index 0) to the center of the East Cratered Wasteland,
    // pin North Base flanking Large Robots (indices 8 and ringCount / 2),
    // pin the 2 West Cratered Wasteland Large patrol robots,
    // pin MR1 & MR3 guards outside the South gates of the North Robot Base, and
    // pin 2 SR3 patrols in the East Wasteland + 1 SR3 patrol in the West Wasteland.
    if (!layout.survivalAiSpawns.empty()) {
        layout.survivalAiSpawns[0] = layout.survivalTitanSpawn;
    }
    if (layout.survivalAiSpawns.size() > 8) {
        layout.survivalAiSpawns[8] = layout.survivalLargeEastSpawn;
    }
    const size_t secondLargeIdx = static_cast<size_t>(ringCount / 2);
    if (layout.survivalAiSpawns.size() > secondLargeIdx) {
        layout.survivalAiSpawns[secondLargeIdx] = layout.survivalLargeWestSpawn;
    }
    if (ringCount >= 16 && layout.survivalAiSpawns.size() >= static_cast<size_t>(ringCount)) {
        const size_t rEnd = static_cast<size_t>(ringCount);
        layout.survivalAiSpawns[rEnd - 7] = layout.survivalLargeWestWastelandNorthSpawn;
        layout.survivalAiSpawns[rEnd - 6] = layout.survivalLargeWestWastelandSouthSpawn;
        layout.survivalAiSpawns[rEnd - 5] = layout.survivalNorthBaseGateMR1Spawn;
        layout.survivalAiSpawns[rEnd - 4] = layout.survivalNorthBaseGateMR3Spawn;
        layout.survivalAiSpawns[rEnd - 3] = layout.survivalSR3EastNorthSpawn;
        layout.survivalAiSpawns[rEnd - 2] = layout.survivalSR3EastSouthSpawn;
        layout.survivalAiSpawns[rEnd - 1] = layout.survivalSR3WestSpawn;
    }
    // 9 East Weapons Factory patrol spawns (3 per expanded building, > 25u apart):
    const Vector3 factorySpawns[kFactoryPatrolCount] = {
        Vector3{-230.0f, 0.0f,  -56.0f},   // Handgun Plant (Small)
        Vector3{-230.0f, 0.0f, -122.0f},   // Handgun Plant (Small)
        Vector3{-261.5f, 0.0f, -122.0f},   // Handgun Plant (Medium)
        Vector3{-232.0f, 0.0f,   38.0f},   // Rifle Arsenal (Medium)
        Vector3{-232.0f, 0.0f,  120.0f},   // Rifle Arsenal (Small)
        Vector3{-265.5f, 0.0f,   38.0f},   // Rifle Arsenal (Medium)
        Vector3{-332.0f, 0.0f,   18.0f},   // Rocket Foundry (Small)
        Vector3{-332.0f, 0.0f, -116.0f},   // Rocket Foundry (Medium)
        Vector3{-371.5f, 0.0f, -116.0f},   // Rocket Foundry (Small)
    };
    for (int i = 0; i < kFactoryPatrolCount; ++i) {
        layout.survivalAiSpawns.push_back(factorySpawns[i]);
    }

    // 11. Skirmish Team & FFA spawns on the full 1200x1200 + dual-base map.
    //     Team South rallies right outside the South Robot Base Front Gate (-610);
    //     Team North rallies right outside the North Robot Base Front Gate (+358).
    static constexpr float kTeamOffsets[7] = {0.0f, -14.0f, 14.0f, -28.0f,
                                              28.0f, -42.0f, 42.0f};
    for (int i = 0; i < 7; ++i) {
        const float ox = kTeamOffsets[i];
        const float rowOff = (i >= 3) ? 18.0f : 0.0f;
        layout.teamSouthSpawns.push_back(Vector3{ox, 0.0f, -576.0f + rowOff});
        layout.teamNorthSpawns.push_back(Vector3{ox, 0.0f, 330.0f - rowOff});
    }
    layout.ffaSpawns = {
        Vector3{0.0f, 0.0f, -44.0f},
        Vector3{0.0f, 0.0f, -340.0f},
        Vector3{260.0f, 0.0f, -180.0f},
        Vector3{320.0f, 0.0f, 0.0f},
        Vector3{260.0f, 0.0f, 220.0f},
        Vector3{0.0f, 0.0f, 315.0f},
        Vector3{-180.0f, 0.0f, 220.0f},
        Vector3{-180.0f, 0.0f, -200.0f},
    };
    assignBuildingWallDebrisPiles(layout.buildings);
    return layout;
}
