#include "world/CityChunkRenderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <future>
#include <thread>
#include <unordered_map>

#include "rlgl.h"

namespace {
struct PackedChunkVertex {
    float px, py, pz;          // attrib 0 (offset 0)
    float nx, ny, nz;          // attrib 2 (offset 12)
    float u, v;                // attrib 1 (offset 24)
    unsigned char r, g, b, a;  // attrib 3 (offset 32)
};
static_assert(sizeof(PackedChunkVertex) == 36, "PackedChunkVertex must be tightly packed 36 bytes");

unsigned int gSharedQuadEbo = 0;

unsigned int ensureSharedQuadEbo() {
    if (gSharedQuadEbo != 0) return gSharedQuadEbo;
    std::vector<unsigned short> indices(
        static_cast<size_t>(CityChunkRenderer::kMaxFacesPerSubMesh) * 6u);
    for (int f = 0; f < CityChunkRenderer::kMaxFacesPerSubMesh; ++f) {
        const unsigned short base = static_cast<unsigned short>(f * 4);
        indices[static_cast<size_t>(f) * 6u + 0u] = base;
        indices[static_cast<size_t>(f) * 6u + 1u] = static_cast<unsigned short>(base + 1);
        indices[static_cast<size_t>(f) * 6u + 2u] = static_cast<unsigned short>(base + 2);
        indices[static_cast<size_t>(f) * 6u + 3u] = base;
        indices[static_cast<size_t>(f) * 6u + 4u] = static_cast<unsigned short>(base + 2);
        indices[static_cast<size_t>(f) * 6u + 5u] = static_cast<unsigned short>(base + 3);
    }
    gSharedQuadEbo = rlLoadVertexBufferElement(
        indices.data(), static_cast<int>(indices.size() * sizeof(unsigned short)), false);
    rlDisableVertexBufferElement();
    return gSharedQuadEbo;
}
}  // namespace

void CityChunkRenderer::releaseProcessCache() {
    if (gSharedQuadEbo != 0 && IsWindowReady()) {
        rlUnloadVertexBuffer(gSharedQuadEbo);
    }
    gSharedQuadEbo = 0;
}

CityChunkRenderer::~CityChunkRenderer() {
    shutdown();
}

void CityChunkRenderer::SurfaceSubMeshes::clear() {
    for (int s = 0; s < kSurfaceKindCount; ++s) {
        for (Mesh& m : meshes[s]) {
            if (m.vertexCount > 0 || m.vaoId != 0 || m.vboId != nullptr) {
                deferUnloadMesh(m);
            }
        }
        meshes[s].clear();
    }
}

bool CityChunkRenderer::SurfaceSubMeshes::empty() const {
    for (int s = 0; s < kSurfaceKindCount; ++s) {
        if (!meshes[s].empty()) return false;
    }
    return true;
}

void CityChunkRenderer::shutdown() {
    for (auto& fut : prewarmInFlight_) {
        if (fut.valid()) fut.wait();
    }
    prewarmInFlight_.clear();
    chunks_.clear();
    buildingToChunk_.clear();
    detached_.clear();
    detachTime_.clear();
    visibleScratch_.clear();
    totalChunkBakes_ = 0;
    prewarmCursor_ = 0;
    prewarmLaunched_ = 0;
    prewarmUploadedVaos_ = 0;
    prewarmMidSkipped_ = 0;
    prewarmCpuWaitSec_ = 0.0;
    prewarmGpuUploadSec_ = 0.0;
}

int CityChunkRenderer::uploadSplitBuffers(const BakedSurfaceBuffers& buf,
                                          SurfaceSubMeshes& out) {
    out.clear();
    const unsigned int sharedEbo = ensureSharedQuadEbo();
    static std::vector<PackedChunkVertex> packedScratch;
    int uploadedCount = 0;

    for (int si = 0; si < kSurfaceKindCount; ++si) {
        const int totalFaces = buf.faces[si];
        if (totalFaces <= 0) continue;

        const float* srcPos = buf.pos[si].data();
        const float* srcNrm = buf.nrm[si].data();
        const float* srcUv = buf.uv[si].data();
        const unsigned char* srcCol = buf.col[si].data();

        int faceOffset = 0;
        while (faceOffset < totalFaces) {
            const int batchFaces = std::min(kMaxFacesPerSubMesh, totalFaces - faceOffset);
            const int verts = batchFaces * 4;
            const size_t vOff = static_cast<size_t>(faceOffset) * 4u;

            packedScratch.resize(static_cast<size_t>(verts));
            PackedChunkVertex* dst = packedScratch.data();
            const float* p = srcPos + vOff * 3u;
            const float* n = srcNrm + vOff * 3u;
            const float* u = srcUv + vOff * 2u;
            const unsigned char* c = srcCol + vOff * 4u;
            for (int vi = 0; vi < verts; ++vi) {
                dst[vi].px = p[0]; dst[vi].py = p[1]; dst[vi].pz = p[2];
                dst[vi].nx = n[0]; dst[vi].ny = n[1]; dst[vi].nz = n[2];
                dst[vi].u  = u[0]; dst[vi].v  = u[1];
                dst[vi].r  = c[0]; dst[vi].g  = c[1]; dst[vi].b  = c[2]; dst[vi].a = c[3];
                p += 3; n += 3; u += 2; c += 4;
            }

            // Direct single interleaved VBO + shared static quad EBO upload:
            // eliminates 4 separate VBO allocations, 5 RL_MALLOC/RL_FREE pairs,
            // per-submesh index generation, and ~2,400 UploadMesh TraceLog lines!
            Mesh mesh{};
            mesh.vertexCount = verts;
            mesh.triangleCount = batchFaces * 2;
            mesh.vaoId = rlLoadVertexArray();
            rlEnableVertexArray(mesh.vaoId);
            mesh.vboId = static_cast<unsigned int*>(RL_CALLOC(9, sizeof(unsigned int)));
            mesh.vboId[0] = rlLoadVertexBuffer(
                packedScratch.data(),
                static_cast<int>(static_cast<size_t>(verts) * sizeof(PackedChunkVertex)),
                false);
            rlSetVertexAttribute(0, 3, RL_FLOAT, false, sizeof(PackedChunkVertex),
                                 static_cast<int>(offsetof(PackedChunkVertex, px)));
            rlEnableVertexAttribute(0);
            rlSetVertexAttribute(1, 2, RL_FLOAT, false, sizeof(PackedChunkVertex),
                                 static_cast<int>(offsetof(PackedChunkVertex, u)));
            rlEnableVertexAttribute(1);
            rlSetVertexAttribute(2, 3, RL_FLOAT, false, sizeof(PackedChunkVertex),
                                 static_cast<int>(offsetof(PackedChunkVertex, nx)));
            rlEnableVertexAttribute(2);
            rlSetVertexAttribute(3, 4, RL_UNSIGNED_BYTE, true, sizeof(PackedChunkVertex),
                                 static_cast<int>(offsetof(PackedChunkVertex, r)));
            rlEnableVertexAttribute(3);
            rlEnableVertexBufferElement(sharedEbo);
            rlDisableVertexArray();
            rlDisableVertexBuffer();
            rlDisableVertexBufferElement();
            // Non-null 2-byte sentinel so direct-VAO draw calls dispatch indexed draws
            // and UnloadMesh frees it cleanly without touching sharedEbo (vboId[6] == 0).
            mesh.indices = static_cast<unsigned short*>(RL_MALLOC(sizeof(unsigned short)));
            if (mesh.indices != nullptr) *mesh.indices = 0;

            out.meshes[si].push_back(mesh);
            ++uploadedCount;
            faceOffset += batchFaces;
        }
    }
    return uploadedCount;
}

void CityChunkRenderer::configure(const std::vector<Building>& buildings) {
    shutdown();
    buildingToChunk_.assign(buildings.size(), -1);
    detached_.assign(buildings.size(), 0);
    detachTime_.assign(buildings.size(), -10.0);

    std::unordered_map<int64_t, int> keyToChunk;
    const auto makeKey = [](int cx, int cz) -> int64_t {
        return (static_cast<int64_t>(cx) << 32) ^
               static_cast<int64_t>(static_cast<uint32_t>(cz));
    };

    for (size_t i = 0; i < buildings.size(); ++i) {
        const Building& b = buildings[i];
        const int cx = static_cast<int>(std::floor(b.origin.x / kChunkSize));
        const int cz = static_cast<int>(std::floor(b.origin.z / kChunkSize));
        const int64_t key = makeKey(cx, cz);

        int chunkIdx = -1;
        const auto it = keyToChunk.find(key);
        if (it == keyToChunk.end()) {
            chunkIdx = static_cast<int>(chunks_.size());
            keyToChunk[key] = chunkIdx;
            Chunk c;
            c.cx = cx;
            c.cz = cz;
            c.boundsMin = b.boundsMin;
            c.boundsMax = b.boundsMax;
            chunks_.push_back(std::move(c));
        } else {
            chunkIdx = it->second;
            Chunk& c = chunks_[static_cast<size_t>(chunkIdx)];
            c.boundsMin.x = std::min(c.boundsMin.x, b.boundsMin.x);
            c.boundsMin.y = std::min(c.boundsMin.y, b.boundsMin.y);
            c.boundsMin.z = std::min(c.boundsMin.z, b.boundsMin.z);
            c.boundsMax.x = std::max(c.boundsMax.x, b.boundsMax.x);
            c.boundsMax.y = std::max(c.boundsMax.y, b.boundsMax.y);
            c.boundsMax.z = std::max(c.boundsMax.z, b.boundsMax.z);
        }

        Chunk& c = chunks_[static_cast<size_t>(chunkIdx)];
        c.buildingIndices.push_back(i);
        if (!b.lightFixtures.empty()) c.hasAnyLightFixtures = true;
        buildingToChunk_[i] = chunkIdx;
    }

    for (Chunk& c : chunks_) {
        c.boundsCenter = Vector3Scale(Vector3Add(c.boundsMin, c.boundsMax), 0.5f);
        const Vector3 half = Vector3Scale(Vector3Subtract(c.boundsMax, c.boundsMin), 0.5f);
        c.boundsRadius = Vector3Length(half);
        bool anyCanMid = false;
        for (const size_t bIdx : c.buildingIndices) {
            if (buildings[bIdx].canUseMidLod()) {
                anyCanMid = true;
                break;
            }
        }
        c.midUsesNear = !anyCanMid;
    }

    TraceLog(LOG_INFO, "CHUNKS: CityChunkRenderer partitioned %zu buildings into %zu 150u blocks",
             buildings.size(), chunks_.size());
}

void CityChunkRenderer::reattachSettledInChunk(const Chunk& /*chunk*/,
                                               const std::vector<Building>& /*buildings*/,
                                               double /*now*/) const {
    // Damaged buildings stay permanently detached onto their small per-building
    // cache rather than bouncing back into the 150u city chunk every 3 seconds,
    // which previously caused repeated multi-VAO unload+upload storms in combat.
}

void CityChunkRenderer::bakeChunkNear(const Chunk& chunk,
                                      const std::vector<Building>& buildings,
                                      double now) const {
    reattachSettledInChunk(chunk, buildings, now);
    bakeScratch_.clear();
    for (const size_t bIdx : chunk.buildingIndices) {
        const Building& b = buildings[bIdx];
        if (bIdx < detached_.size() && detached_[bIdx] != 0) continue;
        b.appendNearGeometry(bakeScratch_);
        if (b.cacheDirtyFlag_ != nullptr) *b.cacheDirtyFlag_ = false;
        b.renderCache.reset();
    }
    uploadSplitBuffers(bakeScratch_, chunk.nearMeshes);
    chunk.nearBuilt = true;
    chunk.nearDirty = false;
    ++totalChunkBakes_;
}

void CityChunkRenderer::bakeChunkMid(const Chunk& chunk,
                                     const std::vector<Building>& buildings,
                                     double now) const {
    if (chunk.midUsesNear) {
        if (!chunk.nearBuilt || chunk.nearDirty) {
            bakeChunkNear(chunk, buildings, now);
        }
        chunk.midBuilt = true;
        chunk.midDirty = false;
        return;
    }
    reattachSettledInChunk(chunk, buildings, now);
    bakeScratch_.clear();
    for (const size_t bIdx : chunk.buildingIndices) {
        const Building& b = buildings[bIdx];
        if (bIdx < detached_.size() && detached_[bIdx] != 0) continue;
        if (b.canUseMidLod()) {
            b.appendMidLodGeometry(bakeScratch_);
        } else {
            b.appendNearGeometry(bakeScratch_);
        }
        if (b.cacheDirtyFlag_ != nullptr) *b.cacheDirtyFlag_ = false;
        b.midLodCache.reset();
    }
    uploadSplitBuffers(bakeScratch_, chunk.midLodMeshes);
    chunk.midBuilt = true;
    chunk.midDirty = false;
    ++totalChunkBakes_;
}

int CityChunkRenderer::draw(const std::vector<Building>& buildings,
                            const LightingSystem& lighting,
                            const geom::Frustum* frustum,
                            const Vector3& cameraPos) const {
    lastDrawnChunks_ = 0;
    lastMidLodChunks_ = 0;
    lastDetachedDrawn_ = 0;
    if (chunks_.empty()) return 0;

    const double now = GetTime();
    const double frameBakeStart = now;
    constexpr double kRuntimeBakeBudgetSec = 0.0015;  // <= 1.5 ms for combat rebakes
    const float fogEnd = LightingSystem::kFogEnd;
    const float orbRange = LightingSystem::kFogEnd * 4.0f;

    visibleScratch_.clear();

    for (int ci = 0; ci < static_cast<int>(chunks_.size()); ++ci) {
        const Chunk& chunk = chunks_[static_cast<size_t>(ci)];
        if (frustum != nullptr &&
            !frustum->intersectsSphere(chunk.boundsCenter, chunk.boundsRadius)) {
            continue;
        }
        // Distance from camera to nearest point on the chunk AABB
        const Vector3 clamped{
            std::clamp(cameraPos.x, chunk.boundsMin.x, chunk.boundsMax.x),
            std::clamp(cameraPos.y, chunk.boundsMin.y, chunk.boundsMax.y),
            std::clamp(cameraPos.z, chunk.boundsMin.z, chunk.boundsMax.z),
        };
        const float minDist = Vector3Distance(cameraPos, clamped);

        if (minDist > fogEnd + 5.0f) {
            // Beyond opaque fog: emit distant glowing building fixture orbs only.
            if (chunk.hasAnyLightFixtures && minDist <= orbRange) {
                for (const size_t bIdx : chunk.buildingIndices) {
                    buildings[bIdx].drawFixtureGlows(&lighting, frustum, &cameraPos, true);
                }
            }
            continue;
        }

        visibleScratch_.push_back(ci);
    }

    // Sort visible city blocks front-to-back so foreground blocks populate Z first.
    std::sort(visibleScratch_.begin(), visibleScratch_.end(),
              [&](int a, int b) {
                  const float da = Vector3DistanceSqr(cameraPos, chunks_[static_cast<size_t>(a)].boundsCenter);
                  const float db = Vector3DistanceSqr(cameraPos, chunks_[static_cast<size_t>(b)].boundsCenter);
                  return da < db;
              });

    int bakesThisFrame = 0;
    int chunkRenderedBuildings = 0;

    for (const int ci : visibleScratch_) {
        const Chunk& chunk = chunks_[static_cast<size_t>(ci)];

        // Measure horizontal XZ distance to chunk footprint with 15u hysteresis
        // so looking up/down (vertical third-person camera boom movement) or
        // walking across the 155u boundary NEVER flips Near <-> Mid-LOD!
        const float clampedX = std::clamp(cameraPos.x, chunk.boundsMin.x, chunk.boundsMax.x);
        const float clampedZ = std::clamp(cameraPos.z, chunk.boundsMin.z, chunk.boundsMax.z);
        const float minDist = std::hypot(cameraPos.x - clampedX, cameraPos.z - clampedZ);
        if (!chunk.usingMidLod && minDist >= kMidLodEnterDist) {
            chunk.usingMidLod = true;
        } else if (chunk.usingMidLod && minDist <= kMidLodExitDist) {
            chunk.usingMidLod = false;
        }
        const bool useMidLod = chunk.usingMidLod;
        const bool effectiveMid = useMidLod && !chunk.midUsesNear;

        // Detect newly damaged / collapsing buildings inside this visible chunk.
        // Once detached, a building stays detached on its small per-building
        // cache so the surrounding 150u chunk VBO never thrashes on every shot.
        bool newlyDetached = false;
        for (const size_t bIdx : chunk.buildingIndices) {
            const Building& b = buildings[bIdx];
            const bool dirty = (b.cacheDirtyFlag_ != nullptr && *b.cacheDirtyFlag_);
            const bool falling = !b.renderCacheBakeable();
            if (dirty || falling) {
                detachTime_[bIdx] = now;
                if (detached_[bIdx] == 0) {
                    detached_[bIdx] = 1;
                    newlyDetached = true;
                    // Defer this building's per-building VAO bake by one cooldown
                    // so the chunk re-bake and building re-bake never collide on
                    // the exact same combat frame!
                    b.deferCacheBakeUntil(now);
                    // Consume the dirty flag on detach so subsequent frames
                    // only trigger on actual NEW damage hits.
                    if (b.cacheDirtyFlag_ != nullptr) *b.cacheDirtyFlag_ = false;
                    chunk.nearDirty = true;
                    chunk.midDirty = true;
                    chunk.lastDirtyTime = now;
                    // Drop ONLY the currently active LOD's stale meshes right away
                    // (queued via deferUnloadMesh) so the newly damaged building
                    // never double-renders; the inactive LOD refreshes silently on
                    // a quiet frame before the player crosses the 155u boundary.
                    if (effectiveMid) {
                        chunk.midLodMeshes.clear();
                        chunk.midBuilt = false;
                    } else {
                        chunk.nearMeshes.clear();
                        chunk.nearBuilt = false;
                    }
                }
            }
        }

        const bool coldStart = (chunk.lastDirtyTime < 0.0);
        const int bakeBudget = coldStart ? kMaxColdChunkBakesPerFrame : kMaxChunkBakesPerFrame;
        const bool cooldownReady =
            coldStart || newlyDetached || (now - chunk.lastDirtyTime >= kChunkRebakeCooldown);

        if (effectiveMid) {
            if ((!chunk.midBuilt || chunk.midDirty) && cooldownReady &&
                (bakesThisFrame < bakeBudget || newlyDetached) &&
                (GetTime() - frameBakeStart) < kRuntimeBakeBudgetSec &&
                tryConsumeFrameMeshBakeBudget(/*criticalDestruction=*/newlyDetached)) {
                bakeChunkMid(chunk, buildings, now);
                ++bakesThisFrame;
            }
        } else {
            if ((!chunk.nearBuilt || chunk.nearDirty) && cooldownReady &&
                (bakesThisFrame < bakeBudget || newlyDetached) &&
                (GetTime() - frameBakeStart) < kRuntimeBakeBudgetSec &&
                tryConsumeFrameMeshBakeBudget(/*criticalDestruction=*/newlyDetached)) {
                bakeChunkNear(chunk, buildings, now);
                ++bakesThisFrame;
            }
        }

        const bool canDrawChunk =
            effectiveMid ? (chunk.midBuilt && !chunk.midDirty)
                         : (chunk.nearBuilt && !chunk.nearDirty);

        if (canDrawChunk) {
            const SurfaceSubMeshes& sub = effectiveMid ? chunk.midLodMeshes : chunk.nearMeshes;
            for (int si = 0; si < kSurfaceKindCount; ++si) {
                for (const Mesh& m : sub.meshes[si]) {
                    lighting.queueStaticCubeMesh(m, static_cast<SurfaceKind>(si), useMidLod);
                }
            }
            ++lastDrawnChunks_;
            if (useMidLod) ++lastMidLodChunks_;

            // Draw fixture glows for attached buildings + individual draw for detached ones.
            for (const size_t bIdx : chunk.buildingIndices) {
                const Building& b = buildings[bIdx];
                if (detached_[bIdx] != 0) {
                    b.draw(&lighting, frustum, &cameraPos, /*allowStaticCache=*/true);
                    ++lastDetachedDrawn_;
                } else {
                    if (chunk.hasAnyLightFixtures) {
                        b.drawFixtureGlows(&lighting, frustum, &cameraPos, true);
                    }
                    ++chunkRenderedBuildings;
                }
            }
        } else {
            // Chunk is waiting 1-2 frames to bake: draw pieces directly WITHOUT
            // allocating throwaway per-building VAO caches that would be
            // immediately unloaded when the chunk bakes on the next frame!
            for (const size_t bIdx : chunk.buildingIndices) {
                const Building& b = buildings[bIdx];
                const bool isDetached = detached_[bIdx] != 0;
                b.draw(&lighting, frustum, &cameraPos, /*allowStaticCache=*/isDetached);
                if (isDetached) ++lastDetachedDrawn_;
            }
        }
    }

    // On calm frames with spare budget, silently refresh at most 1 dirty
    // inactive-LOD chunk so walking across the 155u Near/Mid boundary later
    // triggers zero runtime VAO uploads.
    if (bakesThisFrame == 0 && (GetTime() - frameBakeStart) < kRuntimeBakeBudgetSec) {
        for (const int ci : visibleScratch_) {
            const Chunk& chunk = chunks_[static_cast<size_t>(ci)];
            if (chunk.midUsesNear) continue;
            if (now - chunk.lastDirtyTime < kChunkRebakeCooldown) continue;
            const bool inactiveDirty = chunk.usingMidLod
                ? (!chunk.nearBuilt || chunk.nearDirty)
                : (!chunk.midBuilt || chunk.midDirty);
            if (!inactiveDirty) continue;
            if (!tryConsumeFrameMeshBakeBudget(/*criticalDestruction=*/false)) break;
            if (chunk.usingMidLod) {
                bakeChunkNear(chunk, buildings, now);
            } else {
                bakeChunkMid(chunk, buildings, now);
            }
            break;
        }
    }

    return chunkRenderedBuildings;
}

bool CityChunkRenderer::prewarmNextChunk(const std::vector<Building>& buildings) const {
    if (prewarmCursor_ >= chunks_.size()) return false;
    const double now = GetTime();
    // Pipelined CPU/GPU prewarm: keep up to `maxWorkers` future chunks baking
    // geometry in parallel on background threads while the main OpenGL thread
    // uploads 1 completed chunk per call (full CPU/GPU overlap + smooth 1-chunk
    // frame slicing during deferred loading).
    const size_t maxWorkers = std::clamp<size_t>(
        std::max<unsigned>(1u, std::thread::hardware_concurrency()), 1u, 6u);
    if (prewarmLaunched_ < prewarmCursor_) prewarmLaunched_ = prewarmCursor_;

    while (prewarmInFlight_.size() < maxWorkers && prewarmLaunched_ < chunks_.size()) {
        const size_t ci = prewarmLaunched_++;
        prewarmInFlight_.push_back(std::async(std::launch::async, [this, &buildings, ci]() {
            PrewarmWork w;
            w.chunkIdx = ci;
            const Chunk& chunk = chunks_[ci];
            w.buildNear = !chunk.nearBuilt || chunk.nearDirty;
            w.buildMid = !chunk.midUsesNear && (!chunk.midBuilt || chunk.midDirty);
            if (w.buildNear) {
                for (const size_t bIdx : chunk.buildingIndices) {
                    if (bIdx < detached_.size() && detached_[bIdx] != 0) continue;
                    buildings[bIdx].appendNearGeometry(w.nearBuf);
                }
            }
            if (w.buildMid) {
                for (const size_t bIdx : chunk.buildingIndices) {
                    if (bIdx < detached_.size() && detached_[bIdx] != 0) continue;
                    const Building& b = buildings[bIdx];
                    if (b.canUseMidLod()) {
                        b.appendMidLodGeometry(w.midBuf);
                    } else {
                        b.appendNearGeometry(w.midBuf);
                    }
                }
            }
            return w;
        }));
    }

    if (prewarmInFlight_.empty()) return false;
    const double tWait0 = GetTime();
    PrewarmWork w = prewarmInFlight_.front().get();
    prewarmInFlight_.pop_front();
    prewarmCpuWaitSec_ += GetTime() - tWait0;

    // Immediately launch the next background chunk so worker threads stay
    // saturated while the main thread uploads this chunk to the GPU!
    if (prewarmLaunched_ < chunks_.size()) {
        const size_t ci = prewarmLaunched_++;
        prewarmInFlight_.push_back(std::async(std::launch::async, [this, &buildings, ci]() {
            PrewarmWork next;
            next.chunkIdx = ci;
            const Chunk& chunk = chunks_[ci];
            next.buildNear = !chunk.nearBuilt || chunk.nearDirty;
            next.buildMid = !chunk.midUsesNear && (!chunk.midBuilt || chunk.midDirty);
            if (next.buildNear) {
                for (const size_t bIdx : chunk.buildingIndices) {
                    if (bIdx < detached_.size() && detached_[bIdx] != 0) continue;
                    buildings[bIdx].appendNearGeometry(next.nearBuf);
                }
            }
            if (next.buildMid) {
                for (const size_t bIdx : chunk.buildingIndices) {
                    if (bIdx < detached_.size() && detached_[bIdx] != 0) continue;
                    const Building& b = buildings[bIdx];
                    if (b.canUseMidLod()) {
                        b.appendMidLodGeometry(next.midBuf);
                    } else {
                        b.appendNearGeometry(next.midBuf);
                    }
                }
            }
            return next;
        }));
    }

    const double tUp0 = GetTime();
    const Chunk& chunk = chunks_[w.chunkIdx];
    if (w.buildNear) {
        for (const size_t bIdx : chunk.buildingIndices) {
            if (bIdx < detached_.size() && detached_[bIdx] != 0) continue;
            const Building& b = buildings[bIdx];
            if (b.cacheDirtyFlag_ != nullptr) *b.cacheDirtyFlag_ = false;
            b.renderCache.reset();
        }
        prewarmUploadedVaos_ += uploadSplitBuffers(w.nearBuf, chunk.nearMeshes);
        chunk.nearBuilt = true;
        chunk.nearDirty = false;
        ++totalChunkBakes_;
    }
    if (chunk.midUsesNear) {
        chunk.midBuilt = true;
        chunk.midDirty = false;
        ++prewarmMidSkipped_;
    } else if (w.buildMid) {
        for (const size_t bIdx : chunk.buildingIndices) {
            if (bIdx < detached_.size() && detached_[bIdx] != 0) continue;
            const Building& b = buildings[bIdx];
            if (b.cacheDirtyFlag_ != nullptr) *b.cacheDirtyFlag_ = false;
            b.midLodCache.reset();
        }
        prewarmUploadedVaos_ += uploadSplitBuffers(w.midBuf, chunk.midLodMeshes);
        chunk.midBuilt = true;
        chunk.midDirty = false;
        ++totalChunkBakes_;
    }
    chunk.lastDirtyTime = now;
    prewarmGpuUploadSec_ += GetTime() - tUp0;
    ++prewarmCursor_;
    if (prewarmCursor_ >= chunks_.size()) {
        TraceLog(LOG_INFO,
                 "CHUNKS: Prewarmed %zu chunks (%d VAOs, midSkipped=%d, cpuWait=%.1fms, gpuUpload=%.1fms)",
                 chunks_.size(), prewarmUploadedVaos_, prewarmMidSkipped_,
                 prewarmCpuWaitSec_ * 1000.0, prewarmGpuUploadSec_ * 1000.0);
        return false;
    }
    return true;
}

void CityChunkRenderer::drawShadowOccluders(const std::vector<Building>& buildings,
                                            const LightingSystem& lighting,
                                            const geom::Frustum& lightFrustum,
                                            const Vector3& lightOrigin,
                                            float maxRange) const {
    const float maxRangeSq = maxRange * maxRange;
    for (const Chunk& chunk : chunks_) {
        const Vector3 clamped{
            std::clamp(lightOrigin.x, chunk.boundsMin.x, chunk.boundsMax.x),
            std::clamp(lightOrigin.y, chunk.boundsMin.y, chunk.boundsMax.y),
            std::clamp(lightOrigin.z, chunk.boundsMin.z, chunk.boundsMax.z)};
        if (Vector3DistanceSqr(lightOrigin, clamped) > maxRangeSq) continue;
        if (!lightFrustum.intersectsSphere(chunk.boundsCenter, chunk.boundsRadius)) continue;

        const bool hasNear = chunk.nearBuilt && !chunk.nearDirty;
        const bool hasMid = !chunk.midUsesNear && chunk.midBuilt && !chunk.midDirty;
        if (hasNear || hasMid) {
            const SurfaceSubMeshes& sub = hasNear ? chunk.nearMeshes : chunk.midLodMeshes;
            for (int si = 0; si < kSurfaceKindCount; ++si) {
                for (const Mesh& m : sub.meshes[si]) {
                    lighting.queueStaticCubeMesh(m, static_cast<SurfaceKind>(si), false);
                }
            }
            for (const size_t bIdx : chunk.buildingIndices) {
                if (detached_[bIdx] != 0) {
                    const Building& b = buildings[bIdx];
                    if (b.renderCache && !b.renderCacheStale()) {
                        for (int si = 0; si < kSurfaceKindCount; ++si) {
                            if (b.renderCache->meshes[si].vertexCount > 0) {
                                lighting.queueStaticCubeMesh(
                                    b.renderCache->meshes[si], static_cast<SurfaceKind>(si), false);
                            }
                        }
                    } else {
                        b.draw(&lighting, &lightFrustum, &lightOrigin,
                               /*allowStaticCache=*/false);
                    }
                }
            }
        } else {
            for (const size_t bIdx : chunk.buildingIndices) {
                const Building& b = buildings[bIdx];
                if (b.renderCache && !b.renderCacheStale()) {
                    for (int si = 0; si < kSurfaceKindCount; ++si) {
                        if (b.renderCache->meshes[si].vertexCount > 0) {
                            lighting.queueStaticCubeMesh(
                                b.renderCache->meshes[si], static_cast<SurfaceKind>(si), false);
                        }
                    }
                } else {
                    b.draw(&lighting, &lightFrustum, &lightOrigin,
                           /*allowStaticCache=*/false);
                }
            }
        }
    }
}
