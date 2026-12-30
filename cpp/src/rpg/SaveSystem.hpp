/**
 * SaveSystem — 10-slot persistent disk save/load system for RPG matches.
 *
 * Saves complete match state (MatchConfig, player vitals/transform/camera,
 * 10-slot RPG cargo inventory, all AI robots, physical salvage wreckage, and
 * destroyed building pieces) to `saves/slot_01.sav` .. `saves/slot_10.sav`.
 */

#pragma once

#include <array>
#include <string>
#include <utility>
#include <vector>

#include "ai/AIRobot.hpp"
#include "common.hpp"
#include "core/MatchConfig.hpp"
#include "rpg/AllyFactorySystem.hpp"
#include "rpg/BasementStorageSystem.hpp"
#include "rpg/Inventory.hpp"
#include "rpg/SalvageSystem.hpp"
#include "rpg/SkillSystem.hpp"
#include "world/ShippingContainerSystem.hpp"

struct SavedAiRobot {
    RobotClass robotClass = RobotClass::Standard;
    int teamId = kEnemyTeam;
    Vector3 position{};
    float yaw = 0.0f;
    float pelvisYaw = 0.0f;
    float health = 0.0f;
    float shield = 0.0f;
    float energy = 0.0f;
    PartVitals parts[static_cast<int>(RobotPart::Count)]{};
    RobotDeathCause deathCause = RobotDeathCause::None;
    bool visible = true;
    bool armDestroyed[2] = {false, false};
    bool legDestroyed[2] = {false, false};
};

struct SavedWreck {
    int ownerIndex = -1;
    RobotDeathCause deathCause = RobotDeathCause::TorsoExploded;
    float scrapRemaining = 0.0f;
    bool collected = false;
    ReactorChargeType reactorType = ReactorChargeType::None;
    bool reactorConsumed = false;
    ItemId lootPartId = ItemId::None;
    bool lootPartCollected = false;
};

struct SavedPiece {
    size_t wreckIndex = 0;
    SalvageSystem::PieceKind kind = SalvageSystem::PieceKind::Legs;
    Vector3 position{};
    Vector3 velocity{};
    Vector3 rotation{};
    Vector3 spin{};
    float yaw = 0.0f;
    float fallPitch = 0.0f;
    float fallAngularVel = 0.0f;
    float fallSign = 1.0f;
    float restRadius = 0.5f;
    bool settled = false;
};

struct SavedFactoryOrder {
    RobotClass robotClass = RobotClass::Standard;
    Vector3 targetPosition{};
    Vector3 searchCenter{};
    float timeRemaining = 180.0f;
};

struct GameSaveData {
    int version = 1;
    std::string timestamp;
    MatchConfig config{};
    int aliveEnemies = 0;
    int totalEnemies = 0;

    // Player state
    Vector3 playerPosition{};
    float playerYaw = 0.0f;
    float playerPelvisYaw = 0.0f;
    float cameraPitch = 0.0f;
    bool firstPerson = true;
    float playerHealth = 0.0f;
    float playerShield = 0.0f;
    float playerEnergy = 0.0f;
    float jumpjetFuel = 0.0f;
    float dashFuel = 0.0f;
    PartVitals playerParts[static_cast<int>(RobotPart::Count)]{};
    bool playerArmDestroyed[2] = {false, false};
    bool playerLegDestroyed[2] = {false, false};

    // RPG Cargo Inventory (10 slots)
    std::array<InventorySlot, Inventory::kSlotCount> inventorySlots{};

    // AI robots, physical salvage wreckage, and destroyed building pieces
    std::vector<SavedAiRobot> aiRobots;
    std::vector<SavedWreck> wrecks;
    std::vector<SavedPiece> salvagePieces;
    std::vector<std::pair<int, int>> destroyedBuildingPieces;
    /** Repair bay damaged/operational flags (indexed matching CityLayout::repairBays). */
    std::vector<bool> repairBayDamaged;
    /** World map explored fog-of-war reveal centers (world XZ, 200u radius each). */
    std::vector<Vector2> mapRevealPoints;
    /** RPG Experience progression (Levels 1-50 in New Game matches). */
    int playerLevel = 1;
    int playerExp = 0;
    int playerTotalExp = 0;
    /** Player equipped hand & shoulder weapons ([U] Mech Loadout). */
    ItemId playerLeftHand = ItemId::LaserPistol;
    ItemId playerRightHand = ItemId::LaserPistol;
    ItemId playerLeftShoulder = ItemId::None;
    ItemId playerRightShoulder = ItemId::ShoulderRocketPod;
    /** Player equipped Dash Unit module ([U] Mech Loadout -> DASH UNIT slot). */
    bool hasDashUnit = false;
    ItemId playerDashUnit = ItemId::PartDashSR2;
    /** Player installed chassis & internal parts (Head, Torso, ArmL, ArmR, LegL, LegR, Reactor, JumpJets, Dash). */
    bool hasPlayerChassisParts = false;
    std::array<ItemId, 9> playerChassisParts{};
    /** North AI Military Base turret destroyed flags & 3-min factory orders. */
    std::vector<bool> baseTurretDestroyed;
    std::vector<SavedFactoryOrder> factoryOrders;
    /** RPG Skill points (unspent + per-skill invested ranks). */
    int unspentSkillPoints = 0;
    std::array<int, SkillSystem::kSkillCount> skillPoints{};
    /** Lootable Weapons Factory shipping container states (opened, steel, weaponTaken). */
    std::vector<SavedContainerState> lootContainers;
    /** Basement Ally Factory (half-finished SR2 + powered-up ally companion state). */
    bool hasAllyFactoryState = false;
    SavedAllyFactoryState allyFactoryState{};
    /** Player active reactor Power Charge buffs (tier & remaining seconds per weapon type). */
    bool hasPowerChargeState = false;
    int playerPowerTier[3] = {0, 0, 0};
    float playerPowerTimer[3] = {0.0f, 0.0f, 0.0f};
    /** West Basement Storage Vault containers (8 x 10-slot / 10-ton storage units). */
    std::vector<SavedStorageContainer> basementStorageContainers;
};

struct SaveSlotSummary {
    bool occupied = false;
    int slotIndex = 0;
    std::string timestamp;
    MatchMode mode = MatchMode::Survival;
    int aliveEnemies = 0;
    int totalEnemies = 0;
    float playerHealth = 0.0f;
    float cargoTons = 0.0f;
};

class SaveSystem {
public:
    static constexpr int kSlotCount = 10;
    static constexpr int kSaveVersion = 1;
    static constexpr const char* kDefaultSaveDir = "saves";

    [[nodiscard]] static std::string slotFilePath(int slotIndex,
                                                  const std::string& dir = kDefaultSaveDir);
    [[nodiscard]] static std::string currentTimestamp();
    [[nodiscard]] static const char* modeLabel(MatchMode mode);

    static bool saveToSlot(int slotIndex, const GameSaveData& data,
                           const std::string& dir = kDefaultSaveDir);
    static bool loadFromSlot(int slotIndex, GameSaveData& outData,
                             const std::string& dir = kDefaultSaveDir);

    [[nodiscard]] static SaveSlotSummary readSlotSummary(
        int slotIndex, const std::string& dir = kDefaultSaveDir);
    [[nodiscard]] static std::array<SaveSlotSummary, kSlotCount> listAllSlots(
        const std::string& dir = kDefaultSaveDir);
};
