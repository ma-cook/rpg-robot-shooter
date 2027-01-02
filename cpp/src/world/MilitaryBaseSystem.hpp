/**
 * MilitaryBaseSystem — Fortified North AI Robot Military Base.
 *
 * A massive walled automated robot manufacturing complex in the northern sector:
 *   - Reinforced perimeter walls with Front & Rear Titan-width sliding blast gates
 *   - 8 Armored Guard Towers (2 flanking each gate + 4 wall corners), each topped
 *     with an automated Damageable Dual-Rifle Turret that tracks & shoots the player
 *   - 3 Tiered Robot Factories: Small Mech Foundry, larger Medium Mech Foundry,
 *     and colossal Large Titan Assembly Complex
 *   - Large Fusion Power Station with cooling stacks & glowing capacitor coils
 *   - Tall 4-story Command Headquarters with 13u floor-to-floor clearance (fits
 *     Small & Medium robots) and wide switchback interior ramps between all levels
 *   - 3-minute (180s) automated factory replacement queue whenever an enemy AI
 *     robot is destroyed anywhere on the map.
 */

#pragma once

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "core/LaserShot.hpp"
#include "robot/RobotFactory.hpp"
#include "world/BuildingFactory.hpp"
#include "world/CityLayout.hpp"
#include "world/CollapseSystem.hpp"
#include "world/LightingSystem.hpp"

class Arena;
class DebrisSystem;
class LaserSystem;
class SoundSystem;
class TacticalMap;

namespace geom {
struct Frustum;
}

class MilitaryBaseSystem {
public:
    static constexpr float kFactoryBuildDuration = 180.0f;  // 3 minutes
    static constexpr float kTurretRange = 220.0f;
    static constexpr float kTurretFireCooldown = 1.45f;
    static constexpr float kTurretWeaponRange = 350.0f;     // rifle max range
    static constexpr float kTurretWeaponDamage = 8.0f;      // rifle damage (+3 over pistol)
    static constexpr float kTurretHealth = 150.0f;
    static constexpr float kTurretShield = 50.0f;
    static constexpr float kGateTriggerRadius = 42.0f;
    static constexpr float kGateOpenSpeed = 0.85f;          // full open in ~1.18s

    // HQ multi-floor geometry constants (13u storeys -> 12.2u clear headroom for Small & Medium).
    static constexpr int kHqFloors = 4;                     // levels 0, 1, 2, 3
    static constexpr float kHqFloorHeight = 13.0f;
    static constexpr float kHqSlabThickness = 0.8f;
    // Per-facility baked mesh zones so destroying a wall only re-bakes that one facility!
    // 0=Perimeter/Towers, 1=SmallFac, 2=MedFac, 3=LargeFac, 4=Power, 5=HQ, 6=Basement
    static constexpr int kZoneCount = 7;

    /** AABB solid structural block inside the base (walls, towers, factories, HQ). */
    struct SolidBox {
        Vector3 min{};
        Vector3 max{};
        bool blocksNav = true;      // blocks ground-level TacticalMap cells
        bool walkableTop = false;   // HQ floor slabs robots can stand on
        bool ceilingBlock = false;  // HQ floor/roof undersides for jumpjet bonk
        int pieceIndex = -1;        // index into destructiblePieces_ (-1 = indestructible)
        int zoneIndex = 0;
    };

    /** Walkable interior ramp inside the HQ connecting two adjacent floors. */
    struct RampSlab {
        float xMin = 0.0f;
        float xMax = 0.0f;
        float zStart = 0.0f;        // z where height == yStart
        float zEnd = 0.0f;          // z where height == yEnd
        float yStart = 0.0f;
        float yEnd = 0.0f;
        int pieceIndex = -1;
    };

    /** Animated twin-leaf heavy blast gate (Front or Rear). */
    struct BlastGate {
        Vector3 center{};           // (0, 0, gateZ)
        float openingHalfW = 9.0f;  // 18u clear width when open
        float clearHeight = 18.5f;
        float thickness = 2.6f;
        float openFrac = 0.0f;      // 0 = closed, 1 = fully retracted into wall pockets
        bool isFront = true;
    };

    /** Candidate combatant for automated dual-rifle turret engagement. */
    struct TurretTarget {
        Vector3 position{};
        int teamId = 0;
        float aimHeight = 3.6f;
    };

    /** Individual automated Dual-Rifle Turret mounted atop one of the 8 guard towers. */
    class TurretEntity : public Damageable {
    public:
        TurretEntity(DamageSystem& ds, const Vector3& pivotWorld, int idx, int owningTeam = 1);
        ~TurretEntity() override;

        void takeDamage(float amount, const Vector3& hitPoint) override;
        void takeShieldDamage(float absorbed, const Vector3& hitPoint) override;
        [[nodiscard]] float rayHit(const Ray& ray, float maxDist,
                                   RobotPart* partOut) const override;
        [[nodiscard]] bool rayBounds(Vector3& minOut, Vector3& maxOut) const override;
        [[nodiscard]] Vector3 worldCenter() const override { return pivot; }

        int index = 0;
        Vector3 pivot{};
        float yaw = PI;             // default facing south toward the city
        float pitch = 0.0f;
        float fireCooldown = 0.0f;
        float flashTimer = 0.0f;
        bool destroyed = false;
        bool targetLocked = false;
        int supportPieceIndex = -1;  // guard tower shaft piece supporting this turret
        float losScanTimer = 0.0f;
        bool cachedCanEngage = false;
        Vector3 cachedAimTarget{};

    private:
        DamageSystem* damageSystem_ = nullptr;
    };

    /** Pending 3-minute factory production order triggered by an AI robot death. */
    struct ProductionOrder {
        RobotClass robotClass = RobotClass::Standard;
        Vector3 targetPosition{};
        Vector3 searchCenter{};
        float timeRemaining = kFactoryBuildDuration;
    };

    /** Completed factory order ready for main.cpp to spawn the live AIRobot. */
    struct CompletedOrder {
        RobotClass robotClass = RobotClass::Standard;
        Vector3 spawnPosition{};
        float spawnYaw = 0.0f;
        Vector3 targetPosition{};
        Vector3 searchCenter{};
        std::vector<Vector3> rolloutWaypoints;
    };

    /** World-map 2D footprint descriptor for the base's 5 major facilities. */
    struct FacilityFootprint {
        Vector2 minXZ{};
        Vector2 maxXZ{};
        const char* label = "";
        Color color{};
    };

    MilitaryBaseSystem() = default;
    ~MilitaryBaseSystem();

    MilitaryBaseSystem(const MilitaryBaseSystem&) = delete;
    MilitaryBaseSystem& operator=(const MilitaryBaseSystem&) = delete;

    /** Build walls, gates, 8 turret towers, 3 factories, power station, and ramped HQ. */
    void configure(const MilitaryBaseSpec& spec, DamageSystem& damageSystem,
                   LightingSystem* lighting);

    /** Clean up registered lights & turret entities before teardown. */
    void shutdown(LightingSystem* lighting);

    [[nodiscard]] bool enabled() const { return spec_.enabled; }
    [[nodiscard]] bool isRuined() const { return spec_.ruined; }
    [[nodiscard]] bool isOperational() const { return spec_.enabled && !spec_.ruined; }
    [[nodiscard]] Vector3 smallFactoryPad() const { return smallFactoryPad_; }
    [[nodiscard]] const MilitaryBaseSpec& spec() const { return spec_; }

    /** Subterranean small basement level beneath the South Robot Base. */
    struct SubBasementSpec {
        bool enabled = false;
        float floorY = -13.0f;
        float ceilingY = -1.0f;
        float roomMinX = -118.0f;
        float roomMaxX = -64.0f;
        float roomMinZ = -784.0f;
        float roomMaxZ = -730.0f;
        float rampX = -85.0f;
        float rampHalfWidth = 5.0f;
        float rampTopZ = -690.0f;     // y = 0.0f (surface entrance mouth)
        float rampBottomZ = -730.0f;  // y = floorY (joins North wall doorway)
        Vector3 factoryPos{-85.0f, -13.0f, -764.0f};
        Vector3 sr1Pos{-85.0f, -12.84f, -764.0f};
        Vector3 terminalPos{-95.5f, -13.0f, -756.5f};
    };

    /** Fortified twin-leaf sliding & destructible bunker door at the bottom of the South Base basement ramp. */
    struct BasementDoor {
        bool enabled = false;
        Vector3 center{};          // (-85, -13, -729.45)
        float openingHalfW = 5.0f; // 10u clear doorway width
        float clearHeight = 10.7f; // clears doorway lintel at ceilingY - 1.2
        float thickness = 1.65f;
        float openFrac = 0.0f;     // 0 = sealed, 1 = retracted into wall pockets
        bool targetOpen = false;   // toggled via [E]
        int leftPieceIndex = -1;
        int rightPieceIndex = -1;
        bool leftBreachedFx = false;
        bool rightBreachedFx = false;
    };

    struct BasementDoorPrompt {
        bool visible = false;
        const char* text = "";
    };

    [[nodiscard]] bool hasBasement() const { return spec_.enabled && basement_.enabled; }
    [[nodiscard]] const SubBasementSpec& basement() const { return basement_; }
    [[nodiscard]] const BasementDoor& basementDoor() const { return basementDoor_; }
    [[nodiscard]] float basementDoorOpenFrac() const { return basementDoor_.openFrac; }
    [[nodiscard]] bool isBasementDoorPassable() const;
    [[nodiscard]] BasementDoorPrompt queryBasementDoorPrompt(const Vector3& playerPos) const;
    bool toggleBasementDoor();
    void updateBasementDoor(float dt, DebrisSystem* debrisSystem = nullptr,
                            LightingSystem* lighting = nullptr);
    [[nodiscard]] const std::vector<int>& basementRampDebrisPieces() const {
        return basementRampDebrisPieces_;
    }
    [[nodiscard]] int aliveBasementRampDebrisCount() const;
    [[nodiscard]] bool inBasementHorizontalBounds(float x, float z,
                                                  float margin = 0.0f) const;
    [[nodiscard]] bool inBasementRampOpening(float x, float z,
                                             float margin = 0.0f) const;
    [[nodiscard]] float basementRampY(float z) const;
    [[nodiscard]] float basementGroundHeight(const Vector3& pos, float bodyY,
                                             float stepUp,
                                             bool* blockedOut = nullptr) const;
    [[nodiscard]] Vector3 basementFactoryPad() const { return basement_.factoryPos; }
    [[nodiscard]] Vector3 basementInactiveSr1Pos() const { return basement_.sr1Pos; }
    [[nodiscard]] const RobotRig* basementInactiveSr1Rig() const {
        return basementSr1Rig_.get();
    }
    [[nodiscard]] int liveTurretCount() const {
        int n = 0;
        for (const auto& t : turrets_) {
            if (t && !t->destroyed && t->health > 0.0f) ++n;
        }
        return n;
    }

    /** Queue a replacement robot to be fabricated in 3 minutes (180s). */
    void queueReplacement(RobotClass robotClass, const Vector3& destroyedPos,
                          const Vector3& searchCenter);

    /**
     * Advance gate animations, 8 automated dual-rifle turrets (tracking + firing
     * at hostile targets when in range and LOS), and 3-minute factory queues.
     * No-op when `spec_.ruined` is true.
     */
    std::vector<CompletedOrder> update(
        float dt,
        const Vector3& playerPos,
        bool playerAlive,
        const std::vector<Vector3>& allRobotPositions,
        const Arena& arena,
        const TacticalMap* tacticalMap,
        LaserSystem* laserSystem,
        DebrisSystem* debrisSystem,
        LightingSystem* lighting,
        SoundSystem* soundSystem = nullptr,
        const std::vector<TurretTarget>* combatTargets = nullptr);

    /** Fast-forward factory timers (for smoke tests). */
    std::vector<CompletedOrder> advanceProductionOnly(float dt);

    /**
     * Detect newly unsupported upper wall coping, guard tower tops, and
     * fortified gatehouse overhead lintels when supporting pieces beneath
     * them are destroyed, simulate their gravity fall & tumble to the ground,
     * apply falling-debris damage to robots underneath (with Titan 80%
     * reduction), and crumble fallen rubble when stepped on.
     * Runs even on ruined bases so South Base walls/gates collapse too.
     */
    void updateStructuralCollapse(
        float dt,
        const std::vector<CollapseSystem::RobotTarget>& robots,
        DebrisSystem* debrisSystem = nullptr,
        LightingSystem* lighting = nullptr,
        SoundSystem* soundSystem = nullptr);

    /** Number of base pieces currently falling or resting fallen on the ground (diagnostics). */
    [[nodiscard]] int fallingOrFallenPieceCount() const {
        return static_cast<int>(fallingPieceIndices_.size());
    }

    // --- Physics, HQ Ramp/Floor Surface, and Raycast Queries -----------------
    [[nodiscard]] bool inBaseBoundsXZ(float x, float z, float margin = 0.0f) const;

    /** Push a robot circle out of base walls, closed gates, towers, factories, and HQ walls.
     *  Returns the contacted destructible BuildingPiece (if any) for ram/Titan crush damage. */
    BuildingPiece* collide(Vector3& pos, float radius, float bodyTop) const;

    /** True when a cell at (pos, levelY) is blocked by static base walls (gates stay open for nav). */
    [[nodiscard]] bool isBlockedXZ(const Vector3& pos, float radius,
                                   float levelY, float bodyTop) const;

    /**
     * Highest walkable HQ floor slab or interior ramp surface at (x, z) <= bodyY + stepUp.
     * Sets `*blockedOut = true` when stepping sideways into an HQ ramp wall above stepUp.
     */
    [[nodiscard]] float groundHeight(const Vector3& pos, float bodyY, float stepUp,
                                     bool* blockedOut = nullptr) const;

    /** Lowest HQ floor/roof slab underside above `fromY` (1e30f when clear). */
    [[nodiscard]] float ceilingAbove(const Vector3& pos, float fromY) const;

    /** Exact raycast against all static base walls, closed gates, factories, and HQ ramps/slabs. */
    [[nodiscard]] bool rayHit(const Ray& ray, float maxDistance,
                              float& hitDistOut, Vector3* normalOut = nullptr) const;

    // --- Rendering -----------------------------------------------------------
    /** Draw static baked base + animated gates + rotating dual-rifle turrets (lit world pass). */
    void draw(const LightingSystem& lighting, const geom::Frustum* frustum,
              const Vector3& cameraPos, float timeSec) const;

    /** Pre-bake static fortress VAOs during match loading. */
    void prewarmDrawCaches(const LightingSystem& lighting) const;

    /** All destructible wall, tower, factory, power-station, and HQ BuildingPieces. */
    [[nodiscard]] const std::vector<std::unique_ptr<BuildingPiece>>& destructiblePieces() const {
        return destructiblePieces_;
    }

    /** Draw additive factory assembly glows, power coils, and turret optics. */
    void drawEffects(const Vector3& cameraPos, float timeSec) const;

    /** Draw the inactive SR1 robot inside the South Base basement Small Robot Factory
     *  (call during the metallic PBR robot pass). */
    void drawBasementRobot() const;

    // --- Inspection, WorldMap & SaveSystem Helpers ---------------------------
    [[nodiscard]] const std::array<BlastGate, 2>& gates() const { return gates_; }
    [[nodiscard]] const std::vector<std::unique_ptr<TurretEntity>>& turrets() const {
        return turrets_;
    }
    [[nodiscard]] const std::vector<ProductionOrder>& productionQueue() const {
        return orders_;
    }
    [[nodiscard]] const std::vector<FacilityFootprint>& facilityFootprints() const {
        return footprints_;
    }
    [[nodiscard]] const std::vector<RampSlab>& hqRamps() const { return hqRamps_; }

    /** Exact factory assembly pad & rollout waypoint route out the Front Gate. */
    [[nodiscard]] CompletedOrder buildCompletedOrder(const ProductionOrder& order) const;

    /** Save/Load helpers for turret destroyed flags and pending 3-min production orders. */
    [[nodiscard]] std::vector<bool> captureTurretDestroyed() const;
    void restoreState(const std::vector<bool>& turretDestroyed,
                      const std::vector<ProductionOrder>& orders);

private:
    struct VisualBox {
        Vector3 center{};
        Vector3 size{};
        Color color{};
        float yaw = 0.0f;
        float pitch = 0.0f;
        bool emissive = false;
        float emissiveScale = 1.0f;
        SurfaceKind surface = SurfaceKind::Concrete;
        bool isPrism = false;
        float taper = 1.0f;
        int zoneIndex = 0;
        int parentPieceIndex = -1;  // hides & darkens with parent BuildingPiece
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

    struct PieceCollapseMeta {
        Vector3 initialCenter{};
        int zoneIndex = 0;
        std::vector<int> supportPieces;
        std::vector<int> childVisuals;
        bool hasSupport = false;
        std::vector<Damageable*> hitRobots;
    };

    [[nodiscard]] bool pieceAlive(int pieceIndex) const;
    [[nodiscard]] bool pieceStanding(int pieceIndex) const;
    void buildSupportGraph();
    void drawFallingPieces(const LightingSystem& lighting,
                           const geom::Frustum* frustum,
                           const Vector3& cameraPos) const;
    int registerDestructiblePiece(const Vector3& center, const Vector3& half,
                                  float yaw, float pitch, Color color,
                                  SurfaceKind surface, PieceType pieceType,
                                  float maxHealth, int floorIndex);

    [[nodiscard]] float mapZ(float refZ) const {
        const float dz = refZ - 468.0f;
        return spec_.center.z + (spec_.mirrorZ ? -dz : dz);
    }
    [[nodiscard]] std::pair<float, float> mapZSpan(float refZ0, float refZ1) const {
        const float a = mapZ(refZ0);
        const float b = mapZ(refZ1);
        return {std::min(a, b), std::max(a, b)};
    }
    [[nodiscard]] Color primaryAccentColor() const;
    void addRubbleCluster(const Vector3& center, float radiusX, float radiusZ,
                          int pieces, unsigned int seed);

    void buildGeometry(DamageSystem& damageSystem, LightingSystem* lighting,
                       LightingSystem* basementLighting);
    void buildPerimeterAndTowers(DamageSystem& damageSystem, LightingSystem* lighting);
    void buildSmallFactory(LightingSystem* lighting);
    void buildMediumFactory(LightingSystem* lighting);
    void buildLargeFactory(LightingSystem* lighting);
    void buildPowerStation(LightingSystem* lighting);
    void buildHeadquarters(LightingSystem* lighting);
    void buildBasement(LightingSystem* lighting);

    void addBasementSolid(const Vector3& minPt, const Vector3& maxPt, Color color,
                          SurfaceKind surface = SurfaceKind::Concrete,
                          bool blocksNav = false, bool walkableTop = false,
                          bool ceilingBlock = false);
    void addBasementDecor(const Vector3& center, const Vector3& size, Color color,
                          SurfaceKind surface = SurfaceKind::Metal,
                          bool emissive = false, float emissiveScale = 1.0f,
                          float yaw = 0.0f, float pitch = 0.0f, float taper = 1.0f);

    int addSolidVisual(const Vector3& minPt, const Vector3& maxPt, Color color,
                       SurfaceKind surface = SurfaceKind::Concrete,
                       bool blocksNav = true, bool walkableTop = false,
                       bool ceilingBlock = false,
                       PieceType pieceType = PieceType::WallPanel,
                       float maxHealth = 90.0f);
    void addDecorBox(const Vector3& center, const Vector3& size, Color color,
                     SurfaceKind surface = SurfaceKind::Metal,
                     bool emissive = false, float emissiveScale = 1.0f,
                     float yaw = 0.0f, float pitch = 0.0f, float taper = 1.0f,
                     int parentPiece = -1);
    void addDecorPrism(const Vector3& center, const Vector3& size, Color color,
                       SurfaceKind surface = SurfaceKind::Metal,
                       float taper = 1.0f, float yaw = 0.0f,
                       int parentPiece = -1);
    void addDetailedFactoryFacade(float x0, float x1, float z0, float z1,
                                  float y0, float y1, bool alongX, float outSign,
                                  Color panelCol, Color trimCol, Color glowCol,
                                  float skipCenter = -9999.0f, float skipHalf = 0.0f);
    void addArmoredLightStrip(const Vector3& center, const Vector3& size,
                              Color glowCol, float emissiveScale,
                              int axis, int segments,
                              bool addHood = false, bool isBasement = false);
    void addReactorCoreColumn(const Vector3& center, float width, float height,
                              float depth, float faceSignX,
                              Color glowCol, float emissiveScale);
    void bakeZoneCache(int zoneIdx) const;
    void drawBlastGate(const BlastGate& gate, const LightingSystem& lighting,
                       const geom::Frustum* frustum, const Vector3& cameraPos) const;
    void drawBasementDoor(const LightingSystem& lighting,
                          const geom::Frustum* frustum, const Vector3& cameraPos) const;
    void drawTurret(const TurretEntity& turret, const LightingSystem& lighting,
                    const geom::Frustum* frustum, const Vector3& cameraPos) const;
    [[nodiscard]] Vector3 turretMuzzleWorld(const TurretEntity& turret, bool leftBarrel) const;

    struct SolidZone {
        BoundingBox bounds{};
        size_t beginIdx = 0;
        size_t endIdx = 0;
    };

    MilitaryBaseSpec spec_{};
    DamageSystem* damageSystem_ = nullptr;
    int currentZone_ = 0;
    std::vector<SolidBox> solids_;
    std::vector<SolidZone> solidZones_;
    std::vector<RampSlab> hqRamps_;
    std::vector<VisualBox> staticVisuals_;
    std::vector<std::unique_ptr<BuildingPiece>> destructiblePieces_;
    std::vector<PieceCollapseMeta> pieceMeta_;
    std::vector<int> fallingPieceIndices_;
    int lastCheckedAlivePieces_ = -1;
    uint64_t lastCollapseNavRev_ = UINT64_MAX;
    std::array<BlastGate, 2> gates_{};
    std::vector<std::unique_ptr<TurretEntity>> turrets_;
    std::vector<ProductionOrder> orders_;
    std::vector<FacilityFootprint> footprints_;
    std::vector<int> lightIds_;

    // Key anchors for effects & factory spawning.
    Vector3 smallFactoryPad_{};
    Vector3 mediumFactoryPad_{};
    Vector3 largeFactoryPad_{};
    std::vector<Vector3> powerCoilAnchors_;

    SubBasementSpec basement_{};
    BasementDoor basementDoor_{};
    std::vector<int> basementRampDebrisPieces_;
    std::unique_ptr<RobotRig> basementSr1Rig_;

    mutable std::vector<ZoneCache> zoneCaches_;
};
