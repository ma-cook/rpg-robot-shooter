/**
 * SalvageSystem — physical remains and RPG salvage for destroyed enemy AI mechs.
 *
 * - Torso destroyed: triggers a torso explosion; the legs + pelvis topple to
 *   the ground and surviving arms fling outward with ballistic physics.
 *   Examining ANY one arm or leg with [E] collects 0.2 tons of Scrap Metal
 *   from the entire robot.
 * - Head destroyed: the intact headless body tips over and falls to the ground.
 *   Examining the fallen body with [E] collects 0.5 tons of Scrap Metal from
 *   the entire robot.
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

    enum class PieceKind {
        FallenBody = 0,
        Legs,
        ArmLeft,
        ArmRight,
        ScrapMetal,
        DroppedRifle,
    };

    SalvageSystem() = default;
    ~SalvageSystem();

    SalvageSystem(const SalvageSystem&) = delete;
    SalvageSystem& operator=(const SalvageSystem&) = delete;

    /** Route 3D building scrap-metal meshes through the PBR point-light shader. */
    void setShader(const Shader& shader);
    void setMetalTexture(const Texture2D& texture);

    struct SalvageWreck {
        const AIRobot* owner = nullptr;
        RobotDeathCause deathCause = RobotDeathCause::TorsoExploded;
        ItemId itemId = ItemId::ScrapMetal;
        float scrapRemaining = 0.0f;
        bool collected = false;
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
    };

    struct ExamineTarget {
        size_t wreckIndex = 0;
        size_t pieceIndex = 0;
        Vector3 worldPos{};
        PieceKind kind = PieceKind::Legs;
        ItemId itemId = ItemId::ScrapMetal;
        float scrapTons = 0.0f;
        float distance = 0.0f;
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
    void drawEffects(const Vector3& playerPos, float timeSec) const;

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

    void ensureScrapMesh() const;
    void ensureRifleMesh() const;

    std::vector<SalvageWreck> wrecks_;
    std::vector<SalvagePiece> pieces_;
    std::vector<ExplosionFlash> flashes_;
    bool hasUnsettledPieces_ = false;

    mutable Mesh scrapMesh_{};
    mutable Material scrapMaterial_{};
    mutable bool scrapMeshReady_ = false;
    mutable Mesh rifleMesh_{};
    mutable Material rifleMaterial_{};
    mutable bool rifleMeshReady_ = false;
    Shader shader_{};
    Texture2D metalTexture_{};
};
