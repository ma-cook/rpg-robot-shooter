#include "world/CityChunkRenderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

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
    chunks_.clear();
    buildingToChunk_.clear();
    detached_.clear();
    detachTime_.clear();
    visibleScratch_.clear();
    totalChunkBakes_ = 0;
    prewarmCursor_ = 0;
}

void CityChunkRenderer::uploadSplitBuffers(const BakedSurfaceBuffers& buf,
                                           SurfaceSubMeshes& out) {
    out.clear();
    for (int si = 0; si < kSurfaceKindCount; ++si) {
        const int totalFaces = buf.faces[si];
        if (totalFaces <= 0) continue;

        int faceOffset = 0;
        while (faceOffset < totalFaces) {
            const int batchFaces = std::min(kMaxFacesPerSubMesh, totalFaces - faceOffset);
            const int verts = batchFaces * 4;
            const size_t vOff = static_cast<size_t>(faceOffset) * 4u;

            Mesh mesh{};
            mesh.vertexCount = verts;
            mesh.triangleCount = batchFaces * 2;
            mesh.vertices = static_cast<float*>(
                RL_MALLOC(static_cast<size_t>(verts) * 3 * sizeof(float)));
            mesh.normals = static_cast<float*>(
                RL_MALLOC(static_cast<size_t>(verts) * 3 * sizeof(float)));
            mesh.texcoords = static_cast<float*>(
                RL_MALLOC(static_cast<size_t>(verts) * 2 * sizeof(float)));
            mesh.colors = static_cast<unsigned char*>(
                RL_MALLOC(static_cast<size_t>(verts) * 4 * sizeof(unsigned char)));
            mesh.indices = static_cast<unsigned short*>(
                RL_MALLOC(static_cast<size_t>(batchFaces) * 6 * sizeof(unsigned short)));

            std::memcpy(mesh.vertices, buf.pos[si].data() + vOff * 3u,
                        static_cast<size_t>(verts) * 3 * sizeof(float));
            std::memcpy(mesh.normals, buf.nrm[si].data() + vOff * 3u,
                        static_cast<size_t>(verts) * 3 * sizeof(float));
            std::memcpy(mesh.texcoords, buf.uv[si].data() + vOff * 2u,
                        static_cast<size_t>(verts) * 2 * sizeof(float));
            std::memcpy(mesh.colors, buf.col[si].data() + vOff * 4u,
                        static_cast<size_t>(verts) * 4 * sizeof(unsigned char));

            for (int f = 0; f < batchFaces; ++f) {
                const unsigned short base = static_cast<unsigned short>(f * 4);
                mesh.indices[f * 6 + 0] = base;
                mesh.indices[f * 6 + 1] = static_cast<unsigned short>(base + 1);
                mesh.indices[f * 6 + 2] = static_cast<unsigned short>(base + 2);
                mesh.indices[f * 6 + 3] = base;
                mesh.indices[f * 6 + 4] = static_cast<unsigned short>(base + 2);
                mesh.indices[f * 6 + 5] = static_cast<unsigned short>(base + 3);
            }
            UploadMesh(&mesh, false);
            out.meshes[si].push_back(mesh);
            faceOffset += batchFaces;
        }
    }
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
    BakedSurfaceBuffers buf;
    for (const size_t bIdx : chunk.buildingIndices) {
        const Building& b = buildings[bIdx];
        if (bIdx < detached_.size() && detached_[bIdx] != 0) continue;
        b.appendNearGeometry(buf);
        if (b.cacheDirtyFlag_ != nullptr) *b.cacheDirtyFlag_ = false;
        b.renderCache.reset();
    }
    uploadSplitBuffers(buf, chunk.nearMeshes);
    chunk.nearBuilt = true;
    chunk.nearDirty = false;
    ++totalChunkBakes_;
}

void CityChunkRenderer::bakeChunkMid(const Chunk& chunk,
                                     const std::vector<Building>& buildings,
                                     double now) const {
    reattachSettledInChunk(chunk, buildings, now);
    BakedSurfaceBuffers buf;
    for (const size_t bIdx : chunk.buildingIndices) {
        const Building& b = buildings[bIdx];
        if (bIdx < detached_.size() && detached_[bIdx] != 0) continue;
        if (b.canUseMidLod()) {
            b.appendMidLodGeometry(buf);
        } else {
            b.appendNearGeometry(buf);
        }
        if (b.cacheDirtyFlag_ != nullptr) *b.cacheDirtyFlag_ = false;
        b.midLodCache.reset();
    }
    uploadSplitBuffers(buf, chunk.midLodMeshes);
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
                    if (useMidLod) {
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

        if (useMidLod) {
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
            useMidLod ? (chunk.midBuilt && !chunk.midDirty)
                      : (chunk.nearBuilt && !chunk.nearDirty);

        if (canDrawChunk) {
            const SurfaceSubMeshes& sub = useMidLod ? chunk.midLodMeshes : chunk.nearMeshes;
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
    const Chunk& chunk = chunks_[prewarmCursor_++];
    const double now = GetTime();
    if (!chunk.nearBuilt || chunk.nearDirty) {
        bakeChunkNear(chunk, buildings, now);
    }
    if (!chunk.midBuilt || chunk.midDirty) {
        bakeChunkMid(chunk, buildings, now);
    }
    chunk.lastDirtyTime = now;
    return prewarmCursor_ < chunks_.size();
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
        const bool hasMid = chunk.midBuilt && !chunk.midDirty;
        if (hasNear || hasMid) {
            const SurfaceSubMeshes& sub = hasNear ? chunk.nearMeshes : chunk.midLodMeshes;
            for (int si = 0; si < kSurfaceKindCount; ++si) {
                for (const Mesh& m : sub.meshes[si]) {
                    lighting.queueStaticCubeMesh(m, static_cast<SurfaceKind>(si), false);
                }
            }
            for (const size_t bIdx : chunk.buildingIndices) {
                if (detached_[bIdx] != 0) {
                    buildings[bIdx].draw(&lighting, &lightFrustum, &lightOrigin,
                                         /*allowStaticCache=*/false);
                }
            }
        } else {
            for (const size_t bIdx : chunk.buildingIndices) {
                buildings[bIdx].draw(&lighting, &lightFrustum, &lightOrigin,
                                     /*allowStaticCache=*/false);
            }
        }
    }
}
