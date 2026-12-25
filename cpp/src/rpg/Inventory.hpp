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

#include "common.hpp"

enum class ItemId {
    None = 0,
    ScrapMetal,
    LaserPistol,
    LaserRifle,
    ShoulderRocketPod,
};

struct ItemDef {
    const char* name = "";
    const char* shortLabel = "";
    float maxStackTons = 1.0f;
    float unitWeightTons = 1.0f;
    bool isWeapon = false;
    bool twoHanded = false;
    bool shoulderWeapon = false;
    float weaponEnergyUse = 0.0f;
    float weaponDamage = 0.0f;
    float weaponRange = 0.0f;
    Color accent{};
};

struct InventorySlot {
    ItemId id = ItemId::None;
    float weightTons = 0.0f;

    [[nodiscard]] bool empty() const {
        return id == ItemId::None || weightTons <= 1e-4f;
    }
};

class Inventory {
public:
    static constexpr int kSlotCount = 10;
    static constexpr float kMaxWeightTons = 10.0f;
    static constexpr float kScrapMaxStackTons = 1.0f;
    /** Scrap recovered from examining a fallen leg or flung arm of a torso-exploded robot. */
    static constexpr float kTorsoExplosionScrapTons = 0.2f;
    /** Scrap recovered from examining the intact fallen body of a head-destroyed robot. */
    static constexpr float kHeadKillScrapTons = 0.5f;
    /** Scrap recovered from the scattered metal of a destroyed building (1 ton). */
    static constexpr float kBuildingScrapTons = 1.0f;

    [[nodiscard]] static const ItemDef& itemDef(ItemId id);

    /** Current combined weight across all slots (tons). */
    [[nodiscard]] float totalWeightTons() const;
    /** Free weight remaining under the 10-ton cap (tons). */
    [[nodiscard]] float remainingCapacityTons() const;
    /** Total weight of a specific item type currently carried. */
    [[nodiscard]] float totalWeightOf(ItemId id) const;
    /** Number of non-empty slots (0..10). */
    [[nodiscard]] int usedSlotCount() const;
    [[nodiscard]] bool isFullFor(ItemId id) const;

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

    /** Clear a single slot (e.g. when dragging a weapon into a loadout slot). */
    void clearSlot(int index) {
        if (index < 0 || index >= kSlotCount) return;
        slots_[static_cast<size_t>(index)] = InventorySlot{};
    }

    /** Restore exact slot contents when loading a saved game. */
    void setSlot(int index, ItemId id, float weightTons) {
        if (index < 0 || index >= kSlotCount) return;
        slots_[static_cast<size_t>(index)] = InventorySlot{id, weightTons};
    }

    /** Screen-space layout helpers (used by MechLoadout drag-and-drop). */
    [[nodiscard]] Rectangle overlayPanelRect() const;
    [[nodiscard]] Rectangle overlaySlotRect(int index) const;
    [[nodiscard]] int hitTestSlot(Vector2 mousePos) const;

    [[nodiscard]] const std::array<InventorySlot, kSlotCount>& slots() const {
        return slots_;
    }

    /** Toggle / query the right-hand-side 2D inventory overlay (`I` key). */
    void toggleOpen() { open_ = !open_; }
    void setOpen(bool open) { open_ = open; }
    [[nodiscard]] bool isOpen() const { return open_; }

    /** Draw the 2D right-hand-side inventory overlay when open. */
    void drawOverlay() const;

private:
    std::array<InventorySlot, kSlotCount> slots_{};
    bool open_ = false;
};
