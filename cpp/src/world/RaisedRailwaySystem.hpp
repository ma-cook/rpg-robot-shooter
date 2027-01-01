/**
 * RaisedRailwaySystem — Elevated East-to-West double-track steel-truss railway
 * viaduct spanning the south sector of the city strictly above the raised
 * highway and clear of taller buildings.
 *
 * Features:
 *   - Deep steel Warren-truss box-girder viaduct (deckTop = 22.8u > 2.3x highway)
 *   - Twin parallel rail tracks with 4 continuous steel rails, concrete ties,
 *     and electrified third-rail power bus
 *   - Side maintenance catwalks, guardrails, and overhead catenary portal frames
 *     with suspended power wires and glowing track block signals
 *   - Validated twin-column concrete/steel trestle piers clear of roads & highway
 *   - Animated futuristic armored freight train gliding smoothly along the viaduct
 *   - Static VBO mesh cache (1 draw call per SurfaceKind) + exact collision,
 *     walkable viaduct deck, ceiling bonk, and raycast support.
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

class RaisedRailwaySystem {
public:
    struct SolidBox {
        Vector3 min{};
        Vector3 max{};
        bool blocksNav = true;
        bool walkableTop = false;
        bool ceilingBlock = false;
    };

    RaisedRailwaySystem() = default;
    ~RaisedRailwaySystem();

    RaisedRailwaySystem(const RaisedRailwaySystem&) = delete;
    RaisedRailwaySystem& operator=(const RaisedRailwaySystem&) = delete;

    void configure(const RaisedRailwaySpec& spec, LightingSystem* lighting = nullptr);
    void shutdown(LightingSystem* lighting = nullptr);

    [[nodiscard]] bool enabled() const { return spec_.enabled; }
    [[nodiscard]] const RaisedRailwaySpec& spec() const { return spec_; }

    // --- Collision, Elevated Walkable Deck, Ceiling, and Raycast -------------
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

private:
    struct VisualBox {
        Vector3 center{};
        Vector3 size{};
        Color color{};
        SurfaceKind surface = SurfaceKind::Metal;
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

    void buildGeometry();
    void ensureStaticCache() const;

    RaisedRailwaySpec spec_{};
    BoundingBox compoundBounds_{};
    std::vector<SolidBox> solids_;
    std::vector<VisualBox> staticVisuals_;
    std::vector<Vector3> signalPositions_;
    mutable std::vector<StaticSection> sections_;
    mutable bool cacheBuilt_ = false;
};
