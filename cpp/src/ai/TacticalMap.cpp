#include "ai/TacticalMap.hpp"

#include <algorithm>
#include <limits>

#include "core/DamageSystem.hpp"
#include "math/Geom.hpp"
#include "robot/RobotFactory.hpp"
#include "world/Arena.hpp"
#include "world/BuildingFactory.hpp"
#include "world/Highway.hpp"

namespace {
constexpr float kSqrt2 = 1.41421356f;
constexpr int kGridSearchRadius = 7;
}  // namespace

void TacticalMap::configure(const Arena* arena, const std::vector<Building>* buildings,
                            const Highway* highway) {
    arena_ = arena;
    buildings_ = buildings;
    highway_ = highway;
    navMinX_ = arena != nullptr ? arena->minX() : -300.0f;
    navMaxX_ = arena != nullptr ? arena->maxX() : 300.0f;
    navMinZ_ = arena != nullptr ? arena->minZ() : -300.0f;
    navMaxZ_ = arena != nullptr ? arena->maxZ() : 300.0f;
    // Keep ~400-450 nav cells across X at all world sizes so extended maps stay fast.
    cellSize_ = arena != nullptr ? std::max(kCellSize, (navMaxX_ - navMinX_) / 450.0f)
                                 : kCellSize;
    ready_ = false;
    navigationRevision_ = std::numeric_limits<uint64_t>::max();
    coverPoints_.clear();
    refreshIfNeeded(0);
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
    return Vector3{navMinX_ + (static_cast<float>(cx) + 0.5f) * cellSize_, 0.0f,
                   navMinZ_ + (static_cast<float>(cz) + 0.5f) * cellSize_};
}

bool TacticalMap::isWalkable(const Vector3& point) const {
    if (!ready_ || !arena_) return false;
    const int cx = static_cast<int>(std::floor((point.x - navMinX_) / cellSize_));
    const int cz = static_cast<int>(std::floor((point.z - navMinZ_) / cellSize_));
    if (!walkableCell(cx, cz)) return false;
    return !arena_->isBlockedXZ(point, kAgentRadius);
}

bool TacticalMap::isElevatedPosition(const Vector3& point) const {
    return point.y > 0.5f;
}

bool TacticalMap::isWalkableElevated(const Vector3& point) const {
    if (!ready_ || !arena_ || !hasElevated_) return false;
    const int cx = static_cast<int>(std::floor((point.x - navMinX_) / cellSize_));
    const int cz = static_cast<int>(std::floor((point.z - navMinZ_) / cellSize_));
    if (!deckWalkableCell(cx, cz)) return false;
    const float surface = cellHeight_[static_cast<size_t>(index(cx, cz))];
    return !arena_->isBlockedXZAt(point, kAgentRadius, surface);
}

std::optional<Vector3> TacticalMap::snapToWalkable(const Vector3& point) const {
    if (!ready_) return std::nullopt;
    const int cx = static_cast<int>(std::floor((point.x - navMinX_) / cellSize_));
    const int cz = static_cast<int>(std::floor((point.z - navMinZ_) / cellSize_));
    const auto cell = nearestWalkableCell(cx, cz, kGridSearchRadius);
    if (!cell) return std::nullopt;
    return cellCenter(*cell % cellsX_, *cell / cellsX_);
}

std::optional<Vector3> TacticalMap::snapToWalkableElevated(const Vector3& point) const {
    if (!ready_ || !hasElevated_) return std::nullopt;
    const int cx = static_cast<int>(std::floor((point.x - navMinX_) / cellSize_));
    const int cz = static_cast<int>(std::floor((point.z - navMinZ_) / cellSize_));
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
    for (const int idx : elevatedCells_) {
        if (cellHeight_[static_cast<size_t>(idx)] < 3.0f) continue;
        const Vector3 center = cellCenter(idx % cellsX_, idx / cellsX_);
        const float dx = center.x - position.x;
        const float dz = center.z - position.z;
        const float score = dx * dx + dz * dz;
        if (score < bestScore) {
            bestScore = score;
            best = idx;
        }
    }
    if (best < 0) return std::nullopt;
    Vector3 center = cellCenter(best % cellsX_, best / cellsX_);
    center.y = cellHeight_[static_cast<size_t>(best)];
    return center;
}

bool TacticalMap::lineOfSight(const Vector3& from, const Vector3& to) const {
    Vector3 delta = Vector3Subtract(to, from);
    const float distance = Vector3Length(delta);
    if (distance < 1e-4f) return true;
    const Vector3 dir = Vector3Scale(delta, 1.0f / distance);
    constexpr float kEps = 1e-3f;

    if (arena_ == nullptr) return true;
    for (const BoundingBox& box : arena_->obstacles()) {
        const float t = geom::rayAabb(from, dir, box, distance);
        if (t >= 0.0f && t < distance - kEps) return false;
    }
    // Check city buildings first via fast 2D DDA so nearby walls early-return
    // before testing terrain/basement/facility systems!
    for (BuildingPiece* piece : arena_->rayCandidates(from, dir, distance)) {
        if (piece == nullptr || piece->health <= 0.0f) continue;
        const float t = piece->rayHit(Ray{from, dir}, distance, nullptr);
        if (t >= 0.0f && t < distance - kEps) return false;
    }
    float basementT = 0.0f;
    if (arena_->rayHitBasement(Ray{from, dir}, distance - kEps, basementT) &&
        basementT < distance - kEps) {
        return false;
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
                           std::vector<Vector3>& pathOut,
                           int maxExpansions) const {
    pathOut.clear();
    if (!ready_) return false;

    const int startCx = static_cast<int>(std::floor((from.x - navMinX_) / cellSize_));
    const int startCz = static_cast<int>(std::floor((from.z - navMinZ_) / cellSize_));
    const int goalCx = static_cast<int>(std::floor((to.x - navMinX_) / cellSize_));
    const int goalCz = static_cast<int>(std::floor((to.z - navMinZ_) / cellSize_));

    // Layer selection: a body on the highway (or already standing on a ramp
    // mouth cell where ground layer 0 is navOnly-blocked) paths through the
    // elevated layer instead of snapping back off the ramp during repaths.
    const bool fromElevated =
        from.y > 0.5f || (from.y >= 0.10f && deckWalkableCell(startCx, startCz));
    const bool toElevated = to.y > 0.5f;

    // Fast direct-line shortcut on the ground plane: open-street advances,
    // strafes, and short cover/reposition probes skip the entire A* heap AND
    // do not consume the per-frame A* search budget.
    if (!fromElevated && !toElevated) {
        const float dx = to.x - from.x;
        const float dz = to.z - from.z;
        const float distSq = dx * dx + dz * dz;
        if (distSq <= 42.0f * 42.0f && walkableCell(startCx, startCz) &&
            walkableCell(goalCx, goalCz) && walkableLine(from, to)) {
            pathOut.push_back(Vector3{from.x, 0.0f, from.z});
            pathOut.push_back(Vector3{to.x, 0.0f, to.z});
            return true;
        }
    }

    if (framePathBudget_ == 0) return false;
    if (framePathBudget_ > 0) --framePathBudget_;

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
    if (pathGScore_.size() < static_cast<size_t>(nodeCount)) {
        pathGScore_.resize(static_cast<size_t>(nodeCount), inf);
        pathParent_.resize(static_cast<size_t>(nodeCount), -1);
        pathSeenStamp_.resize(static_cast<size_t>(nodeCount), 0);
        pathClosedStamp_.resize(static_cast<size_t>(nodeCount), 0);
    }
    if (++pathGeneration_ == 0) {
        std::fill(pathSeenStamp_.begin(), pathSeenStamp_.end(), 0);
        std::fill(pathClosedStamp_.begin(), pathClosedStamp_.end(), 0);
        pathGeneration_ = 1;
    }
    pathOpenHeap_.clear();
    if (pathOpenHeap_.capacity() < static_cast<size_t>(std::min(nodeCount, 8192))) {
        pathOpenHeap_.reserve(static_cast<size_t>(std::min(nodeCount, 8192)));
    }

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

    const int startNode = *start + (fromElevated ? cellCount : 0);
    const auto scoreOf = [&](int node) {
        return pathSeenStamp_[static_cast<size_t>(node)] == pathGeneration_
                   ? pathGScore_[static_cast<size_t>(node)]
                   : inf;
    };
    const auto setScore = [&](int node, float score, int parent) {
        const size_t idx = static_cast<size_t>(node);
        pathSeenStamp_[idx] = pathGeneration_;
        pathGScore_[idx] = score;
        pathParent_[idx] = parent;
    };
    const auto openGreater = [](const OpenNode& a, const OpenNode& b) {
        return a.f > b.f;
    };
    const auto enqueue = [&](int node, float score) {
        pathOpenHeap_.push_back(OpenNode{score, node});
        std::push_heap(pathOpenHeap_.begin(), pathOpenHeap_.end(), openGreater);
    };
    setScore(startNode, 0.0f, -1);
    enqueue(startNode, heuristic(startNode));

    static constexpr int kDirs[8][2] = {
        {-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {-1, 1}, {1, -1}, {1, 1},
    };

    bool found = false;
    const int expansionLimit = maxExpansions > 0 ? maxExpansions : 6000;
    int expanded = 0;
    while (!pathOpenHeap_.empty()) {
        std::pop_heap(pathOpenHeap_.begin(), pathOpenHeap_.end(), openGreater);
        const OpenNode current = pathOpenHeap_.back();
        pathOpenHeap_.pop_back();
        if (pathClosedStamp_[static_cast<size_t>(current.cell)] == pathGeneration_) continue;
        if (current.cell == goalNode) {
            found = true;
            break;
        }
        pathClosedStamp_[static_cast<size_t>(current.cell)] = pathGeneration_;
        if (++expanded >= expansionLimit) break;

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
                if (crossWalkable &&
                    pathClosedStamp_[static_cast<size_t>(crossNode)] != pathGeneration_) {
                    const float crossHeight =
                        layer == 0
                            ? cellHeight_[static_cast<size_t>(index(nx, nz))]
                            : 0.0f;
                    if (std::fabs(crossHeight - currentHeight) <= kNavMaxStep) {
                        const float crossCandidate = scoreOf(current.cell) + 1.0f;
                        if (crossCandidate < scoreOf(crossNode)) {
                            setScore(crossNode, crossCandidate, current.cell);
                            enqueue(crossNode, crossCandidate + heuristic(crossNode));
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
            if (pathClosedStamp_[static_cast<size_t>(next)] == pathGeneration_) continue;
            const float candidate = scoreOf(current.cell) + cost;
            if (candidate >= scoreOf(next)) continue;
            setScore(next, candidate, current.cell);
            enqueue(next, candidate + heuristic(next));
        }
    }

    if (!found) return false;

    pathRaw_.clear();
    std::vector<Vector3>& raw = pathRaw_;
    bool anyElevated = false;
    for (int node = goalNode; node != -1; node = pathParent_[static_cast<size_t>(node)]) {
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
    const int steps = std::max(1, static_cast<int>(std::ceil(distance / (cellSize_ * 0.5f))));
    for (int i = 1; i < steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        if (!isWalkable(Vector3{Lerp(a.x, b.x, t), 0.0f, Lerp(a.z, b.z, t)})) return false;
    }
    return true;
}

void TacticalMap::refreshIfNeeded(uint64_t navigationRevision,
                                  DamageSystem* damageSystem) {
    if (!arena_ || !buildings_) return;
    if (!ready_) {
        // Initial build (startup): full synchronous pass.
        rebuildGrid();
        // Cover generation probes walkability, so mark the fresh grid usable first.
        ready_ = true;
        rebuildCoverPoints();
        navigationRevision_ = navigationRevision;
        rebuildPhase_ = RebuildPhase::Idle;
        if (damageSystem != nullptr) {
            std::vector<DamageSystem::NavDirtyBox> discarded;
            bool ignoredFull = false;
            damageSystem->consumeNavDirtyBoxes(discarded, ignoredFull);
        }
        return;
    }

    // Fast O(local) dirty-region update when individual building pieces break
    // during combat: updates ONLY the ~10x10 cells around each destroyed piece
    // immediately (< 0.05 ms) instead of sweeping all 200k+ map cells!
    if (navigationRevision != navigationRevision_ && damageSystem != nullptr) {
        static std::vector<DamageSystem::NavDirtyBox> dirtyBoxes;
        dirtyBoxes.clear();
        bool fullRebuild = false;
        damageSystem->consumeNavDirtyBoxes(dirtyBoxes, fullRebuild);
        if (!fullRebuild && !dirtyBoxes.empty() && dirtyBoxes.size() <= 32 &&
            rebuildPhase_ != RebuildPhase::GridRows) {
            const float pad = kAgentRadius + cellSize_ * 1.5f;
            bool anyElevated = false;
            Vector3 elevMin{1e30f, 0.0f, 1e30f};
            Vector3 elevMax{-1e30f, 0.0f, -1e30f};
            for (const DamageSystem::NavDirtyBox& box : dirtyBoxes) {
                if (box.affectsElevated) {
                    anyElevated = true;
                    elevMin.x = std::min(elevMin.x, box.min.x - pad);
                    elevMin.z = std::min(elevMin.z, box.min.z - pad);
                    elevMax.x = std::max(elevMax.x, box.max.x + pad);
                    elevMax.z = std::max(elevMax.z, box.max.z + pad);
                }
                const int x0 = std::clamp(
                    static_cast<int>(std::floor((box.min.x - pad - navMinX_) / cellSize_)),
                    0, cellsX_ - 1);
                const int x1 = std::clamp(
                    static_cast<int>(std::floor((box.max.x + pad - navMinX_) / cellSize_)),
                    0, cellsX_ - 1);
                const int z0 = std::clamp(
                    static_cast<int>(std::floor((box.min.z - pad - navMinZ_) / cellSize_)),
                    0, cellsZ_ - 1);
                const int z1 = std::clamp(
                    static_cast<int>(std::floor((box.max.z + pad - navMinZ_) / cellSize_)),
                    0, cellsZ_ - 1);
                for (int cz = z0; cz <= z1; ++cz) {
                    for (int cx = x0; cx <= x1; ++cx) {
                        const Vector3 center = cellCenter(cx, cz);
                        walkable_[static_cast<size_t>(index(cx, cz))] =
                            arena_->isBlockedXZ(center, kAgentRadius) ? 0 : 1;
                    }
                }
            }
            if (anyElevated && highway_ != nullptr) {
                rebuildElevatedLayer(&elevMin, &elevMax);
            }
            // Refresh cover points ONLY for buildings overlapping dirty boxes
            // instead of restarting a full 450-building cover rescan!
            if (rebuildPhase_ == RebuildPhase::Idle) {
                const float coverPad = 6.0f;
                dirtyBuildingScratch_.clear();
                const auto& blds = *buildings_;
                for (size_t b = 0; b < blds.size(); ++b) {
                    const Building& bld = blds[b];
                    bool overlaps = false;
                    for (const DamageSystem::NavDirtyBox& box : dirtyBoxes) {
                        if (bld.boundsMax.x + coverPad >= box.min.x &&
                            bld.boundsMin.x - coverPad <= box.max.x &&
                            bld.boundsMax.z + coverPad >= box.min.z &&
                            bld.boundsMin.z - coverPad <= box.max.z) {
                            overlaps = true;
                            break;
                        }
                    }
                    if (overlaps) dirtyBuildingScratch_.push_back(static_cast<int>(b));
                }
                if (!dirtyBuildingScratch_.empty()) {
                    coverPoints_.erase(
                        std::remove_if(coverPoints_.begin(), coverPoints_.end(),
                                       [&](const CoverPoint& cp) {
                                           for (const int bi : dirtyBuildingScratch_) {
                                               const Building& bld = blds[static_cast<size_t>(bi)];
                                               if (cp.position.x >= bld.boundsMin.x - coverPad &&
                                                   cp.position.x <= bld.boundsMax.x + coverPad &&
                                                   cp.position.z >= bld.boundsMin.z - coverPad &&
                                                   cp.position.z <= bld.boundsMax.z + coverPad) {
                                                   return true;
                                               }
                                           }
                                           return false;
                                       }),
                        coverPoints_.end());
                    for (const int bi : dirtyBuildingScratch_) {
                        appendCoverPoints(blds[static_cast<size_t>(bi)], coverPoints_);
                    }
                    rebuildCoverIndex();
                }
                navigationRevision_ = navigationRevision;
            } else {
                stepRebuild(navigationRevision);
            }
            return;
        }
    }

    if (navigationRevision == navigationRevision_ &&
        rebuildPhase_ == RebuildPhase::Idle) {
        return;  // up to date
    }
    if (rebuildPhase_ == RebuildPhase::Idle) {
        // Bulk change (e.g. save-load restore): incremental full pass.
        rebuildPhase_ = RebuildPhase::GridRows;
        rebuildRow_ = 0;
        rebuildBuilding_ = 0;
        coverStaging_.clear();
    }
    stepRebuild(navigationRevision);
}

void TacticalMap::stepRebuild(uint64_t navigationRevision) {
    if (rebuildPhase_ == RebuildPhase::GridRows) {
        const int endRow = std::min(cellsZ_, rebuildRow_ + kGridRowsPerStep);
        for (int cz = rebuildRow_; cz < endRow; ++cz) {
            for (int cx = 0; cx < cellsX_; ++cx) {
                const Vector3 center = cellCenter(cx, cz);
                walkable_[static_cast<size_t>(index(cx, cz))] =
                    arena_->isBlockedXZ(center, kAgentRadius) ? 0 : 1;
            }
        }
        rebuildRow_ = endRow;
        if (rebuildRow_ >= cellsZ_) {
            rebuildElevatedLayer();
            rebuildPhase_ = RebuildPhase::Cover;
        }
        return;
    }

    // Cover phase: sample buildings in chunks into a staging vector, then swap
    // so findCover never sees a half-built set.
    const auto& buildings = *buildings_;
    const size_t end = std::min(buildings.size(), rebuildBuilding_ + kCoverBuildingsPerStep);
    for (size_t b = rebuildBuilding_; b < end; ++b) {
        appendCoverPoints(buildings[b], coverStaging_);
    }
    rebuildBuilding_ = end;
    if (rebuildBuilding_ >= buildings.size()) {
        coverPoints_.swap(coverStaging_);
        coverStaging_.clear();
        rebuildCoverIndex();
        rebuildPhase_ = RebuildPhase::Idle;
        navigationRevision_ = navigationRevision;
    }
}

void TacticalMap::rebuildGrid() {
    cellsX_ = std::max(1, static_cast<int>(std::ceil((navMaxX_ - navMinX_) / cellSize_)));
    cellsZ_ = std::max(1, static_cast<int>(std::ceil((navMaxZ_ - navMinZ_) / cellSize_)));
    walkable_.assign(static_cast<size_t>(cellsX_ * cellsZ_), 0);
    deckWalkable_.assign(static_cast<size_t>(cellsX_ * cellsZ_), 0);
    cellHeight_.assign(static_cast<size_t>(cellsX_ * cellsZ_), 0.0f);
    elevatedCells_.clear();
    hasElevated_ = false;

    // --- Ground layer: fast direct box rasterization + parallel facility scan ---
    arena_->fillGroundWalkableGrid(walkable_, cellsX_, cellsZ_,
                                   navMinX_, navMinZ_, cellSize_, kAgentRadius);

    if (highway_ == nullptr) return;
    rebuildElevatedLayer();
}

void TacticalMap::rebuildElevatedLayer(const Vector3* dirtyMin,
                                       const Vector3* dirtyMax) {
    const bool partial = (dirtyMin != nullptr && dirtyMax != nullptr);
    const auto cellOfX = [&](float v) {
        return static_cast<int>(std::floor((v - navMinX_) / cellSize_));
    };
    const auto cellOfZ = [&](float v) {
        return static_cast<int>(std::floor((v - navMinZ_) / cellSize_));
    };
    const int rx0 = partial ? std::clamp(cellOfX(dirtyMin->x), 0, cellsX_ - 1) : 0;
    const int rx1 = partial ? std::clamp(cellOfX(dirtyMax->x), 0, cellsX_ - 1) : (cellsX_ - 1);
    const int rz0 = partial ? std::clamp(cellOfZ(dirtyMin->z), 0, cellsZ_ - 1) : 0;
    const int rz1 = partial ? std::clamp(cellOfZ(dirtyMax->z), 0, cellsZ_ - 1) : (cellsZ_ - 1);

    if (!partial) {
        deckWalkable_.assign(static_cast<size_t>(cellsX_ * cellsZ_), 0);
        cellHeight_.assign(static_cast<size_t>(cellsX_ * cellsZ_), 0.0f);
        elevatedCells_.clear();
        hasElevated_ = false;
    } else {
        for (int cz = rz0; cz <= rz1; ++cz) {
            for (int cx = rx0; cx <= rx1; ++cx) {
                const size_t idx = static_cast<size_t>(index(cx, cz));
                deckWalkable_[idx] = 0;
                cellHeight_[idx] = 0.0f;
            }
        }
    }
    if (highway_ == nullptr) return;

    // --- Elevated layer: rasterize live highway surfaces directly -----------
    constexpr float kSurfaceMargin = 0.25f;
    constexpr float kMinElevatedSurface = 0.15f;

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
        const int x0 = std::max(cellOfX(piece->center.x - ex - kSurfaceMargin), rx0);
        const int x1 = std::min(cellOfX(piece->center.x + ex + kSurfaceMargin), rx1);
        const int z0 = std::max(cellOfZ(piece->center.z - ez - kSurfaceMargin), rz0);
        const int z1 = std::min(cellOfZ(piece->center.z + ez + kSurfaceMargin), rz1);
        if (x0 > x1 || z0 > z1) continue;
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
        const float len = std::sqrt(len2);
        const float deckLateral = std::max(0.75f, ramp.halfWidth - 0.25f);
        const float mouthBack = (ramp.h0 < 0.01f) ? 3.2f : 0.0f;
        const float pad = deckLateral + mouthBack;
        const int x0 = std::max(cellOfX(std::min(ramp.p0.x, ramp.p1.x) - pad), rx0);
        const int x1 = std::min(cellOfX(std::max(ramp.p0.x, ramp.p1.x) + pad), rx1);
        const int z0 = std::max(cellOfZ(std::min(ramp.p0.z, ramp.p1.z) - pad), rz0);
        const int z1 = std::min(cellOfZ(std::max(ramp.p0.z, ramp.p1.z) + pad), rz1);
        if (x0 > x1 || z0 > z1) continue;
        const float uMin = -mouthBack / len;
        for (int cz = z0; cz <= z1; ++cz) {
            for (int cx = x0; cx <= x1; ++cx) {
                const Vector3 center = cellCenter(cx, cz);
                const float px = center.x - ramp.p0.x;
                const float pz = center.z - ramp.p0.z;
                const float uRaw = (px * dx + pz * dz) / len2;
                if (uRaw < uMin || uRaw > 1.0f) continue;
                const float u = std::clamp(uRaw, 0.0f, 1.0f);
                const float cxp = ramp.p0.x + dx * u;
                const float czp = ramp.p0.z + dz * u;
                const float distSq = (center.x - cxp) * (center.x - cxp) +
                                     (center.z - czp) * (center.z - czp);
                if (distSq > deckLateral * deckLateral) continue;
                float top = ramp.h0 + (ramp.h1 - ramp.h0) * u;
                if (ramp.h0 < 0.01f) top = std::max(top, kMinElevatedSurface + 0.02f);
                const size_t idx = static_cast<size_t>(index(cx, cz));
                if (top > cellHeight_[idx]) cellHeight_[idx] = top;
            }
        }
    }

    // Filter: keep only cells with a standable surface nothing walls off.
    if (partial) {
        elevatedCells_.erase(
            std::remove_if(elevatedCells_.begin(), elevatedCells_.end(),
                           [&](int cellIdx) {
                               const int cx = cellIdx % cellsX_;
                               const int cz = cellIdx / cellsX_;
                               return cx >= rx0 && cx <= rx1 && cz >= rz0 && cz <= rz1;
                           }),
            elevatedCells_.end());
    }
    for (int cz = rz0; cz <= rz1; ++cz) {
        for (int cx = rx0; cx <= rx1; ++cx) {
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
            elevatedCells_.push_back(static_cast<int>(idx));
            hasElevated_ = true;
        }
    }
    if (partial) {
        hasElevated_ = !elevatedCells_.empty();
    }
}

void TacticalMap::rebuildCoverPoints() {
    coverPoints_.clear();
    if (!buildings_ || !arena_) return;
    for (const Building& building : *buildings_) {
        appendCoverPoints(building, coverPoints_);
    }
    rebuildCoverIndex();
}

void TacticalMap::rebuildCoverIndex() {
    coverGridCols_ = std::max(
        1, static_cast<int>(std::ceil((navMaxX_ - navMinX_) / kCoverCellSize)));
    coverGridRows_ = std::max(
        1, static_cast<int>(std::ceil((navMaxZ_ - navMinZ_) / kCoverCellSize)));
    coverGrid_.assign(static_cast<size_t>(coverGridCols_ * coverGridRows_), {});
    for (uint32_t i = 0; i < static_cast<uint32_t>(coverPoints_.size()); ++i) {
        const Vector3& p = coverPoints_[i].position;
        const int gx = std::clamp(
            static_cast<int>(std::floor((p.x - navMinX_) / kCoverCellSize)),
            0, coverGridCols_ - 1);
        const int gz = std::clamp(
            static_cast<int>(std::floor((p.z - navMinZ_) / kCoverCellSize)),
            0, coverGridRows_ - 1);
        coverGrid_[static_cast<size_t>(gz * coverGridCols_ + gx)].push_back(i);
    }
}

void TacticalMap::queryCoverPoints(const Vector3& center, float radius,
                                   std::vector<CoverPoint>& out) const {
    out.clear();
    if (coverGridCols_ <= 0 || coverGridRows_ <= 0 || coverPoints_.empty()) return;
    const int x0 = std::clamp(
        static_cast<int>(std::floor((center.x - radius - navMinX_) / kCoverCellSize)),
        0, coverGridCols_ - 1);
    const int x1 = std::clamp(
        static_cast<int>(std::floor((center.x + radius - navMinX_) / kCoverCellSize)),
        0, coverGridCols_ - 1);
    const int z0 = std::clamp(
        static_cast<int>(std::floor((center.z - radius - navMinZ_) / kCoverCellSize)),
        0, coverGridRows_ - 1);
    const int z1 = std::clamp(
        static_cast<int>(std::floor((center.z + radius - navMinZ_) / kCoverCellSize)),
        0, coverGridRows_ - 1);
    const float rSq = radius * radius;
    for (int gz = z0; gz <= z1; ++gz) {
        for (int gx = x0; gx <= x1; ++gx) {
            for (const uint32_t idx :
                 coverGrid_[static_cast<size_t>(gz * coverGridCols_ + gx)]) {
                const CoverPoint& cp = coverPoints_[idx];
                const float dx = cp.position.x - center.x;
                const float dz = cp.position.z - center.z;
                if (dx * dx + dz * dz <= rSq) {
                    out.push_back(cp);
                }
            }
        }
    }
}

void TacticalMap::appendCoverPoints(const Building& building,
                                    std::vector<CoverPoint>& out) {
    if (!arena_) return;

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

    {
        bool hasLivePiece = false;
        for (const auto& piece : building.pieces) {
            if (piece && piece->health > 0.0f) {
                hasLivePiece = true;
                break;
            }
        }
        if (!hasLivePiece) return;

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
                out.push_back(CoverPoint{candidate, bestWeight});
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
