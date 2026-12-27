#include "world/WeaponsFactorySystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "math/Geom.hpp"

namespace {
// Weathered, run-down industrial weapons-factory palette (stained concrete,
// rusted corrugated iron, oxidized grime, faded caution stripes, flickering amber).
constexpr Color kWornConcrete{92, 88, 82, 255};
constexpr Color kCrackedConcrete{76, 74, 70, 255};
constexpr Color kRustMetal{104, 66, 48, 255};
constexpr Color kDarkRust{68, 48, 40, 255};
constexpr Color kWeatheredSteel{62, 68, 74, 255};
constexpr Color kGrimeFloor{84, 82, 78, 255};
constexpr Color kRampConcrete{106, 102, 94, 255};
constexpr Color kFadedHazard{192, 146, 42, 255};
constexpr Color kYardAsphalt{58, 56, 54, 255};
constexpr Color kRubbleGray{82, 78, 72, 255};
constexpr Color kLampAmber{255, 176, 72, 255};
constexpr Color kTestCyan{76, 212, 240, 255};
constexpr Color kRocketOrange{236, 108, 42, 255};
constexpr Color kFurnaceRed{245, 76, 44, 255};

float rampHeightAtZ(const WeaponsFactorySystem::RampSlab& r, float z) {
    const float span = r.zEnd - r.zStart;
    if (std::fabs(span) < 1e-4f) return r.yStart;
    const float t = std::clamp((z - r.zStart) / span, 0.0f, 1.0f);
    return r.yStart + (r.yEnd - r.yStart) * t;
}

Vector3 boxFaceNormalAt(const BoundingBox& box, const Vector3& pt) {
    const float dMinX = std::fabs(pt.x - box.min.x);
    const float dMaxX = std::fabs(pt.x - box.max.x);
    const float dMinY = std::fabs(pt.y - box.min.y);
    const float dMaxY = std::fabs(pt.y - box.max.y);
    const float dMinZ = std::fabs(pt.z - box.min.z);
    const float dMaxZ = std::fabs(pt.z - box.max.z);
    float best = dMinX;
    Vector3 n{-1.0f, 0.0f, 0.0f};
    if (dMaxX < best) { best = dMaxX; n = Vector3{1.0f, 0.0f, 0.0f}; }
    if (dMinY < best) { best = dMinY; n = Vector3{0.0f, -1.0f, 0.0f}; }
    if (dMaxY < best) { best = dMaxY; n = Vector3{0.0f, 1.0f, 0.0f}; }
    if (dMinZ < best) { best = dMinZ; n = Vector3{0.0f, 0.0f, -1.0f}; }
    if (dMaxZ < best) { n = Vector3{0.0f, 0.0f, 1.0f}; }
    return n;
}

bool rayHitRamp(const WeaponsFactorySystem::RampSlab& r, const Ray& ray,
                float maxDist, float& bestT, Vector3& bestNormal) {
    const float zMin = std::min(r.zStart, r.zEnd);
    const float zMax = std::max(r.zStart, r.zEnd);
    const float run = zMax - zMin;
    const float rise = r.yEnd - r.yStart;
    const float dz = r.zEnd - r.zStart;
    const float len = std::sqrt(run * run + rise * rise);
    const float pitchX = -std::atan2(rise, dz);
    const float thick = 0.75f;
    const Vector3 mid{(r.xMin + r.xMax) * 0.5f,
                      (r.yStart + r.yEnd) * 0.5f - thick * 0.5f,
                      (zMin + zMax) * 0.5f};

    const float cp = std::cos(-pitchX);
    const float sp = std::sin(-pitchX);
    const Vector3 relO = Vector3Subtract(ray.position, mid);
    const Ray localRay{
        Vector3{relO.x, relO.y * cp - relO.z * sp, relO.y * sp + relO.z * cp},
        Vector3{ray.direction.x,
                ray.direction.y * cp - ray.direction.z * sp,
                ray.direction.y * sp + ray.direction.z * cp},
    };
    const BoundingBox box{
        Vector3{-(r.xMax - r.xMin) * 0.5f, -thick * 0.5f, -len * 0.5f},
        Vector3{(r.xMax - r.xMin) * 0.5f, thick * 0.5f, len * 0.5f},
    };
    const float limit = std::min(maxDist, bestT);
    const float t = geom::rayAabb(localRay.position, localRay.direction, box, limit);
    if (t >= 0.0f && t < limit) {
        bestT = t;
        const Vector3 localPt =
            Vector3Add(localRay.position, Vector3Scale(localRay.direction, t));
        const Vector3 localN = boxFaceNormalAt(box, localPt);
        const float cpi = std::cos(pitchX);
        const float spi = std::sin(pitchX);
        bestNormal = Vector3{
            localN.x,
            localN.y * cpi - localN.z * spi,
            localN.y * spi + localN.z * cpi,
        };
        return true;
    }
    return false;
}
}  // namespace

WeaponsFactorySystem::~WeaponsFactorySystem() { staticCache_.reset(); }

void WeaponsFactorySystem::shutdown(LightingSystem* lighting) {
    if (lighting != nullptr) {
        for (int id : lightIds_) {
            if (id >= 0) lighting->unregisterPointLight(id);
        }
    }
    lightIds_.clear();
    staticCache_.reset();
    solids_.clear();
    solidZones_.clear();
    ramps_.clear();
    staticVisuals_.clear();
    footprints_.clear();
    patrols_.clear();
    standingWallSegments_ = 0;
    collapsedWallSegments_ = 0;
    spec_.enabled = false;
}

void WeaponsFactorySystem::configure(const WeaponsFactorySpec& spec,
                                     LightingSystem* lighting) {
    shutdown(lighting);
    spec_ = spec;
    if (!spec_.enabled) return;
    buildGeometry(lighting);
    buildPatrolRoutes();
}

void WeaponsFactorySystem::addSolidVisual(const Vector3& minPt, const Vector3& maxPt,
                                          Color color, SurfaceKind surface,
                                          bool blocksNav, bool walkableTop,
                                          bool ceilingBlock) {
    SolidBox sb;
    sb.min = minPt;
    sb.max = maxPt;
    sb.blocksNav = blocksNav;
    sb.walkableTop = walkableTop;
    sb.ceilingBlock = ceilingBlock;
    solids_.push_back(sb);

    VisualBox vb;
    vb.center = Vector3{(minPt.x + maxPt.x) * 0.5f,
                        (minPt.y + maxPt.y) * 0.5f,
                        (minPt.z + maxPt.z) * 0.5f};
    vb.size = Vector3{maxPt.x - minPt.x, maxPt.y - minPt.y, maxPt.z - minPt.z};
    vb.color = color;
    vb.surface = surface;
    staticVisuals_.push_back(vb);
}

void WeaponsFactorySystem::addDecorBox(const Vector3& center, const Vector3& size,
                                       Color color, SurfaceKind surface,
                                       bool emissive, float emissiveScale,
                                       float yaw, float pitch, float roll,
                                       float taper) {
    VisualBox vb;
    vb.center = center;
    vb.size = size;
    vb.color = color;
    vb.yaw = yaw;
    vb.pitch = pitch;
    vb.roll = roll;
    vb.emissive = emissive;
    vb.emissiveScale = emissiveScale;
    vb.surface = surface;
    vb.taper = taper;
    staticVisuals_.push_back(vb);
}

void WeaponsFactorySystem::addDecorPrism(const Vector3& center, const Vector3& size,
                                         Color color, SurfaceKind surface,
                                         float taper, float yaw) {
    VisualBox vb;
    vb.center = center;
    vb.size = size;
    vb.color = color;
    vb.yaw = yaw;
    vb.surface = surface;
    vb.isPrism = true;
    vb.taper = taper;
    staticVisuals_.push_back(vb);
}

void WeaponsFactorySystem::buildGeometry(LightingSystem* lighting) {
    const float cx = spec_.center.x;
    const float cz = spec_.center.z;
    const float hx = spec_.halfX;
    const float hz = spec_.halfZ;

    // Cracked industrial concrete/asphalt compound yard floor + faded lane markings.
    addDecorBox(Vector3{cx, 0.032f, cz}, Vector3{hx * 2.0f - 2.0f, 0.05f, hz * 2.0f - 2.0f},
                kYardAsphalt, SurfaceKind::Asphalt);
    // Main east-west service lane connecting West main gate into the central yard.
    for (float x = cx - hx + 14.0f; x <= cx + hx - 14.0f; x += 14.0f) {
        addDecorBox(Vector3{x, 0.065f, 0.0f}, Vector3{5.0f, 0.02f, 0.5f},
                    kFadedHazard, SurfaceKind::Default);
    }

    const auto buildZone = [&](auto&& fn) {
        const size_t beginIdx = solids_.size();
        fn();
        const size_t endIdx = solids_.size();
        if (endIdx <= beginIdx) return;
        BoundingBox box{solids_[beginIdx].min, solids_[beginIdx].max};
        for (size_t i = beginIdx + 1; i < endIdx; ++i) {
            box.min.x = std::min(box.min.x, solids_[i].min.x);
            box.min.y = std::min(box.min.y, solids_[i].min.y);
            box.min.z = std::min(box.min.z, solids_[i].min.z);
            box.max.x = std::max(box.max.x, solids_[i].max.x);
            box.max.y = std::max(box.max.y, solids_[i].max.y);
            box.max.z = std::max(box.max.z, solids_[i].max.z);
        }
        solidZones_.push_back(SolidZone{box, beginIdx, endIdx});
    };

    buildZone([&]() { buildHalfCollapsedPerimeterWalls(lighting); });
    buildZone([&]() { buildHandgunPlant(lighting); });
    buildZone([&]() { buildRifleArsenal(lighting); });
    buildZone([&]() { buildRocketFoundry(lighting); });
    buildZone([&]() { buildExteriorYardDetails(lighting); });

    // Flickering weathered yard floodlight masts for atmospheric night readability.
    if (lighting != nullptr) {
        const Vector3 yardLights[4] = {
            Vector3{-268.0f, 18.0f, -18.0f},
            Vector3{-342.0f, 20.0f,  14.0f},
            Vector3{-342.0f, 20.0f, -46.0f},
            Vector3{-392.0f, 22.0f,  68.0f},
        };
        for (int i = 0; i < 4; ++i) {
            const Vector3& lp = yardLights[i];
            addDecorBox(Vector3{lp.x, lp.y * 0.5f, lp.z}, Vector3{0.75f, lp.y, 0.75f},
                        kDarkRust, SurfaceKind::Metal);
            addDecorBox(Vector3{lp.x, lp.y + 0.4f, lp.z}, Vector3{1.9f, 0.55f, 1.9f},
                        kLampAmber, SurfaceKind::Default, true, 1.9f);
            const int lid = lighting->registerPointLight(
                lp, Vector3{1.0f, 0.72f, 0.36f}, 3.1f, 70.0f,
                /*flickers=*/(i % 2 == 1), static_cast<uint32_t>(0x7711u + i * 97u), true);
            if (lid >= 0) lightIds_.push_back(lid);
        }
    }
}

void WeaponsFactorySystem::buildHalfCollapsedPerimeterWalls(LightingSystem* /*lighting*/) {
    const float xMin = spec_.center.x - spec_.halfX;  // -440 (East)
    const float xMax = spec_.center.x + spec_.halfX;  // -260 (West, facing city)
    const float zMin = spec_.center.z - spec_.halfZ;  // -120 (South)
    const float zMax = spec_.center.z + spec_.halfZ;  // +120 (North)
    const float wH = spec_.wallHeight;                // 11.0u
    const float wT = spec_.wallThickness;             // 3.5u

    // Emit one wall segment along X: either standing (weathered concrete + rusted
    // steel cap) or collapsed (broken jagged low stump on one edge + tilted fallen
    // wall slab + rubble chunks, leaving a wide open breach!).
    const auto emitSegmentX = [&](float sx0, float sx1, float zWall, bool standing, int seed) {
        const float len = sx1 - sx0;
        const float midX = (sx0 + sx1) * 0.5f;
        if (standing) {
            ++standingWallSegments_;
            addSolidVisual(Vector3{sx0, 0.0f, zWall - wT * 0.5f},
                           Vector3{sx1, wH, zWall + wT * 0.5f},
                           kWornConcrete, SurfaceKind::Concrete);
            addSolidVisual(Vector3{sx0, wH, zWall - (wT + 0.7f) * 0.5f},
                           Vector3{sx1, wH + 1.0f, zWall + (wT + 0.7f) * 0.5f},
                           kRustMetal, SurfaceKind::Metal, /*blocksNav=*/false);
            // Corrugated rusted steel rib pilaster.
            addDecorBox(Vector3{midX, wH * 0.5f, zWall},
                        Vector3{1.8f, wH + 0.6f, wT + 0.9f},
                        kDarkRust, SurfaceKind::Metal);
        } else {
            ++collapsedWallSegments_;
            // Broken jagged corner stump (solid, short stub at one end of breach).
            const float stubLen = std::min(4.2f, len * 0.22f);
            addSolidVisual(Vector3{sx0, 0.0f, zWall - wT * 0.5f},
                           Vector3{sx0 + stubLen, 3.6f, zWall + wT * 0.5f},
                           kCrackedConcrete, SurfaceKind::Concrete);
            // Jagged exposed rebar bars sticking out of the broken edge.
            addDecorBox(Vector3{sx0 + stubLen + 0.9f, 2.4f, zWall},
                        Vector3{2.0f, 0.22f, 0.22f}, kDarkRust, SurfaceKind::Metal);
            addDecorBox(Vector3{sx0 + stubLen + 0.6f, 1.5f, zWall + 0.6f},
                        Vector3{1.5f, 0.20f, 0.20f}, kDarkRust, SurfaceKind::Metal);
            // Fallen tilted concrete wall slab & low rubble chunks off to the side
            // of the breach so the gap remains cleanly walkable!
            const float outSign = (seed & 1) ? 1.0f : -1.0f;
            addDecorBox(Vector3{midX + 1.5f, 0.65f, zWall + outSign * 4.2f},
                        Vector3{len * 0.42f, 1.1f, 3.4f}, kRubbleGray,
                        SurfaceKind::Concrete, false, 1.0f, 0.22f * outSign, 0.14f, 0.12f);
            addDecorBox(Vector3{midX - 3.2f, 0.45f, zWall - outSign * 3.1f},
                        Vector3{3.6f, 0.9f, 2.5f}, kCrackedConcrete,
                        SurfaceKind::Concrete, false, 1.0f, -0.35f, 0.08f, -0.10f);
        }
    };

    const auto emitSegmentZ = [&](float sz0, float sz1, float xWall, bool standing, int seed) {
        const float len = sz1 - sz0;
        const float midZ = (sz0 + sz1) * 0.5f;
        if (standing) {
            ++standingWallSegments_;
            addSolidVisual(Vector3{xWall - wT * 0.5f, 0.0f, sz0},
                           Vector3{xWall + wT * 0.5f, wH, sz1},
                           kWornConcrete, SurfaceKind::Concrete);
            addSolidVisual(Vector3{xWall - (wT + 0.7f) * 0.5f, wH, sz0},
                           Vector3{xWall + (wT + 0.7f) * 0.5f, wH + 1.0f, sz1},
                           kRustMetal, SurfaceKind::Metal, /*blocksNav=*/false);
            addDecorBox(Vector3{xWall, wH * 0.5f, midZ},
                        Vector3{wT + 0.9f, wH + 0.6f, 1.8f},
                        kDarkRust, SurfaceKind::Metal);
        } else {
            ++collapsedWallSegments_;
            const float stubLen = std::min(4.2f, len * 0.22f);
            addSolidVisual(Vector3{xWall - wT * 0.5f, 0.0f, sz0},
                           Vector3{xWall + wT * 0.5f, 3.4f, sz0 + stubLen},
                           kCrackedConcrete, SurfaceKind::Concrete);
            addDecorBox(Vector3{xWall, 2.2f, sz0 + stubLen + 0.8f},
                        Vector3{0.22f, 0.22f, 1.9f}, kDarkRust, SurfaceKind::Metal);
            const float outSign = (seed & 1) ? 1.0f : -1.0f;
            addDecorBox(Vector3{xWall + outSign * 4.2f, 0.65f, midZ + 1.2f},
                        Vector3{3.4f, 1.1f, len * 0.42f}, kRubbleGray,
                        SurfaceKind::Concrete, false, 1.0f, 0.18f * outSign, 0.10f, 0.14f);
            addDecorBox(Vector3{xWall - outSign * 3.0f, 0.45f, midZ - 3.0f},
                        Vector3{2.4f, 0.85f, 3.5f}, kCrackedConcrete,
                        SurfaceKind::Concrete, false, 1.0f, -0.32f, -0.09f, 0.10f);
        }
    };

    // North & South walls: 6 segments each (3 standing, 3 collapsed = 50% collapsed).
    constexpr int kSegX = 6;
    const float stepX = (xMax - xMin) / static_cast<float>(kSegX);
    for (int i = 0; i < kSegX; ++i) {
        const float sx0 = xMin + static_cast<float>(i) * stepX;
        const float sx1 = sx0 + stepX;
        emitSegmentX(sx0, sx1, zMin, (i % 2 == 0), i);          // South: S,C,S,C,S,C
        emitSegmentX(sx0, sx1, zMax, ((i + 1) % 2 == 0), i+7);  // North: C,S,C,S,C,S
    }

    // East & West walls: 8 segments each (4 standing, 4 collapsed = 50% collapsed),
    // ensuring the central East Avenue mouth (z in [-15, +15]) is a wide breach!
    constexpr int kSegZ = 8;
    const float stepZ = (zMax - zMin) / static_cast<float>(kSegZ);
    static constexpr bool kWestStand[8] = {true, false, true, false, false, true, false, true};
    static constexpr bool kEastStand[8] = {false, true, false, false, true, false, true, true};
    for (int i = 0; i < kSegZ; ++i) {
        const float sz0 = zMin + static_cast<float>(i) * stepZ;
        const float sz1 = sz0 + stepZ;
        emitSegmentZ(sz0, sz1, xMax, kWestStand[i], i + 20);
        emitSegmentZ(sz0, sz1, xMin, kEastStand[i], i + 30);
    }

    // Weathered entry gate stanchions flanking the broken West main gate on East Avenue.
    for (const float gz : {-14.0f, 14.0f}) {
        addSolidVisual(Vector3{xMax - 2.4f, 0.0f, gz - 2.2f},
                       Vector3{xMax + 2.4f, 13.0f, gz + 2.2f},
                       kRustMetal, SurfaceKind::Metal);
        addDecorBox(Vector3{xMax + 2.55f, 10.6f, gz}, Vector3{0.35f, 0.7f, 2.8f},
                    kLampAmber, SurfaceKind::Default, true, 1.6f);
    }
    // Crooked collapsed steel gantry beam leaning over the broken West gateway.
    addDecorBox(Vector3{xMax, 13.4f, 0.0f}, Vector3{2.4f, 1.6f, 30.0f},
                kDarkRust, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.04f, 0.0f);
}

void WeaponsFactorySystem::addRampedBuildingShell(
    int buildingIndex, float x0, float x1, float z0, float z1, int floors,
    const std::vector<RampSlab>& bldRamps, float doorSouthX, float doorNorthX,
    float doorWestZ, Color wallCol, Color trimCol, Color floorCol,
    LightingSystem* lighting) {
    const float wallT = 2.0f;
    const float totalH = static_cast<float>(floors) * kFloorHeight;
    const float doorHalf = kDoorWidth * 0.5f;

    // Ground concrete interior floor pad.
    addDecorBox(Vector3{(x0 + x1) * 0.5f, 0.06f, (z0 + z1) * 0.5f},
                Vector3{(x1 - x0) - 0.8f, 0.08f, (z1 - z0) - 0.8f},
                floorCol, SurfaceKind::Concrete);

    // --- 1. Perimeter exterior walls with tall doorways (11.2u clear > Medium 9.9u) ---
    // South wall (z0)
    if (doorSouthX > x0 + 4.0f && doorSouthX < x1 - 4.0f) {
        addSolidVisual(Vector3{x0, 0.0f, z0}, Vector3{doorSouthX - doorHalf, totalH, z0 + wallT},
                       wallCol, SurfaceKind::Concrete);
        addSolidVisual(Vector3{doorSouthX + doorHalf, 0.0f, z0}, Vector3{x1, totalH, z0 + wallT},
                       wallCol, SurfaceKind::Concrete);
        addSolidVisual(Vector3{doorSouthX - doorHalf, kDoorHeight, z0},
                       Vector3{doorSouthX + doorHalf, totalH, z0 + wallT},
                       trimCol, SurfaceKind::Metal, false, false, true);
        addDecorBox(Vector3{doorSouthX, kDoorHeight + 0.5f, z0 - 0.12f},
                    Vector3{kDoorWidth + 2.0f, 0.8f, 0.25f}, kFadedHazard, SurfaceKind::Metal);
    } else {
        addSolidVisual(Vector3{x0, 0.0f, z0}, Vector3{x1, totalH, z0 + wallT},
                       wallCol, SurfaceKind::Concrete);
    }

    // North wall (z1)
    if (doorNorthX > x0 + 4.0f && doorNorthX < x1 - 4.0f) {
        addSolidVisual(Vector3{x0, 0.0f, z1 - wallT}, Vector3{doorNorthX - doorHalf, totalH, z1},
                       wallCol, SurfaceKind::Concrete);
        addSolidVisual(Vector3{doorNorthX + doorHalf, 0.0f, z1 - wallT}, Vector3{x1, totalH, z1},
                       wallCol, SurfaceKind::Concrete);
        addSolidVisual(Vector3{doorNorthX - doorHalf, kDoorHeight, z1 - wallT},
                       Vector3{doorNorthX + doorHalf, totalH, z1},
                       trimCol, SurfaceKind::Metal, false, false, true);
        addDecorBox(Vector3{doorNorthX, kDoorHeight + 0.5f, z1 + 0.12f},
                    Vector3{kDoorWidth + 2.0f, 0.8f, 0.25f}, kFadedHazard, SurfaceKind::Metal);
    } else {
        addSolidVisual(Vector3{x0, 0.0f, z1 - wallT}, Vector3{x1, totalH, z1},
                       wallCol, SurfaceKind::Concrete);
    }

    // East wall (x0) — solid with weathered vertical ribs
    addSolidVisual(Vector3{x0, 0.0f, z0 + wallT}, Vector3{x0 + wallT, totalH, z1 - wallT},
                   wallCol, SurfaceKind::Concrete);

    // West wall (x1, facing compound yard)
    if (doorWestZ > z0 + 4.0f && doorWestZ < z1 - 4.0f) {
        addSolidVisual(Vector3{x1 - wallT, 0.0f, z0 + wallT},
                       Vector3{x1, totalH, doorWestZ - doorHalf}, wallCol, SurfaceKind::Concrete);
        addSolidVisual(Vector3{x1 - wallT, 0.0f, doorWestZ + doorHalf},
                       Vector3{x1, totalH, z1 - wallT}, wallCol, SurfaceKind::Concrete);
        addSolidVisual(Vector3{x1 - wallT, kDoorHeight, doorWestZ - doorHalf},
                       Vector3{x1, totalH, doorWestZ + doorHalf},
                       trimCol, SurfaceKind::Metal, false, false, true);
        addDecorBox(Vector3{x1 + 0.12f, kDoorHeight + 0.5f, doorWestZ},
                    Vector3{0.25f, 0.8f, kDoorWidth + 2.0f}, kFadedHazard, SurfaceKind::Metal);
    } else {
        addSolidVisual(Vector3{x1 - wallT, 0.0f, z0 + wallT},
                       Vector3{x1, totalH, z1 - wallT}, wallCol, SurfaceKind::Concrete);
    }

    // Rounded 8-sided industrial corner drums + flared plinths & capitals so
    // the weapons factory halls read as heavy riveted industrial architecture.
    for (const float cxCorner : {x0, x1}) {
        for (const float czCorner : {z0, z1}) {
            addDecorPrism(Vector3{cxCorner, totalH * 0.5f, czCorner},
                          Vector3{3.6f, totalH + 1.0f, 3.6f}, trimCol,
                          SurfaceKind::FacadeTrim, 1.0f);
            addDecorPrism(Vector3{cxCorner, 1.5f, czCorner},
                          Vector3{4.6f, 3.0f, 4.6f}, kDarkRust,
                          SurfaceKind::Metal, 0.80f);
            addDecorPrism(Vector3{cxCorner, totalH + 0.6f, czCorner},
                          Vector3{4.2f, 1.4f, 4.2f}, kDarkRust,
                          SurfaceKind::Metal, 0.72f);
        }
    }
    // Beveled loading-bay entrance canopies & hazard bollards at doorways.
    if (doorWestZ > z0 + 4.0f && doorWestZ < z1 - 4.0f) {
        addDecorBox(Vector3{x1 + 2.2f, kDoorHeight + 1.2f, doorWestZ},
                    Vector3{4.4f, 0.9f, kDoorWidth + 3.6f}, kDarkRust,
                    SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.0f, 0.72f);
        for (const float bz : {doorWestZ - doorHalf - 1.2f, doorWestZ + doorHalf + 1.2f}) {
            addDecorPrism(Vector3{x1 + 1.8f, 0.95f, bz}, Vector3{0.65f, 1.9f, 0.65f},
                          kFadedHazard, SurfaceKind::Metal, 0.85f);
        }
    }
    if (doorSouthX > x0 + 4.0f && doorSouthX < x1 - 4.0f) {
        addDecorBox(Vector3{doorSouthX, kDoorHeight + 1.2f, z0 - 2.2f},
                    Vector3{kDoorWidth + 3.6f, 0.9f, 4.4f}, kDarkRust,
                    SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.0f, 0.72f);
    }
    if (doorNorthX > x0 + 4.0f && doorNorthX < x1 - 4.0f) {
        addDecorBox(Vector3{doorNorthX, kDoorHeight + 1.2f, z1 + 2.2f},
                    Vector3{kDoorWidth + 3.6f, 0.9f, 4.4f}, kDarkRust,
                    SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.0f, 0.72f);
    }

    // Weathered exterior steel pilasters & corrugated FacadeTrim wall bands.
    for (float rx = x0 + 8.0f; rx <= x1 - 8.0f; rx += 14.0f) {
        addDecorBox(Vector3{rx, totalH * 0.5f, z0 - 0.35f},
                    Vector3{1.2f, totalH, 0.8f}, trimCol, SurfaceKind::FacadeTrim);
        addDecorBox(Vector3{rx, totalH * 0.5f, z1 + 0.35f},
                    Vector3{1.2f, totalH, 0.8f}, trimCol, SurfaceKind::FacadeTrim);
    }
    for (float rz = z0 + 10.0f; rz <= z1 - 10.0f; rz += 16.0f) {
        addDecorBox(Vector3{x0 - 0.35f, totalH * 0.5f, rz},
                    Vector3{0.8f, totalH, 1.2f}, trimCol, SurfaceKind::FacadeTrim);
        addDecorBox(Vector3{x1 + 0.35f, totalH * 0.5f, rz},
                    Vector3{0.8f, totalH, 1.2f}, trimCol, SurfaceKind::FacadeTrim);
    }
    // Horizontal mid-floor FacadeTrim steel belt bands & rooftop exhaust vents.
    for (int level = 1; level < floors; ++level) {
        const float by = static_cast<float>(level) * kFloorHeight;
        addDecorBox(Vector3{(x0 + x1) * 0.5f, by, z0 - 0.25f},
                    Vector3{x1 - x0, 1.1f, 0.55f}, trimCol, SurfaceKind::FacadeTrim);
        addDecorBox(Vector3{(x0 + x1) * 0.5f, by, z1 + 0.25f},
                    Vector3{x1 - x0, 1.1f, 0.55f}, trimCol, SurfaceKind::FacadeTrim);
        addDecorBox(Vector3{x0 - 0.25f, by, (z0 + z1) * 0.5f},
                    Vector3{0.55f, 1.1f, z1 - z0}, trimCol, SurfaceKind::FacadeTrim);
        addDecorBox(Vector3{x1 + 0.25f, by, (z0 + z1) * 0.5f},
                    Vector3{0.55f, 1.1f, z1 - z0}, trimCol, SurfaceKind::FacadeTrim);
    }
    // Cylindrical roof turbine vents along north/south roof bays.
    for (float vx = x0 + 10.0f; vx <= x1 - 10.0f; vx += 16.0f) {
        addDecorPrism(Vector3{vx, totalH + 1.5f, z0 + 5.0f},
                      Vector3{2.4f, 2.8f, 2.4f}, kWeatheredSteel,
                      SurfaceKind::Metal, 0.72f);
        addDecorPrism(Vector3{vx, totalH + 1.5f, z1 - 5.0f},
                      Vector3{2.4f, 2.8f, 2.4f}, kWeatheredSteel,
                      SurfaceKind::Metal, 0.72f);
    }

    // --- 2. Register & render wide walkable interior ramps ---
    for (const RampSlab& r : bldRamps) {
        ramps_.push_back(r);
        const float zMin = std::min(r.zStart, r.zEnd);
        const float zMax = std::max(r.zStart, r.zEnd);
        const float dz = r.zEnd - r.zStart;
        const float rise = r.yEnd - r.yStart;
        const float len = std::sqrt(dz * dz + rise * rise);
        const float pitch = -std::atan2(rise, dz);
        const float thick = 0.75f;
        const Vector3 mid{(r.xMin + r.xMax) * 0.5f,
                          (r.yStart + r.yEnd) * 0.5f - thick * 0.5f,
                          (zMin + zMax) * 0.5f};
        addDecorBox(mid, Vector3{r.xMax - r.xMin, thick, len}, kRampConcrete,
                    SurfaceKind::Concrete, false, 1.0f, 0.0f, pitch);
        for (const float ex : {r.xMin + 0.3f, r.xMax - 0.3f}) {
            addDecorBox(Vector3{ex, mid.y + thick * 0.52f, mid.z},
                        Vector3{0.24f, 0.12f, len * 0.96f},
                        kFadedHazard, SurfaceKind::Default, true, 1.15f, 0.0f, pitch);
        }
    }

    // --- 3. Upper floor slabs with exact stairwell cutouts over incoming ramps ---
    const float inX0 = x0 + wallT;
    const float inX1 = x1 - wallT;
    const float inZ0 = z0 + wallT;
    const float inZ1 = z1 - wallT;
    const float midX = (x0 + x1) * 0.5f;
    const float midZ = (z0 + z1) * 0.5f;

    for (int level = 1; level < floors; ++level) {
        const float yTop = static_cast<float>(level) * kFloorHeight;
        const float yBot = yTop - kSlabThickness;
        const RampSlab& incoming = bldRamps[static_cast<size_t>(level - 1)];
        const float cutX0 = incoming.xMin;
        const float cutX1 = incoming.xMax;
        const float cutZ0 = std::min(incoming.zStart, incoming.zEnd);
        const float cutZ1 = std::max(incoming.zStart, incoming.zEnd);

        if (cutX0 > inX0 + 0.2f) {
            addSolidVisual(Vector3{inX0, yBot, inZ0}, Vector3{cutX0, yTop, inZ1},
                           floorCol, SurfaceKind::Concrete, false, true, true);
        }
        if (cutX1 < inX1 - 0.2f) {
            addSolidVisual(Vector3{cutX1, yBot, inZ0}, Vector3{inX1, yTop, inZ1},
                           floorCol, SurfaceKind::Concrete, false, true, true);
        }
        if (cutZ0 > inZ0 + 0.2f) {
            addSolidVisual(Vector3{cutX0, yBot, inZ0}, Vector3{cutX1, yTop, cutZ0},
                           floorCol, SurfaceKind::Concrete, false, true, true);
        }
        if (cutZ1 < inZ1 - 0.2f) {
            addSolidVisual(Vector3{cutX0, yBot, cutZ1}, Vector3{cutX1, yTop, inZ1},
                           floorCol, SurfaceKind::Concrete, false, true, true);
        }

        // Weathered yellow safety railing on the inner side of the stairwell opening.
        const float railX = (cutX0 < midX) ? (cutX1 + 0.35f) : (cutX0 - 0.35f);
        addSolidVisual(Vector3{railX - 0.25f, yTop, cutZ0},
                       Vector3{railX + 0.25f, yTop + 1.6f, cutZ1},
                       kFadedHazard, SurfaceKind::Metal, false, false, false);

        // Flickering overhead industrial fluorescent strip beneath slab.
        addDecorBox(Vector3{midX, yBot - 0.16f, midZ},
                    Vector3{(inX1 - inX0) * 0.42f, 0.22f, 0.9f},
                    kLampAmber, SurfaceKind::Default, true, 1.35f);
    }

    // --- 4. Run-down partially broken corrugated roof (leaves weathered skylight gap) ---
    const float roofW = x1 - x0;
    const float roofZGap0 = midZ - 6.0f;
    const float roofZGap1 = midZ + 6.0f;
    addSolidVisual(Vector3{x0, totalH - 1.0f, z0}, Vector3{x1, totalH, roofZGap0},
                   kDarkRust, SurfaceKind::Metal, false, true, true);
    addSolidVisual(Vector3{x0, totalH - 1.0f, roofZGap1}, Vector3{x1, totalH, z1},
                   kDarkRust, SurfaceKind::Metal, false, true, true);
    // Exposed rusted steel roof trusses spanning the broken skylight gap.
    for (float tx = x0 + 6.0f; tx <= x1 - 6.0f; tx += 10.0f) {
        addDecorBox(Vector3{tx, totalH - 0.4f, midZ},
                    Vector3{0.7f, 0.9f, (roofZGap1 - roofZGap0) + 1.0f},
                    kRustMetal, SurfaceKind::Metal);
    }
    // Weathered parapet lip around roof perimeter.
    addDecorBox(Vector3{midX, totalH + 0.6f, z0 + 0.4f},
                Vector3{roofW, 1.2f, 0.8f}, trimCol, SurfaceKind::Metal);
    addDecorBox(Vector3{midX, totalH + 0.6f, z1 - 0.4f},
                Vector3{roofW, 1.2f, 0.8f}, trimCol, SurfaceKind::Metal);

    // Interior warm-amber industrial point lights on each floor.
    if (lighting != nullptr) {
        for (int f = 0; f < floors; ++f) {
            const float ly = static_cast<float>(f) * kFloorHeight + kFloorHeight - 2.2f;
            const int lid = lighting->registerPointLight(
                Vector3{midX, ly, midZ}, Vector3{1.0f, 0.78f, 0.46f},
                2.3f, 44.0f, /*flickers=*/((f + buildingIndex) % 2 == 1),
                static_cast<uint32_t>(0x33A0u + buildingIndex * 131 + f * 37), true);
            if (lid >= 0) lightIds_.push_back(lid);
        }
    }
}

void WeaponsFactorySystem::buildHandgunPlant(LightingSystem* lighting) {
    // Building 0 (Smallest): Handgun Assembly Plant for Small Robots
    // Footprint: 44u x 56u, 2 tall stories (26u high), 1 interior ramp.
    const float x0 = -322.0f, x1 = -278.0f;
    const float z0 = -94.0f,  z1 = -38.0f;
    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "HANDGUN PLANT",
        Color{110, 210, 245, 225}, 2});

    std::vector<RampSlab> bRamps;
    bRamps.push_back(RampSlab{0, -319.6f, -312.0f, -83.0f, -49.0f, 0.0f, kFloorHeight});

    addRampedBuildingShell(0, x0, x1, z0, z1, 2, bRamps,
                           /*doorSouthX=*/-999.0f, /*doorNorthX=*/-300.0f,
                           /*doorWestZ=*/-66.0f,
                           kWornConcrete, kRustMetal, kGrimeFloor, lighting);

    // --- Handgun Production Equipment (Ground Floor & Floor 1) ---
    // Ground floor: central CNC pistol assembly conveyor bench (x in [-302, -294], z in [-80, -54])
    // keeping wide aisles on both sides for Small & Medium robots.
    addSolidVisual(Vector3{-302.0f, 0.0f, -80.0f}, Vector3{-294.0f, 2.2f, -54.0f},
                   kWeatheredSteel, SurfaceKind::Metal);
    addDecorBox(Vector3{-298.0f, 2.35f, -67.0f}, Vector3{5.8f, 0.25f, 24.0f},
                kDarkRust, SurfaceKind::Metal);
    // 4 oversized handgun receivers & slides moving down the conveyor belt!
    for (int p = 0; p < 4; ++p) {
        const float pz = -76.5f + static_cast<float>(p) * 6.2f;
        // Pistol grip + slide + glowing cyan energy barrel strip.
        addDecorBox(Vector3{-298.0f, 3.05f, pz - 0.8f}, Vector3{0.75f, 1.3f, 0.85f},
                    kDarkRust, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.18f);
        addDecorBox(Vector3{-298.0f, 3.75f, pz + 0.4f}, Vector3{0.85f, 0.85f, 3.2f},
                    kWeatheredSteel, SurfaceKind::Metal);
        addDecorBox(Vector3{-298.0f, 3.85f, pz + 1.0f}, Vector3{0.92f, 0.22f, 2.1f},
                    kTestCyan, SurfaceKind::Default, true, 1.4f);
    }
    // Overhead robotic assembly gantry spanning above the pistol conveyor.
    addDecorBox(Vector3{-298.0f, 8.6f, -67.0f}, Vector3{1.4f, 0.9f, 26.0f},
                kRustMetal, SurfaceKind::Metal);
    for (const float gz : {-75.0f, -59.0f}) {
        addDecorBox(Vector3{-298.0f, 6.4f, gz}, Vector3{0.55f, 3.6f, 0.55f},
                    kFadedHazard, SurfaceKind::Metal);
    }

    // Floor 1 (y = 13.0): Handgun ballistic test bench & wall weapon racks.
    const float f1 = kFloorHeight;
    addSolidVisual(Vector3{-303.0f, f1, -78.0f}, Vector3{-295.0f, f1 + 2.4f, -56.0f},
                   kWeatheredSteel, SurfaceKind::Metal, /*blocksNav=*/false);
    addDecorBox(Vector3{-299.0f, f1 + 3.4f, -76.0f}, Vector3{4.6f, 2.2f, 0.5f},
                kTestCyan, SurfaceKind::Default, true, 1.5f);
    // Exterior side emblem sign: stylized pistol silhouette mounted on West facade!
    addDecorBox(Vector3{x1 + 0.35f, 19.2f, -66.0f}, Vector3{0.4f, 2.4f, 11.0f},
                kWeatheredSteel, SurfaceKind::Metal);
    addDecorBox(Vector3{x1 + 0.35f, 16.5f, -69.5f}, Vector3{0.4f, 3.6f, 3.0f},
                kDarkRust, SurfaceKind::Metal);
    addDecorBox(Vector3{x1 + 0.55f, 19.3f, -65.0f}, Vector3{0.25f, 0.55f, 8.2f},
                kTestCyan, SurfaceKind::Default, true, 1.7f);
}

void WeaponsFactorySystem::buildRifleArsenal(LightingSystem* lighting) {
    // Building 1 (Medium): Rifle Manufacturing Arsenal for Medium & Large Robots
    // Footprint: 56u x 74u, 3 tall stories (39u high), 2 switchback interior ramps.
    const float x0 = -330.0f, x1 = -274.0f;
    const float z0 = +26.0f,  z1 = +100.0f;
    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "RIFLE ARSENAL",
        Color{118, 232, 178, 225}, 3});

    std::vector<RampSlab> bRamps;
    // Ramp 0: Ground (0) -> Floor 1 (13) along East interior wall.
    bRamps.push_back(RampSlab{1, -327.6f, -320.0f, 40.0f, 74.0f, 0.0f, kFloorHeight});
    // Ramp 1: Floor 1 (13) -> Floor 2 (26) along West interior wall (switchback!).
    bRamps.push_back(RampSlab{1, -283.6f, -276.0f, 80.0f, 46.0f, kFloorHeight, kFloorHeight * 2.0f});

    addRampedBuildingShell(1, x0, x1, z0, z1, 3, bRamps,
                           /*doorSouthX=*/-302.0f, /*doorNorthX=*/-999.0f,
                           /*doorWestZ=*/63.0f,
                           kWornConcrete, kWeatheredSteel, kGrimeFloor, lighting);

    // --- Rifle Manufacturing Lines (Ground, Floor 1, Floor 2) ---
    // Ground floor: twin long-barrel boring lathe benches (center aisle clear).
    addSolidVisual(Vector3{-307.0f, 0.0f, 42.0f}, Vector3{-298.0f, 2.4f, 84.0f},
                   kWeatheredSteel, SurfaceKind::Metal);
    // 3 oversized Heavy/Titan Laser Rifles resting on assembly cradles!
    for (int r = 0; r < 3; ++r) {
        const float rz = 49.0f + static_cast<float>(r) * 14.0f;
        // Stock + receiver + long dual-rail rifle barrel + optic + cyan glow rail.
        addDecorBox(Vector3{-302.5f, 3.3f, rz - 2.6f}, Vector3{1.1f, 1.5f, 3.4f},
                    kDarkRust, SurfaceKind::Metal);
        addDecorBox(Vector3{-302.5f, 3.6f, rz + 2.2f}, Vector3{0.75f, 0.9f, 7.6f},
                    kWeatheredSteel, SurfaceKind::Metal);
        addDecorBox(Vector3{-302.5f, 4.45f, rz - 1.2f}, Vector3{0.65f, 0.65f, 2.6f},
                    kRustMetal, SurfaceKind::Metal);
        addDecorBox(Vector3{-302.5f, 3.65f, rz + 2.5f}, Vector3{0.84f, 0.25f, 6.2f},
                    kTestCyan, SurfaceKind::Default, true, 1.6f);
    }

    // Floor 1 (y = 13.0): Plasma-coil barrel calibration rig.
    const float f1 = kFloorHeight;
    addSolidVisual(Vector3{-308.0f, f1, 46.0f}, Vector3{-298.0f, f1 + 2.6f, 78.0f},
                   kDarkRust, SurfaceKind::Metal, /*blocksNav=*/false);
    for (const float cz : {52.0f, 62.0f, 72.0f}) {
        addDecorBox(Vector3{-303.0f, f1 + 4.4f, cz}, Vector3{5.0f, 3.6f, 0.9f},
                    kWeatheredSteel, SurfaceKind::Metal);
        addDecorBox(Vector3{-303.0f, f1 + 4.4f, cz}, Vector3{3.2f, 1.8f, 1.05f},
                    kTestCyan, SurfaceKind::Default, true, 1.5f);
    }

    // Floor 2 (y = 26.0): Upper rifle storage racks & unfinished frames.
    const float f2 = kFloorHeight * 2.0f;
    addSolidVisual(Vector3{-308.0f, f2, 54.0f}, Vector3{-298.0f, f2 + 3.2f, 76.0f},
                   kWeatheredSteel, SurfaceKind::Metal, /*blocksNav=*/false);
    addDecorBox(Vector3{-303.0f, f2 + 3.6f, 65.0f}, Vector3{1.2f, 0.8f, 18.0f},
                kFadedHazard, SurfaceKind::Metal);

    // Exterior weathered giant rifle relief sign mounted on the West facade!
    addDecorBox(Vector3{x1 + 0.4f, 28.0f, 63.0f}, Vector3{0.45f, 2.2f, 26.0f},
                kWeatheredSteel, SurfaceKind::Metal);
    addDecorBox(Vector3{x1 + 0.4f, 26.0f, 55.0f}, Vector3{0.45f, 3.2f, 6.0f},
                kDarkRust, SurfaceKind::Metal);
    addDecorBox(Vector3{x1 + 0.65f, 28.2f, 66.0f}, Vector3{0.25f, 0.55f, 17.5f},
                kTestCyan, SurfaceKind::Default, true, 1.8f);
}

void WeaponsFactorySystem::buildRocketFoundry(LightingSystem* lighting) {
    // Building 2 (Largest): Shoulder-Mounted Rocket Foundry
    // Footprint: 74u x 106u, 3 towering stories (39u high + 3 smokestacks to 55u),
    // 2 wide switchback interior ramps.
    const float x0 = -428.0f, x1 = -354.0f;
    const float z0 = -86.0f,  z1 = +20.0f;
    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "ROCKET FOUNDRY",
        Color{245, 146, 72, 225}, 3});

    std::vector<RampSlab> bRamps;
    // Ramp 0: Ground (0) -> Floor 1 (13) along East interior wall (8u wide, 36u run).
    bRamps.push_back(RampSlab{2, -425.6f, -417.6f, -66.0f, -30.0f, 0.0f, kFloorHeight});
    // Ramp 1: Floor 1 (13) -> Floor 2 (26) along West interior wall (switchback!).
    bRamps.push_back(RampSlab{2, -364.0f, -356.0f, -18.0f, -54.0f, kFloorHeight, kFloorHeight * 2.0f});

    addRampedBuildingShell(2, x0, x1, z0, z1, 3, bRamps,
                           /*doorSouthX=*/-999.0f, /*doorNorthX=*/-391.0f,
                           /*doorWestZ=*/0.0f,
                           kCrackedConcrete, kRustMetal, kGrimeFloor, lighting);

    // --- Shoulder-Mounted Rocket Production Equipment (Ground, Floor 1, Floor 2) ---
    // Ground floor: Heavy ordnance conveyor & warhead assembly cradles (center).
    addSolidVisual(Vector3{-398.0f, 0.0f, -64.0f}, Vector3{-384.0f, 2.8f, -12.0f},
                   kDarkRust, SurfaceKind::Metal);
    // 4 giant shoulder-mounted rocket pods & warhead casings down the line!
    for (int m = 0; m < 4; ++m) {
        const float mz = -57.0f + static_cast<float>(m) * 12.5f;
        // Heavy launcher pod casing + orange glowing warhead nose + yellow band.
        addDecorBox(Vector3{-391.0f, 4.4f, mz}, Vector3{3.6f, 3.2f, 7.2f},
                    kWeatheredSteel, SurfaceKind::Metal);
        addDecorBox(Vector3{-391.0f, 4.4f, mz + 4.3f}, Vector3{2.4f, 2.2f, 1.8f},
                    kRocketOrange, SurfaceKind::Default, true, 1.55f);
        addDecorBox(Vector3{-391.0f, 4.4f, mz - 1.5f}, Vector3{3.8f, 3.4f, 1.1f},
                    kFadedHazard, SurfaceKind::Metal);
    }
    // Massive overhead rusted bridge crane inside the rocket hall.
    addDecorBox(Vector3{-391.0f, 10.6f, -38.0f}, Vector3{36.0f, 1.4f, 3.0f},
                kFadedHazard, SurfaceKind::Metal);

    // Floor 1 (y = 13.0): Cylindrical propellant mixing vats & furnace core.
    const float f1 = kFloorHeight;
    addSolidVisual(Vector3{-398.0f, f1, -58.0f}, Vector3{-384.0f, f1 + 4.2f, -20.0f},
                   kRustMetal, SurfaceKind::Metal, /*blocksNav=*/false);
    for (const float vz : {-50.0f, -38.0f, -26.0f}) {
        addDecorPrism(Vector3{-391.0f, f1 + 6.4f, vz}, Vector3{5.2f, 4.8f, 5.2f},
                      kWeatheredSteel, SurfaceKind::FacadeTrim, 0.88f);
        addDecorBox(Vector3{-391.0f, f1 + 5.8f, vz}, Vector3{5.0f, 0.7f, 5.0f},
                    kFurnaceRed, SurfaceKind::Default, true, 1.6f);
    }

    // Floor 2 (y = 26.0): Rocket pod staging cradles & guidance test rack.
    const float f2 = kFloorHeight * 2.0f;
    addSolidVisual(Vector3{-398.0f, f2, -54.0f}, Vector3{-384.0f, f2 + 3.0f, -22.0f},
                   kWeatheredSteel, SurfaceKind::Metal, /*blocksNav=*/false);
    addDecorBox(Vector3{-391.0f, f2 + 4.2f, -38.0f}, Vector3{3.8f, 2.2f, 22.0f},
                kRocketOrange, SurfaceKind::Default, true, 1.45f);

    // 3 towering 8-sided tapered foundry smokestacks atop the roof (y = 56u)
    // with riveted band collars & glowing ember vents!
    const float totalH = 3.0f * kFloorHeight;
    for (int s = 0; s < 3; ++s) {
        const float sz = -64.0f + static_cast<float>(s) * 28.0f;
        addDecorPrism(Vector3{-416.0f, totalH + 8.5f, sz}, Vector3{6.4f, 17.0f, 6.4f},
                      kDarkRust, SurfaceKind::Metal, 0.76f);
        addDecorPrism(Vector3{-416.0f, totalH + 13.8f, sz}, Vector3{6.2f, 1.4f, 6.2f},
                      kFadedHazard, SurfaceKind::FacadeTrim, 1.0f);
        addDecorPrism(Vector3{-416.0f, totalH + 17.2f, sz}, Vector3{5.4f, 0.9f, 5.4f},
                      kWeatheredSteel, SurfaceKind::Metal, 1.08f);
        addDecorBox(Vector3{-416.0f, totalH + 17.7f, sz}, Vector3{3.4f, 0.7f, 3.4f},
                    kFurnaceRed, SurfaceKind::Default, true, 1.85f);
    }

    // Exterior giant rocket-pod relief sign on the West facade facing East Avenue!
    addDecorBox(Vector3{x1 + 0.45f, 28.0f, -30.0f}, Vector3{0.55f, 5.2f, 20.0f},
                kWeatheredSteel, SurfaceKind::FacadeTrim);
    addDecorBox(Vector3{x1 + 0.65f, 28.0f, -18.5f}, Vector3{0.45f, 3.8f, 4.6f},
                kRocketOrange, SurfaceKind::Default, true, 1.85f);
}

void WeaponsFactorySystem::buildExteriorYardDetails(LightingSystem* /*lighting*/) {
    // Northeast exterior propellant silo yard (x in [-426, -358], z in [+42, +104]):
    // 3 true 8-sided cylindrical domed propellant storage silos + elevated
    // steel catwalk + cylindrical overhead feed pipes into the Rocket Foundry!
    for (int i = 0; i < 3; ++i) {
        const float sx = -414.0f + static_cast<float>(i) * 20.0f;
        // Invisible collision box (small inner core) + smooth rounded cylindrical silo shell
        SolidBox sb;
        sb.min = Vector3{sx - 4.8f, 0.0f, 66.4f};
        sb.max = Vector3{sx + 4.8f, 18.0f, 76.0f};
        solids_.push_back(sb);
        addDecorPrism(Vector3{sx, 9.0f, 71.2f}, Vector3{11.2f, 18.0f, 11.2f},
                      kRustMetal, SurfaceKind::FacadeTrim, 0.98f);
        addDecorPrism(Vector3{sx, 14.2f, 71.2f}, Vector3{11.8f, 1.2f, 11.8f},
                      kFadedHazard, SurfaceKind::Metal, 1.0f);
        addDecorPrism(Vector3{sx, 19.6f, 71.2f}, Vector3{10.6f, 3.4f, 10.6f},
                      kDarkRust, SurfaceKind::Metal, 0.34f);
    }
    // Elevated catwalk bridge linking the 3 propellant silos
    addDecorBox(Vector3{-394.0f, 18.2f, 71.2f}, Vector3{44.0f, 0.6f, 2.4f},
                kWeatheredSteel, SurfaceKind::Metal);
    // Overhead rusted propellant feed pipe running from silos into Rocket Foundry!
    addDecorBox(Vector3{-394.0f, 13.5f, 44.0f}, Vector3{2.4f, 2.4f, 48.0f},
                kDarkRust, SurfaceKind::Metal);
    for (const float pz : {30.0f, 44.0f, 58.0f}) {
        addDecorPrism(Vector3{-394.0f, 6.75f, pz}, Vector3{1.1f, 13.5f, 1.1f},
                      kWeatheredSteel, SurfaceKind::Metal, 0.85f);
    }

    // Scattered weathered weapon-crate stacks & rusted industrial containers in the yard.
    addSolidVisual(Vector3{-346.0f, 0.0f, -96.0f}, Vector3{-336.0f, 3.6f, -82.0f},
                   kRustMetal, SurfaceKind::Metal);
    addSolidVisual(Vector3{-344.0f, 0.0f, 78.0f}, Vector3{-335.0f, 3.4f, 92.0f},
                   kWeatheredSteel, SurfaceKind::Metal);
}

void WeaponsFactorySystem::buildPatrolRoutes() {
    patrols_.clear();

    // --- Building 0: Handgun Plant (2 Small + 1 Medium) ---
    // Interior: x in [-320, -280], z in [-92, -40], conveyor x in [-302, -294] z in [-80, -54],
    // Ramp 0: x in [-319.6, -312.0], z: -83 -> -49 (y: 0 -> 13).
    const std::vector<Vector3> handgunLoop = {
        Vector3{-286.0f, 0.0f, -44.0f},
        Vector3{-286.0f, 0.0f, -87.0f},
        Vector3{-315.8f, 0.0f, -87.0f},          // Ramp 0 foot
        Vector3{-315.8f, kFloorHeight, -44.0f},  // Ramp 0 top (Floor 1)
        Vector3{-286.0f, kFloorHeight, -44.0f},
        Vector3{-286.0f, kFloorHeight, -87.0f},
        Vector3{-308.0f, kFloorHeight, -87.0f},
        Vector3{-308.0f, kFloorHeight, -44.0f},
        Vector3{-315.8f, kFloorHeight, -44.0f},  // Down Ramp 0
        Vector3{-315.8f, 0.0f, -87.0f},
    };
    // 3 spawns inside/around Handgun Plant (> 22u apart, all ground-walkable):
    patrols_.push_back(PatrolAssignment{0, RobotClass::Standard,
                                        Vector3{-286.0f, 0.0f, -44.0f}, handgunLoop});
    patrols_.push_back(PatrolAssignment{0, RobotClass::Standard,
                                        Vector3{-286.0f, 0.0f, -87.0f},
                                        {handgunLoop[2], handgunLoop[3], handgunLoop[4],
                                         handgunLoop[5], handgunLoop[8], handgunLoop[9],
                                         handgunLoop[0], handgunLoop[1]}});
    patrols_.push_back(PatrolAssignment{0, RobotClass::Heavy,
                                        Vector3{-315.8f, 0.0f, -87.0f},
                                        {handgunLoop[3], handgunLoop[4], handgunLoop[5],
                                         handgunLoop[6], handgunLoop[7], handgunLoop[8],
                                         handgunLoop[9], handgunLoop[1], handgunLoop[0]}});

    // --- Building 1: Rifle Arsenal (1 Small + 2 Medium) ---
    // Interior: x in [-328, -276], z in [+28, +98], lathe x in [-307, -298] z in [42, 84],
    // Ramp 0: x in [-327.6, -320.0], z: 40 -> 74 (0 -> 13),
    // Ramp 1: x in [-283.6, -276.0], z: 80 -> 46 (13 -> 26).
    const std::vector<Vector3> rifleLoop = {
        Vector3{-288.0f, 0.0f, 34.0f},
        Vector3{-288.0f, 0.0f, 92.0f},
        Vector3{-314.0f, 0.0f, 92.0f},
        Vector3{-314.0f, 0.0f, 34.0f},
        Vector3{-323.8f, 0.0f, 34.0f},                // Ramp 0 foot
        Vector3{-323.8f, kFloorHeight, 88.0f},        // Ramp 0 top (Floor 1)
        Vector3{-279.8f, kFloorHeight, 88.0f},        // Ramp 1 foot (Floor 1)
        Vector3{-279.8f, kFloorHeight * 2.0f, 34.0f}, // Ramp 1 top (Floor 2)
        Vector3{-316.0f, kFloorHeight * 2.0f, 34.0f},
        Vector3{-316.0f, kFloorHeight * 2.0f, 90.0f},
        Vector3{-290.0f, kFloorHeight * 2.0f, 90.0f},
        Vector3{-290.0f, kFloorHeight * 2.0f, 34.0f},
        Vector3{-279.8f, kFloorHeight * 2.0f, 34.0f}, // Down Ramp 1
        Vector3{-279.8f, kFloorHeight, 88.0f},
        Vector3{-323.8f, kFloorHeight, 88.0f},        // Down Ramp 0
        Vector3{-323.8f, 0.0f, 34.0f},
    };
    patrols_.push_back(PatrolAssignment{1, RobotClass::Heavy,
                                        Vector3{-288.0f, 0.0f, 34.0f}, rifleLoop});
    patrols_.push_back(PatrolAssignment{1, RobotClass::Standard,
                                        Vector3{-288.0f, 0.0f, 92.0f},
                                        {rifleLoop[2], rifleLoop[3], rifleLoop[4], rifleLoop[5],
                                         rifleLoop[6], rifleLoop[7], rifleLoop[8], rifleLoop[12],
                                         rifleLoop[13], rifleLoop[14], rifleLoop[15], rifleLoop[0]}});
    patrols_.push_back(PatrolAssignment{1, RobotClass::Heavy,
                                        Vector3{-323.8f, 0.0f, 34.0f},
                                        {rifleLoop[5], rifleLoop[6], rifleLoop[7], rifleLoop[8],
                                         rifleLoop[9], rifleLoop[10], rifleLoop[11], rifleLoop[12],
                                         rifleLoop[13], rifleLoop[14], rifleLoop[15], rifleLoop[0],
                                         rifleLoop[1]}});

    // --- Building 2: Shoulder Rocket Foundry (2 Small + 1 Medium) ---
    // Interior: x in [-426, -356], z in [-84, +18], conveyor x in [-398, -384] z in [-64, -12],
    // Ramp 0: x in [-425.6, -417.6], z: -66 -> -30 (0 -> 13),
    // Ramp 1: x in [-364.0, -356.0], z: -18 -> -54 (13 -> 26).
    const std::vector<Vector3> rocketLoop = {
        Vector3{-370.0f, 0.0f, 8.0f},
        Vector3{-370.0f, 0.0f, -76.0f},
        Vector3{-421.6f, 0.0f, -76.0f},                // Ramp 0 foot
        Vector3{-421.6f, kFloorHeight, -12.0f},        // Ramp 0 top (Floor 1)
        Vector3{-360.0f, kFloorHeight, -12.0f},        // Ramp 1 foot (Floor 1)
        Vector3{-360.0f, kFloorHeight * 2.0f, -72.0f}, // Ramp 1 top (Floor 2)
        Vector3{-412.0f, kFloorHeight * 2.0f, -72.0f},
        Vector3{-412.0f, kFloorHeight * 2.0f, 6.0f},
        Vector3{-372.0f, kFloorHeight * 2.0f, 6.0f},
        Vector3{-372.0f, kFloorHeight * 2.0f, -72.0f},
        Vector3{-360.0f, kFloorHeight * 2.0f, -72.0f}, // Down Ramp 1
        Vector3{-360.0f, kFloorHeight, -12.0f},
        Vector3{-421.6f, kFloorHeight, -12.0f},        // Down Ramp 0
        Vector3{-421.6f, 0.0f, -76.0f},
        Vector3{-410.0f, 0.0f, 8.0f},
    };
    patrols_.push_back(PatrolAssignment{2, RobotClass::Standard,
                                        Vector3{-370.0f, 0.0f, 8.0f}, rocketLoop});
    patrols_.push_back(PatrolAssignment{2, RobotClass::Heavy,
                                        Vector3{-370.0f, 0.0f, -76.0f},
                                        {rocketLoop[2], rocketLoop[3], rocketLoop[4], rocketLoop[5],
                                         rocketLoop[6], rocketLoop[7], rocketLoop[10], rocketLoop[11],
                                         rocketLoop[12], rocketLoop[13], rocketLoop[14], rocketLoop[0]}});
    patrols_.push_back(PatrolAssignment{2, RobotClass::Standard,
                                        Vector3{-421.6f, 0.0f, -76.0f},
                                        {rocketLoop[3], rocketLoop[4], rocketLoop[5], rocketLoop[6],
                                         rocketLoop[7], rocketLoop[8], rocketLoop[9], rocketLoop[10],
                                         rocketLoop[11], rocketLoop[12], rocketLoop[13], rocketLoop[14],
                                         rocketLoop[0], rocketLoop[1]}});
}

// --- Physics, Multi-Floor Ramp Height, Ceiling, and Raycast Queries ----------

bool WeaponsFactorySystem::inCompoundBoundsXZ(float x, float z, float margin) const {
    if (!spec_.enabled) return false;
    return x >= spec_.center.x - spec_.halfX - margin &&
           x <= spec_.center.x + spec_.halfX + margin &&
           z >= spec_.center.z - spec_.halfZ - margin &&
           z <= spec_.center.z + spec_.halfZ + margin;
}

void WeaponsFactorySystem::collide(Vector3& pos, float radius, float bodyTop) const {
    if (!spec_.enabled || !inCompoundBoundsXZ(pos.x, pos.z, radius + 10.0f)) return;

    for (const SolidZone& z : solidZones_) {
        if (pos.x + radius < z.bounds.min.x || pos.x - radius > z.bounds.max.x ||
            pos.z + radius < z.bounds.min.z || pos.z - radius > z.bounds.max.z) {
            continue;
        }
        for (size_t i = z.beginIdx; i < z.endIdx; ++i) {
            const SolidBox& b = solids_[i];
            if (b.max.y <= pos.y + 0.12f) continue;
            if (b.min.y >= pos.y + bodyTop - 0.05f) continue;
            if (b.walkableTop &&
                pos.x >= b.min.x && pos.x <= b.max.x &&
                pos.z >= b.min.z && pos.z <= b.max.z) {
                continue;
            }
            const Vector3 center{(b.min.x + b.max.x) * 0.5f, 0.0f, (b.min.z + b.max.z) * 0.5f};
            const Vector3 half{(b.max.x - b.min.x) * 0.5f, 0.0f, (b.max.z - b.min.z) * 0.5f};
            geom::pushOutCircleObbXz(pos, radius, center, half, 0.0f);
        }
    }
}

bool WeaponsFactorySystem::isBlockedXZ(const Vector3& pos, float radius,
                                       float levelY, float bodyTop) const {
    if (!spec_.enabled || !inCompoundBoundsXZ(pos.x, pos.z, radius + 10.0f)) return false;

    for (const SolidZone& z : solidZones_) {
        if (pos.x + radius < z.bounds.min.x || pos.x - radius > z.bounds.max.x ||
            pos.z + radius < z.bounds.min.z || pos.z - radius > z.bounds.max.z) {
            continue;
        }
        for (size_t i = z.beginIdx; i < z.endIdx; ++i) {
            const SolidBox& b = solids_[i];
            if (levelY < 0.25f && !b.blocksNav) continue;
            if (b.max.y <= levelY + 0.15f) continue;
            if (b.min.y >= levelY + bodyTop - 0.05f) continue;
            if (b.walkableTop &&
                pos.x >= b.min.x && pos.x <= b.max.x &&
                pos.z >= b.min.z && pos.z <= b.max.z) {
                continue;
            }
            if (pos.x + radius > b.min.x && pos.x - radius < b.max.x &&
                pos.z + radius > b.min.z && pos.z - radius < b.max.z) {
                return true;
            }
        }
    }
    return false;
}

float WeaponsFactorySystem::groundHeight(const Vector3& pos, float bodyY, float stepUp,
                                         bool* blockedOut) const {
    if (blockedOut != nullptr) *blockedOut = false;
    if (!spec_.enabled || !inCompoundBoundsXZ(pos.x, pos.z, 4.0f)) return 0.0f;

    float best = 0.0f;
    constexpr float kMargin = 0.25f;

    for (const SolidBox& b : solids_) {
        if (!b.walkableTop) continue;
        if (pos.x < b.min.x - kMargin || pos.x > b.max.x + kMargin ||
            pos.z < b.min.z - kMargin || pos.z > b.max.z + kMargin) {
            continue;
        }
        if (b.max.y <= bodyY + stepUp && b.max.y > best) {
            best = b.max.y;
        }
    }

    for (const RampSlab& r : ramps_) {
        const float zMin = std::min(r.zStart, r.zEnd);
        const float zMax = std::max(r.zStart, r.zEnd);
        if (pos.x < r.xMin - kMargin || pos.x > r.xMax + kMargin ||
            pos.z < zMin - kMargin || pos.z > zMax + kMargin) {
            continue;
        }
        const float ry = rampHeightAtZ(r, pos.z);
        if (ry <= bodyY + stepUp + 0.15f) {
            if (ry > best) best = ry;
        } else if (bodyY >= r.yStart - 0.5f && bodyY < ry - stepUp - 0.15f &&
                   ry - bodyY < 3.5f) {
            if (blockedOut != nullptr) *blockedOut = true;
        }
    }
    return best;
}

float WeaponsFactorySystem::ceilingAbove(const Vector3& pos, float fromY) const {
    if (!spec_.enabled || !inCompoundBoundsXZ(pos.x, pos.z, 4.0f)) return 1.0e30f;

    float best = 1.0e30f;
    for (const SolidBox& b : solids_) {
        if (!b.ceilingBlock) continue;
        if (pos.x < b.min.x || pos.x > b.max.x ||
            pos.z < b.min.z || pos.z > b.max.z) {
            continue;
        }
        if (b.min.y > fromY + 0.1f && b.min.y < best) {
            best = b.min.y;
        }
    }
    return best;
}

bool WeaponsFactorySystem::rayHit(const Ray& ray, float maxDistance,
                                  float& hitDistOut, Vector3* normalOut) const {
    if (!spec_.enabled || maxDistance <= 0.0f) return false;

    const BoundingBox compoundBox{
        Vector3{spec_.center.x - spec_.halfX - 10.0f, -1.0f,
                spec_.center.z - spec_.halfZ - 10.0f},
        Vector3{spec_.center.x + spec_.halfX + 10.0f, 65.0f,
                spec_.center.z + spec_.halfZ + 10.0f},
    };
    if (geom::rayAabb(ray.position, ray.direction, compoundBox, maxDistance) < 0.0f) {
        return false;
    }

    bool hit = false;
    float bestT = maxDistance;
    Vector3 bestNormal{0.0f, 1.0f, 0.0f};

    for (const SolidZone& z : solidZones_) {
        if (geom::rayAabb(ray.position, ray.direction, z.bounds, bestT) < 0.0f) continue;
        for (size_t i = z.beginIdx; i < z.endIdx; ++i) {
            const BoundingBox box{solids_[i].min, solids_[i].max};
            const float t = geom::rayAabb(ray.position, ray.direction, box, bestT);
            if (t >= 0.0f && t < bestT) {
                hit = true;
                bestT = t;
                if (normalOut != nullptr) {
                    const Vector3 pt =
                        Vector3Add(ray.position, Vector3Scale(ray.direction, t));
                    bestNormal = boxFaceNormalAt(box, pt);
                }
            }
        }
    }

    for (const RampSlab& r : ramps_) {
        if (rayHitRamp(r, ray, maxDistance, bestT, bestNormal)) {
            hit = true;
        }
    }

    if (hit) {
        hitDistOut = bestT;
        if (normalOut != nullptr) *normalOut = bestNormal;
    }
    return hit;
}

// --- Rendering (Baked Static Mesh Cache + Emissive Industrial Glows) ---------

void WeaponsFactorySystem::ensureStaticCache(const LightingSystem& /*lighting*/) const {
    if (staticCache_) return;

    struct Acc {
        std::vector<float> pos;
        std::vector<float> nrm;
        std::vector<float> uv;
        std::vector<unsigned char> col;
        std::vector<unsigned short> idx;
    };
    Acc acc[kSurfaceKindCount];

    for (const VisualBox& vb : staticVisuals_) {
        if (vb.emissive) continue;
        const int sIdx = static_cast<int>(vb.surface);
        Acc& a = acc[sIdx];
        const int neededVerts = vb.isPrism ? 48 : LightingSystem::kCubeVertexCount;
        if (a.pos.size() / 3 + static_cast<size_t>(neededVerts) >= 65500) continue;

        if (vb.isPrism) {
            const float tileSize = LightingSystem::tileSizeFor(vb.surface);
            const float rx0 = vb.size.x * 0.5f;
            const float rz0 = vb.size.z * 0.5f;
            const float rx1 = rx0 * std::clamp(vb.taper, 0.05f, 1.4f);
            const float rz1 = rz0 * std::clamp(vb.taper, 0.05f, 1.4f);
            const float y0 = vb.center.y - vb.size.y * 0.5f;
            const float y1 = vb.center.y + vb.size.y * 0.5f;
            const float slopeY = (rx0 - rx1) / std::max(0.1f, vb.size.y);
            const float cosY = std::cos(vb.yaw);
            const float sinY = std::sin(vb.yaw);

            const auto pushVert = [&](const Vector3& p, const Vector3& n, float u, float v) {
                const float aoMul =
                    (0.76f + 0.24f * std::clamp(p.y / 3.8f, 0.0f, 1.0f)) *
                    (n.y < -0.5f ? 0.78f : 1.0f);
                a.pos.push_back(p.x); a.pos.push_back(p.y); a.pos.push_back(p.z);
                a.nrm.push_back(n.x); a.nrm.push_back(n.y); a.nrm.push_back(n.z);
                a.uv.push_back(u);    a.uv.push_back(v);
                a.col.push_back(static_cast<unsigned char>(std::clamp(vb.color.r * aoMul, 0.0f, 255.0f)));
                a.col.push_back(static_cast<unsigned char>(std::clamp(vb.color.g * aoMul, 0.0f, 255.0f)));
                a.col.push_back(static_cast<unsigned char>(std::clamp(vb.color.b * aoMul, 0.0f, 255.0f)));
                a.col.push_back(vb.color.a);
            };
            const auto pushQuad = [&](unsigned short base) {
                a.idx.push_back(base); a.idx.push_back(static_cast<unsigned short>(base + 1));
                a.idx.push_back(static_cast<unsigned short>(base + 2));
                a.idx.push_back(base); a.idx.push_back(static_cast<unsigned short>(base + 2));
                a.idx.push_back(static_cast<unsigned short>(base + 3));
            };

            constexpr int kSides = 8;
            Vector3 bPts[kSides], tPts[kSides], sNrm[kSides];
            for (int k = 0; k < kSides; ++k) {
                const float ang = (2.0f * PI * static_cast<float>(k)) / static_cast<float>(kSides);
                const float ca = std::cos(ang), sa = std::sin(ang);
                const float lx0 = ca * rx0, lz0 = sa * rz0;
                const float lx1 = ca * rx1, lz1 = sa * rz1;
                bPts[k] = Vector3{vb.center.x + lx0 * cosY + lz0 * sinY, y0,
                                  vb.center.z - lx0 * sinY + lz0 * cosY};
                tPts[k] = Vector3{vb.center.x + lx1 * cosY + lz1 * sinY, y1,
                                  vb.center.z - lx1 * sinY + lz1 * cosY};
                const Vector3 ln = Vector3Normalize(Vector3{ca, slopeY, sa});
                sNrm[k] = Vector3{ln.x * cosY + ln.z * sinY, ln.y,
                                  -ln.x * sinY + ln.z * cosY};
            }
            const float circum = 2.0f * PI * std::max(rx0, rz0);
            for (int k = 0; k < kSides; ++k) {
                const int kn = (k + 1) % kSides;
                const unsigned short base = static_cast<unsigned short>(a.pos.size() / 3);
                const float u0 = (static_cast<float>(k) / static_cast<float>(kSides)) * (circum / tileSize);
                const float u1 = (static_cast<float>(k + 1) / static_cast<float>(kSides)) * (circum / tileSize);
                pushVert(bPts[kn], sNrm[kn], u1, y0 / tileSize);
                pushVert(bPts[k],  sNrm[k],  u0, y0 / tileSize);
                pushVert(tPts[k],  sNrm[k],  u0, y1 / tileSize);
                pushVert(tPts[kn], sNrm[kn], u1, y1 / tileSize);
                pushQuad(base);
            }
            const Vector3 topC{vb.center.x, y1, vb.center.z};
            const Vector3 upN{0.0f, 1.0f, 0.0f};
            for (int q = 0; q < 4; ++q) {
                const int k0 = q * 2, k1 = (k0 + 1) % kSides, k2 = (k0 + 2) % kSides;
                const unsigned short base = static_cast<unsigned short>(a.pos.size() / 3);
                pushVert(topC,     upN, topC.x / tileSize,     topC.z / tileSize);
                pushVert(tPts[k2], upN, tPts[k2].x / tileSize, tPts[k2].z / tileSize);
                pushVert(tPts[k1], upN, tPts[k1].x / tileSize, tPts[k1].z / tileSize);
                pushVert(tPts[k0], upN, tPts[k0].x / tileSize, tPts[k0].z / tileSize);
                pushQuad(base);
            }
            continue;
        }

        Vector3 vPos[LightingSystem::kCubeVertexCount];
        Vector3 vNrm[LightingSystem::kCubeVertexCount];
        Vector2 vUv[LightingSystem::kCubeVertexCount];
        const bool groundSeated =
            vb.pitch == 0.0f && vb.roll == 0.0f && (vb.center.y - vb.size.y * 0.5f) <= 0.12f;
        const uint8_t mask = groundSeated ? LightingSystem::kFaceNoBottom
                                          : LightingSystem::kFaceAll;
        const int vCount = LightingSystem::writeCubeVerticesMasked(
            vb.center, vb.size, vb.yaw, vb.pitch, vb.roll,
            LightingSystem::tileSizeFor(vb.surface), vb.taper, mask, vPos, vNrm, vUv);

        const unsigned short base = static_cast<unsigned short>(a.pos.size() / 3);
        for (int i = 0; i < vCount; ++i) {
            const float aoMul =
                (0.78f + 0.22f * std::clamp(vPos[i].y / 3.8f, 0.0f, 1.0f)) *
                (vNrm[i].y < -0.5f ? 0.78f : 1.0f);
            a.pos.push_back(vPos[i].x); a.pos.push_back(vPos[i].y); a.pos.push_back(vPos[i].z);
            a.nrm.push_back(vNrm[i].x); a.nrm.push_back(vNrm[i].y); a.nrm.push_back(vNrm[i].z);
            a.uv.push_back(vUv[i].x);   a.uv.push_back(vUv[i].y);
            a.col.push_back(static_cast<unsigned char>(std::clamp(vb.color.r * aoMul, 0.0f, 255.0f)));
            a.col.push_back(static_cast<unsigned char>(std::clamp(vb.color.g * aoMul, 0.0f, 255.0f)));
            a.col.push_back(static_cast<unsigned char>(std::clamp(vb.color.b * aoMul, 0.0f, 255.0f)));
            a.col.push_back(vb.color.a);
        }
        const int faceCount = vCount / 4;
        for (int face = 0; face < faceCount; ++face) {
            const unsigned short fb = static_cast<unsigned short>(base + face * 4);
            a.idx.push_back(fb);     a.idx.push_back(static_cast<unsigned short>(fb + 1));
            a.idx.push_back(static_cast<unsigned short>(fb + 2));
            a.idx.push_back(fb);     a.idx.push_back(static_cast<unsigned short>(fb + 2));
            a.idx.push_back(static_cast<unsigned short>(fb + 3));
        }
    }

    auto cache = std::make_unique<StaticCubeMeshCache>();
    for (int s = 0; s < kSurfaceKindCount; ++s) {
        const Acc& a = acc[s];
        if (a.pos.empty()) continue;
        Mesh m{};
        m.vertexCount = static_cast<int>(a.pos.size() / 3);
        m.triangleCount = static_cast<int>(a.idx.size() / 3);
        m.vertices = static_cast<float*>(RL_MALLOC(a.pos.size() * sizeof(float)));
        m.normals = static_cast<float*>(RL_MALLOC(a.nrm.size() * sizeof(float)));
        m.texcoords = static_cast<float*>(RL_MALLOC(a.uv.size() * sizeof(float)));
        m.colors = static_cast<unsigned char*>(RL_MALLOC(a.col.size()));
        m.indices = static_cast<unsigned short*>(RL_MALLOC(a.idx.size() * sizeof(unsigned short)));
        std::memcpy(m.vertices, a.pos.data(), a.pos.size() * sizeof(float));
        std::memcpy(m.normals, a.nrm.data(), a.nrm.size() * sizeof(float));
        std::memcpy(m.texcoords, a.uv.data(), a.uv.size() * sizeof(float));
        std::memcpy(m.colors, a.col.data(), a.col.size());
        std::memcpy(m.indices, a.idx.data(), a.idx.size() * sizeof(unsigned short));
        UploadMesh(&m, false);
        cache->meshes[s] = m;
    }
    staticCache_ = std::move(cache);
}

void WeaponsFactorySystem::draw(const LightingSystem& lighting,
                                const geom::Frustum* frustum,
                                const Vector3& cameraPos, float /*timeSec*/) const {
    if (!spec_.enabled) return;

    const float radius = std::hypot(spec_.halfX, spec_.halfZ) + 25.0f;
    if (Vector3Distance(cameraPos, spec_.center) > LightingSystem::kFogEnd + radius) {
        return;
    }
    if (frustum != nullptr && !frustum->intersectsSphere(spec_.center, radius)) {
        return;
    }

    ensureStaticCache(lighting);
    if (staticCache_) {
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            if (staticCache_->meshes[s].vertexCount > 0) {
                lighting.queueStaticCubeMesh(staticCache_->meshes[s],
                                             static_cast<SurfaceKind>(s));
            }
        }
    }

    const float fogSq = (LightingSystem::kFogEnd + 20.0f) * (LightingSystem::kFogEnd + 20.0f);
    for (const VisualBox& vb : staticVisuals_) {
        if (!vb.emissive) continue;
        if (Vector3DistanceSqr(cameraPos, vb.center) > fogSq) continue;
        lighting.drawCube(vb.center, vb.size, vb.color, vb.yaw, true,
                          vb.emissiveScale, vb.pitch);
    }
}
