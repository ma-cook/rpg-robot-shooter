/**
 * BillboardSystem — static & flickering backlit billboards on buildings and
 * freestanding steel gantries beside roads.
 *
 * Performance architecture (2 draw calls total for the entire city):
 *   1. All steel poles, backing plates, and truss frames bake into ONE static
 *      SurfaceKind::Metal VBO queued into LightingSystem::queueStaticCubeMesh.
 *   2. All visible backlit sign faces draw in ONE single batched RL_QUADS pass
 *      sampling a procedural 1024x512 4x2 neon/industrial billboard atlas with
 *      emissive vertex color (alpha = 0, sharing lighting.fs's emissive fog).
 */

#pragma once

#include <cstdint>
#include <vector>

#include "common.hpp"
#include "math/Geom.hpp"
#include "world/BuildingFactory.hpp"
#include "world/CityLayout.hpp"
#include "world/LightingSystem.hpp"

class Arena;

class BillboardSystem {
public:
    BillboardSystem() = default;
    ~BillboardSystem();

    BillboardSystem(const BillboardSystem&) = delete;
    BillboardSystem& operator=(const BillboardSystem&) = delete;

    /** Place building-mounted and roadside billboards and build GPU assets. */
    void configure(const CityLayout& layout, const Arena& arena,
                   const std::vector<Building>& buildings);

    /** Queue visible baked steel frame cells (call before flushStaticCubeMeshes). */
    void queueFrames(const LightingSystem& lighting,
                     const geom::Frustum* frustum = nullptr,
                     const Vector3* cameraPos = nullptr) const;

    /** Draw all visible emissive billboard faces in 1 batched pass (call before endWorldPass). */
    void drawFaces(const LightingSystem& lighting, const geom::Frustum* frustum,
                   const Vector3& cameraPos, float timeSec) const;

    /** Free per-match frame meshes cleanly (keeps process-wide atlas cached). */
    void shutdown();

    /** Release process-wide cached procedural billboard atlas once before CloseWindow(). */
    static void releaseProcessCache();

    [[nodiscard]] int totalBillboards() const { return static_cast<int>(boards_.size()); }
    [[nodiscard]] int buildingBillboards() const { return buildingCount_; }
    [[nodiscard]] int roadsideBillboards() const { return roadsideCount_; }
    [[nodiscard]] int flickeringBillboards() const { return flickeringCount_; }
    [[nodiscard]] bool atlasReady() const { return atlasReady_; }

private:
    struct BoardSign {
        Vector3 center{};
        Vector3 right{};
        Vector3 up{};
        Vector3 normal{};
        float halfW = 3.5f;
        float halfH = 1.75f;
        int tileIndex = 0;  // 0..7 in 4x2 atlas
        bool flickers = false;
        uint32_t flickerSeed = 0;
        bool doubleSided = false;
        Color tint{255, 255, 255, 255};
    };

    struct FrameCell {
        Vector3 boundsMin{};
        Vector3 boundsMax{};
        Vector3 boundsCenter{};
        float boundsRadius = 0.0f;
        Mesh mesh{};
    };

    void buildAtlasTexture();
    void bakeFrameMesh();

    Texture2D atlasTexture_{};
    bool atlasReady_ = false;
    std::vector<FrameCell> frameCells_;

    std::vector<BoardSign> boards_;
    struct FrameBox {
        Vector3 center{};
        Vector3 size{};
        float yaw = 0.0f;
        Color color{};
        bool isPrism = false;
    };
    std::vector<FrameBox> frameBoxes_;

    int buildingCount_ = 0;
    int roadsideCount_ = 0;
    int flickeringCount_ = 0;
};
