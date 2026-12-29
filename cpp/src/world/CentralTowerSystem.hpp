/**
 * CentralTowerSystem — 6-story Futuristic Central Landmark Tower above the
 * underground basement, intersected at mid-lower level by the East-West raised
 * highway cross-branch.
 *
 * Architecture:
 *   - Exact same 13.0u floor height as the East Weapons Factory compound halls
 *     (12.2u clear headroom on every floor -> fits Small & Medium robots).
 *   - 6 storeys tall (78.0u main body + sleek futuristic twin-fin crown).
 *   - 3 distinct ground-floor rooms (North Hall, South-West Wing, South-East
 *     Wing) flanking the open central East-West highway underpass concourse.
 *   - 2 distinct second-floor rooms (North Gallery & South Tactical Deck)
 *     flanking the central East-West raised highway atrium, connected to the
 *     9.6u highway deck via interior side access ramps.
 *   - 5 wide (8.8u) unobstructed internal switchback ramps connecting Floors
 *     0 -> 1 -> 2 -> 3 -> 4 -> 5, plus full upper floor slabs with exact
 *     stairwell cutouts.
 *   - Single baked StaticCubeMeshCache with sub-zone broadphase collision &
 *     raycasting for high frame rate.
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

class CentralTowerSystem {
public:
    static constexpr float kFloorHeight = 13.0f;
    static constexpr float kSlabThickness = 0.8f;

    struct SolidBox {
        Vector3 min{};
        Vector3 max{};
        float yaw = 0.0f;         // optional Y rotation for 45-deg angled walls & balconies
        bool blocksNav = true;
        bool walkableTop = false;
        bool ceilingBlock = false;
    };

    /** Walkable interior ramp running along X between xStart (yStart) and xEnd (yEnd). */
    struct RampSlab {
        float xStart = 0.0f;
        float xEnd = 0.0f;
        float zMin = 0.0f;
        float zMax = 0.0f;
        float yStart = 0.0f;
        float yEnd = 0.0f;
    };

    CentralTowerSystem() = default;
    ~CentralTowerSystem();

    CentralTowerSystem(const CentralTowerSystem&) = delete;
    CentralTowerSystem& operator=(const CentralTowerSystem&) = delete;

    void configure(const CentralTowerSpec& spec, LightingSystem* lighting);
    void shutdown(LightingSystem* lighting);

    [[nodiscard]] bool enabled() const { return spec_.enabled; }
    [[nodiscard]] const CentralTowerSpec& spec() const { return spec_; }
    [[nodiscard]] int groundRoomCount() const { return spec_.enabled ? 3 : 0; }
    [[nodiscard]] int secondFloorRoomCount() const { return spec_.enabled ? 2 : 0; }
    [[nodiscard]] const std::vector<RampSlab>& ramps() const { return ramps_; }

    [[nodiscard]] bool inBoundsXZ(float x, float z, float margin = 0.0f) const;
    void collide(Vector3& pos, float radius, float bodyTop) const;
    [[nodiscard]] bool isBlockedXZ(const Vector3& pos, float radius,
                                   float levelY, float bodyTop) const;
    [[nodiscard]] float groundHeight(const Vector3& pos, float bodyY, float stepUp,
                                     bool* blockedOut = nullptr) const;
    [[nodiscard]] float ceilingAbove(const Vector3& pos, float fromY) const;
    [[nodiscard]] bool rayHit(const Ray& ray, float maxDistance,
                              float& hitDistOut, Vector3* normalOut = nullptr) const;

    void draw(const LightingSystem& lighting, const geom::Frustum* frustum,
              const Vector3& cameraPos) const;

private:
    struct VisualBox {
        Vector3 center{};
        Vector3 size{};
        Color color{};
        float yaw = 0.0f;
        float pitch = 0.0f;
        float roll = 0.0f;
        bool emissive = false;
        float emissiveScale = 1.0f;
        SurfaceKind surface = SurfaceKind::Concrete;
        bool isPrism = false;
        float taper = 1.0f;
    };

    struct SolidZone {
        BoundingBox bounds{};
        size_t beginIdx = 0;
        size_t endIdx = 0;
    };

    void buildGeometry(LightingSystem* lighting);
    void addSolidVisual(const Vector3& minPt, const Vector3& maxPt, Color color,
                        SurfaceKind surface = SurfaceKind::Concrete,
                        bool blocksNav = true, bool walkableTop = false,
                        bool ceilingBlock = false);
    void addOrientedSolidVisual(const Vector3& center, const Vector3& size,
                                float yaw, Color color,
                                SurfaceKind surface = SurfaceKind::Metal,
                                bool blocksNav = true, bool walkableTop = false,
                                bool ceilingBlock = false, float taper = 1.0f);
    void addDecorBox(const Vector3& center, const Vector3& size, Color color,
                     SurfaceKind surface = SurfaceKind::Metal,
                     bool emissive = false, float emissiveScale = 1.0f,
                     float yaw = 0.0f, float pitch = 0.0f, float roll = 0.0f,
                     float taper = 1.0f);
    void addDecorPrism(const Vector3& center, const Vector3& size, Color color,
                       SurfaceKind surface = SurfaceKind::FacadeTrim,
                       float taper = 1.0f, float yaw = 0.0f);
    void ensureStaticCache() const;

    CentralTowerSpec spec_{};
    std::vector<SolidBox> solids_;
    std::vector<SolidZone> solidZones_;
    std::vector<RampSlab> ramps_;
    std::vector<VisualBox> staticVisuals_;
    std::vector<int> lightIds_;
    mutable std::unique_ptr<StaticCubeMeshCache> staticCache_;
};
