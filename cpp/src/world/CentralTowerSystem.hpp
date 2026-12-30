/**
 * CentralTowerSystem — 6-story Destructible Futuristic Central Landmark Tower
 * above the underground basement, intersected at mid-lower level by the
 * East-West raised highway cross-branch.
 *
 * Architecture:
 *   - Exact same 13.0u floor height as the East Weapons Factory compound halls
 *     (12.2u clear headroom on every floor -> fits Small & Medium robots).
 *   - 6 storeys tall (78.0u main body + sleek futuristic twin-fin crown).
 *   - 3 distinct 60u x 48u ground-floor rooms (South Hall, Center Highway Hall,
 *     North Tower Lobby) flanking the open central East-West highway underpass.
 *   - 2 distinct 60u x 48u second-floor rooms (Center Highway Room & North Ramp
 *     Room) with the 4-story Upper Tower rising directly above the Ramp Room.
 *   - 5 wide (8.8u) unobstructed internal switchback ramps connecting Floors
 *     0 -> 1 -> 2 -> 3 -> 4 -> 5, plus 2 highway-to-mezzanine connector ramps.
 *   - Every structural wall, mullion, room divider, 45-deg chamfered corner,
 *     modular floor/terrace/roof slab tile, balcony, safety rail, segmented
 *     corner column, sky-crown, spire, and ramp is a shootable, destructible
 *     BuildingPiece backed by per-floor/zone baked StaticCubeMeshCaches that
 *     re-bake only the damaged floor on destruction.
 */

#pragma once

#include <memory>
#include <vector>

#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "world/BuildingFactory.hpp"
#include "world/CityLayout.hpp"
#include "world/LightingSystem.hpp"

namespace geom {
struct Frustum;
}

class CentralTowerSystem {
public:
    static constexpr float kFloorHeight = 13.0f;
    static constexpr float kSlabThickness = 0.8f;
    static constexpr int kZoneCount = 7;  // Zones 0..5 = Floors 0..5, Zone 6 = Roof/Crown/Ramps

    struct SolidBox {
        Vector3 min{};
        Vector3 max{};
        float yaw = 0.0f;         // optional Y rotation for 45-deg angled walls & balconies
        bool blocksNav = true;
        bool walkableTop = false;
        bool ceilingBlock = false;
        int pieceIndex = -1;      // index into destructiblePieces_ (-1 = indestructible)
    };

    /** Walkable interior ramp running along X between xStart (yStart) and xEnd (yEnd). */
    struct RampSlab {
        float xStart = 0.0f;
        float xEnd = 0.0f;
        float zMin = 0.0f;
        float zMax = 0.0f;
        float yStart = 0.0f;
        float yEnd = 0.0f;
        int pieceIndex = -1;
    };

    CentralTowerSystem() = default;
    ~CentralTowerSystem();

    CentralTowerSystem(const CentralTowerSystem&) = delete;
    CentralTowerSystem& operator=(const CentralTowerSystem&) = delete;

    void configure(const CentralTowerSpec& spec, DamageSystem* damageSystem,
                   LightingSystem* lighting);
    void shutdown(LightingSystem* lighting);

    [[nodiscard]] bool enabled() const { return spec_.enabled; }
    [[nodiscard]] const CentralTowerSpec& spec() const { return spec_; }
    [[nodiscard]] int groundRoomCount() const { return spec_.enabled ? 3 : 0; }
    [[nodiscard]] int secondFloorRoomCount() const { return spec_.enabled ? 2 : 0; }
    [[nodiscard]] const std::vector<RampSlab>& ramps() const { return ramps_; }
    [[nodiscard]] const std::vector<std::unique_ptr<BuildingPiece>>& destructiblePieces() const {
        return destructiblePieces_;
    }

    [[nodiscard]] bool inBoundsXZ(float x, float z, float margin = 0.0f) const;
    /** Resolves XZ collision and returns the contacted destructible BuildingPiece (if any). */
    BuildingPiece* collide(Vector3& pos, float radius, float bodyTop) const;
    [[nodiscard]] bool isBlockedXZ(const Vector3& pos, float radius,
                                   float levelY, float bodyTop) const;
    [[nodiscard]] float groundHeight(const Vector3& pos, float bodyY, float stepUp,
                                     bool* blockedOut = nullptr) const;
    [[nodiscard]] float ceilingAbove(const Vector3& pos, float fromY) const;
    [[nodiscard]] bool rayHit(const Ray& ray, float maxDistance,
                              float& hitDistOut, Vector3* normalOut = nullptr) const;

    void draw(const LightingSystem& lighting, const geom::Frustum* frustum,
              const Vector3& cameraPos) const;

    /** Pre-bake all Central Tower zone VAOs during match loading. */
    void prewarmDrawCaches() const;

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
        int zoneIndex = 0;
        int parentPieceIndex = -1;  // hides & darkens with parent BuildingPiece
    };

    struct SolidZone {
        BoundingBox bounds{};
        size_t beginIdx = 0;
        size_t endIdx = 0;
    };

    struct ZoneCache {
        Vector3 boundsMin{};
        Vector3 boundsMax{};
        Vector3 boundsCenter{};
        float boundsRadius = 0.0f;
        std::unique_ptr<StaticCubeMeshCache> cache;
        std::unique_ptr<bool> dirtyFlag;
        double lastBakeTime = -10.0;
        int lastAliveCount = 0;
        bool built = false;
    };

    [[nodiscard]] bool pieceAlive(int pieceIndex) const;
    int registerDestructiblePiece(const Vector3& center, const Vector3& half,
                                  float yaw, float roll, Color color,
                                  SurfaceKind surface, PieceType pieceType,
                                  float maxHealth, int floorIndex);

    void buildGeometry(LightingSystem* lighting);
    int addSolidVisual(const Vector3& minPt, const Vector3& maxPt, Color color,
                       SurfaceKind surface = SurfaceKind::Concrete,
                       bool blocksNav = true, bool walkableTop = false,
                       bool ceilingBlock = false,
                       PieceType pieceType = PieceType::WallPanel,
                       float maxHealth = 75.0f);
    /** Subdivide a large horizontal slab into modular ~14u x 14u destructible floor tiles. */
    int addTiledSlab(const Vector3& minPt, const Vector3& maxPt, Color color,
                     SurfaceKind surface = SurfaceKind::IndustrialFloor,
                     bool blocksNav = false, bool walkableTop = true,
                     bool ceilingBlock = true,
                     PieceType pieceType = PieceType::FloorPanel,
                     float maxHealth = 85.0f, float maxTileSpan = 16.0f);
    /** Subdivide a long wall span along X or Z into modular destructible wall panels. */
    int addTiledWall(const Vector3& minPt, const Vector3& maxPt, Color color,
                     SurfaceKind surface = SurfaceKind::Metal,
                     bool blocksNav = true, bool walkableTop = false,
                     bool ceilingBlock = false,
                     PieceType pieceType = PieceType::WallPanel,
                     float maxHealth = 75.0f, float maxSpan = 16.0f);
    int addOrientedSolidVisual(const Vector3& center, const Vector3& size,
                               float yaw, Color color,
                               SurfaceKind surface = SurfaceKind::Metal,
                               bool blocksNav = true, bool walkableTop = false,
                               bool ceilingBlock = false, float taper = 1.0f,
                               PieceType pieceType = PieceType::WallPanel,
                               float maxHealth = 75.0f);
    int addDestructiblePrism(const Vector3& center, const Vector3& size,
                             Color color, SurfaceKind surface,
                             PieceType pieceType, float maxHealth,
                             float taper = 1.0f, float yaw = 0.0f,
                             bool solidCollision = false, bool blocksNav = false);
    void addDecorBox(const Vector3& center, const Vector3& size, Color color,
                     SurfaceKind surface = SurfaceKind::Metal,
                     bool emissive = false, float emissiveScale = 1.0f,
                     float yaw = 0.0f, float pitch = 0.0f, float roll = 0.0f,
                     float taper = 1.0f, int parentPiece = -1);
    void addDecorPrism(const Vector3& center, const Vector3& size, Color color,
                       SurfaceKind surface = SurfaceKind::FacadeTrim,
                       float taper = 1.0f, float yaw = 0.0f,
                       int parentPiece = -1);
    void bakeZoneCache(int zoneIdx) const;

    CentralTowerSpec spec_{};
    DamageSystem* damageSystem_ = nullptr;
    int currentZone_ = 0;
    int currentFloor_ = 0;
    std::vector<std::unique_ptr<BuildingPiece>> destructiblePieces_;
    std::vector<SolidBox> solids_;
    std::vector<SolidZone> solidZones_;
    std::vector<RampSlab> ramps_;
    std::vector<VisualBox> staticVisuals_;
    std::vector<int> lightIds_;
    mutable std::vector<ZoneCache> zoneCaches_;
};
