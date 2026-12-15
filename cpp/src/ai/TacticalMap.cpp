#include "ai/TacticalMap.hpp"

#include <algorithm>
#include <limits>
#include <queue>

#include "math/Geom.hpp"
#include "world/Arena.hpp"
#include "world/BuildingFactory.hpp"

namespace {
constexpr float kSqrt2 = 1.41421356f;
constexpr int kGridSearchRadius = 7;
constexpr int kCoverSamples = 16;
// 6 m building half-width + 1 m foundation overhang + agent clearance + margin.
// A square perimeter keeps every sample outside the foundation's expanded box.
constexpr float kCoverStandoff = 8.35f;
constexpr float kGroundBlockerEpsilon = 1e-3f;

struct OpenNode {
    float f;
    int cell;
};

struct OpenNodeGreater {
    bool operator()(const OpenNode& a, const OpenNode& b) const { return a.f > b.f; }
};
}  // namespace

void TacticalMap::configure(const Arena* arena, const std::vector<Building>* buildings) {
    arena_ = arena;
    buildings_ = buildings;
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

std::optional<Vector3> TacticalMap::snapToWalkable(const Vector3& point) const {
    if (!ready_) return std::nullopt;
    const int cx = static_cast<int>(std::floor((point.x + kNavHalfExtent) / kCellSize));
    const int cz = static_cast<int>(std::floor((point.z + kNavHalfExtent) / kCellSize));
    const auto cell = nearestWalkableCell(cx, cz, kGridSearchRadius);
    if (!cell) return std::nullopt;
    return cellCenter(*cell % cellsX_, *cell / cellsX_);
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

    if (!buildings_) return true;

    for (const Building& building : *buildings_) {
        const BoundingBox bounds{
            Vector3{building.origin.x - 7.5f, 0.0f, building.origin.z - 7.5f},
            Vector3{building.origin.x + 7.5f, 40.0f, building.origin.z + 7.5f},
        };
        if (!buildingBoundsHit(bounds, from, dir, distance)) continue;

        for (const auto& piece : building.pieces) {
            if (!piece || piece->health <= 0.0f) continue;
            const float t = geom::rayObb(from, dir, piece->center, piece->half, piece->yaw, 0.0f,
                                         distance);
            if (t >= 0.0f && t < distance - kEps) return false;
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

bool TacticalMap::findPath(const Vector3& from, const Vector3& to,
                           std::vector<Vector3>& pathOut) const {
    pathOut.clear();
    if (!ready_) return false;

    const int startCx = static_cast<int>(std::floor((from.x + kNavHalfExtent) / kCellSize));
    const int startCz = static_cast<int>(std::floor((from.z + kNavHalfExtent) / kCellSize));
    const int goalCx = static_cast<int>(std::floor((to.x + kNavHalfExtent) / kCellSize));
    const int goalCz = static_cast<int>(std::floor((to.z + kNavHalfExtent) / kCellSize));

    const auto start = nearestWalkableCell(startCx, startCz, kGridSearchRadius);
    const auto goal = nearestWalkableCell(goalCx, goalCz, kGridSearchRadius);
    if (!start || !goal) return false;

    const int cellCount = cellsX_ * cellsZ_;
    const float inf = std::numeric_limits<float>::infinity();
    std::vector<float> gScore(static_cast<size_t>(cellCount), inf);
    std::vector<int> parent(static_cast<size_t>(cellCount), -1);
    std::vector<uint8_t> closed(static_cast<size_t>(cellCount), 0);

    auto heuristic = [&](int cell) {
        const int cx = cell % cellsX_;
        const int cz = cell / cellsX_;
        const int gx = *goal % cellsX_;
        const int gz = *goal / cellsX_;
        const int dx = std::abs(cx - gx);
        const int dz = std::abs(cz - gz);
        const int diagonal = std::min(dx, dz);
        return static_cast<float>(dx + dz) + (kSqrt2 - 2.0f) * static_cast<float>(diagonal);
    };

    std::priority_queue<OpenNode, std::vector<OpenNode>, OpenNodeGreater> open;
    gScore[static_cast<size_t>(*start)] = 0.0f;
    open.push(OpenNode{heuristic(*start), *start});

    static constexpr int kDirs[8][2] = {
        {-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {-1, 1}, {1, -1}, {1, 1},
    };

    bool found = false;
    while (!open.empty()) {
        const OpenNode current = open.top();
        open.pop();
        if (closed[static_cast<size_t>(current.cell)]) continue;
        if (current.cell == *goal) {
            found = true;
            break;
        }
        closed[static_cast<size_t>(current.cell)] = 1;

        const int cx = current.cell % cellsX_;
        const int cz = current.cell / cellsX_;
        for (const auto& dir : kDirs) {
            const int nx = cx + dir[0];
            const int nz = cz + dir[1];
            if (!walkableCell(nx, nz)) continue;
            const bool diagonal = dir[0] != 0 && dir[1] != 0;
            if (diagonal && (!walkableCell(cx + dir[0], cz) || !walkableCell(cx, cz + dir[1]))) {
                continue;
            }
            const int next = index(nx, nz);
            if (closed[static_cast<size_t>(next)]) continue;
            const float cost = diagonal ? kSqrt2 : 1.0f;
            const float candidate = gScore[static_cast<size_t>(current.cell)] + cost;
            if (candidate >= gScore[static_cast<size_t>(next)]) continue;
            gScore[static_cast<size_t>(next)] = candidate;
            parent[static_cast<size_t>(next)] = current.cell;
            open.push(OpenNode{candidate + heuristic(next), next});
        }
    }

    if (!found) return false;

    std::vector<Vector3> raw;
    for (int cell = *goal; cell != -1; cell = parent[static_cast<size_t>(cell)]) {
        raw.push_back(cellCenter(cell % cellsX_, cell / cellsX_));
        if (cell == *start) break;
    }
    std::reverse(raw.begin(), raw.end());
    if (raw.empty()) return false;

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
    if (!buildings_) return 0;
    int count = 0;
    for (const Building& building : *buildings_) {
        for (const auto& piece : building.pieces) {
            if (!piece || piece->health <= kGroundBlockerEpsilon) continue;
            if (piece->type == PieceType::Foundation ||
                piece->type == PieceType::FoundationStep ||
                piece->type == PieceType::Pillar ||
                (piece->type == PieceType::FloorPanel && piece->floorIndex == 0)) {
                ++count;
            }
        }
    }
    return count;
}

void TacticalMap::refreshIfNeeded() {
    if (!arena_ || !buildings_) return;
    const int count = countGroundBlockers();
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

    for (int cz = 0; cz < cellsZ_; ++cz) {
        for (int cx = 0; cx < cellsX_; ++cx) {
            const Vector3 center = cellCenter(cx, cz);
            if (!arena_->isBlockedXZ(center, kAgentRadius)) {
                walkable_[static_cast<size_t>(index(cx, cz))] = 1;
            }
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

        for (int sample = 0; sample < kCoverSamples; ++sample) {
            const float perimeter =
                (static_cast<float>(sample) + 0.5f) / static_cast<float>(kCoverSamples) * 4.0f;
            const int side = static_cast<int>(perimeter);
            const float along = (perimeter - static_cast<float>(side)) * 2.0f - 1.0f;
            const float offset = along * kCoverStandoff;
            Vector3 candidate{};
            switch (side) {
                case 0: candidate = {kCoverStandoff, 0.0f, offset}; break;
                case 1: candidate = {-offset, 0.0f, kCoverStandoff}; break;
                case 2: candidate = {-kCoverStandoff, 0.0f, -offset}; break;
                default: candidate = {offset, 0.0f, -kCoverStandoff}; break;
            }
            candidate.x += building.origin.x;
            candidate.z += building.origin.z;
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
