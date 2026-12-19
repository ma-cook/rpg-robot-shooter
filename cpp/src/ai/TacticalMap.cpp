#include "ai/TacticalMap.hpp"

#include <algorithm>
#include <limits>
#include <queue>

#include "math/Geom.hpp"
#include "robot/RobotFactory.hpp"
#include "world/Arena.hpp"
#include "world/BuildingFactory.hpp"
#include "world/Highway.hpp"

namespace {
constexpr float kSqrt2 = 1.41421356f;
constexpr int kGridSearchRadius = 7;
constexpr float kGroundBlockerEpsilon = 1e-3f;

struct OpenNode {
    float f;
    int cell;
};

struct OpenNodeGreater {
    bool operator()(const OpenNode& a, const OpenNode& b) const { return a.f > b.f; }
};
}  // namespace

void TacticalMap::configure(const Arena* arena, const std::vector<Building>* buildings,
                            const Highway* highway) {
    arena_ = arena;
    buildings_ = buildings;
    highway_ = highway;
    ready_ = false;
    groundBlockerCount_ = -1;
    coverPoints_.clear();
    refreshIfNeeded();
}

bool TacticalMap::inBounds(int cx, int cz) const {
    return cx >= 0 && cx < cellsX_ && cz >= 0 && cz < cellsZ_;
}

bool TacticalMap::walkableCell(int cx, int cz) const {
    return inBounds(cx, cz) && walkable_[static_cast<size_t>(index(cx, cz))] != 0;
}

bool TacticalMap::deckWalkableCell(int cx, int cz) const {
    return inBounds(cx, cz) && deckWalkable_[static_cast<size_t>(index(cx, cz))] != 0;
}

Vector3 TacticalMap::cellCenter(int cx, int cz) const {
    return Vector3{-kNavHalfExtent + (static_cast<float>(cx) + 0.5f) * kCellSize, 0.0f,
                   -kNavHalfExtent + (static_cast<float>(cz) + 0.5f) * kCellSize};
}

bool TacticalMap::isWalkable(const Vector3& point) const {
    if (!ready_ || !arena_) return false;
    const int cx = static_cast<int>(std::floor((point.x + kNavHalfExtent) / kCellSize));
    const int cz = static_cast<int>(std::floor((point.z + kNavHalfExtent) / kCellSize));
    if (!walkableCell(cx, cz)) return false;
    return !arena_->isBlockedXZ(point, kAgentRadius);
}

bool TacticalMap::isElevatedPosition(const Vector3& point) const {
    return point.y > 0.5f;
}

bool TacticalMap::isWalkableElevated(const Vector3& point) const {
    if (!ready_ || !arena_ || !hasElevated_) return false;
    const int cx = static_cast<int>(std::floor((point.x + kNavHalfExtent) / kCellSize));
    const int cz = static_cast<int>(std::floor((point.z + kNavHalfExtent) / kCellSize));
    if (!deckWalkableCell(cx, cz)) return false;
    const float surface = cellHeight_[static_cast<size_t>(index(cx, cz))];
    return !arena_->isBlockedXZAt(point, kAgentRadius, surface);
}

std::optional<Vector3> TacticalMap::snapToWalkable(const Vector3& point) const {
    if (!ready_) return std::nullopt;
    const int cx = static_cast<int>(std::floor((point.x + kNavHalfExtent) / kCellSize));
    const int cz = static_cast<int>(std::floor((point.z + kNavHalfExtent) / kCellSize));
    const auto cell = nearestWalkableCell(cx, cz, kGridSearchRadius);
    if (!cell) return std::nullopt;
    return cellCenter(*cell % cellsX_, *cell / cellsX_);
}

std::optional<Vector3> TacticalMap::snapToWalkableElevated(const Vector3& point) const {
    if (!ready_ || !hasElevated_) return std::nullopt;
    const int cx = static_cast<int>(std::floor((point.x + kNavHalfExtent) / kCellSize));
    const int cz = static_cast<int>(std::floor((point.z + kNavHalfExtent) / kCellSize));
    const auto cell = nearestDeckCell(cx, cz, kGridSearchRadius);
    if (!cell) return std::nullopt;
    Vector3 center = cellCenter(*cell % cellsX_, *cell / cellsX_);
    center.y = cellHeight_[static_cast<size_t>(*cell)];
    return center;
}

std::optional<Vector3> TacticalMap::deckPointNear(const Vector3& position) const {
    if (!ready_ || !hasElevated_) return std::nullopt;
    // Target a genuine deck cell (well above the ground layer): the height-
    // limited nav edges then route the path up the nearest ramp base.
    int best = -1;
    float bestScore = 1e30f;
    for (int cz = 0; cz < cellsZ_; ++cz) {
        for (int cx = 0; cx < cellsX_; ++cx) {
            const size_t idx = static_cast<size_t>(index(cx, cz));
            if (deckWalkable_[idx] == 0) continue;
            if (cellHeight_[idx] < 3.0f) continue;
            const Vector3 center = cellCenter(cx, cz);
            const float dx = center.x - position.x;
            const float dz = center.z - position.z;
            const float score = std::sqrt(dx * dx + dz * dz);
            if (score < bestScore) {
                bestScore = score;
                best = static_cast<int>(idx);
            }
        }
    }
    if (best < 0) return std::nullopt;
    Vector3 center = cellCenter(best % cellsX_, best / cellsX_);
    center.y = cellHeight_[static_cast<size_t>(best)];
    return center;
}

bool TacticalMap::buildingBoundsHit(const BoundingBox& bounds, const Vector3& from,
                                    const Vector3& dir, float maxDist) const {
    const float t = geom::rayAabb(from, dir, bounds, maxDist);
    return t >= 0.0f && t < maxDist;
}

bool TacticalMap::lineOfSight(const Vector3& from, const Vector3& to) const {
    Vector3 delta = Vector3Subtract(to, from);
    const float distance = Vector3Length(delta);
    if (distance < 1e-4f) return true;
    const Vector3 dir = Vector3Scale(delta, 1.0f / distance);
    constexpr float kEps = 1e-3f;

    if (arena_) {
        for (const BoundingBox& box : arena_->obstacles()) {
            const float t = geom::rayAabb(from, dir, box, distance);
            if (t >= 0.0f && t < distance - kEps) return false;
        }
    }

    if (!buildings_ && !highway_) return true;

    const auto pieceBlocks = [&](const std::unique_ptr<BuildingPiece>& piece) {
        if (!piece || piece->health <= 0.0f) return false;
        // Hollow window/door frames only block on their border bars, matching
        // what the player sees and shoots through.
        const float t = piece->rayHit(Ray{from, dir}, distance, nullptr);
        return t >= 0.0f && t < distance - kEps;
    };

    if (buildings_) {
        for (const Building& building : *buildings_) {
            // Building AABB broadphase (fallback: no bounds -> test all pieces).
            const bool hasBounds = building.boundsMax.x > building.boundsMin.x;
            if (hasBounds &&
                !buildingBoundsHit(BoundingBox{building.boundsMin, building.boundsMax},
                                   from, dir, distance)) {
                continue;
            }
            for (const auto& piece : building.pieces) {
                if (pieceBlocks(piece)) return false;
            }
        }
    }

    if (highway_ != nullptr) {
        const Building& highwayBuilding = highway_->building;
        const bool hasBounds = highwayBuilding.boundsMax.x > highwayBuilding.boundsMin.x;
        if (!hasBounds ||
            buildingBoundsHit(
                BoundingBox{highwayBuilding.boundsMin, highwayBuilding.boundsMax}, from,
                dir, distance)) {
            for (const auto& piece : highwayBuilding.pieces) {
                if (pieceBlocks(piece)) return false;
            }
        }
    }
    return true;
}

std::optional<int> TacticalMap::nearestWalkableCell(int cx, int cz, int maxRadius) const {
    if (walkableCell(cx, cz)) return index(cx, cz);

    int best = -1;
    int bestDistSq = std::numeric_limits<int>::max();
    for (int radius = 1; radius <= maxRadius; ++radius) {
        for (int dz = -radius; dz <= radius; ++dz) {
            for (int dx = -radius; dx <= radius; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != radius) continue;
                const int nx = cx + dx;
                const int nz = cz + dz;
                if (!walkableCell(nx, nz)) continue;
                const int distSq = dx * dx + dz * dz;
                if (distSq < bestDistSq) {
                    bestDistSq = distSq;
                    best = index(nx, nz);
                }
            }
        }
        if (best >= 0) return best;
    }
    return std::nullopt;
}

std::optional<int> TacticalMap::nearestDeckCell(int cx, int cz, int maxRadius) const {
    if (deckWalkableCell(cx, cz)) return index(cx, cz);

    int best = -1;
    int bestDistSq = std::numeric_limits<int>::max();
    for (int radius = 1; radius <= maxRadius; ++radius) {
        for (int dz = -radius; dz <= radius; ++dz) {
            for (int dx = -radius; dx <= radius; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != radius) continue;
                const int nx = cx + dx;
                const int nz = cz + dz;
                if (!deckWalkableCell(nx, nz)) continue;
                const int distSq = dx * dx + dz * dz;
                if (distSq < bestDistSq) {
                    bestDistSq = distSq;
                    best = index(nx, nz);
                }
            }
        }
        if (best >= 0) return best;
    }
    return std::nullopt;
}

bool TacticalMap::findPath(const Vector3& from, const Vector3& to,
                           std::vector<Vector3>& pathOut) const {
    pathOut.clear();
    if (!ready_) return false;

    const int startCx = static_cast<int>(std::floor((from.x + kNavHalfExtent) / kCellSize));
    const int startCz = static_cast<int>(std::floor((from.z + kNavHalfExtent) / kCellSize));
    const int goalCx = static_cast<int>(std::floor((to.x + kNavHalfExtent) / kCellSize));
    const int goalCz = static_cast<int>(std::floor((to.z + kNavHalfExtent) / kCellSize));

    // Layer selection: a body on the highway (y above the step limit) paths
    // through the elevated layer; ground positions through the ground layer.
    const bool fromElevated = from.y > 0.5f;
    const bool toElevated = to.y > 0.5f;
    const auto start = fromElevated ? nearestDeckCell(startCx, startCz, kGridSearchRadius)
                                    : nearestWalkableCell(startCx, startCz, kGridSearchRadius);
    const auto goal = toElevated ? nearestDeckCell(goalCx, goalCz, kGridSearchRadius)
                                 : nearestWalkableCell(goalCx, goalCz, kGridSearchRadius);
    if (!start || !goal) return false;

    // Node = layer * cellCount + cell, so ground and elevated cells are two
    // parallel planes connected by height-limited edges (ramp bases).
    const int cellCount = cellsX_ * cellsZ_;
    const int nodeCount = cellCount * 2;
    const float inf = std::numeric_limits<float>::infinity();
    std::vector<float> gScore(static_cast<size_t>(nodeCount), inf);
    std::vector<int> parent(static_cast<size_t>(nodeCount), -1);
    std::vector<uint8_t> closed(static_cast<size_t>(nodeCount), 0);

    const int goalNode = *goal + (toElevated ? cellCount : 0);

    auto heuristic = [&](int node) {
        const int cx = (node % cellCount) % cellsX_;
        const int cz = (node % cellCount) / cellsX_;
        const int gx = goalNode % cellCount % cellsX_;
        const int gz = goalNode % cellCount / cellsX_;
        const int dx = std::abs(cx - gx);
        const int dz = std::abs(cz - gz);
        const int diagonal = std::min(dx, dz);
        return static_cast<float>(dx + dz) + (kSqrt2 - 2.0f) * static_cast<float>(diagonal);
    };

    std::priority_queue<OpenNode, std::vector<OpenNode>, OpenNodeGreater> open;
    const int startNode = *start + (fromElevated ? cellCount : 0);
    gScore[static_cast<size_t>(startNode)] = 0.0f;
    open.push(OpenNode{heuristic(startNode), startNode});

    static constexpr int kDirs[8][2] = {
        {-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {-1, 1}, {1, -1}, {1, 1},
    };

    bool found = false;
    while (!open.empty()) {
        const OpenNode current = open.top();
        open.pop();
        if (closed[static_cast<size_t>(current.cell)]) continue;
        if (current.cell == goalNode) {
            found = true;
            break;
        }
        closed[static_cast<size_t>(current.cell)] = 1;

        const int layer = current.cell / cellCount;
        const int cell = current.cell % cellCount;
        const int cx = cell % cellsX_;
        const int cz = cell / cellsX_;
        const float currentHeight =
            layer == 1 ? cellHeight_[static_cast<size_t>(cell)] : 0.0f;
        for (const auto& dir : kDirs) {
            const int nx = cx + dir[0];
            const int nz = cz + dir[1];
            if (!inBounds(nx, nz)) continue;
            const bool diagonal = dir[0] != 0 && dir[1] != 0;
            const float cost = diagonal ? kSqrt2 : 1.0f;

            // Cross-layer edge (orthogonal only): step onto/off the elevated
            // surface where the height difference stays within the robots'
            // climb limit (ramp bases). Checked independently of same-layer
            // walkability — a ramp cell blocks the ground layer yet carries
            // the elevated surface.
            if (!diagonal) {
                const int crossNode = index(nx, nz) + (layer == 0 ? cellCount : 0);
                const bool crossWalkable =
                    layer == 0 ? deckWalkableCell(nx, nz) : walkableCell(nx, nz);
                if (crossWalkable && closed[static_cast<size_t>(crossNode)] == 0) {
                    const float crossHeight =
                        layer == 0
                            ? cellHeight_[static_cast<size_t>(index(nx, nz))]
                            : 0.0f;
                    if (std::fabs(crossHeight - currentHeight) <= kNavMaxStep) {
                        const float crossCandidate =
                            gScore[static_cast<size_t>(current.cell)] + 1.0f;
                        if (crossCandidate < gScore[static_cast<size_t>(crossNode)]) {
                            gScore[static_cast<size_t>(crossNode)] = crossCandidate;
                            parent[static_cast<size_t>(crossNode)] = current.cell;
                            open.push(OpenNode{crossCandidate + heuristic(crossNode),
                                               crossNode});
                        }
                    }
                }
            }

            // Same-layer move.
            if (layer == 0) {
                if (!walkableCell(nx, nz)) continue;
                if (diagonal &&
                    (!walkableCell(cx + dir[0], cz) || !walkableCell(cx, cz + dir[1]))) {
                    continue;
                }
            } else {
                if (!deckWalkableCell(nx, nz)) continue;
                const float nextHeight =
                    cellHeight_[static_cast<size_t>(index(nx, nz))];
                if (std::fabs(nextHeight - currentHeight) > kNavMaxStep) continue;
                if (diagonal &&
                    (!deckWalkableCell(cx + dir[0], cz) ||
                     !deckWalkableCell(cx, cz + dir[1]))) {
                    continue;
                }
            }
            const int next = index(nx, nz) + layer * cellCount;
            if (closed[static_cast<size_t>(next)]) continue;
            const float candidate = gScore[static_cast<size_t>(current.cell)] + cost;
            if (candidate >= gScore[static_cast<size_t>(next)]) continue;
            gScore[static_cast<size_t>(next)] = candidate;
            parent[static_cast<size_t>(next)] = current.cell;
            open.push(OpenNode{candidate + heuristic(next), next});
        }
    }

    if (!found) return false;

    std::vector<Vector3> raw;
    bool anyElevated = false;
    for (int node = goalNode; node != -1; node = parent[static_cast<size_t>(node)]) {
        const int c = node % cellCount;
        raw.push_back(cellCenter(c % cellsX_, c / cellsX_));
        if (node >= cellCount) {
            anyElevated = true;
            raw.back().y = cellHeight_[static_cast<size_t>(c)];
        }
        if (node == startNode) break;
    }
    std::reverse(raw.begin(), raw.end());
    if (raw.empty()) return false;

    if (anyElevated) {
        // Height-aware paths skip smoothing (the ground-only line test would
        // cut across the deck); the grid chain is already ramp-continuous.
        pathOut = raw;
        return true;
    }

    // Greedy line-of-sight smoothing removes redundant grid zig-zags while
    // keeping every segment inside walkable space.
    pathOut.push_back(raw.front());
    size_t anchor = 0;
    while (anchor + 1 < raw.size()) {
        size_t next = anchor + 1;
        for (size_t candidate = raw.size() - 1; candidate > anchor + 1; --candidate) {
            if (walkableLine(raw[anchor], raw[candidate])) {
                next = candidate;
                break;
            }
        }
        pathOut.push_back(raw[next]);
        anchor = next;
    }
    return true;
}

bool TacticalMap::walkableLine(const Vector3& a, const Vector3& b) const {
    const float distance = Vector3Distance(a, b);
    const int steps = std::max(1, static_cast<int>(std::ceil(distance / (kCellSize * 0.5f))));
    for (int i = 1; i < steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        if (!isWalkable(Vector3{Lerp(a.x, b.x, t), 0.0f, Lerp(a.z, b.z, t)})) return false;
    }
    return true;
}

int TacticalMap::countGroundBlockers() const {
    int count = 0;
    if (buildings_) {
        for (const Building& building : *buildings_) {
            for (const auto& piece : building.pieces) {
                if (!piece || piece->health <= kGroundBlockerEpsilon) continue;
                if (isUprightFacadePiece(piece->type)) {
                    if (piece->state != PieceState::Standing) continue;
                    const float bottom = piece->center.y - piece->half.y;
                    const float top = piece->center.y + piece->half.y;
                    if (top <= 0.1f || bottom >= kRobotTopHeight - 0.05f) continue;
                    ++count;
                    continue;
                }
                if (piece->type == PieceType::Foundation ||
                    piece->type == PieceType::FoundationStep ||
                    piece->type == PieceType::Pillar ||
                    piece->type == PieceType::Rubble) {
                    ++count;
                }
            }
        }
    }
    // Highway ground blockers: pillars and rubble affect the ground layer and
    // ramps block ground pathing (nav-only), so their deaths must refresh.
    if (highway_ != nullptr) {
        for (const auto& piece : highway_->building.pieces) {
            if (!piece || piece->health <= kGroundBlockerEpsilon) continue;
            if (piece->type == PieceType::Pillar || piece->type == PieceType::Rubble ||
                piece->type == PieceType::HighwayRamp) {
                ++count;
            }
        }
    }
    return count;
}

int TacticalMap::countHighwayStructure() const {
    if (highway_ == nullptr) return 0;
    int count = 0;
    for (const auto& piece : highway_->building.pieces) {
        if (!piece || piece->health <= 0.0f) continue;
        if (piece->type == PieceType::HighwayDeck ||
            piece->type == PieceType::HighwayRamp ||
            piece->type == PieceType::HighwayRail) {
            if (piece->state == PieceState::Standing) ++count;
        }
    }
    return count;
}

void TacticalMap::refreshIfNeeded() {
    if (!arena_ || !buildings_) return;
    const int count = countGroundBlockers() + countHighwayStructure();
    if (ready_ && count == groundBlockerCount_) return;
    rebuildGrid();
    // Cover generation probes walkability, so mark the fresh grid usable first.
    ready_ = true;
    rebuildCoverPoints();
    groundBlockerCount_ = count;
}

void TacticalMap::rebuildGrid() {
    cellsX_ = std::max(1, static_cast<int>(std::ceil((kNavHalfExtent * 2.0f) / kCellSize)));
    cellsZ_ = cellsX_;
    walkable_.assign(static_cast<size_t>(cellsX_ * cellsZ_), 0);
    deckWalkable_.assign(static_cast<size_t>(cellsX_ * cellsZ_), 0);
    cellHeight_.assign(static_cast<size_t>(cellsX_ * cellsZ_), 0.0f);
    hasElevated_ = false;

    // --- Ground layer: walls + ground blockers via the arena's grid query ---
    for (int cz = 0; cz < cellsZ_; ++cz) {
        for (int cx = 0; cx < cellsX_; ++cx) {
            const Vector3 center = cellCenter(cx, cz);
            if (!arena_->isBlockedXZ(center, kAgentRadius)) {
                walkable_[static_cast<size_t>(index(cx, cz))] = 1;
            }
        }
    }

    if (highway_ == nullptr) return;

    // --- Elevated layer: rasterize live highway surfaces directly -----------
    // Sampling groundHeight() per cell would be O(cells x pieces); instead
    // each Standing deck slab spreads its top over the cells its OBB covers,
    // and each ramp segment fills cells near its analytic wedge. Rails are
    // excluded: they sit 0.8 above the deck (> kNavMaxStep), so rail cells
    // would be unreachable nav islands blocking deckPointNear with targets
    // no path can reach.
    constexpr float kSurfaceMargin = 0.25f;
    constexpr float kMinElevatedSurface = 0.15f;
    const auto cellOf = [&](float v) {
        return static_cast<int>(std::floor((v + kNavHalfExtent) / kCellSize));
    };

    for (const auto& piece : highway_->building.pieces) {
        if (!piece || piece->health <= 0.0f) continue;
        if (piece->state != PieceState::Standing) continue;
        if (piece->type != PieceType::HighwayDeck) continue;
        const float cosYaw = std::cos(piece->yaw);
        const float sinYaw = std::sin(piece->yaw);
        const float ex =
            std::fabs(cosYaw) * piece->half.x + std::fabs(sinYaw) * piece->half.z;
        const float ez =
            std::fabs(sinYaw) * piece->half.x + std::fabs(cosYaw) * piece->half.z;
        const float top = piece->center.y + piece->half.y;
        const int x0 = std::max(cellOf(piece->center.x - ex - kSurfaceMargin), 0);
        const int x1 = std::min(cellOf(piece->center.x + ex + kSurfaceMargin), cellsX_ - 1);
        const int z0 = std::max(cellOf(piece->center.z - ez - kSurfaceMargin), 0);
        const int z1 = std::min(cellOf(piece->center.z + ez + kSurfaceMargin), cellsZ_ - 1);
        for (int cz = z0; cz <= z1; ++cz) {
            for (int cx = x0; cx <= x1; ++cx) {
                const Vector3 center = cellCenter(cx, cz);
                const float dx = center.x - piece->center.x;
                const float dz = center.z - piece->center.z;
                const float lx = dx * cosYaw - dz * sinYaw;
                const float lz = dx * sinYaw + dz * cosYaw;
                if (std::fabs(lx) > piece->half.x + kSurfaceMargin ||
                    std::fabs(lz) > piece->half.z + kSurfaceMargin) {
                    continue;
                }
                const size_t idx = static_cast<size_t>(index(cx, cz));
                if (top > cellHeight_[idx]) cellHeight_[idx] = top;
            }
        }
    }

    for (const Highway::RampSurface& ramp : highway_->ramps()) {
        if (ramp.piece != nullptr &&
            (ramp.piece->health <= 0.0f || ramp.piece->state != PieceState::Standing)) {
            continue;
        }
        const float dx = ramp.p1.x - ramp.p0.x;
        const float dz = ramp.p1.z - ramp.p0.z;
        const float len2 = dx * dx + dz * dz;
        if (len2 < 1.0e-6f) continue;
        // Nav-only lateral extension: the physical slab is halfWidth wide, but
        // the ramp's navOnly footprint blocks ground cells out to
        // halfWidth + kAgentRadius. Extending the nav surface by the same
        // amount guarantees the ground layer always has a low (steppable)
        // ramp cell orthogonally adjacent to a walkable ground cell at the
        // ramp base — without it, a diagonal ramp's cell lattice can leave a
        // dead zone with no ground->elevated cross edge at all.
        const float lateral = ramp.halfWidth + kAgentRadius + kSurfaceMargin;
        const int x0 = std::max(cellOf(std::min(ramp.p0.x, ramp.p1.x) - lateral), 0);
        const int x1 = std::min(cellOf(std::max(ramp.p0.x, ramp.p1.x) + lateral), cellsX_ - 1);
        const int z0 = std::max(cellOf(std::min(ramp.p0.z, ramp.p1.z) - lateral), 0);
        const int z1 = std::min(cellOf(std::max(ramp.p0.z, ramp.p1.z) + lateral), cellsZ_ - 1);
        for (int cz = z0; cz <= z1; ++cz) {
            for (int cx = x0; cx <= x1; ++cx) {
                const Vector3 center = cellCenter(cx, cz);
                const float px = center.x - ramp.p0.x;
                const float pz = center.z - ramp.p0.z;
                const float u = (px * dx + pz * dz) / len2;
                // Strict u in [0,1]: neighbour segments cover the seam slack.
                if (u < 0.0f || u > 1.0f) continue;
                const float cxp = ramp.p0.x + dx * u;
                const float czp = ramp.p0.z + dz * u;
                const float distSq = (center.x - cxp) * (center.x - cxp) +
                                     (center.z - czp) * (center.z - czp);
                if (distSq > lateral * lateral) continue;
                const float top = ramp.h0 + (ramp.h1 - ramp.h0) * u;
                const size_t idx = static_cast<size_t>(index(cx, cz));
                if (top > cellHeight_[idx]) cellHeight_[idx] = top;
            }
        }
    }

    // Filter: keep only cells with a standable surface nothing walls off.
    for (int cz = 0; cz < cellsZ_; ++cz) {
        for (int cx = 0; cx < cellsX_; ++cx) {
            const size_t idx = static_cast<size_t>(index(cx, cz));
            const float surface = cellHeight_[idx];
            if (surface < kMinElevatedSurface) {
                cellHeight_[idx] = 0.0f;
                continue;
            }
            if (arena_->isBlockedXZAt(cellCenter(cx, cz), kAgentRadius, surface)) {
                cellHeight_[idx] = 0.0f;
                continue;
            }
            deckWalkable_[idx] = 1;
            hasElevated_ = true;
        }
    }
}

void TacticalMap::rebuildCoverPoints() {
    coverPoints_.clear();
    if (!buildings_ || !arena_) return;

    auto weightFor = [](PieceType type) {
        switch (type) {
            case PieceType::Pillar: return 3.0f;
            case PieceType::WallPanel: return 2.0f;
            case PieceType::WindowFrame: return 1.5f;
            case PieceType::WindowGlass: return 1.0f;
            case PieceType::FloorPanel: return 0.5f;
            case PieceType::Cladding: return 0.5f;
            case PieceType::DoorFrame: return 1.0f;
            case PieceType::Door: return 1.0f;
            case PieceType::Foundation: return 2.5f;
            case PieceType::FoundationStep: return 1.0f;
            case PieceType::Rubble: return 1.0f;
            default: return 0.5f;
        }
    };

    for (const Building& building : *buildings_) {
        bool hasLivePiece = false;
        for (const auto& piece : building.pieces) {
            if (piece && piece->health > 0.0f) {
                hasLivePiece = true;
                break;
            }
        }
        if (!hasLivePiece) continue;

        // Sample along the building's actual footprint edges (world x/z CCW
        // polygon, Vector2.y = world z), offset outward past the foundation
        // slab. Works for every extruded shape, including rotated ones.
        constexpr float kFoundationExtra = 1.0f;   // foundation slab overhang
        constexpr float kStandoff = kFoundationExtra + kAgentRadius + 0.45f;
        constexpr float kShortEdge = 4.0f;

        const size_t edgeCount = building.footprint.size();
        for (size_t e = 0; e < edgeCount; ++e) {
            const Vector2 a = building.footprint[e];
            const Vector2 b = building.footprint[(e + 1) % edgeCount];
            const float ex = b.x - a.x;
            const float ez = b.y - a.y;
            const float edgeLen = std::sqrt(ex * ex + ez * ez);
            if (edgeLen < 1.0e-3f) continue;
            const Vector2 outward{ez / edgeLen, -ex / edgeLen};  // CCW outward normal

            const int samples = edgeLen < kShortEdge ? 1 : 2;
            for (int s = 0; s < samples; ++s) {
                const float t = (samples == 1) ? 0.5f : (s == 0 ? 0.3f : 0.7f);
                const Vector3 candidate{a.x + ex * t + outward.x * kStandoff, 0.0f,
                                        a.y + ez * t + outward.y * kStandoff};
                if (!isWalkable(candidate)) continue;

                // Prefer a candidate that is actually beside a sturdy piece. The
                // LOS filter happens at decision time because it depends on the
                // player's position.
                float bestWeight = 0.0f;
                for (const auto& piece : building.pieces) {
                    if (!piece || piece->health <= 0.0f || piece->floorIndex != 0) continue;
                    const float dx = candidate.x - piece->center.x;
                    const float dz = candidate.z - piece->center.z;
                    if (dx * dx + dz * dz > 4.0f * 4.0f) continue;
                    const float healthRatio =
                        piece->maxHealth > 0.0f ? piece->health / piece->maxHealth : 0.0f;
                    bestWeight = std::max(bestWeight, weightFor(piece->type) * healthRatio);
                }
                if (bestWeight <= 0.0f) continue;
                coverPoints_.push_back(CoverPoint{candidate, bestWeight});
            }
        }
    }
}

std::optional<Vector3> TacticalMap::findPeekPoint(const Vector3& cover,
                                                  const Vector3& playerPosition) const {
    if (!ready_) return std::nullopt;

    Vector3 towardPlayer = Vector3Subtract(playerPosition, cover);
    towardPlayer.y = 0.0f;
    if (Vector3LengthSqr(towardPlayer) < 1e-6f) {
        towardPlayer = Vector3{0.0f, 0.0f, 1.0f};
    } else {
        towardPlayer = Vector3Normalize(towardPlayer);
    }
    const float baseAngle = std::atan2(towardPlayer.x, towardPlayer.z);

    static constexpr float kRadii[3] = {2.0f, 3.0f, 1.4f};
    constexpr int kPeekSamples = 16;
    const Vector3 playerChest = Vector3Add(playerPosition, Vector3{0.0f, kChestHeight, 0.0f});

    for (const float radius : kRadii) {
        for (int step = 0; step < kPeekSamples; ++step) {
            const int signedStep = (step + 1) / 2 * ((step % 2 == 0) ? 1 : -1);
            const float angle =
                baseAngle + (static_cast<float>(signedStep) / kPeekSamples) * (2.0f * PI);
            const Vector3 candidate{cover.x + std::sin(angle) * radius, 0.0f,
                                    cover.z + std::cos(angle) * radius};
            if (!isWalkable(candidate)) continue;
            const Vector3 candidateChest =
                Vector3Add(candidate, Vector3{0.0f, kChestHeight, 0.0f});
            if (lineOfSight(candidateChest, playerChest)) return candidate;
        }
    }
    return std::nullopt;
}
