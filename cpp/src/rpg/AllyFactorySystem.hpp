/**
 * AllyFactorySystem — Second Basement Small Robot Factory (East Ally Side Room),
 * half-finished SR2 companion assembly rig with mechanical support clamps,
 * retro-futuristic Assembly Terminal UI (loadout-style drag-and-drop from
 * Inventory + POWER UP validation & missing-part warning dialog), and the
 * live Ally [E] Command Menu (Follow / Sentry Mode / Return to Factory).
 */

#pragma once

#include <array>
#include <string>

#include "common.hpp"
#include "robot/RobotFactory.hpp"
#include "rpg/Inventory.hpp"
#include "world/CityLayout.hpp"
#include "world/LightingSystem.hpp"

class AIRobot;

struct SavedAllyFactoryState {
    bool poweredUp = false;
    AllyCommandMode mode = AllyCommandMode::Docked;
    std::array<ItemId, 12> slots{};
    Vector3 allyPosition{};
    float allyYaw = 0.0f;
    float allyHealth = 0.0f;
    float allyShield = 0.0f;
    bool hasLiveSnapshot = false;
    bool sparePartsTaken = false;
};

class AllyFactorySystem {
public:
    enum class Slot {
        Head = 0,
        Torso,
        LeftArm,
        RightArm,
        LeftLeg,
        RightLeg,
        Reactor,
        JumpJets,
        LeftShoulder,
        RightShoulder,
        LeftHand,
        RightHand,
        Count
    };
    static constexpr int kSlotCount = static_cast<int>(Slot::Count);
    static constexpr float kFactoryInteractRange = 16.0f;
    static constexpr float kAllyInteractRange = 13.0f;

    struct PromptInfo {
        bool visible = false;
        bool isAllyRobot = false;   // true = live ally command menu
        bool isSpareCache = false;  // true = spare SR2 parts crate in ally room
        std::string text;
    };

    enum class UiAction {
        None = 0,
        PowerUpAlly,
        CommandFollow,
        CommandSentry,
        CommandReturnToFactory,
    };

    AllyFactorySystem();
    ~AllyFactorySystem() = default;

    AllyFactorySystem(const AllyFactorySystem&) = delete;
    AllyFactorySystem& operator=(const AllyFactorySystem&) = delete;

    /** Configure factory bay coordinates & shader from the basement layout. */
    void configure(const BasementSpec& basement, LightingSystem* lighting);

    /** Reset to starting half-finished SR2 state (Head + Torso + LeftLeg only). */
    void resetToInitial();

    /** Slot inspection & compatibility helpers. */
    [[nodiscard]] ItemId slotItem(Slot slot) const {
        return slots_[static_cast<size_t>(slot)];
    }
    [[nodiscard]] static bool itemFitsSlot(ItemId item, Slot slot);
    [[nodiscard]] static const char* slotLabel(Slot slot);

    /** Core requirements: 2 legs, torso, head, 2 arms, and a reactor. */
    [[nodiscard]] bool canPowerUp() const;
    [[nodiscard]] std::string missingCorePartsSummary() const;
    /** Optional parts/weapons (JumpJets, LeftHand, RightHand, LeftShoulder, RightShoulder). */
    [[nodiscard]] bool hasMissingOptionalParts() const;
    [[nodiscard]] std::string missingOptionalPartsSummary() const;

    /** Programmatic / drag-and-drop inventory <-> terminal transfers. */
    bool installFromInventorySlot(int invSlotIdx, Slot targetSlot, Inventory& inventory,
                                  std::string* messageOut = nullptr);
    bool removeSlotToInventory(Slot sourceSlot, Inventory& inventory,
                               std::string* messageOut = nullptr);

    /** Attempt to power up: returns PowerUpAlly if ready & complete, opens warning if optional
     *  parts are missing, or sets error text if mandatory core parts are missing. */
    UiAction requestPowerUp(std::string* messageOut = nullptr);
    /** Confirm the missing-optional-parts warning dialog and power up the ally. */
    UiAction confirmPowerUp();
    void cancelWarning() { warningOpen_ = false; }
    [[nodiscard]] bool isWarningOpen() const { return warningOpen_; }

    /** Mark the ally as powered up (deployed) or docked back inside the factory bay. */
    void markPoweredUp(AllyCommandMode initialMode = AllyCommandMode::Follow);
    void markDocked();
    void setCommandMode(AllyCommandMode mode) { mode_ = mode; }

    [[nodiscard]] bool enabled() const { return enabled_; }
    [[nodiscard]] bool isPoweredUp() const { return poweredUp_; }
    [[nodiscard]] AllyCommandMode commandMode() const { return mode_; }
    [[nodiscard]] Vector3 factoryPos() const { return factoryPos_; }
    [[nodiscard]] float factoryFacingYaw() const { return factoryYaw_; }
    [[nodiscard]] Vector3 factoryDockExitPos() const {
        return Vector3{factoryPos_.x - 16.0f, factoryPos_.y, factoryPos_.z};
    }

    /** Collect spare SR2 assembly parts from the workshop crate into Inventory. */
    bool collectSparePartsCache(Inventory& inventory, std::string* messageOut = nullptr);
    [[nodiscard]] bool sparePartsTaken() const { return sparePartsTaken_; }
    [[nodiscard]] Vector3 sparePartsCratePos() const {
        return Vector3{factoryPos_.x + 12.0f, factoryPos_.y, factoryPos_.z - 32.0f};
    }

    /** Apply installed ally slots/weapons onto a newly spawned or updated live AIRobot. */
    void applyLoadoutToAlly(AIRobot& ally) const;

    /** Modal overlay open/close state. */
    void openTerminal();
    void closeTerminal();
    [[nodiscard]] bool isTerminalOpen() const { return terminalOpen_; }

    void openAllyMenu();
    void closeAllyMenu();
    [[nodiscard]] bool isAllyMenuOpen() const { return allyMenuOpen_; }
    [[nodiscard]] bool isAnyModalOpen() const { return terminalOpen_ || allyMenuOpen_; }

    /** Query HUD [E] interaction prompt for either the factory terminal or live ally. */
    [[nodiscard]] PromptInfo queryPrompt(const Vector3& playerPos,
                                         const AIRobot* liveAlly) const;

    /** Handle mouse/keyboard input while Terminal or Ally Command Menu is open. */
    UiAction updateUi(Inventory& inventory, std::string* messageOut = nullptr);

    /** Draw factory holding clamps, hoist cables & spare parts crate (before endWorldPass). */
    void drawScaffolding(const LightingSystem& lighting, float timeSec) const;
    /** Draw the half-finished SR2 rig inside the cradle (during robot metallic PBR pass). */
    void drawRig() const;
    /** Draw additive scanner beams / status beacon inside the factory bay. */
    void drawEffects(float timeSec) const;
    /** Draw 2D CRT Assembly Terminal or Ally Command Menu overlay when open. */
    void drawUi(const Inventory& inventory, const AIRobot* liveAlly) const;

    /** Save / load persistence. */
    [[nodiscard]] SavedAllyFactoryState captureState(const AIRobot* liveAlly) const;
    void applyState(const SavedAllyFactoryState& state);

    /** Read-only access to the docked display rig (smoke tests/diagnostics). */
    [[nodiscard]] const RobotRig& displayRig() const { return displayRig_; }

private:
    struct TerminalLayout {
        Rectangle panel{};
        Rectangle schematic{};
        Rectangle slots[kSlotCount]{};
        Rectangle powerUpBtn{};
        Rectangle closeBtn{};
        Rectangle warnModal{};
        Rectangle warnProceedBtn{};
        Rectangle warnCancelBtn{};
    };

    struct AllyMenuLayout {
        Rectangle panel{};
        Rectangle followBtn{};
        Rectangle sentryBtn{};
        Rectangle returnBtn{};
        Rectangle closeBtn{};
    };

    [[nodiscard]] TerminalLayout computeTerminalLayout() const;
    [[nodiscard]] AllyMenuLayout computeAllyMenuLayout() const;
    [[nodiscard]] int hitTestSlot(const TerminalLayout& lay, Vector2 mouse) const;
    void syncDisplayRig();
    void drawTerminalSchematic(const Rectangle& area) const;
    void drawTerminalSlotCard(const Rectangle& r, Slot slot, bool hovered,
                              bool dragValid, bool dragInvalid) const;

    bool enabled_ = false;
    Vector3 factoryPos_{136.0f, -24.0f, 128.0f};
    float factoryYaw_ = -PI * 0.5f;  // facing -X out through East side-room archway
    std::array<ItemId, kSlotCount> slots_{};

    bool poweredUp_ = false;
    AllyCommandMode mode_ = AllyCommandMode::Docked;
    bool sparePartsTaken_ = false;
    std::vector<ItemId> sparePartsRemaining_;

    bool terminalOpen_ = false;
    bool warningOpen_ = false;
    bool allyMenuOpen_ = false;
    std::string terminalStatus_;
    bool terminalStatusError_ = false;

    // Drag-and-drop state inside Assembly Terminal.
    bool draggingFromInv_ = false;
    int dragInvIdx_ = -1;
    ItemId dragItem_ = ItemId::None;

    RobotRig displayRig_;
};
