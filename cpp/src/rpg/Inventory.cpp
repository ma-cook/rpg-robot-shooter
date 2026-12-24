#include "rpg/Inventory.hpp"

#include <algorithm>
#include <cmath>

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
    static const ItemDef kEmptyDef{"Empty", "", 1.0f, kMutedText};
    static const ItemDef kScrapDef{"Scrap Metal", "SCRAP", kScrapMaxStackTons, kScrapColor};
    switch (id) {
        case ItemId::ScrapMetal: return kScrapDef;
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

void Inventory::clear() {
    for (InventorySlot& slot : slots_) {
        slot = InventorySlot{};
    }
}

void Inventory::drawOverlay() const {
    if (!open_) return;

    const float screenW = static_cast<float>(GetScreenWidth());
    const float screenH = static_cast<float>(GetScreenHeight());

    // Docked cleanly along the right-hand side of the screen, positioned above
    // the bottom-right player vitals diagram (which occupies the bottom ~225px).
    constexpr float kPanelW = 304.0f;
    constexpr float kMarginRight = 16.0f;
    constexpr float kHeaderH = 42.0f;
    constexpr float kWeightH = 44.0f;
    constexpr float kFooterH = 30.0f;
    constexpr float kPad = 12.0f;
    constexpr int kCols = 2;
    constexpr int kRows = 5;
    constexpr float kGap = 8.0f;
    constexpr float kSlotH = 54.0f;

    const float gridH = static_cast<float>(kRows) * kSlotH +
                        static_cast<float>(kRows - 1) * kGap;
    const float panelH = kHeaderH + kWeightH + gridH + kFooterH + kPad * 2.0f;
    const float panelX = screenW - kPanelW - kMarginRight;
    // Keep clear of bottom-right player panel while staying centered on tall screens.
    const float maxBottom = screenH - 236.0f;
    const float panelY = std::max(16.0f, std::min((screenH - panelH) * 0.5f, maxBottom - panelH));

    const Rectangle panel{panelX, panelY, kPanelW, panelH};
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
    const float gridX = panelX + kPad;
    const float gridY = panelY + kHeaderH + kWeightH + 6.0f;
    const float slotW = (kPanelW - kPad * 2.0f - kGap) / static_cast<float>(kCols);

    for (int i = 0; i < kSlotCount; ++i) {
        const int col = i % kCols;
        const int row = i / kCols;
        const float sx = gridX + static_cast<float>(col) * (slotW + kGap);
        const float sy = gridY + static_cast<float>(row) * (kSlotH + kGap);
        const Rectangle rect{sx, sy, slotW, kSlotH};
        const InventorySlot& slot = slots_[static_cast<size_t>(i)];
        const bool filled = !slot.empty();

        DrawRectangleRec(rect, filled ? kSlotFilledBg : kSlotBg);
        DrawRectangleLinesEx(rect, 1.0f, filled ? kSlotFilledBorder : kSlotBorder);

        // Slot number badge.
        DrawText(TextFormat("%02d", i + 1), static_cast<int>(sx + 6.0f),
                 static_cast<int>(sy + 5.0f), 10, kMutedText);

        if (filled) {
            const ItemDef& def = itemDef(slot.id);
            // Metallic scrap icon emblem (compact beveled steel plate glyph).
            const Rectangle icon{sx + 24.0f, sy + 6.0f, 14.0f, 12.0f};
            DrawRectangleRec(icon, Fade(def.accent, 0.25f));
            DrawRectangleLinesEx(icon, 1.0f, def.accent);
            DrawLineEx(Vector2{icon.x + 3.0f, icon.y + 4.0f},
                       Vector2{icon.x + icon.width - 3.0f, icon.y + 4.0f}, 1.5f, def.accent);
            DrawLineEx(Vector2{icon.x + 3.0f, icon.y + 8.0f},
                       Vector2{icon.x + icon.width - 5.0f, icon.y + 8.0f}, 1.5f, def.accent);

            DrawText(def.name, static_cast<int>(sx + 44.0f),
                     static_cast<int>(sy + 6.0f), 11, kBodyText);

            const char* amt = TextFormat("%.1f / %.1ft", slot.weightTons, def.maxStackTons);
            const int amtW = MeasureText(amt, 11);
            DrawText(amt, static_cast<int>(sx + slotW - 6.0f - amtW),
                     static_cast<int>(sy + 24.0f), 11, def.accent);

            // Per-slot stack fill bar (up to 1.0 ton per slot).
            const Rectangle bar{sx + 6.0f, sy + kSlotH - 11.0f, slotW - 12.0f, 5.0f};
            DrawRectangleRec(bar, kTrackBg);
            const float stackFrac = std::clamp(slot.weightTons / def.maxStackTons, 0.0f, 1.0f);
            DrawRectangleRec(Rectangle{bar.x, bar.y, bar.width * stackFrac, bar.height},
                             def.accent);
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
    const char* footerHint = "[E] EXAMINE WRECKAGE";
    const int fhW = MeasureText(footerHint, 11);
    DrawText(footerHint, static_cast<int>(panelX + kPanelW - kPad - fhW),
             static_cast<int>(footerY), 11, kTitleText);
}
