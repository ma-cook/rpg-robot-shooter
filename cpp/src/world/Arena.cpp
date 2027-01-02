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
#include <future>
#include <thread>
#include <unordered_map>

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

Arena::Arena(float arenaSize, float northExtension, float southExtension,
             float eastExtension, float westExtension)
    : arenaSize_(std::max(24.0f, arenaSize)),
      northExtension_(std::max(0.0f, northExtension)),
      southExtension_(std::max(0.0f, southExtension)),
      eastExtension_(std::max(0.0f, eastExtension)),
      westExtension_(std::max(0.0f, westExtension)),
      gridCols_(gridDimension(arenaSize_ + eastExtension_ + westExtension_)),
      gridRows_(gridDimension(arenaSize_ + northExtension_ + southExtension_)),
      gridOriginX_(-arenaSize_ * 0.5f - eastExtension_),
      gridOriginZ_(-arenaSize_ * 0.5f - southExtension_),
      grid_(static_cast<size_t>(gridCols_) * static_cast<size_t>(gridRows_)) {
    rayGrid_.resize(static_cast<size_t>(gridCols_) * static_cast<size_t>(gridRows_));
    const float half = arenaSize_ * 0.5f;
    const float xMin = -half - eastExtension_;
    const float xMax = half + westExtension_;
    const float zMin = -half - southExtension_;
    const float zMax = half + northExtension_;

    // --- Boundary walls ------------------------------------------------------
    const float eastWallOff = xMin - kWallThickness * 0.5f;
    const float westWallOff = xMax + kWallThickness * 0.5f;
    const float southWallOff = zMin - kWallThickness * 0.5f;
    const float northWallOff = zMax + kWallThickness * 0.5f;
    obstacles_.push_back(BoundingBox{
        Vector3{eastWallOff - kWallThickness * 0.5f, 0.0f, southWallOff - kWallThickness * 0.5f},
        Vector3{westWallOff + kWallThickness * 0.5f, kWallHeight, southWallOff + kWallThickness * 0.5f}});
    obstacles_.push_back(BoundingBox{
        Vector3{eastWallOff - kWallThickness * 0.5f, 0.0f, northWallOff - kWallThickness * 0.5f},
        Vector3{westWallOff + kWallThickness * 0.5f, kWallHeight, northWallOff + kWallThickness * 0.5f}});
    obstacles_.push_back(BoundingBox{
        Vector3{eastWallOff - kWallThickness * 0.5f, 0.0f, southWallOff - kWallThickness * 0.5f},
        Vector3{eastWallOff + kWallThickness * 0.5f, kWallHeight, northWallOff + kWallThickness * 0.5f}});
    obstacles_.push_back(BoundingBox{
        Vector3{westWallOff - kWallThickness * 0.5f, 0.0f, southWallOff - kWallThickness * 0.5f},
        Vector3{westWallOff + kWallThickness * 0.5f, kWallHeight, northWallOff + kWallThickness * 0.5f}});
}

Arena::~Arena() = default;

void Arena::init(LightingSystem* /*lighting*/) {
    // Fog is handled by the lighting shader
}

void Arena::configureLayout(const CityLayout& layout) {
    roads_.clear();
    grassPatches_.clear();
    buildingPathFootprints_.clear();
    hills_ = layout.hills;
    craters_ = layout.craters;
    rebuildCraterSpatialGrid();
    basement_ = layout.basement;
    basementGateOpenFrac_ = 0.0f;
    basementGateDestroyed_ = false;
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
    buildingPathFootprints_.reserve(layout.buildings.size());
    for (const BuildingSpec& b : layout.buildings) {
        if (b.isLandmark) continue;
        const float sx = b.footprintScaleX > 0.1f ? b.footprintScaleX : 1.0f;
        const float sz = b.footprintScaleZ > 0.1f ? b.footprintScaleZ : 1.0f;
        buildingPathFootprints_.push_back(BuildingPathFootprint{
            b.position, b.yaw, 7.0f * sx, 7.0f * sz,
            static_cast<uint32_t>(b.seed) ^ 0x4B1D9u});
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

bool Arena::inBasementStorageRoom(float x, float z, float margin) const {
    if (!basement_.enabled || !basement_.hasStorageSideRoom) return false;
    return x >= basement_.storageRoomMinX - margin &&
           x <= basement_.storageRoomMaxX + margin &&
           z >= basement_.storageRoomMinZ - margin &&
           z <= basement_.storageRoomMaxZ + margin;
}

bool Arena::inBasementCommandRoom(float x, float z, float margin) const {
    if (!basement_.enabled || !basement_.hasCommandSideRoom) return false;
    return x >= basement_.commandRoomMinX - margin &&
           x <= basement_.commandRoomMaxX + margin &&
           z >= basement_.commandRoomMinZ - margin &&
           z <= basement_.commandRoomMaxZ + margin;
}

bool Arena::inBasementMediumFactoryRoom(float x, float z, float margin) const {
    if (!basement_.enabled || !basement_.hasMediumFactorySideRoom) return false;
    return x >= basement_.mediumRoomMinX - margin &&
           x <= basement_.mediumRoomMaxX + margin &&
           z >= basement_.mediumRoomMinZ - margin &&
           z <= basement_.mediumRoomMaxZ + margin;
}

bool Arena::inBasementHorizontalBounds(float x, float z, float margin) const {
    if (southMilitaryBase_ != nullptr && southMilitaryBase_->hasBasement() &&
        southMilitaryBase_->inBasementHorizontalBounds(x, z, margin)) {
        return true;
    }
    if (!basement_.enabled) return false;
    const float xMin = basement_.center.x - basement_.halfX;
    const float xMax = basement_.center.x + basement_.halfX;
    const float zMin = basement_.center.z - basement_.halfZ;
    const float zMax = basement_.center.z + basement_.halfZ;
    if (x >= xMin - margin && x <= xMax + margin &&
        z >= zMin - margin && z <= zMax + margin) {
        return true;
    }
    return inBasementRampOpening(x, z, margin) ||
           inBasementSideRoom(x, z, margin) ||
           inBasementAllySideRoom(x, z, margin) ||
           inBasementStorageRoom(x, z, margin) ||
           inBasementCommandRoom(x, z, margin) ||
           inBasementMediumFactoryRoom(x, z, margin);
}

void Arena::explodeBasementDoors() {
    if (!basement_.enabled || !basement_.hasGate) return;
    basementGateDestroyed_ = true;
    basementGateOpenFrac_ = 1.0f;
}

void Arena::updateBasement(float dt, const std::vector<Vector3>& robotPositions) {
    if (!basement_.enabled || !basement_.hasGate || dt <= 0.0f) return;
    if (basementGateDestroyed_) {
        basementGateOpenFrac_ = 1.0f;
        return;
    }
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
    if (southMilitaryBase_ != nullptr && southMilitaryBase_->hasBasement() &&
        southMilitaryBase_->inBasementRampOpening(x, z, margin)) {
        return true;
    }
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
    // Check South Military Base basement first (returns underground elevation even when blockedOut == nullptr).
    if (southMilitaryBase_ != nullptr && southMilitaryBase_->enabled() &&
        southMilitaryBase_->hasBasement() &&
        southMilitaryBase_->inBasementHorizontalBounds(pos.x, pos.z, 6.0f)) {
        return southMilitaryBase_->basementGroundHeight(pos, bodyY, stepUp, blockedOut);
    }
    // Surface facility ramp side-wall checks ONLY affect `blockedOut` (return value discarded):
    // skip all 4 facility groundHeight() calls completely when blockedOut == nullptr!
    if (blockedOut != nullptr && bodyY >= -0.45f) {
        if (militaryBase_ != nullptr && militaryBase_->enabled()) {
            bool baseBlocked = false;
            (void)militaryBase_->groundHeight(pos, bodyY, stepUp, &baseBlocked);
            if (baseBlocked) *blockedOut = true;
        }
        if (southMilitaryBase_ != nullptr && southMilitaryBase_->enabled()) {
            bool baseBlocked = false;
            (void)southMilitaryBase_->groundHeight(pos, bodyY, stepUp, &baseBlocked);
            if (baseBlocked) *blockedOut = true;
        }
        if (centralTower_ != nullptr && centralTower_->enabled()) {
            bool towerBlocked = false;
            (void)centralTower_->groundHeight(pos, bodyY, stepUp, &towerBlocked);
            if (towerBlocked) *blockedOut = true;
        }
        if (weaponsFactory_ != nullptr && weaponsFactory_->enabled()) {
            bool factoryBlocked = false;
            (void)weaponsFactory_->groundHeight(pos, bodyY, stepUp, &factoryBlocked);
            if (factoryBlocked) *blockedOut = true;
        }
    }
    if (northFrontier_ != nullptr && northFrontier_->enabled() &&
        pos.z > northFrontier_->spec().southRimZ &&
        pos.z < northFrontier_->spec().northRimZ) {
        return northFrontier_->groundHeight(pos, bodyY, stepUp);
    }
    if (!basement_.enabled) return 0.0f;
    if (!inBasementHorizontalBounds(pos.x, pos.z, 6.0f)) return 0.0f;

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
    if (southMilitaryBase_ != nullptr && southMilitaryBase_->hasBasement() &&
        southMilitaryBase_->inBasementHorizontalBounds(pos.x, pos.z, 2.0f)) {
        return best;
    }
    if (!inBasementHorizontalBounds(pos.x, pos.z, 2.0f)) return best;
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
    // East Wasteland cratered terrain heightfield raycast (laser/rocket/LOS accuracy).
    if (!craters_.empty()) {
        float terrT = bestT;
        Vector3 terrN{0.0f, 1.0f, 0.0f};
        if (rayHitTerrain(ray, bestT, terrT, &terrN) && terrT < bestT) {
            hit = true;
            bestT = terrT;
            bestNormal = terrN;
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

    // Fast compound AABB early-out (includes all excavated side rooms when enabled).
    const float boundMinX =
        basement_.hasStorageSideRoom ? std::min(xMin, basement_.storageRoomMinX) : xMin;
    float boundMaxX = xMax;
    if (basement_.hasAllySideRoom) boundMaxX = std::max(boundMaxX, basement_.allyRoomMaxX);
    if (basement_.hasCommandSideRoom) boundMaxX = std::max(boundMaxX, basement_.commandRoomMaxX);
    if (basement_.hasMediumFactorySideRoom) boundMaxX = std::max(boundMaxX, basement_.mediumRoomMaxX);
    const float boundMinZ = std::min(zMin, rz0);
    const float boundMaxZ =
        basement_.hasSideRoom ? std::max(zMax, basement_.sideRoomMaxZ) : zMax;
    const BoundingBox basementBounds{
        Vector3{boundMinX - 2.0f, fy - 2.0f, boundMinZ - 2.4f},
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

    // 2. Ceiling slab (4 strips around any open ramp cutout overlapping [zMin, zMax]).
    if (zMin < rz1 - 0.1f) {
        testBox(BoundingBox{Vector3{xMin, cy, zMin}, Vector3{rx0, 0.0f, zMax}});
        testBox(BoundingBox{Vector3{rx1, cy, zMin}, Vector3{xMax, 0.0f, zMax}});
        if (zMin < rz0) {
            testBox(BoundingBox{Vector3{rx0, cy, zMin}, Vector3{rx1, 0.0f, rz0}});
        }
        testBox(BoundingBox{Vector3{rx0, cy, rz1}, Vector3{rx1, 0.0f, zMax}});
    } else {
        testBox(BoundingBox{Vector3{xMin, cy, zMin}, Vector3{xMax, 0.0f, zMax}});
    }

    // 3. Four concrete perimeter walls (North wall split around North side-room archway;
    //    +X wall split around Ally side-room archway; -X wall split around West Storage room).
    constexpr float kWallT = 1.5f;
    if (basement_.hasStorageSideRoom) {
        const float sd0 = basement_.storageDoorCenterZ - basement_.storageDoorHalfW;
        const float sd1 = basement_.storageDoorCenterZ + basement_.storageDoorHalfW;
        const float stMinX = basement_.storageRoomMinX;
        const float stMinZ = basement_.storageRoomMinZ;
        const float stMaxZ = basement_.storageRoomMaxZ;
        testBox(BoundingBox{Vector3{xMin - kWallT, fy, zMin}, Vector3{xMin, 0.0f, sd0}});
        testBox(BoundingBox{Vector3{xMin - kWallT, fy, sd1}, Vector3{xMin, 0.0f, zMax}});
        testBox(BoundingBox{Vector3{xMin - kWallT, fy + 16.5f, sd0}, Vector3{xMin, 0.0f, sd1}});
        // Storage room floor, ceiling, outer walls, and both North/South storage racks.
        testBox(BoundingBox{Vector3{stMinX, fy - 1.5f, stMinZ}, Vector3{xMin, fy, stMaxZ}});
        testBox(BoundingBox{Vector3{stMinX, cy, stMinZ}, Vector3{xMin, 0.0f, stMaxZ}});
        testBox(BoundingBox{Vector3{stMinX, fy, stMinZ - kWallT}, Vector3{xMin, 0.0f, stMinZ}});
        testBox(BoundingBox{Vector3{stMinX, fy, stMaxZ}, Vector3{xMin, 0.0f, stMaxZ + kWallT}});
        testBox(BoundingBox{Vector3{stMinX - kWallT, fy, stMinZ}, Vector3{stMinX, 0.0f, stMaxZ}});
        // Industrial steel storage racks lining both South (stMinZ) and North (stMaxZ) walls.
        testBox(BoundingBox{Vector3{stMinX + 6.0f, fy, stMinZ + 0.5f},
                            Vector3{xMin - 6.0f, fy + 14.5f, stMinZ + 9.0f}});
        testBox(BoundingBox{Vector3{stMinX + 6.0f, fy, stMaxZ - 9.0f},
                            Vector3{xMin - 6.0f, fy + 14.5f, stMaxZ - 0.5f}});
    } else {
        testBox(BoundingBox{Vector3{xMin - kWallT, fy, zMin}, Vector3{xMin, 0.0f, zMax}});
    }
    // +X dividing wall split cleanly around all enabled East wing archways
    // (South->North: Medium Factory Room, Command/Journal Room, Ally Small Factory Room).
    struct EastOpening { float z0; float z1; float archH; };
    EastOpening eastDoors[3]{};
    int eastDoorCount = 0;
    if (basement_.hasMediumFactorySideRoom) {
        eastDoors[eastDoorCount++] = {
            basement_.mediumDoorCenterZ - basement_.mediumDoorHalfW,
            basement_.mediumDoorCenterZ + basement_.mediumDoorHalfW,
            18.5f};
    }
    if (basement_.hasCommandSideRoom) {
        eastDoors[eastDoorCount++] = {
            basement_.commandDoorCenterZ - basement_.commandDoorHalfW,
            basement_.commandDoorCenterZ + basement_.commandDoorHalfW,
            16.5f};
    }
    if (basement_.hasAllySideRoom) {
        eastDoors[eastDoorCount++] = {
            basement_.allyDoorCenterZ - basement_.allyDoorHalfW,
            basement_.allyDoorCenterZ + basement_.allyDoorHalfW,
            16.5f};
    }
    {
        float curZ = zMin;
        for (int i = 0; i < eastDoorCount; ++i) {
            if (eastDoors[i].z0 > curZ + 0.1f) {
                testBox(BoundingBox{Vector3{xMax, fy, curZ},
                                    Vector3{xMax + kWallT, 0.0f, eastDoors[i].z0}});
            }
            testBox(BoundingBox{Vector3{xMax, fy + eastDoors[i].archH, eastDoors[i].z0},
                                Vector3{xMax + kWallT, 0.0f, eastDoors[i].z1}});
            curZ = std::max(curZ, eastDoors[i].z1);
        }
        if (zMax > curZ + 0.1f) {
            testBox(BoundingBox{Vector3{xMax, fy, curZ}, Vector3{xMax + kWallT, 0.0f, zMax}});
        }
    }
    if (basement_.hasAllySideRoom) {
        const float arMaxX = basement_.allyRoomMaxX;
        const float arMinZ = basement_.allyRoomMinZ;
        const float arMaxZ = basement_.allyRoomMaxZ;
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
    }
    if (basement_.hasCommandSideRoom) {
        const float crMaxX = basement_.commandRoomMaxX;
        const float crMinZ = basement_.commandRoomMinZ;
        const float crMaxZ = basement_.commandRoomMaxZ;
        // Command & Monitor Room floor, ceiling, outer walls, and sloped console banks.
        testBox(BoundingBox{Vector3{xMax, fy - 1.5f, crMinZ}, Vector3{crMaxX, fy, crMaxZ}});
        testBox(BoundingBox{Vector3{xMax, cy, crMinZ}, Vector3{crMaxX, 0.0f, crMaxZ}});
        testBox(BoundingBox{Vector3{xMax, fy, crMinZ - kWallT}, Vector3{crMaxX, 0.0f, crMinZ}});
        testBox(BoundingBox{Vector3{xMax, fy, crMaxZ}, Vector3{crMaxX, 0.0f, crMaxZ + kWallT}});
        testBox(BoundingBox{Vector3{crMaxX, fy, crMinZ}, Vector3{crMaxX + kWallT, 0.0f, crMaxZ}});
        // East, North, and South operator control panels along the bottom of the walls.
        testBox(BoundingBox{Vector3{crMaxX - 8.5f, fy, crMinZ + 4.0f},
                            Vector3{crMaxX, fy + 4.5f, crMaxZ - 4.0f}});
        testBox(BoundingBox{Vector3{xMax + 6.0f, fy, crMinZ},
                            Vector3{crMaxX - 4.0f, fy + 4.5f, crMinZ + 8.5f}});
        testBox(BoundingBox{Vector3{xMax + 6.0f, fy, crMaxZ - 8.5f},
                            Vector3{crMaxX - 4.0f, fy + 4.5f, crMaxZ}});
    }
    if (basement_.hasMediumFactorySideRoom) {
        const float mrMaxX = basement_.mediumRoomMaxX;
        const float mrMinZ = basement_.mediumRoomMinZ;
        const float mrMaxZ = basement_.mediumRoomMaxZ;
        const float mx = basement_.mediumFactoryPos.x;
        const float mz = basement_.mediumFactoryPos.z;
        // Allied Medium Robot Construction Room floor, ceiling, outer walls, and building hull.
        testBox(BoundingBox{Vector3{xMax, fy - 1.5f, mrMinZ}, Vector3{mrMaxX, fy, mrMaxZ}});
        testBox(BoundingBox{Vector3{xMax, cy, mrMinZ}, Vector3{mrMaxX, 0.0f, mrMaxZ}});
        testBox(BoundingBox{Vector3{xMax, fy, mrMinZ - kWallT}, Vector3{mrMaxX, 0.0f, mrMinZ}});
        testBox(BoundingBox{Vector3{xMax, fy, mrMaxZ}, Vector3{mrMaxX, 0.0f, mrMaxZ + kWallT}});
        testBox(BoundingBox{Vector3{mrMaxX, fy, mrMinZ}, Vector3{mrMaxX + kWallT, 0.0f, mrMaxZ}});
        // Medium Robot Construction Building: rear fabrication core & North/South enclosure walls.
        testBox(BoundingBox{Vector3{mx + 20.0f, fy, mz - 30.0f},
                            Vector3{mx + 30.0f, fy + 19.6f, mz + 30.0f}});
        testBox(BoundingBox{Vector3{mx - 24.0f, fy, mz - 30.0f},
                            Vector3{mx + 28.0f, fy + 19.6f, mz - 24.0f}});
        testBox(BoundingBox{Vector3{mx - 24.0f, fy, mz + 24.0f},
                            Vector3{mx + 28.0f, fy + 19.6f, mz + 30.0f}});
    }
    // South perimeter wall aligned flush with the ramp bottom blast doors (z = zMin = rz1):
    // split cleanly around the ramp doorway [rx0, rx1] so rays pass through open doors!
    constexpr float kSouthWallT = 2.4f;
    if (zMin >= rz1 - 0.5f) {
        testBox(BoundingBox{Vector3{xMin, fy, zMin - kSouthWallT}, Vector3{rx0, 0.0f, zMin}});
        testBox(BoundingBox{Vector3{rx1, fy, zMin - kSouthWallT}, Vector3{xMax, 0.0f, zMin}});
    } else {
        testBox(BoundingBox{Vector3{xMin, fy, zMin - kWallT}, Vector3{xMax, 0.0f, zMin}});
    }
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

    // 4b. Fortified ramp-bottom bulkhead lintel & closed sliding blast gate leaves (flush in South wall).
    if (basement_.hasGate) {
        const float gateTopY = std::min(cy, fy + basement_.gateClearHeight);
        const float gateZ = (zMin >= rz1 - 0.5f) ? (rz1 - 1.2f) : rz1;
        testBox(BoundingBox{Vector3{rx0 - 2.4f, gateTopY, gateZ - 1.6f},
                            Vector3{rx1 + 2.4f, cy, gateZ + 1.6f}});
        if (basementGateOpenFrac_ < 0.92f) {
            const float leafW = basement_.rampHalfWidth;
            const float slide = leafW * basementGateOpenFrac_;
            const float gz0 = gateZ - 0.95f;
            const float gz1 = gateZ + 0.95f;
            testBox(BoundingBox{Vector3{basement_.rampX - slide - leafW, fy, gz0},
                                Vector3{basement_.rampX - slide, gateTopY, gz1}});
            testBox(BoundingBox{Vector3{basement_.rampX + slide, fy, gz0},
                                Vector3{basement_.rampX + slide + leafW, gateTopY, gz1}});
        }
    }

    // 5. Ramp retaining walls (flush with the basement door jambs at x = rx0, rx1),
    //    street parapets, and south closure wall.
    constexpr float kParapetW = 0.8f;
    constexpr float kParapetTop = 1.05f;
    const float rampWallMaxZ = (zMin >= rz1 - 0.5f) ? rz1 : (rz1 + kParapetW);
    testBox(BoundingBox{Vector3{rx0 - kParapetW, fy, rz0 - kParapetW},
                        Vector3{rx0, kParapetTop, rampWallMaxZ}});
    testBox(BoundingBox{Vector3{rx1, fy, rz0 - kParapetW},
                        Vector3{rx1 + kParapetW, kParapetTop, rampWallMaxZ}});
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

void Arena::rebuildCraterSpatialGrid() {
    craterGrid_.clear();
    terrainCellMaxY_.clear();
    craterGridCols_ = 0;
    craterGridRows_ = 0;
    hasCityInteriorCraters_ = false;
    if (craters_.empty() && hills_.empty()) return;

    const float half = arenaSize_ * 0.5f;
    craterOriginX_ = minX() - 64.0f;
    craterOriginZ_ = minZ() - 64.0f;
    const float spanX = (maxX() + 64.0f) - craterOriginX_;
    const float spanZ = (maxZ() + 64.0f) - craterOriginZ_;
    craterGridCols_ = std::max(1, static_cast<int>(std::ceil(spanX / kCraterCellSize)));
    craterGridRows_ = std::max(1, static_cast<int>(std::ceil(spanZ / kCraterCellSize)));
    const size_t totalCells =
        static_cast<size_t>(craterGridCols_) * static_cast<size_t>(craterGridRows_);
    craterGrid_.resize(totalCells);
    terrainCellMaxY_.assign(totalCells, -1.0e30f);

    const float invCell = 1.0f / kCraterCellSize;
    for (size_t i = 0; i < craters_.size() && i < 65535u; ++i) {
        const CraterSpec& c = craters_[i];
        const float rOuter = c.radius * 1.28f;
        const float topY = std::max(0.25f, c.rimHeight + 0.35f);
        if (c.position.x + rOuter > -half && c.position.x - rOuter < half &&
            c.position.z + rOuter > -half && c.position.z - rOuter < half) {
            hasCityInteriorCraters_ = true;
        }
        const int c0 = std::clamp(
            static_cast<int>(std::floor((c.position.x - rOuter - craterOriginX_) * invCell)),
            0, craterGridCols_ - 1);
        const int c1 = std::clamp(
            static_cast<int>(std::floor((c.position.x + rOuter - craterOriginX_) * invCell)),
            0, craterGridCols_ - 1);
        const int r0 = std::clamp(
            static_cast<int>(std::floor((c.position.z - rOuter - craterOriginZ_) * invCell)),
            0, craterGridRows_ - 1);
        const int r1 = std::clamp(
            static_cast<int>(std::floor((c.position.z + rOuter - craterOriginZ_) * invCell)),
            0, craterGridRows_ - 1);
        for (int rz = r0; rz <= r1; ++rz) {
            const size_t rowBase = static_cast<size_t>(rz) * static_cast<size_t>(craterGridCols_);
            for (int cx = c0; cx <= c1; ++cx) {
                const size_t cellIdx = rowBase + static_cast<size_t>(cx);
                craterGrid_[cellIdx].push_back(static_cast<uint16_t>(i));
                terrainCellMaxY_[cellIdx] = std::max(terrainCellMaxY_[cellIdx], topY);
            }
        }
    }
    for (const HillSpec& h : hills_) {
        const float topY = h.height + 0.35f;
        const int c0 = std::clamp(
            static_cast<int>(std::floor((h.position.x - h.radius - craterOriginX_) * invCell)),
            0, craterGridCols_ - 1);
        const int c1 = std::clamp(
            static_cast<int>(std::floor((h.position.x + h.radius - craterOriginX_) * invCell)),
            0, craterGridCols_ - 1);
        const int r0 = std::clamp(
            static_cast<int>(std::floor((h.position.z - h.radius - craterOriginZ_) * invCell)),
            0, craterGridRows_ - 1);
        const int r1 = std::clamp(
            static_cast<int>(std::floor((h.position.z + h.radius - craterOriginZ_) * invCell)),
            0, craterGridRows_ - 1);
        for (int rz = r0; rz <= r1; ++rz) {
            const size_t rowBase = static_cast<size_t>(rz) * static_cast<size_t>(craterGridCols_);
            for (int cx = c0; cx <= c1; ++cx) {
                const size_t cellIdx = rowBase + static_cast<size_t>(cx);
                terrainCellMaxY_[cellIdx] = std::max(terrainCellMaxY_[cellIdx], topY);
            }
        }
    }
}

float Arena::craterGroundDelta(const Vector3& pos) const {
    if (craters_.empty()) return 0.0f;
    // O(1) uniform spatial grid lookup: returns immediately on non-crater cells
    // across the intact city/North Frontier and only inspects the 1-3 local
    // craters inside East, West, and South Wasteland zones.
    if (craterGridCols_ > 0 && craterGridRows_ > 0) {
        const int cx = static_cast<int>(std::floor((pos.x - craterOriginX_) / kCraterCellSize));
        const int cz = static_cast<int>(std::floor((pos.z - craterOriginZ_) / kCraterCellSize));
        if (cx < 0 || cx >= craterGridCols_ || cz < 0 || cz >= craterGridRows_) return 0.0f;
        const auto& cell = craterGrid_[static_cast<size_t>(cz) * static_cast<size_t>(craterGridCols_) +
                                       static_cast<size_t>(cx)];
        if (cell.empty()) return 0.0f;
        float minBowl = 0.0f;
        float maxRim = 0.0f;
        for (uint16_t idx : cell) {
            const CraterSpec& c = craters_[idx];
            const float dx = pos.x - c.position.x;
            const float dz = pos.z - c.position.z;
            const float rOuter = c.radius * 1.28f;
            const float distSq = dx * dx + dz * dz;
            if (distSq >= rOuter * rOuter) continue;
            const float u = std::sqrt(distSq) / std::max(1.0f, c.radius);
            if (u < 1.0f) {
                const float bowl = -c.depth * 0.5f * (1.0f + std::cos(PI * u));
                minBowl = std::min(minBowl, bowl);
            }
            if (u > 0.80f && u < 1.28f && c.rimHeight > 0.0f) {
                const float rt = (u - 0.80f) / 0.48f;
                const float s = std::sin(PI * rt);
                maxRim = std::max(maxRim, c.rimHeight * s * s);
            }
        }
        return minBowl + maxRim;
    }
    return 0.0f;
}

float Arena::terrainGroundHeight(const Vector3& pos) const {
    return hillGroundHeight(pos) + craterGroundDelta(pos);
}

bool Arena::rayHitTerrain(const Ray& ray, float maxDistance, float& hitDistOut,
                          Vector3* normalOut) const {
    if (craters_.empty() || maxDistance <= 0.0f || craterGridCols_ <= 0 || craterGridRows_ <= 0) {
        return false;
    }

    // 2D DDA over the 64u crater/hill spatial grid:
    //  - Flat empty cells (90%+ of city streets) skip in 2 floats when y > 0!
    //  - Relief cells skip immediately when min(y0, y1) > cellMaxY!
    //  - Only cells actually intersected below cellMaxY march [cellT0, cellT1].
    const float gridMaxX = craterOriginX_ + static_cast<float>(craterGridCols_) * kCraterCellSize;
    const float gridMaxZ = craterOriginZ_ + static_cast<float>(craterGridRows_) * kCraterCellSize;
    float t0 = 0.0f;
    float t1 = maxDistance;
    auto clipAxis = [&](float o, float d, float bMin, float bMax) {
        if (std::fabs(d) < 1e-7f) return o >= bMin && o <= bMax;
        const float invD = 1.0f / d;
        float a = (bMin - o) * invD;
        float b = (bMax - o) * invD;
        if (a > b) std::swap(a, b);
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
        return t0 <= t1;
    };
    if (!clipAxis(ray.position.x, ray.direction.x, craterOriginX_, gridMaxX) ||
        !clipAxis(ray.position.y, ray.direction.y, -28.0f, 18.0f) ||
        !clipAxis(ray.position.z, ray.direction.z, craterOriginZ_, gridMaxZ)) {
        return false;
    }

    const float invCell = 1.0f / kCraterCellSize;
    const Vector3 startP = Vector3Add(ray.position, Vector3Scale(ray.direction, t0));
    int cx = std::clamp(static_cast<int>(std::floor((startP.x - craterOriginX_) * invCell)),
                        0, craterGridCols_ - 1);
    int cz = std::clamp(static_cast<int>(std::floor((startP.z - craterOriginZ_) * invCell)),
                        0, craterGridRows_ - 1);

    const int stepX = (ray.direction.x > 1e-7f) ? 1 : (ray.direction.x < -1e-7f ? -1 : 0);
    const int stepZ = (ray.direction.z > 1e-7f) ? 1 : (ray.direction.z < -1e-7f ? -1 : 0);
    const float tDeltaX = (stepX != 0) ? (kCraterCellSize / std::fabs(ray.direction.x)) : 1e30f;
    const float tDeltaZ = (stepZ != 0) ? (kCraterCellSize / std::fabs(ray.direction.z)) : 1e30f;
    float tMaxX = 1e30f;
    if (stepX > 0) {
        tMaxX = t0 + ((craterOriginX_ + static_cast<float>(cx + 1) * kCraterCellSize) - startP.x) / ray.direction.x;
    } else if (stepX < 0) {
        tMaxX = t0 + ((craterOriginX_ + static_cast<float>(cx) * kCraterCellSize) - startP.x) / ray.direction.x;
    }
    float tMaxZ = 1e30f;
    if (stepZ > 0) {
        tMaxZ = t0 + ((craterOriginZ_ + static_cast<float>(cz + 1) * kCraterCellSize) - startP.z) / ray.direction.z;
    } else if (stepZ < 0) {
        tMaxZ = t0 + ((craterOriginZ_ + static_cast<float>(cz) * kCraterCellSize) - startP.z) / ray.direction.z;
    }

    float curT = t0;
    const int maxCells = craterGridCols_ + craterGridRows_ + 4;
    for (int iter = 0; iter < maxCells && curT <= t1; ++iter) {
        const float nextT = std::min(t1, std::min(tMaxX, tMaxZ));
        const size_t cellIdx =
            static_cast<size_t>(cz) * static_cast<size_t>(craterGridCols_) + static_cast<size_t>(cx);
        const float cellMaxY = terrainCellMaxY_[cellIdx];
        const float yA = ray.position.y + ray.direction.y * curT;
        const float yB = ray.position.y + ray.direction.y * nextT;

        if (cellMaxY < -1.0e20f) {
            // Completely flat y = 0 cell (no craters, no hills): O(1) exact check!
            if (yA > 0.0f && yB <= 0.0f && ray.direction.y < -1e-7f) {
                const float flatT = -ray.position.y / ray.direction.y;
                if (flatT >= curT && flatT <= nextT && flatT <= maxDistance) {
                    const Vector3 fp = Vector3Add(ray.position, Vector3Scale(ray.direction, flatT));
                    if (!inBasementRampOpening(fp.x, fp.z, 0.5f)) {
                        hitDistOut = flatT;
                        if (normalOut != nullptr) *normalOut = Vector3{0.0f, 1.0f, 0.0f};
                        return true;
                    }
                }
            }
        } else if (std::min(yA, yB) <= cellMaxY) {
            // Cell has craters/hills and the ray passes below its max relief height:
            // march ONLY this single 64u cell segment [curT, nextT]!
            constexpr float kStep = 3.0f;
            float prevT = curT;
            Vector3 prevP = Vector3Add(ray.position, Vector3Scale(ray.direction, prevT));
            float prevDiff = prevP.y - terrainGroundHeight(prevP);
            if (prevDiff <= 0.0f && prevT > 0.0f) {
                hitDistOut = prevT;
                if (normalOut != nullptr) *normalOut = Vector3{0.0f, 1.0f, 0.0f};
                return true;
            }
            for (float t = curT + kStep; t <= nextT + kStep; t += kStep) {
                const float ct = std::min(t, nextT);
                const Vector3 p = Vector3Add(ray.position, Vector3Scale(ray.direction, ct));
                const float diff = p.y - terrainGroundHeight(p);
                if (diff <= 0.0f && prevDiff > 0.0f) {
                    float lo = prevT;
                    float hi = ct;
                    for (int bi = 0; bi < 6; ++bi) {
                        const float mid = 0.5f * (lo + hi);
                        const Vector3 mp = Vector3Add(ray.position, Vector3Scale(ray.direction, mid));
                        if (mp.y - terrainGroundHeight(mp) > 0.0f) lo = mid;
                        else hi = mid;
                    }
                    const float hitT = 0.5f * (lo + hi);
                    hitDistOut = hitT;
                    if (normalOut != nullptr) {
                        const Vector3 hp = Vector3Add(ray.position, Vector3Scale(ray.direction, hitT));
                        const float hx = terrainGroundHeight(Vector3{hp.x + 0.5f, 0.0f, hp.z}) -
                                         terrainGroundHeight(Vector3{hp.x - 0.5f, 0.0f, hp.z});
                        const float hz = terrainGroundHeight(Vector3{hp.x, 0.0f, hp.z + 0.5f}) -
                                         terrainGroundHeight(Vector3{hp.x, 0.0f, hp.z - 0.5f});
                        *normalOut = Vector3Normalize(Vector3{-hx, 1.0f, -hz});
                    }
                    return true;
                }
                prevT = ct;
                prevDiff = diff;
                if (ct >= nextT) break;
            }
        }

        curT = nextT;
        if (curT >= t1) break;
        if (tMaxX < tMaxZ) {
            tMaxX += tDeltaX;
            cx += stepX;
            if (cx < 0 || cx >= craterGridCols_) break;
        } else {
            tMaxZ += tDeltaZ;
            cz += stepZ;
            if (cz < 0 || cz >= craterGridRows_) break;
        }
    }
    return false;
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
    const float ex = std::fabs(box.cosYaw) * box.half.x + std::fabs(box.sinYaw) * box.half.z;
    const float ez = std::fabs(box.sinYaw) * box.half.x + std::fabs(box.cosYaw) * box.half.z;
    const auto cellX = [&](float v) {
        return std::clamp(static_cast<int>(std::floor((v - gridOriginX_) / kGridCellSize)), 0,
                          gridCols_ - 1);
    };
    const auto cellZ = [&](float v) {
        return std::clamp(static_cast<int>(std::floor((v - gridOriginZ_) / kGridCellSize)), 0,
                          gridRows_ - 1);
    };
    const int x0 = cellX(box.center.x - ex);
    const int x1 = cellX(box.center.x + ex);
    const int z0 = cellZ(box.center.z - ez);
    const int z1 = cellZ(box.center.z + ez);
    for (int z = z0; z <= z1; ++z) {
        for (int x = x0; x <= x1; ++x) {
            grid_[static_cast<size_t>(z * gridCols_ + x)].push_back(index);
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

    const auto cellX = [&](float v) {
        return static_cast<int>(std::floor((v - gridOriginX_) / kGridCellSize));
    };
    const auto cellZ = [&](float v) {
        return static_cast<int>(std::floor((v - gridOriginZ_) / kGridCellSize));
    };
    const int x0 = std::max(cellX(pos.x - radius), 0);
    const int x1 = std::min(cellX(pos.x + radius), gridCols_ - 1);
    const int z0 = std::max(cellZ(pos.z - radius), 0);
    const int z1 = std::min(cellZ(pos.z + radius), gridRows_ - 1);
    if (x0 > x1 || z0 > z1) return queryScratch_;

    for (int z = z0; z <= z1; ++z) {
        for (int x = x0; x <= x1; ++x) {
            for (size_t index : grid_[static_cast<size_t>(z * gridCols_ + x)]) {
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

namespace {
inline void computePieceRayAabb(const BuildingPiece& piece,
                                float& minX, float& maxX,
                                float& minY, float& maxY,
                                float& minZ, float& maxZ) {
    if (piece.health <= 0.0f) {
        minX = 1.0e30f;
        maxX = -1.0e30f;
        minY = 1.0e30f;
        maxY = -1.0e30f;
        minZ = 1.0e30f;
        maxZ = -1.0e30f;
        return;
    }
    if (piece.state == PieceState::Standing) {
        const float c = std::fabs(std::cos(piece.yaw));
        const float s = std::fabs(std::sin(piece.yaw));
        const float ex = c * piece.half.x + s * piece.half.z + 0.06f;
        const float ez = s * piece.half.x + c * piece.half.z + 0.06f;
        const float ey = piece.half.y + 0.06f;
        minX = piece.center.x - ex;
        maxX = piece.center.x + ex;
        minY = piece.center.y - ey;
        maxY = piece.center.y + ey;
        minZ = piece.center.z - ez;
        maxZ = piece.center.z + ez;
    } else {
        const float r = Vector3Length(piece.half) + 0.12f;
        minX = piece.center.x - r;
        maxX = piece.center.x + r;
        minY = piece.center.y - r;
        maxY = piece.center.y + r;
        minZ = piece.center.z - r;
        maxZ = piece.center.z + r;
    }
}
}  // namespace

void Arena::syncRayPieceBounds(const BuildingPiece& piece) {
    if (piece.rayGridIndex < 0) return;
    const size_t idx = static_cast<size_t>(piece.rayGridIndex);
    if (idx >= rayBounds_.size()) return;
    RayPieceBounds& b = rayBounds_[idx];
    computePieceRayAabb(piece, b.minX, b.maxX, b.minY, b.maxY, b.minZ, b.maxZ);
}

void Arena::markRayPieceDead(const BuildingPiece& piece) {
    if (piece.rayGridIndex < 0) return;
    const size_t idx = static_cast<size_t>(piece.rayGridIndex);
    if (idx >= rayBounds_.size()) return;
    RayPieceBounds& b = rayBounds_[idx];
    b.minX = 1.0e30f;
    b.maxX = -1.0e30f;
}

void Arena::addRayOnlyPieces(
    const std::vector<std::unique_ptr<BuildingPiece>>& pieces,
    DamageSystem& damageSystem) {
    const auto rayCellX = [&](float value) {
        return std::clamp(static_cast<int>(std::floor((value - gridOriginX_) / kGridCellSize)),
                          0, gridCols_ - 1);
    };
    const auto rayCellZ = [&](float value) {
        return std::clamp(static_cast<int>(std::floor((value - gridOriginZ_) / kGridCellSize)),
                          0, gridRows_ - 1);
    };
    for (const auto& piece : pieces) {
        if (!piece) continue;
        if (!piece->raySpatiallyIndexed) {
            piece->raySpatiallyIndexed = true;
            const size_t rayIndex = rayPieces_.size();
            piece->rayGridIndex = static_cast<int32_t>(rayIndex);
            rayPieces_.push_back(piece.get());
            RayPieceBounds bounds{};
            computePieceRayAabb(*piece, bounds.minX, bounds.maxX,
                                bounds.minY, bounds.maxY, bounds.minZ, bounds.maxZ);
            rayBounds_.push_back(bounds);
            rayVisitStamp_.push_back(0);
            const float rayMargin = 3.5f;
            const float rayEx = std::fabs(std::cos(piece->yaw)) * piece->half.x +
                                std::fabs(std::sin(piece->yaw)) * piece->half.z + rayMargin;
            const float rayEz = std::fabs(std::sin(piece->yaw)) * piece->half.x +
                                std::fabs(std::cos(piece->yaw)) * piece->half.z + rayMargin;
            const int x0 = rayCellX(piece->center.x - rayEx);
            const int x1 = rayCellX(piece->center.x + rayEx);
            const int z0 = rayCellZ(piece->center.z - rayEz);
            const int z1 = rayCellZ(piece->center.z + rayEz);
            for (int z = z0; z <= z1; ++z) {
                for (int x = x0; x <= x1; ++x) {
                    rayGrid_[static_cast<size_t>(z * gridCols_ + x)].push_back(rayIndex);
                }
            }
        }
        damageSystem.markRaySpatiallyIndexed(*piece);
    }
}

void Arena::addBuildingPieces(const std::vector<std::unique_ptr<BuildingPiece>>& pieces) {
    for (const auto& piece : pieces) {
        if (!piece) continue;
        if (piece->fragileWalkThrough) {
            fragilePieces_.push_back(piece.get());
            fragileMinY_ = std::min(fragileMinY_, piece->center.y - piece->half.y);
        }
        if (!piece->raySpatiallyIndexed) {
            piece->raySpatiallyIndexed = true;
            const size_t rayIndex = rayPieces_.size();
            piece->rayGridIndex = static_cast<int32_t>(rayIndex);
            rayPieces_.push_back(piece.get());
            RayPieceBounds bounds{};
            computePieceRayAabb(*piece, bounds.minX, bounds.maxX,
                                bounds.minY, bounds.maxY, bounds.minZ, bounds.maxZ);
            rayBounds_.push_back(bounds);
            rayVisitStamp_.push_back(0);
            const float rayMargin = 3.5f;  // tight cell indexing (~3x fewer ray candidates)
            const float rayEx = std::fabs(std::cos(piece->yaw)) * piece->half.x +
                                std::fabs(std::sin(piece->yaw)) * piece->half.z + rayMargin;
            const float rayEz = std::fabs(std::sin(piece->yaw)) * piece->half.x +
                                std::fabs(std::cos(piece->yaw)) * piece->half.z + rayMargin;
            const auto rayCellX = [&](float value) {
                return std::clamp(static_cast<int>(std::floor((value - gridOriginX_) /
                                                               kGridCellSize)),
                                  0, gridCols_ - 1);
            };
            const auto rayCellZ = [&](float value) {
                return std::clamp(static_cast<int>(std::floor((value - gridOriginZ_) /
                                                               kGridCellSize)),
                                  0, gridRows_ - 1);
            };
            const int x0 = rayCellX(piece->center.x - rayEx);
            const int x1 = rayCellX(piece->center.x + rayEx);
            const int z0 = rayCellZ(piece->center.z - rayEz);
            const int z1 = rayCellZ(piece->center.z + rayEz);
            for (int z = z0; z <= z1; ++z) {
                for (int x = x0; x <= x1; ++x) {
                    rayGrid_[static_cast<size_t>(z * gridCols_ + x)].push_back(rayIndex);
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
        const bool lowPillar =
            piece->type == PieceType::Pillar &&
            (piece->center.y - piece->half.y) < kRobotTopHeight - 0.05f;
        const bool standsOnGround = piece->type == PieceType::Foundation ||
                                    piece->type == PieceType::FoundationStep ||
                                    lowPillar ||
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
        const float cp = std::fabs(std::cos(piece->fallPitch));
        const float sp = std::fabs(std::sin(piece->fallPitch));
        const float cr = std::fabs(std::cos(piece->fallRoll));
        const float sr = std::fabs(std::sin(piece->fallRoll));
        const float rotHalfY = sr * piece->half.x + cr * (cp * piece->half.y + sp * piece->half.z);
        box.top = piece->center.y + rotHalfY;
        box.bottom = piece->center.y - rotHalfY;
        box.navOnly = isRamp;
        box.floorSlab = isFloorSlab;
        box.walkableTop = isFloorSlab ||
                          piece->type == PieceType::Foundation ||
                          piece->type == PieceType::FoundationStep;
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
    // Remove every newly indexed piece from DamageSystem's O(1) dynamic ray lists.
    for (const auto& piece : pieces) {
        if (piece) damageSystem.markRaySpatiallyIndexed(*piece);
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

    // 2D Amanatides-Woo DDA grid traversal along the ray's XZ projection,
    // paired with a contiguous 3D slab test against `rayBounds_` so dead pieces
    // and out-of-elevation / off-ray pieces are rejected without chasing
    // scattered `BuildingPiece*` pointers on the heap.
    const float invDirX =
        (std::fabs(direction.x) > 1e-8f) ? (1.0f / direction.x) : 1.0e20f;
    const float invDirY =
        (std::fabs(direction.y) > 1e-8f) ? (1.0f / direction.y) : 1.0e20f;
    const float invDirZ =
        (std::fabs(direction.z) > 1e-8f) ? (1.0f / direction.z) : 1.0e20f;
    const RayPieceBounds* boundsData = rayBounds_.data();
    const BuildingPiece* const* piecesData = rayPieces_.data();
    size_t* stampData = rayVisitStamp_.data();
    const size_t stampCount = rayVisitStamp_.size();
    const uint32_t stamp = rayQueryStamp_;

    const float invCell = 1.0f / kGridCellSize;
    const auto emitCell = [&](int gx, int gz) {
        if (gx < 0 || gx >= gridCols_ || gz < 0 || gz >= gridRows_) return;
        for (size_t index : rayGrid_[static_cast<size_t>(gz * gridCols_ + gx)]) {
            if (index >= stampCount || stampData[index] == stamp) continue;
            stampData[index] = stamp;
            const RayPieceBounds& b = boundsData[index];
            if (b.minX > b.maxX) continue;
            float t1 = (b.minX - origin.x) * invDirX;
            float t2 = (b.maxX - origin.x) * invDirX;
            float tmin = std::min(t1, t2);
            float tmax = std::max(t1, t2);

            t1 = (b.minY - origin.y) * invDirY;
            t2 = (b.maxY - origin.y) * invDirY;
            tmin = std::max(tmin, std::min(t1, t2));
            tmax = std::min(tmax, std::max(t1, t2));

            t1 = (b.minZ - origin.z) * invDirZ;
            t2 = (b.maxZ - origin.z) * invDirZ;
            tmin = std::max(tmin, std::min(t1, t2));
            tmax = std::min(tmax, std::max(t1, t2));

            if (tmax < 0.0f || tmin > tmax || tmin > maxDistance) continue;
            rayScratch_.push_back(const_cast<BuildingPiece*>(piecesData[index]));
        }
    };

    const float startX = origin.x - gridOriginX_;
    const float startZ = origin.z - gridOriginZ_;
    const float endX = origin.x + direction.x * maxDistance - gridOriginX_;
    const float endZ = origin.z + direction.z * maxDistance - gridOriginZ_;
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
    const int maxSteps = (gridCols_ + gridRows_) * 2 + 4;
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

    const auto cellX = [&](float v) {
        return static_cast<int>(std::floor((v - gridOriginX_) / kGridCellSize));
    };
    const auto cellZ = [&](float v) {
        return static_cast<int>(std::floor((v - gridOriginZ_) / kGridCellSize));
    };
    const int x0 = std::max(cellX(center.x - radius), 0);
    const int x1 = std::min(cellX(center.x + radius), gridCols_ - 1);
    const int z0 = std::max(cellZ(center.z - radius), 0);
    const int z1 = std::min(cellZ(center.z + radius), gridRows_ - 1);
    const float radiusSq = radius * radius;
    const RayPieceBounds* boundsData = rayBounds_.data();
    const size_t stampCount = rayVisitStamp_.size();
    for (int gz = z0; gz <= z1; ++gz) {
        for (int gx = x0; gx <= x1; ++gx) {
            for (size_t index : rayGrid_[static_cast<size_t>(gz * gridCols_ + gx)]) {
                if (index >= stampCount ||
                    rayVisitStamp_[index] == rayQueryStamp_) continue;
                rayVisitStamp_[index] = rayQueryStamp_;
                const RayPieceBounds& b = boundsData[index];
                if (b.minX > b.maxX) continue;
                // piecesInRadius is an XZ-cylinder query (callers such as
                // Large/Titan crush & fragile overhead sign break pass feet
                // position.y and check vertical span themselves).
                const float cx = std::clamp(center.x, b.minX, b.maxX) - center.x;
                const float cz = std::clamp(center.z, b.minZ, b.maxZ) - center.z;
                if (cx * cx + cz * cz > radiusSq) continue;
                rayScratch_.push_back(rayPieces_[index]);
            }
        }
    }
    return rayScratch_;
}

BuildingPiece* Arena::collide(Vector3& position, float radius, float bodyTop) const {
    const float half = arenaSize_ * 0.5f;

    // 1. Boundary walls: clamp inside the inner faces (supporting east, west, north & south extensions).
    const float limitEast = half + eastExtension_ - kWallThickness * 0.5f - radius;
    const float limitWest = half + westExtension_ - kWallThickness * 0.5f - radius;
    const float limitSouth = half + southExtension_ - kWallThickness * 0.5f - radius;
    const float limitNorth = half + northExtension_ - kWallThickness * 0.5f - radius;
    position.x = std::max(-limitEast, std::min(limitWest, position.x));
    position.z = std::max(-limitSouth, std::min(limitNorth, position.z));

    // 2-4. Single cache-friendly scan over cell candidates: reject out-of-Y-span
    //      and non-overlapping OBBs using only contiguous `PieceBox` data
    //      (cached cosYaw/sinYaw, zero trig, zero BuildingPiece* dereference),
    //      then preserve exact push-out priority:
    //        (2) solid ground pieces -> (3) elevated FloorPanels -> (4) facades.
    BuildingPiece* contacted = nullptr;
    const std::vector<size_t>& candidates = queryCandidates(position, radius);
    const PieceBox* boxes = buildingBoxes_.data();
    constexpr int kMaxDeferred = 32;
    size_t slabHits[kMaxDeferred];
    size_t facadeHits[kMaxDeferred];
    int slabCount = 0;
    int facadeCount = 0;
    const float footMinY = position.y + 0.1f;
    const float headMaxY = position.y + bodyTop - 0.05f;
    const float slabMinY = position.y + 0.05f;
    const float slabMaxY = position.y + bodyTop - 0.05f;
    const float deferredMargin = radius + 0.85f;

    for (size_t index : candidates) {
        const PieceBox& entry = boxes[index];
        if (entry.navOnly) continue;
        if (entry.floorSlab) {
            if (entry.top <= slabMinY || entry.bottom >= slabMaxY) continue;
            if (!circleTouchesObb(position, deferredMargin, entry)) continue;
            if (slabCount < kMaxDeferred) slabHits[slabCount++] = index;
            continue;
        }
        if (entry.top <= footMinY || entry.bottom >= headMaxY) continue;
        if (entry.sideSolid) {
            if (!circleTouchesObb(position, deferredMargin, entry)) continue;
            if (facadeCount < kMaxDeferred) facadeHits[facadeCount++] = index;
            continue;
        }
        if (!circleTouchesObb(position, radius, entry)) continue;
        if (entry.piece->health <= 0.0f) continue;
        if (geom::pushOutCircleObbXz(position, radius, entry.center,
                                     Vector3{entry.half.x, 0.0f, entry.half.z}, entry.yaw)) {
            contacted = entry.piece;
        }
    }

    // 3. Elevated FloorPanel slabs: side contact only.
    for (int i = 0; i < slabCount; ++i) {
        const PieceBox& entry = boxes[slabHits[i]];
        if (!circleTouchesObb(position, radius, entry)) continue;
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

    // 4. Upright facade pieces (walls, glass, frames, doors): side contact.
    for (int i = 0; i < facadeCount; ++i) {
        const PieceBox& entry = boxes[facadeHits[i]];
        if (!circleTouchesObb(position, radius, entry)) continue;
        BuildingPiece& piece = *entry.piece;
        if (piece.health <= 0.0f || piece.state != PieceState::Standing) continue;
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

        const bool inSouthBaseBasement =
            southMilitaryBase_ != nullptr && southMilitaryBase_->hasBasement() &&
            southMilitaryBase_->inBasementHorizontalBounds(position.x, position.z, 10.0f);
        if (!inSouthBaseBasement &&
            position.y < basement_.ceilingY + 0.35f &&
            inBasementHorizontalBounds(position.x, position.z, 10.0f)) {
            // Underground: stay inside the main basement hall, the South ramp corridor,
            // OR any excavated side room.
            const bool southWallFlushWithDoors = (zMin >= rz1 - 0.5f);
            if (southWallFlushWithDoors && position.z < zMin &&
                std::fabs(position.x - rx) <= rhw + 2.0f) {
                // Inside the South ramp trench heading between street mouth (rz0) and blast doors (rz1).
                position.x = std::clamp(position.x, rx - rhw + radius, rx + rhw - radius);
                position.z = std::clamp(position.z, rz0 - 2.0f, zMin + 1.0f);
            } else if (basement_.hasSideRoom && position.z > zMax) {
                position.x = std::clamp(position.x, basement_.sideRoomMinX + radius,
                                        basement_.sideRoomMaxX - radius);
                position.z = std::clamp(position.z, zMax, basement_.sideRoomMaxZ - radius);
            } else if (position.x > xMax &&
                       (basement_.hasAllySideRoom || basement_.hasCommandSideRoom ||
                        basement_.hasMediumFactorySideRoom)) {
                if (basement_.hasAllySideRoom && position.z >= basement_.allyRoomMinZ - 4.0f) {
                    position.x = std::clamp(position.x, xMax, basement_.allyRoomMaxX - radius);
                    position.z = std::clamp(position.z, basement_.allyRoomMinZ + radius,
                                            basement_.allyRoomMaxZ - radius);
                } else if (basement_.hasCommandSideRoom &&
                           position.z >= basement_.commandRoomMinZ - 4.0f &&
                           position.z <= basement_.commandRoomMaxZ + 4.0f) {
                    position.x = std::clamp(position.x, xMax, basement_.commandRoomMaxX - radius);
                    position.z = std::clamp(position.z, basement_.commandRoomMinZ + radius,
                                            basement_.commandRoomMaxZ - radius);
                } else if (basement_.hasMediumFactorySideRoom &&
                           position.z <= basement_.mediumRoomMaxZ + 4.0f) {
                    position.x = std::clamp(position.x, xMax, basement_.mediumRoomMaxX - radius);
                    position.z = std::clamp(position.z, basement_.mediumRoomMinZ + radius,
                                            basement_.mediumRoomMaxZ - radius);
                } else {
                    position.x = xMax - radius;
                }
            } else if (basement_.hasStorageSideRoom && position.x < xMin) {
                position.x = std::clamp(position.x, basement_.storageRoomMinX + radius, xMin);
                position.z = std::clamp(position.z, basement_.storageRoomMinZ + radius,
                                        basement_.storageRoomMaxZ - radius);
            } else {
                const float westClamp =
                    (basement_.hasStorageSideRoom &&
                     std::fabs(position.z - basement_.storageDoorCenterZ) <=
                         basement_.storageDoorHalfW)
                        ? (basement_.storageRoomMinX + radius)
                        : (xMin + radius);
                float eastClamp = xMax - radius;
                if (basement_.hasAllySideRoom &&
                    std::fabs(position.z - basement_.allyDoorCenterZ) <= basement_.allyDoorHalfW) {
                    eastClamp = basement_.allyRoomMaxX - radius;
                } else if (basement_.hasCommandSideRoom &&
                           std::fabs(position.z - basement_.commandDoorCenterZ) <=
                               basement_.commandDoorHalfW) {
                    eastClamp = basement_.commandRoomMaxX - radius;
                } else if (basement_.hasMediumFactorySideRoom &&
                           std::fabs(position.z - basement_.mediumDoorCenterZ) <=
                               basement_.mediumDoorHalfW) {
                    eastClamp = basement_.mediumRoomMaxX - radius;
                }
                position.x = std::clamp(position.x, westClamp, eastClamp);
                const float northClamp =
                    (basement_.hasSideRoom &&
                     std::fabs(position.x) <= basement_.sideDoorHalfW)
                        ? (basement_.sideRoomMaxZ - radius)
                        : (zMax - radius);
                const float southClamp =
                    (southWallFlushWithDoors &&
                     std::fabs(position.x - rx) <= rhw)
                        ? (rz0 - 2.0f)
                        : (zMin + radius);
                position.z = std::clamp(position.z, southClamp, northClamp);
            }

            // South bunker perimeter wall segments flanking the ramp blast doorway (flush at z = zMin = rz1).
            if (southWallFlushWithDoors) {
                const float westLen = (rx - rhw) - xMin;
                const float eastLen = xMax - (rx + rhw);
                if (westLen > 0.5f) {
                    geom::pushOutCircleObbXz(
                        position, radius,
                        Vector3{xMin + westLen * 0.5f, 0.0f, zMin - 1.2f},
                        Vector3{westLen * 0.5f, 0.0f, 1.2f}, 0.0f);
                }
                if (eastLen > 0.5f) {
                    geom::pushOutCircleObbXz(
                        position, radius,
                        Vector3{(rx + rhw) + eastLen * 0.5f, 0.0f, zMin - 1.2f},
                        Vector3{eastLen * 0.5f, 0.0f, 1.2f}, 0.0f);
                }
            }

            // -X dividing wall segments flanking the 24u West Storage room archway + side-wall racks.
            if (basement_.hasStorageSideRoom) {
                const float sd0 = basement_.storageDoorCenterZ - basement_.storageDoorHalfW;
                const float sd1 = basement_.storageDoorCenterZ + basement_.storageDoorHalfW;
                const float southLen = sd0 - zMin;
                const float northLen = zMax - sd1;
                if (southLen > 0.5f) {
                    geom::pushOutCircleObbXz(
                        position, radius,
                        Vector3{xMin - 0.6f, 0.0f, zMin + southLen * 0.5f},
                        Vector3{0.6f, 0.0f, southLen * 0.5f}, 0.0f);
                }
                if (northLen > 0.5f) {
                    geom::pushOutCircleObbXz(
                        position, radius,
                        Vector3{xMin - 0.6f, 0.0f, sd1 + northLen * 0.5f},
                        Vector3{0.6f, 0.0f, northLen * 0.5f}, 0.0f);
                }
                // Heavy steel storage racks lining both South and North walls of the Storage Room.
                const float rackMidX =
                    (basement_.storageRoomMinX + 6.0f + xMin - 6.0f) * 0.5f;
                const float rackHalfX =
                    ((xMin - 6.0f) - (basement_.storageRoomMinX + 6.0f)) * 0.5f;
                geom::pushOutCircleObbXz(
                    position, radius,
                    Vector3{rackMidX, 0.0f, basement_.storageRoomMinZ + 4.75f},
                    Vector3{rackHalfX, 0.0f, 4.25f}, 0.0f);
                geom::pushOutCircleObbXz(
                    position, radius,
                    Vector3{rackMidX, 0.0f, basement_.storageRoomMaxZ - 4.75f},
                    Vector3{rackHalfX, 0.0f, 4.25f}, 0.0f);
            }

            // +X dividing wall segments flanking all enabled East wing archways.
            {
                struct EastDoorSpan { float z0; float z1; };
                EastDoorSpan doors[3]{};
                int dCount = 0;
                if (basement_.hasMediumFactorySideRoom) {
                    doors[dCount++] = {basement_.mediumDoorCenterZ - basement_.mediumDoorHalfW,
                                       basement_.mediumDoorCenterZ + basement_.mediumDoorHalfW};
                }
                if (basement_.hasCommandSideRoom) {
                    doors[dCount++] = {basement_.commandDoorCenterZ - basement_.commandDoorHalfW,
                                       basement_.commandDoorCenterZ + basement_.commandDoorHalfW};
                }
                if (basement_.hasAllySideRoom) {
                    doors[dCount++] = {basement_.allyDoorCenterZ - basement_.allyDoorHalfW,
                                       basement_.allyDoorCenterZ + basement_.allyDoorHalfW};
                }
                if (dCount > 0) {
                    float curZ = zMin;
                    for (int i = 0; i < dCount; ++i) {
                        const float segLen = doors[i].z0 - curZ;
                        if (segLen > 0.5f) {
                            geom::pushOutCircleObbXz(
                                position, radius,
                                Vector3{xMax + 0.6f, 0.0f, curZ + segLen * 0.5f},
                                Vector3{0.6f, 0.0f, segLen * 0.5f}, 0.0f);
                        }
                        curZ = std::max(curZ, doors[i].z1);
                    }
                    const float tailLen = zMax - curZ;
                    if (tailLen > 0.5f) {
                        geom::pushOutCircleObbXz(
                            position, radius,
                            Vector3{xMax + 0.6f, 0.0f, curZ + tailLen * 0.5f},
                            Vector3{0.6f, 0.0f, tailLen * 0.5f}, 0.0f);
                    }
                }
            }

            // Ally side-room pillars & second Small Robot Factory bay collision.
            if (basement_.hasAllySideRoom) {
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

            // Command & Monitor Room bottom console banks along East, North, and South walls.
            if (basement_.hasCommandSideRoom) {
                const float crMaxX = basement_.commandRoomMaxX;
                const float crMinZ = basement_.commandRoomMinZ;
                const float crMaxZ = basement_.commandRoomMaxZ;
                const float crMidZ = (crMinZ + crMaxZ) * 0.5f;
                const float crHalfZ = (crMaxZ - crMinZ) * 0.5f - 4.0f;
                geom::pushOutCircleObbXz(position, radius,
                                         Vector3{crMaxX - 4.25f, 0.0f, crMidZ},
                                         Vector3{4.25f, 0.0f, crHalfZ}, 0.0f);
                const float sideMidX = (xMax + 6.0f + crMaxX - 4.0f) * 0.5f;
                const float sideHalfX = ((crMaxX - 4.0f) - (xMax + 6.0f)) * 0.5f;
                geom::pushOutCircleObbXz(position, radius,
                                         Vector3{sideMidX, 0.0f, crMinZ + 4.25f},
                                         Vector3{sideHalfX, 0.0f, 4.25f}, 0.0f);
                geom::pushOutCircleObbXz(position, radius,
                                         Vector3{sideMidX, 0.0f, crMaxZ - 4.25f},
                                         Vector3{sideHalfX, 0.0f, 4.25f}, 0.0f);
            }

            // Allied Medium Robot Construction Room: exterior enclosure walls of the
            // empty construction building (leaving its 28u-wide center bay wide open!).
            if (basement_.hasMediumFactorySideRoom) {
                const float mx = basement_.mediumFactoryPos.x;
                const float mz = basement_.mediumFactoryPos.z;
                geom::pushOutCircleObbXz(position, radius, Vector3{mx + 25.0f, 0.0f, mz},
                                         Vector3{5.0f, 0.0f, 30.0f}, 0.0f);
                geom::pushOutCircleObbXz(position, radius, Vector3{mx + 2.0f, 0.0f, mz - 27.0f},
                                         Vector3{26.0f, 0.0f, 3.0f}, 0.0f);
                geom::pushOutCircleObbXz(position, radius, Vector3{mx + 2.0f, 0.0f, mz + 27.0f},
                                         Vector3{26.0f, 0.0f, 3.0f}, 0.0f);
                geom::pushOutCircleObbXz(position, radius, Vector3{mx - 22.5f, 0.0f, mz - 21.0f},
                                         Vector3{1.8f, 0.0f, 7.0f}, 0.0f);
                geom::pushOutCircleObbXz(position, radius, Vector3{mx - 22.5f, 0.0f, mz + 21.0f},
                                         Vector3{1.8f, 0.0f, 7.0f}, 0.0f);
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

            // Closed fortified blast gate leaves recessed cleanly inside South bunker wall.
            if (basement_.hasGate && basementGateOpenFrac_ < 0.92f &&
                position.y < basement_.floorY + basement_.gateClearHeight) {
                const float gateZ = southWallFlushWithDoors ? (rz1 - 1.2f) : rz1;
                const float leafW = rhw;
                const float slide = rhw * basementGateOpenFrac_;
                const Vector3 gateHalf{leafW * 0.5f, 0.0f, 0.95f};
                geom::pushOutCircleObbXz(
                    position, radius,
                    Vector3{rx - slide - leafW * 0.5f, 0.0f, gateZ}, gateHalf, 0.0f);
                geom::pushOutCircleObbXz(
                    position, radius,
                    Vector3{rx + slide + leafW * 0.5f, 0.0f, gateZ}, gateHalf, 0.0f);
            }

            // Ramp east & west retaining walls aligned flush with the basement door jambs at x = rx +/- rhw.
            const float wallMinZ = rz0 - 0.8f;
            const float wallMaxZ = southWallFlushWithDoors ? rz1 : (rz1 + 0.8f);
            const float wallLen = wallMaxZ - wallMinZ;
            const float wallMidZ = (wallMinZ + wallMaxZ) * 0.5f;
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
        if (BuildingPiece* mbHit = militaryBase_->collide(position, radius, bodyTop)) {
            contacted = mbHit;
        }
    }
    if (southMilitaryBase_ != nullptr && southMilitaryBase_->enabled()) {
        if (BuildingPiece* smbHit = southMilitaryBase_->collide(position, radius, bodyTop)) {
            contacted = smbHit;
        }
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
    // 99.9% early-out: only ~30 elevated highway sign pieces are fragileWalkThrough!
    if (fragilePieces_.empty() || position.y + bodyTop + 0.12f <= fragileMinY_) {
        return;
    }
    const float reach = radius + 4.5f;
    const float reachSq = reach * reach;
    for (BuildingPiece* piece : fragilePieces_) {
        if (piece == nullptr || piece->health <= 0.0f || piece->state != PieceState::Standing) {
            continue;
        }
        const float pBot = piece->center.y - piece->half.y;
        const float pTop = piece->center.y + piece->half.y;
        if (pTop <= position.y + 0.05f || pBot >= position.y + bodyTop + 0.12f) {
            continue;
        }
        const float dx = position.x - piece->center.x;
        const float dz = position.z - piece->center.z;
        if (dx * dx + dz * dz > reachSq) continue;
        if (geom::pointNearObbXz(position, radius + 0.35f, piece->center, piece->half,
                                 piece->yaw)) {
            damageSystem.applyDamage(*piece, 1.0e6f, position);
        }
    }
}

float Arena::roadSidewalkHeight(const Vector3& pos) const {
    if (roads_.empty() && !circularRoad_.enabled) return 0.0f;
    if (inBasementRampOpening(pos.x, pos.z, 0.35f)) return 0.0f;
    // Hills and blasted craters follow their own sloped terrain surface.
    if (std::fabs(terrainGroundHeight(pos)) > 0.10f) return 0.0f;

    constexpr float kSidewalkW = 2.6f;
    constexpr float kSidewalkTop = 0.166f;  // matches kSidewalkH * 1.04f curb top
    constexpr float kRoadTop = 0.038f;      // matches asphalt + road striping top
    constexpr float kRingTop = 0.044f;      // matches circular roundabout asphalt + stripes
    const float half = arenaSize_ * 0.5f;

    bool onRoad = false;
    bool onSidewalk = false;

    for (const RoadSegment& r : roads_) {
        const bool alongX = r.half.x >= r.half.z;
        const float dx = std::fabs(pos.x - r.center.x);
        const float dz = std::fabs(pos.z - r.center.z);
        if (dx <= r.half.x + 0.05f && dz <= r.half.z + 0.05f) {
            onRoad = true;
            continue;
        }
        // Destroyed East Wasteland & South Base flank roads have no raised concrete sidewalks.
        if (r.center.x + r.half.x < -half + 4.0f) continue;
        if (r.center.z + r.half.z < -half + 4.0f && std::fabs(r.center.x) > 182.0f) continue;
        if (alongX) {
            if (dx <= r.half.x && dz > r.half.z && dz <= r.half.z + kSidewalkW) {
                onSidewalk = true;
            }
        } else {
            if (dz <= r.half.z && dx > r.half.x && dx <= r.half.x + kSidewalkW) {
                onSidewalk = true;
            }
        }
    }

    if (circularRoad_.enabled && circularRoad_.radius > 8.0f) {
        const float rIn = circularRoad_.radius - circularRoad_.halfWidth;
        const float rOut = circularRoad_.radius + circularRoad_.halfWidth;
        const float dx = pos.x - circularRoad_.center.x;
        const float dz = pos.z - circularRoad_.center.z;
        const float rad = std::sqrt(dx * dx + dz * dz);
        if (rad >= rIn - 0.05f && rad <= rOut + 0.05f) {
            onRoad = true;
        } else if ((rad >= rIn - kSidewalkW * 0.9f && rad < rIn) ||
                   (rad > rOut && rad <= rOut + kSidewalkW * 0.9f)) {
            onSidewalk = true;
        }
    }

    // Crossing roads cut straight through sidewalks, matching rendered geometry.
    if (onRoad) return circularRoad_.enabled ? kRingTop : kRoadTop;
    if (onSidewalk) return kSidewalkTop;
    return 0.0f;
}

float Arena::floorGroundHeight(const Vector3& pos, float bodyY, float stepUp) const {
    const float reach = bodyY + stepUp;
    float ground = 0.0f;
    const float surfY = roadSidewalkHeight(pos);
    if (surfY > 0.0f && surfY <= reach + 1.0e-4f) {
        ground = surfY;
    }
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
    const std::vector<size_t>& candidates = queryCandidates(pos, kFloorSurfaceMargin);
    for (size_t index : candidates) {
        const PieceBox& entry = buildingBoxes_[index];
        if (!entry.walkableTop) continue;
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
    const float limitEast = half + eastExtension_ - kWallThickness * 0.5f - radius;
    const float limitWest = half + westExtension_ - kWallThickness * 0.5f - radius;
    const float limitSouth = half + southExtension_ - kWallThickness * 0.5f - radius;
    const float limitNorth = half + northExtension_ - kWallThickness * 0.5f - radius;
    if (position.x < -limitEast || position.x > limitWest || position.z < -limitSouth ||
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
    const float limitEast = half + eastExtension_ - kWallThickness * 0.5f - radius;
    const float limitWest = half + westExtension_ - kWallThickness * 0.5f - radius;
    const float limitSouth = half + southExtension_ - kWallThickness * 0.5f - radius;
    const float limitNorth = half + northExtension_ - kWallThickness * 0.5f - radius;
    if (position.x < -limitEast || position.x > limitWest || position.z < -limitSouth ||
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

void Arena::fillGroundWalkableGrid(std::vector<uint8_t>& walkable,
                                   int cellsX, int cellsZ,
                                   float navMinX, float navMinZ, float cellSize,
                                   float radius, float bodyTop) const {
    const size_t total = static_cast<size_t>(cellsX) * static_cast<size_t>(cellsZ);
    walkable.assign(total, 0);
    if (cellsX <= 0 || cellsZ <= 0 || cellSize <= 1e-4f) return;

    const float half = arenaSize_ * 0.5f;
    const float limitEast = half + eastExtension_ - kWallThickness * 0.5f - radius;
    const float limitWest = half + westExtension_ - kWallThickness * 0.5f - radius;
    const float limitSouth = half + southExtension_ - kWallThickness * 0.5f - radius;
    const float limitNorth = half + northExtension_ - kWallThickness * 0.5f - radius;

    const float invCell = 1.0f / cellSize;
    const int minCx = std::clamp(
        static_cast<int>(std::ceil((-limitEast - navMinX) * invCell - 0.5f)), 0, cellsX);
    const int maxCx = std::clamp(
        static_cast<int>(std::floor((limitWest - navMinX) * invCell - 0.5f)), -1, cellsX - 1);
    const int minCz = std::clamp(
        static_cast<int>(std::ceil((-limitSouth - navMinZ) * invCell - 0.5f)), 0, cellsZ);
    const int maxCz = std::clamp(
        static_cast<int>(std::floor((limitNorth - navMinZ) * invCell - 0.5f)), -1, cellsZ - 1);

    // 1. Mark all interior cells walkable initially (boundary walls stay 0).
    for (int cz = minCz; cz <= maxCz; ++cz) {
        const float z = navMinZ + (static_cast<float>(cz) + 0.5f) * cellSize;
        if (z < -limitSouth || z > limitNorth) continue;
        uint8_t* row = walkable.data() + static_cast<size_t>(cz) * static_cast<size_t>(cellsX);
        for (int cx = minCx; cx <= maxCx; ++cx) {
            const float x = navMinX + (static_cast<float>(cx) + 0.5f) * cellSize;
            if (x >= -limitEast && x <= limitWest) row[cx] = 1;
        }
    }

    // 2. Directly rasterize standing ground-blocking building pieces onto ONLY
    //    the tiny cell rects their rotated footprints overlap.
    for (const PieceBox& entry : buildingBoxes_) {
        if (entry.piece->health <= 0.0f) continue;
        if (entry.floorSlab) continue;
        if (entry.sideSolid) {
            if (entry.piece->state != PieceState::Standing) continue;
            if (entry.top <= 0.1f || entry.bottom >= bodyTop - 0.05f) continue;
        }
        const float ex = std::fabs(entry.cosYaw) * entry.half.x +
                         std::fabs(entry.sinYaw) * entry.half.z + radius;
        const float ez = std::fabs(entry.sinYaw) * entry.half.x +
                         std::fabs(entry.cosYaw) * entry.half.z + radius;
        const int x0 = std::max(minCx, static_cast<int>(std::floor((entry.center.x - ex - navMinX) * invCell)));
        const int x1 = std::min(maxCx, static_cast<int>(std::floor((entry.center.x + ex - navMinX) * invCell)));
        const int z0 = std::max(minCz, static_cast<int>(std::floor((entry.center.z - ez - navMinZ) * invCell)));
        const int z1 = std::min(maxCz, static_cast<int>(std::floor((entry.center.z + ez - navMinZ) * invCell)));
        for (int cz = z0; cz <= z1; ++cz) {
            const float z = navMinZ + (static_cast<float>(cz) + 0.5f) * cellSize;
            uint8_t* row = walkable.data() + static_cast<size_t>(cz) * static_cast<size_t>(cellsX);
            for (int cx = x0; cx <= x1; ++cx) {
                if (row[cx] == 0) continue;
                const Vector3 pt{navMinX + (static_cast<float>(cx) + 0.5f) * cellSize, 0.0f, z};
                if (circleTouchesObb(pt, radius, entry)) row[cx] = 0;
            }
        }
    }

    // 3. Directly rasterize shipping containers onto their local cell rects
    //    (eliminating ~45x per-cell scans across 220k cells).
    if (shippingContainers_ != nullptr) {
        const float pad = ShippingContainerSystem::kHalfLength +
                          ShippingContainerSystem::kHalfWidth + radius + 1.5f;
        for (const auto& c : shippingContainers_->containers()) {
            if (0.0f >= c.position.y + ShippingContainerSystem::kHeight - 0.1f) continue;
            if (bodyTop <= c.position.y + 0.1f) continue;
            const int x0 = std::max(minCx, static_cast<int>(std::floor((c.position.x - pad - navMinX) * invCell)));
            const int x1 = std::min(maxCx, static_cast<int>(std::floor((c.position.x + pad - navMinX) * invCell)));
            const int z0 = std::max(minCz, static_cast<int>(std::floor((c.position.z - pad - navMinZ) * invCell)));
            const int z1 = std::min(maxCz, static_cast<int>(std::floor((c.position.z + pad - navMinZ) * invCell)));
            for (int cz = z0; cz <= z1; ++cz) {
                const float z = navMinZ + (static_cast<float>(cz) + 0.5f) * cellSize;
                uint8_t* row = walkable.data() + static_cast<size_t>(cz) * static_cast<size_t>(cellsX);
                for (int cx = x0; cx <= x1; ++cx) {
                    if (row[cx] == 0) continue;
                    const Vector3 pt{navMinX + (static_cast<float>(cx) + 0.5f) * cellSize, 0.0f, z};
                    if (geom::pointNearObbXz(pt, radius, c.position,
                                             Vector3{ShippingContainerSystem::kHalfWidth, 0.0f,
                                                     ShippingContainerSystem::kHalfLength},
                                             c.yaw)) {
                        row[cx] = 0;
                    }
                }
            }
        }
    }

    // 4. Evaluate the AABB-guarded major facilities across remaining walkable
    //    cells in parallel row bands (all facility isBlockedXZ methods are const).
    const bool anyFacility =
        (militaryBase_ != nullptr && militaryBase_->enabled()) ||
        (southMilitaryBase_ != nullptr && southMilitaryBase_->enabled()) ||
        (centralTower_ != nullptr && centralTower_->enabled()) ||
        (weaponsFactory_ != nullptr && weaponsFactory_->enabled()) ||
        (raisedRailway_ != nullptr && raisedRailway_->enabled()) ||
        (northFrontier_ != nullptr && northFrontier_->enabled());
    if (!anyFacility || minCz > maxCz || minCx > maxCx) return;

    auto scanRows = [&](int rz0, int rz1) {
        for (int cz = rz0; cz < rz1; ++cz) {
            const float z = navMinZ + (static_cast<float>(cz) + 0.5f) * cellSize;
            uint8_t* row = walkable.data() + static_cast<size_t>(cz) * static_cast<size_t>(cellsX);
            for (int cx = minCx; cx <= maxCx; ++cx) {
                if (row[cx] == 0) continue;
                const Vector3 pt{navMinX + (static_cast<float>(cx) + 0.5f) * cellSize, 0.0f, z};
                if ((militaryBase_ != nullptr && militaryBase_->enabled() &&
                     militaryBase_->isBlockedXZ(pt, radius, 0.0f, bodyTop)) ||
                    (southMilitaryBase_ != nullptr && southMilitaryBase_->enabled() &&
                     southMilitaryBase_->isBlockedXZ(pt, radius, 0.0f, bodyTop)) ||
                    (centralTower_ != nullptr && centralTower_->enabled() &&
                     centralTower_->isBlockedXZ(pt, radius, 0.0f, bodyTop)) ||
                    (weaponsFactory_ != nullptr && weaponsFactory_->enabled() &&
                     weaponsFactory_->isBlockedXZ(pt, radius, 0.0f, bodyTop)) ||
                    (raisedRailway_ != nullptr && raisedRailway_->enabled() &&
                     raisedRailway_->isBlockedXZ(pt, radius, 0.0f, bodyTop)) ||
                    (northFrontier_ != nullptr && northFrontier_->enabled() &&
                     northFrontier_->isBlockedXZ(pt, radius, 0.0f, bodyTop))) {
                    row[cx] = 0;
                }
            }
        }
    };

    const int rowCount = maxCz - minCz + 1;
    const int threads = (rowCount >= 64)
        ? static_cast<int>(std::max<size_t>(2, std::min<size_t>(4, std::thread::hardware_concurrency())))
        : 1;
    if (threads <= 1) {
        scanRows(minCz, maxCz + 1);
    } else {
        std::vector<std::future<void>> futs;
        futs.reserve(static_cast<size_t>(threads - 1));
        const int slice = (rowCount + threads - 1) / threads;
        for (int t = 1; t < threads; ++t) {
            const int r0 = minCz + t * slice;
            const int r1 = std::min(maxCz + 1, r0 + slice);
            if (r0 < r1) {
                futs.push_back(std::async(std::launch::async, scanRows, r0, r1));
            }
        }
        scanRows(minCz, std::min(maxCz + 1, minCz + slice));
        for (auto& f : futs) f.get();
    }
}

void Arena::prewarmDrawCaches(const LightingSystem* lighting) const {
    ensureDrawCaches(lighting);
}

void Arena::ensureDrawCaches(const LightingSystem* lighting) const {
    if (drawCachesBuilt_ || lighting == nullptr || !lighting->isReady()) return;
    const float half = arenaSize_ * 0.5f;
    {
        {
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
            const float xEastMin = -half - eastExtension_;
            const float xWestMax = half + westExtension_;
            const float zSouthMin = -half - southExtension_;
            const float zNorthMax = half + northExtension_;
            const int tileCols = std::max(1, static_cast<int>(std::ceil((xWestMax - xEastMin) / kGroundTileSize)));
            const int tileRows = std::max(1, static_cast<int>(std::ceil((zNorthMax - zSouthMin) / kGroundTileSize)));
            std::vector<BucketAccum> tileBuckets(static_cast<size_t>(tileCols * tileRows));
            BucketAccum basementBucket;

            const auto tileBucketFor = [&](float x, float z) -> BucketAccum& {
                const int tx = std::clamp(
                    static_cast<int>(std::floor((x - xEastMin) / kGroundTileSize)),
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
                                         Color color, float yaw = 0.0f, float taper = 1.0f,
                                         float pitch = 0.0f, float roll = 0.0f) {
                MeshAccum& a = b.acc[static_cast<int>(sk)];
                if (a.pos.size() / 3 + LightingSystem::kCubeVertexCount >= 65500) return;
                const float tile = LightingSystem::tileSizeFor(sk);
                const float bottomY = center.y - size.y * 0.5f;
                const uint8_t mask = (bottomY <= 0.08f && bottomY >= -0.25f &&
                                      pitch == 0.0f && roll == 0.0f)
                                         ? LightingSystem::kFaceNoBottom
                                         : LightingSystem::kFaceAll;
                Vector3 p[LightingSystem::kCubeVertexCount];
                Vector3 n[LightingSystem::kCubeVertexCount];
                Vector2 t[LightingSystem::kCubeVertexCount];
                const int vCount = LightingSystem::writeCubeVerticesMasked(
                    center, size, yaw, pitch, roll, tile, taper, mask, p, n, t);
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
                // Continuous heightfield ground mesh helper for cratered regions
                // (baked cleanly into 300u spatial tiles with smooth analytical normals
                // and depth-darkened blast crater shading — zero flat y=0 lid!).
                const auto emitHeightfieldRegion = [&](float rx0, float rx1, float rz0, float rz1,
                                                       float cellStep = 10.0f) {
                    if (rx1 - rx0 <= 0.5f || rz1 - rz0 <= 0.5f) return;
                    const float tile = LightingSystem::tileSizeFor(SurfaceKind::Sand);
                    const float kCell = std::max(2.0f, cellStep);
                    const int rCols = std::max(1, static_cast<int>(std::ceil((rx1 - rx0) / kGroundTileSize)));
                    const int rRows = std::max(1, static_cast<int>(std::ceil((rz1 - rz0) / kGroundTileSize)));
                    for (int tr = 0; tr < rRows; ++tr) {
                        const float tz0 = rz0 + static_cast<float>(tr) * kGroundTileSize;
                        const float tz1 = std::min(rz1, tz0 + kGroundTileSize);
                        if (tz1 - tz0 <= 0.5f) continue;
                        for (int tc = 0; tc < rCols; ++tc) {
                            const float tx0 = rx0 + static_cast<float>(tc) * kGroundTileSize;
                            const float tx1 = std::min(rx1, tx0 + kGroundTileSize);
                            if (tx1 - tx0 <= 0.5f) continue;
                            const int nx = std::max(1, static_cast<int>(std::round((tx1 - tx0) / kCell)));
                            const int nz = std::max(1, static_cast<int>(std::round((tz1 - tz0) / kCell)));
                            const float dx = (tx1 - tx0) / static_cast<float>(nx);
                            const float dz = (tz1 - tz0) / static_cast<float>(nz);
                            BucketAccum& wb = tileBucketFor((tx0 + tx1) * 0.5f, (tz0 + tz1) * 0.5f);
                            auto& sandAcc = wb.acc[static_cast<int>(SurfaceKind::Sand)];
                            const int vertNeed = (nx + 1) * (nz + 1);
                            if (sandAcc.pos.size() / 3 + static_cast<size_t>(vertNeed) >= 65500u) continue;
                            const unsigned short baseV =
                                static_cast<unsigned short>(sandAcc.pos.size() / 3);
                            for (int iz = 0; iz <= nz; ++iz) {
                                const float z = (iz == nz) ? tz1 : (tz0 + static_cast<float>(iz) * dz);
                                for (int ix = 0; ix <= nx; ++ix) {
                                    const float x = (ix == nx) ? tx1 : (tx0 + static_cast<float>(ix) * dx);
                                    const float h = terrainGroundHeight(Vector3{x, 0.0f, z});
                                    const float hx = terrainGroundHeight(Vector3{x + 1.0f, 0.0f, z}) -
                                                     terrainGroundHeight(Vector3{x - 1.0f, 0.0f, z});
                                    const float hz = terrainGroundHeight(Vector3{x, 0.0f, z + 1.0f}) -
                                                     terrainGroundHeight(Vector3{x, 0.0f, z - 1.0f});
                                    const Vector3 n = Vector3Normalize(Vector3{-hx * 0.5f, 1.0f, -hz * 0.5f});
                                    // Scorched darker ash/basalt tint inside deep blast craters,
                                    // dusty weathered earth on rims and flat wasteland.
                                    Color baseC = sandColorAt(x, z);
                                    float shade = 0.86f;
                                    if (h < -0.25f) {
                                        const float depthFrac = std::clamp(-h / 22.2f, 0.0f, 1.0f);
                                        shade = 0.86f - 0.44f * depthFrac;
                                        baseC.r = static_cast<unsigned char>(baseC.r * (1.0f - 0.16f * depthFrac));
                                        baseC.g = static_cast<unsigned char>(baseC.g * (1.0f - 0.12f * depthFrac));
                                        baseC.b = static_cast<unsigned char>(baseC.b * (1.0f - 0.06f * depthFrac));
                                    } else if (h > 0.25f) {
                                        shade = 0.88f + 0.14f * std::clamp(h / 2.5f, 0.0f, 1.0f);
                                    }
                                    const Color c{
                                        static_cast<unsigned char>(std::clamp(baseC.r * shade, 0.0f, 255.0f)),
                                        static_cast<unsigned char>(std::clamp(baseC.g * shade, 0.0f, 255.0f)),
                                        static_cast<unsigned char>(std::clamp(baseC.b * shade, 0.0f, 255.0f)),
                                        255};
                                    pushVertTo(wb, SurfaceKind::Sand, {x, h, z}, n,
                                               x / tile, z / tile, c);
                                }
                            }
                            const int stride = nx + 1;
                            for (int iz = 0; iz < nz; ++iz) {
                                const float czMid = tz0 + (static_cast<float>(iz) + 0.5f) * dz;
                                for (int ix = 0; ix < nx; ++ix) {
                                    const float cxMid = tx0 + (static_cast<float>(ix) + 0.5f) * dx;
                                    if (southMilitaryBase_ != nullptr &&
                                        southMilitaryBase_->hasBasement() &&
                                        southMilitaryBase_->inBasementRampOpening(cxMid, czMid, -0.25f)) {
                                        continue;
                                    }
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
                };

                const auto cellOverlapsAnyCrater = [&](float rx0, float rx1, float rz0, float rz1) {
                    if (!hasCityInteriorCraters_) return false;
                    for (const CraterSpec& c : craters_) {
                        const float rOuter = c.radius * 1.28f + 1.0f;
                        if (rx1 >= c.position.x - rOuter && rx0 <= c.position.x + rOuter &&
                            rz1 >= c.position.z - rOuter && rz0 <= c.position.z + rOuter) {
                            return true;
                        }
                    }
                    return false;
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
                        if (cellOverlapsAnyCrater(cx0, cx1, cz0, cz1)) {
                            // 3.75u subdivided heightfield (8x8 per 30u cell) inside only the
                            // cells touching main-city craters (watertight y=0 seam along edges).
                            emitHeightfieldRegion(cx0, cx1, cz0, cz1, 3.75f);
                            continue;
                        }
                        const float mx = (cx0 + cx1) * 0.5f;
                        const float mz = (cz0 + cz1) * 0.5f;
                        appendTopQuadTo(tileBucketFor(mx, mz), SurfaceKind::Sand,
                                        cx0, cx1, cz0, cz1, 0.0f, sandColorAt(mx, mz));
                    }
                }

                // East Cratered Wasteland continuous heightfield ground mesh (x in [xEastMin, -half],
                // z in [-half, +half]).
                if (eastExtension_ > 1.0f) {
                    emitHeightfieldRegion(xEastMin, -half, -half, half);
                }

                // West Cratered Wasteland continuous heightfield ground mesh (x in [+half, xWestMax],
                // z in [-half, +half]), partitioned into the same 300u frustum-culled ground tiles.
                if (westExtension_ > 1.0f) {
                    emitHeightfieldRegion(half, xWestMax, -half, half);
                }

                // Northern & Southern frontier sand plateaus (spanning full [xEastMin, xWestMax]).
                // The South extension uses the continuous heightfield mesh so craters flanking the
                // East and West sides of the South Robot Base carve cleanly below y = 0 with rims,
                // while the South Robot Base footprint itself stays completely flat at y = 0.
                if (northExtension_ > 1.0f || southExtension_ > 1.0f) {
                    const auto emitSandBand = [&](float bz0, float bz1) {
                        if (bz1 - bz0 <= 0.5f) return;
                        const float spanX = xWestMax - xEastMin;
                        const int bandX = std::max(24, static_cast<int>(std::ceil(spanX / 50.0f)));
                        const float dx = spanX / static_cast<float>(bandX);
                        for (int ix = 0; ix < bandX; ++ix) {
                            const float bx0 = xEastMin + static_cast<float>(ix) * dx;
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
                        emitHeightfieldRegion(xEastMin, xWestMax, zSouthMin, -half);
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

                // Flush lane markings (4-lane highway: double yellow median + dual
                // dashed white lane dividers + outer shoulder edge lines; 2-lane road:
                // classic dashed yellow centerline), cleanly skipped at intersections.
                if (length >= 24.0f) {
                    const float markY = roadY + 0.008f;
                    const Color whiteLane = ColorHex(0xd4dae2);
                    const bool isFourLane = halfW >= 10.5f;
                    const auto emitStripe = [&](float mx, float mz, float lenAlong,
                                                float halfThick, Color col) {
                        if (alongX) {
                            appendTopQuad(SurfaceKind::Default, mx - lenAlong * 0.5f,
                                          mx + lenAlong * 0.5f, mz - halfThick,
                                          mz + halfThick, markY, col);
                        } else {
                            appendTopQuad(SurfaceKind::Default, mx - halfThick,
                                          mx + halfThick, mz - lenAlong * 0.5f,
                                          mz + lenAlong * 0.5f, markY, col);
                        }
                    };
                    for (float a = -length * 0.5f + 4.5f; a < length * 0.5f - 4.5f;
                         a += 7.0f) {
                        const float mx = alongX ? road.center.x + a : road.center.x;
                        const float mz = alongX ? road.center.z : road.center.z + a;
                        if (inOtherRoad(mx, mz, 2.2f, &road)) continue;
                        if (inBasementRampOpening(mx, mz, 2.0f)) continue;
                        if (isFourLane) {
                            // Double solid yellow center median lines
                            for (const float cOff : {-0.34f, 0.34f}) {
                                const float lx = alongX ? mx : mx + cOff;
                                const float lz = alongX ? mz + cOff : mz;
                                emitStripe(lx, lz, 7.05f, 0.12f, markColor);
                            }
                            // Dual dashed white lane separators (2 lanes each direction)
                            const float laneOff = halfW * 0.5f;
                            for (const float sgn : {-1.0f, 1.0f}) {
                                const float lx = alongX ? mx : mx + sgn * laneOff;
                                const float lz = alongX ? mz + sgn * laneOff : mz;
                                emitStripe(lx, lz, 3.2f, 0.11f, whiteLane);
                            }
                            // Crisp outer shoulder edge lines
                            const float edgeOff = halfW - 0.55f;
                            for (const float sgn : {-1.0f, 1.0f}) {
                                const float lx = alongX ? mx : mx + sgn * edgeOff;
                                const float lz = alongX ? mz + sgn * edgeOff : mz;
                                emitStripe(lx, lz, 7.05f, 0.10f, whiteLane);
                            }
                        } else {
                            emitStripe(mx, mz, 3.0f, 0.14f, markColor);
                        }
                    }
                }

                // Skip intact concrete sidewalks on destroyed East Wasteland & South Base flank roads
                // so shattered asphalt blends organically into the scorched rubble.
                if (road.center.x + road.half.x < -half + 4.0f) continue;
                if (road.center.z + road.half.z < -half + 4.0f && std::fabs(road.center.x) > 182.0f) continue;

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
                    // 4-lane roundabout concentric lane dividers + inner/outer shoulder lines.
                    const float chordLen = 2.0f * PI * rMid / static_cast<float>(kRingSegs);
                    const float segYaw = std::atan2(c1 - c0, s1 - s0);
                    const Color whiteLane = ColorHex(0xd4dae2);
                    if (circularRoad_.halfWidth >= 9.0f) {
                        const float laneR[3] = {
                            rIn + circularRoad_.halfWidth * 0.5f,
                            rMid,
                            rOut - circularRoad_.halfWidth * 0.5f};
                        for (int li = 0; li < 3; ++li) {
                            if ((s & 1) == 0) {
                                const float lChord = 2.0f * PI * laneR[li] / static_cast<float>(kRingSegs);
                                appendBox(SurfaceKind::Default,
                                          Vector3{cx + std::cos(am) * laneR[li], ringY + 0.012f,
                                                  cz + std::sin(am) * laneR[li]},
                                          Vector3{li == 1 ? 0.24f : 0.20f, 0.02f, lChord * 0.58f},
                                          li == 1 ? markColor : whiteLane, segYaw);
                            }
                        }
                        // Solid inner & outer roundabout edge stripes (outer broken at road mouths)
                        const float inEdgeR = rIn + 0.55f;
                        const float inEdgeChord = 2.0f * PI * inEdgeR / static_cast<float>(kRingSegs);
                        appendBox(SurfaceKind::Default,
                                  Vector3{cx + std::cos(am) * inEdgeR, ringY + 0.012f,
                                          cz + std::sin(am) * inEdgeR},
                                  Vector3{0.18f, 0.02f, inEdgeChord + 0.12f}, whiteLane, segYaw);
                        const float outEdgeR = rOut - 0.55f;
                        const float oex = cx + std::cos(am) * outEdgeR;
                        const float oez = cz + std::sin(am) * outEdgeR;
                        if (!inOtherRoad(oex, oez, 1.4f, nullptr)) {
                            const float outEdgeChord = 2.0f * PI * outEdgeR / static_cast<float>(kRingSegs);
                            appendBox(SurfaceKind::Default,
                                      Vector3{oex, ringY + 0.012f, oez},
                                      Vector3{0.18f, 0.02f, outEdgeChord + 0.12f}, whiteLane, segYaw);
                        }
                    } else if ((s & 1) == 0) {
                        appendBox(SurfaceKind::Default,
                                  Vector3{cx + std::cos(am) * rMid, ringY + 0.01f,
                                          cz + std::sin(am) * rMid},
                                  Vector3{0.26f, 0.02f, chordLen * 0.56f}, markColor, segYaw);
                    }
                    // Inner concrete curb ring (continuous around the central plaza island).
                    const float inCurbW = circularRoad_.halfWidth >= 9.0f ? 1.35f : (kSidewalkW * 0.9f);
                    const float inCurbR = rIn - inCurbW * 0.5f;
                    const float inChord = 2.0f * PI * inCurbR / static_cast<float>(kRingSegs);
                    appendBox(SurfaceKind::Sidewalk,
                              Vector3{cx + std::cos(am) * inCurbR, kSidewalkH * 0.5f,
                                      cz + std::sin(am) * inCurbR},
                              Vector3{inCurbW, kSidewalkH, inChord + 0.35f},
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

            // 3c. Broken cracked concrete pathways wrapping around general buildings
            //     and linking neighboring buildings where there are no roads!
            //     Baked directly into the spatial ground tiles (0 extra draw calls).
            if (!buildingPathFootprints_.empty()) {
                const auto pathHash = [](uint32_t x) -> uint32_t {
                    x ^= x >> 16;
                    x *= 0x7feb352du;
                    x ^= x >> 15;
                    x *= 0x846ca68bu;
                    x ^= x >> 16;
                    return x;
                };
                const auto pathRand = [&](uint32_t s, float lo, float hi) -> float {
                    return lo + (static_cast<float>(pathHash(s) & 0xFFFFu) / 65535.0f) * (hi - lo);
                };
                const auto blockedForPath = [&](float px, float pz, float pad) -> bool {
                    if (inOtherRoad(px, pz, pad, nullptr)) return true;
                    if (inBasementRampOpening(px, pz, pad + 1.5f)) return true;
                    if (circularRoad_.enabled && circularRoad_.radius > 8.0f) {
                        const float r = std::hypot(px - circularRoad_.center.x,
                                                   pz - circularRoad_.center.z);
                        if (r >= circularRoad_.radius - circularRoad_.halfWidth - 2.8f - pad &&
                            r <= circularRoad_.radius + circularRoad_.halfWidth + 2.8f + pad) {
                            return true;
                        }
                    }
                    if (std::fabs(terrainGroundHeight(Vector3{px, 0.0f, pz})) > 0.14f) return true;
                    return false;
                };

                const Color pathBaseA = ColorHex(0x9a968e);  // weathered cracked concrete
                const Color pathBaseB = ColorHex(0x848078);  // darker aged paving slab

                // (i) Broken perimeter aprons around each general building where no road abuts.
                for (const BuildingPathFootprint& bf : buildingPathFootprints_) {
                    const float cY = std::cos(bf.yaw);
                    const float sY = std::sin(bf.yaw);
                    const auto toWorld = [&](float lx, float lz) -> Vector2 {
                        return Vector2{
                            bf.position.x + lx * cY + lz * sY,
                            bf.position.z - lx * sY + lz * cY,
                        };
                    };
                    // Four sides around the building perimeter (width ~2.6u outside foundation).
                    const float margin = 2.55f;
                    struct SideWalkDef { float sx, sz, tx, tz, len, ang; };
                    const SideWalkDef sides[4] = {
                        { 0.0f, -(bf.halfZ + margin),  1.0f,  0.0f, (bf.halfX + margin) * 2.0f, bf.yaw},
                        { 0.0f,  (bf.halfZ + margin),  1.0f,  0.0f, (bf.halfX + margin) * 2.0f, bf.yaw},
                        {-(bf.halfX + margin), 0.0f,   0.0f,  1.0f, (bf.halfZ + 1.2f) * 2.0f,   bf.yaw + PI * 0.5f},
                        { (bf.halfX + margin), 0.0f,   0.0f,  1.0f, (bf.halfZ + 1.2f) * 2.0f,   bf.yaw + PI * 0.5f},
                    };
                    for (int sIdx = 0; sIdx < 4; ++sIdx) {
                        const SideWalkDef& sd = sides[sIdx];
                        const int slabs = std::max(3, static_cast<int>(std::round(sd.len / 2.85f)));
                        const float stepL = sd.len / static_cast<float>(slabs);
                        for (int k = 0; k < slabs; ++k) {
                            const uint32_t ps = pathHash(bf.seed ^ (static_cast<uint32_t>(sIdx) * 911u +
                                                                     static_cast<uint32_t>(k) * 137u));
                            // Leave ~26% shattered missing-slab gaps so sand/dirt breaks through!
                            if ((ps % 100u) < 26u) continue;
                            const float along = -sd.len * 0.5f + (static_cast<float>(k) + 0.5f) * stepL;
                            const float jitLat = pathRand(ps ^ 0x11u, -0.26f, 0.26f);
                            const float lx = sd.sx + sd.tx * along + sd.tz * jitLat;
                            const float lz = sd.sz + sd.tz * along - sd.tx * jitLat;
                            const Vector2 wp = toWorld(lx, lz);
                            if (blockedForPath(wp.x, wp.y, 2.2f)) continue;
                            const float slabW = stepL * pathRand(ps ^ 0x12u, 0.68f, 0.90f);
                            const float slabD = pathRand(ps ^ 0x13u, 1.85f, 2.55f);
                            const float slabH = pathRand(ps ^ 0x14u, 0.055f, 0.095f);
                            const float slabYaw = sd.ang + pathRand(ps ^ 0x15u, -0.14f, 0.14f);
                            const Color col = ((ps & 1u) == 0u) ? pathBaseA : pathBaseB;
                            appendBox(((ps & 3u) == 0u) ? SurfaceKind::Concrete : SurfaceKind::Sidewalk,
                                      Vector3{wp.x, slabH * 0.5f, wp.y},
                                      Vector3{slabW, slabH, slabD}, col, slabYaw, 0.88f);
                            // Occasional cracked broken corner shard beside a slab.
                            if ((ps % 5u) == 0u) {
                                const float cxS = wp.x + pathRand(ps ^ 0x21u, -1.1f, 1.1f);
                                const float czS = wp.y + pathRand(ps ^ 0x22u, -1.1f, 1.1f);
                                if (!blockedForPath(cxS, czS, 1.4f)) {
                                    appendBox(SurfaceKind::Concrete,
                                              Vector3{cxS, 0.035f, czS},
                                              Vector3{pathRand(ps ^ 0x23u, 0.55f, 1.1f), 0.07f,
                                                      pathRand(ps ^ 0x24u, 0.55f, 1.0f)},
                                              pathBaseB, slabYaw + 0.45f, 0.80f);
                                }
                            }
                        }
                    }
                }

                // (ii) Broken alleyway footpaths connecting neighboring buildings where
                //      no road separates them! Spatially bucketed (50u cells) for O(N).
                const size_t nB = buildingPathFootprints_.size();
                constexpr float kAlleyCell = 50.0f;
                const auto alleyKey = [](int cx, int cz) -> int64_t {
                    return (static_cast<int64_t>(cx) << 32) ^
                           static_cast<int64_t>(static_cast<uint32_t>(cz));
                };
                std::unordered_map<int64_t, std::vector<size_t>> alleyGrid;
                alleyGrid.reserve(nB);
                for (size_t i = 0; i < nB; ++i) {
                    const int cx = static_cast<int>(std::floor(buildingPathFootprints_[i].position.x / kAlleyCell));
                    const int cz = static_cast<int>(std::floor(buildingPathFootprints_[i].position.z / kAlleyCell));
                    alleyGrid[alleyKey(cx, cz)].push_back(i);
                }
                for (size_t i = 0; i < nB; ++i) {
                    const BuildingPathFootprint& a = buildingPathFootprints_[i];
                    const int acx = static_cast<int>(std::floor(a.position.x / kAlleyCell));
                    const int acz = static_cast<int>(std::floor(a.position.z / kAlleyCell));
                    int linksMade = 0;
                    for (int dzC = -1; dzC <= 1 && linksMade < 2; ++dzC) {
                        for (int dxC = -1; dxC <= 1 && linksMade < 2; ++dxC) {
                            const auto it = alleyGrid.find(alleyKey(acx + dxC, acz + dzC));
                            if (it == alleyGrid.end()) continue;
                            for (size_t j : it->second) {
                                if (j <= i || linksMade >= 2) continue;
                                const BuildingPathFootprint& b = buildingPathFootprints_[j];
                                const float dx = b.position.x - a.position.x;
                                const float dz = b.position.z - a.position.z;
                                const float distSq = dx * dx + dz * dz;
                                if (distSq < 17.0f * 17.0f || distSq > 46.0f * 46.0f) continue;
                                const float dist = std::sqrt(distSq);
                                const float rA = std::max(a.halfX, a.halfZ) + 2.4f;
                                const float rB = std::max(b.halfX, b.halfZ) + 2.4f;
                                const float span = dist - rA - rB;
                                if (span < 3.5f) continue;
                                const float ux = dx / dist;
                                const float uz = dz / dist;
                                const float midX = a.position.x + ux * (rA + span * 0.5f);
                                const float midZ = a.position.z + uz * (rA + span * 0.5f);
                                if (blockedForPath(midX, midZ, 2.5f)) continue;

                                const float linkYaw = std::atan2(ux, uz);
                                const int steps = std::max(2, static_cast<int>(std::round(span / 2.75f)));
                                const float stepD = span / static_cast<float>(steps);
                                for (int s = 0; s < steps; ++s) {
                                    const uint32_t ls = pathHash(a.seed ^ b.seed ^ (static_cast<uint32_t>(s) * 263u));
                                    if ((ls % 100u) < 24u) continue;  // broken gaps along footpath
                                    const float dAlong = rA + (static_cast<float>(s) + 0.5f) * stepD;
                                    const float perpJit = pathRand(ls ^ 0x31u, -0.35f, 0.35f);
                                    const float px = a.position.x + ux * dAlong - uz * perpJit;
                                    const float pz = a.position.z + uz * dAlong + ux * perpJit;
                                    if (blockedForPath(px, pz, 1.8f)) continue;
                                    const float slabW = pathRand(ls ^ 0x32u, 2.0f, 2.75f);
                                    const float slabL = stepD * pathRand(ls ^ 0x33u, 0.66f, 0.88f);
                                    const float slabH = pathRand(ls ^ 0x34u, 0.055f, 0.090f);
                                    const float slabYaw = linkYaw + pathRand(ls ^ 0x35u, -0.16f, 0.16f);
                                    appendBox(((ls & 1u) == 0u) ? SurfaceKind::Sidewalk : SurfaceKind::Concrete,
                                              Vector3{px, slabH * 0.5f, pz},
                                              Vector3{slabW, slabH, slabL},
                                              ((ls & 2u) == 0u) ? pathBaseA : pathBaseB,
                                              slabYaw, 0.86f);
                                }
                                ++linksMade;
                            }
                        }
                    }
                }
            }

            // 4. Concrete perimeter boundary walls (extended east, north & south when active;
            //    auto-split into <=150u pieces by appendBox for per-tile culling).
            const float wallLenX = (xWestMax - xEastMin) + kWallThickness * 2.0f;
            const float wallMidX = (xWestMax + xEastMin) * 0.5f;
            const float wallLenZ = (zNorthMax - zSouthMin) + kWallThickness * 2.0f;
            const float wallMidZ = (zNorthMax + zSouthMin) * 0.5f;
            const float eastWallX = xEastMin - kWallThickness * 0.5f;
            const float westWallX = xWestMax + kWallThickness * 0.5f;
            const float southWallOff = -zSouthMin + kWallThickness * 0.5f;
            const float northWallOff = zNorthMax + kWallThickness * 0.5f;
            const Color wallColor = ColorHex(kColWall);
            appendBox(SurfaceKind::Concrete,
                      Vector3{wallMidX, kWallHeight * 0.5f, -southWallOff},
                      Vector3{wallLenX, kWallHeight, kWallThickness}, wallColor);
            appendBox(SurfaceKind::Concrete,
                      Vector3{wallMidX, kWallHeight * 0.5f, northWallOff},
                      Vector3{wallLenX, kWallHeight, kWallThickness}, wallColor);
            appendBox(SurfaceKind::Concrete,
                      Vector3{eastWallX, kWallHeight * 0.5f, wallMidZ},
                      Vector3{kWallThickness, kWallHeight, wallLenZ}, wallColor);
            appendBox(SurfaceKind::Concrete,
                      Vector3{westWallX, kWallHeight * 0.5f, wallMidZ},
                      Vector3{kWallThickness, kWallHeight, wallLenZ}, wallColor);

            // 5. Central 4-block underground basement baked into its own dedicated
            //    basementCache_ so exploring outdoors skips all underground geometry.
            if (basement_.enabled) {
                const auto appendBBox = [&](SurfaceKind sk, const Vector3& center,
                                            const Vector3& size, Color color,
                                            float yaw = 0.0f, float taper = 1.0f,
                                            float pitch = 0.0f, float roll = 0.0f) {
                    appendBoxTo(basementBucket, sk, center, size, color, yaw, taper, pitch, roll);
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

                const Color floorCol = ColorHex(0x888f98);
                const Color ceilCol = ColorHex(0x6c737c);
                const Color wallCol = ColorHex(0x7c848e);
                const Color ribCol = ColorHex(0x525a66);
                const Color darkSteel = ColorHex(0x2c3440);
                const Color pipeSteel = ColorHex(0x465260);
                const Color pipeCopper = ColorHex(0x8a6440);
                const Color grateDark = ColorHex(0x222830);
                const Color pillarCol = ColorHex(0x8a929c);
                const Color stripeCol = ColorHex(0xd4962e);
                const Color laneDeckCol = ColorHex(0x5e6670);
                const Color cyanGlow = Color{56, 224, 255, 0};
                const Color greenGlow = Color{70, 234, 152, 0};
                const Color amberGlow = Color{248, 178, 58, 0};

                // Helper: detailed armored industrial light bar replacing plain flat shader strips.
                // Emits a recessed dark-steel housing frame, segmented EmissivePanel diffuser cells,
                // and proud steel cage divider ribs + end-cap clamp brackets.
                const auto addArmoredStrip = [&](const Vector3& center, const Vector3& size,
                                                 Color glowCol, int axis, int segments) {
                    const Color emCol{glowCol.r, glowCol.g, glowCol.b, 0};
                    const int segs = std::max(1, segments);
                    Vector3 frameS = size;
                    if (axis == 0) { frameS.x += 0.36f; frameS.y += 0.22f; frameS.z = std::max(0.16f, size.z - 0.04f); }
                    else if (axis == 2) { frameS.z += 0.36f; frameS.y += 0.22f; frameS.x = std::max(0.16f, size.x - 0.04f); }
                    else { frameS.y += 0.36f; frameS.x += 0.22f; frameS.z += 0.22f; }
                    appendBBox(SurfaceKind::Metal, center, frameS, darkSteel);

                    const float span = (axis == 0) ? size.x : ((axis == 2) ? size.z : size.y);
                    const float ribThick = std::clamp(span * 0.032f, 0.14f, 0.34f);
                    const float step = span / static_cast<float>(segs);
                    const float cellLen = std::max(0.20f, step - ribThick);
                    for (int i = 0; i < segs; ++i) {
                        const float off = -span * 0.5f + (static_cast<float>(i) + 0.5f) * step;
                        Vector3 sc = center;
                        Vector3 ss = size;
                        if (axis == 0) { sc.x += off; ss.x = cellLen; }
                        else if (axis == 2) { sc.z += off; ss.z = cellLen; }
                        else { sc.y += off; ss.y = cellLen; }
                        appendBBox(SurfaceKind::EmissivePanel, sc, ss, emCol);
                    }
                    for (int i = 0; i <= segs; ++i) {
                        const float off = -span * 0.5f + static_cast<float>(i) * step;
                        Vector3 rc = center;
                        Vector3 rs = frameS;
                        if (axis == 0) { rc.x += off; rs.x = ribThick; rs.y = frameS.y + 0.06f; rs.z = size.z + 0.12f; }
                        else if (axis == 2) { rc.z += off; rs.z = ribThick; rs.y = frameS.y + 0.06f; rs.x = size.x + 0.12f; }
                        else { rc.y += off; rs.y = ribThick; rs.x = size.x + 0.12f; rs.z = size.z + 0.12f; }
                        appendBBox(SurfaceKind::Metal, rc, rs, grateDark);
                    }
                };

                // Helper: detailed framed industrial rollout walkway (replaces plain flat beige rectangles)
                // with bolted IndustrialFloor center plates, recessed grate borders, and narrow hazard lines.
                const auto addFramedLaneX = [&](float lx0, float lx1, float lz0, float lz1, Color accent) {
                    const float midZ = (lz0 + lz1) * 0.5f;
                    appendBTopQuad(SurfaceKind::IndustrialFloor, lx0, lx1, lz0, lz1, fy + 0.015f, laneDeckCol);
                    appendBTopQuad(SurfaceKind::Default, lx0, lx1, lz0, lz0 + 0.36f, fy + 0.028f, stripeCol);
                    appendBTopQuad(SurfaceKind::Default, lx0, lx1, lz1 - 0.36f, lz1, fy + 0.028f, stripeCol);
                    appendBTopQuad(SurfaceKind::Metal, lx0, lx1, midZ - 0.55f, midZ + 0.55f, fy + 0.022f, grateDark);
                    for (float dx = lx0 + 4.0f; dx < lx1 - 4.0f; dx += 10.0f) {
                        appendBTopQuad(SurfaceKind::Default, dx, dx + 3.2f,
                                       midZ - 0.14f, midZ + 0.14f, fy + 0.032f, accent);
                    }
                };
                const auto addFramedLaneZ = [&](float lx0, float lx1, float lz0, float lz1, Color accent) {
                    const float midX = (lx0 + lx1) * 0.5f;
                    appendBTopQuad(SurfaceKind::IndustrialFloor, lx0, lx1, lz0, lz1, fy + 0.015f, laneDeckCol);
                    appendBTopQuad(SurfaceKind::Default, lx0, lx0 + 0.36f, lz0, lz1, fy + 0.028f, stripeCol);
                    appendBTopQuad(SurfaceKind::Default, lx1 - 0.36f, lx1, lz0, lz1, fy + 0.028f, stripeCol);
                    appendBTopQuad(SurfaceKind::Metal, midX - 0.55f, midX + 0.55f, lz0, lz1, fy + 0.022f, grateDark);
                    for (float dz = lz0 + 4.0f; dz < lz1 - 4.0f; dz += 10.0f) {
                        appendBTopQuad(SurfaceKind::Default, midX - 0.14f, midX + 0.14f,
                                       dz, dz + 3.2f, fy + 0.032f, accent);
                    }
                };

                // Helper: detailed armored dado rail + dual wall utility pipes + upper cable tray
                // along any straight interior wall segment (zero collision impact, baked static VAO).
                const auto addWallUtilityRunZ = [&](float wallFaceX, float inSign, float za, float zb) {
                    const float len = zb - za;
                    if (len < 4.0f) return;
                    const float midZ = (za + zb) * 0.5f;
                    // Heavy steel armored dado bumper kickplate along floor edge
                    appendBBox(SurfaceKind::Metal, Vector3{wallFaceX + inSign * 0.24f, fy + 1.25f, midZ},
                               Vector3{0.48f, 2.5f, len}, darkSteel);
                    appendBBox(SurfaceKind::FacadeTrim, Vector3{wallFaceX + inSign * 0.32f, fy + 2.62f, midZ},
                               Vector3{0.64f, 0.26f, len}, ribCol);
                    // Mid-height twin coolant/power conduits + high ceiling cable tray
                    appendBBox(SurfaceKind::Metal, Vector3{wallFaceX + inSign * 0.38f, fy + 6.4f, midZ},
                               Vector3{0.34f, 0.34f, len}, pipeSteel);
                    appendBBox(SurfaceKind::Metal, Vector3{wallFaceX + inSign * 0.38f, fy + 7.2f, midZ},
                               Vector3{0.28f, 0.28f, len}, pipeCopper);
                    appendBBox(SurfaceKind::Metal, Vector3{wallFaceX + inSign * 0.52f, cy - 2.4f, midZ},
                               Vector3{0.85f, 0.36f, len}, darkSteel);
                };
                const auto addWallUtilityRunX = [&](float wallFaceZ, float inSign, float xa, float xb) {
                    const float len = xb - xa;
                    if (len < 4.0f) return;
                    const float midX = (xa + xb) * 0.5f;
                    appendBBox(SurfaceKind::Metal, Vector3{midX, fy + 1.25f, wallFaceZ + inSign * 0.24f},
                               Vector3{len, 2.5f, 0.48f}, darkSteel);
                    appendBBox(SurfaceKind::FacadeTrim, Vector3{midX, fy + 2.62f, wallFaceZ + inSign * 0.32f},
                               Vector3{len, 0.26f, 0.64f}, ribCol);
                    appendBBox(SurfaceKind::Metal, Vector3{midX, fy + 6.4f, wallFaceZ + inSign * 0.38f},
                               Vector3{len, 0.34f, 0.34f}, pipeSteel);
                    appendBBox(SurfaceKind::Metal, Vector3{midX, fy + 7.2f, wallFaceZ + inSign * 0.38f},
                               Vector3{len, 0.28f, 0.28f}, pipeCopper);
                    appendBBox(SurfaceKind::Metal, Vector3{midX, cy - 2.4f, wallFaceZ + inSign * 0.52f},
                               Vector3{len, 0.36f, 0.85f}, darkSteel);
                };

                // Main underground bunker floor (IndustrialFloor textured steel/concrete deck)
                // + central North-South heavy rollout spine + East-West cross-corridor lanes.
                appendBTopQuad(SurfaceKind::IndustrialFloor, xMin, xMax, zMin, zMax, fy, floorCol);
                addFramedLaneZ(rx - rhw, rx + rhw, rz1 + 1.5f, zMax - 1.5f, stripeCol);
                // East-West cross corridor connecting West Storage Vault (z=86) to East Ally/Command wing
                if (basement_.hasStorageSideRoom || basement_.hasAllySideRoom) {
                    addFramedLaneX(xMin + 2.0f, xMax - 2.0f, 76.0f, 96.0f, stripeCol);
                }
                // Secondary East-West corridor connecting Basement Repair Bay (-76, -36) to Medium Bay (-60)
                if (basement_.hasMediumFactorySideRoom) {
                    addFramedLaneX(rx + rhw + 1.0f, xMax - 2.0f,
                                   basement_.mediumDoorCenterZ - 9.0f,
                                   basement_.mediumDoorCenterZ + 9.0f, greenGlow);
                }
                if (basement_.hasCommandSideRoom) {
                    addFramedLaneX(rx + rhw + 1.0f, xMax - 2.0f,
                                   basement_.commandDoorCenterZ - 7.5f,
                                   basement_.commandDoorCenterZ + 7.5f, cyanGlow);
                }
                // Recessed drainage grate strips flanking the main hall perimeter
                appendBTopQuad(SurfaceKind::Metal, xMin + 3.2f, xMin + 5.0f, zMin + 4.0f, zMax - 4.0f,
                               fy + 0.012f, grateDark);
                appendBTopQuad(SurfaceKind::Metal, xMax - 5.0f, xMax - 3.2f, zMin + 4.0f, zMax - 4.0f,
                               fy + 0.012f, grateDark);

                // Ceiling underside (split cleanly around the South ramp cutout).
                emitRectAroundRamp(
                    xMin, xMax, zMin, zMax,
                    [&](float sx0, float sx1, float sz0, float sz1) {
                        appendBBottomQuad(SurfaceKind::Concrete, sx0, sx1, sz0, sz1,
                                          cy, ceilCol);
                    });

                // Heavy reinforced ceiling beams + overhead industrial ventilation ducts & cable trays.
                static constexpr float kBeamXs[6] = {
                    -76.0f, -46.0f, -16.0f, 16.0f, 46.0f, 76.0f};
                static constexpr float kBeamZs[8] = {
                    -76.0f, -46.0f, -16.0f, 16.0f, 46.0f, 76.0f, 106.0f, 136.0f};
                for (float bx : kBeamXs) {
                    if (bx < xMin + 1.0f || bx > xMax - 1.0f) continue;
                    appendBBox(SurfaceKind::Concrete,
                               Vector3{bx, cy - 0.45f, basement_.center.z},
                               Vector3{1.25f, 0.9f, basement_.halfZ * 2.0f}, ribCol);
                    appendBBox(SurfaceKind::Metal,
                               Vector3{bx, cy - 0.96f, basement_.center.z},
                               Vector3{0.72f, 0.16f, basement_.halfZ * 2.0f}, darkSteel);
                }
                // Twin suspended galvanized HVAC ventilation trunks running North-South along the main hall
                for (const float dx : {-31.0f, 31.0f}) {
                    appendBBox(SurfaceKind::Metal, Vector3{dx, cy - 1.65f, basement_.center.z},
                               Vector3{2.8f, 1.45f, basement_.halfZ * 2.0f - 8.0f}, pipeSteel);
                    for (float dz = zMin + 16.0f; dz <= zMax - 16.0f; dz += 26.0f) {
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{dx, cy - 1.65f, dz},
                                   Vector3{3.15f, 1.75f, 0.42f}, darkSteel);
                    }
                }
                // Suspended main-corridor power conduit bundles along x = +/-11
                for (const float cxRun : {-11.5f, 11.5f}) {
                    appendBBox(SurfaceKind::Metal, Vector3{cxRun, cy - 1.35f, basement_.center.z + 18.0f},
                               Vector3{0.85f, 0.32f, basement_.halfZ * 2.0f - 42.0f}, darkSteel);
                    appendBBox(SurfaceKind::Metal, Vector3{cxRun, cy - 1.08f, basement_.center.z + 18.0f},
                               Vector3{0.26f, 0.26f, basement_.halfZ * 2.0f - 42.0f}, pipeCopper);
                }
                for (float bz : kBeamZs) {
                    if (bz < zMin + 1.0f || bz > zMax - 1.0f) continue;
                    if (bz >= rz0 - 1.0f && bz <= rz1 + 1.0f) {
                        const float eLen = (rx - rhw) - xMin;
                        const float wLen = xMax - (rx + rhw);
                        appendBBox(SurfaceKind::Concrete,
                                   Vector3{xMin + eLen * 0.5f, cy - 0.45f, bz},
                                   Vector3{eLen, 0.9f, 1.25f}, ribCol);
                        appendBBox(SurfaceKind::Concrete,
                                   Vector3{rx + rhw + wLen * 0.5f, cy - 0.45f, bz},
                                   Vector3{wLen, 0.9f, 1.25f}, ribCol);
                    } else {
                        appendBBox(SurfaceKind::Concrete,
                                   Vector3{basement_.center.x, cy - 0.45f, bz},
                                   Vector3{basement_.halfX * 2.0f, 0.9f, 1.25f}, ribCol);
                    }
                }
                // Heavy steel recessed light-fixture housings flush against the ceiling above every ceiling lamp!
                for (const Vector3& lp : basement_.lights) {
                    if (lp.y > 0.0f || lp.y < cy - 0.8f) continue;
                    appendBBox(SurfaceKind::Metal, Vector3{lp.x, cy - 0.11f, lp.z},
                               Vector3{4.5f, 0.20f, 1.35f}, darkSteel);
                    appendBBox(SurfaceKind::FacadeTrim, Vector3{lp.x - 2.18f, cy - 0.22f, lp.z},
                               Vector3{0.22f, 0.22f, 1.38f}, ribCol);
                    appendBBox(SurfaceKind::FacadeTrim, Vector3{lp.x + 2.18f, cy - 0.22f, lp.z},
                               Vector3{0.22f, 0.22f, 1.38f}, ribCol);
                }

                // Four concrete perimeter walls (North wall split around 24u side-room archway;
                // -X wall split around 24u West Storage room archway; +X around East Ally room).
                const float totalWallH = -fy;
                const float wallMidY = fy * 0.5f;
                if (basement_.hasStorageSideRoom) {
                    const float sd0 = basement_.storageDoorCenterZ - basement_.storageDoorHalfW;
                    const float sd1 = basement_.storageDoorCenterZ + basement_.storageDoorHalfW;
                    const float stMinX = basement_.storageRoomMinX;
                    const float stMinZ = basement_.storageRoomMinZ;
                    const float stMaxZ = basement_.storageRoomMaxZ;
                    const float stD = xMin - stMinX;
                    const float stW = stMaxZ - stMinZ;
                    const float stMidX = (stMinX + xMin) * 0.5f;
                    const float stMidZ = (stMinZ + stMaxZ) * 0.5f;
                    const float southLen = sd0 - zMin;
                    const float northLen = zMax - sd1;
                    // -X wall flanking the 24u West Storage room archway + lintel + steel jambs + glowing amber header.
                    appendBBox(SurfaceKind::IndustrialWall,
                               Vector3{xMin - 0.6f, wallMidY, zMin + southLen * 0.5f},
                               Vector3{1.2f, totalWallH, southLen}, wallCol);
                    appendBBox(SurfaceKind::IndustrialWall,
                               Vector3{xMin - 0.6f, wallMidY, sd1 + northLen * 0.5f},
                               Vector3{1.2f, totalWallH, northLen}, wallCol);
                    addWallUtilityRunZ(xMin, +1.0f, zMin + 2.0f, sd0 - 2.0f);
                    addWallUtilityRunZ(xMin, +1.0f, sd1 + 2.0f, zMax - 2.0f);
                    const float archTopY = std::min(cy, fy + 16.5f);
                    appendBBox(SurfaceKind::Metal,
                               Vector3{xMin - 0.6f, (archTopY + cy) * 0.5f, basement_.storageDoorCenterZ},
                               Vector3{2.2f, cy - archTopY, basement_.storageDoorHalfW * 2.0f + 2.0f}, ribCol);
                    appendBBox(SurfaceKind::Default,
                               Vector3{xMin + 0.55f, archTopY + 0.55f, basement_.storageDoorCenterZ},
                               Vector3{0.18f, 0.36f, basement_.storageDoorHalfW * 1.6f}, amberGlow);
                    for (const float jz : {sd0 - 0.8f, sd1 + 0.8f}) {
                        appendBBox(SurfaceKind::Metal,
                                   Vector3{xMin - 0.6f, fy + clearH * 0.5f, jz},
                                   Vector3{2.6f, clearH, 1.8f}, ColorHex(0x4c5460));
                        appendBBox(SurfaceKind::Default,
                                   Vector3{xMin + 0.72f, fy + 7.5f, jz},
                                   Vector3{0.18f, 9.0f, 0.28f}, amberGlow);
                    }
                    // Excavated West Storage Vault floor, ceiling, armored walls, beams, & framed loading aisle.
                    appendBTopQuad(SurfaceKind::IndustrialFloor, stMinX, xMin, stMinZ, stMaxZ, fy, floorCol);
                    appendBBottomQuad(SurfaceKind::Concrete, stMinX, xMin, stMinZ, stMaxZ, cy, ceilCol);
                    appendBBox(SurfaceKind::IndustrialWall, Vector3{stMidX, wallMidY, stMinZ - 0.6f},
                               Vector3{stD + 1.2f, totalWallH, 1.2f}, wallCol);
                    appendBBox(SurfaceKind::IndustrialWall, Vector3{stMidX, wallMidY, stMaxZ + 0.6f},
                               Vector3{stD + 1.2f, totalWallH, 1.2f}, wallCol);
                    appendBBox(SurfaceKind::IndustrialWall, Vector3{stMinX - 0.6f, wallMidY, stMidZ},
                               Vector3{1.2f, totalWallH, stW + 2.4f}, wallCol);
                    for (const float bx : {stMinX + 16.0f, stMidX, xMin - 16.0f}) {
                        appendBBox(SurfaceKind::Concrete, Vector3{bx, cy - 0.45f, stMidZ},
                                   Vector3{1.25f, 0.9f, stW}, ribCol);
                    }
                    addFramedLaneX(stMinX + 6.0f, xMin + 2.0f, sd0 + 1.2f, sd1 - 1.2f, amberGlow);

                    // Overhead Storage Vault Bridge-Crane Rails & Central Hoist Carriage!
                    for (const float railZ : {stMidZ - 14.5f, stMidZ + 14.5f}) {
                        appendBBox(SurfaceKind::Metal, Vector3{stMidX, cy - 2.6f, railZ},
                                   Vector3{stD - 6.0f, 0.85f, 0.95f}, darkSteel);
                        appendBBox(SurfaceKind::Default, Vector3{stMidX, cy - 3.05f, railZ},
                                   Vector3{stD - 10.0f, 0.16f, 0.35f}, stripeCol);
                    }
                    appendBBox(SurfaceKind::Metal, Vector3{stMidX - 4.0f, cy - 3.4f, stMidZ},
                               Vector3{2.4f, 1.25f, 31.0f}, ColorHex(0x4c5868));
                    appendBBox(SurfaceKind::Default, Vector3{stMidX - 4.0f, cy - 3.4f, stMidZ},
                               Vector3{2.55f, 0.34f, 28.0f}, stripeCol);
                    appendBBox(SurfaceKind::Metal, Vector3{stMidX - 4.0f, cy - 4.4f, stMidZ + 2.0f},
                               Vector3{3.6f, 1.2f, 4.2f}, darkSteel);

                    // Detailed Back West Wall Cargo Manifest Terminal, Lift Rails & Louver Ducts!
                    addWallUtilityRunZ(stMinX, +1.0f, stMinZ + 10.0f, stMaxZ - 10.0f);
                    appendBBox(SurfaceKind::Metal, Vector3{stMinX + 1.1f, fy + 9.2f, stMidZ},
                               Vector3{1.8f, 14.8f, 22.0f}, darkSteel);
                    appendBBox(SurfaceKind::FacadeTrim, Vector3{stMinX + 2.05f, fy + 16.8f, stMidZ},
                               Vector3{0.6f, 0.9f, 23.0f}, ribCol);
                    // Glowing overhead cargo manifest board & telemetry rows
                    appendBBox(SurfaceKind::Metal, Vector3{stMinX + 2.15f, fy + 11.4f, stMidZ},
                               Vector3{0.45f, 5.4f, 14.6f}, ColorHex(0x161c24));
                    appendBBox(SurfaceKind::Default, Vector3{stMinX + 2.42f, fy + 13.4f, stMidZ},
                               Vector3{0.12f, 0.34f, 13.2f}, amberGlow);
                    for (int row = 0; row < 4; ++row) {
                        const float ry = fy + 12.2f - static_cast<float>(row) * 0.95f;
                        appendBBox(SurfaceKind::Default, Vector3{stMinX + 2.42f, ry, stMidZ - 2.6f},
                                   Vector3{0.12f, 0.36f, 6.2f}, (row % 2 == 0) ? cyanGlow : amberGlow);
                        appendBBox(SurfaceKind::Default, Vector3{stMinX + 2.42f, ry, stMidZ + 3.8f},
                                   Vector3{0.12f, 0.36f, 4.0f}, greenGlow);
                    }
                    // Sloped cargo manifest desk against the back West wall
                    appendBBox(SurfaceKind::Metal, Vector3{stMinX + 3.2f, fy + 1.7f, stMidZ},
                               Vector3{3.6f, 3.4f, 12.0f}, ColorHex(0x2e3946));
                    appendBBox(SurfaceKind::Metal, Vector3{stMinX + 3.6f, fy + 3.6f, stMidZ},
                               Vector3{3.0f, 0.45f, 11.4f}, ColorHex(0x465566),
                               0.0f, 1.0f, 0.0f, 0.42f);
                    appendBBox(SurfaceKind::Default, Vector3{stMinX + 3.9f, fy + 3.82f, stMidZ},
                               Vector3{1.4f, 0.14f, 7.6f}, cyanGlow, 0.0f, 1.0f, 0.0f, 0.42f);
                    // Twin vertical industrial cargo-lift guide rails & ventilation louver grilles flanking the board
                    for (const float vz : {stMidZ - 14.5f, stMidZ + 14.5f}) {
                        appendBBox(SurfaceKind::Metal, Vector3{stMinX + 0.95f, fy + clearH * 0.5f, vz},
                                   Vector3{1.5f, clearH - 1.0f, 1.4f}, ribCol);
                        for (int lv = 0; lv < 4; ++lv) {
                            appendBBox(SurfaceKind::FacadeTrim,
                                       Vector3{stMinX + 0.75f, fy + 10.0f + static_cast<float>(lv) * 1.4f,
                                               vz + (vz < stMidZ ? -6.0f : 6.0f)},
                                       Vector3{0.7f, 0.55f, 7.2f}, darkSteel);
                        }
                    }

                    // --- Heavy Industrial 3-Tier Steel Storage Racks along South & North walls ---
                    const Color rackSteel = ColorHex(0x3a4654);
                    const Color rackBeam  = ColorHex(0x526274);
                    const Color rackAmber = ColorHex(0xe89c2c);
                    const Color rackDeck  = ColorHex(0x2d3540);
                    const float rackMinX = stMinX + 6.0f;   // -158
                    const float rackMaxX = xMin - 6.0f;     // -106
                    const float rackLen  = rackMaxX - rackMinX;
                    const float rackMidX = (rackMinX + rackMaxX) * 0.5f;
                    const float rackH    = 14.2f;

                    for (const bool northWall : {false, true}) {
                        const float zCenter = northWall ? (stMaxZ - 4.75f) : (stMinZ + 4.75f);
                        const float zFront  = northWall ? (stMaxZ - 8.85f) : (stMinZ + 8.85f);
                        const float zBack   = northWall ? (stMaxZ - 0.85f) : (stMinZ + 0.85f);
                        const float floorStripZ = northWall ? (stMaxZ - 9.4f) : (stMinZ + 9.4f);

                        // Painted safety floor loading line parallel to each rack front
                        appendBTopQuad(SurfaceKind::Default, rackMinX - 1.0f, rackMaxX + 1.0f,
                                       floorStripZ - 0.35f, floorStripZ + 0.35f,
                                       fy + 0.03f, rackAmber);

                        // 5 pairs of vertical H-frame steel rack uprights (4 x 12u container bays)
                        for (int p = 0; p < 5; ++p) {
                            const float ux = rackMaxX - 2.0f - static_cast<float>(p) * 12.0f;
                            appendBBox(SurfaceKind::Metal, Vector3{ux, fy + rackH * 0.5f, zFront},
                                       Vector3{0.62f, rackH, 0.62f}, rackSteel);
                            appendBBox(SurfaceKind::Metal, Vector3{ux, fy + rackH * 0.5f, zBack},
                                       Vector3{0.62f, rackH, 0.62f}, rackSteel);
                            // Footplates bolted to concrete floor
                            appendBBox(SurfaceKind::Metal, Vector3{ux, fy + 0.14f, zFront},
                                       Vector3{1.15f, 0.28f, 1.15f}, rackBeam);
                            appendBBox(SurfaceKind::Metal, Vector3{ux, fy + 0.14f, zBack},
                                       Vector3{1.15f, 0.28f, 1.15f}, rackBeam);
                            // Cross-ties linking front and back uprights at each shelf level
                            for (const float sy : {0.55f, 5.75f, 10.85f, rackH - 0.3f}) {
                                appendBBox(SurfaceKind::Metal, Vector3{ux, fy + sy, zCenter},
                                           Vector3{0.44f, 0.42f, 7.8f}, rackBeam);
                            }
                        }

                        // 3 horizontal steel shelf levels + amber front load rails
                        for (const float sy : {0.55f, 5.75f, 10.85f}) {
                            // Main shelf deck plate
                            appendBBox(SurfaceKind::Metal, Vector3{rackMidX, fy + sy, zCenter},
                                       Vector3{rackLen, 0.38f, 7.8f}, rackDeck);
                            // Front safety-amber horizontal load beam
                            appendBBox(SurfaceKind::Default,
                                       Vector3{rackMidX, fy + sy, zFront + (northWall ? -0.26f : 0.26f)},
                                       Vector3{rackLen, 0.46f, 0.24f}, rackAmber);
                            // Back structural load beam
                            appendBBox(SurfaceKind::Metal, Vector3{rackMidX, fy + sy, zBack},
                                       Vector3{rackLen, 0.48f, 0.34f}, rackBeam);
                        }
                    }
                } else {
                    appendBBox(SurfaceKind::Concrete,
                               Vector3{xMin - 0.6f, wallMidY, basement_.center.z},
                               Vector3{1.2f, totalWallH, basement_.halfZ * 2.0f + 2.4f},
                               wallCol);
                }
                // +X perimeter wall split cleanly around all enabled East wing archways
                // (South->North: Medium Construction Room, Command/Journal Room, Ally Small Factory).
                {
                    struct EastArch { float centerZ; float halfW; float archH; Color accent; };
                    EastArch arches[3]{};
                    int archCount = 0;
                    if (basement_.hasMediumFactorySideRoom) {
                        arches[archCount++] = {basement_.mediumDoorCenterZ, basement_.mediumDoorHalfW,
                                               18.5f, ColorHex(0x46e896)};
                    }
                    if (basement_.hasCommandSideRoom) {
                        arches[archCount++] = {basement_.commandDoorCenterZ, basement_.commandDoorHalfW,
                                               16.5f, ColorHex(0x38dcff)};
                    }
                    if (basement_.hasAllySideRoom) {
                        arches[archCount++] = {basement_.allyDoorCenterZ, basement_.allyDoorHalfW,
                                               16.5f, ColorHex(0x46e896)};
                    }
                    if (archCount == 0) {
                        appendBBox(SurfaceKind::Concrete,
                                   Vector3{xMax + 0.6f, wallMidY, basement_.center.z},
                                   Vector3{1.2f, totalWallH, basement_.halfZ * 2.0f + 2.4f},
                                   wallCol);
                    } else {
                        float curZ = zMin;
                        for (int i = 0; i < archCount; ++i) {
                            const float d0 = arches[i].centerZ - arches[i].halfW;
                            const float d1 = arches[i].centerZ + arches[i].halfW;
                            const float segLen = d0 - curZ;
                            if (segLen > 0.25f) {
                                appendBBox(SurfaceKind::IndustrialWall,
                                           Vector3{xMax + 0.6f, wallMidY, curZ + segLen * 0.5f},
                                           Vector3{1.2f, totalWallH, segLen}, wallCol);
                                addWallUtilityRunZ(xMax, -1.0f, curZ + 1.5f, d0 - 1.5f);
                            }
                            const float archTopY = std::min(cy, fy + arches[i].archH);
                            appendBBox(SurfaceKind::Metal,
                                       Vector3{xMax + 0.6f, (archTopY + cy) * 0.5f, arches[i].centerZ},
                                       Vector3{2.2f, cy - archTopY, arches[i].halfW * 2.0f + 2.0f}, ribCol);
                            addArmoredStrip(
                                Vector3{xMax - 0.55f, archTopY + 0.55f, arches[i].centerZ},
                                Vector3{0.22f, 0.44f, arches[i].halfW * 1.6f},
                                Color{arches[i].accent.r, arches[i].accent.g, arches[i].accent.b, 0},
                                /*axis=*/2, 6);
                            for (const float jz : {d0 - 0.8f, d1 + 0.8f}) {
                                appendBBox(SurfaceKind::Metal,
                                           Vector3{xMax + 0.6f, fy + clearH * 0.5f, jz},
                                           Vector3{2.6f, clearH, 1.8f}, ColorHex(0x4c5460));
                                addArmoredStrip(
                                    Vector3{xMax - 0.72f, fy + 7.5f, jz},
                                    Vector3{0.20f, 9.0f, 0.34f},
                                    Color{arches[i].accent.r, arches[i].accent.g, arches[i].accent.b, 0},
                                    /*axis=*/1, 5);
                            }
                            curZ = std::max(curZ, d1);
                        }
                        const float tailLen = zMax - curZ;
                        if (tailLen > 0.25f) {
                            appendBBox(SurfaceKind::IndustrialWall,
                                       Vector3{xMax + 0.6f, wallMidY, curZ + tailLen * 0.5f},
                                       Vector3{1.2f, totalWallH, tailLen}, wallCol);
                            addWallUtilityRunZ(xMax, -1.0f, curZ + 1.5f, zMax - 1.5f);
                        }
                    }
                }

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
                    // Excavated Ally Side Room floor, ceiling, armored walls, beams, framed lane, & 2 pillars.
                    appendBTopQuad(SurfaceKind::IndustrialFloor, xMax, arMaxX, arMinZ, arMaxZ, fy, floorCol);
                    appendBBottomQuad(SurfaceKind::Concrete, xMax, arMaxX, arMinZ, arMaxZ, cy, ceilCol);
                    appendBBox(SurfaceKind::IndustrialWall, Vector3{arMidX, wallMidY, arMinZ - 0.6f},
                               Vector3{arD + 1.2f, totalWallH, 1.2f}, wallCol);
                    appendBBox(SurfaceKind::IndustrialWall, Vector3{arMidX, wallMidY, arMaxZ + 0.6f},
                               Vector3{arD + 1.2f, totalWallH, 1.2f}, wallCol);
                    appendBBox(SurfaceKind::IndustrialWall, Vector3{arMaxX + 0.6f, wallMidY, arMidZ},
                               Vector3{1.2f, totalWallH, arW + 2.4f}, wallCol);
                    addWallUtilityRunX(arMinZ, +1.0f, xMax + 2.0f, arMaxX - 2.0f);
                    addWallUtilityRunX(arMaxZ, -1.0f, xMax + 2.0f, arMaxX - 2.0f);
                    for (const float bx : {xMax + 18.0f, arMidX, arMaxX - 18.0f}) {
                        appendBBox(SurfaceKind::Concrete, Vector3{bx, cy - 0.45f, arMidZ},
                                   Vector3{1.25f, 0.9f, arW}, ribCol);
                    }
                    // Overhead power umbilical rails feeding the Ally gantry hoist
                    for (const float rz : {arMidZ - 7.5f, arMidZ + 7.5f}) {
                        appendBBox(SurfaceKind::Metal, Vector3{arMidX, cy - 1.65f, rz},
                                   Vector3{arD - 8.0f, 0.65f, 0.85f}, darkSteel);
                    }
                    addFramedLaneX(xMax - 2.0f, arMaxX - 24.0f, ad0 + 1.5f, ad1 - 1.5f, greenGlow);
                    const float aps = basement_.pillarSize;
                    for (const Vector3& p : basement_.allyRoomPillars) {
                        appendBBox(SurfaceKind::Concrete, Vector3{p.x, fy + clearH * 0.5f, p.z},
                                   Vector3{aps, clearH, aps}, pillarCol);
                        appendBBox(SurfaceKind::Metal, Vector3{p.x, fy + 0.55f, p.z},
                                   Vector3{aps + 0.65f, 1.1f, aps + 0.65f}, darkSteel, 0.0f, 0.85f);
                        appendBBox(SurfaceKind::Metal, Vector3{p.x, cy - 0.55f, p.z},
                                   Vector3{aps + 0.85f, 1.1f, aps + 0.85f}, ribCol);
                        appendBBox(SurfaceKind::Default, Vector3{p.x, fy + 2.2f, p.z},
                                   Vector3{aps + 0.08f, 0.45f, aps + 0.08f}, stripeCol);
                        appendBBox(SurfaceKind::Default, Vector3{p.x, fy + 2.85f, p.z},
                                   Vector3{aps + 0.08f, 0.16f, aps + 0.08f}, greenGlow);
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
                    appendBTopQuad(SurfaceKind::EmissivePanel, fx - 5.6f, fx - 4.9f,
                                   fz - 8.4f, fz + 8.4f, fy + 0.06f, Color{facAmber.r, facAmber.g, facAmber.b, 0});
                    appendBTopQuad(SurfaceKind::EmissivePanel, fx + 13.2f, fx + 13.9f,
                                   fz - 8.4f, fz + 8.4f, fy + 0.06f, Color{facAmber.r, facAmber.g, facAmber.b, 0});
                    appendBTopQuad(SurfaceKind::EmissivePanel, fx - 4.6f, fx + 12.8f,
                                   fz - 7.8f, fz - 7.2f, fy + 0.06f, greenGlow);
                    appendBTopQuad(SurfaceKind::EmissivePanel, fx - 4.6f, fx + 12.8f,
                                   fz + 7.2f, fz + 7.8f, fy + 0.06f, greenGlow);

                    // Twin heavy robotic gantry assembly arches flanking the cradle (along Z)
                    for (const float gzOff : {-10.5f, 10.5f}) {
                        const float gz = fz + gzOff;
                        appendBBox(SurfaceKind::Metal, Vector3{fx + 6.0f, fy + 7.5f, gz},
                                   Vector3{19.2f, 15.0f, 2.4f}, facSteel);
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{fx + 6.0f, fy + 1.1f, gz},
                                   Vector3{20.0f, 2.2f, 3.0f}, ribCol, 0.0f, 0.85f);
                        const float innerZ = gz + (gzOff < 0.0f ? 1.28f : -1.28f);
                        for (const float gx : {fx - 1.0f, fx + 6.0f, fx + 13.0f}) {
                            addArmoredStrip(Vector3{gx, fy + 7.5f, innerZ},
                                            Vector3{0.62f, 9.5f, 0.24f}, greenGlow, /*axis=*/1, 5);
                        }
                        // Overhead articulated assembly arms angled inward over the cradle
                        const float armInZ = gz + (gzOff < 0.0f ? 4.2f : -4.2f);
                        appendBBox(SurfaceKind::Metal, Vector3{fx + 1.0f, fy + 12.2f, armInZ},
                                   Vector3{1.3f, 1.1f, 6.4f}, facTrim);
                        appendBBox(SurfaceKind::EmissivePanel,
                                   Vector3{fx + 1.0f, fy + 11.4f, armInZ + (gzOff < 0.0f ? 2.8f : -2.8f)},
                                   Vector3{0.65f, 0.85f, 0.65f}, greenGlow);
                        appendBBox(SurfaceKind::Metal, Vector3{fx + 9.0f, fy + 12.2f, armInZ},
                                   Vector3{1.3f, 1.1f, 6.4f}, facTrim);
                        appendBBox(SurfaceKind::EmissivePanel,
                                   Vector3{fx + 9.0f, fy + 11.4f, armInZ + (gzOff < 0.0f ? 2.8f : -2.8f)},
                                   Vector3{0.65f, 0.85f, 0.65f}, amberGlow);
                    }
                    // Overhead gantry cross-bridges spanning the bay
                    for (const float bx : {fx - 2.5f, fx + 6.0f, fx + 14.5f}) {
                        appendBBox(SurfaceKind::Metal, Vector3{bx, fy + 15.2f, fz},
                                   Vector3{2.2f, 1.8f, 23.6f}, facSteel);
                        addArmoredStrip(Vector3{bx, fy + 14.1f, fz},
                                        Vector3{0.62f, 0.36f, 14.0f}, greenGlow, /*axis=*/2, 5);
                    }
                    // Overhead hoist winch carriage directly above the SR2 assembly bay
                    appendBBox(SurfaceKind::Metal, Vector3{fx, fy + 13.8f, fz},
                               Vector3{3.6f, 1.4f, 4.4f}, facTrim);
                    appendBBox(SurfaceKind::EmissivePanel, Vector3{fx, fy + 12.9f, fz},
                               Vector3{2.4f, 0.25f, 2.8f}, amberGlow);

                    // Rear Chassis Fabrication Core Wall against the back +X wall
                    appendBBox(SurfaceKind::Metal, Vector3{fx + 23.0f, fy + 8.0f, fz},
                               Vector3{9.6f, 16.0f, 31.5f}, facSteel);
                    appendBBox(SurfaceKind::FacadeTrim, Vector3{fx + 22.5f, fy + 16.5f, fz},
                               Vector3{10.4f, 1.4f, 32.4f}, facTrim, 0.0f, 0.90f);
                    for (const float rzCore : {-9.0f, 0.0f, 9.0f}) {
                        appendBBox(SurfaceKind::Metal, Vector3{fx + 17.9f, fy + 8.2f, fz + rzCore},
                                   Vector3{0.9f, 12.2f, 3.6f}, ribCol);
                        addArmoredStrip(Vector3{fx + 17.3f, fy + 8.2f, fz + rzCore},
                                        Vector3{0.46f, 9.6f, 1.85f}, greenGlow, /*axis=*/1, 5);
                    }
                    // Interactive Assembly Terminal Console Pedestal beside front-south pylon!
                    appendBBox(SurfaceKind::Metal, Vector3{fx - 10.0f, fy + 2.1f, fz - 10.5f},
                               Vector3{2.2f, 4.2f, 2.2f}, facSteel);
                    appendBBox(SurfaceKind::Metal, Vector3{fx - 10.4f, fy + 4.3f, fz - 10.5f},
                               Vector3{1.6f, 2.0f, 2.6f}, ribCol);
                    appendBBox(SurfaceKind::EmissivePanel, Vector3{fx - 11.25f, fy + 4.4f, fz - 10.5f},
                               Vector3{0.18f, 1.45f, 2.1f}, greenGlow);
                    addArmoredStrip(Vector3{fx - 10.0f, fy + 5.6f, fz - 10.5f},
                                    Vector3{0.45f, 0.35f, 2.0f}, cyanGlow, /*axis=*/2, 2);
                    // Flanking spare parts workbenches, actuator tool racks & diagnostic monitor wall
                    for (const float czCrate : {-32.0f, 32.0f}) {
                        appendBBox(SurfaceKind::Metal, Vector3{fx + 8.0f, fy + 1.8f, fz + czCrate},
                                   Vector3{10.5f, 3.6f, 5.8f}, facSteel);
                        appendBBox(SurfaceKind::Metal, Vector3{fx + 8.0f, fy + 3.7f, fz + czCrate},
                                   Vector3{8.2f, 0.25f, 4.6f}, facAmber);
                        // Adjacent hydraulic power pack & wall-mounted schematic screen
                        appendBBox(SurfaceKind::Metal, Vector3{fx - 8.5f, fy + 2.4f, fz + czCrate + (czCrate < 0 ? -3.0f : 3.0f)},
                                   Vector3{6.2f, 4.8f, 3.4f}, darkSteel);
                        addArmoredStrip(Vector3{fx - 8.5f, fy + 3.8f, fz + czCrate + (czCrate < 0 ? -1.25f : 1.25f)},
                                        Vector3{4.2f, 1.3f, 0.16f}, greenGlow, /*axis=*/0, 3);
                    }
                }

                // =============================================================
                // EAST COMMAND & MONITOR CONSOLE ROOM (Sloped Recessed Walls,
                // Rich Tactical Wall Monitors, Detailed Operator Control Desks,
                // Overhead Tactical Coffer, & Corner Mainframe Server Banks)
                // =============================================================
                if (basement_.hasCommandSideRoom) {
                    const float crMaxX = basement_.commandRoomMaxX;
                    const float crMinZ = basement_.commandRoomMinZ;
                    const float crMaxZ = basement_.commandRoomMaxZ;
                    const float crD = crMaxX - xMax;
                    const float crW = crMaxZ - crMinZ;
                    const float crMidX = (xMax + crMaxX) * 0.5f;
                    const float crMidZ = (crMinZ + crMaxZ) * 0.5f;
                    const float cd0 = basement_.commandDoorCenterZ - basement_.commandDoorHalfW;
                    const float cd1 = basement_.commandDoorCenterZ + basement_.commandDoorHalfW;

                    const Color alcoveDark   = ColorHex(0x181f29);
                    const Color slopeSteel   = ColorHex(0x4a5668);
                    const Color armorTrim    = ColorHex(0x364150);
                    const Color consoleBody  = ColorHex(0x283240);
                    const Color consoleTop   = ColorHex(0x364354);
                    const Color bezelDark    = ColorHex(0x121820);
                    const Color chromeKnob   = ColorHex(0x8898aa);
                    const Color scrCyan      = Color{48, 218, 252, 0};
                    const Color scrTeal      = Color{46, 230, 182, 0};
                    const Color scrAmber     = Color{250, 180, 60, 0};
                    const Color scrRed       = Color{248, 72, 72, 0};
                    const Color keyCyan      = Color{82, 234, 255, 0};
                    const Color keyAmber     = Color{252, 192, 74, 0};
                    const Color keyGreen     = Color{82, 242, 152, 0};
                    const Color keyRed       = Color{246, 82, 78, 0};
                    const Color scrBgCyan    = Color{10, 42, 54, 0};
                    const Color scrBgTeal    = Color{10, 46, 40, 0};
                    const Color scrBgAmber   = Color{48, 32, 10, 0};

                    // --- 1. ROOM SHELL, STRUCTURAL BEAMS & OVERHEAD COMMAND COFFER ---
                    appendBTopQuad(SurfaceKind::IndustrialFloor, xMax, crMaxX, crMinZ, crMaxZ, fy, ColorHex(0x68727e));
                    appendBBottomQuad(SurfaceKind::Concrete, xMax, crMaxX, crMinZ, crMaxZ, cy, ceilCol);
                    appendBBox(SurfaceKind::IndustrialWall, Vector3{crMidX, wallMidY, crMinZ - 0.6f},
                               Vector3{crD + 1.2f, totalWallH, 1.2f}, wallCol);
                    appendBBox(SurfaceKind::IndustrialWall, Vector3{crMidX, wallMidY, crMaxZ + 0.6f},
                               Vector3{crD + 1.2f, totalWallH, 1.2f}, wallCol);
                    appendBBox(SurfaceKind::IndustrialWall, Vector3{crMaxX + 0.6f, wallMidY, crMidZ},
                               Vector3{1.2f, totalWallH, crW + 2.4f}, wallCol);

                    // Heavy ceiling girders + twin overhead cooling ducts & cable tray bridge
                    for (const float bx : {xMax + 12.0f, crMidX - 10.0f, crMidX + 10.0f, crMaxX - 12.0f}) {
                        appendBBox(SurfaceKind::Metal, Vector3{bx, cy - 0.48f, crMidZ},
                                   Vector3{1.35f, 0.96f, crW}, darkSteel);
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{bx, cy - 1.02f, crMidZ},
                                   Vector3{0.78f, 0.16f, crW}, ribCol);
                    }
                    for (const float ductZ : {crMidZ - 19.5f, crMidZ + 19.5f}) {
                        appendBBox(SurfaceKind::Metal, Vector3{crMidX, cy - 1.45f, ductZ},
                                   Vector3{crD - 10.0f, 1.15f, 2.2f}, pipeSteel);
                        appendBBox(SurfaceKind::Metal, Vector3{crMidX, cy - 1.45f, ductZ + (ductZ > crMidZ ? -1.45f : 1.45f)},
                                   Vector3{crD - 12.0f, 0.32f, 0.32f}, pipeCopper);
                    }
                    // Central multi-tier recessed overhead command coffer + louvered plenum + armored light bars
                    appendBBox(SurfaceKind::Metal, Vector3{crMidX, cy - 1.15f, crMidZ},
                               Vector3{24.0f, 0.95f, 28.0f}, armorTrim);
                    appendBBox(SurfaceKind::Metal, Vector3{crMidX, cy - 1.65f, crMidZ},
                               Vector3{19.6f, 0.42f, 23.6f}, bezelDark);
                    for (int lv = -3; lv <= 3; ++lv) {
                        appendBBox(SurfaceKind::FacadeTrim,
                                   Vector3{crMidX + static_cast<float>(lv) * 2.5f, cy - 1.88f, crMidZ},
                                   Vector3{0.34f, 0.24f, 22.0f}, slopeSteel);
                    }
                    addArmoredStrip(Vector3{crMidX, cy - 1.98f, crMidZ - 12.2f},
                                    Vector3{21.0f, 0.24f, 0.42f}, cyanGlow, /*axis=*/0, 6);
                    addArmoredStrip(Vector3{crMidX, cy - 1.98f, crMidZ + 12.2f},
                                    Vector3{21.0f, 0.24f, 0.42f}, cyanGlow, /*axis=*/0, 6);
                    addArmoredStrip(Vector3{crMidX - 10.6f, cy - 1.98f, crMidZ},
                                    Vector3{0.42f, 0.24f, 21.0f}, scrTeal, /*axis=*/2, 6);
                    addArmoredStrip(Vector3{crMidX + 10.6f, cy - 1.98f, crMidZ},
                                    Vector3{0.42f, 0.24f, 21.0f}, scrTeal, /*axis=*/2, 6);

                    // 2 Suspended Overhead Angled Tactical Drop-Down Displays (high above floor at cy - 4.4)
                    for (const float dzSign : {-1.0f, 1.0f}) {
                        const float dropX = crMidX + 8.5f;
                        const float dropZ = crMidZ + dzSign * 14.5f;
                        const float dropY = cy - 4.25f;
                        for (const float sOff : {-4.2f, 4.2f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{dropX, cy - 2.35f, dropZ + sOff},
                                       Vector3{0.36f, 2.7f, 0.36f}, darkSteel);
                        }
                        const float dTilt = 0.26f;
                        const float dc = std::cos(dTilt), ds = std::sin(dTilt);
                        appendBBox(SurfaceKind::Metal, Vector3{dropX, dropY, dropZ},
                                   Vector3{0.55f, 2.55f, 10.8f}, bezelDark, 0.0f, 1.0f, 0.0f, dTilt);
                        appendBBox(SurfaceKind::Default,
                                   Vector3{dropX - 0.31f * dc, dropY - 0.31f * ds, dropZ},
                                   Vector3{0.10f, 1.95f, 9.8f},
                                   dzSign < 0.0f ? scrBgTeal : scrBgAmber, 0.0f, 1.0f, 0.0f, dTilt);
                        const Color dAccent = dzSign < 0.0f ? scrTeal : scrAmber;
                        appendBBox(SurfaceKind::Default,
                                   Vector3{dropX - 0.37f * dc - 0.65f * ds, dropY - 0.37f * ds + 0.65f * dc, dropZ},
                                   Vector3{0.08f, 0.24f, 8.8f}, dAccent, 0.0f, 1.0f, 0.0f, dTilt);
                        for (int sb = -3; sb <= 3; ++sb) {
                            const float bw = (sb == 0) ? 1.8f : 0.95f;
                            const float bh = 0.32f + static_cast<float>((std::abs(sb * 2 + 1)) % 3) * 0.28f;
                            const float bv = -0.35f;
                            appendBBox(SurfaceKind::Default,
                                       Vector3{dropX - 0.37f * dc - bv * ds,
                                               dropY - 0.37f * ds + bv * dc,
                                               dropZ + static_cast<float>(sb) * 1.25f},
                                       Vector3{0.08f, bh, bw},
                                       (sb == 3 && dzSign > 0.0f) ? scrRed : dAccent,
                                       0.0f, 1.0f, 0.0f, dTilt);
                        }
                    }

                    // --- 2. MULTI-LAYER SUNKEN TACTICAL FLOOR DECK & SUB-FLOOR CONDUIT TRENCHES ---
                    appendBTopQuad(SurfaceKind::Metal, crMidX - 14.2f, crMidX + 14.2f,
                                   crMidZ - 16.4f, crMidZ + 16.4f, fy + 0.016f, grateDark);
                    appendBTopQuad(SurfaceKind::IndustrialFloor, crMidX - 12.6f, crMidX + 12.6f,
                                   crMidZ - 14.8f, crMidZ + 14.8f, fy + 0.024f, ColorHex(0x424e5c));
                    // Subtle recessed cross-grate conduits under the central deck radiating to all 4 walls
                    appendBTopQuad(SurfaceKind::Metal, xMax + 1.0f, crMaxX - 8.2f,
                                   crMidZ - 1.35f, crMidZ + 1.35f, fy + 0.028f, grateDark);
                    appendBTopQuad(SurfaceKind::Metal, crMidX - 1.35f, crMidX + 1.35f,
                                   crMinZ + 8.2f, crMaxZ - 8.2f, fy + 0.028f, grateDark);
                    // Twin copper + cyan optical data bus lines running inside the grated floor trenches
                    for (const float cOff : {-0.52f, 0.52f}) {
                        appendBTopQuad(SurfaceKind::Metal, xMax + 1.5f, crMaxX - 8.4f,
                                       crMidZ + cOff - 0.14f, crMidZ + cOff + 0.14f, fy + 0.034f, pipeCopper);
                        appendBTopQuad(SurfaceKind::Metal, crMidX + cOff - 0.14f, crMidX + cOff + 0.14f,
                                       crMinZ + 8.4f, crMaxZ - 8.4f, fy + 0.034f, pipeCopper);
                    }
                    // Segmented illuminated optical data pulses along the center cable spines
                    for (float dx = xMax + 4.0f; dx < crMaxX - 11.0f; dx += 5.2f) {
                        appendBTopQuad(SurfaceKind::Default, dx, dx + 2.4f,
                                       crMidZ - 0.11f, crMidZ + 0.11f, fy + 0.038f, cyanGlow);
                    }
                    for (float dz = crMinZ + 11.0f; dz < crMaxZ - 12.0f; dz += 5.6f) {
                        appendBTopQuad(SurfaceKind::Default, crMidX - 0.11f, crMidX + 0.11f,
                                       dz, dz + 2.4f, fy + 0.038f, scrTeal);
                    }
                    // Crisp L-shaped illuminated tactical deck corner brackets + central reticle ring
                    for (const float sx : {-1.0f, 1.0f}) {
                        for (const float sz : {-1.0f, 1.0f}) {
                            const float cx0 = crMidX + sx * 12.6f;
                            const float cz0 = crMidZ + sz * 14.8f;
                            const float bx0 = sx > 0.0f ? cx0 - 4.2f : cx0;
                            const float bx1 = sx > 0.0f ? cx0 : cx0 + 4.2f;
                            const float bz0 = sz > 0.0f ? cz0 - 4.2f : cz0;
                            const float bz1 = sz > 0.0f ? cz0 : cz0 + 4.2f;
                            appendBTopQuad(SurfaceKind::Default, bx0, bx1,
                                           cz0 - 0.16f, cz0 + 0.16f, fy + 0.040f, cyanGlow);
                            appendBTopQuad(SurfaceKind::Default, cx0 - 0.16f, cx0 + 0.16f,
                                           bz0, bz1, fy + 0.040f, cyanGlow);
                        }
                    }
                    // Standing operator pad markers right in front of the East Journal Command Station
                    appendBTopQuad(SurfaceKind::Metal, crMaxX - 13.8f, crMaxX - 8.4f,
                                   crMidZ - 5.2f, crMidZ + 5.2f, fy + 0.022f, ColorHex(0x303a48));
                    appendBTopQuad(SurfaceKind::Default, crMaxX - 13.8f, crMaxX - 13.45f,
                                   crMidZ - 5.2f, crMidZ + 5.2f, fy + 0.036f, amberGlow);
                    appendBTopQuad(SurfaceKind::Default, crMaxX - 13.8f, crMaxX - 8.4f,
                                   crMidZ - 5.2f, crMidZ - 4.88f, fy + 0.036f, cyanGlow);
                    appendBTopQuad(SurfaceKind::Default, crMaxX - 13.8f, crMaxX - 8.4f,
                                   crMidZ + 4.88f, crMidZ + 5.2f, fy + 0.036f, cyanGlow);

                    // --- 3. WEST ENTRANCE INTERIOR BULKHEAD & DETAILED MAINFRAME SERVER TOWERS ---
                    // Interior archway reinforcement frame + overhead status header + access terminal
                    addArmoredStrip(Vector3{xMax + 0.52f, fy + 16.95f, crMidZ},
                                    Vector3{0.20f, 0.42f, 18.0f}, cyanGlow, /*axis=*/2, 6);
                    // Entry wall security keypad & status screen beside South jamb
                    appendBBox(SurfaceKind::Metal, Vector3{xMax + 0.55f, fy + 5.4f, cd0 - 3.0f},
                               Vector3{0.65f, 3.2f, 2.2f}, bezelDark);
                    appendBBox(SurfaceKind::Default, Vector3{xMax + 0.90f, fy + 6.1f, cd0 - 3.0f},
                               Vector3{0.08f, 1.15f, 1.55f}, scrTeal);
                    for (int kp = 0; kp < 3; ++kp) {
                        appendBBox(SurfaceKind::Default,
                                   Vector3{xMax + 0.90f, fy + 4.55f + static_cast<float>(kp) * 0.34f, cd0 - 3.0f},
                                   Vector3{0.08f, 0.16f, 1.35f}, kp == 2 ? keyAmber : keyCyan);
                    }
                    // Detailed twin-bay Mainframe Server Rack Towers in West NW & SW corners
                    for (const float szRack : {crMinZ + 11.5f, crMaxZ - 11.5f}) {
                        // Mainframe armored cabinet chassis + beveled base plinth + overhead cooling hood
                        appendBBox(SurfaceKind::Metal, Vector3{xMax + 2.8f, fy + 7.2f, szRack},
                                   Vector3{4.4f, 14.4f, 11.4f}, darkSteel);
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{xMax + 2.8f, fy + 0.45f, szRack},
                                   Vector3{4.8f, 0.9f, 11.8f}, armorTrim);
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{xMax + 2.8f, fy + 14.7f, szRack},
                                   Vector3{4.8f, 0.65f, 11.8f}, ribCol);
                        // Twin vertical copper coolant risers climbing from top of server tower into ceiling
                        for (const float pz : {-3.4f, 3.4f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{xMax + 2.6f, (fy + 15.0f + cy) * 0.5f, szRack + pz},
                                       Vector3{0.42f, cy - (fy + 15.0f), 0.42f}, pipeCopper);
                        }
                        // Two distinct side-by-side server cabinet doors with 6 blade slots + micro-LED clusters
                        for (const float bayOff : {-2.65f, 2.65f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{xMax + 5.02f, fy + 7.4f, szRack + bayOff},
                                       Vector3{0.24f, 12.6f, 4.6f}, bezelDark);
                            for (int blade = 0; blade < 6; ++blade) {
                                const float by = fy + 2.1f + static_cast<float>(blade) * 2.05f;
                                appendBBox(SurfaceKind::FacadeTrim, Vector3{xMax + 5.18f, by, szRack + bayOff},
                                           Vector3{0.18f, 1.45f, 4.1f}, armorTrim);
                                // Recessed vent slot + chrome drawer handle
                                appendBBox(SurfaceKind::Metal, Vector3{xMax + 5.29f, by - 0.15f, szRack + bayOff - 0.45f},
                                           Vector3{0.08f, 0.55f, 2.4f}, bezelDark);
                                // 3 discrete micro status LEDs per blade unit
                                for (int d = 0; d < 3; ++d) {
                                    const Color ledCol = ((blade + d) % 5 == 0)
                                                             ? keyAmber
                                                             : ((blade == 4 && d == 2) ? keyRed : keyGreen);
                                    appendBBox(SurfaceKind::Default,
                                               Vector3{xMax + 5.31f, by + 0.35f, szRack + bayOff + 1.15f + static_cast<float>(d) * 0.32f},
                                               Vector3{0.08f, 0.16f, 0.18f}, ledCol);
                                }
                            }
                        }
                    }

                    // Angled NE & SE Corner Telemetry Relay Pillars behind console desk intersections
                    for (const float cSign : {-1.0f, 1.0f}) {
                        const float cz = (cSign > 0.0f) ? (crMaxZ - 3.6f) : (crMinZ + 3.6f);
                        const float cYaw = (cSign > 0.0f) ? (PI * 0.25f) : (-PI * 0.25f);
                        appendBBox(SurfaceKind::Metal, Vector3{crMaxX - 3.4f, fy + 10.6f, cz},
                                   Vector3{3.2f, 21.2f, 5.2f}, darkSteel, cYaw);
                        appendBBox(SurfaceKind::Metal, Vector3{crMaxX - 4.85f, fy + 10.6f, cz - cSign * 1.45f},
                                   Vector3{0.45f, 5.4f, 4.4f}, bezelDark, cYaw);
                        appendBBox(SurfaceKind::Default, Vector3{crMaxX - 5.05f, fy + 10.6f, cz - cSign * 1.65f},
                                   Vector3{0.10f, 4.4f, 3.6f}, cSign > 0.0f ? scrBgAmber : scrBgTeal, cYaw);
                        for (int ln = -2; ln <= 2; ++ln) {
                            appendBBox(SurfaceKind::Default,
                                       Vector3{crMaxX - 5.12f, fy + 10.6f + static_cast<float>(ln) * 0.72f,
                                               cz - cSign * 1.72f},
                                       Vector3{0.08f, 0.22f, 2.6f - static_cast<float>(std::abs(ln)) * 0.35f},
                                       cSign > 0.0f ? scrAmber : scrTeal, cYaw);
                        }
                    }

                    // --- 4. HELPER LAMBDAS FOR FLUSH TILTED SCREENS & SLOPED CONTROL DECKS ---
                    const float scrTilt = 0.14f;
                    const float scrCos = std::cos(scrTilt);
                    const float scrSin = std::sin(scrTilt);

                    // Flush East-wall screen emitter (faces -X, tilted gently downward by +scrTilt)
                    const auto emitEastScr = [&](const Vector3& baseC, float uZ, float vY, float dOut,
                                                 const Vector3& sz, SurfaceKind sk, Color col) {
                        const Vector3 p{
                            baseC.x - dOut * scrCos - vY * scrSin,
                            baseC.y - dOut * scrSin + vY * scrCos,
                            baseC.z + uZ};
                        appendBBox(sk, p, sz, col, 0.0f, 1.0f, 0.0f, scrTilt);
                    };

                    // Flush North/South-wall screen emitter (faces inward*Z, tilted gently downward)
                    const auto emitSideScr = [&](const Vector3& baseC, float inward,
                                                 float uX, float vY, float dOut,
                                                 const Vector3& sz, SurfaceKind sk, Color col) {
                        const Vector3 p{
                            baseC.x + uX,
                            baseC.y + vY * scrCos - dOut * scrSin,
                            baseC.z + inward * (vY * scrSin + dOut * scrCos)};
                        appendBBox(sk, p, sz, col, 0.0f, 1.0f, inward * scrTilt, 0.0f);
                    };

                    // Detailed armored bezel + corner clamps + top sensor pod + mounting struts for East screen
                    const auto buildEastBezel = [&](const Vector3& c, float mw, float mh, Color bgCol, Color accentCol) {
                        // Rear twin hydraulic mounting struts connecting bezel to recessed alcove wall
                        for (const float su : {-mw * 0.30f, mw * 0.30f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{c.x + 1.05f, c.y, c.z + su},
                                       Vector3{1.8f, 1.05f, 1.05f}, armorTrim);
                        }
                        // Outer armored gunmetal frame + recessed dark screen glass
                        emitEastScr(c, 0.0f, 0.0f, 0.0f, Vector3{0.84f, mh, mw}, SurfaceKind::Metal, bezelDark);
                        emitEastScr(c, 0.0f, 0.0f, 0.44f, Vector3{0.10f, mh - 0.95f, mw - 1.15f},
                                    SurfaceKind::Default, bgCol);
                        // 4 proud corner clamp brackets + subtle inner UI border lines
                        for (const float su : {-1.0f, 1.0f}) {
                            for (const float sv : {-1.0f, 1.0f}) {
                                emitEastScr(c, su * (mw * 0.5f - 0.45f), sv * (mh * 0.5f - 0.35f), 0.46f,
                                            Vector3{0.26f, 0.78f, 0.98f}, SurfaceKind::FacadeTrim, slopeSteel);
                            }
                        }
                        // Top camera / optical sensor pod + tiny status LED
                        emitEastScr(c, 0.0f, mh * 0.5f + 0.20f, 0.25f, Vector3{0.55f, 0.44f, 2.2f},
                                    SurfaceKind::Metal, armorTrim);
                        emitEastScr(c, 0.55f, mh * 0.5f + 0.20f, 0.56f, Vector3{0.10f, 0.14f, 0.18f},
                                    SurfaceKind::Default, keyRed);
                        emitEastScr(c, -0.55f, mh * 0.5f + 0.20f, 0.56f, Vector3{0.10f, 0.14f, 0.18f},
                                    SurfaceKind::Default, keyGreen);
                        // Thin top header & bottom footer UI scan rules
                        emitEastScr(c, 0.0f, mh * 0.40f, 0.54f, Vector3{0.08f, 0.16f, mw - 1.8f},
                                    SurfaceKind::Default, accentCol);
                        emitEastScr(c, 0.0f, -mh * 0.41f, 0.54f, Vector3{0.08f, 0.12f, mw - 1.8f},
                                    SurfaceKind::Default, accentCol);
                    };

                    // Detailed armored bezel + corner clamps + top sensor pod for North/South screen
                    const auto buildSideBezel = [&](const Vector3& c, float inward, float mw, float mh,
                                                    Color bgCol, Color accentCol) {
                        for (const float su : {-mw * 0.30f, mw * 0.30f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{c.x + su, c.y, c.z - inward * 1.05f},
                                       Vector3{1.05f, 1.05f, 1.8f}, armorTrim);
                        }
                        emitSideScr(c, inward, 0.0f, 0.0f, 0.0f, Vector3{mw, mh, 0.84f},
                                    SurfaceKind::Metal, bezelDark);
                        emitSideScr(c, inward, 0.0f, 0.0f, 0.44f, Vector3{mw - 1.15f, mh - 0.95f, 0.10f},
                                    SurfaceKind::Default, bgCol);
                        for (const float su : {-1.0f, 1.0f}) {
                            for (const float sv : {-1.0f, 1.0f}) {
                                emitSideScr(c, inward, su * (mw * 0.5f - 0.45f), sv * (mh * 0.5f - 0.35f), 0.46f,
                                            Vector3{0.98f, 0.78f, 0.26f}, SurfaceKind::FacadeTrim, slopeSteel);
                            }
                        }
                        emitSideScr(c, inward, 0.0f, mh * 0.5f + 0.20f, 0.25f, Vector3{2.0f, 0.42f, 0.52f},
                                    SurfaceKind::Metal, armorTrim);
                        emitSideScr(c, inward, 0.45f, mh * 0.5f + 0.20f, 0.54f, Vector3{0.18f, 0.14f, 0.10f},
                                    SurfaceKind::Default, keyGreen);
                        emitSideScr(c, inward, 0.0f, mh * 0.40f, 0.54f, Vector3{mw - 1.8f, 0.15f, 0.08f},
                                    SurfaceKind::Default, accentCol);
                        emitSideScr(c, inward, 0.0f, -mh * 0.41f, 0.54f, Vector3{mw - 1.8f, 0.11f, 0.08f},
                                    SurfaceKind::Default, accentCol);
                    };

                    // Sloped desk angle (FIXED so the top control surface faces UP & OUT toward the player!)
                    const float deskAngle = 0.42f;
                    const float dCos = std::cos(deskAngle);
                    const float dSin = std::sin(deskAngle);

                    // Flush East sloped control deck emitter:
                    //   uZ along wall, vSlope in [-2.8 (front/room) .. +2.8 (back/wall)], hOut above deck center
                    const auto emitEastDeck = [&](const Vector3& deckC, float uZ, float vSlope, float hOut,
                                                  const Vector3& sz, SurfaceKind sk, Color col) {
                        const Vector3 p{
                            deckC.x + vSlope * dCos - hOut * dSin,
                            deckC.y + vSlope * dSin + hOut * dCos,
                            deckC.z + uZ};
                        appendBBox(sk, p, sz, col, 0.0f, 1.0f, 0.0f, deskAngle);
                    };

                    // Flush North/South sloped control deck emitter
                    const auto emitSideDeck = [&](const Vector3& deckC, float inward,
                                                  float uX, float vSlope, float hOut,
                                                  const Vector3& sz, SurfaceKind sk, Color col) {
                        const Vector3 p{
                            deckC.x + uX,
                            deckC.y + vSlope * dSin + hOut * dCos,
                            deckC.z - inward * (vSlope * dCos - hOut * dSin)};
                        appendBBox(sk, p, sz, col, 0.0f, 1.0f, inward * deskAngle, 0.0f);
                    };

                    // Populate one rich operator workstation bay on the East sloped control desk
                    const auto buildEastConsoleBay = [&](const Vector3& deckC, float zCenter,
                                                         Color primaryCol, Color secondaryCol, int variant) {
                        // Recessed dark workstation bezel frame + metallic side divider strip
                        emitEastDeck(deckC, zCenter, 0.0f, 0.24f, Vector3{4.7f, 0.12f, 9.2f},
                                     SurfaceKind::Metal, bezelDark);
                        // Left: 3-row backlit tactile keyboard matrix (distinct spaced key strips)
                        for (int row = 0; row < 3; ++row) {
                            const float rv = -1.55f + static_cast<float>(row) * 0.62f;
                            for (int seg = 0; seg < 4; ++seg) {
                                const float su = zCenter - 3.65f + static_cast<float>(seg) * 0.96f;
                                const Color kc = (row == 2 && seg == 3) ? keyAmber : primaryCol;
                                emitEastDeck(deckC, su, rv, 0.34f, Vector3{0.34f, 0.12f, 0.72f},
                                             SurfaceKind::Default, kc);
                            }
                        }
                        // Center-upper: inset mini-CRT / touch telemetry display with header & 3 data bars
                        emitEastDeck(deckC, zCenter + 0.55f, 0.75f, 0.32f, Vector3{2.1f, 0.10f, 3.5f},
                                     SurfaceKind::Default,
                                     variant % 2 == 0 ? scrBgCyan : scrBgTeal);
                        emitEastDeck(deckC, zCenter + 0.55f, 1.48f, 0.39f, Vector3{0.18f, 0.08f, 3.0f},
                                     SurfaceKind::Default, primaryCol);
                        for (int mb = -1; mb <= 1; ++mb) {
                            const float bw = 0.65f + static_cast<float>((mb + variant + 3) % 3) * 0.42f;
                            emitEastDeck(deckC, zCenter + 0.55f + static_cast<float>(mb) * 0.95f,
                                         0.45f, 0.39f, Vector3{bw, 0.08f, 0.52f},
                                         SurfaceKind::Default, secondaryCol);
                        }
                        // Center-lower: tactile trackball dome + 2 rotary dial knobs
                        emitEastDeck(deckC, zCenter + 0.25f, -1.25f, 0.36f, Vector3{0.72f, 0.22f, 0.72f},
                                     SurfaceKind::Metal, chromeKnob);
                        for (const float ku : {1.25f, 1.95f}) {
                            emitEastDeck(deckC, zCenter + ku, -1.25f, 0.38f, Vector3{0.38f, 0.26f, 0.38f},
                                         SurfaceKind::FacadeTrim, slopeSteel);
                        }
                        // Right: dual slotted throttle/fader rails + raised metallic slider handles + guarded switches
                        for (int sl = 0; sl < 2; ++sl) {
                            const float su = zCenter + 2.95f + static_cast<float>(sl) * 0.85f;
                            emitEastDeck(deckC, su, 0.25f, 0.31f, Vector3{2.8f, 0.08f, 0.22f},
                                         SurfaceKind::Metal, grateDark);
                            const float handleV = (sl == 0) ? (0.65f - static_cast<float>(variant % 2) * 0.9f)
                                                            : (-0.35f + static_cast<float>(variant % 2) * 0.85f);
                            emitEastDeck(deckC, su, handleV, 0.42f, Vector3{0.34f, 0.24f, 0.56f},
                                         SurfaceKind::Metal, sl == 0 ? chromeKnob : keyAmber);
                        }
                        // Front-right guarded emergency toggle switches (red + green status caps)
                        emitEastDeck(deckC, zCenter + 2.95f, -1.55f, 0.38f, Vector3{0.36f, 0.20f, 0.42f},
                                     SurfaceKind::Default, keyRed);
                        emitEastDeck(deckC, zCenter + 3.75f, -1.55f, 0.38f, Vector3{0.36f, 0.20f, 0.42f},
                                     SurfaceKind::Default, keyGreen);
                    };

                    // Populate one rich operator workstation bay on North/South sloped control desks
                    const auto buildSideConsoleBay = [&](const Vector3& deckC, float inward, float xCenter,
                                                         Color primaryCol, Color secondaryCol, int variant) {
                        emitSideDeck(deckC, inward, xCenter, 0.0f, 0.24f, Vector3{9.0f, 0.12f, 4.7f},
                                     SurfaceKind::Metal, bezelDark);
                        // Left: 3-row backlit keypad matrix
                        for (int row = 0; row < 3; ++row) {
                            const float rv = -1.55f + static_cast<float>(row) * 0.62f;
                            for (int seg = 0; seg < 4; ++seg) {
                                const float su = xCenter - 3.55f + static_cast<float>(seg) * 0.94f;
                                emitSideDeck(deckC, inward, su, rv, 0.34f, Vector3{0.70f, 0.12f, 0.34f},
                                             SurfaceKind::Default, (row == 2 && seg == 3) ? keyAmber : primaryCol);
                            }
                        }
                        // Center-upper: inset mini telemetry screen
                        emitSideDeck(deckC, inward, xCenter + 0.55f, 0.75f, 0.32f, Vector3{3.4f, 0.10f, 2.05f},
                                     SurfaceKind::Default, variant % 2 == 0 ? scrBgTeal : scrBgCyan);
                        emitSideDeck(deckC, inward, xCenter + 0.55f, 1.46f, 0.39f, Vector3{2.9f, 0.08f, 0.18f},
                                     SurfaceKind::Default, primaryCol);
                        for (int mb = -1; mb <= 1; ++mb) {
                            const float bw = 0.62f + static_cast<float>((mb + variant + 3) % 3) * 0.40f;
                            emitSideDeck(deckC, inward, xCenter + 0.55f + static_cast<float>(mb) * 0.92f,
                                         0.42f, 0.39f, Vector3{0.50f, 0.08f, bw},
                                         SurfaceKind::Default, secondaryCol);
                        }
                        // Center-lower: trackball & dials
                        emitSideDeck(deckC, inward, xCenter + 0.35f, -1.25f, 0.36f, Vector3{0.70f, 0.22f, 0.70f},
                                     SurfaceKind::Metal, chromeKnob);
                        emitSideDeck(deckC, inward, xCenter + 1.45f, -1.25f, 0.38f, Vector3{0.38f, 0.26f, 0.38f},
                                     SurfaceKind::FacadeTrim, slopeSteel);
                        // Right: dual fader rails + emergency switches
                        for (int sl = 0; sl < 2; ++sl) {
                            const float su = xCenter + 2.85f + static_cast<float>(sl) * 0.85f;
                            emitSideDeck(deckC, inward, su, 0.25f, 0.31f, Vector3{0.22f, 0.08f, 2.75f},
                                         SurfaceKind::Metal, grateDark);
                            const float handleV = (sl == 0) ? 0.55f : -0.45f;
                            emitSideDeck(deckC, inward, su, handleV, 0.42f, Vector3{0.54f, 0.24f, 0.34f},
                                         SurfaceKind::Metal, sl == 0 ? chromeKnob : keyAmber);
                        }
                        emitSideDeck(deckC, inward, xCenter + 3.25f, -1.55f, 0.38f, Vector3{0.52f, 0.20f, 0.36f},
                                     SurfaceKind::Default, keyRed);
                    };

                    // --- 5. EAST BACK WALL (x = crMaxX): 3 Sloped Recessed Monitor Bays + Full Control Desk ---
                    {
                        const float wallX = crMaxX;
                        // Dark recessed monitor alcove backing plate + horizontal service busbar pipes
                        appendBBox(SurfaceKind::Metal, Vector3{wallX - 0.6f, fy + 10.6f, crMidZ},
                                   Vector3{1.0f, 12.2f, crW - 8.0f}, alcoveDark);
                        for (const float py : {fy + 6.4f, fy + 14.8f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{wallX - 1.25f, py, crMidZ},
                                       Vector3{0.36f, 0.36f, crW - 10.0f}, pipeCopper);
                        }
                        // Sloped upper overhanging wall fascia (angled ~26 deg inward toward ceiling)
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{wallX - 3.6f, fy + 18.6f, crMidZ},
                                   Vector3{2.4f, 9.6f, crW - 2.0f}, slopeSteel, 0.0f, 1.0f, 0.0f, 0.48f);
                        // Coffered structural strake ribs + recessed louver vents along sloped upper overhang
                        for (int r = -3; r <= 3; ++r) {
                            const float rz = crMidZ + static_cast<float>(r) * 10.8f;
                            appendBBox(SurfaceKind::Metal, Vector3{wallX - 4.55f, fy + 18.1f, rz},
                                       Vector3{0.85f, 9.4f, 0.85f}, darkSteel, 0.0f, 1.0f, 0.0f, 0.48f);
                        }
                        // Sloped lower wall soffit connecting control desk back up into recessed wall
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{wallX - 3.4f, fy + 4.9f, crMidZ},
                                   Vector3{2.0f, 3.4f, crW - 4.0f}, slopeSteel, 0.0f, 1.0f, 0.0f, -0.52f);

                        // 4 heavy vertical structural divider ribs with bolted flange caps, conduits & armored EmissivePanel lights
                        for (const float rz : {crMinZ + 4.5f, crMidZ - 13.0f, crMidZ + 13.0f, crMaxZ - 4.5f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{wallX - 3.2f, fy + 11.6f, rz},
                                       Vector3{6.4f, 22.8f, 2.3f}, slopeSteel);
                            appendBBox(SurfaceKind::FacadeTrim, Vector3{wallX - 5.9f, fy + 11.6f, rz},
                                       Vector3{1.15f, 22.4f, 1.55f}, darkSteel);
                            // Side copper + steel conduit risers hugging each rib
                            appendBBox(SurfaceKind::Metal, Vector3{wallX - 4.8f, fy + 11.6f, rz - 1.28f},
                                       Vector3{0.34f, 19.0f, 0.34f}, pipeSteel);
                            appendBBox(SurfaceKind::Metal, Vector3{wallX - 4.8f, fy + 11.6f, rz + 1.28f},
                                       Vector3{0.28f, 19.0f, 0.28f}, pipeCopper);
                            addArmoredStrip(Vector3{wallX - 6.54f, fy + 11.6f, rz},
                                            Vector3{0.20f, 11.6f, 0.40f}, scrCyan, /*axis=*/1, 5);
                        }

                        // Overhead auxiliary status ticker strips tucked below the sloped fascia above each East bay
                        const float monZs[3] = {crMidZ - 24.0f, crMidZ, crMidZ + 24.0f};
                        const float monWs[3] = {18.2f, 22.2f, 18.2f};
                        for (int m = 0; m < 3; ++m) {
                            const Vector3 tc{wallX - 3.35f, fy + 15.65f, monZs[m]};
                            appendBBox(SurfaceKind::Metal, tc, Vector3{0.62f, 1.15f, monWs[m] - 2.0f},
                                       bezelDark, 0.0f, 1.0f, 0.0f, 0.28f);
                            const Color tCol = (m == 0) ? scrTeal : ((m == 1) ? scrCyan : scrAmber);
                            for (int tk = -3; tk <= 3; ++tk) {
                                appendBBox(SurfaceKind::Default,
                                           Vector3{tc.x - 0.34f, tc.y - 0.08f, monZs[m] + static_cast<float>(tk) * 2.15f},
                                           Vector3{0.08f, 0.34f, 1.45f},
                                           (m == 2 && tk == 2) ? scrRed : tCol,
                                           0.0f, 1.0f, 0.0f, 0.28f);
                            }
                        }

                        // --- EAST MONITOR 0 (LEFT / SOUTH-EAST): MECH CHASSIS DIAGNOSTIC SCHEMATIC (Teal) ---
                        {
                            const Vector3 c{wallX - 2.25f, fy + 10.55f, monZs[0]};
                            const float mw = monWs[0], mh = 7.6f;
                            buildEastBezel(c, mw, mh, scrBgTeal, scrTeal);
                            // Vertical center pane divider
                            emitEastScr(c, 0.4f, 0.0f, 0.54f, Vector3{0.08f, mh - 1.9f, 0.12f},
                                        SurfaceKind::Default, scrTeal);
                            // Left pane: stylized bipedal mech schematic (head, torso, reactor core, arms, legs)
                            const float mechU = -4.2f;
                            emitEastScr(c, mechU, 2.05f, 0.56f, Vector3{0.08f, 0.72f, 1.05f}, SurfaceKind::Default, scrCyan);
                            emitEastScr(c, mechU, 0.75f, 0.56f, Vector3{0.08f, 1.65f, 2.15f}, SurfaceKind::Default, scrTeal);
                            emitEastScr(c, mechU, 0.85f, 0.60f, Vector3{0.08f, 0.55f, 0.65f}, SurfaceKind::Default, keyCyan);
                            // Left & right arms (one amber-damaged diagnostic highlight!)
                            emitEastScr(c, mechU - 1.75f, 0.65f, 0.56f, Vector3{0.08f, 1.85f, 0.68f}, SurfaceKind::Default, scrTeal);
                            emitEastScr(c, mechU + 1.75f, 0.65f, 0.56f, Vector3{0.08f, 1.85f, 0.68f}, SurfaceKind::Default, scrAmber);
                            // Pelvis & dual armored legs
                            emitEastScr(c, mechU, -0.35f, 0.56f, Vector3{0.08f, 0.42f, 1.65f}, SurfaceKind::Default, scrTeal);
                            emitEastScr(c, mechU - 0.78f, -1.55f, 0.56f, Vector3{0.08f, 1.85f, 0.68f}, SurfaceKind::Default, scrTeal);
                            emitEastScr(c, mechU + 0.78f, -1.55f, 0.56f, Vector3{0.08f, 1.85f, 0.68f}, SurfaceKind::Default, scrTeal);
                            // Framing corner ticks around mech schematic
                            emitEastScr(c, mechU, -2.65f, 0.56f, Vector3{0.08f, 0.14f, 5.2f}, SurfaceKind::Default, scrCyan);
                            // Right pane: 6 staggered diagnostic telemetry text/gauge bars + 4 memory cells (1 corrupted red!)
                            for (int row = 0; row < 6; ++row) {
                                const float vy = 2.05f - static_cast<float>(row) * 0.62f;
                                const float len = 3.2f + static_cast<float>((row * 7 + 2) % 4) * 0.85f;
                                emitEastScr(c, 1.3f + len * 0.5f, vy, 0.56f,
                                            Vector3{0.08f, 0.24f, len}, SurfaceKind::Default,
                                            (row == 2) ? scrAmber : scrTeal);
                            }
                            for (int mc = 0; mc < 4; ++mc) {
                                emitEastScr(c, 2.2f + static_cast<float>(mc) * 1.45f, -2.05f, 0.56f,
                                            Vector3{0.08f, 0.72f, 1.05f}, SurfaceKind::Default,
                                            (mc == 2) ? scrRed : ((mc == 3) ? scrAmber : keyGreen));
                            }
                        }

                        // --- EAST MONITOR 1 (CENTER PRIMARY): CITY TACTICAL RADAR & SECTOR MAP (Cyan) ---
                        {
                            const Vector3 c{wallX - 2.25f, fy + 10.65f, monZs[1]};
                            const float mw = monWs[1], mh = 8.8f;
                            buildEastBezel(c, mw, mh, scrBgCyan, scrCyan);
                            // Twin vertical sidebar dividers (left telemetry | center radar | right diagnostics)
                            emitEastScr(c, -5.6f, 0.0f, 0.54f, Vector3{0.08f, mh - 2.0f, 0.12f}, SurfaceKind::Default, scrCyan);
                            emitEastScr(c,  5.6f, 0.0f, 0.54f, Vector3{0.08f, mh - 2.0f, 0.12f}, SurfaceKind::Default, scrCyan);
                            // Center tactical radar: fine crosshair axes + concentric rectangular/octagonal rings
                            emitEastScr(c, 0.0f, 0.0f, 0.54f, Vector3{0.08f, 0.10f, 9.8f}, SurfaceKind::Default, scrTeal);
                            emitEastScr(c, 0.0f, 0.0f, 0.54f, Vector3{0.08f, 5.8f, 0.10f}, SurfaceKind::Default, scrTeal);
                            for (const float rad : {1.75f, 3.35f}) {
                                const float wSpan = rad * 2.2f;
                                const float hSpan = rad * 1.48f;
                                emitEastScr(c, 0.0f,  hSpan * 0.5f, 0.55f, Vector3{0.08f, 0.10f, wSpan}, SurfaceKind::Default, scrCyan);
                                emitEastScr(c, 0.0f, -hSpan * 0.5f, 0.55f, Vector3{0.08f, 0.10f, wSpan}, SurfaceKind::Default, scrCyan);
                                emitEastScr(c,  wSpan * 0.5f, 0.0f, 0.55f, Vector3{0.08f, hSpan, 0.10f}, SurfaceKind::Default, scrCyan);
                                emitEastScr(c, -wSpan * 0.5f, 0.0f, 0.55f, Vector3{0.08f, hSpan, 0.10f}, SurfaceKind::Default, scrCyan);
                            }
                            // Central base core blip + 6 scattered hostile/patrol radar contacts
                            emitEastScr(c, 0.0f, 0.0f, 0.58f, Vector3{0.08f, 0.48f, 0.48f}, SurfaceKind::Default, keyCyan);
                            const float blips[6][3] = {
                                {-3.4f,  1.65f, 1.0f}, {-2.1f, -1.85f, 1.0f}, {2.9f,  1.95f, 1.0f},
                                { 3.8f, -1.25f, 0.0f}, {-1.2f,  2.25f, 0.0f}, {1.6f, -2.10f, 0.0f}};
                            for (int bi = 0; bi < 6; ++bi) {
                                emitEastScr(c, blips[bi][0], blips[bi][1], 0.58f,
                                            Vector3{0.08f, 0.36f, 0.36f}, SurfaceKind::Default,
                                            blips[bi][2] > 0.5f ? scrRed : scrAmber);
                            }
                            // Left telemetry sidebar: 6 fine signal bars + stepped header badges
                            for (int lv = 0; lv < 6; ++lv) {
                                const float vy = 2.45f - static_cast<float>(lv) * 0.92f;
                                const float len = 1.6f + static_cast<float>((lv * 5 + 1) % 4) * 0.58f;
                                emitEastScr(c, -9.6f + len * 0.5f, vy, 0.56f,
                                            Vector3{0.08f, 0.34f, len}, SurfaceKind::Default,
                                            lv == 1 ? scrAmber : scrCyan);
                            }
                            // Right diagnostics sidebar: 3x4 subsystem status matrix + power gauge bar
                            for (int ry = 0; ry < 4; ++ry) {
                                for (int rx = 0; rx < 3; ++rx) {
                                    const Color mc = (ry == 1 && rx == 2) ? scrRed
                                                   : ((ry + rx) % 3 == 0 ? scrAmber : keyGreen);
                                    emitEastScr(c, 6.65f + static_cast<float>(rx) * 1.15f,
                                                2.2f - static_cast<float>(ry) * 0.95f, 0.56f,
                                                Vector3{0.08f, 0.52f, 0.78f}, SurfaceKind::Default, mc);
                                }
                            }
                            emitEastScr(c, 7.8f, -2.25f, 0.56f, Vector3{0.08f, 0.42f, 3.3f}, SurfaceKind::Default, scrCyan);
                        }

                        // --- EAST MONITOR 2 (RIGHT / NORTH-EAST): POWER GRID & TELEMETRY MATRIX (Amber) ---
                        {
                            const Vector3 c{wallX - 2.25f, fy + 10.55f, monZs[2]};
                            const float mw = monWs[2], mh = 7.6f;
                            buildEastBezel(c, mw, mh, scrBgAmber, scrAmber);
                            // Top half: 10-column crisp spectrum / reactor load equalizer with peak ticks
                            static constexpr float kEqH[10] = {1.1f, 2.2f, 1.7f, 2.6f, 2.1f, 2.9f, 1.5f, 2.4f, 1.9f, 1.3f};
                            for (int e = 0; e < 10; ++e) {
                                const float eu = -6.75f + static_cast<float>(e) * 1.5f;
                                const float eh = kEqH[e];
                                emitEastScr(c, eu, 0.15f + eh * 0.5f, 0.56f,
                                            Vector3{0.08f, eh, 0.88f}, SurfaceKind::Default,
                                            e == 5 ? scrRed : scrAmber);
                                emitEastScr(c, eu, 0.35f + eh, 0.57f,
                                            Vector3{0.08f, 0.16f, 0.88f}, SurfaceKind::Default, keyCyan);
                            }
                            // Horizontal mid divider
                            emitEastScr(c, 0.0f, -0.15f, 0.54f, Vector3{0.08f, 0.10f, mw - 2.0f},
                                        SurfaceKind::Default, scrAmber);
                            // Bottom-left: 3x4 relay node status matrix
                            for (int ry = 0; ry < 3; ++ry) {
                                for (int rx = 0; rx < 4; ++rx) {
                                    const Color nc = (ry == 0 && rx == 3) ? scrRed
                                                   : ((ry + rx) % 2 == 0 ? scrAmber : keyGreen);
                                    emitEastScr(c, -6.5f + static_cast<float>(rx) * 1.45f,
                                                -0.85f - static_cast<float>(ry) * 0.78f, 0.56f,
                                                Vector3{0.08f, 0.44f, 1.02f}, SurfaceKind::Default, nc);
                                }
                            }
                            // Bottom-right: 3 horizontal thermal/load progress bars
                            for (int pb = 0; pb < 3; ++pb) {
                                const float py = -0.85f - static_cast<float>(pb) * 0.78f;
                                const float pLen = 5.4f - static_cast<float>(pb) * 1.05f;
                                emitEastScr(c, 1.2f + pLen * 0.5f, py, 0.56f,
                                            Vector3{0.08f, 0.34f, pLen}, SurfaceKind::Default,
                                            pb == 0 ? scrAmber : scrCyan);
                            }
                        }

                        // --- CONTINUOUS DETAILED SLOPED BOTTOM CONTROL PANEL DESK (EAST WALL) ---
                        // Recessed lower desk carcass + heavy vertical bulkhead knee-well dividers + vents + foot-rail
                        appendBBox(SurfaceKind::Metal, Vector3{wallX - 3.65f, fy + 1.55f, crMidZ},
                                   Vector3{6.5f, 3.1f, crW - 8.6f}, consoleBody);
                        for (int bh = 0; bh < 7; ++bh) {
                            const float bhz = crMinZ + 6.0f + static_cast<float>(bh) * 11.3f;
                            appendBBox(SurfaceKind::FacadeTrim, Vector3{wallX - 4.25f, fy + 1.55f, bhz},
                                       Vector3{7.4f, 3.18f, 0.72f}, armorTrim);
                        }
                        // Dark recessed ventilation louver strips + brushed steel foot kick-rail along desk front
                        for (int vn = 0; vn < 6; ++vn) {
                            const float vnz = crMinZ + 11.65f + static_cast<float>(vn) * 11.3f;
                            appendBBox(SurfaceKind::Metal, Vector3{wallX - 6.96f, fy + 1.25f, vnz},
                                       Vector3{0.18f, 1.35f, 8.4f}, bezelDark);
                        }
                        appendBBox(SurfaceKind::Metal, Vector3{wallX - 7.45f, fy + 0.42f, crMidZ},
                                   Vector3{0.26f, 0.26f, crW - 9.4f}, pipeSteel);
                        // Front armored wrist-bolster rail + segmented under-lip armored cyan light bar
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{wallX - 7.62f, fy + 2.48f, crMidZ},
                                   Vector3{0.62f, 0.48f, crW - 8.8f}, slopeSteel);
                        addArmoredStrip(Vector3{wallX - 7.12f, fy + 2.05f, crMidZ},
                                        Vector3{0.18f, 0.24f, crW - 11.0f}, keyCyan, /*axis=*/2, 10);

                        // Sloped Top Control Surface (FIXED angle +deskAngle so it faces UP & WEST toward operator!)
                        const Vector3 eastDeckC{wallX - 4.75f, fy + 3.70f, crMidZ};
                        appendBBox(SurfaceKind::Metal, eastDeckC,
                                   Vector3{6.0f, 0.42f, crW - 9.0f}, consoleTop,
                                   0.0f, 1.0f, 0.0f, deskAngle);

                        // 4 flanking detailed operator workstation bays (2 South + 2 North of center Journal Station)
                        buildEastConsoleBay(eastDeckC, -25.5f, keyGreen, keyCyan, 0);
                        buildEastConsoleBay(eastDeckC, -13.5f, keyCyan, keyAmber, 1);
                        buildEastConsoleBay(eastDeckC,  13.5f, keyCyan, keyGreen, 2);
                        buildEastConsoleBay(eastDeckC,  25.5f, keyAmber, keyCyan, 3);

                        // HEROIC CENTER JOURNAL COMMAND STATION (at commandConsolePos, z = crMidZ)
                        // Recessed centerpiece console deck + illuminated command keyboard + biometric data jack
                        emitEastDeck(eastDeckC, 0.0f, 0.0f, 0.26f, Vector3{5.0f, 0.16f, 11.4f},
                                     SurfaceKind::Metal, bezelDark);
                        for (int kr = 0; kr < 3; ++kr) {
                            const float rv = -1.65f + static_cast<float>(kr) * 0.56f;
                            for (int ks = -2; ks <= 2; ++ks) {
                                emitEastDeck(eastDeckC, static_cast<float>(ks) * 0.92f, rv, 0.38f,
                                             Vector3{0.32f, 0.12f, 0.72f}, SurfaceKind::Default,
                                             (kr == 2 && ks == 0) ? keyAmber : keyCyan);
                            }
                        }
                        // Twin master override throttle levers flanking the Journal keyboard + glowing neural data port
                        for (const float lu : {-3.6f, 3.6f}) {
                            emitEastDeck(eastDeckC, lu, -0.45f, 0.34f, Vector3{2.4f, 0.10f, 0.30f},
                                         SurfaceKind::Metal, grateDark);
                            emitEastDeck(eastDeckC, lu, 0.25f, 0.48f, Vector3{0.42f, 0.34f, 0.72f},
                                         SurfaceKind::Metal, chromeKnob);
                        }
                        emitEastDeck(eastDeckC, 4.65f, -1.25f, 0.38f, Vector3{0.82f, 0.18f, 0.82f},
                                     SurfaceKind::Default, keyCyan);
                        // Raised Triple-Screen Journal Command Hood (center main terminal + 2 inward-angled wings)
                        appendBBox(SurfaceKind::Metal, Vector3{wallX - 4.35f, fy + 4.95f, crMidZ},
                                   Vector3{1.8f, 2.0f, 7.6f}, bezelDark);
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{wallX - 4.55f, fy + 6.08f, crMidZ},
                                   Vector3{2.35f, 0.26f, 8.2f}, slopeSteel);
                        appendBBox(SurfaceKind::Default, Vector3{wallX - 5.28f, fy + 5.05f, crMidZ},
                                   Vector3{0.10f, 1.48f, 6.6f}, scrBgCyan);
                        appendBBox(SurfaceKind::Default, Vector3{wallX - 5.36f, fy + 5.56f, crMidZ},
                                   Vector3{0.08f, 0.18f, 5.9f}, keyCyan);
                        for (int jl = 0; jl < 3; ++jl) {
                            appendBBox(SurfaceKind::Default,
                                       Vector3{wallX - 5.36f, fy + 5.10f - static_cast<float>(jl) * 0.30f,
                                               crMidZ - 0.55f},
                                       Vector3{0.08f, 0.12f, 4.4f - static_cast<float>(jl) * 0.85f},
                                       jl == 0 ? keyCyan : scrTeal);
                        }
                        // Angled left & right auxiliary Journal wing displays
                        for (const float ws : {-1.0f, 1.0f}) {
                            const float wyaw = ws * 0.38f;
                            const Vector3 wc{wallX - 4.95f, fy + 4.88f, crMidZ + ws * 5.05f};
                            appendBBox(SurfaceKind::Metal, wc, Vector3{0.85f, 1.72f, 3.2f}, bezelDark, wyaw);
                            appendBBox(SurfaceKind::Default,
                                       Vector3{wc.x - 0.44f * std::cos(wyaw), wc.y, wc.z + 0.44f * std::sin(wyaw)},
                                       Vector3{0.08f, 1.24f, 2.55f},
                                       ws < 0.0f ? scrBgTeal : scrBgAmber, wyaw);
                            appendBBox(SurfaceKind::Default,
                                       Vector3{wc.x - 0.50f * std::cos(wyaw), wc.y + 0.32f, wc.z + 0.50f * std::sin(wyaw)},
                                       Vector3{0.08f, 0.16f, 2.1f},
                                       ws < 0.0f ? scrTeal : scrAmber, wyaw);
                        }
                    }

                    // --- 6. NORTH (z = crMaxZ) & SOUTH (z = crMinZ) SLOPED RECESSED MONITOR WALLS ---
                    for (const float side : {-1.0f, 1.0f}) {
                        const float wz = (side > 0.0f) ? crMaxZ : crMinZ;
                        const float inward = -side;  // +1 from South wall, -1 from North wall
                        const float spanX = crD - 14.0f;
                        const float midX = xMax + 7.0f + spanX * 0.5f;

                        // Recessed alcove backing plate + horizontal coolant/data busbars
                        appendBBox(SurfaceKind::Metal, Vector3{midX, fy + 10.6f, wz + inward * 0.6f},
                                   Vector3{spanX, 12.2f, 1.0f}, alcoveDark);
                        for (const float py : {fy + 6.4f, fy + 14.8f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{midX, py, wz + inward * 1.25f},
                                       Vector3{spanX - 2.0f, 0.34f, 0.34f}, pipeSteel);
                        }
                        // Sloped upper overhanging fascia + coffered structural strake ribs
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{midX, fy + 18.6f, wz + inward * 3.6f},
                                   Vector3{spanX + 4.0f, 9.6f, 2.4f}, slopeSteel,
                                   0.0f, 1.0f, inward * 0.48f, 0.0f);
                        for (int r = -2; r <= 2; ++r) {
                            appendBBox(SurfaceKind::Metal,
                                       Vector3{midX + static_cast<float>(r) * 11.4f, fy + 18.1f, wz + inward * 4.55f},
                                       Vector3{0.85f, 9.4f, 0.85f}, darkSteel,
                                       0.0f, 1.0f, inward * 0.48f, 0.0f);
                        }
                        // Sloped lower wall soffit
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{midX, fy + 4.9f, wz + inward * 3.4f},
                                   Vector3{spanX + 2.0f, 3.4f, 2.0f}, slopeSteel,
                                   0.0f, 1.0f, -inward * 0.52f, 0.0f);
                        // 3 heavy vertical divider ribs with flange caps & armored EmissivePanel lights
                        for (const float rxRib : {xMax + 8.5f, midX, crMaxX - 9.5f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{rxRib, fy + 11.6f, wz + inward * 3.2f},
                                       Vector3{2.3f, 22.8f, 6.4f}, slopeSteel);
                            appendBBox(SurfaceKind::FacadeTrim, Vector3{rxRib, fy + 11.6f, wz + inward * 5.9f},
                                       Vector3{1.55f, 22.4f, 1.15f}, darkSteel);
                            addArmoredStrip(Vector3{rxRib, fy + 11.6f, wz + inward * 6.54f},
                                            Vector3{0.40f, 11.6f, 0.20f}, scrTeal, /*axis=*/1, 5);
                        }

                        // 2 Distinct High-Detail Tactical Monitors per side wall (4 unique displays total!)
                        for (int m = 0; m < 2; ++m) {
                            const float mx = (m == 0) ? (xMax + 20.5f) : (xMax + 43.0f);
                            const float mw = 17.6f;
                            const float mh = 7.4f;
                            const Vector3 sc{mx, fy + 10.55f, wz + inward * 2.25f};
                            const int screenKind = (side < 0.0f ? 0 : 2) + m;

                            if (screenKind == 0) {
                                // SOUTH-WEST: 2x2 Quad Surveillance Camera Feeds
                                buildSideBezel(sc, inward, mw, mh, scrBgTeal, scrTeal);
                                emitSideScr(sc, inward, 0.0f, 0.0f, 0.55f, Vector3{0.14f, mh - 1.9f, 0.08f},
                                            SurfaceKind::Default, scrTeal);
                                emitSideScr(sc, inward, 0.0f, 0.0f, 0.55f, Vector3{mw - 2.0f, 0.14f, 0.08f},
                                            SurfaceKind::Default, scrTeal);
                                for (const float qx : {-4.0f, 4.0f}) {
                                    for (const float qy : {-1.45f, 1.35f}) {
                                        // Stylized corridor/building horizon line + red REC dot per camera feed
                                        emitSideScr(sc, inward, qx, qy - 0.35f, 0.56f, Vector3{6.4f, 0.10f, 0.08f},
                                                    SurfaceKind::Default, scrCyan);
                                        emitSideScr(sc, inward, qx - 1.1f, qy + 0.15f, 0.56f, Vector3{1.8f, 0.95f, 0.08f},
                                                    SurfaceKind::Default, scrTeal);
                                        emitSideScr(sc, inward, qx + 1.3f, qy + 0.05f, 0.56f, Vector3{1.4f, 0.72f, 0.08f},
                                                    SurfaceKind::Default, scrTeal);
                                        emitSideScr(sc, inward, qx + 2.85f, qy + 0.85f, 0.57f, Vector3{0.28f, 0.28f, 0.08f},
                                                    SurfaceKind::Default, scrRed);
                                    }
                                }
                            } else if (screenKind == 1) {
                                // SOUTH-EAST: Network Bus & Node Topology Diagram
                                buildSideBezel(sc, inward, mw, mh, scrBgCyan, scrCyan);
                                // Horizontal backbone bus + 6 connected server node blocks
                                emitSideScr(sc, inward, -1.2f, 0.0f, 0.55f, Vector3{11.5f, 0.14f, 0.08f},
                                            SurfaceKind::Default, scrCyan);
                                for (int n = -2; n <= 2; ++n) {
                                    const float nx = -1.2f + static_cast<float>(n) * 2.55f;
                                    const float ny = (n % 2 == 0) ? 1.45f : -1.45f;
                                    emitSideScr(sc, inward, nx, ny * 0.5f, 0.55f, Vector3{0.12f, std::fabs(ny), 0.08f},
                                                SurfaceKind::Default, scrTeal);
                                    emitSideScr(sc, inward, nx, ny, 0.57f, Vector3{1.55f, 1.05f, 0.08f},
                                                SurfaceKind::Default, (n == 1) ? scrAmber : scrCyan);
                                }
                                // Right side packet log lines
                                for (int ln = 0; ln < 5; ++ln) {
                                    emitSideScr(sc, inward, 6.25f, 1.85f - static_cast<float>(ln) * 0.88f, 0.56f,
                                                Vector3{2.4f - static_cast<float>(ln % 2) * 0.65f, 0.24f, 0.08f},
                                                SurfaceKind::Default, ln == 2 ? scrAmber : keyGreen);
                                }
                            } else if (screenKind == 2) {
                                // NORTH-WEST: Oscilloscope Waveform & Signal Analyzer
                                buildSideBezel(sc, inward, mw, mh, scrBgCyan, scrCyan);
                                // Zero-axis & grid reference lines
                                emitSideScr(sc, inward, -1.6f, 0.0f, 0.54f, Vector3{11.8f, 0.10f, 0.08f},
                                            SurfaceKind::Default, scrTeal);
                                static constexpr float kWaveY[10] = {0.2f, 1.5f, 2.2f, 0.6f, -1.4f, -2.1f, -0.5f, 1.7f, 1.2f, -0.8f};
                                for (int w = 0; w < 10; ++w) {
                                    const float wx = -6.8f + static_cast<float>(w) * 1.15f;
                                    emitSideScr(sc, inward, wx, kWaveY[w] * 0.5f, 0.56f,
                                                Vector3{0.22f, std::fabs(kWaveY[w]) + 0.15f, 0.08f},
                                                SurfaceKind::Default, scrCyan);
                                    emitSideScr(sc, inward, wx, kWaveY[w], 0.58f,
                                                Vector3{0.58f, 0.24f, 0.08f}, SurfaceKind::Default, keyCyan);
                                }
                                // Dual right-hand vertical VU/dB meters
                                emitSideScr(sc, inward, 5.6f, -0.35f, 0.56f, Vector3{0.75f, 3.8f, 0.08f},
                                            SurfaceKind::Default, keyGreen);
                                emitSideScr(sc, inward, 6.8f, -0.65f, 0.56f, Vector3{0.75f, 3.1f, 0.08f},
                                            SurfaceKind::Default, scrAmber);
                            } else {
                                // NORTH-EAST: Reactor Core & Perimeter Defense Status
                                buildSideBezel(sc, inward, mw, mh, scrBgTeal, scrTeal);
                                const float cxOff = -3.4f;
                                for (const float rr : {1.25f, 2.45f}) {
                                    emitSideScr(sc, inward, cxOff,  rr, 0.56f, Vector3{rr * 2.1f, 0.16f, 0.08f}, SurfaceKind::Default, scrTeal);
                                    emitSideScr(sc, inward, cxOff, -rr, 0.56f, Vector3{rr * 2.1f, 0.16f, 0.08f}, SurfaceKind::Default, scrTeal);
                                    emitSideScr(sc, inward, cxOff + rr * 1.05f, 0.0f, 0.56f, Vector3{0.16f, rr * 2.0f, 0.08f}, SurfaceKind::Default, scrTeal);
                                    emitSideScr(sc, inward, cxOff - rr * 1.05f, 0.0f, 0.56f, Vector3{0.16f, rr * 2.0f, 0.08f}, SurfaceKind::Default, scrTeal);
                                }
                                emitSideScr(sc, inward, cxOff, 0.0f, 0.58f, Vector3{1.15f, 1.15f, 0.08f}, SurfaceKind::Default, keyCyan);
                                // Right thermal columns & alert badges
                                for (int tc = 0; tc < 4; ++tc) {
                                    const float th = 1.6f + static_cast<float>((tc * 3 + 1) % 4) * 0.72f;
                                    emitSideScr(sc, inward, 2.2f + static_cast<float>(tc) * 1.45f, -2.1f + th * 0.5f, 0.56f,
                                                Vector3{0.82f, th, 0.08f}, SurfaceKind::Default,
                                                tc == 2 ? scrAmber : scrCyan);
                                }
                                emitSideScr(sc, inward, 4.4f, 1.95f, 0.56f, Vector3{5.4f, 0.42f, 0.08f},
                                            SurfaceKind::Default, keyGreen);
                            }
                        }

                        // --- CONTINUOUS DETAILED SLOPED BOTTOM CONTROL PANEL DESK (NORTH & SOUTH WALLS) ---
                        appendBBox(SurfaceKind::Metal, Vector3{midX, fy + 1.55f, wz + inward * 3.65f},
                                   Vector3{spanX, 3.1f, 6.5f}, consoleBody);
                        for (int bh = 0; bh < 5; ++bh) {
                            const float bhx = xMax + 8.5f + static_cast<float>(bh) * 11.6f;
                            appendBBox(SurfaceKind::FacadeTrim, Vector3{bhx, fy + 1.55f, wz + inward * 4.25f},
                                       Vector3{0.72f, 3.18f, 7.4f}, armorTrim);
                        }
                        for (int vn = 0; vn < 4; ++vn) {
                            const float vnx = xMax + 14.3f + static_cast<float>(vn) * 11.6f;
                            appendBBox(SurfaceKind::Metal, Vector3{vnx, fy + 1.25f, wz + inward * 6.96f},
                                       Vector3{8.6f, 1.35f, 0.18f}, bezelDark);
                        }
                        appendBBox(SurfaceKind::Metal, Vector3{midX, fy + 0.42f, wz + inward * 7.45f},
                                   Vector3{spanX - 1.2f, 0.26f, 0.26f}, pipeSteel);
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{midX, fy + 2.48f, wz + inward * 7.62f},
                                   Vector3{spanX - 0.8f, 0.48f, 0.62f}, slopeSteel);
                        addArmoredStrip(Vector3{midX, fy + 2.05f, wz + inward * 7.12f},
                                        Vector3{spanX - 2.4f, 0.24f, 0.18f}, keyGreen, /*axis=*/0, 8);

                        // Sloped Top Control Surface (FIXED angle +inward*deskAngle so it faces UP & INWARD!)
                        const Vector3 sideDeckC{midX, fy + 3.70f, wz + inward * 4.75f};
                        appendBBox(SurfaceKind::Metal, sideDeckC,
                                   Vector3{spanX - 0.6f, 0.42f, 6.0f}, consoleTop,
                                   0.0f, 1.0f, inward * deskAngle, 0.0f);
                        for (int k = 0; k < 4; ++k) {
                            const float kx = -17.4f + static_cast<float>(k) * 11.6f;
                            buildSideConsoleBay(sideDeckC, inward, kx,
                                                (k % 2 == 0) ? keyCyan : keyGreen,
                                                (k % 2 == 0) ? keyAmber : keyCyan,
                                                k + (side > 0.0f ? 2 : 0));
                        }
                    }
                }

                // =============================================================
                // SOUTH-EAST ALLIED MEDIUM ROBOT CONSTRUCTION ROOM
                // (Spacious Chamber Housing an Empty Medium Robot Building)
                // =============================================================
                if (basement_.hasMediumFactorySideRoom) {
                    const float mrMaxX = basement_.mediumRoomMaxX;
                    const float mrMinZ = basement_.mediumRoomMinZ;
                    const float mrMaxZ = basement_.mediumRoomMaxZ;
                    const float mrD = mrMaxX - xMax;
                    const float mrW = mrMaxZ - mrMinZ;
                    const float mrMidX = (xMax + mrMaxX) * 0.5f;
                    const float mrMidZ = (mrMinZ + mrMaxZ) * 0.5f;
                    const float md0 = basement_.mediumDoorCenterZ - basement_.mediumDoorHalfW;
                    const float md1 = basement_.mediumDoorCenterZ + basement_.mediumDoorHalfW;

                    // Excavated Chamber floor (IndustrialFloor), ceiling, armored walls, heavy trusses, & framed lane.
                    appendBTopQuad(SurfaceKind::IndustrialFloor, xMax, mrMaxX, mrMinZ, mrMaxZ, fy, floorCol);
                    appendBBottomQuad(SurfaceKind::Concrete, xMax, mrMaxX, mrMinZ, mrMaxZ, cy, ceilCol);
                    appendBBox(SurfaceKind::IndustrialWall, Vector3{mrMidX, wallMidY, mrMinZ - 0.6f},
                               Vector3{mrD + 1.2f, totalWallH, 1.2f}, wallCol);
                    appendBBox(SurfaceKind::IndustrialWall, Vector3{mrMidX, wallMidY, mrMaxZ + 0.6f},
                               Vector3{mrD + 1.2f, totalWallH, 1.2f}, wallCol);
                    appendBBox(SurfaceKind::IndustrialWall, Vector3{mrMaxX + 0.6f, wallMidY, mrMidZ},
                               Vector3{1.2f, totalWallH, mrW + 2.4f}, wallCol);
                    addWallUtilityRunX(mrMinZ, +1.0f, xMax + 2.0f, mrMaxX - 2.0f);
                    addWallUtilityRunX(mrMaxZ, -1.0f, xMax + 2.0f, mrMaxX - 2.0f);
                    for (const float tx : {xMax + 18.0f, xMax + 40.0f, xMax + 62.0f}) {
                        appendBBox(SurfaceKind::Metal, Vector3{tx, cy - 0.55f, mrMidZ},
                                   Vector3{1.6f, 1.1f, mrW}, ribCol);
                    }
                    addFramedLaneX(xMax - 2.0f, basement_.mediumFactoryPos.x - 14.5f,
                                   md0 + 1.5f, md1 - 1.5f, greenGlow);

                    // --- Empty Allied Medium Robot Construction Building (centered at mediumFactoryPos) ---
                    const float mx = basement_.mediumFactoryPos.x;  // 146
                    const float mz = basement_.mediumFactoryPos.z;  // -92
                    const Color bldHull  = ColorHex(0x36424e);
                    const Color bldArmor = ColorHex(0x4c5a6a);
                    const Color bldTrim  = ColorHex(0x6e7d8e);
                    const Color bldDark  = ColorHex(0x242c36);
                    const Color allyGlow = Color{70, 234, 152, 0};   // allied emerald-green emissive
                    const Color cyanGlow = Color{56, 220, 255, 0};   // diagnostic cyan emissive
                    const Color ambGlow  = Color{246, 174, 58, 0};   // industrial amber emissive
                    const float bldH = 19.6f;

                    // 1. Oversized Empty Medium-Class Assembly Floor Cradle Pad (flush at floorY)
                    appendBTopQuad(SurfaceKind::Metal, mx - 14.0f, mx + 14.0f,
                                   mz - 14.0f, mz + 14.0f, fy + 0.04f, bldDark);
                    appendBTopQuad(SurfaceKind::Metal, mx - 11.0f, mx + 11.0f,
                                   mz - 11.0f, mz + 11.0f, fy + 0.06f, bldHull);
                    appendBTopQuad(SurfaceKind::EmissivePanel, mx - 13.5f, mx - 12.6f,
                                   mz - 13.2f, mz + 13.2f, fy + 0.08f, ambGlow);
                    appendBTopQuad(SurfaceKind::EmissivePanel, mx + 12.6f, mx + 13.5f,
                                   mz - 13.2f, mz + 13.2f, fy + 0.08f, ambGlow);
                    appendBTopQuad(SurfaceKind::EmissivePanel, mx - 12.0f, mx + 12.0f,
                                   mz - 12.4f, mz - 11.6f, fy + 0.08f, allyGlow);
                    appendBTopQuad(SurfaceKind::EmissivePanel, mx - 12.0f, mx + 12.0f,
                                   mz + 11.6f, mz + 12.4f, fy + 0.08f, allyGlow);
                    for (const float sx : {-5.5f, 5.5f}) {
                        for (const float sz : {-6.5f, 6.5f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{mx + sx, fy + 0.45f, mz + sz},
                                       Vector3{2.4f, 0.9f, 2.4f}, bldTrim);
                        }
                    }

                    // 2. Self-Contained Medium Robot Construction Building Structure
                    for (const float side : {-1.0f, 1.0f}) {
                        const float wz = mz + side * 27.0f;
                        appendBBox(SurfaceKind::IndustrialWall, Vector3{mx + 2.0f, fy + bldH * 0.5f, wz},
                                   Vector3{52.0f, bldH, 4.4f}, bldHull);
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{mx + 2.0f, fy + bldH + 0.6f, wz},
                                   Vector3{53.6f, 1.4f, 5.4f}, bldTrim, 0.0f, 0.90f);
                        for (const float px : {mx - 22.0f, mx - 8.0f, mx + 6.0f, mx + 20.0f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{px, fy + bldH * 0.5f, wz},
                                       Vector3{2.8f, bldH, 6.0f}, bldArmor);
                        }
                        const float innerFaceZ = wz - side * 2.3f;
                        addArmoredStrip(Vector3{mx + 1.0f, fy + 11.5f, innerFaceZ},
                                        Vector3{42.0f, 0.62f, 0.24f}, allyGlow, /*axis=*/0, 8);
                        addArmoredStrip(Vector3{mx + 1.0f, fy + 3.2f, innerFaceZ},
                                        Vector3{42.0f, 0.42f, 0.24f}, ambGlow, /*axis=*/0, 8);

                        // Elevated Interior Inspection Catwalk along each side wall (height 9.2u)
                        // with handrail stanchions, knee rail, support brackets & access ladder rails!
                        const float catZ = wz - side * 5.2f;
                        appendBBox(SurfaceKind::Metal, Vector3{mx + 1.0f, fy + 9.2f, catZ},
                                   Vector3{42.0f, 0.65f, 5.4f}, bldDark);
                        appendBBox(SurfaceKind::Metal, Vector3{mx + 1.0f, fy + 10.6f, catZ - side * 2.4f},
                                   Vector3{42.0f, 0.28f, 0.28f}, bldTrim);
                        appendBBox(SurfaceKind::Metal, Vector3{mx + 1.0f, fy + 9.95f, catZ - side * 2.4f},
                                   Vector3{42.0f, 0.16f, 0.16f}, bldArmor);
                        for (float stx = mx - 18.0f; stx <= mx + 20.0f; stx += 6.0f) {
                            appendBBox(SurfaceKind::Metal, Vector3{stx, fy + 9.9f, catZ - side * 2.4f},
                                       Vector3{0.24f, 1.5f, 0.24f}, bldTrim);
                        }
                        // Vertical steel ladder stringers rising to the inspection catwalk
                        for (const float lx : {mx - 17.6f, mx - 16.0f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{lx, fy + 4.8f, catZ - side * 2.55f},
                                       Vector3{0.22f, 9.6f, 0.22f}, bldTrim);
                        }
                        // Wall-mounted high-voltage transformer cabinet under the front catwalk
                        appendBBox(SurfaceKind::Metal, Vector3{mx - 12.0f, fy + 2.4f, wz - side * 3.8f},
                                   Vector3{5.6f, 4.8f, 2.8f}, bldDark);
                        addArmoredStrip(Vector3{mx - 12.0f, fy + 3.6f, wz - side * 5.25f},
                                        Vector3{3.6f, 0.50f, 0.18f}, ambGlow, /*axis=*/0, 3);

                        // Front West Building Portal Wall framing the 28u-wide open rollout bay
                        appendBBox(SurfaceKind::IndustrialWall,
                                   Vector3{mx - 22.5f, fy + bldH * 0.5f, mz + side * 21.0f},
                                   Vector3{3.6f, bldH, 14.0f}, bldArmor);
                        addArmoredStrip(
                            Vector3{mx - 24.4f, fy + 10.0f, mz + side * 14.6f},
                            Vector3{0.26f, 14.0f, 0.62f}, allyGlow, /*axis=*/1, 6);
                    }
                    // Heavy Front Header Beam over the 28u Medium-Mech Bay Entrance
                    appendBBox(SurfaceKind::Metal, Vector3{mx - 22.5f, fy + 17.8f, mz},
                               Vector3{4.4f, 3.6f, 34.0f}, bldArmor);
                    addArmoredStrip(Vector3{mx - 24.75f, fy + 17.6f, mz},
                                    Vector3{0.26f, 0.85f, 24.0f}, allyGlow, /*axis=*/2, 6);

                    // 3. Overhead Heavy Bridge-Crane Gantry + Central Hoist Trolley + 4 Hydraulic Assembly Arms
                    for (const float bx : {mx - 14.0f, mx, mx + 14.0f}) {
                        appendBBox(SurfaceKind::Metal, Vector3{bx, fy + 18.6f, mz},
                                   Vector3{2.8f, 2.0f, 52.0f}, bldHull);
                        addArmoredStrip(Vector3{bx, fy + 17.4f, mz},
                                        Vector3{0.70f, 0.36f, 28.0f}, cyanGlow, /*axis=*/2, 7);
                    }
                    // Heavy central hoist winch drum carriage suspended over the Medium cradle pad
                    appendBBox(SurfaceKind::Metal, Vector3{mx, fy + 17.0f, mz},
                               Vector3{5.8f, 1.8f, 6.4f}, bldTrim);
                    appendBBox(SurfaceKind::EmissivePanel, Vector3{mx, fy + 16.0f, mz},
                               Vector3{3.8f, 0.28f, 4.2f}, ambGlow);
                    // Floor power umbilical cable runs connecting rear fabrication core to the cradle pad
                    for (const float uz : {-4.2f, 4.2f}) {
                        appendBTopQuad(SurfaceKind::Metal, mx + 11.0f, mx + 20.0f,
                                       mz + uz - 0.55f, mz + uz + 0.55f, fy + 0.05f, bldDark);
                        appendBTopQuad(SurfaceKind::EmissivePanel, mx + 11.2f, mx + 19.8f,
                                       mz + uz - 0.16f, mz + uz + 0.16f, fy + 0.065f, allyGlow);
                    }
                    for (const float side : {-1.0f, 1.0f}) {
                        for (const float ax : {mx - 7.0f, mx + 7.0f}) {
                            const float az = mz + side * 15.5f;
                            appendBBox(SurfaceKind::Metal, Vector3{ax, fy + 16.5f, az},
                                       Vector3{2.2f, 2.4f, 2.6f}, bldTrim);
                            appendBBox(SurfaceKind::Metal, Vector3{ax, fy + 14.4f, az - side * 3.4f},
                                       Vector3{1.1f, 1.2f, 7.2f}, bldArmor, 0.0f, 1.0f, side * 0.42f, 0.0f);
                            appendBBox(SurfaceKind::EmissivePanel, Vector3{ax, fy + 13.0f, az - side * 6.4f},
                                       Vector3{0.75f, 0.75f, 0.9f}, ambGlow);
                        }
                    }

                    // 4. Rear Medium-Class Fabrication Core Wall (East back of bay, 4 armored reactor tubes)
                    appendBBox(SurfaceKind::Metal, Vector3{mx + 25.0f, fy + bldH * 0.5f, mz},
                               Vector3{10.0f, bldH, 56.0f}, bldHull);
                    appendBBox(SurfaceKind::FacadeTrim, Vector3{mx + 24.4f, fy + bldH + 0.6f, mz},
                               Vector3{11.0f, 1.6f, 57.6f}, bldTrim, 0.0f, 0.90f);
                    for (const float rzCore : {-16.5f, -5.5f, 5.5f, 16.5f}) {
                        appendBBox(SurfaceKind::Metal, Vector3{mx + 19.6f, fy + 9.8f, mz + rzCore},
                                   Vector3{1.2f, 15.2f, 4.4f}, bldDark);
                        addArmoredStrip(Vector3{mx + 18.9f, fy + 9.8f, mz + rzCore},
                                        Vector3{0.50f, 12.4f, 2.2f}, allyGlow, /*axis=*/1, 6);
                    }

                    // 5. Standby Construction Console Pedestal by the front-south portal
                    appendBBox(SurfaceKind::Metal, Vector3{mx - 20.5f, fy + 2.2f, mz - 12.5f},
                               Vector3{2.4f, 4.4f, 2.4f}, bldHull);
                    appendBBox(SurfaceKind::Metal, Vector3{mx - 21.0f, fy + 4.6f, mz - 12.5f},
                               Vector3{1.8f, 2.2f, 3.0f}, bldDark);
                    appendBBox(SurfaceKind::EmissivePanel, Vector3{mx - 21.95f, fy + 4.7f, mz - 12.5f},
                               Vector3{0.18f, 1.55f, 2.4f}, ambGlow);
                }
                // South perimeter wall aligned flush with the basement blast doors (z = zMin = rz1):
                // split cleanly on either side of the ramp opening so the ramp walls meet the
                // blast door jambs seamlessly and the sliding doors retract inside the thick wall.
                const bool southWallFlushWithDoors = (zMin >= rz1 - 0.5f);
                if (southWallFlushWithDoors) {
                    const float westLen = (rx - rhw) - xMin;
                    const float eastLen = xMax - (rx + rhw);
                    if (westLen > 0.25f) {
                        appendBBox(SurfaceKind::IndustrialWall,
                                   Vector3{xMin + westLen * 0.5f, wallMidY, zMin - 1.2f},
                                   Vector3{westLen, totalWallH, 2.4f}, wallCol);
                        addWallUtilityRunX(zMin, +1.0f, xMin + 2.0f, (rx - rhw) - 3.5f);
                    }
                    if (eastLen > 0.25f) {
                        appendBBox(SurfaceKind::IndustrialWall,
                                   Vector3{(rx + rhw) + eastLen * 0.5f, wallMidY, zMin - 1.2f},
                                   Vector3{eastLen, totalWallH, 2.4f}, wallCol);
                        addWallUtilityRunX(zMin, +1.0f, (rx + rhw) + 3.5f, xMax - 2.0f);
                    }
                } else {
                    appendBBox(SurfaceKind::IndustrialWall,
                               Vector3{basement_.center.x, wallMidY, zMin - 0.6f},
                               Vector3{basement_.halfX * 2.0f, totalWallH, 1.2f}, wallCol);
                }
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
                    // North wall flanking the 24u fortified archway into the Player Factory side room.
                    appendBBox(SurfaceKind::IndustrialWall,
                               Vector3{xMin + leftLen * 0.5f, wallMidY, zMax + 0.6f},
                               Vector3{leftLen, totalWallH, 1.2f}, wallCol);
                    appendBBox(SurfaceKind::IndustrialWall,
                               Vector3{doorHalf + rightLen * 0.5f, wallMidY, zMax + 0.6f},
                               Vector3{rightLen, totalWallH, 1.2f}, wallCol);
                    addWallUtilityRunX(zMax, -1.0f, xMin + 2.0f, -doorHalf - 2.0f);
                    addWallUtilityRunX(zMax, -1.0f, doorHalf + 2.0f, xMax - 2.0f);
                    // Overhead armored bunker lintel, segmented cyan room header, & flanking jamb piers.
                    const float archTopY = std::min(cy, fy + 16.5f);
                    appendBBox(SurfaceKind::Metal,
                               Vector3{0.0f, (archTopY + cy) * 0.5f, zMax + 0.6f},
                               Vector3{doorHalf * 2.0f + 2.0f, cy - archTopY, 2.2f}, ribCol);
                    addArmoredStrip(
                        Vector3{0.0f, archTopY + 0.55f, zMax - 0.55f},
                        Vector3{doorHalf * 1.6f, 0.44f, 0.22f}, cyanGlow, /*axis=*/0, 6);
                    for (const float jx : {-doorHalf - 0.8f, doorHalf + 0.8f}) {
                        appendBBox(SurfaceKind::Metal,
                                   Vector3{jx, fy + clearH * 0.5f, zMax + 0.6f},
                                   Vector3{1.8f, clearH, 2.6f}, ColorHex(0x4c5460));
                        addArmoredStrip(
                            Vector3{jx, fy + 7.5f, zMax - 0.72f},
                            Vector3{0.34f, 9.0f, 0.20f}, cyanGlow, /*axis=*/1, 5);
                    }
                    // Excavated North Factory Side Room floor, ceiling, armored walls, beams, & framed rollout lane!
                    appendBTopQuad(SurfaceKind::IndustrialFloor, srMinX, srMaxX, zMax, srMaxZ, fy, floorCol);
                    appendBBottomQuad(SurfaceKind::Concrete, srMinX, srMaxX, zMax, srMaxZ, cy, ceilCol);
                    appendBBox(SurfaceKind::IndustrialWall, Vector3{srMinX - 0.6f, wallMidY, srMidZ},
                               Vector3{1.2f, totalWallH, srD + 1.2f}, wallCol);
                    appendBBox(SurfaceKind::IndustrialWall, Vector3{srMaxX + 0.6f, wallMidY, srMidZ},
                               Vector3{1.2f, totalWallH, srD + 1.2f}, wallCol);
                    appendBBox(SurfaceKind::IndustrialWall, Vector3{srMidX, wallMidY, srMaxZ + 0.6f},
                               Vector3{srW + 2.4f, totalWallH, 1.2f}, wallCol);
                    addWallUtilityRunZ(srMinX, +1.0f, zMax + 2.0f, srMaxZ - 2.0f);
                    addWallUtilityRunZ(srMaxX, -1.0f, zMax + 2.0f, srMaxZ - 2.0f);
                    for (const float bz : {zMax + 18.0f, zMax + srD * 0.5f, srMaxZ - 16.0f}) {
                        appendBBox(SurfaceKind::Concrete, Vector3{srMidX, cy - 0.45f, bz},
                                   Vector3{srW, 0.9f, 1.25f}, ribCol);
                    }
                    // Overhead steel gantry crane rails spanning North-South above the Player Factory bay
                    for (const float rxRail : {-9.5f, 9.5f}) {
                        appendBBox(SurfaceKind::Metal, Vector3{rxRail, cy - 1.65f, srMidZ},
                                   Vector3{0.85f, 0.65f, srD - 8.0f}, darkSteel);
                    }
                    addFramedLaneZ(-doorHalf + 1.5f, doorHalf - 1.5f, zMax - 2.0f,
                                   basement_.factorySpawnPos.z - 6.0f, cyanGlow);
                    const float sps = basement_.pillarSize;
                    for (const Vector3& p : basement_.sideRoomPillars) {
                        appendBBox(SurfaceKind::Concrete, Vector3{p.x, fy + clearH * 0.5f, p.z},
                                   Vector3{sps, clearH, sps}, pillarCol);
                        appendBBox(SurfaceKind::Metal, Vector3{p.x, fy + 0.55f, p.z},
                                   Vector3{sps + 0.65f, 1.1f, sps + 0.65f}, darkSteel, 0.0f, 0.85f);
                        appendBBox(SurfaceKind::Metal, Vector3{p.x, cy - 0.55f, p.z},
                                   Vector3{sps + 0.85f, 1.1f, sps + 0.85f}, ribCol);
                        appendBBox(SurfaceKind::Default, Vector3{p.x, fy + 2.2f, p.z},
                                   Vector3{sps + 0.08f, 0.45f, sps + 0.08f}, stripeCol);
                        appendBBox(SurfaceKind::Default, Vector3{p.x, fy + 2.85f, p.z},
                                   Vector3{sps + 0.08f, 0.16f, sps + 0.08f}, cyanGlow);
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
                        appendBTopQuad(SurfaceKind::EmissivePanel, -8.4f, 8.4f, fz - 5.6f, fz - 4.9f,
                                       fy + 0.06f, amberGlow);
                        appendBTopQuad(SurfaceKind::EmissivePanel, -8.4f, 8.4f, fz + 13.2f, fz + 13.9f,
                                       fy + 0.06f, amberGlow);
                        appendBTopQuad(SurfaceKind::EmissivePanel, -7.8f, -7.2f, fz - 4.6f, fz + 12.8f,
                                       fy + 0.06f, cyanGlow);
                        appendBTopQuad(SurfaceKind::EmissivePanel,  7.2f,  7.8f, fz - 4.6f, fz + 12.8f,
                                       fy + 0.06f, cyanGlow);

                        // Twin heavy robotic gantry assembly arches flanking the cradle
                        for (const float gx : {-10.5f, 10.5f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{gx, fy + 7.5f, fz + 6.0f},
                                       Vector3{2.4f, 15.0f, 19.2f}, facSteel);
                            appendBBox(SurfaceKind::FacadeTrim, Vector3{gx, fy + 1.1f, fz + 6.0f},
                                       Vector3{3.0f, 2.2f, 20.0f}, ribCol, 0.0f, 0.85f);
                            // Vertical armored fabrication status conduits on inner gantry face
                            const float innerX = gx + (gx < 0.0f ? 1.28f : -1.28f);
                            for (const float gz : {fz - 1.0f, fz + 6.0f, fz + 13.0f}) {
                                addArmoredStrip(Vector3{innerX, fy + 7.5f, gz},
                                                Vector3{0.24f, 9.5f, 0.62f}, cyanGlow, /*axis=*/1, 5);
                            }
                            // Articulated overhead robotic assembly arms angled inward over cradle
                            const float armInX = gx + (gx < 0.0f ? 4.2f : -4.2f);
                            appendBBox(SurfaceKind::Metal, Vector3{armInX, fy + 12.2f, fz + 1.0f},
                                       Vector3{6.4f, 1.1f, 1.3f}, facTrim);
                            appendBBox(SurfaceKind::EmissivePanel, Vector3{armInX + (gx < 0.0f ? 2.8f : -2.8f),
                                                                     fy + 11.4f, fz + 1.0f},
                                       Vector3{0.65f, 0.85f, 0.65f}, cyanGlow);
                            appendBBox(SurfaceKind::Metal, Vector3{armInX, fy + 12.2f, fz + 9.0f},
                                       Vector3{6.4f, 1.1f, 1.3f}, facTrim);
                            appendBBox(SurfaceKind::EmissivePanel, Vector3{armInX + (gx < 0.0f ? 2.8f : -2.8f),
                                                                     fy + 11.4f, fz + 9.0f},
                                       Vector3{0.65f, 0.85f, 0.65f}, amberGlow);
                        }
                        // Overhead gantry cross-bridge spanning the bay
                        for (const float bz : {fz - 2.5f, fz + 6.0f, fz + 14.5f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{0.0f, fy + 15.2f, bz},
                                       Vector3{23.6f, 1.8f, 2.2f}, facSteel);
                            addArmoredStrip(Vector3{0.0f, fy + 14.1f, bz},
                                            Vector3{14.0f, 0.36f, 0.62f}, cyanGlow, /*axis=*/0, 5);
                        }

                        // Rear Chassis Fabrication Core Wall & power conduits against back North wall
                        appendBBox(SurfaceKind::Metal, Vector3{0.0f, fy + 8.0f, fz + 23.0f},
                                   Vector3{31.5f, 16.0f, 9.6f}, facSteel);
                        appendBBox(SurfaceKind::FacadeTrim, Vector3{0.0f, fy + 16.5f, fz + 22.5f},
                                   Vector3{32.4f, 1.4f, 10.4f}, facTrim, 0.0f, 0.90f);
                        // 3 armored blue-cyan fabrication reactor tubes recessed into core face
                        for (const float rxCore : {-9.0f, 0.0f, 9.0f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{rxCore, fy + 8.2f, fz + 17.9f},
                                       Vector3{3.6f, 12.2f, 0.9f}, ribCol);
                            addArmoredStrip(Vector3{rxCore, fy + 8.2f, fz + 17.3f},
                                            Vector3{1.85f, 9.6f, 0.46f}, cyanGlow, /*axis=*/1, 5);
                        }
                        // Flanking spare SR1/SR2 chassis parts crates, hydraulic power packs &
                        // Operator Upload/Diagnostic Terminal Desk in the West alcove!
                        for (const float cxCrate : {-32.0f, 32.0f}) {
                            appendBBox(SurfaceKind::Metal, Vector3{cxCrate, fy + 1.8f, fz + 8.0f},
                                       Vector3{5.8f, 3.6f, 10.5f}, facSteel);
                            appendBBox(SurfaceKind::Metal, Vector3{cxCrate, fy + 3.7f, fz + 8.0f},
                                       Vector3{4.6f, 0.25f, 8.2f}, facAmber);
                            // Tall diagnostic cabinet & status screen against the outer alcove wall
                            const float wallSideX = (cxCrate < 0.0f) ? (srMinX + 2.2f) : (srMaxX - 2.2f);
                            const float faceInX = (cxCrate < 0.0f) ? (srMinX + 3.95f) : (srMaxX - 3.95f);
                            appendBBox(SurfaceKind::Metal, Vector3{wallSideX, fy + 4.4f, fz - 10.5f},
                                       Vector3{3.2f, 8.8f, 9.0f}, darkSteel);
                            addArmoredStrip(Vector3{faceInX, fy + 6.4f, fz - 10.5f},
                                            Vector3{0.18f, 2.4f, 6.2f}, cyanGlow, /*axis=*/2, 3);
                        }
                        // Operator Upload Workstation Desk tucked in the SW alcove (intro cutscene desk!)
                        appendBBox(SurfaceKind::Metal, Vector3{-24.5f, fy + 1.25f, zMax + 11.0f},
                                   Vector3{7.2f, 2.5f, 3.4f}, darkSteel);
                        appendBBox(SurfaceKind::Metal, Vector3{-24.5f, fy + 3.15f, zMax + 10.2f},
                                   Vector3{5.2f, 1.45f, 0.45f}, ColorHex(0x161c24));
                        appendBBox(SurfaceKind::EmissivePanel, Vector3{-24.5f, fy + 3.15f, zMax + 10.48f},
                                   Vector3{4.6f, 1.05f, 0.12f}, cyanGlow);
                        // Overhead hoist carriage directly over player spawn pad
                        appendBBox(SurfaceKind::Metal, Vector3{0.0f, fy + 13.8f, fz},
                                   Vector3{4.4f, 1.4f, 3.6f}, facTrim);
                        appendBBox(SurfaceKind::EmissivePanel, Vector3{0.0f, fy + 12.9f, fz},
                                   Vector3{2.8f, 0.25f, 2.4f}, amberGlow);
                    }
                } else {
                    appendBBox(SurfaceKind::Concrete,
                               Vector3{basement_.center.x, wallMidY, zMax + 0.6f},
                               Vector3{basement_.halfX * 2.0f, totalWallH, 1.2f}, wallCol);
                }

                // Fortified bunker gatehouse frame at the bottom of the South ramp,
                // aligned flush with both the ramp retaining walls (inner face x = rx +/- rhw)
                // and the South basement perimeter wall (interior face z = zMin = rz1).
                if (basement_.hasGate) {
                    const float gateZ = southWallFlushWithDoors ? (rz1 - 1.2f) : rz1;
                    const float gateTopY = std::min(cy, fy + basement_.gateClearHeight);
                    const Color armorDark = ColorHex(0x3a424e);
                    const Color armorMid = ColorHex(0x545e6c);
                    // Overhead armored bunker bulkhead lintel above the blast doors.
                    appendBBox(SurfaceKind::Metal,
                               Vector3{rx, (gateTopY + cy) * 0.5f, gateZ},
                               Vector3{rhw * 2.0f + 4.8f, cy - gateTopY, 3.2f}, armorDark);
                    appendBBox(SurfaceKind::Default,
                               Vector3{rx, gateTopY + 0.7f, gateZ - 1.65f},
                               Vector3{rhw * 2.0f + 1.0f, 0.75f, 0.25f}, stripeCol);
                    appendBBox(SurfaceKind::Default,
                               Vector3{rx, gateTopY + 0.7f, gateZ + 1.65f},
                               Vector3{rhw * 2.0f + 1.0f, 0.75f, 0.25f}, stripeCol);
                    // Heavy flanking armored bunker gate jamb pylons + hydraulic door-drive pistons
                    // + glowing status bezel + floor drainage grate at the threshold!
                    for (const float side : {-1.0f, 1.0f}) {
                        const float px = rx + side * (rhw + 1.2f);
                        appendBBox(SurfaceKind::Metal,
                                   Vector3{px, fy + clearH * 0.5f, gateZ},
                                   Vector3{2.4f, clearH, 3.2f}, armorMid);
                        // Flared concrete/steel blast buttress flanking the jamb into the hall
                        appendBBox(SurfaceKind::FacadeTrim,
                                   Vector3{rx + side * (rhw + 3.1f), fy + 4.8f, gateZ + 1.55f},
                                   Vector3{1.8f, 9.6f, 2.4f}, armorDark, 0.0f, 0.78f);
                        // Twin horizontal hydraulic blast-door actuator cylinders above threshold
                        appendBBox(SurfaceKind::Metal,
                                   Vector3{rx + side * (rhw + 4.5f), gateTopY + 1.4f, gateZ + 1.65f},
                                   Vector3{5.2f, 0.95f, 0.95f}, pipeSteel);
                        addArmoredStrip(
                            Vector3{px, fy + 7.5f, gateZ + 1.68f},
                            Vector3{0.34f, 8.5f, 0.20f}, amberGlow, /*axis=*/1, 5);
                    }
                    // Heavy steel floor threshold drainage grate right inside the blast doors
                    appendBTopQuad(SurfaceKind::Metal, rx - rhw, rx + rhw,
                                   rz1 + 0.1f, rz1 + 2.4f, fy + 0.025f, grateDark);
                    for (float gx = rx - rhw + 1.2f; gx < rx + rhw - 0.8f; gx += 2.2f) {
                        appendBTopQuad(SurfaceKind::FacadeTrim, gx, gx + 0.35f,
                                       rz1 + 0.2f, rz1 + 2.3f, fy + 0.032f, ribCol);
                    }
                }

                for (float bx = xMin + 16.0f; bx <= xMax - 16.0f; bx += 20.0f) {
                    if (std::fabs(bx - rx) > rhw + 3.0f) {
                        appendBBox(SurfaceKind::Concrete, Vector3{bx, fy + clearH * 0.5f, zMin + 0.35f},
                                   Vector3{1.0f, clearH, 0.7f}, ribCol);
                    }
                    if (!basement_.hasSideRoom || std::fabs(bx) > basement_.sideDoorHalfW + 1.5f) {
                        appendBBox(SurfaceKind::Concrete, Vector3{bx, fy + clearH * 0.5f, zMax - 0.35f},
                                   Vector3{1.0f, clearH, 0.7f}, ribCol);
                    }
                }
                for (float bz = zMin + 15.0f; bz <= zMax - 15.0f; bz += 20.0f) {
                    if (!basement_.hasStorageSideRoom ||
                        std::fabs(bz - basement_.storageDoorCenterZ) > basement_.storageDoorHalfW + 1.5f) {
                        appendBBox(SurfaceKind::Concrete, Vector3{xMin + 0.35f, fy + clearH * 0.5f, bz},
                                   Vector3{0.7f, clearH, 1.0f}, ribCol);
                    }
                    const bool inEastDoor =
                        (basement_.hasAllySideRoom &&
                         std::fabs(bz - basement_.allyDoorCenterZ) <= basement_.allyDoorHalfW + 1.5f) ||
                        (basement_.hasCommandSideRoom &&
                         std::fabs(bz - basement_.commandDoorCenterZ) <= basement_.commandDoorHalfW + 1.5f) ||
                        (basement_.hasMediumFactorySideRoom &&
                         std::fabs(bz - basement_.mediumDoorCenterZ) <= basement_.mediumDoorHalfW + 1.5f);
                    if (!inEastDoor) {
                        appendBBox(SurfaceKind::Concrete, Vector3{xMax - 0.35f, fy + clearH * 0.5f, bz},
                                   Vector3{0.7f, clearH, 1.0f}, ribCol);
                    }
                }

                // Spaced concrete support pillars with heavy steel plinth armor,
                // corner bumper brackets, double hazard bands, ceiling corbels & junction boxes.
                const float ps = basement_.pillarSize;
                for (size_t pi = 0; pi < basement_.pillars.size(); ++pi) {
                    const Vector3& p = basement_.pillars[pi];
                    appendBBox(SurfaceKind::Concrete, Vector3{p.x, fy + clearH * 0.5f, p.z},
                               Vector3{ps, clearH, ps}, pillarCol);
                    appendBBox(SurfaceKind::Metal, Vector3{p.x, fy + 0.65f, p.z},
                               Vector3{ps + 0.65f, 1.3f, ps + 0.65f}, darkSteel, 0.0f, 0.84f);
                    appendBBox(SurfaceKind::Metal, Vector3{p.x, cy - 0.65f, p.z},
                               Vector3{ps + 0.95f, 1.3f, ps + 0.95f}, ribCol);
                    appendBBox(SurfaceKind::Metal, Vector3{p.x, fy + 11.5f, p.z},
                               Vector3{ps + 0.28f, 0.55f, ps + 0.28f}, darkSteel);
                    appendBBox(SurfaceKind::Default, Vector3{p.x, fy + 2.15f, p.z},
                               Vector3{ps + 0.08f, 0.42f, ps + 0.08f}, stripeCol);
                    appendBBox(SurfaceKind::Default, Vector3{p.x, fy + 2.75f, p.z},
                               Vector3{ps + 0.08f, 0.16f, ps + 0.08f}, amberGlow);
                    // Vertical steel electrical conduit & breaker box mounted on alternating pillars
                    if (pi % 2 == 0) {
                        const float sideSign = (p.x >= 0.0f) ? -1.0f : 1.0f;
                        appendBBox(SurfaceKind::Metal,
                                   Vector3{p.x + sideSign * (ps * 0.5f + 0.22f), fy + 4.8f, p.z},
                                   Vector3{0.44f, 2.2f, 1.35f}, darkSteel);
                        appendBBox(SurfaceKind::Default,
                                   Vector3{p.x + sideSign * (ps * 0.5f + 0.46f), fy + 5.45f, p.z},
                                   Vector3{0.08f, 0.26f, 0.55f}, greenGlow);
                        appendBBox(SurfaceKind::Metal,
                                   Vector3{p.x + sideSign * (ps * 0.5f + 0.18f), fy + 14.5f, p.z},
                                   Vector3{0.24f, 17.5f, 0.24f}, pipeSteel);
                    }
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

                // South ramp retaining walls (inner faces at x = rx +/- rhw, terminating cleanly
                // flush with the South basement wall & blast gate jambs at z = rz1) + street parapets.
                const float underMinZ = rz0 - 0.8f;
                const float underMaxZ = southWallFlushWithDoors ? (rz1 - 1.2f) : (rz1 + 0.8f);
                const float underLen = underMaxZ - underMinZ;
                const float underMidZ = (underMinZ + underMaxZ) * 0.5f;
                appendBBox(SurfaceKind::IndustrialWall,
                           Vector3{rx - rhw - 0.4f, (cy + fy) * 0.5f, underMidZ},
                           Vector3{0.8f, cy - fy, underLen}, wallCol);
                appendBBox(SurfaceKind::IndustrialWall,
                           Vector3{rx + rhw + 0.4f, (cy + fy) * 0.5f, underMidZ},
                           Vector3{0.8f, cy - fy, underLen}, wallCol);
                // Vertical structural steel rib pilasters & recessed curb strips along the descent ramp walls
                for (float rpz = rz0 + 8.0f; rpz < rz1 - 6.0f; rpz += 12.0f) {
                    const float ryWall = basementRampY(rpz);
                    const float ribH = std::max(2.0f, cy - ryWall);
                    for (const float side : {-1.0f, 1.0f}) {
                        appendBBox(SurfaceKind::Metal,
                                   Vector3{rx + side * (rhw - 0.14f), ryWall + ribH * 0.5f, rpz},
                                   Vector3{0.34f, ribH, 0.75f}, darkSteel);
                    }
                }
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
                    RL_FREE(mesh.vertices);  mesh.vertices = nullptr;
                    RL_FREE(mesh.normals);   mesh.normals = nullptr;
                    RL_FREE(mesh.texcoords); mesh.texcoords = nullptr;
                    RL_FREE(mesh.colors);    mesh.colors = nullptr;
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
    }
}

void Arena::draw(const LightingSystem* lighting, const Vector3* cameraPos,
                 const geom::Frustum* frustum, bool flushImmediately) const {
    const float half = arenaSize_ * 0.5f;

    // Spatially tiled ground cache (~300u tiles) + separate underground
    // basement cache: frustum & fog culling skips ~75-85% of the expanded
    // 1200x1560 ground surface AND skips underground basement geometry when
    // exploring far from the central ramp above ground.
    if (lighting != nullptr && lighting->isReady()) {
        if (!drawCachesBuilt_) {
            ensureDrawCaches(lighting);
        }

        if (!groundTiles_.empty() || basementCache_ != nullptr) {
            const bool shadowPass = lighting->isShadowPass();
            const float cullMax = lighting->activeCullRange(16.0f);
            const float fogMaxSq = cullMax * cullMax;
            // Only skip distant outdoor ground tiles when actually inside the
            // sealed Central Basement — NEVER when standing inside a deep
            // surface crater (y < -0.5f) where the crater terrain IS a ground tile!
            const bool inSouthBasement =
                southMilitaryBase_ != nullptr && southMilitaryBase_->hasBasement() &&
                cameraPos != nullptr &&
                southMilitaryBase_->inBasementHorizontalBounds(cameraPos->x, cameraPos->z, 14.0f);
            const bool inCentralBasement =
                basement_.enabled && !inSouthBasement &&
                cameraPos != nullptr && cameraPos->y < -0.5f &&
                inBasementHorizontalBounds(cameraPos->x, cameraPos->z, 14.0f);

            // Queue only frustum- and range-visible surface ground tiles. During
            // shadow passes, skip purely flat y=0 road/sand tiles (flat ground
            // cannot cast shadows upward onto walls or robots!) — keep tiles with
            // hills/craters/walls (`boundsMax.y > 0.35f || boundsMin.y < -0.5f`).
            for (const GroundTile& gt : groundTiles_) {
                if (!gt.cache) continue;
                if (shadowPass && gt.boundsMax.y <= 0.35f && gt.boundsMin.y >= -0.5f) {
                    continue;
                }
                if (cameraPos != nullptr) {
                    if (inCentralBasement &&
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
                    const float rampRange = shadowPass ? (cullMax + 35.0f) : (LightingSystem::kFogEnd + 55.0f);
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

            // Flush immediately when called standalone (e.g., cutscenes/tests);
            // WorldRenderer passes flushImmediately=false so Arena ground &
            // basement participate in the unified Z-Prepass + PBR pass!
            if (flushImmediately) {
                lighting->flushStaticCubeMeshes();
            }

            // Dynamic fortified twin-leaf blast gate at the bottom of the South basement ramp.
            if (basement_.enabled && basement_.hasGate) {
                const bool drawGate =
                    cameraPos == nullptr ||
                    cameraPos->y < 2.5f ||
                    Vector3DistanceSqr(*cameraPos,
                                       Vector3{basement_.rampX, basement_.floorY * 0.5f,
                                               basement_.rampBottomZ}) < 190.0f * 190.0f;
                if (drawGate) {
                    const bool southWallFlush =
                        (basement_.center.z - basement_.halfZ) >= (basement_.rampBottomZ - 0.5f);
                    const float gateZ = southWallFlush
                                            ? (basement_.rampBottomZ - 1.2f)
                                            : basement_.rampBottomZ;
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
                    if (basementGateDestroyed_) {
                        // Twisted, scorched blast-door remnants bent inward along +Z on the jambs
                        // plus charred floor blast mark just inside the breached threshold.
                        const Color charredSteel{30, 34, 40, 255};
                        const Color scorchMark{16, 17, 20, 255};
                        for (const float side : {-1.0f, 1.0f}) {
                            const float stubX = basement_.rampX + side * (leafW - 0.55f);
                            lighting->drawCube(
                                Vector3{stubX, baseY + gateH * 0.28f, gateZ + 1.35f},
                                Vector3{1.25f, gateH * 0.52f, 1.45f}, charredSteel,
                                side * -0.48f, false, 1.0f, 0.14f, side * 0.16f,
                                SurfaceKind::Metal);
                            lighting->drawCube(
                                Vector3{stubX - side * 0.25f, baseY + gateH * 0.78f, gateZ + 0.95f},
                                Vector3{1.05f, gateH * 0.30f, 1.15f}, ribCol,
                                side * -0.35f, false, 1.0f, -0.12f, 0.0f,
                                SurfaceKind::Metal);
                        }
                        lighting->drawCube(
                            Vector3{basement_.rampX, baseY + 0.05f, gateZ + 7.5f},
                            Vector3{leafW * 2.1f, 0.08f, 14.0f}, scorchMark, 0.0f,
                            false, 1.0f, 0.0f, 0.0f, SurfaceKind::Concrete);
                    } else {
                        for (const float side : {-1.0f, 1.0f}) {
                            const float lx = basement_.rampX + side * (slide + leafW * 0.5f);
                            lighting->drawCube(Vector3{lx, baseY + gateH * 0.5f, gateZ},
                                               Vector3{leafW - 0.14f, gateH, 1.8f},
                                               armorCol, 0.0f, false, 1.0f, 0.0f, 0.0f,
                                               SurfaceKind::Metal);
                            for (const float ry : {2.4f, 8.2f, 13.8f}) {
                                if (ry > gateH - 1.0f) continue;
                                lighting->drawCube(
                                    Vector3{lx, baseY + ry, gateZ},
                                    Vector3{leafW - 0.4f, 0.85f, 2.08f},
                                    ry < 3.0f ? hazardCol : ribCol, 0.0f, false, 1.0f, 0.0f, 0.0f,
                                    SurfaceKind::Metal);
                            }
                            // Armored recessed vertical status light channel + 5 segmented
                            // EmissivePanel lock cells + horizontal steel protective cage rungs.
                            const float barH = gateH * 0.68f;
                            const float barY0 = baseY + gateH * 0.5f - barH * 0.5f;
                            lighting->drawCube(
                                Vector3{lx, baseY + gateH * 0.5f, gateZ},
                                Vector3{0.82f, barH + 0.60f, 2.06f},
                                ribCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
                            for (const float capY : {barY0 - 0.26f, barY0 + barH + 0.26f}) {
                                lighting->drawCube(
                                    Vector3{lx, capY, gateZ},
                                    Vector3{0.98f, 0.36f, 2.24f},
                                    armorCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
                            }
                            constexpr int kGateSegs = 5;
                            const float segStep = barH / static_cast<float>(kGateSegs);
                            for (int s = 0; s < kGateSegs; ++s) {
                                const float sy = barY0 + (static_cast<float>(s) + 0.5f) * segStep;
                                lighting->drawCube(
                                    Vector3{lx, sy, gateZ},
                                    Vector3{0.48f, segStep - 0.28f, 2.20f},
                                    statusCol, 0.0f, true, 1.9f, 0.0f, 0.0f,
                                    SurfaceKind::EmissivePanel);
                            }
                            for (int r = 1; r < kGateSegs; ++r) {
                                const float ry = barY0 + static_cast<float>(r) * segStep;
                                lighting->drawCube(
                                    Vector3{lx, ry, gateZ},
                                    Vector3{0.90f, 0.22f, 2.26f},
                                    ribCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
                            }
                        }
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
                    if (!shadowPass) {
                        lighting->drawCube(lp, sz, c, 0.0f, /*emissive=*/true);
                        lighting->queueLightOrb(
                            lp, isEntrance ? 0.36f : (isRampWall ? 0.28f : 0.56f),
                            !isEntrance);
                    }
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
