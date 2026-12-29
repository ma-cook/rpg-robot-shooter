#include "world/Arena.hpp"

#include "math/Geom.hpp"
#include "robot/RobotFactory.hpp"
#include "world/BuildingFactory.hpp"
#include "world/CentralTowerSystem.hpp"
#include "world/CityLayout.hpp"
#include "world/LightingSystem.hpp"
#include "world/MilitaryBaseSystem.hpp"
#include "world/NorthFrontierSystem.hpp"
#include "world/RaisedRailwaySystem.hpp"
#include "world/ShippingContainerSystem.hpp"
#include "world/WeaponsFactorySystem.hpp"

#include <algorithm>
#include <cmath>

namespace {
constexpr float kMinObstacleFootprint = 0.5f;
/** Edge slack for slab support/underside queries (matches Highway surfaces). */
constexpr float kFloorSurfaceMargin = 0.25f;

int gridDimension(float arenaSize) {
    return std::max(1, static_cast<int>(std::ceil(std::max(24.0f, arenaSize) /
                                                 24.0f)));
}

// Colors calibrated for CC0 PBR diffuse textures (sand, asphalt, sidewalk, concrete).
constexpr unsigned int kColRoad     = 0xd8d6d2;  // weathered asphalt tint
constexpr unsigned int kColSidewalk = 0xdad6ce;  // concrete paving slab tint
constexpr unsigned int kColCurb     = 0x9c9a96;  // beveled curbstone trim
constexpr unsigned int kColMarking  = 0xd2c8a8;  // faded road paint
constexpr unsigned int kColWall     = 0x7a8088;  // concrete perimeter wall
constexpr unsigned int kColSand     = 0xb49670;  // warm brownish wasteland sand
}  // namespace

Arena::Arena(float arenaSize, float northExtension, float southExtension)
    : arenaSize_(std::max(24.0f, arenaSize)),
      northExtension_(std::max(0.0f, northExtension)),
      southExtension_(std::max(0.0f, southExtension)),
      gridDim_(gridDimension(arenaSize_)),
      grid_(static_cast<size_t>(gridDim_) * static_cast<size_t>(gridDim_)) {
    rayGrid_.resize(static_cast<size_t>(gridDim_) * static_cast<size_t>(gridDim_));
    const float half = arenaSize_ * 0.5f;
    const float zMin = -half - southExtension_;
    const float zMax = half + northExtension_;

    // --- Boundary walls ------------------------------------------------------
    const float wallLenX = arenaSize_ + kWallThickness * 2.0f;
    const float wallOff = half + kWallThickness * 0.5f;
    const float southWallOff = -zMin + kWallThickness * 0.5f;
    const float northWallOff = zMax + kWallThickness * 0.5f;
    obstacles_.push_back(BoundingBox{
        Vector3{-wallLenX * 0.5f, 0.0f, -southWallOff - kWallThickness * 0.5f},
        Vector3{wallLenX * 0.5f, kWallHeight, -southWallOff + kWallThickness * 0.5f}});
    obstacles_.push_back(BoundingBox{
        Vector3{-wallLenX * 0.5f, 0.0f, northWallOff - kWallThickness * 0.5f},
        Vector3{wallLenX * 0.5f, kWallHeight, northWallOff + kWallThickness * 0.5f}});
    obstacles_.push_back(BoundingBox{
        Vector3{-wallOff - kWallThickness * 0.5f, 0.0f, -southWallOff - kWallThickness * 0.5f},
        Vector3{-wallOff + kWallThickness * 0.5f, kWallHeight, northWallOff + kWallThickness * 0.5f}});
    obstacles_.push_back(BoundingBox{
        Vector3{wallOff - kWallThickness * 0.5f, 0.0f, -southWallOff - kWallThickness * 0.5f},
        Vector3{wallOff + kWallThickness * 0.5f, kWallHeight, northWallOff + kWallThickness * 0.5f}});
}

Arena::~Arena() = default;

void Arena::init(LightingSystem* /*lighting*/) {
    // Fog is handled by the lighting shader
}

void Arena::configureLayout(const CityLayout& layout) {
    roads_.clear();
    grassPatches_.clear();
    hills_ = layout.hills;
    basement_ = layout.basement;
    basementGateOpenFrac_ = 0.0f;
    circularRoad_ = layout.circularRoad;
    northFrontierSpec_ = layout.northFrontier;
    groundTiles_.clear();
    basementCache_.reset();
    drawCachesBuilt_ = false;
    roads_.reserve(layout.roads.size());
    grassPatches_.reserve(layout.grass.size());
    for (const CityRoad& road : layout.roads) {
        roads_.push_back(RoadSegment{road.center, road.half, road.yaw});
    }
    for (const CityGrassPatch& patch : layout.grass) {
        grassPatches_.push_back(GrassPatch{patch.center, patch.half});
    }
}

bool Arena::inBasementSideRoom(float x, float z, float margin) const {
    if (!basement_.enabled || !basement_.hasSideRoom) return false;
    return x >= basement_.sideRoomMinX - margin &&
           x <= basement_.sideRoomMaxX + margin &&
           z >= basement_.sideRoomMinZ - margin &&
           z <= basement_.sideRoomMaxZ + margin;
}

bool Arena::inBasementAllySideRoom(float x, float z, float margin) const {
    if (!basement_.enabled || !basement_.hasAllySideRoom) return false;
    return x >= basement_.allyRoomMinX - margin &&
           x <= basement_.allyRoomMaxX + margin &&
           z >= basement_.allyRoomMinZ - margin &&
           z <= basement_.allyRoomMaxZ + margin;
}

void Arena::updateBasement(float dt, const std::vector<Vector3>& robotPositions) {
    if (!basement_.enabled || !basement_.hasGate || dt <= 0.0f) return;
    constexpr float kTriggerRadius = 36.0f;
    constexpr float kTriggerSq = kTriggerRadius * kTriggerRadius;
    constexpr float kOpenSpeed = 1.05f;
    const float gateX = basement_.rampX;
    const float gateZ = basement_.rampBottomZ;
    bool shouldOpen = false;
    for (const Vector3& rp : robotPositions) {
        if (rp.y > -1.0f) continue;  // only trigger for robots descending ramp or underground
        const float dx = rp.x - gateX;
        const float dz = rp.z - gateZ;
        if (dx * dx + dz * dz <= kTriggerSq) {
            shouldOpen = true;
            break;
        }
    }
    const float target = shouldOpen ? 1.0f : 0.0f;
    if (basementGateOpenFrac_ < target) {
        basementGateOpenFrac_ = std::min(target, basementGateOpenFrac_ + kOpenSpeed * dt);
    } else if (basementGateOpenFrac_ > target) {
        basementGateOpenFrac_ = std::max(target, basementGateOpenFrac_ - kOpenSpeed * 0.72f * dt);
    }
}

bool Arena::inBasementRampOpening(float x, float z, float margin) const {
    if (!basement_.enabled) return false;
    return z >= basement_.rampTopZ - margin &&
           z <= basement_.rampBottomZ + margin &&
           std::fabs(x - basement_.rampX) <= basement_.rampHalfWidth + margin;
}

float Arena::basementRampY(float z) const {
    if (!basement_.enabled) return 0.0f;
    const float span = std::max(1.0f, basement_.rampBottomZ - basement_.rampTopZ);
    const float t = std::clamp((basement_.rampBottomZ - z) / span, 0.0f, 1.0f);
    return basement_.floorY * (1.0f - t);
}

float Arena::basementGroundHeight(const Vector3& pos, float bodyY, float stepUp,
                                  bool* blockedOut) const {
    if (blockedOut != nullptr) *blockedOut = false;
    // Also check HQ & Weapons Factory interior ramp side-walls.
    if (militaryBase_ != nullptr && militaryBase_->enabled() && bodyY >= -0.45f) {
        bool baseBlocked = false;
        (void)militaryBase_->groundHeight(pos, bodyY, stepUp, &baseBlocked);
        if (baseBlocked && blockedOut != nullptr) *blockedOut = true;
    }
    if (southMilitaryBase_ != nullptr && southMilitaryBase_->enabled() && bodyY >= -0.45f) {
        bool baseBlocked = false;
        (void)southMilitaryBase_->groundHeight(pos, bodyY, stepUp, &baseBlocked);
        if (baseBlocked && blockedOut != nullptr) *blockedOut = true;
    }
    if (centralTower_ != nullptr && centralTower_->enabled() && bodyY >= -0.45f) {
        bool towerBlocked = false;
        (void)centralTower_->groundHeight(pos, bodyY, stepUp, &towerBlocked);
        if (towerBlocked && blockedOut != nullptr) *blockedOut = true;
    }
    if (weaponsFactory_ != nullptr && weaponsFactory_->enabled() && bodyY >= -0.45f) {
        bool factoryBlocked = false;
        (void)weaponsFactory_->groundHeight(pos, bodyY, stepUp, &factoryBlocked);
        if (factoryBlocked && blockedOut != nullptr) *blockedOut = true;
    }
    if (northFrontier_ != nullptr && northFrontier_->enabled() &&
        pos.z > northFrontier_->spec().southRimZ &&
        pos.z < northFrontier_->spec().northRimZ) {
        return northFrontier_->groundHeight(pos, bodyY, stepUp);
    }
    if (!basement_.enabled) return 0.0f;

    const bool onRampFootprint =
        pos.z >= basement_.rampTopZ - 0.35f &&
        pos.z <= basement_.rampBottomZ + 0.35f &&
        std::fabs(pos.x - basement_.rampX) <= basement_.rampHalfWidth + 0.25f;
    if (onRampFootprint) {
        const float ry = basementRampY(pos.z);
        if (ry > bodyY + stepUp + 0.25f) {
            if (blockedOut != nullptr) *blockedOut = true;
            return basement_.floorY;
        }
        return ry;
    }

    if (bodyY < basement_.ceilingY + 0.35f) {
        return basement_.floorY;
    }
    return 0.0f;
}

float Arena::basementCeilingAbove(const Vector3& pos, float fromY) const {
    float best = 1.0e30f;
    if (militaryBase_ != nullptr && militaryBase_->enabled()) {
        best = std::min(best, militaryBase_->ceilingAbove(pos, fromY));
    }
    if (southMilitaryBase_ != nullptr && southMilitaryBase_->enabled()) {
        best = std::min(best, southMilitaryBase_->ceilingAbove(pos, fromY));
    }
    if (centralTower_ != nullptr && centralTower_->enabled()) {
        best = std::min(best, centralTower_->ceilingAbove(pos, fromY));
    }
    if (weaponsFactory_ != nullptr && weaponsFactory_->enabled()) {
        best = std::min(best, weaponsFactory_->ceilingAbove(pos, fromY));
    }
    if (raisedRailway_ != nullptr && raisedRailway_->enabled()) {
        best = std::min(best, raisedRailway_->ceilingAbove(pos, fromY));
    }
    if (northFrontier_ != nullptr && northFrontier_->enabled()) {
        best = std::min(best, northFrontier_->ceilingAbove(pos, fromY));
    }
    if (!basement_.enabled) return best;
    if (fromY >= basement_.ceilingY) return best;
    if (inBasementRampOpening(pos.x, pos.z, -0.15f)) return best;
    return std::min(best, basement_.ceilingY);
}

bool Arena::rayHitBasement(const Ray& ray, float maxDistance, float& hitDistOut,
                           Vector3* normalOut) const {
    if (maxDistance <= 0.0f) return false;

    bool hit = false;
    float bestT = maxDistance;
    Vector3 bestNormal{0.0f, 1.0f, 0.0f};

    // Test North & South Military Base + East Weapons Factory walls, floors, and ramps.
    if (militaryBase_ != nullptr && militaryBase_->enabled()) {
        float baseT = bestT;
        Vector3 baseN{0.0f, 1.0f, 0.0f};
        if (militaryBase_->rayHit(ray, bestT, baseT, &baseN) && baseT < bestT) {
            hit = true;
            bestT = baseT;
            bestNormal = baseN;
        }
    }
    if (southMilitaryBase_ != nullptr && southMilitaryBase_->enabled()) {
        float baseT = bestT;
        Vector3 baseN{0.0f, 1.0f, 0.0f};
        if (southMilitaryBase_->rayHit(ray, bestT, baseT, &baseN) && baseT < bestT) {
            hit = true;
            bestT = baseT;
            bestNormal = baseN;
        }
    }
    if (centralTower_ != nullptr && centralTower_->enabled()) {
        float towerT = bestT;
        Vector3 towerN{0.0f, 1.0f, 0.0f};
        if (centralTower_->rayHit(ray, bestT, towerT, &towerN) && towerT < bestT) {
            hit = true;
            bestT = towerT;
            bestNormal = towerN;
        }
    }
    if (weaponsFactory_ != nullptr && weaponsFactory_->enabled()) {
        float facT = bestT;
        Vector3 facN{0.0f, 1.0f, 0.0f};
        if (weaponsFactory_->rayHit(ray, bestT, facT, &facN) && facT < bestT) {
            hit = true;
            bestT = facT;
            bestNormal = facN;
        }
    }
    if (raisedRailway_ != nullptr && raisedRailway_->enabled()) {
        float railT = bestT;
        Vector3 railN{0.0f, 1.0f, 0.0f};
        if (raisedRailway_->rayHit(ray, bestT, railT, &railN) && railT < bestT) {
            hit = true;
            bestT = railT;
            bestNormal = railN;
        }
    }
    if (northFrontier_ != nullptr && northFrontier_->enabled()) {
        float nfT = bestT;
        Vector3 nfN{0.0f, 1.0f, 0.0f};
        if (northFrontier_->rayHit(ray, bestT, nfT, &nfN) && nfT < bestT) {
            hit = true;
            bestT = nfT;
            bestNormal = nfN;
        }
    }
    if (shippingContainers_ != nullptr) {
        float scT = bestT;
        Vector3 scN{0.0f, 1.0f, 0.0f};
        if (shippingContainers_->rayHit(ray, bestT, scT, &scN) && scT < bestT) {
            hit = true;
            bestT = scT;
            bestNormal = scN;
        }
    }

    if (!basement_.enabled) {
        if (hit) {
            hitDistOut = bestT;
            if (normalOut != nullptr) *normalOut = bestNormal;
        }
        return hit;
    }

    const float xMin = basement_.center.x - basement_.halfX;
    const float xMax = basement_.center.x + basement_.halfX;
    const float zMin = basement_.center.z - basement_.halfZ;
    const float zMax = basement_.center.z + basement_.halfZ;
    const float fy = basement_.floorY;
    const float cy = basement_.ceilingY;
    const float rx0 = basement_.rampX - basement_.rampHalfWidth;
    const float rx1 = basement_.rampX + basement_.rampHalfWidth;
    const float rz0 = basement_.rampTopZ;
    const float rz1 = basement_.rampBottomZ;

    // Fast compound AABB early-out (includes both side rooms when enabled).
    const float boundMaxX =
        basement_.hasAllySideRoom ? std::max(xMax, basement_.allyRoomMaxX) : xMax;
    const float boundMaxZ =
        basement_.hasSideRoom ? std::max(zMax, basement_.sideRoomMaxZ) : zMax;
    const BoundingBox basementBounds{
        Vector3{xMin - 2.0f, fy - 2.0f, zMin - 2.0f},
        Vector3{boundMaxX + 2.0f, 1.5f, boundMaxZ + 2.0f}};
    if (geom::rayAabb(ray.position, ray.direction, basementBounds, bestT) < 0.0f) {
        if (hit) {
            hitDistOut = bestT;
            if (normalOut != nullptr) *normalOut = bestNormal;
        }
        return hit;
    }

    const auto testBox = [&](const BoundingBox& box) {
        const float t = geom::rayAabb(ray.position, ray.direction, box, bestT);
        if (t >= 0.0f && t < bestT) {
            hit = true;
            bestT = t;
            if (normalOut != nullptr) {
                const Vector3 pt = Vector3Add(ray.position, Vector3Scale(ray.direction, t));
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
                bestNormal = n;
            }
        }
    };

    // 1. Basement floor slab.
    testBox(BoundingBox{Vector3{xMin, fy - 1.5f, zMin}, Vector3{xMax, fy, zMax}});

    // 2. Ceiling slab (4 strips around the open ramp cutout).
    testBox(BoundingBox{Vector3{xMin, cy, zMin}, Vector3{rx0, 0.0f, zMax}});
    testBox(BoundingBox{Vector3{rx1, cy, zMin}, Vector3{xMax, 0.0f, zMax}});
    testBox(BoundingBox{Vector3{rx0, cy, zMin}, Vector3{rx1, 0.0f, rz0}});
    testBox(BoundingBox{Vector3{rx0, cy, rz1}, Vector3{rx1, 0.0f, zMax}});

    // 3. Four concrete perimeter walls (North wall split around North side-room archway;
    //    +X wall split around Ally side-room archway).
    constexpr float kWallT = 1.5f;
    testBox(BoundingBox{Vector3{xMin - kWallT, fy, zMin}, Vector3{xMin, 0.0f, zMax}});
    if (basement_.hasAllySideRoom) {
        const float ad0 = basement_.allyDoorCenterZ - basement_.allyDoorHalfW;
        const float ad1 = basement_.allyDoorCenterZ + basement_.allyDoorHalfW;
        const float arMaxX = basement_.allyRoomMaxX;
        const float arMinZ = basement_.allyRoomMinZ;
        const float arMaxZ = basement_.allyRoomMaxZ;
        testBox(BoundingBox{Vector3{xMax, fy, zMin}, Vector3{xMax + kWallT, 0.0f, ad0}});
        testBox(BoundingBox{Vector3{xMax, fy, ad1}, Vector3{xMax + kWallT, 0.0f, zMax}});
        testBox(BoundingBox{Vector3{xMax, fy + 16.5f, ad0}, Vector3{xMax + kWallT, 0.0f, ad1}});
        // Ally side-room floor, ceiling, outer walls, pillars, and second Small Robot Factory.
        testBox(BoundingBox{Vector3{xMax, fy - 1.5f, arMinZ}, Vector3{arMaxX, fy, arMaxZ}});
        testBox(BoundingBox{Vector3{xMax, cy, arMinZ}, Vector3{arMaxX, 0.0f, arMaxZ}});
        testBox(BoundingBox{Vector3{xMax, fy, arMinZ - kWallT}, Vector3{arMaxX, 0.0f, arMinZ}});
        testBox(BoundingBox{Vector3{xMax, fy, arMaxZ}, Vector3{arMaxX, 0.0f, arMaxZ + kWallT}});
        testBox(BoundingBox{Vector3{arMaxX, fy, arMinZ}, Vector3{arMaxX + kWallT, 0.0f, arMaxZ}});
        const float apHalf = basement_.pillarSize * 0.5f;
        for (const Vector3& p : basement_.allyRoomPillars) {
            testBox(BoundingBox{Vector3{p.x - apHalf, fy, p.z - apHalf},
                                Vector3{p.x + apHalf, cy, p.z + apHalf}});
        }
        const float fx = basement_.allyFactoryPos.x;
        const float fz = basement_.allyFactoryPos.z;
        testBox(BoundingBox{Vector3{fx + 18.0f, fy, fz - 16.0f},
                            Vector3{fx + 28.0f, fy + 16.0f, fz + 16.0f}});
        testBox(BoundingBox{Vector3{fx - 4.0f, fy, fz - 11.8f},
                            Vector3{fx + 16.0f, fy + 15.0f, fz - 9.2f}});
        testBox(BoundingBox{Vector3{fx - 4.0f, fy, fz + 9.2f},
                            Vector3{fx + 16.0f, fy + 15.0f, fz + 11.8f}});
    } else {
        testBox(BoundingBox{Vector3{xMax, fy, zMin}, Vector3{xMax + kWallT, 0.0f, zMax}});
    }
    testBox(BoundingBox{Vector3{xMin, fy, zMin - kWallT}, Vector3{xMax, 0.0f, zMin}});
    if (basement_.hasSideRoom) {
        const float doorHalf = basement_.sideDoorHalfW;
        const float srMinX = basement_.sideRoomMinX;
        const float srMaxX = basement_.sideRoomMaxX;
        const float srMaxZ = basement_.sideRoomMaxZ;
        // North wall flanking the 24u side-room archway + overhead lintel.
        testBox(BoundingBox{Vector3{xMin, fy, zMax}, Vector3{-doorHalf, 0.0f, zMax + kWallT}});
        testBox(BoundingBox{Vector3{doorHalf, fy, zMax}, Vector3{xMax, 0.0f, zMax + kWallT}});
        testBox(BoundingBox{Vector3{-doorHalf, fy + 16.5f, zMax}, Vector3{doorHalf, 0.0f, zMax + kWallT}});
        // Side-room floor, ceiling, outer walls, and pillars.
        testBox(BoundingBox{Vector3{srMinX, fy - 1.5f, zMax}, Vector3{srMaxX, fy, srMaxZ}});
        testBox(BoundingBox{Vector3{srMinX, cy, zMax}, Vector3{srMaxX, 0.0f, srMaxZ}});
        testBox(BoundingBox{Vector3{srMinX - kWallT, fy, zMax}, Vector3{srMinX, 0.0f, srMaxZ}});
        testBox(BoundingBox{Vector3{srMaxX, fy, zMax}, Vector3{srMaxX + kWallT, 0.0f, srMaxZ}});
        testBox(BoundingBox{Vector3{srMinX, fy, srMaxZ}, Vector3{srMaxX, 0.0f, srMaxZ + kWallT}});
        const float spHalf = basement_.pillarSize * 0.5f;
        for (const Vector3& p : basement_.sideRoomPillars) {
            testBox(BoundingBox{Vector3{p.x - spHalf, fy, p.z - spHalf},
                                Vector3{p.x + spHalf, cy, p.z + spHalf}});
        }
        if (basement_.hasSmallRobotFactory) {
            // Rear fabrication core wall & flanking gantry assembly pylons,
            // anchored to factorySpawnPos.z inside the North side room (leaving
            // the South side-room archway wide open so the player walks right out).
            const float fz = basement_.factorySpawnPos.z;
            testBox(BoundingBox{Vector3{-16.0f, fy, fz + 18.0f},
                                Vector3{ 16.0f, fy + 16.0f, fz + 28.0f}});
            testBox(BoundingBox{Vector3{-11.8f, fy, fz - 4.0f},
                                Vector3{ -9.2f, fy + 15.0f, fz + 16.0f}});
            testBox(BoundingBox{Vector3{  9.2f, fy, fz - 4.0f},
                                Vector3{ 11.8f, fy + 15.0f, fz + 16.0f}});
        }
    } else {
        testBox(BoundingBox{Vector3{xMin, fy, zMax}, Vector3{xMax, 0.0f, zMax + kWallT}});
    }

    // 4. Support pillars.
    const float pHalf = basement_.pillarSize * 0.5f;
    for (const Vector3& p : basement_.pillars) {
        testBox(BoundingBox{Vector3{p.x - pHalf, fy, p.z - pHalf},
                            Vector3{p.x + pHalf, cy, p.z + pHalf}});
    }

    // 4b. Fortified ramp-bottom bulkhead lintel & closed sliding blast gate leaves (at z = rz1).
    if (basement_.hasGate) {
        const float gateTopY = std::min(cy, fy + basement_.gateClearHeight);
        testBox(BoundingBox{Vector3{rx0 - 1.2f, gateTopY, rz1 - 1.6f},
                            Vector3{rx1 + 1.2f, cy, rz1 + 1.6f}});
        if (basementGateOpenFrac_ < 0.92f) {
            const float leafW = basement_.rampHalfWidth;
            const float slide = leafW * basementGateOpenFrac_;
            const float gz0 = rz1 - 1.1f;
            const float gz1 = rz1 + 1.1f;
            testBox(BoundingBox{Vector3{basement_.rampX - slide - leafW, fy, gz0},
                                Vector3{basement_.rampX - slide, gateTopY, gz1}});
            testBox(BoundingBox{Vector3{basement_.rampX + slide, fy, gz0},
                                Vector3{basement_.rampX + slide + leafW, gateTopY, gz1}});
        }
    }

    // 5. Ramp retaining walls, street parapets, and south closure wall.
    constexpr float kParapetW = 0.8f;
    constexpr float kParapetTop = 1.05f;
    testBox(BoundingBox{Vector3{rx0 - kParapetW, fy, rz0 - kParapetW},
                        Vector3{rx0, kParapetTop, rz1 + kParapetW}});
    testBox(BoundingBox{Vector3{rx1, fy, rz0 - kParapetW},
                        Vector3{rx1 + kParapetW, kParapetTop, rz1 + kParapetW}});
    testBox(BoundingBox{Vector3{rx0 - kParapetW, cy, rz1},
                        Vector3{rx1 + kParapetW, kParapetTop, rz1 + kParapetW}});
    testBox(BoundingBox{Vector3{rx0, fy, rz0 - kParapetW}, Vector3{rx1, cy, rz0}});

    // 6. Sloped ramp roadway slab (exact tilted OBB descending along +Z from rz0 to rz1).
    const float run = rz1 - rz0;
    const float rise = -fy;
    const float slopeLen = std::sqrt(run * run + rise * rise);
    const float pitch = std::atan2(rise, run);  // positive angle rising toward -Z
    const float slabThick = 0.8f;
    const Vector3 rampMid{basement_.rampX, fy * 0.5f - slabThick * 0.5f,
                          (rz0 + rz1) * 0.5f};
    // Rotate ray into the ramp's local frame (tilted around X by +pitch: +Z drops down).
    const float cp = std::cos(-pitch);
    const float sp = std::sin(-pitch);
    const Vector3 relO = Vector3Subtract(ray.position, rampMid);
    const Ray localRay{
        Vector3{relO.x, relO.y * cp - relO.z * sp, relO.y * sp + relO.z * cp},
        Vector3{ray.direction.x,
                ray.direction.y * cp - ray.direction.z * sp,
                ray.direction.y * sp + ray.direction.z * cp},
    };
    const BoundingBox localRampBox{
        Vector3{-basement_.rampHalfWidth, -slabThick * 0.5f, -slopeLen * 0.5f},
        Vector3{basement_.rampHalfWidth, slabThick * 0.5f, slopeLen * 0.5f},
    };
    const RayCollision rampCol = GetRayCollisionBox(localRay, localRampBox);
    if (rampCol.hit && rampCol.distance >= 0.0f && rampCol.distance < bestT) {
        hit = true;
        bestT = rampCol.distance;
        const float cpInv = std::cos(pitch);
        const float spInv = std::sin(pitch);
        bestNormal = Vector3{rampCol.normal.x,
                             rampCol.normal.y * cpInv - rampCol.normal.z * spInv,
                             rampCol.normal.y * spInv + rampCol.normal.z * cpInv};
    }

    if (hit) {
        hitDistOut = bestT;
        if (normalOut != nullptr) *normalOut = bestNormal;
    }
    return hit;
}

float Arena::hillGroundHeight(const Vector3& pos) const {
    if (hills_.empty()) return 0.0f;
    // Smooth continuous cos^2 dune height matching the triangulated sand-dune
    // mesh in Arena::draw() (no stairstep blocks).
    float height = 0.0f;
    for (const HillSpec& hill : hills_) {
        const float dx = pos.x - hill.position.x;
        const float dz = pos.z - hill.position.z;
        const float distSq = dx * dx + dz * dz;
        if (distSq >= hill.radius * hill.radius) continue;
        const float dist = std::sqrt(distSq);
        const float bell = std::cos(PI * 0.5f * dist / hill.radius);
        height = std::max(height, hill.height * bell * bell);
    }
    return height;
}

void Arena::rebuildGrid() {
    for (auto& cell : grid_) cell.clear();
    visitStamp_.assign(buildingBoxes_.size(), 0);
    for (size_t i = 0; i < buildingBoxes_.size(); ++i) {
        registerBoxInGrid(i);
    }
}

void Arena::registerBoxInGrid(size_t index) {
    const PieceBox& box = buildingBoxes_[index];
    if (visitStamp_.size() < buildingBoxes_.size()) {
        visitStamp_.resize(buildingBoxes_.size(), 0);
    }
    const float half = arenaSize_ * 0.5f;
    const float ex = std::fabs(box.cosYaw) * box.half.x + std::fabs(box.sinYaw) * box.half.z;
    const float ez = std::fabs(box.sinYaw) * box.half.x + std::fabs(box.cosYaw) * box.half.z;
    const auto cellIndex = [&](float v) {
        return std::clamp(static_cast<int>(std::floor((v + half) / kGridCellSize)), 0,
                          gridDim_ - 1);
    };
    const int x0 = cellIndex(box.center.x - ex);
    const int x1 = cellIndex(box.center.x + ex);
    const int z0 = cellIndex(box.center.z - ez);
    const int z1 = cellIndex(box.center.z + ez);
    for (int z = z0; z <= z1; ++z) {
        for (int x = x0; x <= x1; ++x) {
            grid_[static_cast<size_t>(z * gridDim_ + x)].push_back(index);
        }
    }
}

const std::vector<size_t>& Arena::queryCandidates(const Vector3& pos, float radius) const {
    queryScratch_.clear();
    if (queryStamp_ == 0x7fffffff) {
        std::fill(visitStamp_.begin(), visitStamp_.end(), 0);
        queryStamp_ = 1;
    } else {
        ++queryStamp_;
    }

    const float half = arenaSize_ * 0.5f;
    const auto cellIndex = [&](float v) {
        return static_cast<int>(std::floor((v + half) / kGridCellSize));
    };
    const int x0 = std::max(cellIndex(pos.x - radius), 0);
    const int x1 = std::min(cellIndex(pos.x + radius), gridDim_ - 1);
    const int z0 = std::max(cellIndex(pos.z - radius), 0);
    const int z1 = std::min(cellIndex(pos.z + radius), gridDim_ - 1);
    if (x0 > x1 || z0 > z1) return queryScratch_;

    for (int z = z0; z <= z1; ++z) {
        for (int x = x0; x <= x1; ++x) {
            for (size_t index : grid_[static_cast<size_t>(z * gridDim_ + x)]) {
                if (index >= visitStamp_.size()) continue;
                if (visitStamp_[index] == queryStamp_) continue;
                visitStamp_[index] = queryStamp_;
                queryScratch_.push_back(index);
            }
        }
    }
    return queryScratch_;
}

bool Arena::circleTouchesObb(const Vector3& pos, float radius, const PieceBox& box) {
    const float dx = pos.x - box.center.x;
    const float dz = pos.z - box.center.z;
    const float lx = dx * box.cosYaw - dz * box.sinYaw;
    const float lz = dx * box.sinYaw + dz * box.cosYaw;
    return std::fabs(lx) <= box.half.x + radius && std::fabs(lz) <= box.half.z + radius;
}

void Arena::addRayOnlyPieces(
    const std::vector<std::unique_ptr<BuildingPiece>>& pieces,
    DamageSystem& damageSystem) {
    const float half = arenaSize_ * 0.5f;
    const auto rayCell = [&](float value) {
        return std::clamp(static_cast<int>(std::floor((value + half) / kGridCellSize)),
                          0, gridDim_ - 1);
    };
    for (const auto& piece : pieces) {
        if (!piece) continue;
        if (!piece->raySpatiallyIndexed) {
            piece->raySpatiallyIndexed = true;
            const size_t rayIndex = rayPieces_.size();
            rayPieces_.push_back(piece.get());
            rayVisitStamp_.push_back(0);
            const float rayMargin = 3.5f;
            const float rayEx = std::fabs(std::cos(piece->yaw)) * piece->half.x +
                                std::fabs(std::sin(piece->yaw)) * piece->half.z + rayMargin;
            const float rayEz = std::fabs(std::sin(piece->yaw)) * piece->half.x +
                                std::fabs(std::cos(piece->yaw)) * piece->half.z + rayMargin;
            const int x0 = rayCell(piece->center.x - rayEx);
            const int x1 = rayCell(piece->center.x + rayEx);
            const int z0 = rayCell(piece->center.z - rayEz);
            const int z1 = rayCell(piece->center.z + rayEz);
            for (int z = z0; z <= z1; ++z) {
                for (int x = x0; x <= x1; ++x) {
                    rayGrid_[static_cast<size_t>(z * gridDim_ + x)].push_back(rayIndex);
                }
            }
        }
        damageSystem.markRaySpatiallyIndexed(*piece);
    }
}

void Arena::addBuildingPieces(const std::vector<std::unique_ptr<BuildingPiece>>& pieces) {
    for (const auto& piece : pieces) {
        if (!piece) continue;
        if (!piece->raySpatiallyIndexed) {
            piece->raySpatiallyIndexed = true;
            const size_t rayIndex = rayPieces_.size();
            rayPieces_.push_back(piece.get());
            rayVisitStamp_.push_back(0);
            const float rayMargin = 3.5f;  // tight cell indexing (~3x fewer ray candidates)
            const float rayEx = std::fabs(std::cos(piece->yaw)) * piece->half.x +
                                std::fabs(std::sin(piece->yaw)) * piece->half.z + rayMargin;
            const float rayEz = std::fabs(std::sin(piece->yaw)) * piece->half.x +
                                std::fabs(std::cos(piece->yaw)) * piece->half.z + rayMargin;
            const float half = arenaSize_ * 0.5f;
            const auto rayCell = [&](float value) {
                return std::clamp(static_cast<int>(std::floor((value + half) /
                                                               kGridCellSize)),
                                  0, gridDim_ - 1);
            };
            const int x0 = rayCell(piece->center.x - rayEx);
            const int x1 = rayCell(piece->center.x + rayEx);
            const int z0 = rayCell(piece->center.z - rayEz);
            const int z1 = rayCell(piece->center.z + rayEz);
            for (int z = z0; z <= z1; ++z) {
                for (int x = x0; x <= x1; ++x) {
                    rayGrid_[static_cast<size_t>(z * gridDim_ + x)].push_back(rayIndex);
                }
            }
        }
        const bool groundRubble =
            piece->type == PieceType::Rubble && piece->center.y - piece->half.y < 2.0f;
        // Street props big enough to matter block bodies and nav; thin/flat
        // props (branches, pebbles, decals) are skipped by the footprint rule
        // below.
        const bool propObstacle = piece->type == PieceType::Rock ||
                                  piece->type == PieceType::DeadTree ||
                                  piece->type == PieceType::CarWreck ||
                                  piece->type == PieceType::Container ||
                                  piece->type == PieceType::Barrier;
        const bool standsOnGround = piece->type == PieceType::Foundation ||
                                    piece->type == PieceType::FoundationStep ||
                                    piece->type == PieceType::Pillar ||
                                    propObstacle || groundRubble;
        // FloorPanels are elevated slabs: registered for support/underside
        // queries and side collision instead of acting as ground walls.
        const bool isFloorSlab = piece->type == PieceType::FloorPanel;
        // Upright facade pieces (walls, glass, frames, doors, cladding and roof
        // parapets) are vertical side obstacles over their own y span so
        // robots must break them to pass (and their death leaves a visible gap
        // in the building). Thin unlit emissive neon trim strips stay shootable
        // via rayGrid_ without bloating horizontal collision buckets.
        const bool isSideSolid = !piece->emissiveStrip && isUprightFacadePiece(piece->type);
        // Highway ramps register nav-only: AI pathing avoids them, while the
        // player climbs their slope via the ground-height system.
        const bool isRamp = piece->type == PieceType::HighwayRamp;
        const bool highwaySurface = piece->type == PieceType::HighwayDeck ||
                                    piece->type == PieceType::HighwayRail;
        const bool groundFacade = isSideSolid && !piece->fragileWalkThrough &&
                                  piece->center.y - piece->half.y < kRobotTopHeight - 0.05f &&
                                  piece->center.y + piece->half.y > 0.1f;
        piece->affectsNavigation = !piece->fragileWalkThrough &&
                                   (standsOnGround || isRamp || groundFacade ||
                                    piece->type == PieceType::HighwayDeck);
        if (piece->fragileWalkThrough) continue;
        if (!standsOnGround && !isRamp && !isFloorSlab && !isSideSolid) continue;

        if (!isSideSolid &&
            std::min(piece->half.x, piece->half.z) * 2.0f < kMinObstacleFootprint) {
            continue;
        }

        PieceBox box;
        box.piece = piece.get();
        box.center = Vector3{piece->center.x, 0.0f, piece->center.z};
        box.half = Vector3{piece->half.x, 0.0f, piece->half.z};
        box.yaw = piece->yaw;
        box.cosYaw = std::cos(piece->yaw);
        box.sinYaw = std::sin(piece->yaw);
        box.top = piece->center.y + piece->half.y;
        box.bottom = piece->center.y - piece->half.y;
        box.navOnly = isRamp;
        box.floorSlab = isFloorSlab;
        box.sideSolid = isSideSolid;
        buildingBoxes_.push_back(box);
        registerBoxInGrid(buildingBoxes_.size() - 1);
    }
}

void Arena::addBuildingPieces(
    const std::vector<std::unique_ptr<BuildingPiece>>& pieces,
    DamageSystem& damageSystem) {
    // addBuildingPieces(pieces) marks each piece raySpatiallyIndexed as it
    // registers it into the ray grid. Marking here first would make that
    // registration skip every piece — lasers, aim rays and rockets would
    // pass straight through all world geometry.
    addBuildingPieces(pieces);
    // The single-arg pass flagged the pieces; refresh the DamageSystem's
    // raycast-entity cache so they drop out of it immediately.
    if (!pieces.empty() && pieces.front()) {
        damageSystem.markRaySpatiallyIndexed(*pieces.front());
    }
}

const std::vector<BuildingPiece*>& Arena::rayCandidates(
    const Vector3& origin, const Vector3& direction, float maxDistance) const {
    rayScratch_.clear();
    if (rayQueryStamp_ == std::numeric_limits<uint32_t>::max()) {
        std::fill(rayVisitStamp_.begin(), rayVisitStamp_.end(), 0);
        rayQueryStamp_ = 1;
    } else {
        ++rayQueryStamp_;
    }
    if (maxDistance <= 0.0f || rayGrid_.empty()) return rayScratch_;

    // 2D Amanatides-Woo DDA grid traversal along the ray's XZ projection.
    // Pieces are inserted into rayGrid_ with a 12u (half-cell) padding, so
    // visiting each traversed cell directly covers nearby edge geometry while
    // eliminating ~80% of the redundant 3x3 cell lookups of fixed stepping.
    const float half = arenaSize_ * 0.5f;
    const float invCell = 1.0f / kGridCellSize;
    const auto emitCell = [&](int gx, int gz) {
        if (gx < 0 || gx >= gridDim_ || gz < 0 || gz >= gridDim_) return;
        for (size_t index : rayGrid_[static_cast<size_t>(gz * gridDim_ + gx)]) {
            if (index >= rayVisitStamp_.size() ||
                rayVisitStamp_[index] == rayQueryStamp_) continue;
            rayVisitStamp_[index] = rayQueryStamp_;
            rayScratch_.push_back(rayPieces_[index]);
        }
    };

    const float startX = origin.x + half;
    const float startZ = origin.z + half;
    const float endX = origin.x + direction.x * maxDistance + half;
    const float endZ = origin.z + direction.z * maxDistance + half;
    int cx = static_cast<int>(std::floor(startX * invCell));
    int cz = static_cast<int>(std::floor(startZ * invCell));
    const int endCx = static_cast<int>(std::floor(endX * invCell));
    const int endCz = static_cast<int>(std::floor(endZ * invCell));

    // Clip starting cell into valid grid range if the ray begins outside.
    const float dirX = direction.x;
    const float dirZ = direction.z;
    const int stepX = dirX > 0.0f ? 1 : (dirX < 0.0f ? -1 : 0);
    const int stepZ = dirZ > 0.0f ? 1 : (dirZ < 0.0f ? -1 : 0);
    const float tDeltaX =
        std::fabs(dirX) > 1e-6f ? (kGridCellSize / std::fabs(dirX)) : 1e30f;
    const float tDeltaZ =
        std::fabs(dirZ) > 1e-6f ? (kGridCellSize / std::fabs(dirZ)) : 1e30f;

    float tMaxX = 1e30f;
    if (stepX > 0) {
        tMaxX = (static_cast<float>(cx + 1) * kGridCellSize - startX) / dirX;
    } else if (stepX < 0) {
        tMaxX = (static_cast<float>(cx) * kGridCellSize - startX) / dirX;
    }
    float tMaxZ = 1e30f;
    if (stepZ > 0) {
        tMaxZ = (static_cast<float>(cz + 1) * kGridCellSize - startZ) / dirZ;
    } else if (stepZ < 0) {
        tMaxZ = (static_cast<float>(cz) * kGridCellSize - startZ) / dirZ;
    }

    emitCell(cx, cz);
    const int maxSteps = gridDim_ * 3 + 4;
    for (int iter = 0; iter < maxSteps; ++iter) {
        if (cx == endCx && cz == endCz) break;
        if (tMaxX < tMaxZ) {
            if (tMaxX > maxDistance) break;
            cx += stepX;
            tMaxX += tDeltaX;
            emitCell(cx, cz);
        } else {
            if (tMaxZ > maxDistance) break;
            cz += stepZ;
            tMaxZ += tDeltaZ;
            emitCell(cx, cz);
        }
    }
    return rayScratch_;
}

const std::vector<BuildingPiece*>& Arena::piecesInRadius(
    const Vector3& center, float radius) const {
    rayScratch_.clear();
    if (rayQueryStamp_ == std::numeric_limits<uint32_t>::max()) {
        std::fill(rayVisitStamp_.begin(), rayVisitStamp_.end(), 0);
        rayQueryStamp_ = 1;
    } else {
        ++rayQueryStamp_;
    }
    if (radius <= 0.0f || rayGrid_.empty()) return rayScratch_;

    const float half = arenaSize_ * 0.5f;
    const auto cellIndex = [&](float v) {
        return static_cast<int>(std::floor((v + half) / kGridCellSize));
    };
    const int x0 = std::max(cellIndex(center.x - radius), 0);
    const int x1 = std::min(cellIndex(center.x + radius), gridDim_ - 1);
    const int z0 = std::max(cellIndex(center.z - radius), 0);
    const int z1 = std::min(cellIndex(center.z + radius), gridDim_ - 1);
    for (int gz = z0; gz <= z1; ++gz) {
        for (int gx = x0; gx <= x1; ++gx) {
            for (size_t index : rayGrid_[static_cast<size_t>(gz * gridDim_ + gx)]) {
                if (index >= rayVisitStamp_.size() ||
                    rayVisitStamp_[index] == rayQueryStamp_) continue;
                rayVisitStamp_[index] = rayQueryStamp_;
                rayScratch_.push_back(rayPieces_[index]);
            }
        }
    }
    return rayScratch_;
}

BuildingPiece* Arena::collide(Vector3& position, float radius, float bodyTop) const {
    const float half = arenaSize_ * 0.5f;

    // 1. Boundary walls: clamp inside the inner faces (supporting north & south extensions).
    const float limit = half - kWallThickness * 0.5f - radius;
    const float limitSouth = half + southExtension_ - kWallThickness * 0.5f - radius;
    const float limitNorth = half + northExtension_ - kWallThickness * 0.5f - radius;
    position.x = std::max(-limit, std::min(limit, position.x));
    position.z = std::max(-limitSouth, std::min(limitNorth, position.z));

    // 2. Standing building pieces: least-penetration push-out in the piece's
    //    local frame. Dead pieces are skipped lazily. The last piece that
    //    actually pushed the body out is reported for ram damage. Pieces
    //    entirely below the body's feet are stepped over (e.g. pillars under
    //    the highway deck) and nav-only ramps never push; facade pieces are
    //    handled over their own y span in step 4.
    BuildingPiece* contacted = nullptr;
    const std::vector<size_t>& candidates = queryCandidates(position, radius);
    for (size_t index : candidates) {
        const PieceBox& entry = buildingBoxes_[index];
        if (entry.piece->health <= 0.0f) continue;
        if (entry.navOnly || entry.floorSlab || entry.sideSolid) continue;
        if (entry.top <= position.y + 0.1f) continue;
        if (entry.bottom >= position.y + bodyTop - 0.05f) continue;
        if (geom::pushOutCircleObbXz(position, radius, entry.center,
                                     Vector3{entry.half.x, 0.0f, entry.half.z}, entry.yaw)) {
            contacted = entry.piece;
        }
    }

    // 3. Elevated FloorPanel slabs: side contact only. The body must overlap
    //    the slab's vertical span while standing outside its footprint; being
    //    on top, underneath, or inside the footprint is not a side push (the
    //    support/underside queries handle those and a jump breaks the slab).
    for (size_t index : candidates) {
        const PieceBox& entry = buildingBoxes_[index];
        if (!entry.floorSlab) continue;
        BuildingPiece& piece = *entry.piece;
        if (piece.health <= 0.0f || piece.state != PieceState::Standing) continue;
        const float bottom = piece.center.y - piece.half.y;
        const float top = piece.center.y + piece.half.y;
        if (position.y >= top - 0.05f) continue;
        if (position.y + bodyTop <= bottom + 0.05f) continue;
        if (geom::pointNearObbXz(position, 0.0f, entry.center, entry.half, entry.yaw)) {
            continue;  // above/below interior, not against an edge
        }
        if (geom::pushOutCircleObbXz(position, radius, entry.center,
                                     Vector3{entry.half.x, 0.0f, entry.half.z}, entry.yaw)) {
            contacted = &piece;
        }
    }

    // 4. Upright facade pieces (walls, glass, frames, doors): side contact
    //    while the body's vertical span overlaps the piece. Only Standing
    //    pieces block; walking under an upper-floor piece stays clear.
    for (size_t index : candidates) {
        const PieceBox& entry = buildingBoxes_[index];
        if (!entry.sideSolid) continue;
        BuildingPiece& piece = *entry.piece;
        if (piece.health <= 0.0f || piece.state != PieceState::Standing) continue;
        if (entry.top <= position.y + 0.1f) continue;
        if (entry.bottom >= position.y + bodyTop - 0.05f) continue;
        if (geom::pushOutCircleObbXz(position, radius, entry.center,
                                     Vector3{entry.half.x, 0.0f, entry.half.z}, entry.yaw)) {
            contacted = &piece;
        }
    }

    // 5. Underground basement walls, support pillars, ramp retaining walls,
    //    and street-level concrete ramp safety parapets.
    if (basement_.enabled) {
        const float xMin = basement_.center.x - basement_.halfX;
        const float xMax = basement_.center.x + basement_.halfX;
        const float zMin = basement_.center.z - basement_.halfZ;
        const float zMax = basement_.center.z + basement_.halfZ;
        const float rz0 = basement_.rampTopZ;
        const float rz1 = basement_.rampBottomZ;
        const float rx = basement_.rampX;
        const float rhw = basement_.rampHalfWidth;
        constexpr float kWallHalf = 0.4f;

        if (position.y < basement_.ceilingY + 0.35f) {
            // Underground: stay inside the main basement hall OR either excavated side room.
            if (basement_.hasSideRoom && position.z > zMax) {
                position.x = std::clamp(position.x, basement_.sideRoomMinX + radius,
                                        basement_.sideRoomMaxX - radius);
                position.z = std::clamp(position.z, zMax, basement_.sideRoomMaxZ - radius);
            } else if (basement_.hasAllySideRoom && position.x > xMax) {
                position.x = std::clamp(position.x, xMax, basement_.allyRoomMaxX - radius);
                position.z = std::clamp(position.z, basement_.allyRoomMinZ + radius,
                                        basement_.allyRoomMaxZ - radius);
            } else {
                const float eastClamp =
                    (basement_.hasAllySideRoom &&
                     std::fabs(position.z - basement_.allyDoorCenterZ) <= basement_.allyDoorHalfW)
                        ? (basement_.allyRoomMaxX - radius)
                        : (xMax - radius);
                position.x = std::clamp(position.x, xMin + radius, eastClamp);
                const float northClamp =
                    (basement_.hasSideRoom &&
                     std::fabs(position.x) <= basement_.sideDoorHalfW)
                        ? (basement_.sideRoomMaxZ - radius)
                        : (zMax - radius);
                position.z = std::clamp(position.z, zMin + radius, northClamp);
            }

            // +X dividing wall segments flanking the 24u Ally side-room archway + factory bay.
            if (basement_.hasAllySideRoom) {
                const float ad0 = basement_.allyDoorCenterZ - basement_.allyDoorHalfW;
                const float ad1 = basement_.allyDoorCenterZ + basement_.allyDoorHalfW;
                const float southLen = ad0 - zMin;
                const float northLen = zMax - ad1;
                if (southLen > 0.5f) {
                    geom::pushOutCircleObbXz(
                        position, radius,
                        Vector3{xMax + 0.6f, 0.0f, zMin + southLen * 0.5f},
                        Vector3{0.6f, 0.0f, southLen * 0.5f}, 0.0f);
                }
                if (northLen > 0.5f) {
                    geom::pushOutCircleObbXz(
                        position, radius,
                        Vector3{xMax + 0.6f, 0.0f, ad1 + northLen * 0.5f},
                        Vector3{0.6f, 0.0f, northLen * 0.5f}, 0.0f);
                }
                const float apHalf = basement_.pillarSize * 0.5f;
                for (const Vector3& pillar : basement_.allyRoomPillars) {
                    geom::pushOutCircleObbXz(position, radius, pillar,
                                             Vector3{apHalf, 0.0f, apHalf}, 0.0f);
                }
                // Ally Small Robot Factory rear fabrication core & flanking gantry pylons.
                const float fx = basement_.allyFactoryPos.x;
                const float fz = basement_.allyFactoryPos.z;
                geom::pushOutCircleObbXz(position, radius, Vector3{fx + 23.0f, 0.0f, fz},
                                         Vector3{5.0f, 0.0f, 16.0f}, 0.0f);
                geom::pushOutCircleObbXz(position, radius, Vector3{fx + 6.0f, 0.0f, fz - 10.5f},
                                         Vector3{10.0f, 0.0f, 1.3f}, 0.0f);
                geom::pushOutCircleObbXz(position, radius, Vector3{fx + 6.0f, 0.0f, fz + 10.5f},
                                         Vector3{10.0f, 0.0f, 1.3f}, 0.0f);
                // Assembly terminal console pedestal beside the front-south gantry pylon.
                geom::pushOutCircleObbXz(position, radius, Vector3{fx - 10.0f, 0.0f, fz - 10.5f},
                                         Vector3{1.4f, 0.0f, 1.4f}, 0.0f);
            }

            // North dividing wall segments flanking the 24u side-room archway.
            if (basement_.hasSideRoom) {
                const float doorHalf = basement_.sideDoorHalfW;
                const float leftLen = (-doorHalf) - xMin;
                const float rightLen = xMax - doorHalf;
                if (leftLen > 0.5f) {
                    geom::pushOutCircleObbXz(
                        position, radius,
                        Vector3{xMin + leftLen * 0.5f, 0.0f, zMax + 0.6f},
                        Vector3{leftLen * 0.5f, 0.0f, 0.6f}, 0.0f);
                }
                if (rightLen > 0.5f) {
                    geom::pushOutCircleObbXz(
                        position, radius,
                        Vector3{doorHalf + rightLen * 0.5f, 0.0f, zMax + 0.6f},
                        Vector3{rightLen * 0.5f, 0.0f, 0.6f}, 0.0f);
                }
                const float spHalf = basement_.pillarSize * 0.5f;
                for (const Vector3& pillar : basement_.sideRoomPillars) {
                    geom::pushOutCircleObbXz(position, radius, pillar,
                                             Vector3{spHalf, 0.0f, spHalf}, 0.0f);
                }
                if (basement_.hasSmallRobotFactory) {
                    // Keep player clear of rear chassis core & flanking gantry pylons
                    // anchored to factorySpawnPos.z while leaving the central spawn
                    // cradle and the South exit archway completely unobstructed.
                    const float fz = basement_.factorySpawnPos.z;
                    geom::pushOutCircleObbXz(position, radius, Vector3{0.0f, 0.0f, fz + 23.0f},
                                             Vector3{16.0f, 0.0f, 5.0f}, 0.0f);
                    geom::pushOutCircleObbXz(position, radius, Vector3{-10.5f, 0.0f, fz + 6.0f},
                                             Vector3{1.3f, 0.0f, 10.0f}, 0.0f);
                    geom::pushOutCircleObbXz(position, radius, Vector3{ 10.5f, 0.0f, fz + 6.0f},
                                             Vector3{1.3f, 0.0f, 10.0f}, 0.0f);
                }
            }

            // Main hall support pillars.
            const float pHalf = basement_.pillarSize * 0.5f;
            for (const Vector3& pillar : basement_.pillars) {
                geom::pushOutCircleObbXz(position, radius, pillar,
                                         Vector3{pHalf, 0.0f, pHalf}, 0.0f);
            }

            // Closed fortified blast gate leaves at bottom of South ramp (z = rz1).
            if (basement_.hasGate && basementGateOpenFrac_ < 0.92f &&
                position.y < basement_.floorY + basement_.gateClearHeight) {
                const float leafW = rhw;
                const float slide = rhw * basementGateOpenFrac_;
                const Vector3 gateHalf{leafW * 0.5f, 0.0f, 1.1f};
                geom::pushOutCircleObbXz(
                    position, radius,
                    Vector3{rx - slide - leafW * 0.5f, 0.0f, rz1}, gateHalf, 0.0f);
                geom::pushOutCircleObbXz(
                    position, radius,
                    Vector3{rx + slide + leafW * 0.5f, 0.0f, rz1}, gateHalf, 0.0f);
            }

            // Ramp east & west retaining walls (bound only the South ramp wedge
            // [rz0-0.8 .. rz1+0.8] so the rest of the underground hall stays wide open).
            const float wallLen = (rz1 - rz0) + 1.6f;
            const float wallMidZ = (rz0 + rz1) * 0.5f;
            geom::pushOutCircleObbXz(
                position, radius, Vector3{rx - rhw - kWallHalf, 0.0f, wallMidZ},
                Vector3{kWallHalf, 0.0f, wallLen * 0.5f}, 0.0f);
            geom::pushOutCircleObbXz(
                position, radius, Vector3{rx + rhw + kWallHalf, 0.0f, wallMidZ},
                Vector3{kWallHalf, 0.0f, wallLen * 0.5f}, 0.0f);

            // Solid concrete closure wall behind the top of the South ramp (z in [rz0-0.8, rz0]).
            if (position.y < -1.2f) {
                geom::pushOutCircleObbXz(
                    position, radius, Vector3{rx, 0.0f, rz0 - kWallHalf},
                    Vector3{rhw + kWallHalf * 2.0f, 0.0f, kWallHalf}, 0.0f);
            }
        } else if (position.y < 1.15f) {
            // Street level: concrete safety parapets around the 3 drop-off sides
            // of the South ramp trench (east, west, and north; south mouth at rz0 is open).
            const float wallLen = (rz1 - rz0) + 0.8f;
            const float wallMidZ = (rz0 + rz1 + 0.8f) * 0.5f;
            geom::pushOutCircleObbXz(
                position, radius, Vector3{rx - rhw - kWallHalf, 0.0f, wallMidZ},
                Vector3{kWallHalf, 0.0f, wallLen * 0.5f}, 0.0f);
            geom::pushOutCircleObbXz(
                position, radius, Vector3{rx + rhw + kWallHalf, 0.0f, wallMidZ},
                Vector3{kWallHalf, 0.0f, wallLen * 0.5f}, 0.0f);
            geom::pushOutCircleObbXz(
                position, radius, Vector3{rx, 0.0f, rz1 + kWallHalf},
                Vector3{rhw + kWallHalf * 2.0f, 0.0f, kWallHalf}, 0.0f);
        }
    }

    // 6. North & South Robot Bases, East Weapons Factory, South Raised Railway,
    //    and North Canyon/Bridge/Mountain Frontier.
    if (militaryBase_ != nullptr && militaryBase_->enabled()) {
        militaryBase_->collide(position, radius, bodyTop);
    }
    if (southMilitaryBase_ != nullptr && southMilitaryBase_->enabled()) {
        southMilitaryBase_->collide(position, radius, bodyTop);
    }
    if (centralTower_ != nullptr && centralTower_->enabled()) {
        if (BuildingPiece* ctHit = centralTower_->collide(position, radius, bodyTop)) {
            contacted = ctHit;
        }
    }
    if (weaponsFactory_ != nullptr && weaponsFactory_->enabled()) {
        if (BuildingPiece* wfHit = weaponsFactory_->collide(position, radius, bodyTop)) {
            contacted = wfHit;
        }
    }
    if (raisedRailway_ != nullptr && raisedRailway_->enabled()) {
        raisedRailway_->collide(position, radius, bodyTop);
    }
    if (northFrontier_ != nullptr && northFrontier_->enabled()) {
        northFrontier_->collide(position, radius, bodyTop);
    }
    if (shippingContainers_ != nullptr) {
        shippingContainers_->collide(position, radius, bodyTop);
    }
    return contacted;
}

void Arena::shatterFragileAt(const Vector3& position, float radius, float bodyTop,
                             DamageSystem& damageSystem) const {
    const float queryR = radius + 4.0f;
    std::vector<BuildingPiece*> toBreak;
    for (BuildingPiece* piece : piecesInRadius(position, queryR)) {
        if (piece == nullptr || !piece->fragileWalkThrough ||
            piece->health <= 0.0f || piece->state != PieceState::Standing) {
            continue;
        }
        const float pBot = piece->center.y - piece->half.y;
        const float pTop = piece->center.y + piece->half.y;
        if (pTop <= position.y + 0.05f || pBot >= position.y + bodyTop + 0.12f) {
            continue;
        }
        if (geom::pointNearObbXz(position, radius + 0.35f, piece->center, piece->half,
                                 piece->yaw)) {
            toBreak.push_back(piece);
        }
    }
    for (BuildingPiece* piece : toBreak) {
        if (piece->health > 0.0f) {
            damageSystem.applyDamage(*piece, 1.0e6f, position);
        }
    }
}

float Arena::floorGroundHeight(const Vector3& pos, float bodyY, float stepUp) const {
    float ground = 0.0f;
    if (militaryBase_ != nullptr && militaryBase_->enabled()) {
        ground = std::max(ground, militaryBase_->groundHeight(pos, bodyY, stepUp, nullptr));
    }
    if (southMilitaryBase_ != nullptr && southMilitaryBase_->enabled()) {
        ground = std::max(ground, southMilitaryBase_->groundHeight(pos, bodyY, stepUp, nullptr));
    }
    if (centralTower_ != nullptr && centralTower_->enabled()) {
        ground = std::max(ground, centralTower_->groundHeight(pos, bodyY, stepUp, nullptr));
    }
    if (weaponsFactory_ != nullptr && weaponsFactory_->enabled()) {
        ground = std::max(ground, weaponsFactory_->groundHeight(pos, bodyY, stepUp, nullptr));
    }
    if (raisedRailway_ != nullptr && raisedRailway_->enabled()) {
        ground = std::max(ground, raisedRailway_->groundHeight(pos, bodyY, stepUp));
    }
    const float reach = bodyY + stepUp;
    const std::vector<size_t>& candidates = queryCandidates(pos, kFloorSurfaceMargin);
    for (size_t index : candidates) {
        const PieceBox& entry = buildingBoxes_[index];
        if (!entry.floorSlab) continue;
        const BuildingPiece& piece = *entry.piece;
        if (piece.health <= 0.0f || piece.state != PieceState::Standing) continue;
        const float top = piece.center.y + piece.half.y;
        if (top > reach + 1.0e-4f) continue;
        if (!geom::pointNearObbXz(pos, kFloorSurfaceMargin, entry.center, entry.half,
                                  entry.yaw)) {
            continue;
        }
        ground = std::max(ground, top);
    }
    return ground;
}

float Arena::floorUndersideAbove(const Vector3& pos, float fromY,
                                 BuildingPiece** pieceOut) const {
    float best = 1.0e30f;
    BuildingPiece* bestPiece = nullptr;
    const std::vector<size_t>& candidates = queryCandidates(pos, kFloorSurfaceMargin);
    for (size_t index : candidates) {
        const PieceBox& entry = buildingBoxes_[index];
        if (!entry.floorSlab) continue;
        BuildingPiece& piece = *entry.piece;
        if (piece.health <= 0.0f || piece.state != PieceState::Standing) continue;
        const float underside = piece.center.y - piece.half.y;
        if (underside <= fromY + 1.0e-4f) continue;
        if (!geom::pointNearObbXz(pos, kFloorSurfaceMargin, entry.center, entry.half,
                                  entry.yaw)) {
            continue;
        }
        if (underside < best) {
            best = underside;
            bestPiece = &piece;
        }
    }
    if (pieceOut != nullptr) *pieceOut = bestPiece;
    return best;
}

bool Arena::isBlockedXZ(const Vector3& position, float radius, float bodyTop) const {
    const float half = arenaSize_ * 0.5f;
    const float limit = half - kWallThickness * 0.5f - radius;
    const float limitSouth = half + southExtension_ - kWallThickness * 0.5f - radius;
    const float limitNorth = half + northExtension_ - kWallThickness * 0.5f - radius;
    if (position.x < -limit || position.x > limit || position.z < -limitSouth ||
        position.z > limitNorth) {
        return true;
    }
    if (militaryBase_ != nullptr && militaryBase_->enabled() &&
        militaryBase_->isBlockedXZ(position, radius, 0.0f, bodyTop)) {
        return true;
    }
    if (southMilitaryBase_ != nullptr && southMilitaryBase_->enabled() &&
        southMilitaryBase_->isBlockedXZ(position, radius, 0.0f, bodyTop)) {
        return true;
    }
    if (centralTower_ != nullptr && centralTower_->enabled() &&
        centralTower_->isBlockedXZ(position, radius, 0.0f, bodyTop)) {
        return true;
    }
    if (weaponsFactory_ != nullptr && weaponsFactory_->enabled() &&
        weaponsFactory_->isBlockedXZ(position, radius, 0.0f, bodyTop)) {
        return true;
    }
    if (raisedRailway_ != nullptr && raisedRailway_->enabled() &&
        raisedRailway_->isBlockedXZ(position, radius, 0.0f, bodyTop)) {
        return true;
    }
    if (northFrontier_ != nullptr && northFrontier_->enabled() &&
        northFrontier_->isBlockedXZ(position, radius, 0.0f, bodyTop)) {
        return true;
    }
    if (shippingContainers_ != nullptr &&
        shippingContainers_->isBlockedXZ(position, radius, 0.0f, bodyTop)) {
        return true;
    }

    const std::vector<size_t>& candidates = queryCandidates(position, radius);
    for (size_t index : candidates) {
        const PieceBox& entry = buildingBoxes_[index];
        if (entry.piece->health <= 0.0f) continue;
        if (entry.floorSlab) continue;  // slabs support/side-collide, never block nav
        if (entry.sideSolid) {
            if (entry.piece->state != PieceState::Standing) continue;
            if (entry.top <= 0.1f || entry.bottom >= bodyTop - 0.05f) continue;
        }
        if (circleTouchesObb(position, radius, entry)) return true;
    }
    return false;
}

bool Arena::isBlockedXZAt(const Vector3& position, float radius, float levelY,
                          float bodyTop) const {
    const float half = arenaSize_ * 0.5f;
    const float limit = half - kWallThickness * 0.5f - radius;
    const float limitSouth = half + southExtension_ - kWallThickness * 0.5f - radius;
    const float limitNorth = half + northExtension_ - kWallThickness * 0.5f - radius;
    if (position.x < -limit || position.x > limit || position.z < -limitSouth ||
        position.z > limitNorth) {
        return true;
    }
    if (militaryBase_ != nullptr && militaryBase_->enabled() &&
        militaryBase_->isBlockedXZ(position, radius, levelY, bodyTop)) {
        return true;
    }
    if (southMilitaryBase_ != nullptr && southMilitaryBase_->enabled() &&
        southMilitaryBase_->isBlockedXZ(position, radius, levelY, bodyTop)) {
        return true;
    }
    if (centralTower_ != nullptr && centralTower_->enabled() &&
        centralTower_->isBlockedXZ(position, radius, levelY, bodyTop)) {
        return true;
    }
    if (weaponsFactory_ != nullptr && weaponsFactory_->enabled() &&
        weaponsFactory_->isBlockedXZ(position, radius, levelY, bodyTop)) {
        return true;
    }
    if (raisedRailway_ != nullptr && raisedRailway_->enabled() &&
        raisedRailway_->isBlockedXZ(position, radius, levelY, bodyTop)) {
        return true;
    }
    if (northFrontier_ != nullptr && northFrontier_->enabled() &&
        northFrontier_->isBlockedXZ(position, radius, levelY, bodyTop)) {
        return true;
    }
    if (shippingContainers_ != nullptr &&
        shippingContainers_->isBlockedXZ(position, radius, levelY, bodyTop)) {
        return true;
    }

    const std::vector<size_t>& candidates = queryCandidates(position, radius);
    for (size_t index : candidates) {
        const PieceBox& entry = buildingBoxes_[index];
        if (entry.piece->health <= 0.0f) continue;
        if (entry.navOnly) continue;            // ramps are the walkable surface there
        if (entry.floorSlab) continue;          // slabs are not nav obstacles
        if (entry.sideSolid) {
            if (entry.piece->state != PieceState::Standing) continue;
            if (entry.top <= levelY + 0.1f) continue;
            if (entry.bottom >= levelY + bodyTop - 0.05f) continue;
        } else if (entry.top <= levelY + 0.1f) {
            continue;  // piece is below this level
        }
        if (circleTouchesObb(position, radius, entry)) return true;
    }
    return false;
}

void Arena::draw(const LightingSystem* lighting, const Vector3* cameraPos,
                 const geom::Frustum* frustum) const {
    const float half = arenaSize_ * 0.5f;

    // Spatially tiled ground cache (~300u tiles) + separate underground
    // basement cache: frustum & fog culling skips ~75-85% of the expanded
    // 1200x1560 ground surface AND skips underground basement geometry when
    // exploring far from the central ramp above ground.
    if (lighting != nullptr && lighting->isReady()) {
        if (!drawCachesBuilt_) {
            drawCachesBuilt_ = true;
            struct MeshAccum {
                std::vector<float> pos;
                std::vector<float> nrm;
                std::vector<float> uv;
                std::vector<unsigned char> col;
                std::vector<unsigned short> idx;
            };
            struct BucketAccum {
                MeshAccum acc[kSurfaceKindCount];
                Vector3 bMin{1e30f, 1e30f, 1e30f};
                Vector3 bMax{-1e30f, -1e30f, -1e30f};
                bool any = false;
            };

            constexpr float kGroundTileSize = 300.0f;
            const float zSouthMin = -half - southExtension_;
            const float zNorthMax = half + northExtension_;
            const int tileCols = std::max(1, static_cast<int>(std::ceil(arenaSize_ / kGroundTileSize)));
            const int tileRows = std::max(1, static_cast<int>(std::ceil((zNorthMax - zSouthMin) / kGroundTileSize)));
            std::vector<BucketAccum> tileBuckets(static_cast<size_t>(tileCols * tileRows));
            BucketAccum basementBucket;

            const auto tileBucketFor = [&](float x, float z) -> BucketAccum& {
                const int tx = std::clamp(
                    static_cast<int>(std::floor((x + half) / kGroundTileSize)),
                    0, tileCols - 1);
                const int tz = std::clamp(
                    static_cast<int>(std::floor((z - zSouthMin) / kGroundTileSize)),
                    0, tileRows - 1);
                return tileBuckets[static_cast<size_t>(tz * tileCols + tx)];
            };

            const auto pushVertTo = [&](BucketAccum& b, SurfaceKind sk, const Vector3& p,
                                        const Vector3& n, float u, float v,
                                        Color c) -> unsigned short {
                MeshAccum& a = b.acc[static_cast<int>(sk)];
                const unsigned short id = static_cast<unsigned short>(a.pos.size() / 3);
                a.pos.push_back(p.x);
                a.pos.push_back(p.y);
                a.pos.push_back(p.z);
                a.nrm.push_back(n.x);
                a.nrm.push_back(n.y);
                a.nrm.push_back(n.z);
                a.uv.push_back(u);
                a.uv.push_back(v);
                a.col.push_back(c.r);
                a.col.push_back(c.g);
                a.col.push_back(c.b);
                a.col.push_back(c.a);
                b.bMin.x = std::min(b.bMin.x, p.x);
                b.bMin.y = std::min(b.bMin.y, p.y);
                b.bMin.z = std::min(b.bMin.z, p.z);
                b.bMax.x = std::max(b.bMax.x, p.x);
                b.bMax.y = std::max(b.bMax.y, p.y);
                b.bMax.z = std::max(b.bMax.z, p.z);
                b.any = true;
                return id;
            };

            const auto appendBoxTo = [&](BucketAccum& b, SurfaceKind sk,
                                         const Vector3& center, const Vector3& size,
                                         Color color, float yaw = 0.0f, float taper = 1.0f) {
                MeshAccum& a = b.acc[static_cast<int>(sk)];
                if (a.pos.size() / 3 + LightingSystem::kCubeVertexCount >= 65500) return;
                const float tile = LightingSystem::tileSizeFor(sk);
                const float bottomY = center.y - size.y * 0.5f;
                const uint8_t mask = (bottomY <= 0.08f && bottomY >= -0.25f)
                                         ? LightingSystem::kFaceNoBottom
                                         : LightingSystem::kFaceAll;
                Vector3 p[LightingSystem::kCubeVertexCount];
                Vector3 n[LightingSystem::kCubeVertexCount];
                Vector2 t[LightingSystem::kCubeVertexCount];
                const int vCount = LightingSystem::writeCubeVerticesMasked(
                    center, size, yaw, 0.0f, 0.0f, tile, taper, mask, p, n, t);
                const unsigned short base = static_cast<unsigned short>(a.pos.size() / 3);
                for (int i = 0; i < vCount; ++i) {
                    const float baseGrime =
                        (p[i].y >= -0.05f && p[i].y < 1.8f)
                            ? (0.86f + 0.14f * std::clamp(p[i].y / 1.8f, 0.0f, 1.0f))
                            : 1.0f;
                    const Color vc{
                        static_cast<unsigned char>(std::clamp(color.r * baseGrime, 0.0f, 255.0f)),
                        static_cast<unsigned char>(std::clamp(color.g * baseGrime, 0.0f, 255.0f)),
                        static_cast<unsigned char>(std::clamp(color.b * baseGrime, 0.0f, 255.0f)),
                        color.a};
                    pushVertTo(b, sk, p[i], n[i], t[i].x, t[i].y, vc);
                }
                const int faceCount = vCount / 4;
                for (int f = 0; f < faceCount; ++f) {
                    const unsigned short fb = static_cast<unsigned short>(base + f * 4);
                    a.idx.push_back(fb);
                    a.idx.push_back(static_cast<unsigned short>(fb + 1));
                    a.idx.push_back(static_cast<unsigned short>(fb + 2));
                    a.idx.push_back(fb);
                    a.idx.push_back(static_cast<unsigned short>(fb + 2));
                    a.idx.push_back(static_cast<unsigned short>(fb + 3));
                }
            };

            const auto appendTopQuadTo = [&](BucketAccum& b, SurfaceKind sk,
                                             float x0, float x1, float z0, float z1,
                                             float y, Color c) {
                if (x1 - x0 <= 1e-4f || z1 - z0 <= 1e-4f) return;
                MeshAccum& a = b.acc[static_cast<int>(sk)];
                if (a.pos.size() / 3 + 4 >= 65500) return;
                const float tile = LightingSystem::tileSizeFor(sk);
                const Vector3 up{0.0f, 1.0f, 0.0f};
                const unsigned short v0 = pushVertTo(b, sk, {x0, y, z1}, up, x0 / tile, z1 / tile, c);
                const unsigned short v1 = pushVertTo(b, sk, {x1, y, z1}, up, x1 / tile, z1 / tile, c);
                const unsigned short v2 = pushVertTo(b, sk, {x1, y, z0}, up, x1 / tile, z0 / tile, c);
                const unsigned short v3 = pushVertTo(b, sk, {x0, y, z0}, up, x0 / tile, z0 / tile, c);
                a.idx.push_back(v0); a.idx.push_back(v1); a.idx.push_back(v2);
                a.idx.push_back(v0); a.idx.push_back(v2); a.idx.push_back(v3);
            };

            const auto appendBottomQuadTo = [&](BucketAccum& b, SurfaceKind sk,
                                                float x0, float x1, float z0, float z1,
                                                float y, Color c) {
                if (x1 - x0 <= 1e-4f || z1 - z0 <= 1e-4f) return;
                MeshAccum& a = b.acc[static_cast<int>(sk)];
                if (a.pos.size() / 3 + 4 >= 65500) return;
                const float tile = LightingSystem::tileSizeFor(sk);
                const Vector3 dn{0.0f, -1.0f, 0.0f};
                const unsigned short v0 = pushVertTo(b, sk, {x0, y, z0}, dn, x0 / tile, z0 / tile, c);
                const unsigned short v1 = pushVertTo(b, sk, {x1, y, z0}, dn, x1 / tile, z0 / tile, c);
                const unsigned short v2 = pushVertTo(b, sk, {x1, y, z1}, dn, x1 / tile, z1 / tile, c);
                const unsigned short v3 = pushVertTo(b, sk, {x0, y, z1}, dn, x0 / tile, z1 / tile, c);
                a.idx.push_back(v0); a.idx.push_back(v1); a.idx.push_back(v2);
                a.idx.push_back(v0); a.idx.push_back(v2); a.idx.push_back(v3);
            };

            // Convenience surface wrappers that auto-route into the spatial tile
            // containing the geometry (splitting long quads/boxes across 150u chunks
            // so huge avenues and perimeter walls stay tightly bounded per tile).
            const auto appendTopQuad = [&](SurfaceKind sk, float x0, float x1,
                                           float z0, float z1, float y, Color c) {
                constexpr float kMaxQuadSpan = 150.0f;
                const int nx = std::max(1, static_cast<int>(std::ceil((x1 - x0) / kMaxQuadSpan)));
                const int nz = std::max(1, static_cast<int>(std::ceil((z1 - z0) / kMaxQuadSpan)));
                const float dx = (x1 - x0) / static_cast<float>(nx);
                const float dz = (z1 - z0) / static_cast<float>(nz);
                for (int iz = 0; iz < nz; ++iz) {
                    const float qz0 = z0 + static_cast<float>(iz) * dz;
                    const float qz1 = (iz + 1 == nz) ? z1 : (qz0 + dz);
                    for (int ix = 0; ix < nx; ++ix) {
                        const float qx0 = x0 + static_cast<float>(ix) * dx;
                        const float qx1 = (ix + 1 == nx) ? x1 : (qx0 + dx);
                        appendTopQuadTo(tileBucketFor((qx0 + qx1) * 0.5f, (qz0 + qz1) * 0.5f),
                                        sk, qx0, qx1, qz0, qz1, y, c);
                    }
                }
            };

            const auto appendBox = [&](SurfaceKind sk, const Vector3& center,
                                       const Vector3& size, Color color,
                                       float yaw = 0.0f, float taper = 1.0f) {
                if (std::fabs(yaw) < 1e-4f && (size.x > 150.0f || size.z > 150.0f)) {
                    const int nx = std::max(1, static_cast<int>(std::ceil(size.x / 150.0f)));
                    const int nz = std::max(1, static_cast<int>(std::ceil(size.z / 150.0f)));
                    const float sx = size.x / static_cast<float>(nx);
                    const float sz = size.z / static_cast<float>(nz);
                    for (int iz = 0; iz < nz; ++iz) {
                        const float cz = center.z - size.z * 0.5f + (static_cast<float>(iz) + 0.5f) * sz;
                        for (int ix = 0; ix < nx; ++ix) {
                            const float cx = center.x - size.x * 0.5f + (static_cast<float>(ix) + 0.5f) * sx;
                            appendBoxTo(tileBucketFor(cx, cz), sk,
                                        Vector3{cx, center.y, cz}, Vector3{sx, size.y, sz},
                                        color, 0.0f, taper);
                        }
                    }
                    return;
                }
                appendBoxTo(tileBucketFor(center.x, center.z), sk, center, size, color, yaw, taper);
            };

            // Splits a horizontal rect [x0,x1]x[z0,z1] around the basement ramp
            // opening when enabled so sand, asphalt roads, and ceiling cleanly
            // expose the ramp trench without Z-fighting.
            const auto emitRectAroundRamp = [&](float x0, float x1, float z0, float z1,
                                                auto&& emitFn) {
                if (!basement_.enabled) {
                    emitFn(x0, x1, z0, z1);
                    return;
                }
                const float hx0 = basement_.rampX - basement_.rampHalfWidth;
                const float hx1 = basement_.rampX + basement_.rampHalfWidth;
                const float hz0 = basement_.rampTopZ;
                const float hz1 = basement_.rampBottomZ;
                const float ox0 = std::max(x0, hx0);
                const float ox1 = std::min(x1, hx1);
                const float oz0 = std::max(z0, hz0);
                const float oz1 = std::min(z1, hz1);
                if (ox0 >= ox1 || oz0 >= oz1) {
                    emitFn(x0, x1, z0, z1);
                    return;
                }
                if (ox0 > x0) emitFn(x0, ox0, z0, z1);
                if (x1 > ox1) emitFn(ox1, x1, z0, z1);
                if (oz0 > z0) emitFn(ox0, ox1, z0, oz0);
                if (z1 > oz1) emitFn(ox0, ox1, oz1, z1);
            };

            // 1. Brownish sand base ground partitioned into spatial ground tiles.
            {
                const Color sandBase = ColorHex(kColSand);
                const int gridN = 40;
                const float step = arenaSize_ / static_cast<float>(gridN);
                const auto sandColorAt = [&](float x, float z) {
                    const float drift =
                        0.90f + 0.08f * std::sin(x * 0.017f + z * 0.011f) +
                        0.06f * std::cos(x * 0.029f - z * 0.023f);
                    return Color{
                        static_cast<unsigned char>(std::clamp(sandBase.r * drift, 0.0f, 255.0f)),
                        static_cast<unsigned char>(std::clamp(sandBase.g * drift, 0.0f, 255.0f)),
                        static_cast<unsigned char>(std::clamp(sandBase.b * drift, 0.0f, 255.0f)),
                        255};
                };
                for (int iz = 0; iz < gridN; ++iz) {
                    const float cz0 = -half + static_cast<float>(iz) * step;
                    const float cz1 = cz0 + step;
                    for (int ix = 0; ix < gridN; ++ix) {
                        const float cx0 = -half + static_cast<float>(ix) * step;
                        const float cx1 = cx0 + step;
                        const bool hitsRamp =
                            basement_.enabled &&
                            cx1 > basement_.rampX - basement_.rampHalfWidth &&
                            cx0 < basement_.rampX + basement_.rampHalfWidth &&
                            cz1 > basement_.rampTopZ && cz0 < basement_.rampBottomZ;
                        if (hitsRamp) {
                            emitRectAroundRamp(cx0, cx1, cz0, cz1,
                                               [&](float sx0, float sx1, float sz0, float sz1) {
                                                   const float mx = (sx0 + sx1) * 0.5f;
                                                   const float mz = (sz0 + sz1) * 0.5f;
                                                   appendTopQuadTo(tileBucketFor(mx, mz),
                                                                   SurfaceKind::Sand, sx0, sx1,
                                                                   sz0, sz1, 0.0f,
                                                                   sandColorAt(mx, mz));
                                               });
                            continue;
                        }
                        const float mx = (cx0 + cx1) * 0.5f;
                        const float mz = (cz0 + cz1) * 0.5f;
                        appendTopQuadTo(tileBucketFor(mx, mz), SurfaceKind::Sand,
                                        cx0, cx1, cz0, cz1, 0.0f, sandColorAt(mx, mz));
                    }
                }

                // Northern & Southern frontier sand plateaus.
                if (northExtension_ > 1.0f || southExtension_ > 1.0f) {
                    const auto emitSandBand = [&](float bz0, float bz1) {
                        if (bz1 - bz0 <= 0.5f) return;
                        constexpr int kBandX = 24;
                        const float dx = arenaSize_ / static_cast<float>(kBandX);
                        for (int ix = 0; ix < kBandX; ++ix) {
                            const float bx0 = -half + static_cast<float>(ix) * dx;
                            const float bx1 = bx0 + dx;
                            appendTopQuad(SurfaceKind::Sand, bx0, bx1, bz0, bz1, 0.0f,
                                          sandColorAt((bx0 + bx1) * 0.5f, (bz0 + bz1) * 0.5f));
                        }
                    };
                    if (northExtension_ > 1.0f) {
                        if (northFrontierSpec_.enabled) {
                            emitSandBand(half, northFrontierSpec_.southRimZ);
                            emitSandBand(northFrontierSpec_.northRimZ, zNorthMax);
                        } else {
                            emitSandBand(half, zNorthMax);
                        }
                    }
                    if (southExtension_ > 1.0f) {
                        emitSandBand(zSouthMin, -half);
                    }
                }
            }

            // 2. Smooth continuous triangulated brownish sand dunes (routed by hill center).
            if (!hills_.empty()) {
                const Color sandBase = ColorHex(kColSand);
                const float tile = LightingSystem::tileSizeFor(SurfaceKind::Sand);
                for (const HillSpec& hill : hills_) {
                    constexpr int kDuneGrid = 14;
                    const float span = hill.radius * 2.0f;
                    const float step = span / static_cast<float>(kDuneGrid);
                    const float x0 = hill.position.x - hill.radius;
                    const float z0 = hill.position.z - hill.radius;
                    BucketAccum& hb = tileBucketFor(hill.position.x, hill.position.z);
                    auto& sandAcc = hb.acc[static_cast<int>(SurfaceKind::Sand)];
                    if (sandAcc.pos.size() / 3 + (kDuneGrid + 1) * (kDuneGrid + 1) >= 65500) continue;
                    const unsigned short baseV =
                        static_cast<unsigned short>(sandAcc.pos.size() / 3);
                    for (int iz = 0; iz <= kDuneGrid; ++iz) {
                        const float z = z0 + static_cast<float>(iz) * step;
                        for (int ix = 0; ix <= kDuneGrid; ++ix) {
                            const float x = x0 + static_cast<float>(ix) * step;
                            const float h = hillGroundHeight(Vector3{x, 0.0f, z});
                            const float hx = hillGroundHeight(Vector3{x + 0.35f, 0.0f, z}) -
                                             hillGroundHeight(Vector3{x - 0.35f, 0.0f, z});
                            const float hz = hillGroundHeight(Vector3{x, 0.0f, z + 0.35f}) -
                                             hillGroundHeight(Vector3{x, 0.0f, z - 0.35f});
                            const Vector3 n = Vector3Normalize(Vector3{-hx / 0.7f, 1.0f, -hz / 0.7f});
                            const float shade = 0.92f + 0.14f * (h / std::max(hill.height, 0.5f));
                            const Color c{
                                static_cast<unsigned char>(std::clamp(sandBase.r * shade, 0.0f, 255.0f)),
                                static_cast<unsigned char>(std::clamp(sandBase.g * shade, 0.0f, 255.0f)),
                                static_cast<unsigned char>(std::clamp(sandBase.b * shade, 0.0f, 255.0f)),
                                255};
                            pushVertTo(hb, SurfaceKind::Sand, {x, h + 0.008f, z}, n,
                                       x / tile, z / tile, c);
                        }
                    }
                    const int stride = kDuneGrid + 1;
                    for (int iz = 0; iz < kDuneGrid; ++iz) {
                        for (int ix = 0; ix < kDuneGrid; ++ix) {
                            const unsigned short v00 = static_cast<unsigned short>(baseV + iz * stride + ix);
                            const unsigned short v10 = static_cast<unsigned short>(v00 + 1);
                            const unsigned short v01 = static_cast<unsigned short>(v00 + stride);
                            const unsigned short v11 = static_cast<unsigned short>(v01 + 1);
                            sandAcc.idx.push_back(v01); sandAcc.idx.push_back(v11); sandAcc.idx.push_back(v10);
                            sandAcc.idx.push_back(v01); sandAcc.idx.push_back(v10); sandAcc.idx.push_back(v00);
                        }
                    }
                }
            }

            // 3. Textured cracked-asphalt roads (clean height separation by
            //    axis eliminates intersection Z-fighting) + flush lane lines,
            //    crosswalks, and continuous beveled concrete sidewalks & curbs.
            const auto inOtherRoad = [&](float x, float z, float margin,
                                         const RoadSegment* self) {
                for (const RoadSegment& other : roads_) {
                    if (&other == self) continue;
                    if (std::fabs(x - other.center.x) < other.half.x + margin &&
                        std::fabs(z - other.center.z) < other.half.z + margin) {
                        return true;
                    }
                }
                return false;
            };

            const Color roadColor = ColorHex(kColRoad);
            const Color sidewalkColor = ColorHex(kColSidewalk);
            const Color curbColor = ColorHex(kColCurb);
            const Color markColor = ColorHex(kColMarking);

            constexpr float kSidewalkW = 2.6f;
            constexpr float kSidewalkH = 0.16f;
            constexpr float kCurbW = 0.28f;

            for (const RoadSegment& road : roads_) {
                const bool alongX = road.half.x >= road.half.z;
                // Subtle 4mm height separation prevents coplanar Z-fighting at
                // perpendicular intersections.
                const float roadY = alongX ? 0.026f : 0.030f;
                emitRectAroundRamp(
                    road.center.x - road.half.x, road.center.x + road.half.x,
                    road.center.z - road.half.z, road.center.z + road.half.z,
                    [&](float sx0, float sx1, float sz0, float sz1) {
                        appendTopQuad(SurfaceKind::Asphalt, sx0, sx1, sz0, sz1,
                                      roadY, roadColor);
                    });

                const float length = (alongX ? road.half.x : road.half.z) * 2.0f;
                const float halfW = alongX ? road.half.z : road.half.x;

                // Flush dashed centerlines (outside intersections and ramp cutout).
                if (length >= 24.0f) {
                    const float markY = roadY + 0.008f;
                    for (float a = -length * 0.5f + 4.5f; a < length * 0.5f - 4.5f;
                         a += 7.0f) {
                        const float mx = alongX ? road.center.x + a : road.center.x;
                        const float mz = alongX ? road.center.z : road.center.z + a;
                        if (inOtherRoad(mx, mz, 2.2f, &road)) continue;
                        if (inBasementRampOpening(mx, mz, 2.0f)) continue;
                        if (alongX) {
                            appendTopQuad(SurfaceKind::Default, mx - 1.5f, mx + 1.5f,
                                          mz - 0.14f, mz + 0.14f, markY, markColor);
                        } else {
                            appendTopQuad(SurfaceKind::Default, mx - 0.14f, mx + 0.14f,
                                          mz - 1.5f, mz + 1.5f, markY, markColor);
                        }
                    }
                }

                // Continuous raised beveled concrete sidewalks + curbstones
                // along both sides of the road, cleanly trimmed at crossing
                // roads and around the basement ramp opening so sidewalks
                // never block intersections or float across the ramp trench.
                const float segStep = 2.0f;
                for (const int side : {-1, 1}) {
                    const float latCenter =
                        static_cast<float>(side) * (halfW + kSidewalkW * 0.5f);
                    const float curbLat =
                        static_cast<float>(side) * (halfW + kCurbW * 0.5f);
                    float runStart = 0.0f;
                    bool inRun = false;

                    const auto flushSidewalkRun = [&](float a0, float a1) {
                        const float runLen = a1 - a0;
                        if (runLen < 1.5f) return;
                        const float aMid = (a0 + a1) * 0.5f;
                        if (alongX) {
                            appendBox(SurfaceKind::Sidewalk,
                                      Vector3{road.center.x + aMid, kSidewalkH * 0.5f,
                                              road.center.z + latCenter},
                                      Vector3{runLen, kSidewalkH, kSidewalkW},
                                      sidewalkColor, 0.0f, 0.92f);
                            appendBox(SurfaceKind::Concrete,
                                      Vector3{road.center.x + aMid, kSidewalkH * 0.52f,
                                              road.center.z + curbLat},
                                      Vector3{runLen, kSidewalkH * 1.04f, kCurbW},
                                      curbColor, 0.0f, 0.72f);
                        } else {
                            appendBox(SurfaceKind::Sidewalk,
                                      Vector3{road.center.x + latCenter, kSidewalkH * 0.5f,
                                              road.center.z + aMid},
                                      Vector3{kSidewalkW, kSidewalkH, runLen},
                                      sidewalkColor, 0.0f, 0.92f);
                            appendBox(SurfaceKind::Concrete,
                                      Vector3{road.center.x + curbLat, kSidewalkH * 0.52f,
                                              road.center.z + aMid},
                                      Vector3{kCurbW, kSidewalkH * 1.04f, runLen},
                                      curbColor, 0.0f, 0.72f);
                        }
                    };

                    for (float a = -length * 0.5f; a < length * 0.5f; a += segStep) {
                        const float aEnd = std::min(length * 0.5f, a + segStep);
                        const float aMid = (a + aEnd) * 0.5f;
                        const float sx = alongX ? road.center.x + aMid
                                                : road.center.x + latCenter;
                        const float sz = alongX ? road.center.z + latCenter
                                                : road.center.z + aMid;
                        const bool blocked =
                            inOtherRoad(sx, sz, kSidewalkW * 0.55f + 0.4f, &road) ||
                            inBasementRampOpening(sx, sz, kSidewalkW * 0.55f + 1.1f);
                        if (!blocked) {
                            if (!inRun) {
                                runStart = a;
                                inRun = true;
                            }
                        } else if (inRun) {
                            flushSidewalkRun(runStart, a);
                            inRun = false;
                        }
                    }
                    if (inRun) flushSidewalkRun(runStart, length * 0.5f);
                }
            }

            // 3b. Smooth circular central plaza ring road around the Central Tower.
            if (circularRoad_.enabled && circularRoad_.radius > 8.0f) {
                constexpr int kRingSegs = 56;
                const float rIn = circularRoad_.radius - circularRoad_.halfWidth;
                const float rOut = circularRoad_.radius + circularRoad_.halfWidth;
                const float rMid = circularRoad_.radius;
                const float cx = circularRoad_.center.x;
                const float cz = circularRoad_.center.z;
                const float tile = LightingSystem::tileSizeFor(SurfaceKind::Asphalt);
                const float ringY = 0.032f;
                const Vector3 upN{0.0f, 1.0f, 0.0f};

                for (int s = 0; s < kRingSegs; ++s) {
                    const float a0 = (2.0f * PI * static_cast<float>(s)) / static_cast<float>(kRingSegs);
                    const float a1 = (2.0f * PI * static_cast<float>(s + 1)) / static_cast<float>(kRingSegs);
                    const float am = (a0 + a1) * 0.5f;
                    const float c0 = std::cos(a0), s0 = std::sin(a0);
                    const float c1 = std::cos(a1), s1 = std::sin(a1);
                    const Vector3 pIn0{cx + c0 * rIn, ringY, cz + s0 * rIn};
                    const Vector3 pOut0{cx + c0 * rOut, ringY, cz + s0 * rOut};
                    const Vector3 pOut1{cx + c1 * rOut, ringY, cz + s1 * rOut};
                    const Vector3 pIn1{cx + c1 * rIn, ringY, cz + s1 * rIn};
                    BucketAccum& rb = tileBucketFor(cx + std::cos(am) * rMid,
                                                    cz + std::sin(am) * rMid);
                    auto& aAcc = rb.acc[static_cast<int>(SurfaceKind::Asphalt)];
                    if (aAcc.pos.size() / 3 + 4 < 65500) {
                        const unsigned short v0 = pushVertTo(rb, SurfaceKind::Asphalt, pIn0,  upN, pIn0.x / tile,  pIn0.z / tile,  roadColor);
                        const unsigned short v1 = pushVertTo(rb, SurfaceKind::Asphalt, pOut0, upN, pOut0.x / tile, pOut0.z / tile, roadColor);
                        const unsigned short v2 = pushVertTo(rb, SurfaceKind::Asphalt, pOut1, upN, pOut1.x / tile, pOut1.z / tile, roadColor);
                        const unsigned short v3 = pushVertTo(rb, SurfaceKind::Asphalt, pIn1,  upN, pIn1.x / tile,  pIn1.z / tile,  roadColor);
                        aAcc.idx.push_back(v0); aAcc.idx.push_back(v2); aAcc.idx.push_back(v1);
                        aAcc.idx.push_back(v0); aAcc.idx.push_back(v3); aAcc.idx.push_back(v2);
                    }
                    // Dashed circular centerline stripe.
                    const float chordLen = 2.0f * PI * rMid / static_cast<float>(kRingSegs);
                    const float segYaw = std::atan2(c1 - c0, s1 - s0);
                    if ((s & 1) == 0) {
                        appendBox(SurfaceKind::Default,
                                  Vector3{cx + std::cos(am) * rMid, ringY + 0.01f,
                                          cz + std::sin(am) * rMid},
                                  Vector3{0.26f, 0.02f, chordLen * 0.56f}, markColor, segYaw);
                    }
                    // Inner concrete curb ring (continuous around the central plaza island).
                    const float inCurbR = rIn - kSidewalkW * 0.45f;
                    const float inChord = 2.0f * PI * inCurbR / static_cast<float>(kRingSegs);
                    appendBox(SurfaceKind::Sidewalk,
                              Vector3{cx + std::cos(am) * inCurbR, kSidewalkH * 0.5f,
                                      cz + std::sin(am) * inCurbR},
                              Vector3{kSidewalkW * 0.9f, kSidewalkH, inChord + 0.35f},
                              sidewalkColor, segYaw, 0.92f);
                    // Outer concrete curb ring (open where N/E/S/W cardinal avenues meet the circle).
                    const float outCurbR = rOut + kSidewalkW * 0.45f;
                    const float ox = cx + std::cos(am) * outCurbR;
                    const float oz = cz + std::sin(am) * outCurbR;
                    if (!inOtherRoad(ox, oz, 2.2f, nullptr) &&
                        !inBasementRampOpening(ox, oz, 2.5f)) {
                        const float outChord = 2.0f * PI * outCurbR / static_cast<float>(kRingSegs);
                        appendBox(SurfaceKind::Sidewalk,
                                  Vector3{ox, kSidewalkH * 0.5f, oz},
                                  Vector3{kSidewalkW * 0.9f, kSidewalkH, outChord + 0.35f},
                                  sidewalkColor, segYaw, 0.92f);
                    }
                }
            }

            // 4. Concrete perimeter boundary walls (extended north & south when active;
            //    auto-split into <=150u pieces by appendBox for per-tile culling).
            const float wallLenX = arenaSize_ + kWallThickness * 2.0f;
            const float wallLenZ = (zNorthMax - zSouthMin) + kWallThickness * 2.0f;
            const float wallMidZ = (zNorthMax + zSouthMin) * 0.5f;
            const float wallOff = half + kWallThickness * 0.5f;
            const float southWallOff = -zSouthMin + kWallThickness * 0.5f;
            const float northWallOff = zNorthMax + kWallThickness * 0.5f;
            const Color wallColor = ColorHex(kColWall);
            appendBox(SurfaceKind::Concrete,
                      Vector3{0.0f, kWallHeight * 0.5f, -southWallOff},
                      Vector3{wallLenX, kWallHeight, kWallThickness}, wallColor);
            appendBox(SurfaceKind::Concrete,
                      Vector3{0.0f, kWallHeight * 0.5f, northWallOff},
                      Vector3{wallLenX, kWallHeight, kWallThickness}, wallColor);
            appendBox(SurfaceKind::Concrete,
                      Vector3{-wallOff, kWallHeight * 0.5f, wallMidZ},
                      Vector3{kWallThickness, kWallHeight, wallLenZ}, wallColor);
            appendBox(SurfaceKind::Concrete,
                      Vector3{wallOff, kWallHeight * 0.5f, wallMidZ},
                      Vector3{kWallThickness, kWallHeight, wallLenZ}, wallColor);

            // 5. Central 4-block underground basement baked into its own dedicated
            //    basementCache_ so exploring outdoors skips all underground geometry.
            if (basement_.enabled) {
                const auto appendBBox = [&](SurfaceKind sk, const Vector3& center,
                                            const Vector3& size, Color color,
                                            float yaw = 0.0f, float taper = 1.0f) {
                    appendBoxTo(basementBucket, sk, center, size, color, yaw, taper);
                };
                const auto appendBTopQuad = [&](SurfaceKind sk, float x0, float x1,
                                                float z0, float z1, float y, Color c) {
                    appendTopQuadTo(basementBucket, sk, x0, x1, z0, z1, y, c);
                };
                const auto appendBBottomQuad = [&](SurfaceKind sk, float x0, float x1,
                                                   float z0, float z1, float y, Color c) {
                    appendBottomQuadTo(basementBucket, sk, x0, x1, z0, z1, y, c);
                };

                const float xMin = basement_.center.x - basement_.halfX;
                const float xMax = basement_.center.x + basement_.halfX;
                const float zMin = basement_.center.z - basement_.halfZ;
                const float zMax = basement_.center.z + basement_.halfZ;
                const float fy = basement_.floorY;
                const float cy = basement_.ceilingY;
                const float clearH = cy - fy;
                const float rz0 = basement_.rampTopZ;
                const float rz1 = basement_.rampBottomZ;
                const float rx = basement_.rampX;
                const float rhw = basement_.rampHalfWidth;

                const Color floorCol = ColorHex(0x9a9ea4);
                const Color ceilCol = ColorHex(0x7d838b);
                const Color wallCol = ColorHex(0x888e96);
                const Color ribCol = ColorHex(0x6e747c);
                const Color pillarCol = ColorHex(0x9ea4ac);
                const Color stripeCol = ColorHex(0xc48c2c);
                const Color laneCol = ColorHex(0xb8a878);

                // Floor slab + subtle central North-South aisle markings from South ramp to North side room.
                appendBTopQuad(SurfaceKind::Concrete, xMin, xMax, zMin, zMax, fy, floorCol);
                appendBTopQuad(SurfaceKind::Default, rx - rhw, rx - rhw + 0.25f,
                               rz1 - 2.0f, zMax - 8.0f, fy + 0.015f, laneCol);
                appendBTopQuad(SurfaceKind::Default, rx + rhw - 0.25f, rx + rhw,
                               rz1 - 2.0f, zMax - 8.0f, fy + 0.015f, laneCol);

                // Ceiling underside (split cleanly around the South ramp cutout).
                emitRectAroundRamp(
                    xMin, xMax, zMin, zMax,
                    [&](float sx0, float sx1, float sz0, float sz1) {
                        appendBBottomQuad(SurfaceKind::Concrete, sx0, sx1, sz0, sz1,
                                          cy, ceilCol);
                    });

                // Heavy reinforced concrete ceiling beams connecting the pillar grid.
                static constexpr float kBeamCoords[6] = {
                    -76.0f, -46.0f, -16.0f, 16.0f, 46.0f, 76.0f};
                for (float bx : kBeamCoords) {
                    if (bx < xMin + 1.0f || bx > xMax - 1.0f) continue;
                    appendBBox(SurfaceKind::Concrete,
                               Vector3{bx, cy - 0.35f, basement_.center.z},
                               Vector3{1.1f, 0.7f, basement_.halfZ * 2.0f}, ribCol);
                }
                for (float bz : kBeamCoords) {
                    if (bz < zMin + 1.0f || bz > zMax - 1.0f) continue;
                    if (bz >= rz0 - 1.0f && bz <= rz1 + 1.0f) {
                        const float eLen = (rx - rhw) - xMin;
                        const float wLen = xMax - (rx + rhw);
                        appendBBox(SurfaceKind::Concrete,
                                   Vector3{xMin + eLen * 0.5f, cy - 0.35f, bz},
                                   Vector3{eLen, 0.7f, 1.1f}, ribCol);
                        appendBBox(SurfaceKind::Concrete,
                                   Vector3{rx + rhw + wLen * 0.5f, cy - 0.35f, bz},
                                   Vector3{wLen, 0.7f, 1.1f}, ribCol);
                    } else {
                        appendBBox(SurfaceKind::Concrete,
                                   Vector3{basement_.center.x, cy - 0.35f, bz},
                                   Vector3{basement_.halfX * 2.0f, 0.7f, 1.1f}, ribCol);
                    }
                }

                // Four concrete perimeter walls (North wall split around 24u side-room archway).
                const float totalWallH = -fy;
                const float wallMidY = fy * 0.5f;
                appendBBox(SurfaceKind::Concrete,
                           Vector3{xMin - 0.6f, wallMidY, basement_.center.z},
                           Vector3{1.2f, totalWallH, basement_.halfZ * 2.0f + 2.4f},
                           wallCol);
                if (basement_.hasAllySideRoom) {
                    const float ad0 = basement_.allyDoorCenterZ - basement_.allyDoorHalfW;
                    const float ad1 = basement_.allyDoorCenterZ + basement_.allyDoorHalfW;
                    const float arMaxX = basement_.allyRoomMaxX;
                    const float arMinZ = basement_.allyRoomMinZ;
                    const float arMaxZ = basement_.allyRoomMaxZ;
                    const float arD = arMaxX - xMax;
                    const float arW = arMaxZ - arMinZ;
                    const float arMidX = (xMax + arMaxX) * 0.5f;
                    const float arMidZ = (arMinZ + arMaxZ) * 0.5f;
                    const float southLen = ad0 - zMin;
                    const float northLen = zMax - ad1;
                    // +X wall flanking the 24u Ally side-room archway + overhead lintel.
                    appendBBox(SurfaceKind::Concrete,
                               Vector3{xMax + 0.6f, wallMidY, zMin + southLen * 0.5f},
                               Vector3{1.2f, totalWallH, southLen}, wallCol);
                    appendBBox(SurfaceKind::Concrete,
                               Vector3{xMax + 0.6f, wallMidY, ad1 + northLen * 0.5f},
                               Vector3{1.2f, totalWallH, northLen}, wallCol);
                    const float archTopY = std::min(cy, fy + 16.5f);
                    appendBBox(SurfaceKind::Metal,
                               Vector3{xMax + 0.6f, (archTopY + cy) * 0.5f, basement_.allyDoorCenterZ},
                               Vector3{2.2f, cy - archTopY, basement_.allyDoorHalfW * 2.0f + 2.0f}, ribCol);
                    for (const float jz : {ad0 - 0.8f, ad1 + 0.8f}) {
                        appendBBox(SurfaceKind::Metal,
                                   Vector3{xMax + 0.6f, fy + clearH * 0.5f, jz},
                                   Vector3{2.6f, clearH, 1.8f}, ColorHex(0x4c5460));
                    }
                    // Excavated Ally Side Room floor, ceiling, outer walls, beam, lane, & 2 pillars.
                    appendBTopQuad(SurfaceKind::Concrete, xMax, arMaxX, arMinZ, arMaxZ, fy, floorCol);
                    appendBBottomQuad(SurfaceKind::Concrete, xMax, arMaxX, arMinZ, arMaxZ, cy, ceilCol);
                    appendBBox(SurfaceKind::Concrete, Vector3{arMidX, wallMidY, arMinZ - 0.6f},
                               Vector3{arD + 1.2f, totalWallH, 1.2f}, wallCol);
                    appendBBox(SurfaceKind::Concrete, Vector3{arMidX, wallMidY, arMaxZ + 0.6f},
                               Vector3{arD + 1.2f, totalWallH, 1.2f}, wallCol);
                    appendBBox(SurfaceKind::Concrete, Vector3{arMaxX + 0.6f, wallMidY, arMidZ},
                               Vector3{1.2f, totalWallH, arW + 2.4f}, wallCol);
                    appendBBox(SurfaceKind::Concrete, Vector3{arMidX, cy - 0.35f, arMidZ},
                               Vector3{1.2f, 0.7f, arW}, ribCol);
                    appendBTopQuad(SurfaceKind::Default, xMax - 2.0f, arMaxX - 8.0f,
                                   ad0 + 1.0f, ad1 - 1.0f, fy + 0.015f, laneCol);
                    const float aps = basement_.pillarSize;
                    for (const Vector3& p : basement_.allyRoomPillars) {
                        appendBBox(SurfaceKind::Concrete, Vector3{p.x, fy + clearH * 0.5f, p.z},
                                   Vector3{aps, clearH, aps}, pillarCol);
                        appendBBox(SurfaceKind::Concrete, Vector3{p.x, fy + 0.45f, p.z},
                                   Vector3{aps + 0.55f, 0.9f, aps + 0.55f}, ribCol, 0.0f, 0.85f);
                        appendBBox(SurfaceKind::Concrete, Vector3{p.x, cy - 0.45f, p.z},
                                   Vector3{aps + 0.7f, 0.9f, aps + 0.7f}, ribCol);
                        appendBBox(SurfaceKind::Default, Vector3{p.x, fy + 2.2f, p.z},
                                   Vector3{aps + 0.06f, 0.45f, aps + 0.06f}, stripeCol);
                    }

                    // --- Second Small Robot Factory (Ally Assembly & Support Rig) ---
                    const float fx = basement_.allyFactoryPos.x;
                    const float fz = basement_.allyFactoryPos.z;
                    const Color facSteel = ColorHex(0x3a4452);
                    const Color facTrim  = ColorHex(0x6c7a8c);
                    const Color facGreen = ColorHex(0x46e896);
                    const Color facCyan  = ColorHex(0x38dcff);
                    const Color facAmber = ColorHex(0xf2aa38);
                    // Assembly cradle floor pad (flush at floorY)
                    appendBTopQuad(SurfaceKind::Metal, fx - 6.0f, fx + 14.0f,
                                   fz - 9.0f, fz + 9.0f, fy + 0.04f, facSteel);
                    appendBTopQuad(SurfaceKind::Default, fx - 5.6f, fx - 4.9f,
                                   fz - 8.4f, fz + 8.4f, fy + 0.06f, facAmber);
                    appendBTopQuad(SurfaceKind::Default, fx + 13.2f, fx + 13.9f,
                                   fz - 8.4f, fz + 8.4f, fy + 0.06f, facAmber);
                    appendBTopQuad(SurfaceKind::Default, fx - 4.6f, fx + 12.8f,
                                   fz - 7.8f, fz - 7.2f, fy + 0.06f, facGreen);
                    appendBTopQuad(SurfaceKind::Default, fx - 4.6f, fx + 12.8f,
                                   fz + 7.2f, fz + 7.8f, fy + 0.06f, facGreen);

                    // Twin heavy robotic gantry assembly arches flanking the cradle (along Z)
                    for (const float gzOff : {-10.5f, 10.5f}) {
                        const float gz = fz + gzOff;
                        appendBBox(SurfaceKind::Metal, Vector3{fx + 6.0f, fy + 7.5f, gz},
                                   Vector3{19.2f, 15.0f, 2.4f}, facSteel);
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{fx + 6.0f, fy + 1.1f, gz},
                                   Vector3{20.0f, 2.2f, 3.0f}, ribCol, 0.0f, 0.85f);
                        const float innerZ = gz + (gzOff < 0.0f ? 1.28f : -1.28f);
                        for (const float gx : {fx - 1.0f, fx + 6.0f, fx + 13.0f}) {
                            appendBBox(SurfaceKind::Default, Vector3{gx, fy + 7.5f, innerZ},
                                       Vector3{0.55f, 9.5f, 0.22f}, facGreen);
                        }
                        // Overhead articulated assembly arms angled inward over the cradle
                        const float armInZ = gz + (gzOff < 0.0f ? 4.2f : -4.2f);
                        appendBBox(SurfaceKind::Metal, Vector3{fx + 1.0f, fy + 12.2f, armInZ},
                                   Vector3{1.3f, 1.1f, 6.4f}, facTrim);
                        appendBBox(SurfaceKind::Default,
                                   Vector3{fx + 1.0f, fy + 11.4f, armInZ + (gzOff < 0.0f ? 2.8f : -2.8f)},
                                   Vector3{0.65f, 0.85f, 0.65f}, facGreen);
                        appendBBox(SurfaceKind::Metal, Vector3{fx + 9.0f, fy + 12.2f, armInZ},
                                   Vector3{1.3f, 1.1f, 6.4f}, facTrim);
                        appendBBox(SurfaceKind::Default,
                                   Vector3{fx + 9.0f, fy + 11.4f, armInZ + (gzOff < 0.0f ? 2.8f : -2.8f)},
                                   Vector3{0.65f, 0.85f, 0.65f}, facAmber);
                    }
                    // Overhead gantry cross-bridges spanning the bay
                    for (const float bx : {fx - 2.5f, fx + 6.0f, fx + 14.5f}) {
                        appendBBox(SurfaceKind::Metal, Vector3{bx, fy + 15.2f, fz},
                                   Vector3{2.2f, 1.8f, 23.6f}, facSteel);
                        appendBBox(SurfaceKind::Default, Vector3{bx, fy + 14.1f, fz},
                                   Vector3{0.55f, 0.35f, 14.0f}, facGreen);
                    }
                    // Overhead hoist winch carriage directly above the SR2 assembly bay
                    appendBBox(SurfaceKind::Metal, Vector3{fx, fy + 13.8f, fz},
                               Vector3{3.6f, 1.4f, 4.4f}, facTrim);
                    appendBBox(SurfaceKind::Default, Vector3{fx, fy + 12.9f, fz},
                               Vector3{2.4f, 0.25f, 2.8f}, facAmber);

                    // Rear Chassis Fabrication Core Wall against the back +X wall
                    appendBBox(SurfaceKind::Metal, Vector3{fx + 23.0f, fy + 8.0f, fz},
                               Vector3{9.6f, 16.0f, 31.5f}, facSteel);
                    appendBBox(SurfaceKind::FacadeTrim, Vector3{fx + 22.5f, fy + 16.5f, fz},
                               Vector3{10.4f, 1.4f, 32.4f}, facTrim, 0.0f, 0.90f);
                    for (const float rzCore : {-9.0f, 0.0f, 9.0f}) {
                        appendBBox(SurfaceKind::Metal, Vector3{fx + 17.9f, fy + 8.2f, fz + rzCore},
                                   Vector3{0.9f, 12.2f, 3.6f}, ribCol);
                        appendBBox(SurfaceKind::Default, Vector3{fx + 17.3f, fy + 8.2f, fz + rzCore},
                                   Vector3{0.45f, 9.6f, 1.8f}, facGreen);
                    }
                    // Interactive Assembly Terminal Console Pedestal beside front-south pylon!
                    appendBBox(SurfaceKind::Metal, Vector3{fx - 10.0f, fy + 2.1f, fz - 10.5f},
                               Vector3{2.2f, 4.2f, 2.2f}, facSteel);
                    appendBBox(SurfaceKind::Metal, Vector3{fx - 10.4f, fy + 4.3f, fz - 10.5f},
                               Vector3{1.6f, 2.0f, 2.6f}, ribCol);
                    appendBBox(SurfaceKind::Default, Vector3{fx - 11.25f, fy + 4.4f, fz - 10.5f},
                               Vector3{0.18f, 1.45f, 2.1f}, facGreen);
                    appendBBox(SurfaceKind::Default, Vector3{fx - 10.0f, fy + 5.6f, fz - 10.5f},
                               Vector3{0.45f, 0.35f, 2.0f}, facCyan);
                    // Flanking spare parts storage crates along the side alcoves
                    for (const float czCrate : {-32.0f, 32.0f}) {
                        appendBBox(SurfaceKind::Metal, Vector3{fx + 8.0f, fy + 1.8f, fz + czCrate},
                                   Vector3{10.5f, 3.6f, 5.8f}, facSteel);
                        appendBBox(SurfaceKind::Default, Vector3{fx + 8.0f, fy + 3.7f, fz + czCrate},
                                   Vector3{8.2f, 0.25f, 4.6f}, facAmber);
                    }
                } else {
                    appendBBox(SurfaceKind::Concrete,
                               Vector3{xMax + 0.6f, wallMidY, basement_.center.z},
                               Vector3{1.2f, totalWallH, basement_.halfZ * 2.0f + 2.4f},
                               wallCol);
                }
                appendBBox(SurfaceKind::Concrete,
                           Vector3{basement_.center.x, wallMidY, zMin - 0.6f},
                           Vector3{basement_.halfX * 2.0f, totalWallH, 1.2f}, wallCol);
                if (basement_.hasSideRoom) {
                    const float doorHalf = basement_.sideDoorHalfW;
                    const float srMinX = basement_.sideRoomMinX;
                    const float srMaxX = basement_.sideRoomMaxX;
                    const float srMaxZ = basement_.sideRoomMaxZ;
                    const float srW = srMaxX - srMinX;
                    const float srD = srMaxZ - zMax;
                    const float srMidX = (srMinX + srMaxX) * 0.5f;
                    const float srMidZ = (zMax + srMaxZ) * 0.5f;
                    const float leftLen = (-doorHalf) - xMin;
                    const float rightLen = xMax - doorHalf;
                    // North wall flanking the 24u fortified archway into the side room.
                    appendBBox(SurfaceKind::Concrete,
                               Vector3{xMin + leftLen * 0.5f, wallMidY, zMax + 0.6f},
                               Vector3{leftLen, totalWallH, 1.2f}, wallCol);
                    appendBBox(SurfaceKind::Concrete,
                               Vector3{doorHalf + rightLen * 0.5f, wallMidY, zMax + 0.6f},
                               Vector3{rightLen, totalWallH, 1.2f}, wallCol);
                    // Overhead armored bunker lintel & flanking jamb piers framing the archway.
                    const float archTopY = std::min(cy, fy + 16.5f);
                    appendBBox(SurfaceKind::Metal,
                               Vector3{0.0f, (archTopY + cy) * 0.5f, zMax + 0.6f},
                               Vector3{doorHalf * 2.0f + 2.0f, cy - archTopY, 2.2f}, ribCol);
                    for (const float jx : {-doorHalf - 0.8f, doorHalf + 0.8f}) {
                        appendBBox(SurfaceKind::Metal,
                                   Vector3{jx, fy + clearH * 0.5f, zMax + 0.6f},
                                   Vector3{1.8f, clearH, 2.6f}, ColorHex(0x4c5460));
                    }
                    // Excavated Side Room floor, ceiling, outer walls, beams, & 4 support pillars!
                    appendBTopQuad(SurfaceKind::Concrete, srMinX, srMaxX, zMax, srMaxZ, fy, floorCol);
                    appendBBottomQuad(SurfaceKind::Concrete, srMinX, srMaxX, zMax, srMaxZ, cy, ceilCol);
                    appendBBox(SurfaceKind::Concrete, Vector3{srMinX - 0.6f, wallMidY, srMidZ},
                               Vector3{1.2f, totalWallH, srD + 1.2f}, wallCol);
                    appendBBox(SurfaceKind::Concrete, Vector3{srMaxX + 0.6f, wallMidY, srMidZ},
                               Vector3{1.2f, totalWallH, srD + 1.2f}, wallCol);
                    appendBBox(SurfaceKind::Concrete, Vector3{srMidX, wallMidY, srMaxZ + 0.6f},
                               Vector3{srW + 2.4f, totalWallH, 1.2f}, wallCol);
                    appendBBox(SurfaceKind::Concrete, Vector3{srMidX, cy - 0.35f, zMax + srD * 0.5f},
                               Vector3{srW, 0.7f, 1.2f}, ribCol);
                    appendBTopQuad(SurfaceKind::Default, -doorHalf + 1.0f, doorHalf - 1.0f,
                                   zMax - 2.0f, srMaxZ - 8.0f, fy + 0.015f, laneCol);
                    const float sps = basement_.pillarSize;
                    for (const Vector3& p : basement_.sideRoomPillars) {
                        appendBBox(SurfaceKind::Concrete, Vector3{p.x, fy + clearH * 0.5f, p.z},
                                   Vector3{sps, clearH, sps}, pillarCol);
                        appendBBox(SurfaceKind::Concrete, Vector3{p.x, fy + 0.45f, p.z},
                                   Vector3{sps + 0.55f, 0.9f, sps + 0.55f}, ribCol, 0.0f, 0.85f);
                        appendBBox(SurfaceKind::Concrete, Vector3{p.x, cy - 0.45f, p.z},
                                   Vector3{sps + 0.7f, 0.9f, sps + 0.7f}, ribCol);
                        appendBBox(SurfaceKind::Default, Vector3{p.x, fy + 2.2f, p.z},
                                   Vector3{sps + 0.06f, 0.45f, sps + 0.06f}, stripeCol);
                    }

                    // --- Small Robot Factory Fabrication Bay inside North Side Room ---
                    if (basement_.hasSmallRobotFactory) {
                        const float fz = basement_.factorySpawnPos.z;
                        const Color facSteel = ColorHex(0x3a4452);
                        const Color facTrim  = ColorHex(0x6c7a8c);
                        const Color facCyan  = ColorHex(0x38dcff);
                        const Color facAmber = ColorHex(0xf2aa38);
                        // Spawn/assembly cradle floor pad (flush at floorY so walking is seamless)
                        appendBTopQuad(SurfaceKind::Metal, -9.0f, 9.0f, fz - 6.0f, fz + 14.0f,
                                       fy + 0.04f, facSteel);
                        appendBTopQuad(SurfaceKind::Default, -8.4f, 8.4f, fz - 5.6f, fz - 4.9f,
                                       fy + 0.06f, facAmber);
                        appendBTopQuad(SurfaceKind::Default, -8.4f, 8.4f, fz + 13.2f, fz + 13.9f,
                                       fy + 0.06f, facAmber);
                        appendBTopQuad(SurfaceKind::Default, -7.8f, -7.2f, fz - 4.6f, fz + 12.8f,
                                       fy + 0.06f, facCyan);
                        appendBTopQuad(SurfaceKind::Default,  7.2f,  7.8f, fz - 4.6f, fz + 12.8f,
                                       fy + 0.06f, facCyan);

                        // Twin heavy robotic gantry assembly arches flanking the cradle
                        for (const float gx : {-10.5f, 10.5f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{gx, fy + 7.5f, fz + 6.0f},
                                       Vector3{2.4f, 15.0f, 19.2f}, facSteel);
                            appendBBox(SurfaceKind::FacadeTrim, Vector3{gx, fy + 1.1f, fz + 6.0f},
                                       Vector3{3.0f, 2.2f, 20.0f}, ribCol, 0.0f, 0.85f);
                            // Vertical glowing fabrication status conduits on inner gantry face
                            const float innerX = gx + (gx < 0.0f ? 1.28f : -1.28f);
                            for (const float gz : {fz - 1.0f, fz + 6.0f, fz + 13.0f}) {
                                appendBBox(SurfaceKind::Default, Vector3{innerX, fy + 7.5f, gz},
                                           Vector3{0.22f, 9.5f, 0.55f}, facCyan);
                            }
                            // Articulated overhead robotic assembly arms angled inward over cradle
                            const float armInX = gx + (gx < 0.0f ? 4.2f : -4.2f);
                            appendBBox(SurfaceKind::Metal, Vector3{armInX, fy + 12.2f, fz + 1.0f},
                                       Vector3{6.4f, 1.1f, 1.3f}, facTrim);
                            appendBBox(SurfaceKind::Default, Vector3{armInX + (gx < 0.0f ? 2.8f : -2.8f),
                                                                     fy + 11.4f, fz + 1.0f},
                                       Vector3{0.65f, 0.85f, 0.65f}, facCyan);
                            appendBBox(SurfaceKind::Metal, Vector3{armInX, fy + 12.2f, fz + 9.0f},
                                       Vector3{6.4f, 1.1f, 1.3f}, facTrim);
                            appendBBox(SurfaceKind::Default, Vector3{armInX + (gx < 0.0f ? 2.8f : -2.8f),
                                                                     fy + 11.4f, fz + 9.0f},
                                       Vector3{0.65f, 0.85f, 0.65f}, facAmber);
                        }
                        // Overhead gantry cross-bridge spanning the bay
                        for (const float bz : {fz - 2.5f, fz + 6.0f, fz + 14.5f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{0.0f, fy + 15.2f, bz},
                                       Vector3{23.6f, 1.8f, 2.2f}, facSteel);
                            appendBBox(SurfaceKind::Default, Vector3{0.0f, fy + 14.1f, bz},
                                       Vector3{14.0f, 0.35f, 0.55f}, facCyan);
                        }

                        // Rear Chassis Fabrication Core Wall & power conduits against back North wall
                        appendBBox(SurfaceKind::Metal, Vector3{0.0f, fy + 8.0f, fz + 23.0f},
                                   Vector3{31.5f, 16.0f, 9.6f}, facSteel);
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{0.0f, fy + 16.5f, fz + 22.5f},
                                   Vector3{32.4f, 1.4f, 10.4f}, facTrim, 0.0f, 0.90f);
                        // 3 glowing blue-cyan fabrication reactor tubes recessed into core face
                        for (const float rxCore : {-9.0f, 0.0f, 9.0f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{rxCore, fy + 8.2f, fz + 17.9f},
                                       Vector3{3.6f, 12.2f, 0.9f}, ribCol);
                            appendBBox(SurfaceKind::Default, Vector3{rxCore, fy + 8.2f, fz + 17.3f},
                                       Vector3{1.8f, 9.6f, 0.45f}, facCyan);
                        }
                        // Flanking spare SR1/SR2 chassis parts crates along the side alcoves
                        for (const float cxCrate : {-34.0f, 34.0f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{cxCrate, fy + 1.8f, fz + 8.0f},
                                       Vector3{5.8f, 3.6f, 10.5f}, facSteel);
                            appendBBox(SurfaceKind::Default, Vector3{cxCrate, fy + 3.7f, fz + 8.0f},
                                       Vector3{4.6f, 0.25f, 8.2f}, facAmber);
                        }
                    }
                } else {
                    appendBBox(SurfaceKind::Concrete,
                               Vector3{basement_.center.x, wallMidY, zMax + 0.6f},
                               Vector3{basement_.halfX * 2.0f, totalWallH, 1.2f}, wallCol);
                }

                // Fortified bunker gatehouse frame at the bottom of the South ramp (z = rz1).
                if (basement_.hasGate) {
                    const float gateTopY = std::min(cy, fy + basement_.gateClearHeight);
                    const Color armorDark = ColorHex(0x3a424e);
                    const Color armorMid = ColorHex(0x545e6c);
                    // Overhead armored bunker bulkhead lintel above the blast doors.
                    appendBBox(SurfaceKind::Metal,
                               Vector3{rx, (gateTopY + cy) * 0.5f, rz1},
                               Vector3{rhw * 2.0f + 3.2f, cy - gateTopY, 3.2f}, armorDark);
                    appendBBox(SurfaceKind::Default,
                               Vector3{rx, gateTopY + 0.7f, rz1 - 1.65f},
                               Vector3{rhw * 2.0f + 1.0f, 0.75f, 0.25f}, stripeCol);
                    appendBBox(SurfaceKind::Default,
                               Vector3{rx, gateTopY + 0.7f, rz1 + 1.65f},
                               Vector3{rhw * 2.0f + 1.0f, 0.75f, 0.25f}, stripeCol);
                    // Heavy flanking armored bunker gate jamb pylons.
                    for (const float side : {-1.0f, 1.0f}) {
                        appendBBox(SurfaceKind::Metal,
                                   Vector3{rx + side * (rhw + 1.3f), fy + clearH * 0.5f, rz1},
                                   Vector3{2.4f, clearH, 3.6f}, armorMid);
                    }
                }

                for (float bx = xMin + 16.0f; bx <= xMax - 16.0f; bx += 20.0f) {
                    if (std::fabs(bx - rx) > rhw + 2.0f) {
                        appendBBox(SurfaceKind::Concrete, Vector3{bx, fy + clearH * 0.5f, zMin + 0.35f},
                                   Vector3{1.0f, clearH, 0.7f}, ribCol);
                    }
                    if (!basement_.hasSideRoom || std::fabs(bx) > basement_.sideDoorHalfW + 1.5f) {
                        appendBBox(SurfaceKind::Concrete, Vector3{bx, fy + clearH * 0.5f, zMax - 0.35f},
                                   Vector3{1.0f, clearH, 0.7f}, ribCol);
                    }
                }
                for (float bz = zMin + 15.0f; bz <= zMax - 15.0f; bz += 20.0f) {
                    appendBBox(SurfaceKind::Concrete, Vector3{xMin + 0.35f, fy + clearH * 0.5f, bz},
                               Vector3{0.7f, clearH, 1.0f}, ribCol);
                    if (!basement_.hasAllySideRoom ||
                        std::fabs(bz - basement_.allyDoorCenterZ) > basement_.allyDoorHalfW + 1.5f) {
                        appendBBox(SurfaceKind::Concrete, Vector3{xMax - 0.35f, fy + clearH * 0.5f, bz},
                                   Vector3{0.7f, clearH, 1.0f}, ribCol);
                    }
                }

                // Spaced concrete support pillars with chamfered plinth,
                // hazard safety band, and flared ceiling capital.
                const float ps = basement_.pillarSize;
                for (const Vector3& p : basement_.pillars) {
                    appendBBox(SurfaceKind::Concrete, Vector3{p.x, fy + clearH * 0.5f, p.z},
                               Vector3{ps, clearH, ps}, pillarCol);
                    appendBBox(SurfaceKind::Concrete, Vector3{p.x, fy + 0.45f, p.z},
                               Vector3{ps + 0.55f, 0.9f, ps + 0.55f}, ribCol, 0.0f, 0.85f);
                    appendBBox(SurfaceKind::Concrete, Vector3{p.x, cy - 0.45f, p.z},
                               Vector3{ps + 0.7f, 0.9f, ps + 0.7f}, ribCol);
                    appendBBox(SurfaceKind::Default, Vector3{p.x, fy + 2.0f, p.z},
                               Vector3{ps + 0.06f, 0.45f, ps + 0.06f}, stripeCol);
                }

                // Single sloped asphalt access ramp descending North from (rx, 0, rz0) down to (rx, fy, rz1).
                {
                    const float run = rz1 - rz0;
                    const float rise = -fy;
                    const float slopeLen = std::sqrt(run * run + rise * rise);
                    const Vector3 rampNorm = Vector3Normalize(Vector3{0.0f, run, rise});
                    const float tile = LightingSystem::tileSizeFor(SurfaceKind::Asphalt);
                    auto& aAcc = basementBucket.acc[static_cast<int>(SurfaceKind::Asphalt)];
                    const float yTop = 0.025f;
                    const float yBot = fy + 0.025f;
                    // Counter-clockwise when viewed from above (+Y/+Z normal):
                    // (-x, zBot) -> (+x, zBot) -> (+x, zTop) -> (-x, zTop)
                    const unsigned short rv0 =
                        pushVertTo(basementBucket, SurfaceKind::Asphalt, {rx - rhw, yBot, rz1},
                                   rampNorm, (rx - rhw) / tile, slopeLen / tile, roadColor);
                    const unsigned short rv1 =
                        pushVertTo(basementBucket, SurfaceKind::Asphalt, {rx + rhw, yBot, rz1},
                                   rampNorm, (rx + rhw) / tile, slopeLen / tile, roadColor);
                    const unsigned short rv2 =
                        pushVertTo(basementBucket, SurfaceKind::Asphalt, {rx + rhw, yTop, rz0},
                                   rampNorm, (rx + rhw) / tile, 0.0f, roadColor);
                    const unsigned short rv3 =
                        pushVertTo(basementBucket, SurfaceKind::Asphalt, {rx - rhw, yTop, rz0},
                                   rampNorm, (rx - rhw) / tile, 0.0f, roadColor);
                    aAcc.idx.push_back(rv0); aAcc.idx.push_back(rv1); aAcc.idx.push_back(rv2);
                    aAcc.idx.push_back(rv0); aAcc.idx.push_back(rv2); aAcc.idx.push_back(rv3);

                    // Flush ramp safety stripe dashes down the center of the slope.
                    for (int s = 0; s < 5; ++s) {
                        const float t0 = 0.08f + static_cast<float>(s) * 0.19f;
                        const float t1 = t0 + 0.10f;
                        const float sz0 = rz0 + run * t0;
                        const float sz1 = rz0 + run * t1;
                        const float sy0 = yTop - rise * t0 + 0.03f;
                        const float sy1 = yTop - rise * t1 + 0.03f;
                        auto& dAcc = basementBucket.acc[static_cast<int>(SurfaceKind::Default)];
                        const unsigned short mv0 = pushVertTo(basementBucket, SurfaceKind::Default,
                            {rx - 0.16f, sy1, sz1}, rampNorm, 0.0f, 1.0f, stripeCol);
                        const unsigned short mv1 = pushVertTo(basementBucket, SurfaceKind::Default,
                            {rx + 0.16f, sy1, sz1}, rampNorm, 1.0f, 1.0f, stripeCol);
                        const unsigned short mv2 = pushVertTo(basementBucket, SurfaceKind::Default,
                            {rx + 0.16f, sy0, sz0}, rampNorm, 1.0f, 0.0f, stripeCol);
                        const unsigned short mv3 = pushVertTo(basementBucket, SurfaceKind::Default,
                            {rx - 0.16f, sy0, sz0}, rampNorm, 0.0f, 0.0f, stripeCol);
                        dAcc.idx.push_back(mv0); dAcc.idx.push_back(mv1); dAcc.idx.push_back(mv2);
                        dAcc.idx.push_back(mv0); dAcc.idx.push_back(mv2); dAcc.idx.push_back(mv3);
                    }
                }

                // South ramp retaining walls + street safety parapets.
                const float underLen = (rz1 - rz0) + 1.6f;
                const float underMidZ = (rz0 + rz1) * 0.5f;
                appendBBox(SurfaceKind::Concrete,
                           Vector3{rx - rhw - 0.4f, (cy + fy) * 0.5f, underMidZ},
                           Vector3{0.8f, cy - fy, underLen}, wallCol);
                appendBBox(SurfaceKind::Concrete,
                           Vector3{rx + rhw + 0.4f, (cy + fy) * 0.5f, underMidZ},
                           Vector3{0.8f, cy - fy, underLen}, wallCol);
                const float paraLen = (rz1 - rz0) + 0.8f;
                const float paraMidZ = (rz0 + rz1 + 0.8f) * 0.5f;
                appendBBox(SurfaceKind::Concrete,
                           Vector3{rx - rhw - 0.4f, (1.05f + cy) * 0.5f, paraMidZ},
                           Vector3{0.8f, 1.05f - cy, paraLen}, wallCol);
                appendBBox(SurfaceKind::Concrete,
                           Vector3{rx + rhw + 0.4f, (1.05f + cy) * 0.5f, paraMidZ},
                           Vector3{0.8f, 1.05f - cy, paraLen}, wallCol);
                appendBBox(SurfaceKind::Concrete,
                           Vector3{rx, (1.05f + cy) * 0.5f, rz1 + 0.4f},
                           Vector3{rhw * 2.0f + 1.6f, 1.05f - cy, 0.8f}, wallCol);
                appendBBox(SurfaceKind::Concrete,
                           Vector3{rx, (cy + fy) * 0.5f, rz0 - 0.4f},
                           Vector3{rhw * 2.0f + 0.2f, cy - fy, 0.8f}, ribCol);
                appendBBox(SurfaceKind::Default,
                           Vector3{rx - rhw - 0.4f, 1.08f, paraMidZ},
                           Vector3{0.86f, 0.12f, paraLen}, stripeCol);
                appendBBox(SurfaceKind::Default,
                           Vector3{rx + rhw + 0.4f, 1.08f, paraMidZ},
                           Vector3{0.86f, 0.12f, paraLen}, stripeCol);
                appendBBox(SurfaceKind::Default,
                           Vector3{rx, 1.08f, rz1 + 0.4f},
                           Vector3{rhw * 2.0f + 1.66f, 0.12f, 0.86f}, stripeCol);
                appendBBox(SurfaceKind::Metal,
                           Vector3{rx - rhw - 0.6f, 0.9f, rz0 - 0.4f},
                           Vector3{0.7f, 1.8f, 0.7f}, ribCol);
                appendBBox(SurfaceKind::Metal,
                           Vector3{rx + rhw + 0.6f, 0.9f, rz0 - 0.4f},
                           Vector3{0.7f, 1.8f, 0.7f}, ribCol);
            }

            const auto uploadBucket = [](const BucketAccum& b) -> std::unique_ptr<StaticCubeMeshCache> {
                auto cache = std::make_unique<StaticCubeMeshCache>();
                for (int si = 0; si < kSurfaceKindCount; ++si) {
                    const MeshAccum& a = b.acc[si];
                    const int vertices = static_cast<int>(a.pos.size() / 3);
                    const int triangles = static_cast<int>(a.idx.size() / 3);
                    if (vertices == 0 || triangles == 0) continue;
                    Mesh mesh{};
                    mesh.vertexCount = vertices;
                    mesh.triangleCount = triangles;
                    mesh.vertices = static_cast<float*>(
                        RL_MALLOC(static_cast<size_t>(vertices) * 3 * sizeof(float)));
                    mesh.normals = static_cast<float*>(
                        RL_MALLOC(static_cast<size_t>(vertices) * 3 * sizeof(float)));
                    mesh.texcoords = static_cast<float*>(
                        RL_MALLOC(static_cast<size_t>(vertices) * 2 * sizeof(float)));
                    mesh.colors = static_cast<unsigned char*>(
                        RL_MALLOC(static_cast<size_t>(vertices) * 4 * sizeof(unsigned char)));
                    mesh.indices = static_cast<unsigned short*>(
                        RL_MALLOC(static_cast<size_t>(triangles) * 3 * sizeof(unsigned short)));
                    std::memcpy(mesh.vertices, a.pos.data(),
                                static_cast<size_t>(vertices) * 3 * sizeof(float));
                    std::memcpy(mesh.normals, a.nrm.data(),
                                static_cast<size_t>(vertices) * 3 * sizeof(float));
                    std::memcpy(mesh.texcoords, a.uv.data(),
                                static_cast<size_t>(vertices) * 2 * sizeof(float));
                    std::memcpy(mesh.colors, a.col.data(),
                                static_cast<size_t>(vertices) * 4 * sizeof(unsigned char));
                    std::memcpy(mesh.indices, a.idx.data(),
                                static_cast<size_t>(triangles) * 3 * sizeof(unsigned short));
                    UploadMesh(&mesh, false);
                    cache->meshes[si] = mesh;
                }
                return cache;
            };

            groundTiles_.clear();
            groundTiles_.reserve(tileBuckets.size());
            for (const BucketAccum& tb : tileBuckets) {
                if (!tb.any) continue;
                GroundTile gt;
                gt.boundsMin = tb.bMin;
                gt.boundsMax = tb.bMax;
                gt.boundsCenter = Vector3Scale(Vector3Add(tb.bMin, tb.bMax), 0.5f);
                gt.boundsRadius =
                    Vector3Length(Vector3Scale(Vector3Subtract(tb.bMax, tb.bMin), 0.5f));
                gt.cache = uploadBucket(tb);
                groundTiles_.push_back(std::move(gt));
            }
            if (basementBucket.any) {
                basementCache_ = uploadBucket(basementBucket);
            }
        }

        if (!groundTiles_.empty() || basementCache_ != nullptr) {
            const float fogMax = LightingSystem::kFogEnd + 16.0f;
            const float fogMaxSq = fogMax * fogMax;
            const bool underground = (cameraPos != nullptr && cameraPos->y < -0.5f);

            // Queue only frustum- and fog-visible surface ground tiles (skip
            // distant outdoor ground when deep underground in the basement).
            for (const GroundTile& gt : groundTiles_) {
                if (!gt.cache) continue;
                if (cameraPos != nullptr) {
                    if (underground &&
                        (gt.boundsMax.x < basement_.rampX - 40.0f ||
                         gt.boundsMin.x > basement_.rampX + 40.0f ||
                         gt.boundsMax.z < basement_.rampTopZ - 40.0f ||
                         gt.boundsMin.z > basement_.rampBottomZ + 40.0f)) {
                        continue;
                    }
                    const Vector3 clamped{
                        std::clamp(cameraPos->x, gt.boundsMin.x, gt.boundsMax.x),
                        std::clamp(cameraPos->y, gt.boundsMin.y, gt.boundsMax.y),
                        std::clamp(cameraPos->z, gt.boundsMin.z, gt.boundsMax.z),
                    };
                    if (Vector3DistanceSqr(*cameraPos, clamped) > fogMaxSq) continue;
                }
                if (frustum != nullptr &&
                    !frustum->intersectsSphere(gt.boundsCenter, gt.boundsRadius)) {
                    continue;
                }
                for (int si = 0; si < kSurfaceKindCount; ++si) {
                    if (gt.cache->meshes[si].vertexCount > 0) {
                        lighting->queueStaticCubeMesh(gt.cache->meshes[si],
                                                      static_cast<SurfaceKind>(si));
                    }
                }
            }

            // Queue underground basement mesh ONLY when underground or near its ramp trench.
            if (basementCache_ != nullptr && basement_.enabled) {
                bool drawBasement = true;
                if (cameraPos != nullptr && cameraPos->y >= 2.0f) {
                    const float rampMidZ = (basement_.rampTopZ + basement_.rampBottomZ) * 0.5f;
                    const float dx = cameraPos->x - basement_.rampX;
                    const float dz = cameraPos->z - rampMidZ;
                    const float rampRange = LightingSystem::kFogEnd + 55.0f;
                    drawBasement = (dx * dx + dz * dz <= rampRange * rampRange);
                }
                if (drawBasement) {
                    for (int si = 0; si < kSurfaceKindCount; ++si) {
                        if (basementCache_->meshes[si].vertexCount > 0) {
                            lighting->queueStaticCubeMesh(basementCache_->meshes[si],
                                                          static_cast<SurfaceKind>(si));
                        }
                    }
                }
            }

            // Flush all visible ground & basement tiles grouped by SurfaceKind
            // (<= 8 PBR/normal binds total across all visible tiles!).
            lighting->flushStaticCubeMeshes();

            // Dynamic fortified twin-leaf blast gate at the bottom of the South basement ramp.
            if (basement_.enabled && basement_.hasGate) {
                const bool drawGate =
                    cameraPos == nullptr ||
                    cameraPos->y < 2.5f ||
                    Vector3DistanceSqr(*cameraPos,
                                       Vector3{basement_.rampX, basement_.floorY * 0.5f,
                                               basement_.rampBottomZ}) < 190.0f * 190.0f;
                if (drawGate) {
                    const float leafW = basement_.rampHalfWidth;
                    const float slide = leafW * basementGateOpenFrac_;
                    const float gateH =
                        std::min(basement_.ceilingY - basement_.floorY - 0.4f,
                                 basement_.gateClearHeight - 0.2f);
                    const float baseY = basement_.floorY;
                    const Color armorCol{58, 66, 78, 255};
                    const Color ribCol{38, 44, 52, 255};
                    const Color hazardCol{218, 168, 40, 255};
                    const Color statusCol = basementGateOpenFrac_ > 0.25f
                                                ? Color{68, 248, 144, 255}
                                                : Color{255, 62, 48, 255};
                    for (const float side : {-1.0f, 1.0f}) {
                        const float lx = basement_.rampX + side * (slide + leafW * 0.5f);
                        lighting->drawCube(Vector3{lx, baseY + gateH * 0.5f, basement_.rampBottomZ},
                                           Vector3{leafW - 0.14f, gateH, 2.0f},
                                           armorCol, 0.0f, false, 1.0f, 0.0f, 0.0f,
                                           SurfaceKind::Metal);
                        for (const float ry : {2.4f, 8.2f, 13.8f}) {
                            if (ry > gateH - 1.0f) continue;
                            lighting->drawCube(
                                Vector3{lx, baseY + ry, basement_.rampBottomZ},
                                Vector3{leafW - 0.4f, 0.85f, 2.32f},
                                ry < 3.0f ? hazardCol : ribCol, 0.0f, false, 1.0f, 0.0f, 0.0f,
                                SurfaceKind::Metal);
                        }
                        lighting->drawCube(
                            Vector3{lx, baseY + gateH * 0.5f, basement_.rampBottomZ},
                            Vector3{0.42f, gateH * 0.68f, 2.42f},
                            statusCol, 0.0f, true, 1.9f);
                    }
                }
            }

            // Emissive basement ceiling strip lights, wall sconces & entrance beacons.
            // Skip sealed underground fixtures when the player is far above ground.
            if (basement_.enabled) {
                const bool nearUnderground = (cameraPos == nullptr || cameraPos->y < 1.5f);
                const bool nearRamp =
                    cameraPos == nullptr ||
                    (cameraPos->z <= basement_.rampBottomZ + 22.0f &&
                     cameraPos->z >= basement_.rampTopZ - 18.0f &&
                     std::fabs(cameraPos->x - basement_.rampX) <= 36.0f);
                const Color lampCol = ColorHex(0xffe0a8);
                const Color beaconCol = ColorHex(0xffa030);
                for (const Vector3& lp : basement_.lights) {
                    const bool isEntrance = lp.y > 0.0f;
                    const bool isRampWall =
                        !isEntrance && lp.y < basement_.ceilingY - 0.8f;
                    if (!isEntrance && !nearUnderground && !(nearRamp && isRampWall)) {
                        continue;
                    }
                    const Color c = (isEntrance || isRampWall) ? beaconCol : lampCol;
                    const Vector3 sz = isEntrance
                                           ? Vector3{0.48f, 0.36f, 0.48f}
                                           : (isRampWall ? Vector3{0.22f, 0.24f, 1.8f}
                                                         : Vector3{3.6f, 0.22f, 0.75f});
                    lighting->drawCube(lp, sz, c, /*emissive=*/true);
                    lighting->queueLightOrb(
                        lp, isEntrance ? 0.36f : (isRampWall ? 0.28f : 0.56f),
                        !isEntrance);
                }
            }
            return;
        }
    }

    // Fallback path (tests without LightingSystem).
    const Color sandColor = ColorHex(kColSand);
    DrawCube(Vector3{0.0f, -0.01f, 0.0f}, arenaSize_, 0.02f, arenaSize_, sandColor);
    const Color roadColor = ColorHex(kColRoad);
    for (const auto& road : roads_) {
        DrawCube(road.center, road.half.x * 2.0f, 0.02f, road.half.z * 2.0f, roadColor);
    }
    const float wallLen = arenaSize_ + kWallThickness * 2.0f;
    const float wallOff = half + kWallThickness * 0.5f;
    const Color wallColor = ColorHex(kColWall);
    DrawCube(Vector3{0.0f, kWallHeight * 0.5f, -wallOff}, wallLen, kWallHeight,
             kWallThickness, wallColor);
    DrawCube(Vector3{0.0f, kWallHeight * 0.5f, wallOff}, wallLen, kWallHeight,
             kWallThickness, wallColor);
    DrawCube(Vector3{-wallOff, kWallHeight * 0.5f, 0.0f}, kWallThickness, kWallHeight,
             wallLen, wallColor);
    DrawCube(Vector3{wallOff, kWallHeight * 0.5f, 0.0f}, kWallThickness, kWallHeight,
             wallLen, wallColor);
}
