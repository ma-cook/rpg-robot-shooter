#include "world/StreetLightSystem.hpp"

#include "world/LightingSystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>

namespace {
// Lamp-post candidates around the road network; the radius activation picks
// whatever falls inside LightingSystem::kStaticLightRadius at runtime.
// Doubled from 60 alongside the uniform-block light pool so the doubled
// activation radius stays fed with real light sources.
constexpr int kMaxStreetLights = 60;
constexpr float kSpacing = 30.4f;  // denser candidates: ~15% more posts placed
constexpr float kPoleHeight = 6.4f;
constexpr float kPoleHalfWidth = 0.09f;
constexpr float kKerbMargin = 1.35f;  // seated squarely on the 2.6u sidewalk behind the curb
constexpr float kRoadClearance = 0.85f;  // never place a pole inside any crossing road
constexpr float kArmReach = 2.0f;
constexpr float kLampY = 6.2f;
constexpr float kDuplicateDistance = 10.0f;
constexpr float kBaseClearance = 0.8f;
constexpr float kHeadClearance = 2.8f;  // keep light pools off nearby facades
constexpr float kLightIntensity = 9.0f;
constexpr float kLightRadius = 22.0f;

constexpr Color kPoleColor = ColorHex(0x303740);
constexpr Color kPoleBaseColor = ColorHex(0x181b20);
constexpr Color kHousingColor = ColorHex(0x14171c);
constexpr Color kLensColor = ColorHex(0xffc56a);
}  // namespace

StreetLightSystem::StreetLightSystem(LightingSystem* lighting) : lighting_(lighting) {}

StreetLightSystem::~StreetLightSystem() {
    poleCells_.clear();
    if (lighting_ == nullptr) return;
    for (int id : lightIds_) lighting_->unregisterPointLight(id);
}

void StreetLightSystem::init(const std::vector<Arena::RoadSegment>& roads,
                             const Arena* arena) {
    poleCells_.clear();
    poleCacheBuilt_ = false;
    generateLights(roads, arena);
    ready_ = true;
    TraceLog(LOG_INFO, "STREETLIGHTS: Generated %zu lamp posts", lights_.size());
}

void StreetLightSystem::generateLights(const std::vector<Arena::RoadSegment>& roads,
                                       const Arena* arena) {
    if (lighting_ == nullptr) return;

    std::vector<StreetLight> candidates;
    candidates.reserve(static_cast<size_t>(kMaxStreetLights) * 2);

    const auto isDuplicate = [&](const Vector3& base) {
        for (const StreetLight& existing : candidates) {
            const float dx = existing.base.x - base.x;
            const float dz = existing.base.z - base.z;
            if (dx * dx + dz * dz <
                kDuplicateDistance * kDuplicateDistance) {
                return true;
            }
        }
        return false;
    };

    // Reject any pole base that falls on ANY road asphalt (including
    // perpendicular avenues & intersections), so lamps stand strictly on
    // sidewalks and never in the middle of a road.
    const auto isOnAnyRoad = [&](const Vector3& p) {
        for (const Arena::RoadSegment& seg : roads) {
            if (std::fabs(p.x - seg.center.x) < seg.half.x + kRoadClearance &&
                std::fabs(p.z - seg.center.z) < seg.half.z + kRoadClearance) {
                return true;
            }
        }
        return false;
    };

    for (size_t roadIndex = 0; roadIndex < roads.size(); ++roadIndex) {
        const Arena::RoadSegment& road = roads[roadIndex];
        // Keep the East & West Cratered Wastelands and South Base cratered flanks completely unlit.
        if (arena != nullptr) {
            const float half = arena->size() * 0.5f;
            if (road.center.x + road.half.x < -half + 4.0f) continue;
            if (road.center.x - road.half.x > half - 4.0f) continue;
            if (road.center.z + road.half.z < -half + 4.0f &&
                std::fabs(road.center.x) > 182.0f) {
                continue;
            }
        }
        const bool alongX = road.half.x >= road.half.z;
        const float halfLength = alongX ? road.half.x : road.half.z;
        const float length = halfLength * 2.0f;
        if (length < kSpacing) continue;

        const float cosYaw = std::cos(road.yaw);
        const float sinYaw = std::sin(road.yaw);
        const Vector3 along = alongX ? Vector3{cosYaw, 0.0f, sinYaw}
                                     : Vector3{-sinYaw, 0.0f, cosYaw};
        const Vector3 lateral = alongX ? Vector3{-sinYaw, 0.0f, cosYaw}
                                       : Vector3{cosYaw, 0.0f, sinYaw};

        const int count = std::max(1, static_cast<int>(length / kSpacing));
        const float slotSpacing = length / static_cast<float>(count);
        // Set the pole on the continuous concrete sidewalk behind the kerb.
        const float lateralHalf = alongX ? road.half.z : road.half.x;
        const float roadOffset = lateralHalf + kKerbMargin;
        for (int i = 0; i < count; ++i) {
            const float alongOffset = -halfLength + slotSpacing * (i + 0.5f);
            int usedSide = ((i + static_cast<int>(roadIndex)) % 2 == 0) ? -1 : 1;

            auto makeBase = [&](int s) {
                return Vector3{
                    road.center.x + along.x * alongOffset +
                        lateral.x * static_cast<float>(s) * roadOffset,
                    0.0f,
                    road.center.z + along.z * alongOffset +
                        lateral.z * static_cast<float>(s) * roadOffset,
                };
            };

            Vector3 base = makeBase(usedSide);
            const auto invalidBase = [&](const Vector3& p) {
                return isOnAnyRoad(p) ||
                       (arena != nullptr &&
                        arena->inBasementRampOpening(p.x, p.z, 4.5f)) ||
                       (arena != nullptr && arena->isBlockedXZ(p, kBaseClearance));
            };
            if (invalidBase(base)) {
                usedSide = -usedSide;
                base = makeBase(usedSide);
                if (invalidBase(base)) continue;
            }

            if (isDuplicate(base)) continue;

            // Reach INWARD over the road (opposite of the side offset!).
            const Vector3 towardRoad{
                -lateral.x * static_cast<float>(usedSide), 0.0f,
                -lateral.z * static_cast<float>(usedSide)};
            const Vector3 head{base.x + towardRoad.x * kArmReach, kLampY,
                               base.z + towardRoad.z * kArmReach};
            if (arena != nullptr && arena->isBlockedXZ(head, kHeadClearance)) continue;

            StreetLight light;
            light.base = base;
            light.head = head;
            light.towardRoad = towardRoad;
            light.yaw = std::atan2(towardRoad.x, towardRoad.z);
            light.lightId = -1;
            candidates.push_back(light);
        }
    }

    if (candidates.empty()) return;

    // Farthest-point selection spreads the fixed light budget over the whole
    // road network instead of exhausting it on the first few road segments.
    std::vector<int> selected;
    selected.reserve(static_cast<size_t>(kMaxStreetLights));
    std::vector<float> nearest(candidates.size(), std::numeric_limits<float>::max());

    size_t seedIndex = 0;
    float seedDistance = std::numeric_limits<float>::max();
    for (size_t i = 0; i < candidates.size(); ++i) {
        const float distance = candidates[i].base.x * candidates[i].base.x +
                               candidates[i].base.z * candidates[i].base.z;
        if (distance < seedDistance) {
            seedDistance = distance;
            seedIndex = i;
        }
    }

    const auto select = [&](size_t index) {
        selected.push_back(static_cast<int>(index));
        for (size_t i = 0; i < candidates.size(); ++i) {
            const float dx = candidates[i].base.x - candidates[index].base.x;
            const float dz = candidates[i].base.z - candidates[index].base.z;
            nearest[i] = std::min(nearest[i], dx * dx + dz * dz);
        }
    };

    if (kMaxStreetLights <= 0) return;
    select(seedIndex);
    while (static_cast<int>(selected.size()) < kMaxStreetLights &&
           selected.size() < candidates.size()) {
        size_t best = 0;
        float bestDistance = -1.0f;
        for (size_t i = 0; i < candidates.size(); ++i) {
            if (nearest[i] > bestDistance) {
                bestDistance = nearest[i];
                best = i;
            }
        }
        select(best);
    }

    int lampIndex = 0;
    for (int index : selected) {
        StreetLight light = candidates[static_cast<size_t>(index)];
        // Alternating lamps are the failing half: steady for long stretches,
        // then a short burst of erratic dim/off steps now and then.
        light.flickers = (lampIndex % 2 == 0);
        light.flickerSeed =
            static_cast<uint32_t>(lampIndex) * 2654435761u ^
            static_cast<uint32_t>(std::abs(light.base.x * 97.0f) * 131.0f +
                                  std::abs(light.base.z * 89.0f) * 73.0f);
        // Lights are registered lazily by the distance-based LOD pool in
        // update(), not here: only the nearest budget lamps stay lit.
        lights_.push_back(light);
        ++lampIndex;
    }
}

int StreetLightSystem::registerLamp(const StreetLight& light) {
    return lighting_->registerPointLight(
        Vector3{light.head.x, light.head.y - 0.3f, light.head.z},
        Vector3{1.0f, 0.78f, 0.46f}, kLightIntensity, kLightRadius,
        light.flickers, light.flickerSeed, /*managed=*/true);
}

int StreetLightSystem::flickeringLightCount() const {
    int count = 0;
    for (const StreetLight& light : lights_) {
        if (light.flickers) ++count;
    }
    return count;
}

void StreetLightSystem::update(float dt, const Vector3& cameraPos) {
    if (!ready_) return;

    // Throttled refresh.
    lodRefreshTimer_ -= dt;
    if (lodRefreshTimer_ > 0.0f) return;
    lodRefreshTimer_ = 0.25f;

    // Radius activation: every lamp within 220u of the camera is lit (beyond
    // 220u dense night fog already fades lamp pools, while emissive lenses
    // remain visible out to 750u).
    constexpr float kLampLightRadius = 220.0f;
    const float radiusSq = kLampLightRadius * kLampLightRadius;
    const float hysteresis = kLampLightRadius * LightingSystem::kLightHysteresis;
    const float hysteresisSq = hysteresis * hysteresis;

    // Deactivate lamps beyond the hysteresis radius.
    for (StreetLight& light : lights_) {
        if (light.lightId < 0) continue;
        const float dx = light.head.x - cameraPos.x;
        const float dz = light.head.z - cameraPos.z;
        if (dx * dx + dz * dz > hysteresisSq) {
            lighting_->unregisterPointLight(light.lightId);
            light.lightId = -1;
        }
    }

    // Activate in-radius lamps, nearest first (reusing scratch buffer).
    candidatesScratch_.clear();
    candidatesScratch_.reserve(lights_.size());
    for (StreetLight& light : lights_) {
        if (light.lightId >= 0) continue;
        const float dx = light.head.x - cameraPos.x;
        const float dz = light.head.z - cameraPos.z;
        const float dSq = dx * dx + dz * dz;
        if (dSq > radiusSq) continue;
        candidatesScratch_.push_back(RankedLamp{dSq, &light});
    }
    std::sort(candidatesScratch_.begin(), candidatesScratch_.end(),
              [](const RankedLamp& a, const RankedLamp& b) { return a.distance < b.distance; });
    for (const RankedLamp& candidate : candidatesScratch_) {
        if (lighting_->managedLightCount() >= lighting_->managedLightBudget()) break;
        candidate.lamp->lightId = registerLamp(*candidate.lamp);
    }

    lightIds_.clear();
    activeLampCount_ = 0;
    for (StreetLight& light : lights_) {
        if (light.lightId >= 0) {
            lightIds_.push_back(light.lightId);
            ++activeLampCount_;
        }
    }
}

void StreetLightSystem::ensurePoleCache() const {
    if (poleCacheBuilt_ || lights_.empty() || lighting_ == nullptr || !lighting_->isReady()) {
        return;
    }
    poleCacheBuilt_ = true;

    struct Acc {
        std::vector<float> pos;
        std::vector<float> nrm;
        std::vector<float> uv;
        std::vector<unsigned char> col;
        std::vector<unsigned short> idx;
    };
    struct CellAcc {
        Acc acc[kSurfaceKindCount];
        Vector3 bMin{1e30f, 1e30f, 1e30f};
        Vector3 bMax{-1e30f, -1e30f, -1e30f};
        bool any = false;
    };
    constexpr float kCellSize = 300.0f;
    std::unordered_map<int64_t, CellAcc> cells;
    const auto cellKey = [](float x, float z) -> int64_t {
        const int cx = static_cast<int>(std::floor(x / kCellSize));
        const int cz = static_cast<int>(std::floor(z / kCellSize));
        return (static_cast<int64_t>(cx) << 32) ^
               static_cast<int64_t>(static_cast<uint32_t>(cz));
    };

    const auto appendCube = [&](CellAcc& cell, SurfaceKind surface, const Vector3& center,
                                const Vector3& size, Color color,
                                float yaw, float taper) {
        Acc& a = cell.acc[static_cast<int>(surface)];
        if (a.pos.size() / 3 + LightingSystem::kCubeVertexCount >= 65500) return;
        Vector3 vPos[LightingSystem::kCubeVertexCount];
        Vector3 vNrm[LightingSystem::kCubeVertexCount];
        Vector2 vUv[LightingSystem::kCubeVertexCount];
        LightingSystem::writeCubeVertices(
            center, size, yaw, 0.0f, 0.0f,
            LightingSystem::tileSizeFor(surface), taper, vPos, vNrm, vUv);
        const unsigned short base = static_cast<unsigned short>(a.pos.size() / 3);
        for (int i = 0; i < LightingSystem::kCubeVertexCount; ++i) {
            a.pos.push_back(vPos[i].x); a.pos.push_back(vPos[i].y); a.pos.push_back(vPos[i].z);
            a.nrm.push_back(vNrm[i].x); a.nrm.push_back(vNrm[i].y); a.nrm.push_back(vNrm[i].z);
            a.uv.push_back(vUv[i].x);   a.uv.push_back(vUv[i].y);
            a.col.push_back(color.r);   a.col.push_back(color.g);
            a.col.push_back(color.b);   a.col.push_back(color.a);
            cell.bMin.x = std::min(cell.bMin.x, vPos[i].x);
            cell.bMin.y = std::min(cell.bMin.y, vPos[i].y);
            cell.bMin.z = std::min(cell.bMin.z, vPos[i].z);
            cell.bMax.x = std::max(cell.bMax.x, vPos[i].x);
            cell.bMax.y = std::max(cell.bMax.y, vPos[i].y);
            cell.bMax.z = std::max(cell.bMax.z, vPos[i].z);
            cell.any = true;
        }
        for (int face = 0; face < 6; ++face) {
            const unsigned short fb = static_cast<unsigned short>(base + face * 4);
            a.idx.push_back(fb);     a.idx.push_back(static_cast<unsigned short>(fb + 1));
            a.idx.push_back(static_cast<unsigned short>(fb + 2));
            a.idx.push_back(fb);     a.idx.push_back(static_cast<unsigned short>(fb + 2));
            a.idx.push_back(static_cast<unsigned short>(fb + 3));
        }
    };

    for (const StreetLight& light : lights_) {
        CellAcc& cell = cells[cellKey(light.base.x, light.base.z)];
        appendCube(cell, SurfaceKind::Concrete,
                   Vector3{light.base.x, 0.24f, light.base.z},
                   Vector3{0.46f, 0.34f, 0.46f}, ColorHex(0x888c92), 0.0f, 0.68f);
        appendCube(cell, SurfaceKind::Metal,
                   Vector3{light.base.x, kPoleHeight * 0.5f, light.base.z},
                   Vector3{kPoleHalfWidth * 2.2f, kPoleHeight, kPoleHalfWidth * 2.2f},
                   ColorHex(0x78808a), 0.0f, 0.62f);
        appendCube(cell, SurfaceKind::Metal,
                   Vector3{light.base.x + light.towardRoad.x * kArmReach * 0.5f,
                           kLampY + 0.14f,
                           light.base.z + light.towardRoad.z * kArmReach * 0.5f},
                   Vector3{0.10f, 0.10f, kArmReach}, ColorHex(0x78808a), light.yaw, 0.85f);
        appendCube(cell, SurfaceKind::Metal, light.head, Vector3{0.58f, 0.22f, 0.42f},
                   kHousingColor, light.yaw, 0.72f);
    }

    poleCells_.clear();
    poleCells_.reserve(cells.size());
    for (auto& kv : cells) {
        const CellAcc& cell = kv.second;
        if (!cell.any) continue;
        PoleCell pc;
        pc.boundsMin = cell.bMin;
        pc.boundsMax = cell.bMax;
        pc.boundsCenter = Vector3Scale(Vector3Add(cell.bMin, cell.bMax), 0.5f);
        pc.boundsRadius =
            Vector3Length(Vector3Scale(Vector3Subtract(cell.bMax, cell.bMin), 0.5f));
        auto cache = std::make_unique<StaticCubeMeshCache>();
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            const Acc& a = cell.acc[s];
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
            RL_FREE(m.vertices);  m.vertices = nullptr;
            RL_FREE(m.normals);   m.normals = nullptr;
            RL_FREE(m.texcoords); m.texcoords = nullptr;
            RL_FREE(m.colors);    m.colors = nullptr;
            cache->meshes[s] = m;
        }
        pc.cache = std::move(cache);
        poleCells_.push_back(std::move(pc));
    }
}

void StreetLightSystem::draw(const geom::Frustum* frustum,
                             const Vector3* cameraPos) const {
    if (!ready_ || lighting_ == nullptr) return;

    // Static lamp plinths, poles, arms, and housings draw from frustum/fog-culled
    // 300u spatial cells queued into the surface-grouped static mesh pass.
    ensurePoleCache();
    const float fogMax = LightingSystem::kFogEnd + 16.0f;
    const float fogSq = fogMax * fogMax;
    for (const PoleCell& pc : poleCells_) {
        if (!pc.cache) continue;
        if (cameraPos != nullptr) {
            const Vector3 clamped{
                std::clamp(cameraPos->x, pc.boundsMin.x, pc.boundsMax.x),
                std::clamp(cameraPos->y, pc.boundsMin.y, pc.boundsMax.y),
                std::clamp(cameraPos->z, pc.boundsMin.z, pc.boundsMax.z),
            };
            if (Vector3DistanceSqr(*cameraPos, clamped) > fogSq) continue;
        }
        if (frustum != nullptr &&
            !frustum->intersectsSphere(pc.boundsCenter, pc.boundsRadius)) {
            continue;
        }
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            if (pc.cache->meshes[s].vertexCount > 0) {
                lighting_->queueStaticCubeMesh(pc.cache->meshes[s],
                                               static_cast<SurfaceKind>(s));
            }
        }
    }

    // Only the flickering emissive lenses stay dynamic (frustum + fog culled).
    const float lensRangeSq =
        (LightingSystem::kFogEnd * 2.5f) * (LightingSystem::kFogEnd * 2.5f);
    for (const StreetLight& light : lights_) {
        if (cameraPos != nullptr &&
            Vector3DistanceSqr(*cameraPos, light.head) > lensRangeSq) {
            continue;
        }
        if (frustum != nullptr &&
            !frustum->intersectsSphere(light.head, 1.5f)) {
            continue;
        }
        const float lensLevel =
            light.flickers
                ? LightingSystem::flickerLevel(light.flickerSeed, lighting_->time())
                : 1.0f;
        lighting_->drawCube(
            Vector3{light.head.x, light.head.y - 0.15f, light.head.z},
            Vector3{0.46f, 0.05f, 0.30f}, kLensColor, light.yaw, true,
            6.0f * lensLevel);
    }
}
