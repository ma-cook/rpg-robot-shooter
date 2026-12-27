/**
 * InstancedPropSystem — GPU-instanced sculpted low-poly street & wasteland props.
 *
 * Scatters ~800 detailed multi-part environmental props (octagonal rusted drums,
 * beveled supply crate clusters, rebar-studded broken concrete slabs, sloped
 * concrete barriers, faceted sandstone boulders, and industrial vent/pipe
 * junctions) across sidewalks, alleys, ruin perimeters, and open sandy lots.
 *
 * All instances are bucketed in 100u spatial cells, frustum + fog culled on CPU,
 * and submitted to the GPU in <= 6 DrawMeshInstanced calls sharing the main
 * 2.5D tiled PBR lighting & normal-map shader. Zero DamageSystem or Arena cost.
 */

#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "common.hpp"
#include "math/Geom.hpp"
#include "world/CityLayout.hpp"
#include "world/LightingSystem.hpp"

class Arena;

class InstancedPropSystem {
public:
    enum class PropKind : int {
        RustedBarrel = 0,
        CrateCluster,
        BrokenSlab,
        JerseyBarrier,
        Boulder,
        PipeConduit,
        RubbleMound,
        WreckedChassis,
        ScrapPile,
        CollapsedGirder,
        Count
    };
    static constexpr int kPropKindCount = static_cast<int>(PropKind::Count);

    InstancedPropSystem() = default;
    ~InstancedPropSystem();

    InstancedPropSystem(const InstancedPropSystem&) = delete;
    InstancedPropSystem& operator=(const InstancedPropSystem&) = delete;

    /** Populate deterministic street/alley/wasteland props and build GPU meshes. */
    void configure(const CityLayout& layout, const Arena& arena);

    /** Frustum-cull spatial cells and draw all visible props in <= 6 GPU calls. */
    void draw(const LightingSystem& lighting, const geom::Frustum* frustum,
              const Vector3& cameraPos) const;

    /** Free GPU meshes cleanly before CloseWindow(). */
    void shutdown();

    [[nodiscard]] int totalInstances() const { return totalInstances_; }
    [[nodiscard]] int lastDrawnInstances() const { return lastDrawnInstances_; }
    [[nodiscard]] int lastDrawCalls() const { return lastDrawCalls_; }
    [[nodiscard]] bool meshesReady() const { return meshesReady_; }

private:
    struct PropInstance {
        Matrix transform{};
        Vector3 position{};
        float radius = 1.5f;
        PropKind kind = PropKind::RustedBarrel;
    };

    static constexpr float kCellSize = 100.0f;
    static constexpr float kDrawDistance = 235.0f;

    static int64_t cellKey(int cx, int cz) {
        return (static_cast<int64_t>(cx) << 32) ^
               static_cast<int64_t>(static_cast<uint32_t>(cz));
    }

    void ensureMeshes();
    void addInstance(PropKind kind, const Vector3& pos, float yaw, float pitch,
                     float roll, float scale);

    Mesh meshes_[kPropKindCount]{};
    SurfaceKind surfaces_[kPropKindCount]{
        SurfaceKind::Metal,      // RustedBarrel
        SurfaceKind::FacadeTrim, // CrateCluster
        SurfaceKind::Concrete,   // BrokenSlab
        SurfaceKind::Concrete,   // JerseyBarrier
        SurfaceKind::Sand,       // Boulder
        SurfaceKind::FacadeTrim, // PipeConduit
        SurfaceKind::Concrete,   // RubbleMound
        SurfaceKind::Metal,      // WreckedChassis
        SurfaceKind::FacadeTrim, // ScrapPile
        SurfaceKind::Metal,      // CollapsedGirder
    };
    bool meshesReady_ = false;
    int totalInstances_ = 0;

    std::unordered_map<int64_t, std::vector<PropInstance>> cells_;
    mutable std::vector<Matrix> scratch_[kPropKindCount];
    mutable int lastDrawnInstances_ = 0;
    mutable int lastDrawCalls_ = 0;
};
