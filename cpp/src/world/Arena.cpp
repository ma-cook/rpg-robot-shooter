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

// Colors
constexpr unsigned int kColRoad  = 0x2a2a2a;  // dark grey
constexpr unsigned int kColWall  = 0x1a1a2e;  // very dark blue-grey
constexpr unsigned int kColGrass = 0x2d5a2d;  // muted green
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
    // Piecewise-constant sample at the owning terrain cell's center — the
    // exact top face the baked terrain cubes render.
    const float cell = kHillCellSize;
    const float cx = std::floor(pos.x / cell) * cell + cell * 0.5f;
    const float cz = std::floor(pos.z / cell) * cell + cell * 0.5f;
    float height = 0.0f;
    for (const HillSpec& hill : hills_) {
        const float dx = cx - hill.position.x;
        const float dz = cz - hill.position.z;
        const float dist = std::sqrt(dx * dx + dz * dz);
        if (dist >= hill.radius) continue;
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
                                  piece->type == PieceType::CarWreck;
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

    const float half = arenaSize_ * 0.5f;
    const float horizontalDistance =
        std::max(std::fabs(direction.x), std::fabs(direction.z)) * maxDistance;
    const int steps = std::max(1, static_cast<int>(std::ceil(horizontalDistance / 12.0f)));
    for (int step = 0; step <= steps; ++step) {
        const float t = maxDistance * static_cast<float>(step) / static_cast<float>(steps);
        const float x = origin.x + direction.x * t;
        const float z = origin.z + direction.z * t;
        const int cx = static_cast<int>(std::floor((x + half) / kGridCellSize));
        const int cz = static_cast<int>(std::floor((z + half) / kGridCellSize));
        // Adjacent cells protect against crossing a cell corner between ray
        // samples; expanded piece bounds cover geometry close to cell edges.
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                const int gx = cx + dx;
                const int gz = cz + dz;
                if (gx < 0 || gx >= gridDim_ || gz < 0 || gz >= gridDim_) continue;
                for (size_t index : rayGrid_[static_cast<size_t>(gz * gridDim_ + gx)]) {
                    if (index >= rayVisitStamp_.size() ||
                        rayVisitStamp_[index] == rayQueryStamp_) continue;
                    rayVisitStamp_[index] = rayQueryStamp_;
                    rayScratch_.push_back(rayPieces_[index]);
                }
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

    // Every ground box: base slab, roads, grass grid, boundary walls. Shared
    // by the baked mesh path and the per-cube fallback so they stay identical.
    const auto forEachGroundBox = [&](auto&& emit) {
        emit(Vector3{0.0f, -0.01f, 0.0f},
             Vector3{arenaSize_, 0.02f, arenaSize_}, ColorHex(0x08080a));

        const Color roadColor = ColorHex(kColRoad);
        for (const auto& road : roads_) {
            emit(road.center, Vector3{road.half.x * 2.0f, 0.02f, road.half.z * 2.0f},
                 roadColor);
        }

        const Color grassColor = ColorHex(kColGrass);
        for (const auto& patch : grassPatches_) {
            emit(patch.center, Vector3{patch.half.x * 2.0f, 0.02f, patch.half.z * 2.0f},
                 grassColor);
        }

        // Terrain hill cubes: one column per 2 m cell whose sampled height is
        // meaningful, spanning below ground so adjacent cells never show seams.
        if (!hills_.empty()) {
            float minX = 1e30f, maxX = -1e30f, minZ = 1e30f, maxZ = -1e30f;
            for (const HillSpec& hill : hills_) {
                minX = std::min(minX, hill.position.x - hill.radius - kHillCellSize);
                maxX = std::max(maxX, hill.position.x + hill.radius + kHillCellSize);
                minZ = std::min(minZ, hill.position.z - hill.radius - kHillCellSize);
                maxZ = std::max(maxZ, hill.position.z + hill.radius + kHillCellSize);
            }
            const Color dirtColor = ColorHex(0x3e4a38);
            for (float cx = minX; cx < maxX; cx += kHillCellSize) {
                for (float cz = minZ; cz < maxZ; cz += kHillCellSize) {
                    const Vector3 cellCenter{std::floor(cx / kHillCellSize) * kHillCellSize +
                                                 kHillCellSize * 0.5f,
                                             0.0f,
                                             std::floor(cz / kHillCellSize) * kHillCellSize +
                                                 kHillCellSize * 0.5f};
                    const float h = hillGroundHeight(cellCenter);
                    if (h <= 0.06f) continue;
                    emit(cellCenter, Vector3{kHillCellSize, h + 0.8f, kHillCellSize},
                         dirtColor);
                }
            }
        }

        // Boundary walls
        const float wallLen = arenaSize_ + kWallThickness * 2.0f;
        const float wallOff = half + kWallThickness * 0.5f;
        const Color wallColor = ColorHex(kColWall);

        emit(Vector3{0.0f, kWallHeight * 0.5f, -wallOff},
             Vector3{wallLen, kWallHeight, kWallThickness}, wallColor);
        emit(Vector3{0.0f, kWallHeight * 0.5f, wallOff},
             Vector3{wallLen, kWallHeight, kWallThickness}, wallColor);
        emit(Vector3{-wallOff, kWallHeight * 0.5f, 0.0f},
             Vector3{kWallThickness, kWallHeight, wallLen}, wallColor);
        emit(Vector3{wallOff, kWallHeight * 0.5f, 0.0f},
             Vector3{kWallThickness, kWallHeight, wallLen}, wallColor);
    };

    // The ground never changes: bake it into one world-space mesh on the
    // first lit draw (thousands of grass/road cubes on the big survival map
    // collapse into a single DrawMesh).
    if (lighting != nullptr && lighting->isReady()) {
        if (drawCache_ == nullptr) {
            auto cache = std::make_unique<StaticCubeMeshCache>();
            std::vector<float> pos;
            std::vector<float> nrm;
            std::vector<float> uv;
            std::vector<unsigned char> col;
            int faces = 0;
            const auto bake = [&](const Vector3& center, const Vector3& size,
                                  Color color) {
                Vector3 p[LightingSystem::kCubeVertexCount];
                Vector3 n[LightingSystem::kCubeVertexCount];
                Vector2 t[LightingSystem::kCubeVertexCount];
                LightingSystem::writeCubeVertices(center, size, 0.0f, 0.0f, 0.0f, 1.0f,
                                                  1.0f, p, n, t);
                for (int i = 0; i < LightingSystem::kCubeVertexCount; ++i) {
                    pos.push_back(p[i].x);
                    pos.push_back(p[i].y);
                    pos.push_back(p[i].z);
                    nrm.push_back(n[i].x);
                    nrm.push_back(n[i].y);
                    nrm.push_back(n[i].z);
                    uv.push_back(t[i].x);
                    uv.push_back(t[i].y);
                    col.push_back(color.r);
                    col.push_back(color.g);
                    col.push_back(color.b);
                    col.push_back(color.a);
                }
                faces += 6;
            };
            forEachGroundBox(bake);

            if (faces > 0) {
                const int vertices = faces * 4;
                Mesh mesh{};
                mesh.vertexCount = vertices;
                mesh.triangleCount = faces * 2;
                mesh.vertices = static_cast<float*>(
                    RL_MALLOC(static_cast<size_t>(vertices) * 3 * sizeof(float)));
                mesh.normals = static_cast<float*>(
                    RL_MALLOC(static_cast<size_t>(vertices) * 3 * sizeof(float)));
                mesh.texcoords = static_cast<float*>(
                    RL_MALLOC(static_cast<size_t>(vertices) * 2 * sizeof(float)));
                mesh.colors = static_cast<unsigned char*>(
                    RL_MALLOC(static_cast<size_t>(vertices) * 4 * sizeof(unsigned char)));
                mesh.indices = static_cast<unsigned short*>(
                    RL_MALLOC(static_cast<size_t>(faces) * 6 * sizeof(unsigned short)));
                std::memcpy(mesh.vertices, pos.data(),
                            static_cast<size_t>(vertices) * 3 * sizeof(float));
                std::memcpy(mesh.normals, nrm.data(),
                            static_cast<size_t>(vertices) * 3 * sizeof(float));
                std::memcpy(mesh.texcoords, uv.data(),
                            static_cast<size_t>(vertices) * 2 * sizeof(float));
                std::memcpy(mesh.colors, col.data(),
                            static_cast<size_t>(vertices) * 4 * sizeof(unsigned char));
                for (int f = 0; f < faces; ++f) {
                    const unsigned short base = static_cast<unsigned short>(f * 4);
                    mesh.indices[f * 6 + 0] = base;
                    mesh.indices[f * 6 + 1] = static_cast<unsigned short>(base + 1);
                    mesh.indices[f * 6 + 2] = static_cast<unsigned short>(base + 2);
                    mesh.indices[f * 6 + 3] = base;
                    mesh.indices[f * 6 + 4] = static_cast<unsigned short>(base + 2);
                    mesh.indices[f * 6 + 5] = static_cast<unsigned short>(base + 3);
                }
                UploadMesh(&mesh, false);
                cache->meshes[static_cast<int>(SurfaceKind::Default)] = mesh;
                drawCache_ = std::move(cache);
            }
        }
        if (drawCache_ != nullptr) {
            lighting->drawStaticCubeMesh(
                drawCache_->meshes[static_cast<int>(SurfaceKind::Default)],
                SurfaceKind::Default);
            return;
        }
    }

    const auto box = [&](const Vector3& center, const Vector3& size, Color color) {
        if (lighting != nullptr) {
            lighting->drawCube(center, size, color);
        } else {
            DrawCube(center, size.x, size.y, size.z, color);
        }
    };

    forEachGroundBox(box);
}
