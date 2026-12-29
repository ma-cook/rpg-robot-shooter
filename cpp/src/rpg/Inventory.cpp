#include "rpg/Inventory.hpp"

#include "core/Input.hpp"

#include <algorithm>
#include <cmath>

#include "ui/ScrapIcon.hpp"

namespace {
constexpr Color kOverlayBg{11, 15, 22, 232};
constexpr Color kOverlayBorder{140, 235, 255, 165};
constexpr Color kHeaderBg{18, 25, 36, 240};
constexpr Color kTitleText{150, 235, 255, 245};
constexpr Color kBodyText{230, 237, 243, 235};
constexpr Color kMutedText{160, 175, 192, 195};
constexpr Color kSlotBg{18, 23, 33, 215};
constexpr Color kSlotFilledBg{28, 36, 48, 235};
constexpr Color kSlotBorder{140, 235, 255, 72};
constexpr Color kSlotFilledBorder{232, 172, 86, 195};
constexpr Color kTrackBg{8, 11, 16, 200};
constexpr Color kWeightOk{100, 220, 175, 240};
constexpr Color kWeightWarn{245, 180, 65, 240};
constexpr Color kWeightFull{245, 85, 80, 245};
constexpr Color kScrapColor{226, 168, 84, 255};

constexpr float kEpsilon = 1e-4f;
}  // namespace

const ItemDef& Inventory::itemDef(ItemId id) {
    static const ItemDef kEmptyDef{"Empty", "", 1.0f, 0.0f, false, false, false, false, 0.0f, 0.0f, 0.0f, kMutedText};
    static const ItemDef kScrapDef{"Scrap Metal", "SCRAP", kScrapMaxStackTons, 1.0f, false, false, false, false, 0.0f, 0.0f, 0.0f, kScrapColor};
    static const ItemDef kPistolDef{"Laser Pistol", "PISTOL", 0.4f, 0.4f, true, false, false, false, 2.0f, 5.0f, 200.0f, Color{102, 218, 255, 255}};
    static const ItemDef kRifleDef{"Laser Rifle", "RIFLE", 0.8f, 0.8f, true, false, true, false, 2.0f, 8.0f, 350.0f, Color{255, 162, 68, 255}};
    static const ItemDef kRocketDef{"Rocket Pod", "ROCKET", 1.0f, 1.0f, true, false, false, true, 0.0f, 30.0f, 75.0f, Color{248, 112, 64, 255}};
    static const ItemDef kMissileDef{"Missile Pod", "MISSILE", 1.0f, 1.0f, true, false, false, true, 0.0f, 18.0f, 500.0f, Color{255, 74, 92, 255}};
    static const ItemDef kSteelDef{"Steel", "STEEL (2X)", 1.0f, 1.0f, false, false, false, false, 0.0f, 0.0f, 0.0f, Color{176, 212, 242, 255}};
    static const ItemDef kPistolMk2Def{"Mk-II Pulse Pistol", "PISTOL II", 0.4f, 0.4f, true, false, false, false, 1.8f, 6.5f, 240.0f, Color{84, 245, 224, 255}};
    static const ItemDef kRifleMk2Def{"Mk-II Rail Rifle", "RIFLE II", 0.8f, 0.8f, true, false, true, false, 1.8f, 10.5f, 420.0f, Color{255, 214, 86, 255}};
    static const ItemDef kRocketMk2Def{"Mk-II Siege Rocket", "ROCKET II", 1.0f, 1.0f, true, false, false, true, 0.0f, 40.0f, 105.0f, Color{255, 168, 54, 255}};
    static const ItemDef kPartHeadDef{"SR2 Head Unit", "HEAD", 0.4f, 0.4f, false, true, false, false, 0.0f, 38.0f, 0.0f, Color{110, 232, 185, 255}};
    static const ItemDef kPartTorsoDef{"SR2 Torso Core", "TORSO", 0.8f, 0.8f, false, true, false, false, 0.0f, 125.0f, 0.0f, Color{110, 232, 185, 255}};
    static const ItemDef kPartArmDef{"SR2 Servo Arm", "ARM", 0.5f, 0.5f, false, true, false, false, 0.0f, 50.0f, 0.0f, Color{110, 232, 185, 255}};
    static const ItemDef kPartLegDef{"SR2 Stride Leg", "LEG", 0.6f, 0.6f, false, true, false, false, 0.0f, 63.0f, 0.0f, Color{110, 232, 185, 255}};
    static const ItemDef kPartReactorDef{"Mk-I Fusion Reactor", "REACTOR", 0.8f, 0.8f, false, true, false, false, 50.0f, 7.0f, 0.0f, Color{116, 218, 255, 255}};
    static const ItemDef kPartJumpJetsDef{"SR2 Jump Jets", "JUMP JETS", 0.5f, 0.5f, false, true, false, false, 5.0f, 34.0f, 0.0f, Color{255, 188, 76, 255}};
    switch (id) {
        case ItemId::ScrapMetal:           return kScrapDef;
        case ItemId::LaserPistol:          return kPistolDef;
        case ItemId::LaserRifle:           return kRifleDef;
        case ItemId::ShoulderRocketPod:    return kRocketDef;
        case ItemId::ShoulderMissilePod:   return kMissileDef;
        case ItemId::Steel:                return kSteelDef;
        case ItemId::LaserPistolMk2:       return kPistolMk2Def;
        case ItemId::LaserRifleMk2:        return kRifleMk2Def;
        case ItemId::ShoulderRocketPodMk2: return kRocketMk2Def;
        case ItemId::PartHead:             return kPartHeadDef;
        case ItemId::PartTorso:            return kPartTorsoDef;
        case ItemId::PartArm:              return kPartArmDef;
        case ItemId::PartLeg:              return kPartLegDef;
        case ItemId::PartReactor:          return kPartReactorDef;
        case ItemId::PartJumpJets:         return kPartJumpJetsDef;
        case ItemId::None: break;
    }
    return kEmptyDef;
}

float Inventory::totalWeightTons() const {
    float total = 0.0f;
    for (const InventorySlot& slot : slots_) {
        if (!slot.empty()) total += slot.weightTons;
    }
    return total;
}

float Inventory::remainingCapacityTons() const {
    return std::max(0.0f, kMaxWeightTons - totalWeightTons());
}

float Inventory::totalWeightOf(ItemId id) const {
    if (id == ItemId::None) return 0.0f;
    float total = 0.0f;
    for (const InventorySlot& slot : slots_) {
        if (slot.id == id && !slot.empty()) total += slot.weightTons;
    }
    return total;
}

float Inventory::spendScrapEquivalent(float scrapCostTons) {
    if (scrapCostTons <= kEpsilon) return 0.0f;
    float paid = removeItem(ItemId::ScrapMetal, scrapCostTons);
    const float remaining = scrapCostTons - paid;
    if (remaining > kEpsilon) {
        const float steelNeeded = remaining / kSteelScrapMultiplier;
        const float steelSpent = removeItem(ItemId::Steel, steelNeeded);
        paid += steelSpent * kSteelScrapMultiplier;
    }
    return paid;
}

int Inventory::usedSlotCount() const {
    int used = 0;
    for (const InventorySlot& slot : slots_) {
        if (!slot.empty()) ++used;
    }
    return used;
}

bool Inventory::isFullFor(ItemId id) const {
    if (id == ItemId::None) return true;
    if (remainingCapacityTons() <= kEpsilon) return true;
    const float maxStack = itemDef(id).maxStackTons;
    for (const InventorySlot& slot : slots_) {
        if (slot.empty()) return false;
        if (slot.id == id && slot.weightTons < maxStack - kEpsilon) return false;
    }
    return true;
}

float Inventory::addItem(ItemId id, float weightTons) {
    if (id == ItemId::None || weightTons <= kEpsilon) return 0.0f;
    const float freeWeight = remainingCapacityTons();
    float toAdd = std::min(weightTons, freeWeight);
    if (toAdd <= kEpsilon) return 0.0f;

    const float maxStack = std::max(0.05f, itemDef(id).maxStackTons);
    float added = 0.0f;

    // Pass 1: top up existing partial stacks of the same item up to maxStackTons.
    for (InventorySlot& slot : slots_) {
        if (toAdd <= kEpsilon) break;
        if (slot.id != id || slot.empty()) continue;
        const float space = std::max(0.0f, maxStack - slot.weightTons);
        if (space <= kEpsilon) continue;
        const float take = std::min(toAdd, space);
        slot.weightTons += take;
        if (std::fabs(slot.weightTons - maxStack) < 1e-3f) slot.weightTons = maxStack;
        toAdd -= take;
        added += take;
    }

    // Pass 2: claim empty slots up to maxStackTons each.
    for (InventorySlot& slot : slots_) {
        if (toAdd <= kEpsilon) break;
        if (!slot.empty()) continue;
        const float take = std::min(toAdd, maxStack);
        slot.id = id;
        slot.weightTons = take;
        if (std::fabs(slot.weightTons - maxStack) < 1e-3f) slot.weightTons = maxStack;
        toAdd -= take;
        added += take;
    }

    return added;
}

float Inventory::removeItem(ItemId id, float weightTons) {
    if (id == ItemId::None || weightTons <= kEpsilon) return 0.0f;
    float toRemove = weightTons;
    float removed = 0.0f;

    const float maxStack = std::max(0.05f, itemDef(id).maxStackTons);

    // Pass 1: drain partial stacks first (back-to-front) to keep full stacks tidy.
    for (int i = kSlotCount - 1; i >= 0 && toRemove > kEpsilon; --i) {
        InventorySlot& slot = slots_[static_cast<size_t>(i)];
        if (slot.id != id || slot.empty()) continue;
        if (slot.weightTons >= maxStack - kEpsilon) continue;
        const float take = std::min(toRemove, slot.weightTons);
        slot.weightTons -= take;
        toRemove -= take;
        removed += take;
        if (slot.weightTons <= 1e-3f) {
            slot = InventorySlot{};
        }
    }

    // Pass 2: drain full stacks (back-to-front).
    for (int i = kSlotCount - 1; i >= 0 && toRemove > kEpsilon; --i) {
        InventorySlot& slot = slots_[static_cast<size_t>(i)];
        if (slot.id != id || slot.empty()) continue;
        const float take = std::min(toRemove, slot.weightTons);
        slot.weightTons -= take;
        toRemove -= take;
        removed += take;
        if (slot.weightTons <= 1e-3f) {
            slot = InventorySlot{};
        }
    }

    return removed;
}

void Inventory::clear() {
    for (InventorySlot& slot : slots_) {
        slot = InventorySlot{};
    }
    closeContextMenu();
}

bool Inventory::scrapSlot(int index, std::string* messageOut) {
    if (index < 0 || index >= kSlotCount) return false;
    const InventorySlot src = slots_[static_cast<size_t>(index)];
    if (src.empty() || !isActionableItem(src.id)) return false;

    const char* itemName = itemDef(src.id).name;
    // Destroy the item first so its freed slot & weight guarantee space for the
    // +0.2t of Scrap Metal even if the cargo bay was completely full.
    slots_[static_cast<size_t>(index)] = InventorySlot{};
    if (contextOpen_ && contextSlot_ == index) closeContextMenu();

    const float added = addItem(ItemId::ScrapMetal, kScrapItemYieldTons);
    if (messageOut != nullptr) {
        *messageOut = TextFormat("SCRAPPED %s (+%.1ft SCRAP)", itemName, added);
    }
    return true;
}

bool Inventory::openContextMenu(int slotIndex, Vector2 anchor) {
    if (!open_ || slotIndex < 0 || slotIndex >= kSlotCount) return false;
    const InventorySlot& slot = slots_[static_cast<size_t>(slotIndex)];
    if (slot.empty() || !isActionableItem(slot.id)) {
        closeContextMenu();
        return false;
    }
    contextOpen_ = true;
    contextSlot_ = slotIndex;
    contextAnchor_ = anchor;
    return true;
}

Inventory::ContextMenuLayout Inventory::computeContextMenuLayout() const {
    ContextMenuLayout lay{};
    constexpr float kMenuW = 216.0f;
    constexpr float kHeaderH = 26.0f;
    constexpr float kBtnH = 30.0f;
    constexpr float kPad = 8.0f;
    constexpr float kGap = 6.0f;
    const float menuH = kHeaderH + kPad + kBtnH * 2.0f + kGap + kPad;

    const float sw = static_cast<float>(std::max(1, GetScreenWidth()));
    const float sh = static_cast<float>(std::max(1, GetScreenHeight()));
    float x = contextAnchor_.x;
    float y = contextAnchor_.y;
    // If opening near the right edge (inventory sits on right side), shift left
    // of the cursor so the entire dropdown stays comfortably on screen.
    if (x + kMenuW > sw - 10.0f) {
        x = std::max(10.0f, contextAnchor_.x - kMenuW);
    }
    if (y + menuH > sh - 10.0f) {
        y = std::max(10.0f, sh - 10.0f - menuH);
    }
    lay.panel = Rectangle{x, y, kMenuW, menuH};
    lay.equipBtn = Rectangle{x + kPad, y + kHeaderH + kPad * 0.7f,
                             kMenuW - kPad * 2.0f, kBtnH};
    lay.scrapBtn = Rectangle{x + kPad, lay.equipBtn.y + kBtnH + kGap,
                             kMenuW - kPad * 2.0f, kBtnH};
    return lay;
}

Inventory::ContextAction Inventory::handleContextMenuInput(int* outSlotIndex) {
    if (!open_) {
        closeContextMenu();
        return ContextAction::None;
    }
    // Auto-close if the referenced slot was emptied or changed externally.
    if (contextOpen_) {
        if (contextSlot_ < 0 || contextSlot_ >= kSlotCount ||
            slots_[static_cast<size_t>(contextSlot_)].empty() ||
            !isActionableItem(slots_[static_cast<size_t>(contextSlot_)].id)) {
            closeContextMenu();
        }
    }

    const Vector2 mouse = GetMousePosition();

    // Right-click (or Xbox X) on any weapon or part slot opens the dropdown.
    if (InputManager::uiSecondaryPressed()) {
        const int hit = hitTestSlot(mouse);
        if (hit >= 0) {
            const InventorySlot& slot = slots_[static_cast<size_t>(hit)];
            if (!slot.empty() && isActionableItem(slot.id)) {
                openContextMenu(hit, mouse);
                if (outSlotIndex != nullptr) *outSlotIndex = hit;
                return ContextAction::Consumed;
            }
        }
        if (contextOpen_) {
            closeContextMenu();
            return ContextAction::Consumed;
        }
        return ContextAction::None;
    }

    // Left-click (or Xbox A) while dropdown is open: trigger Equip / Scrap or dismiss.
    if (contextOpen_ && InputManager::uiConfirmPressed()) {
        const ContextMenuLayout lay = computeContextMenuLayout();
        const int targetSlot = contextSlot_;
        if (CheckCollisionPointRec(mouse, lay.equipBtn)) {
            closeContextMenu();
            if (outSlotIndex != nullptr) *outSlotIndex = targetSlot;
            return ContextAction::Equip;
        }
        if (CheckCollisionPointRec(mouse, lay.scrapBtn)) {
            closeContextMenu();
            if (outSlotIndex != nullptr) *outSlotIndex = targetSlot;
            return ContextAction::Scrap;
        }
        closeContextMenu();
        return ContextAction::Consumed;
    }

    return ContextAction::None;
}

void Inventory::drawContextMenu(const char* equipLabel) const {
    if (!open_ || !contextOpen_) return;
    if (contextSlot_ < 0 || contextSlot_ >= kSlotCount) return;
    const InventorySlot& slot = slots_[static_cast<size_t>(contextSlot_)];
    if (slot.empty() || !isActionableItem(slot.id)) return;

    const ItemDef& def = itemDef(slot.id);
    const ContextMenuLayout lay = computeContextMenuLayout();
    const Vector2 mouse = GetMousePosition();
    const bool hoverEquip = CheckCollisionPointRec(mouse, lay.equipBtn);
    const bool hoverScrap = CheckCollisionPointRec(mouse, lay.scrapBtn);

    // Subtle drop shadow + sleek sci-fi frame.
    DrawRectangleRec(Rectangle{lay.panel.x + 3.0f, lay.panel.y + 4.0f,
                               lay.panel.width, lay.panel.height},
                     Color{0, 0, 0, 145});
    DrawRectangleRec(lay.panel, Color{12, 18, 28, 248});
    DrawRectangleLinesEx(lay.panel, 1.5f, Color{110, 210, 255, 225});

    // Item header bar.
    DrawRectangleRec(Rectangle{lay.panel.x + 1.0f, lay.panel.y + 1.0f,
                               lay.panel.width - 2.0f, 24.0f},
                     Color{20, 30, 44, 248});
    DrawLineEx(Vector2{lay.panel.x, lay.panel.y + 25.0f},
               Vector2{lay.panel.x + lay.panel.width, lay.panel.y + 25.0f},
               1.0f, Color{90, 175, 225, 110});
    DrawText(def.name, static_cast<int>(lay.panel.x + 10.0f),
             static_cast<int>(lay.panel.y + 7.0f), 12, def.accent);

    // 1. EQUIP button.
    DrawRectangleRec(lay.equipBtn,
                     hoverEquip ? Color{36, 78, 112, 245} : Color{22, 36, 52, 235});
    DrawRectangleLinesEx(lay.equipBtn, 1.2f,
                         hoverEquip ? Color{102, 242, 178, 255}
                                    : Color{88, 178, 235, 180});
    const char* eqText = (equipLabel != nullptr && equipLabel[0] != '\0') ? equipLabel : "EQUIP";
    DrawText(eqText, static_cast<int>(lay.equipBtn.x + 10.0f),
             static_cast<int>(lay.equipBtn.y + 9.0f), 12,
             hoverEquip ? Color{185, 255, 220, 255} : kBodyText);

    // 2. SCRAP (+0.2t) button with procedural scrap icon.
    DrawRectangleRec(lay.scrapBtn,
                     hoverScrap ? Color{96, 44, 34, 245} : Color{42, 24, 24, 235});
    DrawRectangleLinesEx(lay.scrapBtn, 1.2f,
                         hoverScrap ? Color{255, 168, 92, 255}
                                    : Color{218, 112, 74, 185});
    ui::drawScrapMetalIcon(lay.scrapBtn.x + 8.0f, lay.scrapBtn.y + 5.0f, 20.0f);
    DrawText("SCRAP (+0.2t)", static_cast<int>(lay.scrapBtn.x + 34.0f),
             static_cast<int>(lay.scrapBtn.y + 9.0f), 12,
             hoverScrap ? Color{255, 220, 160, 255} : Color{242, 176, 118, 245});
}

Rectangle Inventory::overlayPanelRect() const {
    const float screenW = static_cast<float>(GetScreenWidth());
    const float screenH = static_cast<float>(GetScreenHeight());
    constexpr float kPanelW = 304.0f;
    constexpr float kMarginRight = 16.0f;
    constexpr float kHeaderH = 42.0f;
    constexpr float kWeightH = 44.0f;
    constexpr float kFooterH = 30.0f;
    constexpr float kPad = 12.0f;
    constexpr int kRows = 5;
    constexpr float kGap = 8.0f;
    constexpr float kSlotH = 54.0f;
    const float gridH = static_cast<float>(kRows) * kSlotH +
                        static_cast<float>(kRows - 1) * kGap;
    const float panelH = kHeaderH + kWeightH + gridH + kFooterH + kPad * 2.0f;
    const float panelX = screenW - kPanelW - kMarginRight;
    const float maxBottom = screenH - 236.0f;
    const float panelY = std::max(16.0f, std::min((screenH - panelH) * 0.5f, maxBottom - panelH));
    return Rectangle{panelX, panelY, kPanelW, panelH};
}

Rectangle Inventory::overlaySlotRect(int index) const {
    const Rectangle panel = overlayPanelRect();
    constexpr float kHeaderH = 42.0f;
    constexpr float kWeightH = 44.0f;
    constexpr float kPad = 12.0f;
    constexpr int kCols = 2;
    constexpr float kGap = 8.0f;
    constexpr float kSlotH = 54.0f;
    const float gridX = panel.x + kPad;
    const float gridY = panel.y + kHeaderH + kWeightH + 6.0f;
    const float slotW = (panel.width - kPad * 2.0f - kGap) / static_cast<float>(kCols);
    const int col = index % kCols;
    const int row = index / kCols;
    return Rectangle{gridX + static_cast<float>(col) * (slotW + kGap),
                     gridY + static_cast<float>(row) * (kSlotH + kGap), slotW, kSlotH};
}

int Inventory::hitTestSlot(Vector2 mousePos) const {
    if (!open_) return -1;
    for (int i = 0; i < kSlotCount; ++i) {
        if (CheckCollisionPointRec(mousePos, overlaySlotRect(i))) return i;
    }
    return -1;
}

void Inventory::drawOverlay() const {
    if (!open_) return;

    constexpr float kHeaderH = 42.0f;
    constexpr float kWeightH = 44.0f;
    constexpr float kFooterH = 30.0f;
    constexpr float kPad = 12.0f;
    constexpr float kSlotH = 54.0f;

    const Rectangle panel = overlayPanelRect();
    const float panelX = panel.x;
    const float panelY = panel.y;
    const float kPanelW = panel.width;
    const float panelH = panel.height;
    DrawRectangleRec(panel, kOverlayBg);
    DrawRectangleLinesEx(panel, 1.5f, kOverlayBorder);

    // Header band.
    const Rectangle header{panelX + 1.0f, panelY + 1.0f, kPanelW - 2.0f, kHeaderH};
    DrawRectangleRec(header, kHeaderBg);
    DrawLineEx(Vector2{panelX, panelY + kHeaderH},
               Vector2{panelX + kPanelW, panelY + kHeaderH}, 1.0f, kSlotBorder);
    DrawText("CARGO INVENTORY", static_cast<int>(panelX + kPad),
             static_cast<int>(panelY + 12.0f), 16, kTitleText);
    const char* keyHint = "[I] CLOSE";
    const int hintW = MeasureText(keyHint, 11);
    DrawText(keyHint, static_cast<int>(panelX + kPanelW - kPad - hintW),
             static_cast<int>(panelY + 15.0f), 11, kMutedText);

    // Total cargo weight bar (0.0 .. 10.0 tons).
    const float weightY = panelY + kHeaderH + 8.0f;
    const float totalW = totalWeightTons();
    const float weightFrac = std::clamp(totalW / kMaxWeightTons, 0.0f, 1.0f);
    const Color barColor = weightFrac >= 0.99f ? kWeightFull
                                               : (weightFrac >= 0.78f ? kWeightWarn : kWeightOk);

    DrawText("WEIGHT", static_cast<int>(panelX + kPad), static_cast<int>(weightY), 12, kMutedText);
    const char* weightText = TextFormat("%.1f / %.1f TONS", totalW, kMaxWeightTons);
    const int weightTextW = MeasureText(weightText, 12);
    DrawText(weightText, static_cast<int>(panelX + kPanelW - kPad - weightTextW),
             static_cast<int>(weightY), 12, barColor);

    const Rectangle weightTrack{panelX + kPad, weightY + 18.0f, kPanelW - kPad * 2.0f, 10.0f};
    DrawRectangleRec(weightTrack, kTrackBg);
    DrawRectangleLinesEx(weightTrack, 1.0f, kSlotBorder);
    if (weightFrac > 0.005f) {
        DrawRectangleRec(Rectangle{weightTrack.x + 1.0f, weightTrack.y + 1.0f,
                                   (weightTrack.width - 2.0f) * weightFrac,
                                   weightTrack.height - 2.0f},
                         barColor);
    }

    // 10 inventory slots (2 columns x 5 rows).
    for (int i = 0; i < kSlotCount; ++i) {
        const Rectangle rect = overlaySlotRect(i);
        const float sx = rect.x;
        const float sy = rect.y;
        const float slotW = rect.width;
        const InventorySlot& slot = slots_[static_cast<size_t>(i)];
        const bool filled = !slot.empty();
        const bool selected = contextOpen_ && contextSlot_ == i;

        DrawRectangleRec(rect, selected ? Color{38, 52, 72, 245}
                                        : (filled ? kSlotFilledBg : kSlotBg));
        DrawRectangleLinesEx(
            rect, selected ? 2.0f : 1.0f,
            selected ? Color{110, 235, 255, 255}
                     : (filled ? (itemDef(slot.id).isWeapon ? Fade(itemDef(slot.id).accent, 0.85f)
                                                            : kSlotFilledBorder)
                               : kSlotBorder));

        // Slot number badge.
        DrawText(TextFormat("%02d", i + 1), static_cast<int>(sx + 6.0f),
                 static_cast<int>(sy + 5.0f), 10, kMutedText);

        if (filled) {
            const ItemDef& def = itemDef(slot.id);
            if (slot.id == ItemId::ScrapMetal || slot.id == ItemId::Steel) {
                if (slot.id == ItemId::Steel) {
                    ui::drawSteelIcon(sx + 24.0f, sy + 7.0f, 30.0f);
                } else {
                    ui::drawScrapMetalIcon(sx + 24.0f, sy + 7.0f, 30.0f);
                }
                const char* amt = TextFormat("%.2f t", slot.weightTons);
                const int amtW = MeasureText(amt, 13);
                DrawText(amt, static_cast<int>(sx + slotW - 8.0f - amtW),
                         static_cast<int>(sy + 11.0f), 13, def.accent);
                const char* cap = (slot.id == ItemId::Steel)
                                      ? "2X SCRAP"
                                      : TextFormat("/ %.1ft", def.maxStackTons);
                const int capW = MeasureText(cap, 10);
                DrawText(cap, static_cast<int>(sx + slotW - 8.0f - capW),
                         static_cast<int>(sy + 26.0f), 10,
                         slot.id == ItemId::Steel ? Color{140, 232, 255, 225} : kMutedText);
                const Rectangle bar{sx + 6.0f, sy + kSlotH - 10.0f, slotW - 12.0f, 5.0f};
                DrawRectangleRec(bar, kTrackBg);
                const float stackFrac = std::clamp(slot.weightTons / def.maxStackTons, 0.0f, 1.0f);
                DrawRectangleRec(Rectangle{bar.x, bar.y, bar.width * stackFrac, bar.height},
                                 def.accent);
            } else {
                if (slot.id == ItemId::LaserPistol || slot.id == ItemId::LaserPistolMk2) {
                    ui::drawPistolIcon(sx + 22.0f, sy + 8.0f, 28.0f,
                                       slot.id == ItemId::LaserPistolMk2 ? def.accent : WHITE);
                } else if (slot.id == ItemId::LaserRifle || slot.id == ItemId::LaserRifleMk2) {
                    ui::drawRifleIcon(sx + 20.0f, sy + 8.0f, 32.0f,
                                      slot.id == ItemId::LaserRifleMk2 ? def.accent : WHITE);
                } else if (slot.id == ItemId::ShoulderRocketPod ||
                           slot.id == ItemId::ShoulderRocketPodMk2) {
                    ui::drawRocketPodIcon(sx + 22.0f, sy + 8.0f, 28.0f,
                                          slot.id == ItemId::ShoulderRocketPodMk2 ? def.accent : WHITE);
                } else if (slot.id == ItemId::ShoulderMissilePod) {
                    ui::drawMissilePodIcon(sx + 22.0f, sy + 8.0f, 28.0f);
                } else if (slot.id == ItemId::PartHead) {
                    ui::drawMechPartIcon(0, sx + 22.0f, sy + 8.0f, 28.0f, def.accent);
                } else if (slot.id == ItemId::PartTorso) {
                    ui::drawMechPartIcon(1, sx + 22.0f, sy + 8.0f, 28.0f, def.accent);
                } else if (slot.id == ItemId::PartArm) {
                    ui::drawMechPartIcon(2, sx + 22.0f, sy + 8.0f, 28.0f, def.accent);
                } else if (slot.id == ItemId::PartLeg) {
                    ui::drawMechPartIcon(3, sx + 22.0f, sy + 8.0f, 28.0f, def.accent);
                } else if (slot.id == ItemId::PartReactor) {
                    ui::drawMechPartIcon(4, sx + 22.0f, sy + 8.0f, 28.0f, def.accent);
                } else if (slot.id == ItemId::PartJumpJets) {
                    ui::drawMechPartIcon(5, sx + 22.0f, sy + 8.0f, 28.0f, def.accent);
                }
                const int lblW = MeasureText(def.shortLabel, 11);
                DrawText(def.shortLabel, static_cast<int>(sx + slotW - 8.0f - lblW),
                         static_cast<int>(sy + 12.0f), 11, def.accent);
                const char* wt = TextFormat("%.1ft", slot.weightTons);
                const int wtW = MeasureText(wt, 10);
                DrawText(wt, static_cast<int>(sx + slotW - 8.0f - wtW),
                         static_cast<int>(sy + 27.0f), 10, kMutedText);
                const char* tag = def.isMechPart
                                      ? "MECH PART"
                                      : (def.twoHanded ? "2-HAND" : (def.shoulderWeapon ? "SHOULDER" : "1-HAND"));
                DrawText(tag, static_cast<int>(sx + 8.0f),
                         static_cast<int>(sy + kSlotH - 13.0f), 9, Fade(kBodyText, 0.72f));
            }
        } else {
            const char* emptyLabel = "EMPTY";
            const int emptyW = MeasureText(emptyLabel, 11);
            DrawText(emptyLabel, static_cast<int>(sx + (slotW - emptyW) * 0.5f),
                     static_cast<int>(sy + (kSlotH - 11.0f) * 0.5f), 11,
                     Fade(kMutedText, 0.45f));
        }
    }

    // Footer summary.
    const float footerY = panelY + panelH - kFooterH + 6.0f;
    DrawLineEx(Vector2{panelX + kPad, footerY - 5.0f},
               Vector2{panelX + kPanelW - kPad, footerY - 5.0f}, 1.0f, kSlotBorder);
    DrawText(TextFormat("SLOTS %d/%d", usedSlotCount(), kSlotCount),
             static_cast<int>(panelX + kPad), static_cast<int>(footerY), 11, kMutedText);
    const char* footerHint = "[RMB] EQUIP / SCRAP";
    const int fhW = MeasureText(footerHint, 11);
    DrawText(footerHint, static_cast<int>(panelX + kPanelW - kPad - fhW),
             static_cast<int>(footerY), 11, kTitleText);
}
