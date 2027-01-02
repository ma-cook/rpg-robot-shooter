/**
 * NorthFrontierSystem — Extended northern map frontier past the North Military
 * Base:
 *   - Deep East-to-West canyon gorge (-42u deep, 136u wide across the full map)
 *     with layered stepped rocky cliff walls, canyon boulders, and rim safety barriers
 *   - Futuristic industrial twin-pylon steel-truss cable-stayed bridge spanning
 *     the canyon along the northern military highway (x = 0)
 *   - Towering jagged multi-peak northern mountain range sealing off the entire
 *     northern boundary east-to-west
 *   - Fortified concrete/steel mountain tunnel portal carved into the central
 *     peak, completely blocked off by sealed blast doors, collapsed rockfall
 *     boulders, roadblock barricades, and flashing crimson hazard beacons.
 */

#pragma once

#include <memory>
#include <vector>

#include "common.hpp"
#include "world/CityLayout.hpp"
#include "world/LightingSystem.hpp"

namespace geom {
struct Frustum;
}

class NorthFrontierSystem {
public:
    struct SolidBox {
        Vector3 min{};
        Vector3 max{};
        bool blocksNav = true;
        bool walkableTop = false;
        bool ceilingBlock = false;
        float yaw = 0.0f;
    };

    NorthFrontierSystem() = default;
    ~NorthFrontierSystem();

    NorthFrontierSystem(const NorthFrontierSystem&) = delete;
    NorthFrontierSystem& operator=(const NorthFrontierSystem&) = delete;

    void configure(const NorthFrontierSpec& spec, float arenaSize,
                   LightingSystem* lighting = nullptr, float eastExtension = 0.0f,
                   float westExtension = 0.0f);
    void shutdown(LightingSystem* lighting = nullptr);

    [[nodiscard]] bool enabled() const { return spec_.enabled; }
    [[nodiscard]] const NorthFrontierSpec& spec() const { return spec_; }

    /** True when world (x, z) lies inside the open canyon chasm (outside bridge deck). */
    [[nodiscard]] bool inCanyonChasm(float x, float z) const;
    /** True when world (x, z) is on the canyon bridge roadway. */
    [[nodiscard]] bool onBridgeDeck(float x, float z, float margin = 0.0f) const;

    // --- Physics, Canyon Floor / Bridge Elevation, and Raycasts --------------
    void collide(Vector3& pos, float radius, float bodyTop) const;
    [[nodiscard]] bool isBlockedXZ(const Vector3& pos, float radius,
                                   float levelY, float bodyTop) const;
    [[nodiscard]] float groundHeight(const Vector3& pos, float bodyY,
                                     float stepUp) const;
    [[nodiscard]] float ceilingAbove(const Vector3& pos, float fromY) const;
    [[nodiscard]] bool rayHit(const Ray& ray, float maxDistance,
                              float& hitDistOut,
                              Vector3* normalOut = nullptr) const;

    // --- Rendering -----------------------------------------------------------
    void prewarmDrawCaches() const {
        if (spec_.enabled) ensureStaticCache();
    }
    void draw(const LightingSystem& lighting, const geom::Frustum* frustum,
              const Vector3& cameraPos, float timeSec) const;
    void drawEffects(const Vector3& cameraPos, float timeSec) const;

private:
    struct VisualBox {
        Vector3 center{};
        Vector3 size{};
        Color color{};
        SurfaceKind surface = SurfaceKind::Concrete;
        float yaw = 0.0f;
        float pitch = 0.0f;
        float roll = 0.0f;
        float taper = 1.0f;
        bool emissive = false;
    };

    struct StaticSection {
        Vector3 boundsMin{};
        Vector3 boundsMax{};
        Vector3 boundsCenter{};
        float boundsRadius = 0.0f;
        std::unique_ptr<StaticCubeMeshCache> cache;
    };

    static constexpr int kSectionCount = 12;

    void buildGeometry(LightingSystem* lighting);
    void buildCanyon(LightingSystem* lighting);
    void buildIndustrialBridge(LightingSystem* lighting);
    void buildMountainRangeAndBlockedTunnel(LightingSystem* lighting);
    void ensureStaticCache() const;

    NorthFrontierSpec spec_{};
    float arenaSize_ = 1200.0f;
    float eastExtension_ = 0.0f;
    float westExtension_ = 0.0f;
    BoundingBox compoundBounds_{};
    std::vector<SolidBox> solids_;
    std::vector<VisualBox> staticVisuals_;
    std::vector<Vector3> warningBeacons_;
    std::vector<Vector3> bridgeCyanBeacons_;
    std::vector<int> lightIds_;
    mutable std::vector<StaticSection> sections_;
    mutable bool cacheBuilt_ = false;
};
