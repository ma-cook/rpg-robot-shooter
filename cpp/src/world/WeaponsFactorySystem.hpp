/**
 * WeaponsFactorySystem — Run-down East Weapons Factory Compound (New Game / Survival).
 *
 * Located on the East (-X) side of the 1200x1200 survival map (x in [-440, -260],
 * z in [-120, +120]) cleanly inside the oval highway and connected directly to
 * East Central Avenue:
 *   - Half-collapsed weathered concrete & rusted-steel perimeter walls (~50%
 *     standing, ~50% collapsed into jagged stumps, tilted slabs, and open breaches)
 *   - 3 distinct, different-sized multi-story weapons production buildings with
 *     13.0u-tall floors (12.2u clear headroom > 9.9u Medium Heavy robot) and
 *     wide interior ramps connecting every floor:
 *       1. Handgun Assembly Plant  (Smallest: 44u x 56u, 2 stories, 1 ramp)
 *       2. Rifle Manufacturing Arsenal (Medium: 56u x 74u, 3 stories, 2 ramps)
 *       3. Shoulder Rocket Foundry (Largest: 74u x 106u, 3 stories + 3 chimneys, 2 ramps)
 *   - Baked StaticCubeMeshCache submitted via LightingSystem::queueStaticCubeMesh
 *     plus per-zone AABB broadphase collision, floor/ramp surface height, and raycasts.
 */

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "common.hpp"
#include "robot/RobotFactory.hpp"
#include "world/CityLayout.hpp"
#include "world/LightingSystem.hpp"

namespace geom {
struct Frustum;
}

class WeaponsFactorySystem {
public:
    static constexpr float kFloorHeight = 13.0f;    // 12.2u clear > Medium (9.9u)
    static constexpr float kSlabThickness = 0.8f;
    static constexpr float kDoorWidth = 10.0f;
    static constexpr float kDoorHeight = 11.2f;

    struct SolidBox {
        Vector3 min{};
        Vector3 max{};
        bool blocksNav = true;
        bool walkableTop = false;
        bool ceilingBlock = false;
    };

    struct SolidZone {
        BoundingBox bounds{};
        size_t beginIdx = 0;
        size_t endIdx = 0;
    };

    struct RampSlab {
        int buildingIndex = 0;
        float xMin = 0.0f;
        float xMax = 0.0f;
        float zStart = 0.0f;
        float zEnd = 0.0f;
        float yStart = 0.0f;
        float yEnd = 0.0f;
    };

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

    struct FacilityFootprint {
        Vector2 minXZ{};
        Vector2 maxXZ{};
        const char* label = "";
        Color tint{};
        int floors = 2;
    };

    struct PatrolAssignment {
        int buildingIndex = 0;
        RobotClass robotClass = RobotClass::Standard;
        Vector3 spawnPosition{};
        std::vector<Vector3> waypoints;
    };

    WeaponsFactorySystem() = default;
    ~WeaponsFactorySystem();

    WeaponsFactorySystem(const WeaponsFactorySystem&) = delete;
    WeaponsFactorySystem& operator=(const WeaponsFactorySystem&) = delete;

    /** Build the compound geometry, interior ramps, patrol routes, and lights. */
    void configure(const WeaponsFactorySpec& spec, LightingSystem* lighting);
    void shutdown(LightingSystem* lighting);

    [[nodiscard]] bool enabled() const { return spec_.enabled; }
    [[nodiscard]] const WeaponsFactorySpec& spec() const { return spec_; }
    [[nodiscard]] bool inCompoundBoundsXZ(float x, float z, float margin = 0.0f) const;

    // --- Collision, multi-floor / interior ramp height, ceiling, and raycast ---
    void collide(Vector3& pos, float radius, float bodyTop = kRobotTopHeight) const;
    [[nodiscard]] bool isBlockedXZ(const Vector3& pos, float radius,
                                   float levelY = 0.0f,
                                   float bodyTop = kRobotTopHeight) const;
    [[nodiscard]] float groundHeight(const Vector3& pos, float bodyY,
                                     float stepUp,
                                     bool* blockedOut = nullptr) const;
    [[nodiscard]] float ceilingAbove(const Vector3& pos, float fromY) const;
    [[nodiscard]] bool rayHit(const Ray& ray, float maxDistance,
                              float& hitDistOut,
                              Vector3* normalOut = nullptr) const;

    /** Render baked compound static meshes & flickering industrial glow strips. */
    void draw(const LightingSystem& lighting, const geom::Frustum* frustum,
              const Vector3& cameraPos, float timeSec) const;

    [[nodiscard]] const std::vector<FacilityFootprint>& facilityFootprints() const {
        return footprints_;
    }
    [[nodiscard]] const std::vector<RampSlab>& ramps() const { return ramps_; }
    [[nodiscard]] const std::vector<PatrolAssignment>& patrolAssignments() const {
        return patrols_;
    }
    [[nodiscard]] int standingWallSegments() const { return standingWallSegments_; }
    [[nodiscard]] int collapsedWallSegments() const { return collapsedWallSegments_; }

private:
    void buildGeometry(LightingSystem* lighting);
    void buildHalfCollapsedPerimeterWalls(LightingSystem* lighting);
    void buildHandgunPlant(LightingSystem* lighting);
    void buildRifleArsenal(LightingSystem* lighting);
    void buildRocketFoundry(LightingSystem* lighting);
    void buildExteriorYardDetails(LightingSystem* lighting);
    void buildPatrolRoutes();

    void addSolidVisual(const Vector3& minPt, const Vector3& maxPt, Color color,
                        SurfaceKind surface = SurfaceKind::Concrete,
                        bool blocksNav = true, bool walkableTop = false,
                        bool ceilingBlock = false);
    void addDecorBox(const Vector3& center, const Vector3& size, Color color,
                     SurfaceKind surface = SurfaceKind::Concrete,
                     bool emissive = false, float emissiveScale = 1.0f,
                     float yaw = 0.0f, float pitch = 0.0f, float roll = 0.0f,
                     float taper = 1.0f);
    void addDecorPrism(const Vector3& center, const Vector3& size, Color color,
                       SurfaceKind surface = SurfaceKind::Metal,
                       float taper = 1.0f, float yaw = 0.0f);
    void addRampedBuildingShell(int buildingIndex,
                                float x0, float x1, float z0, float z1,
                                int floors,
                                const std::vector<RampSlab>& bldRamps,
                                float doorSouthX, float doorNorthX,
                                float doorWestZ,
                                Color wallCol, Color trimCol, Color floorCol,
                                LightingSystem* lighting);
    void ensureStaticCache(const LightingSystem& lighting) const;

    WeaponsFactorySpec spec_{};
    std::vector<SolidBox> solids_;
    std::vector<SolidZone> solidZones_;
    std::vector<RampSlab> ramps_;
    std::vector<VisualBox> staticVisuals_;
    std::vector<FacilityFootprint> footprints_;
    std::vector<PatrolAssignment> patrols_;
    std::vector<int> lightIds_;
    int standingWallSegments_ = 0;
    int collapsedWallSegments_ = 0;

    mutable std::unique_ptr<StaticCubeMeshCache> staticCache_;
};
