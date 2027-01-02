/**
 * SalvageSystem — physical remains and RPG salvage for destroyed enemy AI mechs.
 *
 * - Torso destroyed: triggers a torso explosion; the legs + pelvis topple to
 *   the ground, surviving arms fling outward, and the glowing reactor power
 *   charge core flings out of the destroyed torso onto the ground. Examining
 *   ANY one arm or leg with [E] collects 1.0 ton of Scrap Metal from the robot.
 * - Head destroyed: the intact headless body tips over and falls to the ground,
 *   cracking open its torso to expose a glowing reactor. Examining the fallen
 *   body with [E] collects 1.0 ton of Scrap Metal from the entire robot.
 */

#pragma once

#include <optional>
#include <string>
#include <vector>

#include "ai/AIRobot.hpp"
#include "common.hpp"
#include "math/Geom.hpp"
#include "rpg/Inventory.hpp"

class Arena;
struct Building;
class DebrisSystem;
class LightingSystem;

class SalvageSystem {
public:
    static constexpr float kExamineRange = 14.0f;
    static constexpr int kBuildingScrapChunks = 5;
    /** 10% chance a destroyed robot yields a lootable mech part (arm/leg/reactor/internal). */
    static constexpr float kDefaultPartDropChance = 0.10f;

    enum class PieceKind {
        FallenBody = 0,
        Legs,
        ArmLeft,
        ArmRight,
        ScrapMetal,
        DroppedRifle,
        EjectedReactor,
    };

    SalvageSystem() = default;
    ~SalvageSystem();

    SalvageSystem(const SalvageSystem&) = delete;
    SalvageSystem& operator=(const SalvageSystem&) = delete;

    /** Route 3D building scrap-metal meshes through the PBR point-light shader. */
    void setShader(const Shader& shader);
    void setMetalTexture(const Texture2D& texture);
    void setWeaponTexture(const Texture2D& texture);
    /** Prewarm scrap, rifle, and reactor GPU meshes during match loading. */
    void prewarmDrawCaches() const {
        ensureScrapMesh();
        ensureRifleMesh();
        ensureReactorMeshes();
    }
    [[nodiscard]] bool drawCachesReady() const {
        return scrapMeshReady_ && rifleMeshReady_ && reactorMeshesReady_;
    }

    struct SalvageWreck {
        const AIRobot* owner = nullptr;
        RobotDeathCause deathCause = RobotDeathCause::TorsoExploded;
        ItemId itemId = ItemId::ScrapMetal;
        float scrapRemaining = 0.0f;
        bool collected = false;
        ReactorChargeType reactorType = ReactorChargeType::None;
        bool reactorConsumed = false;
        ItemId lootPartId = ItemId::None;
        bool lootPartCollected = false;
    };

    struct SalvagePiece {
        size_t wreckIndex = 0;
        PieceKind kind = PieceKind::Legs;
        Vector3 position{};
        Vector3 velocity{};
        Vector3 rotation{};     // Euler XYZ for flung arms
        Vector3 spin{};         // rad/s for flung arms
        float yaw = 0.0f;       // facing for fallen body / legs
        float fallPitch = 0.0f; // tipping angle 0 -> +-PI/2
        float fallAngularVel = 0.0f;
        float fallSign = 1.0f;
        float restRadius = 0.5f;
        bool settled = false;
        float glowScale = 1.0f;  // visual core & glow scale (matched between head-kill and torso-ejected reactors)
        bool spawnedUnderground = false;
    };

    struct ExamineTarget {
        size_t wreckIndex = 0;
        size_t pieceIndex = 0;
        Vector3 worldPos{};
        PieceKind kind = PieceKind::Legs;
        ItemId itemId = ItemId::ScrapMetal;
        ItemId lootPartId = ItemId::None;  // non-None when wreck still holds an intact lootable mech part
        float scrapTons = 0.0f;
        float distance = 0.0f;
    };

    /** Active exposed glowing reactor inside a fallen head-destroyed robot's cracked torso. */
    struct ReactorSpot {
        size_t wreckIndex = 0;
        size_t pieceIndex = 0;
        Vector3 position{};
        ReactorChargeType type = ReactorChargeType::None;
        float radius = 4.2f;
    };

    /**
     * Spawn physical remains (torso explosion with falling legs + flung arms,
     * or head-kill toppled headless body) for a newly destroyed AI robot.
     */
    void spawnFromRobot(const AIRobot& robot, const Arena* arena,
                        DebrisSystem* debris, LightingSystem* lighting);

    /**
     * Spawn 1.0 ton of scattered physical scrap metal for a destroyed building.
     * - `preDestroyed == false`: flings 5 scrap chunks outward through the air
     *   to bounce and scatter on the ground near the collapsing building.
     * - `preDestroyed == true`: scatters 5 settled scrap chunks around an
     *   already-destroyed ruin at match start.
     */
    void spawnFromDestroyedBuilding(const Building& building, const Arena* arena,
                                    LightingSystem* lighting, bool preDestroyed);

    /** Step tipping, ballistic fling, bounces, and explosion flash decay. */
    void update(float dt, const Arena* arena);

    /** Find the best nearby uncollected salvage piece the player can examine. */
    [[nodiscard]] std::optional<ExamineTarget> findExamineTarget(
        const Vector3& playerPos, const Vector3& cameraPos,
        const Vector3& cameraDir) const;

    /**
     * Examine `target` and transfer scrap metal into `inventory` (collecting
     * from the entire robot wreck). Returns actual tons collected (0 if full).
     */
    float examine(const ExamineTarget& target, Inventory& inventory,
                  std::string* messageOut = nullptr);

    /** Draw physical fallen bodies, legs, flung arms, and building scrap (lit 3D pass). */
    void draw(const geom::Frustum* frustum = nullptr,
              const Vector3* cameraPos = nullptr) const;

    /** Draw torso explosion fireballs + subtle salvage beacons (additive pass). */
    void drawEffects(const Vector3& cameraPos, float timeSec,
                     const geom::Frustum* frustum = nullptr) const;

    /** Find an active glowing cracked-torso reactor directly beneath `robotPos`. */
    [[nodiscard]] std::optional<ReactorSpot> findReactorUnderRobot(
        const Vector3& robotPos, float robotRadius) const;

    /** Find the nearest active glowing reactor within `maxDist` (for AI reactor-seeking). */
    [[nodiscard]] std::optional<ReactorSpot> findNearestActiveReactor(
        const Vector3& robotPos, float maxDist,
        bool wantLaser = true, bool wantRocket = true, bool wantMissile = true) const;

    /** Consume (discharge) a wreck's glowing reactor once a robot completes its 3s charge. */
    bool consumeReactor(size_t wreckIndex);

    /** Fast check for whether any active glowing head-kill reactors exist on the map. */
    [[nodiscard]] bool hasActiveReactors() const { return activeReactorCount_ > 0; }

    /** World position of the exposed glowing reactor inside a FallenBody torso breach. */
    [[nodiscard]] Vector3 reactorWorldPos(const SalvagePiece& piece) const;

    /** Override a wreck's reactor color (deterministic diagnostics/smoke tests). */
    void setWreckReactorType(size_t wreckIndex, ReactorChargeType type, bool consumed = false);
    /** Override the 10% random part-loot drop probability (deterministic smoke tests). */
    void setPartDropChance(float chance) { partDropChance_ = std::clamp(chance, 0.0f, 1.0f); }
    [[nodiscard]] float partDropChance() const { return partDropChance_; }
    /** Explicitly assign a lootable mech part onto a wreck (deterministic smoke tests). */
    void setWreckLootPart(size_t wreckIndex, ItemId partId, bool collected = false);

    /** Human-readable label for a piece kind (HUD prompt). */
    [[nodiscard]] static const char* pieceLabel(PieceKind kind);

    // Inspection accessors (diagnostics & smoke tests).
    [[nodiscard]] const std::vector<SalvageWreck>& wrecks() const { return wrecks_; }
    [[nodiscard]] const std::vector<SalvagePiece>& pieces() const { return pieces_; }
    [[nodiscard]] Vector3 pieceInteractPos(const SalvagePiece& piece) const;

    /** Clear all wreckage and restore saved wrecks/pieces when loading a game. */
    void clear();
    void restoreState(std::vector<SalvageWreck> wrecks,
                      std::vector<SalvagePiece> pieces);

private:
    struct ExplosionFlash {
        Vector3 position{};
        float age = 0.0f;
        float duration = 0.45f;
        float maxRadius = 4.2f;
    };

    struct CachedActiveReactor {
        size_t wreckIndex = 0;
        size_t pieceIndex = 0;
        Vector3 worldPos{};
        float groundY = 0.0f;
        ReactorChargeType type = ReactorChargeType::None;
        float baseRadius = 4.4f;
        bool isEjected = false;
    };

    void ensureScrapMesh() const;
    void ensureRifleMesh() const;
    void ensureReactorMeshes() const;
    void recountActiveReactors();
    void refreshActiveReactorCache() const;

    std::vector<SalvageWreck> wrecks_;
    std::vector<SalvagePiece> pieces_;
    std::vector<ExplosionFlash> flashes_;
    mutable std::vector<CachedActiveReactor> activeReactorsCache_;
    mutable bool activeReactorsDirty_ = true;
    bool hasUnsettledPieces_ = false;
    int activeReactorCount_ = 0;
    float partDropChance_ = kDefaultPartDropChance;

    mutable Mesh scrapMesh_{};
    mutable Material scrapMaterial_{};
    mutable bool scrapMeshReady_ = false;
    mutable Mesh rifleMesh_{};
    mutable Material rifleMaterial_{};
    mutable bool rifleMeshReady_ = false;
    mutable Mesh reactorCavityMesh_{};
    mutable Mesh reactorCoreMesh_{};
    mutable Material reactorCavityMat_{};
    mutable Material reactorShardMat_{};
    mutable Material reactorCoreMat_{};
    mutable bool reactorMeshesReady_ = false;
    Shader shader_{};
    Texture2D metalTexture_{};
    Texture2D weaponTexture_{};
};
