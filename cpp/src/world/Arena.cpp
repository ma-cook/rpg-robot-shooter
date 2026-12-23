#include "world/Arena.hpp"

#include "math/Geom.hpp"
#include "robot/RobotFactory.hpp"
#include "world/BuildingFactory.hpp"
#include "world/CityLayout.hpp"
#include "world/LightingSystem.hpp"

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
    roads_.reserve(layout.roads.size());
    grassPatches_.reserve(layout.grass.size());
    for (const CityRoad& road : layout.roads) {
        roads_.push_back(RoadSegment{road.center, road.half, road.yaw});
    }
    for (const CityGrassPatch& patch : layout.grass) {
        grassPatches_.push_back(GrassPatch{patch.center, patch.half});
    }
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
            const float rayMargin = 12.0f;  // permits modest collapse drift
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
        // in the building).
        const bool isSideSolid = isUprightFacadePiece(piece->type);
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
    return contacted;
}

float Arena::floorGroundHeight(const Vector3& pos, float bodyY, float stepUp) const {
    float ground = 0.0f;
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

void Arena::draw(const LightingSystem* lighting) const {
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
                Vector3 p[LightingSystem::kCubeVertexCount];
                Vector3 n[LightingSystem::kCubeVertexCount];
                Vector2 t[LightingSystem::kCubeVertexCount];
                LightingSystem::writeCubeVertices(center, size, yaw, 0.0f, 0.0f,
                                                  tile, taper, p, n, t);
                const unsigned short base = static_cast<unsigned short>(a.pos.size() / 3);
                for (int i = 0; i < LightingSystem::kCubeVertexCount; ++i) {
                    a.pos.push_back(p[i].x);
                    a.pos.push_back(p[i].y);
                    a.pos.push_back(p[i].z);
                    a.nrm.push_back(n[i].x);
                    a.nrm.push_back(n[i].y);
                    a.nrm.push_back(n[i].z);
                    a.uv.push_back(t[i].x);
                    a.uv.push_back(t[i].y);
                    a.col.push_back(color.r);
                    a.col.push_back(color.g);
                    a.col.push_back(color.b);
                    a.col.push_back(color.a);
                }
                for (int f = 0; f < 6; ++f) {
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
                    for (int ix = 0; ix < gridN; ++ix) {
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
                appendTopQuad(SurfaceKind::Asphalt,
                              road.center.x - road.half.x, road.center.x + road.half.x,
                              road.center.z - road.half.z, road.center.z + road.half.z,
                              roadY, roadColor);

                const float length = (alongX ? road.half.x : road.half.z) * 2.0f;
                const float halfW = alongX ? road.half.z : road.half.x;

                // Flush dashed centerlines (outside intersections).
                if (length >= 24.0f) {
                    const float markY = roadY + 0.008f;
                    for (float a = -length * 0.5f + 4.5f; a < length * 0.5f - 4.5f;
                         a += 7.0f) {
                        const float mx = alongX ? road.center.x + a : road.center.x;
                        const float mz = alongX ? road.center.z : road.center.z + a;
                        if (inOtherRoad(mx, mz, 2.2f, &road)) continue;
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
                // roads so sidewalks never block intersections or look like
                // floating bricks.
                const float segStep = 6.0f;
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
                            inOtherRoad(sx, sz, kSidewalkW * 0.55f + 0.4f, &road);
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
