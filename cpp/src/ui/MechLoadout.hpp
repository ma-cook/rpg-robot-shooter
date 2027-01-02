/**
 * MechLoadout — [U] 2D mech configuration overlay with a live schematic image
 * of the player's robot, stock chassis/internal part slots, weapon hardpoints,
 * drag-and-drop weapon equipping from Inventory, and hover stat tooltips.
 */

#pragma once

#include <array>
#include <string>

#include "common.hpp"
#include "robot/RobotFactory.hpp"
#include "rpg/Inventory.hpp"
#include "rpg/SkillSystem.hpp"

class PlayerRobot;

class MechLoadout {
public:
    enum class Tab {
        Loadout = 0,
        Skills,
    };

    enum class Slot {
        Head = 0,
        Torso,
        LeftArm,
        RightArm,
        LeftLeg,
        RightLeg,
        Reactor,
        JumpJets,
        DashDrive,
        LeftShoulder,
        RightShoulder,
        LeftHand,
        RightHand,
        Count
    };

    MechLoadout() { resetToStock(); }
    ~MechLoadout();

    MechLoadout(const MechLoadout&) = delete;
    MechLoadout& operator=(const MechLoadout&) = delete;

    /** Reset all weapon hardpoints to the standard starting loadout for the chosen chassis. */
    void resetToStock(RobotClass chassis = RobotClass::Standard);

    /** Prewarm SR1/SR2 loadout portrait textures during match loading. */
    void prewarmResources() const { ensurePortraitTextures(); }
    [[nodiscard]] bool portraitsReady() const { return portraitsAttempted_; }

    /** Release process-wide cached loadout portrait textures once before CloseWindow(). */
    static void releaseProcessCache();

    /** Toggle / query the [U] Mech Loadout overlay (field mode: weapons only). */
    void setOpen(bool open);
    [[nodiscard]] bool isOpen() const { return open_; }
    /** Cancel any active item drag (e.g. when right-click context menu opens). */
    void cancelDrag() {
        dragSource_ = DragSource::None;
        dragItem_ = ItemId::None;
        dragInventoryIndex_ = -1;
    }

    /**
     * Open / close the Small Robot Factory Refit Terminal (entered by pressing [E]
     * at a Small Robot Factory). Only inside this terminal can chassis parts
     * (head, torso, arms, legs) and internal parts (reactor, jump jets, dash unit)
     * be installed, swapped, or removed — matching the Ally Small Robot Factory UX.
     */
    void openFactoryTerminal(const char* factoryTitle = "SMALL ROBOT FACTORY");
    void closeFactoryTerminal();
    [[nodiscard]] bool isFactoryTerminalOpen() const { return open_ && factoryTerminalMode_; }
    [[nodiscard]] bool isFactoryWarningOpen() const { return factoryWarningOpen_; }
    /** Validate core parts before closing the factory terminal (returns true if closed). */
    bool requestCloseFactoryTerminal(std::string* messageOut = nullptr);
    /** Confirm the missing-optional-parts warning modal and close the factory terminal. */
    bool confirmCloseFactoryTerminal();
    void cancelFactoryWarning() { factoryWarningOpen_ = false; }

    /** Core parts required for the player mech to power up and exit a Small Robot Factory. */
    [[nodiscard]] bool hasRequiredCoreParts() const;
    [[nodiscard]] std::string missingCorePartsSummary() const;
    /** Optional chassis/internal/weapon parts whose absence prompts a confirmation dialog. */
    [[nodiscard]] bool hasMissingOptionalParts() const;
    [[nodiscard]] std::string missingOptionalPartsSummary() const;

    /** Switch between the top-bar Loadout and Skills tabs. */
    void setActiveTab(Tab tab);
    [[nodiscard]] Tab activeTab() const { return activeTab_; }

    /** Equipped weapon, chassis, and internal part queries. */
    [[nodiscard]] ItemId leftHand() const { return leftHand_; }
    [[nodiscard]] ItemId rightHand() const { return rightHand_; }
    [[nodiscard]] ItemId leftShoulder() const { return leftShoulder_; }
    [[nodiscard]] ItemId rightShoulder() const { return rightShoulder_; }
    [[nodiscard]] ItemId dashUnit() const { return dashUnit_; }
    [[nodiscard]] ItemId partInSlot(Slot slot) const;
    [[nodiscard]] std::array<ItemId, 9> captureChassisAndInternalParts() const;
    void restoreChassisAndInternalParts(const std::array<ItemId, 9>& parts);

    [[nodiscard]] static bool isHeadPartItem(ItemId id) {
        return id == ItemId::PartHead || id == ItemId::PartHeadT2 ||
               id == ItemId::PartHeadSR1 || id == ItemId::PartHeadSR1T2;
    }
    [[nodiscard]] static bool isTorsoPartItem(ItemId id) {
        return id == ItemId::PartTorso || id == ItemId::PartTorsoT2 ||
               id == ItemId::PartTorsoSR1 || id == ItemId::PartTorsoSR1T2;
    }
    [[nodiscard]] static bool isArmPartItem(ItemId id) {
        return id == ItemId::PartArm || id == ItemId::PartArmT2 ||
               id == ItemId::PartArmSR1 || id == ItemId::PartArmSR1T2;
    }
    [[nodiscard]] static bool isLegPartItem(ItemId id) {
        return id == ItemId::PartLeg || id == ItemId::PartLegT2 ||
               id == ItemId::PartLegSR1 || id == ItemId::PartLegSR1T2;
    }
    [[nodiscard]] static bool isReactorPartItem(ItemId id) {
        return id == ItemId::PartReactor || id == ItemId::PartReactorT2;
    }
    [[nodiscard]] static bool isJumpJetsPartItem(ItemId id) {
        return id == ItemId::PartJumpJets || id == ItemId::PartJumpJetsT2 ||
               id == ItemId::PartJumpJetsSR1 || id == ItemId::PartJumpJetsSR1T2;
    }
    [[nodiscard]] static bool isDashPartItem(ItemId id) {
        return id == ItemId::PartDashSR2 || id == ItemId::PartDashSR1 ||
               id == ItemId::PartDashSR2T2 || id == ItemId::PartDashSR1T2;
    }
    [[nodiscard]] static DashPartSpec dashPartSpecForItem(ItemId id) {
        if (id == ItemId::PartDashSR1T2) return dashPartSpecSR1T2();
        if (id == ItemId::PartDashSR2T2) return dashPartSpecSR2T2();
        if (id == ItemId::PartDashSR1) return dashPartSpecSR1();
        if (id == ItemId::PartDashSR2) return dashPartSpecSR2();
        return dashPartSpecNone();
    }

    [[nodiscard]] static bool isPistolItem(ItemId id) {
        return id == ItemId::LaserPistol || id == ItemId::LaserPistolMk2 ||
               id == ItemId::LaserPistolT2;
    }
    [[nodiscard]] static bool isRifleItem(ItemId id) {
        return id == ItemId::LaserRifle || id == ItemId::LaserRifleMk2 ||
               id == ItemId::LaserRifleT2;
    }
    [[nodiscard]] static bool isRocketPodItem(ItemId id) {
        return id == ItemId::ShoulderRocketPod || id == ItemId::ShoulderRocketPodMk2 ||
               id == ItemId::ShoulderRocketPodT2;
    }
    [[nodiscard]] static bool isMissilePodItem(ItemId id) {
        return id == ItemId::ShoulderMissilePod || id == ItemId::ShoulderMissilePodT2;
    }

    [[nodiscard]] bool hasTwoHandedRifle() const {
        return isRifleItem(leftHand_) && isRifleItem(rightHand_);
    }
    [[nodiscard]] bool hasHandWeapon(bool rightSide) const {
        return (rightSide ? rightHand_ : leftHand_) != ItemId::None;
    }
    [[nodiscard]] bool hasShoulderRocket(bool rightSide) const {
        return isRocketPodItem(rightSide ? rightShoulder_ : leftShoulder_);
    }
    [[nodiscard]] bool hasMk2ShoulderRocket() const {
        return leftShoulder_ == ItemId::ShoulderRocketPodMk2 ||
               rightShoulder_ == ItemId::ShoulderRocketPodMk2;
    }
    [[nodiscard]] bool hasTier2ShoulderRocket() const {
        return leftShoulder_ == ItemId::ShoulderRocketPodT2 ||
               rightShoulder_ == ItemId::ShoulderRocketPodT2;
    }
    [[nodiscard]] float activeHandEnergyCost() const {
        if (hasTwoHandedRifle()) return Inventory::itemDef(leftHand_).weaponEnergyUse;
        float sum = 0.0f;
        int n = 0;
        if (rightHand_ != ItemId::None) { sum += Inventory::itemDef(rightHand_).weaponEnergyUse; ++n; }
        if (leftHand_ != ItemId::None) { sum += Inventory::itemDef(leftHand_).weaponEnergyUse; ++n; }
        return n > 0 ? (sum / static_cast<float>(n)) : kLaserCostPerBolt;
    }
    [[nodiscard]] bool hasShoulderMissile(bool rightSide) const {
        return isMissilePodItem(rightSide ? rightShoulder_ : leftShoulder_);
    }
    [[nodiscard]] bool hasAnyShoulderMissile() const {
        return isMissilePodItem(leftShoulder_) || isMissilePodItem(rightShoulder_);
    }
    [[nodiscard]] bool hasTier2ShoulderMissile() const {
        return leftShoulder_ == ItemId::ShoulderMissilePodT2 ||
               rightShoulder_ == ItemId::ShoulderMissilePodT2;
    }

    /** Restore equipped weapon IDs when loading a saved game. */
    void restoreWeapons(ItemId leftHand, ItemId rightHand,
                        ItemId leftShoulder, ItemId rightShoulder);
    /** Restore equipped Dash Unit item ID when loading a saved game. */
    void restoreDashUnit(ItemId dashUnit) {
        dashUnit_ = isDashPartItem(dashUnit) ? dashUnit : ItemId::None;
    }

    /** Push equipped hand and shoulder weapons onto the 3D PlayerRobot rig. */
    void syncToRobot(PlayerRobot& player) const;

    /** Pick the appropriate target loadout slot for an inventory weapon/part. */
    [[nodiscard]] Slot bestEquipSlotFor(ItemId item) const;
    /** Concise dropdown label describing the target slot (e.g. "EQUIP (BOTH HANDS)"). */
    [[nodiscard]] const char* equipActionLabelFor(ItemId item) const;
    /** Equip the item in `invSlotIdx` into its appropriate loadout slot and sync rig.
     *  Chassis/internal parts require `allowFactoryParts` (or active factory terminal). */
    bool equipBestSlotFromInventory(int invSlotIdx, Inventory& inventory,
                                    PlayerRobot& player,
                                    std::string* messageOut = nullptr,
                                    bool allowFactoryParts = false);

    /**
     * Programmatic equip/unequip operations (used by both mouse drag-and-drop
     * and automated smoke tests). Returns true if the loadout changed.
     * Chassis/internal parts require `allowFactoryParts` (or active factory terminal).
     */
    bool equipFromInventorySlot(int invSlotIdx, Slot targetSlot,
                                Inventory& inventory,
                                std::string* messageOut = nullptr,
                                bool allowFactoryParts = false,
                                PlayerRobot* player = nullptr);
    bool unequipToInventory(Slot sourceSlot, Inventory& inventory,
                            std::string* messageOut = nullptr,
                            bool allowFactoryParts = false,
                            PlayerRobot* player = nullptr);
    bool swapWeaponSlots(Slot fromSlot, Slot toSlot,
                         std::string* messageOut = nullptr);

    /** Handle mouse hover, tab switches, skill upgrades, and part/weapon drag-and-drop. */
    bool updateUi(PlayerRobot& player, Inventory& inventory,
                  std::string* messageOut = nullptr,
                  SkillSystem* skills = nullptr);

    /** Draw the [U] overlay or Small Robot Factory Refit Terminal when open. */
    void draw(const PlayerRobot& player, const Inventory& inventory,
              const SkillSystem* skills = nullptr) const;

    /** Smoke-test helper: force a specific slot to display its hover tooltip. */
    void setForcedHoverSlot(int slotIndex) { forcedHoverSlot_ = slotIndex; }

    [[nodiscard]] static bool isWeaponSlot(Slot slot);
    [[nodiscard]] static bool isChassisPartSlot(Slot slot);
    [[nodiscard]] static bool isInternalPartSlot(Slot slot);
    [[nodiscard]] static bool isFactoryOnlySlot(Slot slot);
    [[nodiscard]] static bool isEquippableSlot(Slot slot);
    [[nodiscard]] static bool isHandWeaponSlot(Slot slot);
    [[nodiscard]] static bool isShoulderWeaponSlot(Slot slot);
    [[nodiscard]] static bool weaponFitsSlot(ItemId item, Slot slot);
    [[nodiscard]] static bool itemFitsSlot(ItemId item, Slot slot);

private:
    enum class DragSource { None, InventorySlot, LoadoutSlot };

    struct Layout {
        Rectangle panel{};
        Rectangle loadoutTab{};
        Rectangle skillsTab{};
        Rectangle mechViewport{};
        Rectangle slots[static_cast<int>(Slot::Count)]{};
        Rectangle skillsBanner{};
        Rectangle skillRows[SkillSystem::kSkillCount]{};
        Rectangle skillPlusBtns[SkillSystem::kSkillCount]{};
        // Small Robot Factory CRT terminal buttons & missing-parts warning modal.
        Rectangle factoryExitBtn{};
        Rectangle factoryCloseBtn{};
        Rectangle warnModal{};
        Rectangle warnProceedBtn{};
        Rectangle warnCancelBtn{};
    };

    [[nodiscard]] Layout computeLayout() const;
    [[nodiscard]] int hitTestLoadoutSlot(const Layout& layout, Vector2 mouse) const;
    [[nodiscard]] ItemId weaponInSlot(Slot slot) const;
    void setWeaponInSlot(Slot slot, ItemId item);
    [[nodiscard]] bool canEditSlotNow(Slot slot, bool allowFactoryParts) const;
    static void applyInstalledPartVitals(Slot slot, PlayerRobot& player);

    void ensurePortraitTextures() const;
    void unloadPortraits();
    void drawMechSchematic(const Rectangle& area, const PlayerRobot& player) const;
    void drawFactorySchematic(const Rectangle& area, const PlayerRobot& player) const;
    void drawSlotCard(const Rectangle& r, Slot slot, const PlayerRobot& player,
                      const SkillSystem* skills, bool hovered, bool dragSource,
                      bool dragValidTarget, bool dragInvalidTarget) const;
    void drawSkillsView(const Layout& layout, const SkillSystem* skills,
                        Vector2 mouse) const;
    void drawTooltip(const PlayerRobot& player, const Inventory& inventory,
                     const SkillSystem* skills, const Layout& layout,
                     Vector2 mouse) const;

    bool open_ = false;
    bool factoryTerminalMode_ = false;
    bool factoryWarningOpen_ = false;
    std::string factoryTitle_ = "SMALL ROBOT FACTORY";
    std::string factoryStatus_;
    bool factoryStatusError_ = false;
    Tab activeTab_ = Tab::Loadout;
    ItemId headPart_ = ItemId::PartHead;
    ItemId torsoPart_ = ItemId::PartTorso;
    ItemId leftArmPart_ = ItemId::PartArm;
    ItemId rightArmPart_ = ItemId::PartArm;
    ItemId leftLegPart_ = ItemId::PartLeg;
    ItemId rightLegPart_ = ItemId::PartLeg;
    ItemId reactorPart_ = ItemId::PartReactor;
    ItemId jumpJetsPart_ = ItemId::PartJumpJets;
    ItemId leftHand_ = ItemId::LaserPistol;
    ItemId rightHand_ = ItemId::LaserPistol;
    ItemId leftShoulder_ = ItemId::ShoulderMissilePod;
    ItemId rightShoulder_ = ItemId::ShoulderRocketPod;
    ItemId dashUnit_ = ItemId::PartDashSR2;

    DragSource dragSource_ = DragSource::None;
    int dragInventoryIndex_ = -1;
    Slot dragLoadoutSlot_ = Slot::LeftHand;
    ItemId dragItem_ = ItemId::None;
    Vector2 dragMouse_{};
    int forcedHoverSlot_ = -1;
    mutable bool portraitsAttempted_ = false;
    mutable Texture2D sr1Portrait_{};
    mutable Texture2D sr2Portrait_{};
    mutable Texture2D sr1RiflePortrait_{};
    mutable Texture2D sr2RiflePortrait_{};
};
