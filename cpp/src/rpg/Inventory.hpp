/**
 * Inventory — weight- and slot-limited RPG cargo system for the player mech.
 *
 * Rules:
 *   - 10 inventory slots (kSlotCount = 10)
 *   - 10.0 ton total maximum weight (kMaxWeightTons = 10.0f)
 *   - Scrap metal stacks into a single slot up to 1.0 ton (kScrapMaxStackTons)
 *   - Pressing I toggles the 2D right-hand-side inventory overlay.
 */

#pragma once

#include <array>
#include <string>

#include "common.hpp"

enum class ItemId {
    None = 0,
    ScrapMetal,
    LaserPistol,
    LaserRifle,
    ShoulderRocketPod,
    ShoulderMissilePod,
    Steel,
    LaserPistolMk2,
    LaserRifleMk2,
    ShoulderRocketPodMk2,
    PartHead,
    PartTorso,
    PartArm,
    PartLeg,
    PartReactor,
    PartJumpJets,
    PartDashSR2,
    PartDashSR1,
    // Tier 2 Weapons (+20%) & SR2/Internal Mech Parts (+30% over Tier 1).
    LaserPistolT2,
    LaserRifleT2,
    ShoulderRocketPodT2,
    ShoulderMissilePodT2,
    PartHeadT2,
    PartTorsoT2,
    PartArmT2,
    PartLegT2,
    PartReactorT2,
    PartJumpJetsT2,
    PartDashSR2T2,
    PartDashSR1T2,
    // Dedicated SR1 Recon Tier 1 & Tier 2 (+30% over SR1 Tier 1) Mech Parts.
    PartHeadSR1,
    PartTorsoSR1,
    PartArmSR1,
    PartLegSR1,
    PartJumpJetsSR1,
    PartHeadSR1T2,
    PartTorsoSR1T2,
    PartArmSR1T2,
    PartLegSR1T2,
    PartJumpJetsSR1T2,
};

struct ItemDef {
    const char* name = "";
    const char* shortLabel = "";
    float maxStackTons = 1.0f;
    float unitWeightTons = 1.0f;
    int slotCost = 1;           // number of inventory slots occupied (e.g. 4=arm/reactor, 5=leg)
    bool isWeapon = false;
    bool isMechPart = false;
    bool twoHanded = false;
    bool shoulderWeapon = false;
    float weaponEnergyUse = 0.0f;
    float weaponDamage = 0.0f;
    float weaponRange = 0.0f;
    Color accent{};
    int tier = 1;               // 0 = raw material, 1 = Basic (Tier 1), 2 = Tier 2 (+20% all stats)
};

struct InventorySlot {
    ItemId id = ItemId::None;
    float weightTons = 0.0f;
    /** For multi-slot items (slotCost > 1), points to the primary slot holding the weight.
     *  Continuation slots carry `id`, `weightTons == 0.0f`, and `headSlot == primaryIndex`. */
    int headSlot = -1;

    [[nodiscard]] bool isContinuation() const {
        return id != ItemId::None && headSlot >= 0 && weightTons <= 1e-4f;
    }

    [[nodiscard]] bool empty() const {
        return id == ItemId::None || (headSlot < 0 && weightTons <= 1e-4f);
    }
};

class Inventory {
public:
    static constexpr int kSlotCount = 10;
    static constexpr float kMaxWeightTons = 10.0f;
    static constexpr float kScrapMaxStackTons = 1.0f;
    /** Scrap recovered from examining a fallen leg or flung arm of a torso-exploded robot (1 ton). */
    static constexpr float kTorsoExplosionScrapTons = 1.0f;
    /** Scrap recovered from examining the intact fallen body of a head-destroyed robot (1 ton). */
    static constexpr float kHeadKillScrapTons = 1.0f;
    /** Scrap recovered from the scattered metal of a destroyed building (1 ton). */
    static constexpr float kBuildingScrapTons = 1.0f;
    /** Scrap recovered when scrapping a weapon or part from the inventory dropdown menu. */
    static constexpr float kScrapItemYieldTons = 0.2f;
    /** Steel counts as double (2x) toward scrap metal repair costs. */
    static constexpr float kSteelScrapMultiplier = 2.0f;

    enum class ContextAction {
        None = 0,
        Consumed,
        Equip,
        Scrap,
    };

    struct ContextMenuLayout {
        Rectangle panel{};
        Rectangle equipBtn{};
        Rectangle scrapBtn{};
    };

    [[nodiscard]] static const ItemDef& itemDef(ItemId id);
    /** Equipment tier: 0 for materials, 1 for Basic Tier 1, 2 for Tier 2 (+20% stats). */
    [[nodiscard]] static int itemTier(ItemId id) { return itemDef(id).tier; }
    [[nodiscard]] static bool isTier2Item(ItemId id) { return itemDef(id).tier >= 2; }
    /** Map any Tier 1 weapon or mech part to its Tier 2 (+20%) equivalent (returns `id` if already T2 or material). */
    [[nodiscard]] static ItemId tier2Counterpart(ItemId id);
    /** True for any equippable/scrappable weapon or mech part (excludes raw ScrapMetal & Steel). */
    [[nodiscard]] static bool isActionableItem(ItemId id) {
        return id != ItemId::None && id != ItemId::ScrapMetal && id != ItemId::Steel;
    }

    /** Current combined weight across all slots (tons). */
    [[nodiscard]] float totalWeightTons() const;
    /** Free weight remaining under the 10-ton cap (tons). */
    [[nodiscard]] float remainingCapacityTons() const;
    /** Total weight of a specific item type currently carried. */
    [[nodiscard]] float totalWeightOf(ItemId id) const;
    /** Effective scrap-metal purchasing power: ScrapMetal (1x) + Steel (2x). */
    [[nodiscard]] float effectiveScrapValueTons() const {
        return totalWeightOf(ItemId::ScrapMetal) +
               kSteelScrapMultiplier * totalWeightOf(ItemId::Steel);
    }
    /**
     * Spend `scrapCostTons` worth of scrap value (using ScrapMetal at 1x first,
     * then Steel at 2x so 0.5t Steel pays 1.0t of scrap cost).
     * @returns actual scrap-equivalent value spent.
     */
    float spendScrapEquivalent(float scrapCostTons);
    /** Number of non-empty slots (0..10), counting every slot occupied by multi-slot parts. */
    [[nodiscard]] int usedSlotCount() const;
    [[nodiscard]] int freeSlotCount() const { return kSlotCount - usedSlotCount(); }
    [[nodiscard]] bool isFullFor(ItemId id) const;
    /** True when one full unit of `id` (respecting both weight AND multi-slot cost) fits. */
    [[nodiscard]] bool canFitItem(ItemId id) const;
    /** Resolve any continuation slot index back to its primary (head) slot index. */
    [[nodiscard]] int resolveHeadSlot(int index) const;

    /**
     * Add up to `weightTons` of `id`, stacking into existing partial slots
     * (up to each item's maxStackTons, e.g. 1.0t for Scrap Metal) before
     * claiming empty slots, never exceeding kMaxWeightTons or kSlotCount.
     * @returns the actual weight (tons) added (0 if full).
     */
    float addItem(ItemId id, float weightTons);

    /**
     * Remove up to `weightTons` of `id`, draining partial stacks first so full
     * 1.0t stacks remain consolidated and emptying depleted slots cleanly.
     * @returns the actual weight (tons) removed.
     */
    float removeItem(ItemId id, float weightTons);

    void clear();

    /** Clear a slot (and every linked continuation slot if it holds a multi-slot item). */
    void clearSlot(int index);

    /**
     * Destroy the weapon/part in `index` (freeing all of its occupied slots) and
     * add kScrapItemYieldTons (0.2t) of Scrap Metal to the player's inventory.
     */
    bool scrapSlot(int index, std::string* messageOut = nullptr);

    /** Restore exact slot contents when loading a saved game. */
    void setSlot(int index, ItemId id, float weightTons, int headSlot = -1) {
        if (index < 0 || index >= kSlotCount) return;
        slots_[static_cast<size_t>(index)] = InventorySlot{id, weightTons, headSlot};
    }

    /** Screen-space layout helpers (used by MechLoadout drag-and-drop). */
    [[nodiscard]] Rectangle overlayPanelRect() const;
    [[nodiscard]] Rectangle overlaySlotRect(int index) const;
    [[nodiscard]] int hitTestSlot(Vector2 mousePos) const;

    /** Right-click dropdown item context menu (Equip / Scrap +0.2t). */
    bool openContextMenu(int slotIndex, Vector2 anchor);
    void closeContextMenu() {
        contextOpen_ = false;
        contextSlot_ = -1;
    }
    [[nodiscard]] bool isContextMenuOpen() const { return open_ && contextOpen_; }
    [[nodiscard]] int contextMenuSlot() const { return contextSlot_; }
    [[nodiscard]] ContextMenuLayout computeContextMenuLayout() const;
    ContextAction handleContextMenuInput(int* outSlotIndex = nullptr);
    void drawContextMenu(const char* equipLabel = "EQUIP") const;

    [[nodiscard]] const std::array<InventorySlot, kSlotCount>& slots() const {
        return slots_;
    }

    /** Toggle / query the right-hand-side 2D inventory overlay (`I` key). */
    void toggleOpen() {
        open_ = !open_;
        if (!open_) closeContextMenu();
    }
    void setOpen(bool open) {
        open_ = open;
        if (!open_) closeContextMenu();
    }
    [[nodiscard]] bool isOpen() const { return open_; }

    /** Draw the 2D right-hand-side inventory overlay when open. */
    void drawOverlay() const;

private:
    std::array<InventorySlot, kSlotCount> slots_{};
    bool open_ = false;
    bool contextOpen_ = false;
    int contextSlot_ = -1;
    Vector2 contextAnchor_{};
};
