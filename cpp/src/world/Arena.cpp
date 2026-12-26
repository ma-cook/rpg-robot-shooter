#include "world/Arena.hpp"

#include "math/Geom.hpp"
#include "robot/RobotFactory.hpp"
#include "world/BuildingFactory.hpp"
#include "world/CityLayout.hpp"
#include "world/LightingSystem.hpp"
#include "world/MilitaryBaseSystem.hpp"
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

Arena::Arena(float arenaSize)
    : arenaSize_(std::max(24.0f, arenaSize)), gridDim_(gridDimension(arenaSize_)),
      grid_(static_cast<size_t>(gridDim_) * static_cast<size_t>(gridDim_)) {
    rayGrid_.resize(static_cast<size_t>(gridDim_) * static_cast<size_t>(gridDim_));
    const float half = arenaSize_ * 0.5f;

    // --- Boundary walls ------------------------------------------------------
    const float wallLen = arenaSize_ + kWallThickness * 2.0f;
    const float wallOff = half + kWallThickness * 0.5f;
    obstacles_.push_back(BoundingBox{
        Vector3{-wallLen * 0.5f, 0.0f, -wallOff - kWallThickness * 0.5f},
        Vector3{wallLen * 0.5f, kWallHeight, -wallOff + kWallThickness * 0.5f}});
    obstacles_.push_back(BoundingBox{
        Vector3{-wallLen * 0.5f, 0.0f, wallOff - kWallThickness * 0.5f},
        Vector3{wallLen * 0.5f, kWallHeight, wallOff + kWallThickness * 0.5f}});
    obstacles_.push_back(BoundingBox{
        Vector3{-wallOff - kWallThickness * 0.5f, 0.0f, -wallLen * 0.5f},
        Vector3{-wallOff + kWallThickness * 0.5f, kWallHeight, wallLen * 0.5f}});
    obstacles_.push_back(BoundingBox{
        Vector3{wallOff - kWallThickness * 0.5f, 0.0f, -wallLen * 0.5f},
        Vector3{wallOff + kWallThickness * 0.5f, kWallHeight, wallLen * 0.5f}});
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
    drawCache_.reset();
    roads_.reserve(layout.roads.size());
    grassPatches_.reserve(layout.grass.size());
    for (const CityRoad& road : layout.roads) {
        roads_.push_back(RoadSegment{road.center, road.half, road.yaw});
    }
    for (const CityGrassPatch& patch : layout.grass) {
        grassPatches_.push_back(GrassPatch{patch.center, patch.half});
    }
}

bool Arena::inBasementRampOpening(float x, float z, float margin) const {
    if (!basement_.enabled) return false;
    return x >= basement_.rampBottomX - margin &&
           x <= basement_.rampTopX + margin &&
           std::fabs(z - basement_.rampZ) <= basement_.rampHalfWidth + margin;
}

float Arena::basementRampY(float x) const {
    if (!basement_.enabled) return 0.0f;
    const float span = std::max(1.0f, basement_.rampTopX - basement_.rampBottomX);
    const float t = std::clamp((x - basement_.rampBottomX) / span, 0.0f, 1.0f);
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
    if (weaponsFactory_ != nullptr && weaponsFactory_->enabled() && bodyY >= -0.45f) {
        bool factoryBlocked = false;
        (void)weaponsFactory_->groundHeight(pos, bodyY, stepUp, &factoryBlocked);
        if (factoryBlocked && blockedOut != nullptr) *blockedOut = true;
    }
    if (!basement_.enabled) return 0.0f;

    const bool onRampFootprint =
        pos.x >= basement_.rampBottomX - 0.35f &&
        pos.x <= basement_.rampTopX + 0.35f &&
        std::fabs(pos.z - basement_.rampZ) <= basement_.rampHalfWidth + 0.25f;
    if (onRampFootprint) {
        const float ry = basementRampY(pos.x);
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
    if (weaponsFactory_ != nullptr && weaponsFactory_->enabled()) {
        best = std::min(best, weaponsFactory_->ceilingAbove(pos, fromY));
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

    // Test North Military Base & East Weapons Factory walls, floors, and ramps.
    if (militaryBase_ != nullptr && militaryBase_->enabled()) {
        float baseT = bestT;
        Vector3 baseN{0.0f, 1.0f, 0.0f};
        if (militaryBase_->rayHit(ray, bestT, baseT, &baseN) && baseT < bestT) {
            hit = true;
            bestT = baseT;
            bestNormal = baseN;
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

    if (!basement_.enabled) {
        if (hit) {
            hitDistOut = bestT;
            if (normalOut != nullptr) *normalOut = bestNormal;
        }
        return hit;
    }

    const auto testBox = [&](const BoundingBox& box) {
        const RayCollision col = GetRayCollisionBox(ray, box);
        if (col.hit && col.distance >= 0.0f && col.distance < bestT) {
            hit = true;
            bestT = col.distance;
            bestNormal = col.normal;
        }
    };

    const float xMin = basement_.center.x - basement_.halfX;
    const float xMax = basement_.center.x + basement_.halfX;
    const float zMin = basement_.center.z - basement_.halfZ;
    const float zMax = basement_.center.z + basement_.halfZ;
    const float fy = basement_.floorY;
    const float cy = basement_.ceilingY;
    const float rx0 = basement_.rampBottomX;
    const float rx1 = basement_.rampTopX;
    const float rz0 = basement_.rampZ - basement_.rampHalfWidth;
    const float rz1 = basement_.rampZ + basement_.rampHalfWidth;

    // 1. Basement floor slab.
    testBox(BoundingBox{Vector3{xMin, fy - 1.5f, zMin}, Vector3{xMax, fy, zMax}});

    // 2. Ceiling slab (4 strips around the open ramp cutout).
    testBox(BoundingBox{Vector3{xMin, cy, zMin}, Vector3{rx0, 0.0f, zMax}});
    testBox(BoundingBox{Vector3{rx1, cy, zMin}, Vector3{xMax, 0.0f, zMax}});
    testBox(BoundingBox{Vector3{rx0, cy, zMin}, Vector3{rx1, 0.0f, rz0}});
    testBox(BoundingBox{Vector3{rx0, cy, rz1}, Vector3{rx1, 0.0f, zMax}});

    // 3. Four concrete perimeter walls.
    constexpr float kWallT = 1.5f;
    testBox(BoundingBox{Vector3{xMin - kWallT, fy, zMin}, Vector3{xMin, 0.0f, zMax}});
    testBox(BoundingBox{Vector3{xMax, fy, zMin}, Vector3{xMax + kWallT, 0.0f, zMax}});
    testBox(BoundingBox{Vector3{xMin, fy, zMin - kWallT}, Vector3{xMax, 0.0f, zMin}});
    testBox(BoundingBox{Vector3{xMin, fy, zMax}, Vector3{xMax, 0.0f, zMax + kWallT}});

    // 4. Support pillars.
    const float pHalf = basement_.pillarSize * 0.5f;
    for (const Vector3& p : basement_.pillars) {
        testBox(BoundingBox{Vector3{p.x - pHalf, fy, p.z - pHalf},
                            Vector3{p.x + pHalf, cy, p.z + pHalf}});
    }

    // 5. Ramp retaining walls, street parapets, and east closure wall.
    constexpr float kParapetW = 0.8f;
    constexpr float kParapetTop = 1.05f;
    testBox(BoundingBox{Vector3{rx0 - kParapetW, fy, rz0 - kParapetW},
                        Vector3{rx1 + kParapetW, kParapetTop, rz0}});
    testBox(BoundingBox{Vector3{rx0 - kParapetW, fy, rz1},
                        Vector3{rx1 + kParapetW, kParapetTop, rz1 + kParapetW}});
    testBox(BoundingBox{Vector3{rx0 - kParapetW, cy, rz0 - kParapetW},
                        Vector3{rx0, kParapetTop, rz1 + kParapetW}});
    testBox(BoundingBox{Vector3{rx1, fy, rz0}, Vector3{rx1 + kParapetW, cy, rz1}});

    // 6. Sloped ramp roadway slab (exact tilted OBB).
    const float run = rx1 - rx0;
    const float rise = -fy;
    const float slopeLen = std::sqrt(run * run + rise * rise);
    const float pitch = std::atan2(rise, run);  // positive angle rising along +X
    const float slabThick = 0.8f;
    const Vector3 rampMid{(rx0 + rx1) * 0.5f, fy * 0.5f - slabThick * 0.5f,
                          basement_.rampZ};
    // Rotate ray into the ramp's local frame (tilted around Z by +pitch).
    const float cp = std::cos(-pitch);
    const float sp = std::sin(-pitch);
    const Vector3 relO = Vector3Subtract(ray.position, rampMid);
    const Ray localRay{
        Vector3{relO.x * cp - relO.y * sp, relO.x * sp + relO.y * cp, relO.z},
        Vector3{ray.direction.x * cp - ray.direction.y * sp,
                ray.direction.x * sp + ray.direction.y * cp, ray.direction.z},
    };
    const BoundingBox localRampBox{
        Vector3{-slopeLen * 0.5f, -slabThick * 0.5f, -basement_.rampHalfWidth},
        Vector3{slopeLen * 0.5f, slabThick * 0.5f, basement_.rampHalfWidth},
    };
    const RayCollision rampCol = GetRayCollisionBox(localRay, localRampBox);
    if (rampCol.hit && rampCol.distance >= 0.0f && rampCol.distance < bestT) {
        hit = true;
        bestT = rampCol.distance;
        const float cpInv = std::cos(pitch);
        const float spInv = std::sin(pitch);
        bestNormal = Vector3{rampCol.normal.x * cpInv - rampCol.normal.y * spInv,
                             rampCol.normal.x * spInv + rampCol.normal.y * cpInv,
                             rampCol.normal.z};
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
        const bool groundFacade = isSideSolid &&
                                  piece->center.y - piece->half.y < kRobotTopHeight - 0.05f &&
                                  piece->center.y + piece->half.y > 0.1f;
        piece->affectsNavigation = standsOnGround || isRamp || groundFacade ||
                                   piece->type == PieceType::HighwayDeck;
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

    // 1. Boundary walls: clamp inside the inner faces.
    const float limit = half - kWallThickness * 0.5f - radius;
    position.x = std::max(-limit, std::min(limit, position.x));
    position.z = std::max(-limit, std::min(limit, position.z));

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
        const float rx0 = basement_.rampBottomX;
        const float rx1 = basement_.rampTopX;
        const float rz = basement_.rampZ;
        const float rhw = basement_.rampHalfWidth;
        constexpr float kWallHalf = 0.4f;

        if (position.y < basement_.ceilingY + 0.35f) {
            // Underground: stay inside the 4-block concrete basement walls.
            position.x = std::clamp(position.x, xMin + radius, xMax - radius);
            position.z = std::clamp(position.z, zMin + radius, zMax - radius);

            // Support pillars.
            const float pHalf = basement_.pillarSize * 0.5f;
            for (const Vector3& pillar : basement_.pillars) {
                geom::pushOutCircleObbXz(position, radius, pillar,
                                         Vector3{pHalf, 0.0f, pHalf}, 0.0f);
            }

            // Ramp north & south retaining walls (bound only the ramp wedge
            // [rx0-0.8 .. rx1+0.8] so the expanded east wing stays wide open).
            const float wallLen = (rx1 - rx0) + 1.6f;
            const float wallMidX = (rx0 + rx1) * 0.5f;
            geom::pushOutCircleObbXz(
                position, radius, Vector3{wallMidX, 0.0f, rz - rhw - kWallHalf},
                Vector3{wallLen * 0.5f, 0.0f, kWallHalf}, 0.0f);
            geom::pushOutCircleObbXz(
                position, radius, Vector3{wallMidX, 0.0f, rz + rhw + kWallHalf},
                Vector3{wallLen * 0.5f, 0.0f, kWallHalf}, 0.0f);

            // Solid concrete closure wall behind the top of the ramp (x in [rx1, rx1+0.8]).
            if (position.y < -1.2f) {
                geom::pushOutCircleObbXz(
                    position, radius, Vector3{rx1 + kWallHalf, 0.0f, rz},
                    Vector3{kWallHalf, 0.0f, rhw + kWallHalf * 2.0f}, 0.0f);
            }
        } else if (position.y < 1.15f) {
            // Street level: concrete safety parapets around the 3 drop-off sides
            // of the ramp trench (north, south, and west; east mouth at rx1 is open).
            const float wallLen = (rx1 - rx0) + 0.8f;
            const float wallMidX = (rx0 - 0.8f + rx1) * 0.5f;
            geom::pushOutCircleObbXz(
                position, radius, Vector3{wallMidX, 0.0f, rz - rhw - kWallHalf},
                Vector3{wallLen * 0.5f, 0.0f, kWallHalf}, 0.0f);
            geom::pushOutCircleObbXz(
                position, radius, Vector3{wallMidX, 0.0f, rz + rhw + kWallHalf},
                Vector3{wallLen * 0.5f, 0.0f, kWallHalf}, 0.0f);
            geom::pushOutCircleObbXz(
                position, radius, Vector3{rx0 - kWallHalf, 0.0f, rz},
                Vector3{kWallHalf, 0.0f, rhw + kWallHalf * 2.0f}, 0.0f);
        }
    }

    // 6. North AI Military Base & East Weapons Factory Compound.
    if (militaryBase_ != nullptr && militaryBase_->enabled()) {
        militaryBase_->collide(position, radius, bodyTop);
    }
    if (weaponsFactory_ != nullptr && weaponsFactory_->enabled()) {
        weaponsFactory_->collide(position, radius, bodyTop);
    }
    return contacted;
}

float Arena::floorGroundHeight(const Vector3& pos, float bodyY, float stepUp) const {
    float ground = 0.0f;
    if (militaryBase_ != nullptr && militaryBase_->enabled()) {
        ground = std::max(ground, militaryBase_->groundHeight(pos, bodyY, stepUp, nullptr));
    }
    if (weaponsFactory_ != nullptr && weaponsFactory_->enabled()) {
        ground = std::max(ground, weaponsFactory_->groundHeight(pos, bodyY, stepUp, nullptr));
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
    if (position.x < -limit || position.x > limit || position.z < -limit ||
        position.z > limit) {
        return true;
    }
    if (militaryBase_ != nullptr && militaryBase_->enabled() &&
        militaryBase_->isBlockedXZ(position, radius, 0.0f, bodyTop)) {
        return true;
    }
    if (weaponsFactory_ != nullptr && weaponsFactory_->enabled() &&
        weaponsFactory_->isBlockedXZ(position, radius, 0.0f, bodyTop)) {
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
    if (position.x < -limit || position.x > limit || position.z < -limit ||
        position.z > limit) {
        return true;
    }
    if (militaryBase_ != nullptr && militaryBase_->enabled() &&
        militaryBase_->isBlockedXZ(position, radius, levelY, bodyTop)) {
        return true;
    }
    if (weaponsFactory_ != nullptr && weaponsFactory_->enabled() &&
        weaponsFactory_->isBlockedXZ(position, radius, levelY, bodyTop)) {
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

void Arena::draw(const LightingSystem* lighting, const Vector3* cameraPos) const {
    const float half = arenaSize_ * 0.5f;

    // Multi-surface baked ground cache: brownish wasteland sand base + smooth
    // triangulated sand dunes (SurfaceKind::Sand), cracked asphalt roads
    // (SurfaceKind::Asphalt), continuous beveled concrete sidewalks & curbs
    // (SurfaceKind::Sidewalk / Concrete), flush painted lane lines & crosswalks
    // (SurfaceKind::Default), and concrete perimeter walls.
    if (lighting != nullptr && lighting->isReady()) {
        if (drawCache_ == nullptr) {
            auto cache = std::make_unique<StaticCubeMeshCache>();
            struct MeshAccum {
                std::vector<float> pos;
                std::vector<float> nrm;
                std::vector<float> uv;
                std::vector<unsigned char> col;
                std::vector<unsigned short> idx;
            };
            MeshAccum acc[kSurfaceKindCount];

            const auto pushVert = [&](SurfaceKind sk, const Vector3& p,
                                      const Vector3& n, float u, float v,
                                      Color c) -> unsigned short {
                MeshAccum& a = acc[static_cast<int>(sk)];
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
                return id;
            };

            const auto appendBox = [&](SurfaceKind sk, const Vector3& center,
                                       const Vector3& size, Color color,
                                       float yaw = 0.0f, float taper = 1.0f) {
                MeshAccum& a = acc[static_cast<int>(sk)];
                // Guard against 16-bit index overflow on huge maps.
                if (a.pos.size() / 3 + LightingSystem::kCubeVertexCount >= 65500) return;
                const float tile = LightingSystem::tileSizeFor(sk);
                // Hidden-face culling: skip underground bottom faces for ground-seated
                // sidewalks, curbs, perimeter walls, and basement foundations.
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
                    a.pos.push_back(p[i].x);
                    a.pos.push_back(p[i].y);
                    a.pos.push_back(p[i].z);
                    a.nrm.push_back(n[i].x);
                    a.nrm.push_back(n[i].y);
                    a.nrm.push_back(n[i].z);
                    a.uv.push_back(t[i].x);
                    a.uv.push_back(t[i].y);
                    a.col.push_back(static_cast<unsigned char>(std::clamp(color.r * baseGrime, 0.0f, 255.0f)));
                    a.col.push_back(static_cast<unsigned char>(std::clamp(color.g * baseGrime, 0.0f, 255.0f)));
                    a.col.push_back(static_cast<unsigned char>(std::clamp(color.b * baseGrime, 0.0f, 255.0f)));
                    a.col.push_back(color.a);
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

            const auto appendTopQuad = [&](SurfaceKind sk, float x0, float x1,
                                           float z0, float z1, float y, Color c) {
                if (x1 - x0 <= 1e-4f || z1 - z0 <= 1e-4f) return;
                MeshAccum& a = acc[static_cast<int>(sk)];
                if (a.pos.size() / 3 + 4 >= 65500) return;
                const float tile = LightingSystem::tileSizeFor(sk);
                const Vector3 up{0.0f, 1.0f, 0.0f};
                const unsigned short v0 = pushVert(sk, {x0, y, z1}, up, x0 / tile, z1 / tile, c);
                const unsigned short v1 = pushVert(sk, {x1, y, z1}, up, x1 / tile, z1 / tile, c);
                const unsigned short v2 = pushVert(sk, {x1, y, z0}, up, x1 / tile, z0 / tile, c);
                const unsigned short v3 = pushVert(sk, {x0, y, z0}, up, x0 / tile, z0 / tile, c);
                a.idx.push_back(v0); a.idx.push_back(v1); a.idx.push_back(v2);
                a.idx.push_back(v0); a.idx.push_back(v2); a.idx.push_back(v3);
            };

            const auto appendBottomQuad = [&](SurfaceKind sk, float x0, float x1,
                                              float z0, float z1, float y, Color c) {
                if (x1 - x0 <= 1e-4f || z1 - z0 <= 1e-4f) return;
                MeshAccum& a = acc[static_cast<int>(sk)];
                if (a.pos.size() / 3 + 4 >= 65500) return;
                const float tile = LightingSystem::tileSizeFor(sk);
                const Vector3 dn{0.0f, -1.0f, 0.0f};
                const unsigned short v0 = pushVert(sk, {x0, y, z0}, dn, x0 / tile, z0 / tile, c);
                const unsigned short v1 = pushVert(sk, {x1, y, z0}, dn, x1 / tile, z0 / tile, c);
                const unsigned short v2 = pushVert(sk, {x1, y, z1}, dn, x1 / tile, z1 / tile, c);
                const unsigned short v3 = pushVert(sk, {x0, y, z1}, dn, x0 / tile, z1 / tile, c);
                a.idx.push_back(v0); a.idx.push_back(v1); a.idx.push_back(v2);
                a.idx.push_back(v0); a.idx.push_back(v2); a.idx.push_back(v3);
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
                const float hx0 = basement_.rampBottomX;
                const float hx1 = basement_.rampTopX;
                const float hz0 = basement_.rampZ - basement_.rampHalfWidth;
                const float hz1 = basement_.rampZ + basement_.rampHalfWidth;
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

            // 1. Brownish sand base ground with subtle large-scale tonal drift
            //    (replaces flat pitch-black floor + green grass squares).
            {
                const Color sandBase = ColorHex(kColSand);
                const float tile = LightingSystem::tileSizeFor(SurfaceKind::Sand);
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
                const Vector3 up{0.0f, 1.0f, 0.0f};
                const unsigned short baseV =
                    static_cast<unsigned short>(acc[static_cast<int>(SurfaceKind::Sand)].pos.size() / 3);
                for (int iz = 0; iz <= gridN; ++iz) {
                    const float z = -half + static_cast<float>(iz) * step;
                    for (int ix = 0; ix <= gridN; ++ix) {
                        const float x = -half + static_cast<float>(ix) * step;
                        pushVert(SurfaceKind::Sand, {x, 0.0f, z}, up,
                                 x / tile, z / tile, sandColorAt(x, z));
                    }
                }
                const int stride = gridN + 1;
                auto& sIdx = acc[static_cast<int>(SurfaceKind::Sand)].idx;
                for (int iz = 0; iz < gridN; ++iz) {
                    const float cz0 = -half + static_cast<float>(iz) * step;
                    const float cz1 = cz0 + step;
                    for (int ix = 0; ix < gridN; ++ix) {
                        const float cx0 = -half + static_cast<float>(ix) * step;
                        const float cx1 = cx0 + step;
                        const bool hitsRamp =
                            basement_.enabled &&
                            cx1 > basement_.rampBottomX && cx0 < basement_.rampTopX &&
                            cz1 > basement_.rampZ - basement_.rampHalfWidth &&
                            cz0 < basement_.rampZ + basement_.rampHalfWidth;
                        if (hitsRamp) {
                            emitRectAroundRamp(cx0, cx1, cz0, cz1,
                                               [&](float sx0, float sx1, float sz0, float sz1) {
                                                   const float mx = (sx0 + sx1) * 0.5f;
                                                   const float mz = (sz0 + sz1) * 0.5f;
                                                   appendTopQuad(SurfaceKind::Sand, sx0, sx1,
                                                                 sz0, sz1, 0.0f,
                                                                 sandColorAt(mx, mz));
                                               });
                            continue;
                        }
                        const unsigned short v00 = static_cast<unsigned short>(baseV + iz * stride + ix);
                        const unsigned short v10 = static_cast<unsigned short>(v00 + 1);
                        const unsigned short v01 = static_cast<unsigned short>(v00 + stride);
                        const unsigned short v11 = static_cast<unsigned short>(v01 + 1);
                        sIdx.push_back(v01); sIdx.push_back(v11); sIdx.push_back(v10);
                        sIdx.push_back(v01); sIdx.push_back(v10); sIdx.push_back(v00);
                    }
                }
            }

            // 2. Smooth continuous triangulated brownish sand dunes (replaces
            //    chunky 2m x 2m stairstep hill columns).
            if (!hills_.empty()) {
                const Color sandBase = ColorHex(kColSand);
                const float tile = LightingSystem::tileSizeFor(SurfaceKind::Sand);
                for (const HillSpec& hill : hills_) {
                    constexpr int kDuneGrid = 14;
                    const float span = hill.radius * 2.0f;
                    const float step = span / static_cast<float>(kDuneGrid);
                    const float x0 = hill.position.x - hill.radius;
                    const float z0 = hill.position.z - hill.radius;
                    auto& sandAcc = acc[static_cast<int>(SurfaceKind::Sand)];
                    if (sandAcc.pos.size() / 3 + (kDuneGrid + 1) * (kDuneGrid + 1) >= 65500) break;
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
                            pushVert(SurfaceKind::Sand, {x, h + 0.008f, z}, n,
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

            // 4. Concrete perimeter boundary walls.
            const float wallLen = arenaSize_ + kWallThickness * 2.0f;
            const float wallOff = half + kWallThickness * 0.5f;
            const Color wallColor = ColorHex(kColWall);
            appendBox(SurfaceKind::Concrete,
                      Vector3{0.0f, kWallHeight * 0.5f, -wallOff},
                      Vector3{wallLen, kWallHeight, kWallThickness}, wallColor);
            appendBox(SurfaceKind::Concrete,
                      Vector3{0.0f, kWallHeight * 0.5f, wallOff},
                      Vector3{wallLen, kWallHeight, kWallThickness}, wallColor);
            appendBox(SurfaceKind::Concrete,
                      Vector3{-wallOff, kWallHeight * 0.5f, 0.0f},
                      Vector3{kWallThickness, kWallHeight, wallLen}, wallColor);
            appendBox(SurfaceKind::Concrete,
                      Vector3{wallOff, kWallHeight * 0.5f, 0.0f},
                      Vector3{kWallThickness, kWallHeight, wallLen}, wallColor);

            // 5. Central 4-block underground basement (160x120, 12u tall) with
            //    single asphalt access ramp, concrete walls, ceiling beams, and
            //    spaced support pillars.
            if (basement_.enabled) {
                const float xMin = basement_.center.x - basement_.halfX;
                const float xMax = basement_.center.x + basement_.halfX;
                const float zMin = basement_.center.z - basement_.halfZ;
                const float zMax = basement_.center.z + basement_.halfZ;
                const float fy = basement_.floorY;
                const float cy = basement_.ceilingY;
                const float clearH = cy - fy;
                const float rx0 = basement_.rampBottomX;
                const float rx1 = basement_.rampTopX;
                const float rz = basement_.rampZ;
                const float rhw = basement_.rampHalfWidth;

                const Color floorCol = ColorHex(0x9a9ea4);
                const Color ceilCol = ColorHex(0x7d838b);
                const Color wallCol = ColorHex(0x888e96);
                const Color ribCol = ColorHex(0x6e747c);
                const Color pillarCol = ColorHex(0x9ea4ac);
                const Color stripeCol = ColorHex(0xc48c2c);
                const Color laneCol = ColorHex(0xb8a878);

                // Floor slab + subtle central aisle markings.
                appendTopQuad(SurfaceKind::Concrete, xMin, xMax, zMin, zMax, fy, floorCol);
                appendTopQuad(SurfaceKind::Default, xMin + 8.0f, rx0 + 2.0f,
                              rz - rhw, rz - rhw + 0.25f, fy + 0.015f, laneCol);
                appendTopQuad(SurfaceKind::Default, xMin + 8.0f, rx0 + 2.0f,
                              rz + rhw - 0.25f, rz + rhw, fy + 0.015f, laneCol);

                // Ceiling underside (split cleanly around the ramp cutout).
                emitRectAroundRamp(
                    xMin, xMax, zMin, zMax,
                    [&](float sx0, float sx1, float sz0, float sz1) {
                        appendBottomQuad(SurfaceKind::Concrete, sx0, sx1, sz0, sz1,
                                         cy, ceilCol);
                    });

                // Heavy reinforced concrete ceiling beams connecting the 6x6 square pillar grid.
                static constexpr float kBeamCoords[6] = {
                    -76.0f, -46.0f, -16.0f, 16.0f, 46.0f, 76.0f};
                for (float bz : kBeamCoords) {
                    if (bz < zMin + 1.0f || bz > zMax - 1.0f) continue;
                    appendBox(SurfaceKind::Concrete,
                              Vector3{basement_.center.x, cy - 0.35f, bz},
                              Vector3{basement_.halfX * 2.0f, 0.7f, 1.1f}, ribCol);
                }
                for (float bx : kBeamCoords) {
                    if (bx < xMin + 1.0f || bx > xMax - 1.0f) continue;
                    if (bx >= rx0 - 1.0f && bx <= rx1 + 1.0f) {
                        // Split around the ramp opening.
                        const float nLen = (rz - rhw) - zMin;
                        const float sLen = zMax - (rz + rhw);
                        appendBox(SurfaceKind::Concrete,
                                  Vector3{bx, cy - 0.35f, zMin + nLen * 0.5f},
                                  Vector3{1.1f, 0.7f, nLen}, ribCol);
                        appendBox(SurfaceKind::Concrete,
                                  Vector3{bx, cy - 0.35f, rz + rhw + sLen * 0.5f},
                                  Vector3{1.1f, 0.7f, sLen}, ribCol);
                    } else {
                        appendBox(SurfaceKind::Concrete,
                                  Vector3{bx, cy - 0.35f, basement_.center.z},
                                  Vector3{1.1f, 0.7f, basement_.halfZ * 2.0f}, ribCol);
                    }
                }

                // Four concrete perimeter walls + vertical structural buttresses.
                const float totalWallH = -fy;
                const float wallMidY = fy * 0.5f;
                appendBox(SurfaceKind::Concrete,
                          Vector3{xMin - 0.6f, wallMidY, basement_.center.z},
                          Vector3{1.2f, totalWallH, basement_.halfZ * 2.0f + 2.4f},
                          wallCol);
                appendBox(SurfaceKind::Concrete,
                          Vector3{xMax + 0.6f, wallMidY, basement_.center.z},
                          Vector3{1.2f, totalWallH, basement_.halfZ * 2.0f + 2.4f},
                          wallCol);
                appendBox(SurfaceKind::Concrete,
                          Vector3{basement_.center.x, wallMidY, zMin - 0.6f},
                          Vector3{basement_.halfX * 2.0f, totalWallH, 1.2f}, wallCol);
                appendBox(SurfaceKind::Concrete,
                          Vector3{basement_.center.x, wallMidY, zMax + 0.6f},
                          Vector3{basement_.halfX * 2.0f, totalWallH, 1.2f}, wallCol);

                for (float bx = xMin + 16.0f; bx <= xMax - 16.0f; bx += 20.0f) {
                    appendBox(SurfaceKind::Concrete, Vector3{bx, fy + clearH * 0.5f, zMin + 0.35f},
                              Vector3{1.0f, clearH, 0.7f}, ribCol);
                    appendBox(SurfaceKind::Concrete, Vector3{bx, fy + clearH * 0.5f, zMax - 0.35f},
                              Vector3{1.0f, clearH, 0.7f}, ribCol);
                }
                for (float bz = zMin + 15.0f; bz <= zMax - 15.0f; bz += 20.0f) {
                    appendBox(SurfaceKind::Concrete, Vector3{xMin + 0.35f, fy + clearH * 0.5f, bz},
                              Vector3{0.7f, clearH, 1.0f}, ribCol);
                    if (std::fabs(bz - rz) > rhw + 2.0f) {
                        appendBox(SurfaceKind::Concrete, Vector3{xMax - 0.35f, fy + clearH * 0.5f, bz},
                                  Vector3{0.7f, clearH, 1.0f}, ribCol);
                    }
                }

                // Spaced concrete support pillars with chamfered plinth,
                // hazard safety band, and flared ceiling capital.
                const float ps = basement_.pillarSize;
                for (const Vector3& p : basement_.pillars) {
                    appendBox(SurfaceKind::Concrete, Vector3{p.x, fy + clearH * 0.5f, p.z},
                              Vector3{ps, clearH, ps}, pillarCol);
                    appendBox(SurfaceKind::Concrete, Vector3{p.x, fy + 0.45f, p.z},
                              Vector3{ps + 0.55f, 0.9f, ps + 0.55f}, ribCol, 0.0f, 0.85f);
                    appendBox(SurfaceKind::Concrete, Vector3{p.x, cy - 0.45f, p.z},
                              Vector3{ps + 0.7f, 0.9f, ps + 0.7f}, ribCol);
                    appendBox(SurfaceKind::Default, Vector3{p.x, fy + 2.0f, p.z},
                              Vector3{ps + 0.06f, 0.45f, ps + 0.06f}, stripeCol);
                }

                // Single sloped asphalt access ramp from (rx1, 0) down to (rx0, fy).
                {
                    const float run = rx1 - rx0;
                    const float rise = -fy;
                    const float slopeLen = std::sqrt(run * run + rise * rise);
                    const Vector3 rampNorm = Vector3Normalize(Vector3{-rise, run, 0.0f});
                    const float tile = LightingSystem::tileSizeFor(SurfaceKind::Asphalt);
                    auto& aAcc = acc[static_cast<int>(SurfaceKind::Asphalt)];
                    const float yTop = 0.025f;
                    const float yBot = fy + 0.025f;
                    const unsigned short rv0 =
                        pushVert(SurfaceKind::Asphalt, {rx0, yBot, rz + rhw}, rampNorm,
                                 0.0f, (rz + rhw) / tile, roadColor);
                    const unsigned short rv1 =
                        pushVert(SurfaceKind::Asphalt, {rx1, yTop, rz + rhw}, rampNorm,
                                 slopeLen / tile, (rz + rhw) / tile, roadColor);
                    const unsigned short rv2 =
                        pushVert(SurfaceKind::Asphalt, {rx1, yTop, rz - rhw}, rampNorm,
                                 slopeLen / tile, (rz - rhw) / tile, roadColor);
                    const unsigned short rv3 =
                        pushVert(SurfaceKind::Asphalt, {rx0, yBot, rz - rhw}, rampNorm,
                                 0.0f, (rz - rhw) / tile, roadColor);
                    aAcc.idx.push_back(rv0); aAcc.idx.push_back(rv1); aAcc.idx.push_back(rv2);
                    aAcc.idx.push_back(rv0); aAcc.idx.push_back(rv2); aAcc.idx.push_back(rv3);

                    // Flush ramp safety stripe dashes down the center of the slope.
                    for (int s = 0; s < 5; ++s) {
                        const float t0 = 0.08f + static_cast<float>(s) * 0.19f;
                        const float t1 = t0 + 0.10f;
                        const float sx0 = rx0 + run * t0;
                        const float sx1 = rx0 + run * t1;
                        const float sy0 = yBot + rise * t0 + 0.03f;
                        const float sy1 = yBot + rise * t1 + 0.03f;
                        auto& dAcc = acc[static_cast<int>(SurfaceKind::Default)];
                        const unsigned short mv0 = pushVert(SurfaceKind::Default,
                            {sx0, sy0, rz + 0.16f}, rampNorm, 0.0f, 0.0f, stripeCol);
                        const unsigned short mv1 = pushVert(SurfaceKind::Default,
                            {sx1, sy1, rz + 0.16f}, rampNorm, 1.0f, 0.0f, stripeCol);
                        const unsigned short mv2 = pushVert(SurfaceKind::Default,
                            {sx1, sy1, rz - 0.16f}, rampNorm, 1.0f, 1.0f, stripeCol);
                        const unsigned short mv3 = pushVert(SurfaceKind::Default,
                            {sx0, sy0, rz - 0.16f}, rampNorm, 0.0f, 1.0f, stripeCol);
                        dAcc.idx.push_back(mv0); dAcc.idx.push_back(mv1); dAcc.idx.push_back(mv2);
                        dAcc.idx.push_back(mv0); dAcc.idx.push_back(mv2); dAcc.idx.push_back(mv3);
                    }
                }

                // Ramp retaining walls: bound the ramp wedge [rx0-0.8..rx1+0.8]
                // so the expanded east wing stays open, plus street safety parapets.
                const float underLen = (rx1 - rx0) + 1.6f;
                const float underMidX = (rx0 + rx1) * 0.5f;
                appendBox(SurfaceKind::Concrete,
                          Vector3{underMidX, (cy + fy) * 0.5f, rz - rhw - 0.4f},
                          Vector3{underLen, cy - fy, 0.8f}, wallCol);
                appendBox(SurfaceKind::Concrete,
                          Vector3{underMidX, (cy + fy) * 0.5f, rz + rhw + 0.4f},
                          Vector3{underLen, cy - fy, 0.8f}, wallCol);
                const float paraLen = (rx1 - rx0) + 0.8f;
                const float paraMidX = (rx0 - 0.8f + rx1) * 0.5f;
                appendBox(SurfaceKind::Concrete,
                          Vector3{paraMidX, (1.05f + cy) * 0.5f, rz - rhw - 0.4f},
                          Vector3{paraLen, 1.05f - cy, 0.8f}, wallCol);
                appendBox(SurfaceKind::Concrete,
                          Vector3{paraMidX, (1.05f + cy) * 0.5f, rz + rhw + 0.4f},
                          Vector3{paraLen, 1.05f - cy, 0.8f}, wallCol);
                // West street-level parapet capping the trench drop-off.
                appendBox(SurfaceKind::Concrete,
                          Vector3{rx0 - 0.4f, (1.05f + cy) * 0.5f, rz},
                          Vector3{0.8f, 1.05f - cy, rhw * 2.0f + 1.6f}, wallCol);
                // Solid concrete closure wall beneath the east ramp mouth.
                appendBox(SurfaceKind::Concrete,
                          Vector3{rx1 + 0.4f, (cy + fy) * 0.5f, rz},
                          Vector3{0.8f, cy - fy, rhw * 2.0f + 0.2f}, ribCol);
                // Hazard trim cap along the top of the street safety parapets.
                appendBox(SurfaceKind::Default,
                          Vector3{(rx0 - 0.8f + rx1) * 0.5f, 1.08f, rz - rhw - 0.4f},
                          Vector3{(rx1 - rx0) + 0.8f, 0.12f, 0.86f}, stripeCol);
                appendBox(SurfaceKind::Default,
                          Vector3{(rx0 - 0.8f + rx1) * 0.5f, 1.08f, rz + rhw + 0.4f},
                          Vector3{(rx1 - rx0) + 0.8f, 0.12f, 0.86f}, stripeCol);
                appendBox(SurfaceKind::Default,
                          Vector3{rx0 - 0.4f, 1.08f, rz},
                          Vector3{0.86f, 0.12f, rhw * 2.0f + 1.66f}, stripeCol);
                // Entrance gateway bollards flanking the east ramp mouth.
                appendBox(SurfaceKind::Metal,
                          Vector3{rx1 + 0.4f, 0.9f, rz - rhw - 0.6f},
                          Vector3{0.7f, 1.8f, 0.7f}, ribCol);
                appendBox(SurfaceKind::Metal,
                          Vector3{rx1 + 0.4f, 0.9f, rz + rhw + 0.6f},
                          Vector3{0.7f, 1.8f, 0.7f}, ribCol);
            }

            // Upload each non-empty surface mesh.
            for (int si = 0; si < kSurfaceKindCount; ++si) {
                const MeshAccum& a = acc[si];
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
            drawCache_ = std::move(cache);
        }

        if (drawCache_ != nullptr) {
            for (int si = 0; si < kSurfaceKindCount; ++si) {
                lighting->drawStaticCubeMesh(drawCache_->meshes[si],
                                             static_cast<SurfaceKind>(si));
            }
            // Emissive basement ceiling strip lights, wall sconces & entrance beacons.
            // Skip sealed underground fixtures when the player is far above ground.
            if (basement_.enabled) {
                const bool underground = (cameraPos == nullptr || cameraPos->y < 1.5f);
                const bool nearRamp =
                    cameraPos == nullptr ||
                    (cameraPos->x >= 24.0f && cameraPos->x <= 116.0f &&
                     std::fabs(cameraPos->z - basement_.rampZ) <= 36.0f);
                const Color lampCol = ColorHex(0xffe0a8);
                const Color beaconCol = ColorHex(0xffa030);
                for (const Vector3& lp : basement_.lights) {
                    const bool isEntrance = lp.y > 0.0f;
                    const bool isRampWall =
                        !isEntrance && lp.y < basement_.ceilingY - 0.8f;
                    if (!isEntrance && !underground && !(nearRamp && isRampWall)) {
                        continue;
                    }
                    const Color c = (isEntrance || isRampWall) ? beaconCol : lampCol;
                    const Vector3 sz = isEntrance
                                           ? Vector3{0.48f, 0.36f, 0.48f}
                                           : (isRampWall ? Vector3{1.8f, 0.24f, 0.22f}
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
