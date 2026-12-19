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

// Colors
constexpr unsigned int kColRoad  = 0x2a2a2a;  // dark grey
constexpr unsigned int kColWall  = 0x1a1a2e;  // very dark blue-grey
constexpr unsigned int kColGrass = 0x2d5a2d;  // muted green
}  // namespace

Arena::Arena() : grid_(kGridDim * kGridDim) {
    const float half = kArenaSize * 0.5f;

    // --- Boundary walls ------------------------------------------------------
    const float wallLen = kArenaSize + kWallThickness * 2.0f;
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
    roads_.reserve(layout.roads.size());
    grassPatches_.reserve(layout.grass.size());
    for (const CityRoad& road : layout.roads) {
        roads_.push_back(RoadSegment{road.center, road.half, road.yaw});
    }
    for (const CityGrassPatch& patch : layout.grass) {
        grassPatches_.push_back(GrassPatch{patch.center, patch.half});
    }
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
    const float half = kArenaSize * 0.5f;
    const float ex = std::fabs(box.cosYaw) * box.half.x + std::fabs(box.sinYaw) * box.half.z;
    const float ez = std::fabs(box.sinYaw) * box.half.x + std::fabs(box.cosYaw) * box.half.z;
    const auto cellIndex = [&](float v) {
        return std::clamp(static_cast<int>(std::floor((v + half) / kGridCellSize)), 0,
                          kGridDim - 1);
    };
    const int x0 = cellIndex(box.center.x - ex);
    const int x1 = cellIndex(box.center.x + ex);
    const int z0 = cellIndex(box.center.z - ez);
    const int z1 = cellIndex(box.center.z + ez);
    for (int z = z0; z <= z1; ++z) {
        for (int x = x0; x <= x1; ++x) {
            grid_[static_cast<size_t>(z * kGridDim + x)].push_back(index);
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

    const float half = kArenaSize * 0.5f;
    const auto cellIndex = [&](float v) {
        return static_cast<int>(std::floor((v + half) / kGridCellSize));
    };
    const int x0 = std::max(cellIndex(pos.x - radius), 0);
    const int x1 = std::min(cellIndex(pos.x + radius), kGridDim - 1);
    const int z0 = std::max(cellIndex(pos.z - radius), 0);
    const int z1 = std::min(cellIndex(pos.z + radius), kGridDim - 1);
    if (x0 > x1 || z0 > z1) return queryScratch_;

    for (int z = z0; z <= z1; ++z) {
        for (int x = x0; x <= x1; ++x) {
            for (size_t index : grid_[static_cast<size_t>(z * kGridDim + x)]) {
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
        const bool groundRubble =
            piece->type == PieceType::Rubble && piece->center.y - piece->half.y < 2.0f;
        const bool standsOnGround = piece->type == PieceType::Foundation ||
                                    piece->type == PieceType::FoundationStep ||
                                    piece->type == PieceType::Pillar || groundRubble;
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

BuildingPiece* Arena::collide(Vector3& position, float radius, float bodyTop) const {
    const float half = kArenaSize * 0.5f;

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
    const float half = kArenaSize * 0.5f;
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
    const float half = kArenaSize * 0.5f;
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
    const float half = kArenaSize * 0.5f;

    const auto box = [&](const Vector3& center, const Vector3& size, Color color) {
        if (lighting != nullptr) {
            lighting->drawCube(center, size, color);
        } else {
            DrawCube(center, size.x, size.y, size.z, color);
        }
    };

    // Ground base is a thin box so it goes through the lit-cube path.
    box(Vector3{0.0f, -0.01f, 0.0f},
        Vector3{kArenaSize, 0.02f, kArenaSize}, ColorHex(0x08080a));

    const Color roadColor = ColorHex(kColRoad);
    for (const auto& road : roads_) {
        box(road.center, Vector3{road.half.x * 2.0f, 0.02f, road.half.z * 2.0f},
            roadColor);
    }

    const Color grassColor = ColorHex(kColGrass);
    for (const auto& patch : grassPatches_) {
        box(patch.center, Vector3{patch.half.x * 2.0f, 0.02f, patch.half.z * 2.0f},
            grassColor);
    }

    // Boundary walls
    const float wallLen = kArenaSize + kWallThickness * 2.0f;
    const float wallOff = half + kWallThickness * 0.5f;
    const Color wallColor = ColorHex(kColWall);

    box(Vector3{0.0f, kWallHeight * 0.5f, -wallOff},
        Vector3{wallLen, kWallHeight, kWallThickness}, wallColor);
    box(Vector3{0.0f, kWallHeight * 0.5f, wallOff},
        Vector3{wallLen, kWallHeight, kWallThickness}, wallColor);
    box(Vector3{-wallOff, kWallHeight * 0.5f, 0.0f},
        Vector3{kWallThickness, kWallHeight, wallLen}, wallColor);
    box(Vector3{wallOff, kWallHeight * 0.5f, 0.0f},
        Vector3{kWallThickness, kWallHeight, wallLen}, wallColor);
}
