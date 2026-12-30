/**
 * CityChunkRenderer — merges static buildings into 150u x 150u city-block VBOs.
 *
 * Collapses hundreds of per-building static DrawMesh calls down to ~6-15 chunk
 * VBOs across the visible city while preserving 100% real-time destructibility:
 *   - Each 150u block holds a Near high-detail VBO set and a Mid-LOD (155-305u)
 *     textured architectural-shell VBO set, auto-split at 60k vertices so
 *     16-bit mesh indices never overflow.
 *   - Visible chunks are sorted front-to-back for hardware Early-Z culling.
 *   - When any building takes damage or begins collapsing, it detaches from
 *     its chunk instantaneously (rendering via its exact Building::draw path)
 *     and schedules a debounced (0.45s) background chunk re-bake.
 */

#pragma once

#include <cstdint>
#include <vector>

#include "common.hpp"
#include "math/Geom.hpp"
#include "world/BuildingFactory.hpp"
#include "world/LightingSystem.hpp"

class CityChunkRenderer {
public:
    static constexpr float kChunkSize = 150.0f;
    static constexpr int kMaxChunkBakesPerFrame = 1;
    static constexpr int kMaxColdChunkBakesPerFrame = 1;
    static constexpr double kChunkRebakeCooldown = 0.25;
    static constexpr double kChunkReattachCooldown = 3.0;
    static constexpr float kMidLodEnterDist = kBuildingMidLodDistance + 5.0f;
    static constexpr float kMidLodExitDist = kBuildingMidLodDistance - 10.0f;
    static constexpr int kMaxFacesPerSubMesh = 14500;  // 58,000 verts < 65,535 uint16 limit

    CityChunkRenderer() = default;
    ~CityChunkRenderer();

    CityChunkRenderer(const CityChunkRenderer&) = delete;
    CityChunkRenderer& operator=(const CityChunkRenderer&) = delete;

    /** Partition `buildings` into 150u x 150u spatial city-block chunks. */
    void configure(const std::vector<Building>& buildings);

    /**
     * Draw all visible city chunks (front-to-back) and detached dynamic buildings,
     * plus far-horizon light orbs beyond fog range.
     * @returns number of buildings rendered from baked city chunks this frame.
     */
    int draw(const std::vector<Building>& buildings, const LightingSystem& lighting,
             const geom::Frustum* frustum, const Vector3& cameraPos) const;

    /**
     * Lightweight shadow-caster submission for a spotlight frustum: submits
     * already-baked city chunk VAOs (plus detached/unbaked buildings) within
     * `maxRange` of `lightOrigin` without mutating LOD state or bake budgets.
     */
    void drawShadowOccluders(const std::vector<Building>& buildings,
                             const LightingSystem& lighting,
                             const geom::Frustum& lightFrustum,
                             const Vector3& lightOrigin,
                             float maxRange) const;

    /**
     * Incrementally pre-bake BOTH Near-LOD and Mid-LOD static VAOs for the next
     * unbaked city chunk during match loading so walking between areas triggers
     * zero GPU mesh uploads or unloads. Returns true while more chunks remain.
     */
    bool prewarmNextChunk(const std::vector<Building>& buildings) const;

    /** True once every city chunk has both Near-LOD and Mid-LOD VAOs resident. */
    [[nodiscard]] bool allChunksPrewarmed() const {
        return prewarmCursor_ >= chunks_.size();
    }

    /** Free all GPU chunk VBOs cleanly before CloseWindow(). */
    void shutdown();

    /** Diagnostics for smoke tests & profiling. */
    [[nodiscard]] int chunkCount() const { return static_cast<int>(chunks_.size()); }
    [[nodiscard]] int lastDrawnChunks() const { return lastDrawnChunks_; }
    [[nodiscard]] int lastMidLodChunks() const { return lastMidLodChunks_; }
    [[nodiscard]] int lastDetachedDrawn() const { return lastDetachedDrawn_; }
    [[nodiscard]] int totalChunkBakes() const { return totalChunkBakes_; }
    [[nodiscard]] bool isBuildingDetached(size_t buildingIdx) const {
        return buildingIdx < detached_.size() && detached_[buildingIdx] != 0;
    }

private:
    struct SurfaceSubMeshes {
        std::vector<Mesh> meshes[kSurfaceKindCount];

        ~SurfaceSubMeshes() { clear(); }
        void clear();
        [[nodiscard]] bool empty() const;
    };

    struct Chunk {
        int cx = 0;
        int cz = 0;
        Vector3 boundsMin{};
        Vector3 boundsMax{};
        Vector3 boundsCenter{};
        float boundsRadius = 0.0f;
        std::vector<size_t> buildingIndices;
        bool hasAnyLightFixtures = false;

        mutable SurfaceSubMeshes nearMeshes;
        mutable SurfaceSubMeshes midLodMeshes;
        mutable bool nearBuilt = false;
        mutable bool midBuilt = false;
        mutable bool nearDirty = true;
        mutable bool midDirty = true;
        mutable bool usingMidLod = false;
        mutable double lastDirtyTime = -10.0;
    };

    static void uploadSplitBuffers(const BakedSurfaceBuffers& buf,
                                   SurfaceSubMeshes& out);
    void reattachSettledInChunk(const Chunk& chunk,
                                const std::vector<Building>& buildings,
                                double now) const;
    void bakeChunkNear(const Chunk& chunk, const std::vector<Building>& buildings,
                       double now) const;
    void bakeChunkMid(const Chunk& chunk, const std::vector<Building>& buildings,
                      double now) const;

    std::vector<Chunk> chunks_;
    std::vector<int> buildingToChunk_;
    mutable std::vector<uint8_t> detached_;
    mutable std::vector<double> detachTime_;
    mutable std::vector<int> visibleScratch_;
    mutable int lastDrawnChunks_ = 0;
    mutable int lastMidLodChunks_ = 0;
    mutable int lastDetachedDrawn_ = 0;
    mutable int totalChunkBakes_ = 0;
    mutable size_t prewarmCursor_ = 0;
};
