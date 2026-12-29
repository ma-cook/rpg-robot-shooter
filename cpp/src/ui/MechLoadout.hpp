/**
 * MechLoadout — [U] 2D mech configuration overlay with a live schematic image
 * of the player's robot, stock chassis/internal part slots, weapon hardpoints,
 * drag-and-drop weapon equipping from Inventory, and hover stat tooltips.
 */

#pragma once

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

    /** Toggle / query the [U] Mech Loadout overlay. */
    void setOpen(bool open);
    [[nodiscard]] bool isOpen() const { return open_; }

    /** Switch between the top-bar Loadout and Skills tabs. */
    void setActiveTab(Tab tab);
    [[nodiscard]] Tab activeTab() const { return activeTab_; }

    /** Equipped weapon queries. */
    [[nodiscard]] ItemId leftHand() const { return leftHand_; }
    [[nodiscard]] ItemId rightHand() const { return rightHand_; }
    [[nodiscard]] ItemId leftShoulder() const { return leftShoulder_; }
    [[nodiscard]] ItemId rightShoulder() const { return rightShoulder_; }

    [[nodiscard]] static bool isPistolItem(ItemId id) {
        return id == ItemId::LaserPistol || id == ItemId::LaserPistolMk2;
    }
    [[nodiscard]] static bool isRifleItem(ItemId id) {
        return id == ItemId::LaserRifle || id == ItemId::LaserRifleMk2;
    }
    [[nodiscard]] static bool isRocketPodItem(ItemId id) {
        return id == ItemId::ShoulderRocketPod || id == ItemId::ShoulderRocketPodMk2;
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
    [[nodiscard]] float activeHandEnergyCost() const {
        if (hasTwoHandedRifle()) return Inventory::itemDef(leftHand_).weaponEnergyUse;
        float sum = 0.0f;
        int n = 0;
        if (rightHand_ != ItemId::None) { sum += Inventory::itemDef(rightHand_).weaponEnergyUse; ++n; }
        if (leftHand_ != ItemId::None) { sum += Inventory::itemDef(leftHand_).weaponEnergyUse; ++n; }
        return n > 0 ? (sum / static_cast<float>(n)) : kLaserCostPerBolt;
    }
    [[nodiscard]] bool hasShoulderMissile(bool rightSide) const {
        return (rightSide ? rightShoulder_ : leftShoulder_) == ItemId::ShoulderMissilePod;
    }
    [[nodiscard]] bool hasAnyShoulderMissile() const {
        return leftShoulder_ == ItemId::ShoulderMissilePod ||
               rightShoulder_ == ItemId::ShoulderMissilePod;
    }

    /** Restore equipped weapon IDs when loading a saved game. */
    void restoreWeapons(ItemId leftHand, ItemId rightHand,
                        ItemId leftShoulder, ItemId rightShoulder);

    /** Push equipped hand and shoulder weapons onto the 3D PlayerRobot rig. */
    void syncToRobot(PlayerRobot& player) const;

    /** Pick the appropriate target loadout slot for an inventory weapon/part. */
    [[nodiscard]] Slot bestEquipSlotFor(ItemId item) const;
    /** Concise dropdown label describing the target slot (e.g. "EQUIP (BOTH HANDS)"). */
    [[nodiscard]] const char* equipActionLabelFor(ItemId item) const;
    /** Equip the item in `invSlotIdx` into its appropriate loadout slot and sync rig. */
    bool equipBestSlotFromInventory(int invSlotIdx, Inventory& inventory,
                                    PlayerRobot& player,
                                    std::string* messageOut = nullptr);

    /**
     * Programmatic equip/unequip operations (used by both mouse drag-and-drop
     * and automated smoke tests). Returns true if the loadout changed.
     */
    bool equipFromInventorySlot(int invSlotIdx, Slot targetSlot,
                                Inventory& inventory,
                                std::string* messageOut = nullptr);
    bool unequipToInventory(Slot sourceSlot, Inventory& inventory,
                            std::string* messageOut = nullptr);
    bool swapWeaponSlots(Slot fromSlot, Slot toSlot,
                         std::string* messageOut = nullptr);

    /** Handle mouse hover, tab switches, skill upgrades, and weapon drag-and-drop. */
    bool updateUi(PlayerRobot& player, Inventory& inventory,
                  std::string* messageOut = nullptr,
                  SkillSystem* skills = nullptr);

    /** Draw the [U] overlay (Loadout / Skills tabs, schematic/slots or skills list). */
    void draw(const PlayerRobot& player, const Inventory& inventory,
              const SkillSystem* skills = nullptr) const;

    /** Smoke-test helper: force a specific slot to display its hover tooltip. */
    void setForcedHoverSlot(int slotIndex) { forcedHoverSlot_ = slotIndex; }

    [[nodiscard]] static bool isWeaponSlot(Slot slot);
    [[nodiscard]] static bool isHandWeaponSlot(Slot slot);
    [[nodiscard]] static bool isShoulderWeaponSlot(Slot slot);
    [[nodiscard]] static bool weaponFitsSlot(ItemId item, Slot slot);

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
    };

    [[nodiscard]] Layout computeLayout() const;
    [[nodiscard]] int hitTestLoadoutSlot(const Layout& layout, Vector2 mouse) const;
    [[nodiscard]] ItemId weaponInSlot(Slot slot) const;
    void setWeaponInSlot(Slot slot, ItemId item);

    void ensurePortraitTextures() const;
    void unloadPortraits();
    void drawMechSchematic(const Rectangle& area, const PlayerRobot& player) const;
    void drawSlotCard(const Rectangle& r, Slot slot, const PlayerRobot& player,
                      const SkillSystem* skills, bool hovered, bool dragSource,
                      bool dragValidTarget, bool dragInvalidTarget) const;
    void drawSkillsView(const Layout& layout, const SkillSystem* skills,
                        Vector2 mouse) const;
    void drawTooltip(const PlayerRobot& player, const Inventory& inventory,
                     const SkillSystem* skills, const Layout& layout,
                     Vector2 mouse) const;

    bool open_ = false;
    Tab activeTab_ = Tab::Loadout;
    ItemId leftHand_ = ItemId::LaserPistol;
    ItemId rightHand_ = ItemId::LaserPistol;
    ItemId leftShoulder_ = ItemId::ShoulderMissilePod;
    ItemId rightShoulder_ = ItemId::ShoulderRocketPod;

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
