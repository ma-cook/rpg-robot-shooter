#include "ui/MechLoadout.hpp"

#include "core/Input.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "player/PlayerRobot.hpp"
#include "ui/ScrapIcon.hpp"

namespace {
Texture2D loadLoadoutPortrait(const char* filename) {
    const char* prefixes[] = {
        "assets/ui/",
        "../assets/ui/",
        "cpp/assets/ui/",
    };
    char path[256];
    for (const char* prefix : prefixes) {
        std::snprintf(path, sizeof(path), "%s%s", prefix, filename);
        if (!FileExists(path)) continue;
        Texture2D tex = LoadTexture(path);
        if (tex.id != 0) {
            SetTextureFilter(tex, TEXTURE_FILTER_BILINEAR);
            return tex;
        }
    }
    return Texture2D{};
}
}  // namespace

namespace {
constexpr Color kPanelBg{11, 15, 23, 240};
constexpr Color kPanelBorder{68, 128, 198, 225};
constexpr Color kHeaderColor{150, 214, 255, 255};
constexpr Color kSlotBg{20, 27, 40, 228};
constexpr Color kSlotHoverBg{30, 44, 66, 244};
constexpr Color kSlotWeaponBg{22, 31, 46, 236};
constexpr Color kSlotBorder{66, 86, 114, 210};
constexpr Color kSlotWeaponBorder{84, 154, 225, 230};
constexpr Color kValidDropBorder{92, 245, 148, 255};
constexpr Color kInvalidDropBorder{235, 92, 92, 235};

const char* slotTitle(MechLoadout::Slot slot) {
    switch (slot) {
        case MechLoadout::Slot::Head:          return "HEAD";
        case MechLoadout::Slot::Torso:         return "TORSO";
        case MechLoadout::Slot::LeftArm:       return "LEFT ARM";
        case MechLoadout::Slot::RightArm:      return "RIGHT ARM";
        case MechLoadout::Slot::LeftLeg:       return "LEFT LEG";
        case MechLoadout::Slot::RightLeg:      return "RIGHT LEG";
        case MechLoadout::Slot::Reactor:       return "REACTOR";
        case MechLoadout::Slot::JumpJets:      return "JUMP JETS";
        case MechLoadout::Slot::LeftShoulder:  return "L. SHOULDER";
        case MechLoadout::Slot::RightShoulder: return "R. SHOULDER";
        case MechLoadout::Slot::LeftHand:      return "LEFT HAND";
        case MechLoadout::Slot::RightHand:     return "RIGHT HAND";
        case MechLoadout::Slot::Count:         break;
    }
    return "";
}

const char* stockPartName(MechLoadout::Slot slot, const ChassisPartNames& names) {
    switch (slot) {
        case MechLoadout::Slot::Head:     return names.head;
        case MechLoadout::Slot::Torso:    return names.torso;
        case MechLoadout::Slot::LeftArm:  return names.leftArm;
        case MechLoadout::Slot::RightArm: return names.rightArm;
        case MechLoadout::Slot::LeftLeg:  return names.leftLeg;
        case MechLoadout::Slot::RightLeg: return names.rightLeg;
        case MechLoadout::Slot::Reactor:  return names.reactor;
        case MechLoadout::Slot::JumpJets: return names.jumpJets;
        default: return "";
    }
}

void drawWeaponIcon(ItemId id, Rectangle r, Color accent) {
    const float sz = std::max(8.0f, std::min(r.width, r.height) - 6.0f);
    const float ix = r.x + (r.width - sz) * 0.5f;
    const float iy = r.y + (r.height - sz) * 0.5f;
    switch (id) {
        case ItemId::LaserPistol:
        case ItemId::LaserPistolMk2:
            ui::drawPistolIcon(ix, iy, sz, accent);
            break;
        case ItemId::LaserRifle:
        case ItemId::LaserRifleMk2:
            ui::drawRifleIcon(ix, iy, sz, accent);
            break;
        case ItemId::ShoulderRocketPod:
        case ItemId::ShoulderRocketPodMk2:
            ui::drawRocketPodIcon(ix, iy, sz, accent);
            break;
        case ItemId::ShoulderMissilePod:
            ui::drawMissilePodIcon(ix, iy, sz, accent);
            break;
        case ItemId::Steel:
            ui::drawSteelIcon(ix, iy, sz, accent);
            break;
        case ItemId::PartHead:
            ui::drawMechPartIcon(0, ix, iy, sz, accent);
            break;
        case ItemId::PartTorso:
            ui::drawMechPartIcon(1, ix, iy, sz, accent);
            break;
        case ItemId::PartArm:
            ui::drawMechPartIcon(2, ix, iy, sz, accent);
            break;
        case ItemId::PartLeg:
            ui::drawMechPartIcon(3, ix, iy, sz, accent);
            break;
        case ItemId::PartReactor:
            ui::drawMechPartIcon(4, ix, iy, sz, accent);
            break;
        case ItemId::PartJumpJets:
            ui::drawMechPartIcon(5, ix, iy, sz, accent);
            break;
        case ItemId::ScrapMetal:
            ui::drawScrapMetalIcon(ix, iy, sz, accent);
            break;
        case ItemId::None:
            break;
    }
}

/** Crisp procedural mini-icon for stock mech chassis/internal part slots. */
void drawStockPartIcon(MechLoadout::Slot slot, Rectangle r, Color accent) {
    const float cx = r.x + r.width * 0.5f;
    const float cy = r.y + r.height * 0.5f;
    const float s = std::min(r.width, r.height);
    const Color steel{145, 168, 196, 255};
    const Color dark{36, 46, 62, 255};

    switch (slot) {
        case MechLoadout::Slot::Head:
            DrawRectangleRounded(Rectangle{cx - s * 0.28f, cy - s * 0.26f, s * 0.56f, s * 0.50f},
                                 0.22f, 4, steel);
            DrawRectangle(static_cast<int>(cx - s * 0.22f), static_cast<int>(cy - s * 0.08f),
                          static_cast<int>(s * 0.44f), static_cast<int>(s * 0.14f), accent);
            break;
        case MechLoadout::Slot::Torso:
            DrawRectangleRounded(Rectangle{cx - s * 0.34f, cy - s * 0.30f, s * 0.68f, s * 0.58f},
                                 0.14f, 4, steel);
            DrawRectangle(static_cast<int>(cx - s * 0.14f), static_cast<int>(cy - s * 0.12f),
                          static_cast<int>(s * 0.28f), static_cast<int>(s * 0.20f), accent);
            break;
        case MechLoadout::Slot::LeftArm:
        case MechLoadout::Slot::RightArm:
            DrawRectangle(static_cast<int>(cx - s * 0.14f), static_cast<int>(cy - s * 0.34f),
                          static_cast<int>(s * 0.28f), static_cast<int>(s * 0.28f), steel);
            DrawCircle(static_cast<int>(cx), static_cast<int>(cy - s * 0.02f), s * 0.12f, accent);
            DrawRectangle(static_cast<int>(cx - s * 0.12f), static_cast<int>(cy + s * 0.06f),
                          static_cast<int>(s * 0.24f), static_cast<int>(s * 0.28f), dark);
            break;
        case MechLoadout::Slot::LeftLeg:
        case MechLoadout::Slot::RightLeg:
            DrawRectangle(static_cast<int>(cx - s * 0.16f), static_cast<int>(cy - s * 0.34f),
                          static_cast<int>(s * 0.30f), static_cast<int>(s * 0.28f), steel);
            DrawCircle(static_cast<int>(cx), static_cast<int>(cy), s * 0.11f, accent);
            DrawRectangle(static_cast<int>(cx - s * 0.14f), static_cast<int>(cy + s * 0.04f),
                          static_cast<int>(s * 0.26f), static_cast<int>(s * 0.24f), steel);
            DrawRectangle(static_cast<int>(cx - s * 0.18f), static_cast<int>(cy + s * 0.26f),
                          static_cast<int>(s * 0.40f), static_cast<int>(s * 0.10f), accent);
            break;
        case MechLoadout::Slot::Reactor:
            DrawCircle(static_cast<int>(cx), static_cast<int>(cy), s * 0.34f, dark);
            DrawCircleLines(static_cast<int>(cx), static_cast<int>(cy), s * 0.32f, steel);
            DrawCircle(static_cast<int>(cx), static_cast<int>(cy), s * 0.18f, accent);
            break;
        case MechLoadout::Slot::JumpJets:
            DrawRectangle(static_cast<int>(cx - s * 0.26f), static_cast<int>(cy - s * 0.26f),
                          static_cast<int>(s * 0.20f), static_cast<int>(s * 0.44f), steel);
            DrawRectangle(static_cast<int>(cx + s * 0.06f), static_cast<int>(cy - s * 0.26f),
                          static_cast<int>(s * 0.20f), static_cast<int>(s * 0.44f), steel);
            DrawTriangle(Vector2{cx - s * 0.24f, cy + s * 0.20f},
                         Vector2{cx - s * 0.16f, cy + s * 0.38f},
                         Vector2{cx - s * 0.08f, cy + s * 0.20f}, accent);
            DrawTriangle(Vector2{cx + s * 0.08f, cy + s * 0.20f},
                         Vector2{cx + s * 0.16f, cy + s * 0.38f},
                         Vector2{cx + s * 0.24f, cy + s * 0.20f}, accent);
            break;
        default:
            break;
    }
}

Color partHealthColor(const PartVitals& pv) {
    if (pv.destroyed || pv.health <= 0.0f) return Color{235, 86, 86, 255};
    const float pct = pv.max > 0.0f ? (pv.health / pv.max) : 1.0f;
    if (pct < 0.5f) return Color{245, 178, 76, 255};
    return Color{102, 232, 160, 255};
}
}  // namespace

MechLoadout::~MechLoadout() {
    unloadPortraits();
}

void MechLoadout::unloadPortraits() {
    if (IsWindowReady()) {
        if (sr1Portrait_.id != 0) UnloadTexture(sr1Portrait_);
        if (sr2Portrait_.id != 0) UnloadTexture(sr2Portrait_);
        if (sr1RiflePortrait_.id != 0) UnloadTexture(sr1RiflePortrait_);
        if (sr2RiflePortrait_.id != 0) UnloadTexture(sr2RiflePortrait_);
    }
    sr1Portrait_ = Texture2D{};
    sr2Portrait_ = Texture2D{};
    sr1RiflePortrait_ = Texture2D{};
    sr2RiflePortrait_ = Texture2D{};
    portraitsAttempted_ = false;
}

void MechLoadout::ensurePortraitTextures() const {
    if (portraitsAttempted_ || !IsWindowReady()) return;
    portraitsAttempted_ = true;
    sr1Portrait_ = loadLoadoutPortrait("mech_sr1.png");
    sr2Portrait_ = loadLoadoutPortrait("mech_sr2.png");
    sr1RiflePortrait_ = loadLoadoutPortrait("mech_sr1_rifle.png");
    sr2RiflePortrait_ = loadLoadoutPortrait("mech_sr2_rifle.png");
}

void MechLoadout::resetToStock(RobotClass chassis) {
    if (chassis == RobotClass::ScoutSR1) {
        // SR1 Recon starts with a single handgun gripped with both hands,
        // a left-shoulder mounted rocket pod, and a right-shoulder 3-cell missile pod.
        leftHand_ = ItemId::None;
        rightHand_ = ItemId::LaserPistol;
        leftShoulder_ = ItemId::ShoulderRocketPod;
        rightShoulder_ = ItemId::ShoulderMissilePod;
    } else {
        // SR2 Standard starts with dual pistols, a right-shoulder rocket pod,
        // and a left-shoulder 3-cell homing missile pod.
        leftHand_ = ItemId::LaserPistol;
        rightHand_ = ItemId::LaserPistol;
        leftShoulder_ = ItemId::ShoulderMissilePod;
        rightShoulder_ = ItemId::ShoulderRocketPod;
    }
    dragSource_ = DragSource::None;
    dragItem_ = ItemId::None;
    dragInventoryIndex_ = -1;
}

void MechLoadout::setOpen(bool open) {
    open_ = open;
    if (!open_) {
        dragSource_ = DragSource::None;
        dragItem_ = ItemId::None;
        dragInventoryIndex_ = -1;
    }
}

void MechLoadout::setActiveTab(Tab tab) {
    if (activeTab_ == tab) return;
    activeTab_ = tab;
    dragSource_ = DragSource::None;
    dragItem_ = ItemId::None;
    dragInventoryIndex_ = -1;
}

void MechLoadout::restoreWeapons(ItemId leftHand, ItemId rightHand,
                                 ItemId leftShoulder, ItemId rightShoulder) {
    leftHand_ = leftHand;
    rightHand_ = rightHand;
    // Enforce two-handed invariant cleanly (preserving Stock vs Mk-II rifle).
    if (isRifleItem(leftHand_) || isRifleItem(rightHand_)) {
        const ItemId rifleId = isRifleItem(leftHand_) ? leftHand_ : rightHand_;
        leftHand_ = rifleId;
        rightHand_ = rifleId;
    }
    leftShoulder_ = leftShoulder;
    rightShoulder_ = rightShoulder;
}

void MechLoadout::syncToRobot(PlayerRobot& player) const {
    const bool rifle = hasTwoHandedRifle();
    const bool rightPistol = isPistolItem(rightHand_);
    const bool leftPistol = isPistolItem(leftHand_);
    float range = 200.0f;
    float damage = 5.0f;
    if (rifle) {
        const ItemDef& def = Inventory::itemDef(leftHand_);
        range = def.weaponRange;
        damage = def.weaponDamage;
    } else if (rightPistol || leftPistol) {
        float bestRange = 0.0f;
        float dmgSum = 0.0f;
        int count = 0;
        if (rightPistol) {
            const ItemDef& d = Inventory::itemDef(rightHand_);
            bestRange = std::max(bestRange, d.weaponRange);
            dmgSum += d.weaponDamage;
            ++count;
        }
        if (leftPistol) {
            const ItemDef& d = Inventory::itemDef(leftHand_);
            bestRange = std::max(bestRange, d.weaponRange);
            dmgSum += d.weaponDamage;
            ++count;
        }
        range = bestRange;
        damage = count > 0 ? (dmgSum / static_cast<float>(count)) : 5.0f;
    }
    player.rig.setEquippedHandWeapons(rightPistol, leftPistol, rifle, range, damage);
    player.rig.setShoulderRockets(isRocketPodItem(rightShoulder_),
                                  isRocketPodItem(leftShoulder_));
    player.rig.setShoulderMissiles(rightShoulder_ == ItemId::ShoulderMissilePod,
                                   leftShoulder_ == ItemId::ShoulderMissilePod);
}

bool MechLoadout::isWeaponSlot(Slot slot) {
    return isHandWeaponSlot(slot) || isShoulderWeaponSlot(slot);
}

bool MechLoadout::isHandWeaponSlot(Slot slot) {
    return slot == Slot::LeftHand || slot == Slot::RightHand;
}

bool MechLoadout::isShoulderWeaponSlot(Slot slot) {
    return slot == Slot::LeftShoulder || slot == Slot::RightShoulder;
}

bool MechLoadout::weaponFitsSlot(ItemId item, Slot slot) {
    const ItemDef& def = Inventory::itemDef(item);
    if (!def.isWeapon) return false;
    if (def.shoulderWeapon) return isShoulderWeaponSlot(slot);
    return isHandWeaponSlot(slot);
}

MechLoadout::Slot MechLoadout::bestEquipSlotFor(ItemId item) const {
    const ItemDef& def = Inventory::itemDef(item);
    if (def.shoulderWeapon) {
        if (rightShoulder_ == ItemId::None) return Slot::RightShoulder;
        if (leftShoulder_ == ItemId::None) return Slot::LeftShoulder;
        if (rightShoulder_ == item && leftShoulder_ != item) return Slot::LeftShoulder;
        if (leftShoulder_ == item && rightShoulder_ != item) return Slot::RightShoulder;
        return Slot::RightShoulder;
    }
    if (def.twoHanded) {
        return Slot::LeftHand;  // occupies both LeftHand and RightHand
    }
    // One-handed weapon: prefer an empty hand slot, otherwise replace Right Hand.
    if (rightHand_ == ItemId::None) return Slot::RightHand;
    if (leftHand_ == ItemId::None) return Slot::LeftHand;
    return Slot::RightHand;
}

const char* MechLoadout::equipActionLabelFor(ItemId item) const {
    const ItemDef& def = Inventory::itemDef(item);
    if (!def.isWeapon) return "EQUIP";
    if (def.twoHanded) return "EQUIP (BOTH HANDS)";
    const Slot target = bestEquipSlotFor(item);
    switch (target) {
        case Slot::RightHand:     return "EQUIP (RIGHT HAND)";
        case Slot::LeftHand:      return "EQUIP (LEFT HAND)";
        case Slot::RightShoulder: return "EQUIP (R. SHOULDER)";
        case Slot::LeftShoulder:  return "EQUIP (L. SHOULDER)";
        default:                  return "EQUIP";
    }
}

bool MechLoadout::equipBestSlotFromInventory(int invSlotIdx, Inventory& inventory,
                                             PlayerRobot& player,
                                             std::string* messageOut) {
    if (invSlotIdx < 0 || invSlotIdx >= Inventory::kSlotCount) return false;
    const InventorySlot src = inventory.slots()[static_cast<size_t>(invSlotIdx)];
    if (src.empty()) return false;
    const Slot target = bestEquipSlotFor(src.id);
    const bool ok = equipFromInventorySlot(invSlotIdx, target, inventory, messageOut);
    if (ok) {
        syncToRobot(player);
    }
    return ok;
}

ItemId MechLoadout::weaponInSlot(Slot slot) const {
    switch (slot) {
        case Slot::LeftHand:      return leftHand_;
        case Slot::RightHand:     return rightHand_;
        case Slot::LeftShoulder:  return leftShoulder_;
        case Slot::RightShoulder: return rightShoulder_;
        default:                  return ItemId::None;
    }
}

void MechLoadout::setWeaponInSlot(Slot slot, ItemId item) {
    switch (slot) {
        case Slot::LeftHand:      leftHand_ = item; break;
        case Slot::RightHand:     rightHand_ = item; break;
        case Slot::LeftShoulder:  leftShoulder_ = item; break;
        case Slot::RightShoulder: rightShoulder_ = item; break;
        default: break;
    }
}

bool MechLoadout::equipFromInventorySlot(int invSlotIdx, Slot targetSlot,
                                         Inventory& inventory,
                                         std::string* messageOut) {
    if (invSlotIdx < 0 || invSlotIdx >= Inventory::kSlotCount) return false;
    const InventorySlot src = inventory.slots()[static_cast<size_t>(invSlotIdx)];
    if (src.empty()) return false;
    if (!weaponFitsSlot(src.id, targetSlot)) {
        if (messageOut != nullptr) {
            *messageOut = "INCOMPATIBLE WEAPON SLOT";
        }
        return false;
    }

    const ItemId newItem = src.id;
    const ItemDef& newDef = Inventory::itemDef(newItem);

    // Gather displaced weapons that must return to Inventory.
    ItemId displaced[2] = {ItemId::None, ItemId::None};
    int displacedCount = 0;

    if (isHandWeaponSlot(targetSlot)) {
        if (newDef.twoHanded) {
            // Two-handed rifle replaces BOTH hand weapon slots!
            if (hasTwoHandedRifle()) {
                displaced[displacedCount++] = leftHand_;
            } else {
                if (leftHand_ != ItemId::None) displaced[displacedCount++] = leftHand_;
                if (rightHand_ != ItemId::None) displaced[displacedCount++] = rightHand_;
            }
        } else {
            // One-handed pistol: if currently holding a 2H rifle, return the rifle
            // and clear both hand slots before placing the pistol.
            if (hasTwoHandedRifle()) {
                displaced[displacedCount++] = leftHand_;
            } else {
                const ItemId cur = weaponInSlot(targetSlot);
                if (cur != ItemId::None) displaced[displacedCount++] = cur;
            }
        }
    } else {
        const ItemId cur = weaponInSlot(targetSlot);
        if (cur != ItemId::None) displaced[displacedCount++] = cur;
    }

    // Temporarily vacate source slot and verify Inventory can hold displaced items.
    const float srcWeight = src.weightTons;
    inventory.clearSlot(invSlotIdx);

    float displacedWeight = 0.0f;
    for (int i = 0; i < displacedCount; ++i) {
        displacedWeight += Inventory::itemDef(displaced[i]).unitWeightTons;
    }
    const int freeSlots = Inventory::kSlotCount - inventory.usedSlotCount();
    if (displacedCount > freeSlots ||
        displacedWeight > inventory.remainingCapacityTons() + 1e-4f) {
        // Revert cleanly so nothing is lost.
        inventory.setSlot(invSlotIdx, src.id, srcWeight);
        if (messageOut != nullptr) {
            *messageOut = "NEED FREE INVENTORY SPACE TO SWAP WEAPON";
        }
        return false;
    }

    for (int i = 0; i < displacedCount; ++i) {
        inventory.addItem(displaced[i], Inventory::itemDef(displaced[i]).unitWeightTons);
    }

    if (isHandWeaponSlot(targetSlot)) {
        if (newDef.twoHanded) {
            leftHand_ = newItem;
            rightHand_ = newItem;
        } else {
            if (hasTwoHandedRifle()) {
                leftHand_ = ItemId::None;
                rightHand_ = ItemId::None;
            }
            setWeaponInSlot(targetSlot, newItem);
        }
    } else {
        setWeaponInSlot(targetSlot, newItem);
    }

    if (messageOut != nullptr) {
        if (newDef.twoHanded) {
            *messageOut = TextFormat("EQUIPPED %s (BOTH HANDS)", newDef.shortLabel);
        } else {
            *messageOut = TextFormat("EQUIPPED %s -> %s", newDef.shortLabel, slotTitle(targetSlot));
        }
    }
    return true;
}

bool MechLoadout::unequipToInventory(Slot sourceSlot, Inventory& inventory,
                                     std::string* messageOut) {
    if (!isWeaponSlot(sourceSlot)) return false;
    const ItemId item = weaponInSlot(sourceSlot);
    if (item == ItemId::None) return false;

    const ItemDef& def = Inventory::itemDef(item);
    if (inventory.usedSlotCount() >= Inventory::kSlotCount ||
        inventory.remainingCapacityTons() + 1e-4f < def.unitWeightTons) {
        if (messageOut != nullptr) {
            *messageOut = "CARGO FULL - CANNOT UNEQUIP WEAPON";
        }
        return false;
    }

    inventory.addItem(item, def.unitWeightTons);
    if (isHandWeaponSlot(sourceSlot) && hasTwoHandedRifle()) {
        leftHand_ = ItemId::None;
        rightHand_ = ItemId::None;
    } else {
        setWeaponInSlot(sourceSlot, ItemId::None);
    }

    if (messageOut != nullptr) {
        *messageOut = TextFormat("STORED %s IN INVENTORY", def.shortLabel);
    }
    return true;
}

bool MechLoadout::swapWeaponSlots(Slot fromSlot, Slot toSlot, std::string* messageOut) {
    if (fromSlot == toSlot || !isWeaponSlot(fromSlot) || !isWeaponSlot(toSlot)) return false;
    const ItemId fromItem = weaponInSlot(fromSlot);
    if (fromItem == ItemId::None || !weaponFitsSlot(fromItem, toSlot)) return false;
    if (isHandWeaponSlot(fromSlot) && hasTwoHandedRifle()) return false;  // already occupies both

    const ItemId toItem = weaponInSlot(toSlot);
    setWeaponInSlot(toSlot, fromItem);
    setWeaponInSlot(fromSlot, toItem);
    if (messageOut != nullptr) {
        *messageOut = TextFormat("MOVED %s -> %s",
                                 Inventory::itemDef(fromItem).shortLabel,
                                 slotTitle(toSlot));
    }
    return true;
}

MechLoadout::Layout MechLoadout::computeLayout() const {
    Layout lay{};
    const int sw = GetScreenWidth();
    const int sh = GetScreenHeight();

    // Keep clean clearance from the right-hand Inventory panel (304px + 16px margin),
    // centering smoothly on wide 1920x1080 displays while staying snug on 1280x720.
    const float invLeft = static_cast<float>(sw) - 328.0f;
    const float availW = std::max(640.0f, invLeft - 34.0f);
    const float panelW = std::clamp(availW, 640.0f, 1080.0f);
    const float panelX = std::max(20.0f, (invLeft - panelW) * 0.5f);
    const float panelH = std::clamp(static_cast<float>(sh) - 56.0f, 540.0f, 780.0f);
    const float panelY = (static_cast<float>(sh) - panelH) * 0.5f;
    lay.panel = Rectangle{panelX, panelY, panelW, panelH};

    // Two top-bar tab buttons: [ LOADOUT ] and [ SKILLS ].
    lay.loadoutTab = Rectangle{panelX + 16.0f, panelY + 10.0f, 134.0f, 30.0f};
    lay.skillsTab = Rectangle{panelX + 158.0f, panelY + 10.0f, 162.0f, 30.0f};

    const float colW = std::clamp(panelW * 0.275f, 192.0f, 248.0f);
    const float topY = panelY + 58.0f;
    const float usableH = panelH - 84.0f;
    const float gap = 8.0f;
    const float slotH = (usableH - gap * 5.0f) / 6.0f;

    const float leftX = panelX + 16.0f;
    const float rightX = panelX + panelW - 16.0f - colW;

    // Left column (6 slots): Chassis + Internals
    const Slot leftCol[6] = {
        Slot::Head, Slot::Torso, Slot::LeftArm, Slot::LeftLeg, Slot::Reactor, Slot::JumpJets
    };
    for (int i = 0; i < 6; ++i) {
        lay.slots[static_cast<int>(leftCol[i])] =
            Rectangle{leftX, topY + static_cast<float>(i) * (slotH + gap), colW, slotH};
    }

    // Right column (6 slots): Right Chassis + Shoulder & Hand Weapon Hardpoints
    const Slot rightCol[6] = {
        Slot::RightArm, Slot::RightLeg,
        Slot::LeftShoulder, Slot::RightShoulder,
        Slot::LeftHand, Slot::RightHand
    };
    for (int i = 0; i < 6; ++i) {
        lay.slots[static_cast<int>(rightCol[i])] =
            Rectangle{rightX, topY + static_cast<float>(i) * (slotH + gap), colW, slotH};
    }

    const float mechX = leftX + colW + 14.0f;
    const float mechW = std::max(160.0f, rightX - mechX - 14.0f);
    lay.mechViewport = Rectangle{mechX, topY, mechW, usableH};

    // Skills tab layout: summary banner + 9 full-width skill upgrade rows.
    const float innerW = panelW - 32.0f;
    lay.skillsBanner = Rectangle{leftX, topY, innerW, 42.0f};
    const float listTop = lay.skillsBanner.y + lay.skillsBanner.height + 10.0f;
    const float listH = std::max(360.0f, (topY + usableH) - listTop);
    const float rowGap = 6.0f;
    const float rowH =
        (listH - rowGap * static_cast<float>(SkillSystem::kSkillCount - 1)) /
        static_cast<float>(SkillSystem::kSkillCount);
    for (int i = 0; i < SkillSystem::kSkillCount; ++i) {
        const Rectangle row{leftX, listTop + static_cast<float>(i) * (rowH + rowGap),
                            innerW, rowH};
        lay.skillRows[i] = row;
        const float btnH = std::min(34.0f, rowH - 10.0f);
        const float btnW = 74.0f;
        lay.skillPlusBtns[i] = Rectangle{
            row.x + row.width - btnW - 10.0f,
            row.y + (row.height - btnH) * 0.5f,
            btnW, btnH};
    }
    return lay;
}

int MechLoadout::hitTestLoadoutSlot(const Layout& layout, Vector2 mouse) const {
    for (int i = 0; i < static_cast<int>(Slot::Count); ++i) {
        if (CheckCollisionPointRec(mouse, layout.slots[i])) return i;
    }
    return -1;
}

bool MechLoadout::updateUi(PlayerRobot& player, Inventory& inventory,
                           std::string* messageOut, SkillSystem* skills) {
    if (!open_) return false;

    const Layout layout = computeLayout();
    const Vector2 mouse = GetMousePosition();
    dragMouse_ = mouse;

    // Top-bar Loadout / Skills tab switching.
    if (InputManager::uiConfirmPressed()) {
        if (CheckCollisionPointRec(mouse, layout.loadoutTab)) {
            setActiveTab(Tab::Loadout);
            return false;
        }
        if (CheckCollisionPointRec(mouse, layout.skillsTab)) {
            setActiveTab(Tab::Skills);
            return false;
        }
    }

    // Skills tab interaction: click [+] on any skill row to invest 1 point.
    if (activeTab_ == Tab::Skills) {
        if (skills != nullptr && InputManager::uiConfirmReleased()) {
            for (int i = 0; i < SkillSystem::kSkillCount; ++i) {
                if (!CheckCollisionPointRec(mouse, layout.skillPlusBtns[i])) continue;
                const SkillId id = static_cast<SkillId>(i);
                if (skills->investPoint(id)) {
                    if (messageOut != nullptr) {
                        *messageOut = TextFormat("UPGRADED %s -> RANK %d",
                                                 SkillSystem::skillDef(id).name,
                                                 skills->points(id));
                    }
                    return true;
                }
                if (messageOut != nullptr) {
                    *messageOut = skills->unspentPoints() <= 0
                                      ? "NO SKILL POINTS AVAILABLE (LEVEL UP FOR +5)"
                                      : "SKILL ALREADY AT MAXIMUM RANK";
                }
                return false;
            }
        }
        return false;
    }

    bool changed = false;

    // Begin drag on left-mouse press over a weapon in Inventory or a weapon slot.
    if (InputManager::uiConfirmPressed()) {
        const int invHit = inventory.hitTestSlot(mouse);
        if (invHit >= 0) {
            const InventorySlot s = inventory.slots()[static_cast<size_t>(invHit)];
            if (!s.empty() && Inventory::itemDef(s.id).isWeapon) {
                dragSource_ = DragSource::InventorySlot;
                dragInventoryIndex_ = invHit;
                dragItem_ = s.id;
            }
        } else {
            const int slotHit = hitTestLoadoutSlot(layout, mouse);
            if (slotHit >= 0) {
                const Slot slot = static_cast<Slot>(slotHit);
                if (isWeaponSlot(slot)) {
                    const ItemId item = weaponInSlot(slot);
                    if (item != ItemId::None) {
                        dragSource_ = DragSource::LoadoutSlot;
                        dragLoadoutSlot_ = slot;
                        dragItem_ = item;
                    }
                }
            }
        }
    }

    // Complete drop on left-mouse release.
    if (dragSource_ != DragSource::None && InputManager::uiConfirmReleased()) {
        const int slotHit = hitTestLoadoutSlot(layout, mouse);
        const bool overInventory =
            inventory.isOpen() && CheckCollisionPointRec(mouse, inventory.overlayPanelRect());

        if (dragSource_ == DragSource::InventorySlot) {
            if (slotHit >= 0) {
                changed = equipFromInventorySlot(
                    dragInventoryIndex_, static_cast<Slot>(slotHit), inventory, messageOut);
            }
        } else if (dragSource_ == DragSource::LoadoutSlot) {
            if (overInventory) {
                changed = unequipToInventory(dragLoadoutSlot_, inventory, messageOut);
            } else if (slotHit >= 0) {
                changed = swapWeaponSlots(dragLoadoutSlot_, static_cast<Slot>(slotHit), messageOut);
            }
        }

        dragSource_ = DragSource::None;
        dragItem_ = ItemId::None;
        dragInventoryIndex_ = -1;
    }

    if (changed) {
        syncToRobot(player);
    }
    return changed;
}

void MechLoadout::drawMechSchematic(const Rectangle& area, const PlayerRobot& player) const {
    // Blueprint bay background + fine holographic grid.
    DrawRectangleRec(area, Color{11, 16, 25, 240});
    DrawRectangleLinesEx(area, 1.5f, Color{58, 108, 168, 185});

    const bool isScout = player.rig.build().robotClass == RobotClass::ScoutSR1;
    const bool rifle = hasTwoHandedRifle();
    const float cx = area.x + area.width * 0.5f;

    ensurePortraitTextures();
    const Texture2D& portrait = isScout
        ? (rifle && sr1RiflePortrait_.id != 0 ? sr1RiflePortrait_ : sr1Portrait_)
        : (rifle && sr2RiflePortrait_.id != 0 ? sr2RiflePortrait_ : sr2Portrait_);

    if (portrait.id != 0) {
        const float padX = 8.0f;
        const float padTop = 10.0f;
        const float padBot = 34.0f;
        const float availW = std::max(1.0f, area.width - padX * 2.0f);
        const float availH = std::max(1.0f, area.height - padTop - padBot);
        const float texAspect =
            static_cast<float>(portrait.width) / std::max(1.0f, static_cast<float>(portrait.height));
        const float boxAspect = availW / availH;
        float drawW = availW;
        float drawH = availH;
        if (boxAspect > texAspect) {
            drawW = drawH * texAspect;
        } else {
            drawH = drawW / texAspect;
        }
        const Rectangle src{0.0f, 0.0f, static_cast<float>(portrait.width),
                            static_cast<float>(portrait.height)};
        const Rectangle dst{area.x + (area.width - drawW) * 0.5f,
                            area.y + padTop + (availH - drawH) * 0.5f,
                            drawW, drawH};
        DrawTexturePro(portrait, src, dst, Vector2{0.0f, 0.0f}, 0.0f, WHITE);

        // Subtle corner HUD brackets inside the portrait viewport
        const Color bracketCol = isScout ? Color{244, 178, 64, 170} : Color{84, 188, 255, 170};
        const int bLen = 14;
        const int bx0 = static_cast<int>(area.x) + 6;
        const int by0 = static_cast<int>(area.y) + 6;
        const int bx1 = static_cast<int>(area.x + area.width) - 6;
        const int by1 = static_cast<int>(area.y + area.height) - 28;
        DrawRectangle(bx0, by0, bLen, 2, bracketCol);
        DrawRectangle(bx0, by0, 2, bLen, bracketCol);
        DrawRectangle(bx1 - bLen, by0, bLen, 2, bracketCol);
        DrawRectangle(bx1 - 2, by0, 2, bLen, bracketCol);
        DrawRectangle(bx0, by1 - 2, bLen, 2, bracketCol);
        DrawRectangle(bx0, by1 - bLen, 2, bLen, bracketCol);
        DrawRectangle(bx1 - bLen, by1 - 2, bLen, 2, bracketCol);
        DrawRectangle(bx1 - 2, by1 - bLen, 2, bLen, bracketCol);

        const char* classCaption = isScout
            ? (rifle ? "CLASS: SR1 RECON [2H RIFLE]" : "CLASS: SR1 RECON")
            : (rifle ? "CLASS: SR2 STANDARD [2H RIFLE]" : "CLASS: SR2 STANDARD");
        const int tw = MeasureText(classCaption, 13);
        DrawText(classCaption, static_cast<int>(cx - tw * 0.5f),
                 static_cast<int>(area.y + area.height - 22.0f), 13,
                 isScout ? Color{244, 198, 108, 235} : Color{140, 188, 235, 225});
        return;
    }

    const Color gridCol{42, 76, 118, 42};
    for (float gx = area.x + 24.0f; gx < area.x + area.width; gx += 24.0f) {
        DrawLine(static_cast<int>(gx), static_cast<int>(area.y),
                 static_cast<int>(gx), static_cast<int>(area.y + area.height), gridCol);
    }
    for (float gy = area.y + 24.0f; gy < area.y + area.height; gy += 24.0f) {
        DrawLine(static_cast<int>(area.x), static_cast<int>(gy),
                 static_cast<int>(area.x + area.width), static_cast<int>(gy), gridCol);
    }

    const float top = area.y + 34.0f;
    const float s = std::min(area.width / 250.0f, (area.height - 64.0f) / 420.0f);

    const Color armorLight{154, 174, 200, 255};
    const Color armorMid{114, 134, 160, 255};
    const Color armorDark{50, 62, 82, 255};
    const Color accentCyan{77, 172, 255, 255};
    const Color outline{22, 30, 44, 255};

    const auto partTint = [&](RobotPart part, Color base) -> Color {
        const PartVitals& pv = player.parts[static_cast<int>(part)];
        if (pv.destroyed) return Color{110, 44, 48, 170};
        const float pct = pv.max > 0.0f ? (pv.health / pv.max) : 1.0f;
        if (pct < 0.65f) return ColorLerp(Color{220, 128, 62, 255}, base, pct / 0.65f);
        return base;
    };

    // Subtle platform ring beneath mech feet.
    DrawEllipse(static_cast<int>(cx), static_cast<int>(top + 382.0f * s),
                82.0f * s, 14.0f * s, Color{48, 118, 198, 45});
    DrawEllipseLines(static_cast<int>(cx), static_cast<int>(top + 382.0f * s),
                     82.0f * s, 14.0f * s, Color{76, 162, 240, 115});

    // --- Jump Jet Thruster Pack (peeking behind upper torso) ---
    for (const float side : {-1.0f, 1.0f}) {
        const float jx = cx + side * 48.0f * s - 12.0f * s;
        DrawRectangleRounded(Rectangle{jx, top + 86.0f * s, 24.0f * s, 68.0f * s},
                             0.18f, 4, armorDark);
        DrawTriangle(Vector2{jx + 4.0f * s, top + 154.0f * s},
                     Vector2{jx + 12.0f * s, top + 174.0f * s},
                     Vector2{jx + 20.0f * s, top + 154.0f * s},
                     Color{82, 210, 255, 165});
    }

    // --- Shoulder-Mounted Rocket Pod(s) (Left = viewer left, Right = viewer right) ---
    const auto drawPod = [&](float sideDir) {
        const float px = cx + sideDir * 66.0f * s - 16.0f * s;
        const float py = top + 34.0f * s;
        // Pylon strut down into shoulder.
        DrawRectangle(static_cast<int>(cx + sideDir * 56.0f * s - 5.0f * s),
                      static_cast<int>(py + 34.0f * s),
                      static_cast<int>(10.0f * s), static_cast<int>(26.0f * s), armorDark);
        // Octagonal launcher pod casing + orange warhead glow.
        DrawRectangleRounded(Rectangle{px, py, 32.0f * s, 38.0f * s}, 0.2f, 4, armorMid);
        DrawRectangleLinesEx(Rectangle{px, py, 32.0f * s, 38.0f * s}, 1.5f, outline);
        DrawCircle(static_cast<int>(px + 16.0f * s), static_cast<int>(py + 19.0f * s),
                   10.5f * s, armorDark);
        DrawCircle(static_cast<int>(px + 16.0f * s), static_cast<int>(py + 19.0f * s),
                   6.5f * s, Color{255, 142, 62, 255});
    };
    const auto drawMissilePod = [&](float sideDir) {
        const float px = cx + sideDir * 66.0f * s - 17.0f * s;
        const float py = top + 32.0f * s;
        DrawRectangle(static_cast<int>(cx + sideDir * 56.0f * s - 5.0f * s),
                      static_cast<int>(py + 36.0f * s),
                      static_cast<int>(10.0f * s), static_cast<int>(26.0f * s), armorDark);
        DrawRectangleRounded(Rectangle{px, py, 34.0f * s, 40.0f * s}, 0.16f, 4, armorMid);
        DrawRectangleLinesEx(Rectangle{px, py, 34.0f * s, 40.0f * s}, 1.5f, Color{255, 74, 92, 255});
        const Vector2 cells[3] = {
            {px + 17.0f * s, py + 12.0f * s},
            {px + 10.5f * s, py + 27.0f * s},
            {px + 23.5f * s, py + 27.0f * s},
        };
        for (const Vector2& c : cells) {
            DrawCircle(static_cast<int>(c.x), static_cast<int>(c.y), 5.4f * s, armorDark);
            DrawCircle(static_cast<int>(c.x), static_cast<int>(c.y), 3.3f * s, Color{255, 68, 84, 255});
        }
    };
    // Viewer right (+1) = mech's Right Shoulder; viewer left (-1) = mech's Left Shoulder.
    if (isRocketPodItem(leftShoulder_)) drawPod(-1.0f);
    if (isRocketPodItem(rightShoulder_)) drawPod(1.0f);
    if (leftShoulder_ == ItemId::ShoulderMissilePod) drawMissilePod(-1.0f);
    if (rightShoulder_ == ItemId::ShoulderMissilePod) drawMissilePod(1.0f);

    // --- Legs (Left Leg = viewer left, Right Leg = viewer right) ---
    const auto drawLeg = [&](float sideDir, RobotPart part) {
        const Color col = partTint(part, armorLight);
        const float lx = cx + sideDir * 30.0f * s;
        // Hip + armored thigh greave.
        DrawRectangleRounded(Rectangle{lx - 17.0f * s, top + 216.0f * s, 34.0f * s, 72.0f * s},
                             0.16f, 4, col);
        DrawRectangleLinesEx(Rectangle{lx - 17.0f * s, top + 216.0f * s, 34.0f * s, 72.0f * s},
                             1.5f, outline);
        // Knee actuator.
        DrawRectangleRounded(Rectangle{lx - 14.0f * s, top + 284.0f * s, 28.0f * s, 18.0f * s},
                             0.25f, 4, accentCyan);
        // Angular shin armor.
        DrawRectangleRounded(Rectangle{lx - 15.0f * s, top + 298.0f * s, 30.0f * s, 68.0f * s},
                             0.14f, 4, armorMid);
        DrawRectangleLinesEx(Rectangle{lx - 15.0f * s, top + 298.0f * s, 30.0f * s, 68.0f * s},
                             1.5f, outline);
        // Broad mech foot pad.
        DrawRectangleRounded(Rectangle{lx - 21.0f * s, top + 362.0f * s, 42.0f * s, 18.0f * s},
                             0.2f, 4, armorDark);
        DrawRectangle(static_cast<int>(lx - 16.0f * s), static_cast<int>(top + 366.0f * s),
                      static_cast<int>(32.0f * s), static_cast<int>(4.0f * s), accentCyan);
    };
    drawLeg(-1.0f, RobotPart::LegL);
    drawLeg(1.0f, RobotPart::LegR);

    // --- Pelvis / Lower Torso ---
    const float wScale = isScout ? 0.76f : 1.0f;
    const Color torsoCol = partTint(RobotPart::Torso, armorLight);
    DrawRectangleRounded(Rectangle{cx - 42.0f * wScale * s, top + 178.0f * s,
                                   84.0f * wScale * s, 44.0f * s},
                         0.15f, 4, armorMid);
    DrawRectangleLinesEx(Rectangle{cx - 42.0f * wScale * s, top + 178.0f * s,
                                   84.0f * wScale * s, 44.0f * s},
                         1.5f, outline);

    // --- Upper Torso / Chest Core + Reactor Window ---
    DrawRectangleRounded(Rectangle{cx - 56.0f * wScale * s, top + 82.0f * s,
                                   112.0f * wScale * s, 102.0f * s},
                         0.14f, 4, torsoCol);
    DrawRectangleLinesEx(Rectangle{cx - 56.0f * wScale * s, top + 82.0f * s,
                                   112.0f * wScale * s, 102.0f * s},
                         1.8f, outline);
    // Chest armor bevel plates + glowing Fusion Reactor core.
    DrawRectangleRounded(Rectangle{cx - 34.0f * wScale * s, top + 98.0f * s,
                                   68.0f * wScale * s, 54.0f * s},
                         0.16f, 4, armorDark);
    DrawCircle(static_cast<int>(cx), static_cast<int>(top + 124.0f * s), 16.0f * s,
               Color{42, 130, 220, 120});
    DrawCircle(static_cast<int>(cx), static_cast<int>(top + 124.0f * s), 10.0f * s,
               Color{110, 228, 255, 255});

    // --- Head + Glowing Cyan Visor ---
    const Color headCol = partTint(RobotPart::Head, armorLight);
    DrawRectangle(static_cast<int>(cx - 12.0f * s), static_cast<int>(top + 66.0f * s),
                  static_cast<int>(24.0f * s), static_cast<int>(18.0f * s), armorDark);
    const float headW = (isScout ? 42.0f : 52.0f) * s;
    DrawRectangleRounded(Rectangle{cx - headW * 0.5f, top + 20.0f * s, headW, 48.0f * s},
                         0.22f, 4, headCol);
    DrawRectangleLinesEx(Rectangle{cx - headW * 0.5f, top + 20.0f * s, headW, 48.0f * s},
                         1.6f, outline);
    if (isScout) {
        // SR1 twin recon ear fins + V-chevron & vertical diamond visor!
        DrawTriangle(Vector2{cx - headW * 0.45f, top + 24.0f * s},
                     Vector2{cx - headW * 0.85f, top + 4.0f * s},
                     Vector2{cx - headW * 0.25f, top + 22.0f * s}, accentCyan);
        DrawTriangle(Vector2{cx + headW * 0.25f, top + 22.0f * s},
                     Vector2{cx + headW * 0.85f, top + 4.0f * s},
                     Vector2{cx + headW * 0.45f, top + 24.0f * s}, accentCyan);
        DrawLineEx(Vector2{cx - 16.0f * s, top + 34.0f * s},
                   Vector2{cx, top + 42.0f * s}, 4.5f * s, accentCyan);
        DrawLineEx(Vector2{cx + 16.0f * s, top + 34.0f * s},
                   Vector2{cx, top + 42.0f * s}, 4.5f * s, accentCyan);
        DrawRectangle(static_cast<int>(cx - 3.5f * s), static_cast<int>(top + 38.0f * s),
                      static_cast<int>(7.0f * s), static_cast<int>(16.0f * s),
                      Color{215, 248, 255, 255});
    } else {
        // SR2 flat rectangular visor slit.
        DrawRectangleRounded(Rectangle{cx - 20.0f * s, top + 36.0f * s, 40.0f * s, 12.0f * s},
                             0.3f, 4, accentCyan);
        DrawRectangle(static_cast<int>(cx - 16.0f * s), static_cast<int>(top + 39.0f * s),
                      static_cast<int>(32.0f * s), static_cast<int>(4.0f * s), Color{215, 248, 255, 255});
    }

    // --- Arms + Handheld Weapons ---
    const auto drawArm = [&](float sideDir, RobotPart part, ItemId handWeapon) {
        const Color col = partTint(part, armorLight);
        const float ax = cx + sideDir * 74.0f * s;
        // Pauldron shoulder armor.
        DrawRectangleRounded(Rectangle{ax - 22.0f * s, top + 78.0f * s, 44.0f * s, 32.0f * s},
                             0.2f, 4, armorMid);
        DrawRectangleLinesEx(Rectangle{ax - 22.0f * s, top + 78.0f * s, 44.0f * s, 32.0f * s},
                             1.5f, outline);
        // Upper arm + elbow + forearm + mechanical hand.
        DrawRectangleRounded(Rectangle{ax - 13.0f * s, top + 108.0f * s, 26.0f * s, 52.0f * s},
                             0.15f, 4, col);
        DrawCircle(static_cast<int>(ax), static_cast<int>(top + 162.0f * s), 9.0f * s, accentCyan);
        DrawRectangleRounded(Rectangle{ax - 12.0f * s, top + 168.0f * s, 24.0f * s, 46.0f * s},
                             0.15f, 4, armorMid);
        DrawRectangleRounded(Rectangle{ax - 11.0f * s, top + 212.0f * s, 22.0f * s, 16.0f * s},
                             0.2f, 4, armorDark);

        // Draw pistol if equipped in this hand (when not carrying a 2H rifle).
        if (!hasTwoHandedRifle() && handWeapon == ItemId::LaserPistol) {
            const float gx = ax - 7.0f * s;
            const float gy = top + 224.0f * s;
            DrawRectangleRounded(Rectangle{gx, gy, 14.0f * s, 36.0f * s}, 0.15f, 4, armorDark);
            DrawRectangle(static_cast<int>(gx + 3.0f * s), static_cast<int>(gy + 4.0f * s),
                          static_cast<int>(8.0f * s), static_cast<int>(26.0f * s), accentCyan);
        }
    };
    drawArm(-1.0f, RobotPart::ArmL, leftHand_);
    drawArm(1.0f, RobotPart::ArmR, rightHand_);

    // Two-handed Laser Rifle slung cleanly across the mech's front in both hands!
    if (hasTwoHandedRifle()) {
        const float rx = cx - 90.0f * s;
        const float ry = top + 196.0f * s;
        DrawRectangleRounded(Rectangle{rx, ry, 180.0f * s, 18.0f * s}, 0.2f, 4, Color{48, 62, 82, 255});
        DrawRectangleLinesEx(Rectangle{rx, ry, 180.0f * s, 18.0f * s}, 1.6f, Color{110, 232, 255, 245});
        DrawRectangle(static_cast<int>(rx + 26.0f * s), static_cast<int>(ry + 4.0f * s),
                      static_cast<int>(138.0f * s), static_cast<int>(6.0f * s),
                      Color{110, 232, 255, 255});
        // Optic scope + energy mag.
        DrawRectangle(static_cast<int>(cx - 22.0f * s), static_cast<int>(ry - 10.0f * s),
                      static_cast<int>(44.0f * s), static_cast<int>(9.0f * s), Color{74, 96, 126, 255});
        DrawRectangle(static_cast<int>(cx - 8.0f * s), static_cast<int>(ry + 17.0f * s),
                      static_cast<int>(16.0f * s), static_cast<int>(16.0f * s), Color{245, 178, 76, 255});
    }

    // Bottom caption inside schematic viewport.
    const char* classCaption = isScout
        ? (rifle ? "CLASS: SR1 RECON [2H RIFLE]" : "CLASS: SR1 RECON")
        : (rifle ? "CLASS: SR2 STANDARD [2H RIFLE]" : "CLASS: SR2 STANDARD");
    const int tw = MeasureText(classCaption, 13);
    DrawText(classCaption, static_cast<int>(cx - tw * 0.5f),
             static_cast<int>(area.y + area.height - 22.0f), 13, Color{140, 188, 235, 225});
}

void MechLoadout::drawSlotCard(const Rectangle& r, Slot slot, const PlayerRobot& player,
                               const SkillSystem* skills, bool hovered, bool dragSource,
                               bool dragValidTarget, bool dragInvalidTarget) const {
    const bool weaponSlot = isWeaponSlot(slot);
    Color bg = hovered ? kSlotHoverBg : (weaponSlot ? kSlotWeaponBg : kSlotBg);
    Color border = weaponSlot ? kSlotWeaponBorder : kSlotBorder;
    float borderW = hovered ? 2.0f : 1.2f;

    if (dragValidTarget) {
        bg = Color{24, 56, 44, 240};
        border = kValidDropBorder;
        borderW = 2.2f;
    } else if (dragInvalidTarget) {
        border = kInvalidDropBorder;
        borderW = 1.6f;
    }

    DrawRectangleRec(r, bg);
    DrawRectangleLinesEx(r, borderW, border);

    // Slot title header bar.
    DrawText(slotTitle(slot), static_cast<int>(r.x + 8.0f), static_cast<int>(r.y + 6.0f),
             11, weaponSlot ? Color{124, 214, 255, 255} : Color{148, 172, 202, 235});

    // Icon box on the left.
    const float iconSz = std::min(44.0f, r.height - 26.0f);
    const Rectangle iconBox{r.x + 8.0f, r.y + r.height - iconSz - 6.0f, iconSz, iconSz};
    DrawRectangleRec(iconBox, Color{12, 17, 26, 220});
    DrawRectangleLinesEx(iconBox, 1.0f, Color{54, 72, 98, 180});

    const int textX = static_cast<int>(iconBox.x + iconBox.width + 8.0f);
    const int nameY = static_cast<int>(r.y + 24.0f);
    const int subY = static_cast<int>(r.y + 42.0f);

    if (weaponSlot) {
        const ItemId item = weaponInSlot(slot);
        if (item == ItemId::None) {
            DrawText("EMPTY", textX, nameY, 13, Color{96, 114, 140, 195});
            DrawText(isShoulderWeaponSlot(slot) ? "DROP SHOULDER WEAPON" : "DROP HAND WEAPON",
                     textX, subY, 10, Color{82, 102, 128, 185});
        } else {
            const ItemDef& def = Inventory::itemDef(item);
            const Color iconTint = dragSource ? Fade(def.accent, 0.35f) : def.accent;
            drawWeaponIcon(item, iconBox, iconTint);
            DrawText(def.shortLabel, textX, nameY, 13,
                     dragSource ? Color{140, 152, 168, 160} : Color{236, 244, 255, 255});
            if (def.twoHanded) {
                DrawText("2-HANDED (BOTH SLOTS)", textX, subY, 10, Color{110, 232, 255, 235});
            } else {
                const float dmg =
                    def.weaponDamage * (skills ? skills->weaponDamageMultiplier() : 1.0f);
                DrawText(TextFormat("DMG %.1f | RNG %.0fu", dmg, def.weaponRange),
                         textX, subY, 10, Color{168, 194, 224, 225});
            }
        }
        return;
    }

    // Stock mech parts (Chassis + Reactor + Jump Jets).
    Color accent{92, 188, 255, 255};
    const char* subText = "";
    switch (slot) {
        case Slot::Head: {
            const PartVitals& pv = player.parts[static_cast<int>(RobotPart::Head)];
            accent = partHealthColor(pv);
            subText = TextFormat("HP %.0f / %.0f", pv.health, pv.max);
            break;
        }
        case Slot::Torso: {
            const PartVitals& pv = player.parts[static_cast<int>(RobotPart::Torso)];
            accent = partHealthColor(pv);
            subText = TextFormat("HP %.0f / %.0f", pv.health, pv.max);
            break;
        }
        case Slot::LeftArm: {
            const PartVitals& pv = player.parts[static_cast<int>(RobotPart::ArmL)];
            accent = partHealthColor(pv);
            subText = TextFormat("HP %.0f / %.0f", pv.health, pv.max);
            break;
        }
        case Slot::RightArm: {
            const PartVitals& pv = player.parts[static_cast<int>(RobotPart::ArmR)];
            accent = partHealthColor(pv);
            subText = TextFormat("HP %.0f / %.0f", pv.health, pv.max);
            break;
        }
        case Slot::LeftLeg: {
            const PartVitals& pv = player.parts[static_cast<int>(RobotPart::LegL)];
            accent = partHealthColor(pv);
            subText = TextFormat("HP %.0f / %.0f", pv.health, pv.max);
            break;
        }
        case Slot::RightLeg: {
            const PartVitals& pv = player.parts[static_cast<int>(RobotPart::LegR)];
            accent = partHealthColor(pv);
            subText = TextFormat("HP %.0f / %.0f", pv.health, pv.max);
            break;
        }
        case Slot::Reactor:
            accent = Color{98, 225, 255, 255};
            subText = TextFormat("MAX %.0f | +%.1f/s",
                                 player.maxEnergy, player.energyRegenRate);
            break;
        case Slot::JumpJets:
            accent = Color{245, 184, 82, 255};
            subText = TextFormat("FUEL %.1fs | %.0f u/s^2",
                                 player.maxJumpjetFuel(), PlayerRobot::kJumpjetThrust);
            break;
        default:
            break;
    }

    drawStockPartIcon(slot, iconBox, accent);
    DrawText(stockPartName(slot, player.rig.build().partNames), textX, nameY, 12,
             Color{226, 236, 248, 255});
    DrawText(subText, textX, subY, 11, accent);
}

void MechLoadout::drawSkillsView(const Layout& layout, const SkillSystem* skills,
                                 Vector2 mouse) const {
    const int unspent = skills != nullptr ? skills->unspentPoints() : 0;

    // Top summary banner showing unspent skill points and progression rules.
    DrawRectangleRec(layout.skillsBanner, Color{16, 24, 38, 236});
    DrawRectangleLinesEx(layout.skillsBanner, 1.5f,
                         unspent > 0 ? Color{242, 192, 92, 235} : kSlotBorder);
    const Color ptsCol =
        unspent > 0 ? Color{255, 214, 102, 255} : Color{148, 168, 196, 225};
    DrawText(TextFormat("SKILL POINTS AVAILABLE: %d", unspent),
             static_cast<int>(layout.skillsBanner.x + 14.0f),
             static_cast<int>(layout.skillsBanner.y + 12.0f), 17, ptsCol);
    const char* ruleText = "+5 POINTS PER LEVEL UP  |  +/-10% EFFECT PER POINT";
    const int ruleW = MeasureText(ruleText, 12);
    DrawText(ruleText,
             static_cast<int>(layout.skillsBanner.x + layout.skillsBanner.width - ruleW - 14.0f),
             static_cast<int>(layout.skillsBanner.y + 15.0f), 12,
             Color{154, 190, 226, 225});

    // 9 skill upgrade rows.
    for (int i = 0; i < SkillSystem::kSkillCount; ++i) {
        const SkillId id = static_cast<SkillId>(i);
        const SkillDef& def = SkillSystem::skillDef(id);
        const int pts = skills != nullptr ? skills->points(id) : 0;
        const bool canUp = skills != nullptr && skills->canInvest(id);
        const bool maxed = pts >= def.maxPoints;
        const Rectangle& row = layout.skillRows[i];
        const Rectangle& btn = layout.skillPlusBtns[i];
        const bool rowHot = CheckCollisionPointRec(mouse, row);
        const bool btnHot = canUp && CheckCollisionPointRec(mouse, btn);

        DrawRectangleRec(row, rowHot ? Color{24, 35, 54, 240} : kSlotBg);
        DrawRectangleLinesEx(
            row, rowHot ? 1.5f : 1.1f,
            pts > 0 ? Color{88, 168, 235, 220} : kSlotBorder);

        const int textX = static_cast<int>(row.x + 14.0f);
        const int titleY = static_cast<int>(row.y + std::max(5.0f, row.height * 0.14f));
        const int descY = static_cast<int>(row.y + std::max(23.0f, row.height * 0.54f));

        // Skill name & description.
        DrawText(def.name, textX, titleY, 15, Color{234, 243, 255, 255});
        DrawText(def.description, textX, descY, 11, Color{148, 178, 212, 220});

        // Right-aligned live rank + current +/-% bonus readout.
        const std::string bonus = skills != nullptr ? skills->formatBonus(id) : "+0%";
        const char* rankText =
            def.maxPoints < 50 ? TextFormat("PTS: %d / %d", pts, def.maxPoints)
                               : TextFormat("PTS: %d", pts);
        const float statRight = btn.x - 16.0f;
        const int rankW = MeasureText(rankText, 13);
        const int bonusW = MeasureText(bonus.c_str(), 12);
        DrawText(rankText, static_cast<int>(statRight - rankW), titleY, 13,
                 pts > 0 ? Color{255, 212, 108, 255} : Color{150, 170, 198, 215});
        DrawText(bonus.c_str(), static_cast<int>(statRight - bonusW), descY, 12,
                 pts > 0 ? Color{104, 236, 172, 255} : Color{122, 146, 174, 200});

        // [ +1 ] upgrade button.
        const Color btnBg = maxed ? Color{26, 36, 48, 210}
                                  : (canUp ? (btnHot ? Color{48, 152, 102, 248}
                                                     : Color{30, 98, 68, 240})
                                           : Color{24, 30, 42, 210});
        const Color btnBorder = maxed ? Color{96, 152, 212, 185}
                                      : (canUp ? (btnHot ? Color{134, 255, 184, 255}
                                                         : Color{90, 226, 152, 235})
                                               : Color{64, 78, 98, 165});
        const char* btnLabel = maxed ? "MAX" : "+ 10%";
        const Color btnText = maxed ? Color{120, 192, 245, 225}
                                    : (canUp ? WHITE : Color{112, 126, 146, 185});
        DrawRectangleRec(btn, btnBg);
        DrawRectangleLinesEx(btn, canUp ? 1.6f : 1.0f, btnBorder);
        const int bw = MeasureText(btnLabel, 13);
        DrawText(btnLabel,
                 static_cast<int>(btn.x + (btn.width - bw) * 0.5f),
                 static_cast<int>(btn.y + (btn.height - 13.0f) * 0.5f),
                 13, btnText);
    }
}

void MechLoadout::drawTooltip(const PlayerRobot& player, const Inventory& inventory,
                              const SkillSystem* skills, const Layout& layout,
                              Vector2 mouse) const {
    if (dragSource_ != DragSource::None) return;

    int hoverLoadout = hitTestLoadoutSlot(layout, mouse);
    if (hoverLoadout < 0 && forcedHoverSlot_ >= 0 &&
        forcedHoverSlot_ < static_cast<int>(Slot::Count)) {
        hoverLoadout = forcedHoverSlot_;
        const Rectangle& sr = layout.slots[hoverLoadout];
        mouse = Vector2{sr.x + sr.width * 0.5f, sr.y + sr.height * 0.5f};
    }

    int hoverInv = (hoverLoadout < 0 && inventory.isOpen()) ? inventory.hitTestSlot(mouse) : -1;
    if (hoverLoadout < 0 && hoverInv < 0) return;

    const char* title = "";
    const char* subtitle = "";
    std::string lines[4];
    int lineCount = 0;
    Color accent{112, 212, 255, 255};

    const auto fillWeaponTooltip = [&](ItemId item) {
        const ItemDef& def = Inventory::itemDef(item);
        title = def.name;
        subtitle = def.shoulderWeapon
                       ? "SHOULDER WEAPON"
                       : (def.twoHanded ? "TWO-HANDED WEAPON (BOTH HANDS)" : "ONE-HANDED WEAPON");
        accent = def.accent;
        if (isRocketPodItem(item)) {
            const bool mk2 = (item == ItemId::ShoulderRocketPodMk2);
            const float dmg =
                def.weaponDamage * (skills ? skills->weaponDamageMultiplier() : 1.0f);
            const float splash =
                (mk2 ? 14.0f : 10.0f) * (skills ? skills->weaponDamageMultiplier() : 1.0f);
            const float cd =
                (mk2 ? 2.5f : 3.0f) * (skills ? skills->kineticReloadMultiplier() : 1.0f);
            lines[lineCount++] = TextFormat("ENERGY USE: 0.0 (%.2fs RELOAD)", cd);
            lines[lineCount++] = TextFormat("DAMAGE: %.1f DIRECT (+%.1f SPLASH)", dmg, splash);
            lines[lineCount++] = TextFormat("RANGE: %.0f UNITS", def.weaponRange);
        } else if (item == ItemId::ShoulderMissilePod) {
            const float dmg =
                def.weaponDamage * (skills ? skills->weaponDamageMultiplier() : 1.0f);
            const float splash =
                8.0f * (skills ? skills->weaponDamageMultiplier() : 1.0f);
            const float cd =
                6.0f * (skills ? skills->kineticReloadMultiplier() : 1.0f);
            lines[lineCount++] = TextFormat("ENERGY USE: 0.0 (%.2fs RELOAD)", cd);
            lines[lineCount++] = TextFormat("DAMAGE: %.1f x 3 SALVO (+%.1f SPLASH)", dmg, splash);
            lines[lineCount++] = TextFormat("RANGE: %.0f UNITS  (3.0s LOCK-ON)", def.weaponRange);
            lines[lineCount++] = "FIRE: MIDDLE MOUSE CLICK (LOCKED)";
        } else {
            const float cost =
                def.weaponEnergyUse * (skills ? skills->laserEnergyCostMultiplier() : 1.0f);
            const float dmg =
                def.weaponDamage * (skills ? skills->weaponDamageMultiplier() : 1.0f);
            const float aimRng =
                def.weaponRange * (skills ? skills->aimedRangeMultiplier() : 1.0f);
            lines[lineCount++] = TextFormat("ENERGY USE: %.2f / SHOT", cost);
            lines[lineCount++] = TextFormat("DAMAGE: %.1f", dmg);
            if (skills && skills->points(SkillId::ArmCircuits) > 0) {
                lines[lineCount++] =
                    TextFormat("RANGE: %.0fu (%.0fu AIMED)", def.weaponRange, aimRng);
            } else {
                lines[lineCount++] = TextFormat("RANGE: %.0f UNITS", def.weaponRange);
            }
        }
        lines[lineCount++] = TextFormat("WEIGHT: %.1f TONS", def.unitWeightTons);
    };

    if (hoverInv >= 0) {
        const InventorySlot s = inventory.slots()[static_cast<size_t>(hoverInv)];
        if (s.empty()) return;
        const ItemDef& def = Inventory::itemDef(s.id);
        if (def.isWeapon) {
            fillWeaponTooltip(s.id);
        } else if (s.id == ItemId::Steel) {
            title = def.name;
            subtitle = "REFINED ALLOY (2X SCRAP VALUE)";
            accent = def.accent;
            lines[lineCount++] = TextFormat("STACK WEIGHT: %.2f / %.1f TONS",
                                            s.weightTons, def.maxStackTons);
            lines[lineCount++] = TextFormat("REPAIR VALUE: %.2f SCRAP TONS (2X)",
                                            s.weightTons * Inventory::kSteelScrapMultiplier);
            lines[lineCount++] = "COUNTS DOUBLE AT REPAIR BAYS";
        } else if (def.isMechPart) {
            title = def.name;
            subtitle = "ALLY FACTORY MECH PART";
            accent = def.accent;
            if (s.id == ItemId::PartReactor) {
                lines[lineCount++] = "MAX ENERGY: 50 | REGEN: 7.0/s";
            } else if (s.id == ItemId::PartJumpJets) {
                lines[lineCount++] = "JUMP FUEL: 5.0s | THRUST: 34 u/s^2";
            } else {
                lines[lineCount++] = TextFormat("HIT POINTS: %.0f HP", def.weaponDamage);
            }
            lines[lineCount++] = TextFormat("WEIGHT: %.1f TONS", def.unitWeightTons);
            lines[lineCount++] = "INSTALL AT BASEMENT ALLY FACTORY";
        } else {
            title = def.name;
            subtitle = "SALVAGE MATERIAL";
            accent = def.accent;
            lines[lineCount++] = TextFormat("STACK WEIGHT: %.1f / %.1f TONS",
                                            s.weightTons, def.maxStackTons);
            lines[lineCount++] = "USED AT REPAIR BAYS";
        }
    } else {
        const Slot slot = static_cast<Slot>(hoverLoadout);
        if (isWeaponSlot(slot)) {
            const ItemId item = weaponInSlot(slot);
            if (item == ItemId::None) {
                title = slotTitle(slot);
                subtitle = "EMPTY WEAPON HARDPOINT";
                lines[lineCount++] = isShoulderWeaponSlot(slot)
                                         ? "DRAG SHOULDER WEAPON FROM CARGO"
                                         : "DRAG PISTOL OR RIFLE FROM CARGO";
            } else {
                fillWeaponTooltip(item);
            }
        } else {
            title = stockPartName(slot, player.rig.build().partNames);
            subtitle = slotTitle(slot);
            const auto fillLimb = [&](RobotPart part) {
                const PartVitals& pv = player.parts[static_cast<int>(part)];
                accent = partHealthColor(pv);
                lines[lineCount++] = TextFormat("HIT POINTS: %.0f / %.0f HP", pv.health, pv.max);
                lines[lineCount++] = pv.destroyed
                                         ? "STATUS: DESTROYED (NEEDS REPAIR)"
                                         : (pv.health < pv.max ? "STATUS: DAMAGED" : "STATUS: OPERATIONAL");
            };
            switch (slot) {
                case Slot::Head:     fillLimb(RobotPart::Head); break;
                case Slot::Torso:    fillLimb(RobotPart::Torso); break;
                case Slot::LeftArm:  fillLimb(RobotPart::ArmL); break;
                case Slot::RightArm: fillLimb(RobotPart::ArmR); break;
                case Slot::LeftLeg:  fillLimb(RobotPart::LegL); break;
                case Slot::RightLeg: fillLimb(RobotPart::LegR); break;
                case Slot::Reactor:
                    accent = Color{98, 225, 255, 255};
                    lines[lineCount++] = TextFormat("MAX ENERGY: %.0f", player.maxEnergy);
                    lines[lineCount++] = TextFormat("ENERGY REGEN SPEED: %.1f / SEC",
                                                    player.energyRegenRate);
                    lines[lineCount++] = TextFormat("CURRENT CHARGE: %.0f / %.0f",
                                                    player.energy, player.maxEnergy);
                    break;
                case Slot::JumpJets:
                    accent = Color{245, 184, 82, 255};
                    lines[lineCount++] = TextFormat("JUMP FUEL AMOUNT: %.1f SEC",
                                                    player.maxJumpjetFuel());
                    lines[lineCount++] = TextFormat("PROPULSION POWER: %.1f u/s^2",
                                                    PlayerRobot::kJumpjetThrust);
                    lines[lineCount++] = TextFormat("CURRENT FUEL: %.1f / %.1f SEC",
                                                    player.jumpjetFuel(),
                                                    player.maxJumpjetFuel());
                    break;
                default:
                    break;
            }
        }
    }

    const float tipW = 266.0f;
    const float tipH = 54.0f + static_cast<float>(lineCount) * 20.0f;
    float tx = mouse.x + 18.0f;
    float ty = mouse.y + 14.0f;
    if (tx + tipW > static_cast<float>(GetScreenWidth()) - 10.0f) {
        tx = mouse.x - tipW - 14.0f;
    }
    if (ty + tipH > static_cast<float>(GetScreenHeight()) - 10.0f) {
        ty = static_cast<float>(GetScreenHeight()) - tipH - 10.0f;
    }
    tx = std::max(10.0f, tx);
    ty = std::max(10.0f, ty);

    const Rectangle tipRect{tx, ty, tipW, tipH};
    DrawRectangleRec(tipRect, Color{9, 13, 21, 248});
    DrawRectangleLinesEx(tipRect, 1.8f, accent);
    DrawText(title, static_cast<int>(tx + 10.0f), static_cast<int>(ty + 8.0f), 14, WHITE);
    DrawText(subtitle, static_cast<int>(tx + 10.0f), static_cast<int>(ty + 26.0f), 11, accent);
    DrawLine(static_cast<int>(tx + 10.0f), static_cast<int>(ty + 43.0f),
             static_cast<int>(tx + tipW - 10.0f), static_cast<int>(ty + 43.0f),
             Color{64, 88, 122, 170});

    for (int i = 0; i < lineCount; ++i) {
        DrawText(lines[i].c_str(), static_cast<int>(tx + 10.0f),
                 static_cast<int>(ty + 50.0f + static_cast<float>(i) * 20.0f),
                 12, Color{220, 232, 248, 255});
    }
}

void MechLoadout::draw(const PlayerRobot& player, const Inventory& inventory,
                       const SkillSystem* skills) const {
    if (!open_) return;

    const Layout layout = computeLayout();
    const Vector2 mouse = GetMousePosition();
    const int unspent = skills != nullptr ? skills->unspentPoints() : 0;

    // Main panel frame + top tab bar ([LOADOUT] / [SKILLS]).
    DrawRectangleRec(layout.panel, kPanelBg);
    DrawRectangleLinesEx(layout.panel, 2.0f, kPanelBorder);

    const auto drawTabBtn = [&](const Rectangle& r, const char* label, bool active,
                                bool highlight) {
        const bool hot = CheckCollisionPointRec(mouse, r);
        const Color bg = active ? Color{36, 72, 114, 248}
                                : (hot ? Color{26, 44, 70, 238} : Color{16, 23, 35, 230});
        const Color border = active
                                 ? Color{118, 214, 255, 255}
                                 : (highlight ? Color{245, 194, 86, 240}
                                              : (hot ? kSlotWeaponBorder : kSlotBorder));
        const Color txtCol = active ? WHITE
                                    : (highlight ? Color{255, 214, 108, 255}
                                                 : Color{176, 198, 226, 230});
        DrawRectangleRec(r, bg);
        DrawRectangleLinesEx(r, active ? 2.0f : 1.2f, border);
        const int tw = MeasureText(label, 14);
        DrawText(label, static_cast<int>(r.x + (r.width - tw) * 0.5f),
                 static_cast<int>(r.y + (r.height - 14.0f) * 0.5f), 14, txtCol);
    };

    drawTabBtn(layout.loadoutTab, "LOADOUT", activeTab_ == Tab::Loadout, false);
    const char* skillsLabel =
        unspent > 0 ? TextFormat("SKILLS (%d)", unspent) : "SKILLS";
    drawTabBtn(layout.skillsTab, skillsLabel, activeTab_ == Tab::Skills, unspent > 0);

    const char* hint = activeTab_ == Tab::Loadout
                           ? "[U] / [ESC] CLOSE  |  DRAG WEAPONS  |  HOVER PARTS FOR STATS"
                           : "[U] / [ESC] CLOSE  |  CLICK [+ 10%] TO INVEST SKILL POINTS";
    const int hintW = MeasureText(hint, 12);
    DrawText(hint, static_cast<int>(layout.panel.x + layout.panel.width - hintW - 18.0f),
             static_cast<int>(layout.panel.y + 19.0f), 12, Color{156, 186, 218, 220});
    DrawLine(static_cast<int>(layout.panel.x + 14.0f), static_cast<int>(layout.panel.y + 46.0f),
             static_cast<int>(layout.panel.x + layout.panel.width - 14.0f),
             static_cast<int>(layout.panel.y + 46.0f), Color{58, 96, 146, 180});

    if (activeTab_ == Tab::Skills) {
        drawSkillsView(layout, skills, mouse);
        DrawText("PILOT & CHASSIS UPGRADES", static_cast<int>(layout.panel.x + 18.0f),
                 static_cast<int>(layout.panel.y + layout.panel.height - 20.0f),
                 11, Color{124, 152, 186, 200});
        const char* rightFoot = "+5 SKILL POINTS PER LEVEL UP";
        DrawText(rightFoot,
                 static_cast<int>(layout.panel.x + layout.panel.width - 18.0f -
                                  MeasureText(rightFoot, 11)),
                 static_cast<int>(layout.panel.y + layout.panel.height - 20.0f),
                 11, Color{245, 198, 96, 220});
        return;
    }

    const int hoverSlot = hitTestLoadoutSlot(layout, mouse);

    // Center 2D robot image schematic.
    drawMechSchematic(layout.mechViewport, player);

    // Draw all 12 slots (6 left, 6 right).
    const bool dragging = dragSource_ != DragSource::None && dragItem_ != ItemId::None;
    for (int i = 0; i < static_cast<int>(Slot::Count); ++i) {
        const Slot slot = static_cast<Slot>(i);
        const bool isSrc =
            dragSource_ == DragSource::LoadoutSlot &&
            (dragLoadoutSlot_ == slot ||
             (isHandWeaponSlot(slot) && isHandWeaponSlot(dragLoadoutSlot_) && hasTwoHandedRifle()));
        const bool validTarget = dragging && isWeaponSlot(slot) && weaponFitsSlot(dragItem_, slot);
        const bool invalidTarget = dragging && isWeaponSlot(slot) && !weaponFitsSlot(dragItem_, slot);

        drawSlotCard(layout.slots[i], slot, player, skills, hoverSlot == i,
                     isSrc, validTarget, invalidTarget);
    }

    // Visual link bracket between LEFT HAND and RIGHT HAND when a 2H Rifle is equipped.
    if (hasTwoHandedRifle()) {
        const Rectangle& lh = layout.slots[static_cast<int>(Slot::LeftHand)];
        const Rectangle& rh = layout.slots[static_cast<int>(Slot::RightHand)];
        const float bx = lh.x - 5.0f;
        const float y0 = lh.y + 10.0f;
        const float y1 = rh.y + rh.height - 10.0f;
        DrawLineEx(Vector2{bx, y0}, Vector2{bx, y1}, 3.0f, Color{102, 232, 255, 235});
        DrawLineEx(Vector2{bx, y0}, Vector2{lh.x, y0}, 2.5f, Color{102, 232, 255, 235});
        DrawLineEx(Vector2{bx, y1}, Vector2{rh.x, y1}, 2.5f, Color{102, 232, 255, 235});
    }

    // Footer legend.
    DrawText("STOCK CHASSIS & INTERNALS", static_cast<int>(layout.panel.x + 18.0f),
             static_cast<int>(layout.panel.y + layout.panel.height - 20.0f),
             11, Color{124, 152, 186, 200});
    const char* rightFoot = "ARMOR & WEAPON HARDPOINTS";
    DrawText(rightFoot,
             static_cast<int>(layout.panel.x + layout.panel.width - 18.0f - MeasureText(rightFoot, 11)),
             static_cast<int>(layout.panel.y + layout.panel.height - 20.0f),
             11, Color{124, 204, 248, 210});

    // Floating weapon card while dragging with mouse.
    if (dragging) {
        const ItemDef& def = Inventory::itemDef(dragItem_);
        const Rectangle dragRect{dragMouse_.x - 30.0f, dragMouse_.y - 30.0f, 60.0f, 60.0f};
        DrawRectangleRec(dragRect, Color{18, 28, 44, 240});
        DrawRectangleLinesEx(dragRect, 2.0f, def.accent);
        drawWeaponIcon(dragItem_, dragRect, def.accent);
        DrawText(def.shortLabel, static_cast<int>(dragRect.x),
                 static_cast<int>(dragRect.y + dragRect.height + 4.0f), 11, WHITE);
    }

    // Hover stat tooltip rendered on top of everything.
    drawTooltip(player, inventory, skills, layout, mouse);
}
