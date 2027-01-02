#include "ui/MechLoadout.hpp"

#include "core/Input.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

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

// Retro-CRT palette matching AllyFactorySystem for the Small Robot Factory Refit Terminal.
constexpr Color kTermBg{6, 15, 13, 244};
constexpr Color kTermHeader{10, 26, 22, 248};
constexpr Color kTermBorder{64, 232, 162, 235};
constexpr Color kTermText{152, 250, 206, 255};
constexpr Color kTermMuted{86, 162, 132, 215};
constexpr Color kTermSlotBg{11, 24, 20, 232};
constexpr Color kTermSlotHover{18, 42, 34, 245};
constexpr Color kTermMissingBorder{236, 112, 68, 220};
constexpr Color kTermAmber{252, 192, 68, 255};
constexpr Color kTermDanger{245, 78, 76, 255};
constexpr Color kTermValid{92, 250, 158, 255};

int robotPartIndexForSlot(MechLoadout::Slot slot) {
    switch (slot) {
        case MechLoadout::Slot::Head:     return static_cast<int>(RobotPart::Head);
        case MechLoadout::Slot::Torso:    return static_cast<int>(RobotPart::Torso);
        case MechLoadout::Slot::LeftArm:  return static_cast<int>(RobotPart::ArmL);
        case MechLoadout::Slot::RightArm: return static_cast<int>(RobotPart::ArmR);
        case MechLoadout::Slot::LeftLeg:  return static_cast<int>(RobotPart::LegL);
        case MechLoadout::Slot::RightLeg: return static_cast<int>(RobotPart::LegR);
        default:                          return -1;
    }
}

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
        case MechLoadout::Slot::DashDrive:     return "DASH UNIT";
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
        case ItemId::LaserPistolT2:
            ui::drawPistolIcon(ix, iy, sz, accent);
            break;
        case ItemId::LaserRifle:
        case ItemId::LaserRifleMk2:
        case ItemId::LaserRifleT2:
            ui::drawRifleIcon(ix, iy, sz, accent);
            break;
        case ItemId::ShoulderRocketPod:
        case ItemId::ShoulderRocketPodMk2:
        case ItemId::ShoulderRocketPodT2:
            ui::drawRocketPodIcon(ix, iy, sz, accent);
            break;
        case ItemId::ShoulderMissilePod:
        case ItemId::ShoulderMissilePodT2:
            ui::drawMissilePodIcon(ix, iy, sz, accent);
            break;
        case ItemId::Steel:
            ui::drawSteelIcon(ix, iy, sz, accent);
            break;
        case ItemId::PartHead:
        case ItemId::PartHeadT2:
        case ItemId::PartHeadSR1:
        case ItemId::PartHeadSR1T2:
            ui::drawMechPartIcon(0, ix, iy, sz, accent);
            break;
        case ItemId::PartTorso:
        case ItemId::PartTorsoT2:
        case ItemId::PartTorsoSR1:
        case ItemId::PartTorsoSR1T2:
            ui::drawMechPartIcon(1, ix, iy, sz, accent);
            break;
        case ItemId::PartArm:
        case ItemId::PartArmT2:
        case ItemId::PartArmSR1:
        case ItemId::PartArmSR1T2:
            ui::drawMechPartIcon(2, ix, iy, sz, accent);
            break;
        case ItemId::PartLeg:
        case ItemId::PartLegT2:
        case ItemId::PartLegSR1:
        case ItemId::PartLegSR1T2:
            ui::drawMechPartIcon(3, ix, iy, sz, accent);
            break;
        case ItemId::PartReactor:
        case ItemId::PartReactorT2:
            ui::drawMechPartIcon(4, ix, iy, sz, accent);
            break;
        case ItemId::PartJumpJets:
        case ItemId::PartJumpJetsT2:
        case ItemId::PartJumpJetsSR1:
        case ItemId::PartJumpJetsSR1T2:
            ui::drawMechPartIcon(5, ix, iy, sz, accent);
            break;
        case ItemId::PartDashSR2:
        case ItemId::PartDashSR1:
        case ItemId::PartDashSR2T2:
        case ItemId::PartDashSR1T2:
            ui::drawMechPartIcon(6, ix, iy, sz, accent);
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

// Process-wide cache for the 4 match-invariant mech loadout portrait PNGs.
struct LoadoutPortraitCache {
    bool attempted = false;
    Texture2D sr1{};
    Texture2D sr2{};
    Texture2D sr1Rifle{};
    Texture2D sr2Rifle{};
};
LoadoutPortraitCache gLoadoutPortraits;
}  // namespace

void MechLoadout::releaseProcessCache() {
    if (IsWindowReady()) {
        if (gLoadoutPortraits.sr1.id != 0) UnloadTexture(gLoadoutPortraits.sr1);
        if (gLoadoutPortraits.sr2.id != 0) UnloadTexture(gLoadoutPortraits.sr2);
        if (gLoadoutPortraits.sr1Rifle.id != 0) UnloadTexture(gLoadoutPortraits.sr1Rifle);
        if (gLoadoutPortraits.sr2Rifle.id != 0) UnloadTexture(gLoadoutPortraits.sr2Rifle);
    }
    gLoadoutPortraits = LoadoutPortraitCache{};
}

MechLoadout::~MechLoadout() {
    unloadPortraits();
}

void MechLoadout::unloadPortraits() {
    // Portraits stay resident in gLoadoutPortraits across match restarts.
    sr1Portrait_ = Texture2D{};
    sr2Portrait_ = Texture2D{};
    sr1RiflePortrait_ = Texture2D{};
    sr2RiflePortrait_ = Texture2D{};
    portraitsAttempted_ = false;
}

void MechLoadout::ensurePortraitTextures() const {
    if (portraitsAttempted_ || !IsWindowReady()) return;
    portraitsAttempted_ = true;
    if (!gLoadoutPortraits.attempted) {
        gLoadoutPortraits.attempted = true;
        gLoadoutPortraits.sr1 = loadLoadoutPortrait("mech_sr1.png");
        gLoadoutPortraits.sr2 = loadLoadoutPortrait("mech_sr2.png");
        gLoadoutPortraits.sr1Rifle = loadLoadoutPortrait("mech_sr1_rifle.png");
        gLoadoutPortraits.sr2Rifle = loadLoadoutPortrait("mech_sr2_rifle.png");
    }
    sr1Portrait_ = gLoadoutPortraits.sr1;
    sr2Portrait_ = gLoadoutPortraits.sr2;
    sr1RiflePortrait_ = gLoadoutPortraits.sr1Rifle;
    sr2RiflePortrait_ = gLoadoutPortraits.sr2Rifle;
}

void MechLoadout::resetToStock(RobotClass chassis) {
    if (chassis == RobotClass::ScoutSR1) {
        // SR1 Recon starts with dedicated SR1 chassis & internal parts, a single
        // handgun gripped with both hands, left-shoulder rocket, & right-shoulder missile.
        headPart_ = ItemId::PartHeadSR1;
        torsoPart_ = ItemId::PartTorsoSR1;
        leftArmPart_ = ItemId::PartArmSR1;
        rightArmPart_ = ItemId::PartArmSR1;
        leftLegPart_ = ItemId::PartLegSR1;
        rightLegPart_ = ItemId::PartLegSR1;
        reactorPart_ = ItemId::PartReactor;
        jumpJetsPart_ = ItemId::PartJumpJetsSR1;
        leftHand_ = ItemId::None;
        rightHand_ = ItemId::LaserPistol;
        leftShoulder_ = ItemId::ShoulderRocketPod;
        rightShoulder_ = ItemId::ShoulderMissilePod;
        dashUnit_ = ItemId::PartDashSR1;
    } else if (chassis == RobotClass::SmallSR3) {
        // SR3 Heavy Small starts with armored SR2-class frame parts, dual pistols,
        // shoulder-mounted 3-cell homing missile pods on BOTH shoulders, and heavy dash drive.
        headPart_ = ItemId::PartHead;
        torsoPart_ = ItemId::PartTorso;
        leftArmPart_ = ItemId::PartArm;
        rightArmPart_ = ItemId::PartArm;
        leftLegPart_ = ItemId::PartLeg;
        rightLegPart_ = ItemId::PartLeg;
        reactorPart_ = ItemId::PartReactor;
        jumpJetsPart_ = ItemId::PartJumpJets;
        leftHand_ = ItemId::LaserPistol;
        rightHand_ = ItemId::LaserPistol;
        leftShoulder_ = ItemId::ShoulderMissilePod;
        rightShoulder_ = ItemId::ShoulderMissilePod;
        dashUnit_ = ItemId::PartDashSR2;
    } else {
        // SR2 Standard starts with SR2 chassis parts, dual pistols, a right-shoulder
        // rocket pod, a left-shoulder 3-cell homing missile pod, and the SR2 Dash Drive.
        headPart_ = ItemId::PartHead;
        torsoPart_ = ItemId::PartTorso;
        leftArmPart_ = ItemId::PartArm;
        rightArmPart_ = ItemId::PartArm;
        leftLegPart_ = ItemId::PartLeg;
        rightLegPart_ = ItemId::PartLeg;
        reactorPart_ = ItemId::PartReactor;
        jumpJetsPart_ = ItemId::PartJumpJets;
        leftHand_ = ItemId::LaserPistol;
        rightHand_ = ItemId::LaserPistol;
        leftShoulder_ = ItemId::ShoulderMissilePod;
        rightShoulder_ = ItemId::ShoulderRocketPod;
        dashUnit_ = (chassis == RobotClass::Titan) ? ItemId::None : ItemId::PartDashSR2;
    }
    factoryTerminalMode_ = false;
    factoryWarningOpen_ = false;
    factoryStatus_.clear();
    factoryStatusError_ = false;
    dragSource_ = DragSource::None;
    dragItem_ = ItemId::None;
    dragInventoryIndex_ = -1;
}

void MechLoadout::setOpen(bool open) {
    open_ = open;
    factoryTerminalMode_ = false;
    factoryWarningOpen_ = false;
    if (!open_) {
        dragSource_ = DragSource::None;
        dragItem_ = ItemId::None;
        dragInventoryIndex_ = -1;
    }
}

void MechLoadout::openFactoryTerminal(const char* factoryTitle) {
    open_ = true;
    factoryTerminalMode_ = true;
    factoryWarningOpen_ = false;
    activeTab_ = Tab::Loadout;
    factoryTitle_ = (factoryTitle != nullptr && factoryTitle[0] != '\0')
                        ? factoryTitle
                        : "SMALL ROBOT FACTORY";
    factoryStatus_.clear();
    factoryStatusError_ = false;
    dragSource_ = DragSource::None;
    dragItem_ = ItemId::None;
    dragInventoryIndex_ = -1;
}

void MechLoadout::closeFactoryTerminal() {
    open_ = false;
    factoryTerminalMode_ = false;
    factoryWarningOpen_ = false;
    dragSource_ = DragSource::None;
    dragItem_ = ItemId::None;
    dragInventoryIndex_ = -1;
}

bool MechLoadout::hasRequiredCoreParts() const {
    return isHeadPartItem(headPart_) &&
           isTorsoPartItem(torsoPart_) &&
           isReactorPartItem(reactorPart_);
}

std::string MechLoadout::missingCorePartsSummary() const {
    static constexpr Slot kCore[3] = {Slot::Head, Slot::Torso, Slot::Reactor};
    std::string out;
    for (Slot s : kCore) {
        if (partInSlot(s) == ItemId::None) {
            if (!out.empty()) out += ", ";
            out += slotTitle(s);
        }
    }
    return out;
}

bool MechLoadout::hasMissingOptionalParts() const {
    static constexpr Slot kOpt[10] = {
        Slot::LeftArm, Slot::RightArm, Slot::LeftLeg, Slot::RightLeg,
        Slot::JumpJets, Slot::DashDrive,
        Slot::LeftShoulder, Slot::RightShoulder, Slot::LeftHand, Slot::RightHand,
    };
    for (Slot s : kOpt) {
        if (partInSlot(s) == ItemId::None) return true;
    }
    return false;
}

std::string MechLoadout::missingOptionalPartsSummary() const {
    static constexpr Slot kOpt[10] = {
        Slot::LeftArm, Slot::RightArm, Slot::LeftLeg, Slot::RightLeg,
        Slot::JumpJets, Slot::DashDrive,
        Slot::LeftShoulder, Slot::RightShoulder, Slot::LeftHand, Slot::RightHand,
    };
    std::string out;
    for (Slot s : kOpt) {
        if (partInSlot(s) == ItemId::None) {
            if (!out.empty()) out += ", ";
            out += slotTitle(s);
        }
    }
    return out;
}

bool MechLoadout::requestCloseFactoryTerminal(std::string* messageOut) {
    if (!factoryTerminalMode_) {
        setOpen(false);
        return true;
    }
    if (!hasRequiredCoreParts()) {
        factoryStatusError_ = true;
        factoryStatus_ = "MISSING CORE PARTS: " + missingCorePartsSummary();
        factoryWarningOpen_ = false;
        if (messageOut != nullptr) *messageOut = factoryStatus_;
        return false;
    }
    if (hasMissingOptionalParts()) {
        factoryWarningOpen_ = true;
        factoryStatusError_ = false;
        factoryStatus_ = "OPTIONAL PARTS MISSING - CONFIRM PROCEED";
        if (messageOut != nullptr) *messageOut = factoryStatus_;
        return false;
    }
    closeFactoryTerminal();
    return true;
}

bool MechLoadout::confirmCloseFactoryTerminal() {
    factoryWarningOpen_ = false;
    if (!hasRequiredCoreParts()) return false;
    closeFactoryTerminal();
    return true;
}

ItemId MechLoadout::partInSlot(Slot slot) const {
    return weaponInSlot(slot);
}

std::array<ItemId, 9> MechLoadout::captureChassisAndInternalParts() const {
    return {headPart_, torsoPart_, leftArmPart_, rightArmPart_,
            leftLegPart_, rightLegPart_, reactorPart_, jumpJetsPart_, dashUnit_};
}

void MechLoadout::restoreChassisAndInternalParts(const std::array<ItemId, 9>& parts) {
    headPart_     = isHeadPartItem(parts[0]) ? parts[0] : ItemId::None;
    torsoPart_    = isTorsoPartItem(parts[1]) ? parts[1] : ItemId::None;
    leftArmPart_  = isArmPartItem(parts[2]) ? parts[2] : ItemId::None;
    rightArmPart_ = isArmPartItem(parts[3]) ? parts[3] : ItemId::None;
    leftLegPart_  = isLegPartItem(parts[4]) ? parts[4] : ItemId::None;
    rightLegPart_ = isLegPartItem(parts[5]) ? parts[5] : ItemId::None;
    reactorPart_  = isReactorPartItem(parts[6]) ? parts[6] : ItemId::None;
    jumpJetsPart_ = isJumpJetsPartItem(parts[7]) ? parts[7] : ItemId::None;
    dashUnit_     = isDashPartItem(parts[8]) ? parts[8] : ItemId::None;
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
    player.rig.setShoulderMissiles(isMissilePodItem(rightShoulder_),
                                   isMissilePodItem(leftShoulder_));
    DashPartSpec dashSpec = dashPartSpecForItem(dashUnit_);
    if (player.rig.build().robotClass == RobotClass::SmallSR3 && dashSpec.enabled) {
        // SR3 heavy armor plating reduces dash speed & distance by 30% relative to SR2.
        dashSpec.speedUnitsPerSec *= 0.70f;
        dashSpec.maxDistanceUnits *= 0.70f;
    }
    player.setDashPart(dashSpec);
    player.setJumpJetsInstalled(isJumpJetsPartItem(jumpJetsPart_));

    // Apply Tier 1 / Tier 2 (+20% all stats) bonuses from installed chassis & internal parts.
    RobotPartTiers tiers{};
    tiers.head = Inventory::isTier2Item(headPart_) ? 2 : 1;
    tiers.torso = Inventory::isTier2Item(torsoPart_) ? 2 : 1;
    tiers.armL = Inventory::isTier2Item(leftArmPart_) ? 2 : 1;
    tiers.armR = Inventory::isTier2Item(rightArmPart_) ? 2 : 1;
    tiers.legL = Inventory::isTier2Item(leftLegPart_) ? 2 : 1;
    tiers.legR = Inventory::isTier2Item(rightLegPart_) ? 2 : 1;
    tiers.reactor = Inventory::isTier2Item(reactorPart_) ? 2 : 1;
    tiers.jumpJets = Inventory::isTier2Item(jumpJetsPart_) ? 2 : 1;
    tiers.dash = Inventory::isTier2Item(dashUnit_) ? 2 : 1;
    tiers.handWeapon =
        (Inventory::isTier2Item(leftHand_) || Inventory::isTier2Item(rightHand_)) ? 2 : 1;
    tiers.shoulderRocket = (hasTier2ShoulderRocket() || hasMk2ShoulderRocket()) ? 2 : 1;
    tiers.shoulderMissile = hasTier2ShoulderMissile() ? 2 : 1;
    player.setPartTierBonuses(tiers, /*preserveCurrentHp=*/false);

    // Sync removable chassis parts (arms, legs, head, torso) onto the live rig & vitals.
    player.rig.partHidden[static_cast<int>(RobotPart::Head)] = (headPart_ == ItemId::None);
    player.rig.partHidden[static_cast<int>(RobotPart::Torso)] = (torsoPart_ == ItemId::None);

    const auto syncLimb = [&](ItemId partItem, RobotPart rp, bool isArm, int sideIdx) {
        const int idx = static_cast<int>(rp);
        if (partItem == ItemId::None) {
            player.rig.partHidden[idx] = true;
            if (isArm) player.rig.armDestroyed[sideIdx] = true;
            else       player.rig.legDestroyed[sideIdx] = true;
            player.parts[idx].health = 0.0f;
            player.parts[idx].destroyed = true;
        } else if (player.rig.partHidden[idx]) {
            // Re-installed after removal at a Small Robot Factory: restore full HP.
            player.rig.partHidden[idx] = false;
            if (isArm) player.rig.armDestroyed[sideIdx] = false;
            else       player.rig.legDestroyed[sideIdx] = false;
            player.parts[idx].health = player.parts[idx].max;
            player.parts[idx].destroyed = false;
        }
    };
    syncLimb(leftArmPart_, RobotPart::ArmL, true, 0);
    syncLimb(rightArmPart_, RobotPart::ArmR, true, 1);
    syncLimb(leftLegPart_, RobotPart::LegL, false, 0);
    syncLimb(rightLegPart_, RobotPart::LegR, false, 1);
}

void MechLoadout::applyInstalledPartVitals(Slot slot, PlayerRobot& player) {
    const int pIdx = robotPartIndexForSlot(slot);
    if (pIdx < 0) return;
    player.rig.partHidden[pIdx] = false;
    player.parts[pIdx].health = player.parts[pIdx].max;
    player.parts[pIdx].destroyed = false;
    if (slot == Slot::LeftArm)  player.rig.armDestroyed[0] = false;
    if (slot == Slot::RightArm) player.rig.armDestroyed[1] = false;
    if (slot == Slot::LeftLeg)  player.rig.legDestroyed[0] = false;
    if (slot == Slot::RightLeg) player.rig.legDestroyed[1] = false;
    if (slot == Slot::Torso && player.health > 0.0f) {
        player.health = player.parts[pIdx].max;
    }
}

bool MechLoadout::isWeaponSlot(Slot slot) {
    return isHandWeaponSlot(slot) || isShoulderWeaponSlot(slot);
}

bool MechLoadout::isChassisPartSlot(Slot slot) {
    return slot == Slot::Head || slot == Slot::Torso ||
           slot == Slot::LeftArm || slot == Slot::RightArm ||
           slot == Slot::LeftLeg || slot == Slot::RightLeg;
}

bool MechLoadout::isInternalPartSlot(Slot slot) {
    return slot == Slot::Reactor || slot == Slot::JumpJets || slot == Slot::DashDrive;
}

bool MechLoadout::isFactoryOnlySlot(Slot slot) {
    return isChassisPartSlot(slot) || isInternalPartSlot(slot);
}

bool MechLoadout::isEquippableSlot(Slot slot) {
    return isWeaponSlot(slot) || isFactoryOnlySlot(slot);
}

bool MechLoadout::canEditSlotNow(Slot slot, bool allowFactoryParts) const {
    if (isWeaponSlot(slot)) return true;
    if (isFactoryOnlySlot(slot)) return factoryTerminalMode_ || allowFactoryParts;
    return false;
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

bool MechLoadout::itemFitsSlot(ItemId item, Slot slot) {
    switch (slot) {
        case Slot::Head:      return isHeadPartItem(item);
        case Slot::Torso:     return isTorsoPartItem(item);
        case Slot::LeftArm:
        case Slot::RightArm:  return isArmPartItem(item);
        case Slot::LeftLeg:
        case Slot::RightLeg:  return isLegPartItem(item);
        case Slot::Reactor:   return isReactorPartItem(item);
        case Slot::JumpJets:  return isJumpJetsPartItem(item);
        case Slot::DashDrive: return isDashPartItem(item);
        default:              return weaponFitsSlot(item, slot);
    }
}

MechLoadout::Slot MechLoadout::bestEquipSlotFor(ItemId item) const {
    if (isHeadPartItem(item)) return Slot::Head;
    if (isTorsoPartItem(item)) return Slot::Torso;
    if (isArmPartItem(item)) {
        if (leftArmPart_ == ItemId::None) return Slot::LeftArm;
        if (rightArmPart_ == ItemId::None) return Slot::RightArm;
        if (!Inventory::isTier2Item(leftArmPart_) && Inventory::isTier2Item(item)) return Slot::LeftArm;
        if (!Inventory::isTier2Item(rightArmPart_) && Inventory::isTier2Item(item)) return Slot::RightArm;
        return Slot::LeftArm;
    }
    if (isLegPartItem(item)) {
        if (leftLegPart_ == ItemId::None) return Slot::LeftLeg;
        if (rightLegPart_ == ItemId::None) return Slot::RightLeg;
        if (!Inventory::isTier2Item(leftLegPart_) && Inventory::isTier2Item(item)) return Slot::LeftLeg;
        if (!Inventory::isTier2Item(rightLegPart_) && Inventory::isTier2Item(item)) return Slot::RightLeg;
        return Slot::LeftLeg;
    }
    if (isReactorPartItem(item)) return Slot::Reactor;
    if (isJumpJetsPartItem(item)) return Slot::JumpJets;
    if (isDashPartItem(item)) return Slot::DashDrive;
    const ItemDef& def = Inventory::itemDef(item);
    if (def.shoulderWeapon) {
        if (rightShoulder_ == ItemId::None) return Slot::RightShoulder;
        if (leftShoulder_ == ItemId::None) return Slot::LeftShoulder;
        // Prefer upgrading an existing weapon of the same weapon family (e.g. Missile T2
        // replacing Missile T1 on Left Shoulder rather than overwriting a Rocket Pod),
        // while equipping an identical second pod onto the other shoulder instead of a no-op swap.
        const bool upgradeRight =
            rightShoulder_ != item &&
            ((isMissilePodItem(item) && isMissilePodItem(rightShoulder_)) ||
             (isRocketPodItem(item) && isRocketPodItem(rightShoulder_)));
        const bool upgradeLeft =
            leftShoulder_ != item &&
            ((isMissilePodItem(item) && isMissilePodItem(leftShoulder_)) ||
             (isRocketPodItem(item) && isRocketPodItem(leftShoulder_)));
        if (upgradeRight && !upgradeLeft) return Slot::RightShoulder;
        if (upgradeLeft && !upgradeRight) return Slot::LeftShoulder;
        if (rightShoulder_ == item && leftShoulder_ != item) return Slot::LeftShoulder;
        if (leftShoulder_ == item && rightShoulder_ != item) return Slot::RightShoulder;
        return Slot::RightShoulder;
    }
    if (def.twoHanded) {
        return Slot::LeftHand;  // occupies both LeftHand and RightHand
    }
    // One-handed weapon: prefer an empty hand, then replace a lower-tier/different pistol
    // so equipping a second upgraded pistol fills the off-hand instead of swapping with itself!
    if (rightHand_ == ItemId::None) return Slot::RightHand;
    if (leftHand_ == ItemId::None) return Slot::LeftHand;
    if (rightHand_ == item && leftHand_ != item) return Slot::LeftHand;
    if (leftHand_ == item && rightHand_ != item) return Slot::RightHand;
    if (Inventory::itemDef(leftHand_).tier < Inventory::itemDef(rightHand_).tier) {
        return Slot::LeftHand;
    }
    return Slot::RightHand;
}

const char* MechLoadout::equipActionLabelFor(ItemId item) const {
    const ItemDef& def = Inventory::itemDef(item);
    if (def.isMechPart || isDashPartItem(item)) {
        if (!factoryTerminalMode_) return "FACTORY ONLY [E]";
        const Slot target = bestEquipSlotFor(item);
        switch (target) {
            case Slot::Head:      return "INSTALL (HEAD)";
            case Slot::Torso:     return "INSTALL (TORSO)";
            case Slot::LeftArm:   return "INSTALL (LEFT ARM)";
            case Slot::RightArm:  return "INSTALL (RIGHT ARM)";
            case Slot::LeftLeg:   return "INSTALL (LEFT LEG)";
            case Slot::RightLeg:  return "INSTALL (RIGHT LEG)";
            case Slot::Reactor:   return "INSTALL (REACTOR)";
            case Slot::JumpJets:  return "INSTALL (JUMP JETS)";
            case Slot::DashDrive: return "INSTALL (DASH UNIT)";
            default:              return "INSTALL PART";
        }
    }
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
                                             std::string* messageOut,
                                             bool allowFactoryParts) {
    const int headIdx = inventory.resolveHeadSlot(invSlotIdx);
    if (headIdx < 0) return false;
    const InventorySlot src = inventory.slots()[static_cast<size_t>(headIdx)];
    if (src.empty()) return false;
    Slot target = bestEquipSlotFor(src.id);
    // Prefer replacing a combat-destroyed arm/leg when installing a spare limb!
    if (isArmPartItem(src.id)) {
        if (leftArmPart_ == ItemId::None ||
            player.parts[static_cast<int>(RobotPart::ArmL)].destroyed) {
            target = Slot::LeftArm;
        } else if (rightArmPart_ == ItemId::None ||
                   player.parts[static_cast<int>(RobotPart::ArmR)].destroyed) {
            target = Slot::RightArm;
        }
    } else if (isLegPartItem(src.id)) {
        if (leftLegPart_ == ItemId::None ||
            player.parts[static_cast<int>(RobotPart::LegL)].destroyed) {
            target = Slot::LeftLeg;
        } else if (rightLegPart_ == ItemId::None ||
                   player.parts[static_cast<int>(RobotPart::LegR)].destroyed) {
            target = Slot::RightLeg;
        }
    }
    const bool ok = equipFromInventorySlot(headIdx, target, inventory, messageOut,
                                           allowFactoryParts, &player);
    if (ok) {
        syncToRobot(player);
    }
    return ok;
}

ItemId MechLoadout::weaponInSlot(Slot slot) const {
    switch (slot) {
        case Slot::Head:          return headPart_;
        case Slot::Torso:         return torsoPart_;
        case Slot::LeftArm:       return leftArmPart_;
        case Slot::RightArm:      return rightArmPart_;
        case Slot::LeftLeg:       return leftLegPart_;
        case Slot::RightLeg:      return rightLegPart_;
        case Slot::Reactor:       return reactorPart_;
        case Slot::JumpJets:      return jumpJetsPart_;
        case Slot::DashDrive:     return dashUnit_;
        case Slot::LeftHand:      return leftHand_;
        case Slot::RightHand:     return rightHand_;
        case Slot::LeftShoulder:  return leftShoulder_;
        case Slot::RightShoulder: return rightShoulder_;
        case Slot::Count:         break;
    }
    return ItemId::None;
}

void MechLoadout::setWeaponInSlot(Slot slot, ItemId item) {
    switch (slot) {
        case Slot::Head:          headPart_ = item; break;
        case Slot::Torso:         torsoPart_ = item; break;
        case Slot::LeftArm:       leftArmPart_ = item; break;
        case Slot::RightArm:      rightArmPart_ = item; break;
        case Slot::LeftLeg:       leftLegPart_ = item; break;
        case Slot::RightLeg:      rightLegPart_ = item; break;
        case Slot::Reactor:       reactorPart_ = item; break;
        case Slot::JumpJets:      jumpJetsPart_ = item; break;
        case Slot::DashDrive:     dashUnit_ = item; break;
        case Slot::LeftHand:      leftHand_ = item; break;
        case Slot::RightHand:     rightHand_ = item; break;
        case Slot::LeftShoulder:  leftShoulder_ = item; break;
        case Slot::RightShoulder: rightShoulder_ = item; break;
        case Slot::Count:         break;
    }
}

bool MechLoadout::equipFromInventorySlot(int invSlotIdx, Slot targetSlot,
                                         Inventory& inventory,
                                         std::string* messageOut,
                                         bool allowFactoryParts,
                                         PlayerRobot* player) {
    const int headIdx = inventory.resolveHeadSlot(invSlotIdx);
    if (headIdx < 0) return false;
    const InventorySlot src = inventory.slots()[static_cast<size_t>(headIdx)];
    if (src.empty()) return false;

    if (!canEditSlotNow(targetSlot, allowFactoryParts)) {
        if (messageOut != nullptr) {
            *messageOut = "VISIT A SMALL ROBOT FACTORY [E] TO CHANGE PARTS";
        }
        return false;
    }
    if (!itemFitsSlot(src.id, targetSlot)) {
        if (messageOut != nullptr) {
            *messageOut = isFactoryOnlySlot(targetSlot)
                              ? "PART DOES NOT FIT THIS SLOT"
                              : "INCOMPATIBLE WEAPON SLOT";
        }
        if (factoryTerminalMode_) {
            factoryStatusError_ = true;
            factoryStatus_ = "PART DOES NOT FIT THIS SLOT";
        }
        return false;
    }

    const ItemId newItem = src.id;
    const ItemDef& newDef = Inventory::itemDef(newItem);

    // Gather displaced items that must return to Inventory.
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
        // Do not salvage a combat-destroyed limb back into Inventory when replacing it.
        bool destroyedLimb = false;
        const int pIdx = robotPartIndexForSlot(targetSlot);
        if (player != nullptr && pIdx >= 0 && !player->rig.partHidden[pIdx] &&
            player->parts[pIdx].destroyed) {
            destroyedLimb = true;
        }
        if (cur != ItemId::None && !destroyedLimb) {
            displaced[displacedCount++] = cur;
        }
    }

    // Temporarily vacate source slot (and all its multi-slot continuations) and
    // verify Inventory has enough free slots & weight for the displaced item(s).
    const float srcWeight = src.weightTons;
    inventory.clearSlot(headIdx);

    int displacedSlots = 0;
    float displacedWeight = 0.0f;
    for (int i = 0; i < displacedCount; ++i) {
        const ItemDef& d = Inventory::itemDef(displaced[i]);
        displacedSlots += std::max(1, d.slotCost);
        displacedWeight += d.unitWeightTons;
    }
    if (displacedSlots > inventory.freeSlotCount() ||
        displacedWeight > inventory.remainingCapacityTons() + 1e-4f) {
        // Revert cleanly so nothing is lost.
        inventory.addItem(src.id, srcWeight);
        const char* err = "NEED FREE INVENTORY SPACE TO SWAP PART";
        if (messageOut != nullptr) *messageOut = err;
        if (factoryTerminalMode_) {
            factoryStatusError_ = true;
            factoryStatus_ = err;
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
        if (player != nullptr && isChassisPartSlot(targetSlot)) {
            applyInstalledPartVitals(targetSlot, *player);
        }
    }

    factoryWarningOpen_ = false;
    factoryStatusError_ = false;
    const std::string okMsg =
        newDef.twoHanded
            ? std::string(TextFormat("INSTALLED %s (BOTH HANDS)", newDef.shortLabel))
            : std::string(TextFormat("INSTALLED %s -> %s", newDef.shortLabel, slotTitle(targetSlot)));
    if (factoryTerminalMode_) factoryStatus_ = okMsg;
    if (messageOut != nullptr) *messageOut = okMsg;
    return true;
}

bool MechLoadout::unequipToInventory(Slot sourceSlot, Inventory& inventory,
                                     std::string* messageOut,
                                     bool allowFactoryParts,
                                     PlayerRobot* player) {
    if (!isEquippableSlot(sourceSlot)) return false;
    if (!canEditSlotNow(sourceSlot, allowFactoryParts)) {
        if (messageOut != nullptr) {
            *messageOut = "VISIT A SMALL ROBOT FACTORY [E] TO CHANGE PARTS";
        }
        return false;
    }
    const ItemId item = weaponInSlot(sourceSlot);
    if (item == ItemId::None) return false;

    const int pIdx = robotPartIndexForSlot(sourceSlot);
    if (player != nullptr && pIdx >= 0 && !player->rig.partHidden[pIdx] &&
        player->parts[pIdx].destroyed) {
        const char* err = "CANNOT REMOVE DESTROYED PART - INSTALL A REPLACEMENT";
        if (factoryTerminalMode_) {
            factoryStatusError_ = true;
            factoryStatus_ = err;
        }
        if (messageOut != nullptr) *messageOut = err;
        return false;
    }

    const ItemDef& def = Inventory::itemDef(item);
    if (!inventory.canFitItem(item)) {
        const std::string err =
            TextFormat("NEED %d SLOT%s & %.1ft TO REMOVE %s",
                       def.slotCost, def.slotCost == 1 ? "" : "S",
                       def.unitWeightTons, def.shortLabel);
        if (factoryTerminalMode_) {
            factoryStatusError_ = true;
            factoryStatus_ = err;
        }
        if (messageOut != nullptr) *messageOut = err;
        return false;
    }

    inventory.addItem(item, def.unitWeightTons);
    if (isHandWeaponSlot(sourceSlot) && hasTwoHandedRifle()) {
        leftHand_ = ItemId::None;
        rightHand_ = ItemId::None;
    } else {
        setWeaponInSlot(sourceSlot, ItemId::None);
    }

    factoryWarningOpen_ = false;
    factoryStatusError_ = false;
    const std::string okMsg = TextFormat("REMOVED %s TO INVENTORY", def.shortLabel);
    if (factoryTerminalMode_) factoryStatus_ = okMsg;
    if (messageOut != nullptr) *messageOut = okMsg;
    return true;
}

bool MechLoadout::swapWeaponSlots(Slot fromSlot, Slot toSlot, std::string* messageOut) {
    if (fromSlot == toSlot || !canEditSlotNow(fromSlot, false) || !canEditSlotNow(toSlot, false)) {
        return false;
    }
    const ItemId fromItem = weaponInSlot(fromSlot);
    if (fromItem == ItemId::None || !itemFitsSlot(fromItem, toSlot)) return false;
    if (isHandWeaponSlot(fromSlot) && hasTwoHandedRifle()) return false;  // already occupies both

    const ItemId toItem = weaponInSlot(toSlot);
    if (toItem != ItemId::None && !itemFitsSlot(toItem, fromSlot)) return false;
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
    const float bottomReserve = factoryTerminalMode_ ? 124.0f : 84.0f;
    const float usableH = panelH - bottomReserve;
    const float gap = 7.0f;
    const float leftSlotH = (usableH - gap * 6.0f) / 7.0f;
    const float rightSlotH = (usableH - gap * 5.0f) / 6.0f;

    const float leftX = panelX + 16.0f;
    const float rightX = panelX + panelW - 16.0f - colW;

    // Left column (7 slots): Chassis + Internals (including Dash Unit slot)
    const Slot leftCol[7] = {
        Slot::Head, Slot::Torso, Slot::LeftArm, Slot::LeftLeg,
        Slot::Reactor, Slot::JumpJets, Slot::DashDrive
    };
    for (int i = 0; i < 7; ++i) {
        lay.slots[static_cast<int>(leftCol[i])] =
            Rectangle{leftX, topY + static_cast<float>(i) * (leftSlotH + gap), colW, leftSlotH};
    }

    // Right column (6 slots): Right Chassis + Shoulder & Hand Weapon Hardpoints
    const Slot rightCol[6] = {
        Slot::RightArm, Slot::RightLeg,
        Slot::LeftShoulder, Slot::RightShoulder,
        Slot::LeftHand, Slot::RightHand
    };
    for (int i = 0; i < 6; ++i) {
        lay.slots[static_cast<int>(rightCol[i])] =
            Rectangle{rightX, topY + static_cast<float>(i) * (rightSlotH + gap), colW, rightSlotH};
    }

    const float mechX = leftX + colW + 14.0f;
    const float mechW = std::max(160.0f, rightX - mechX - 14.0f);
    lay.mechViewport = Rectangle{mechX, topY, mechW, usableH};

    // Small Robot Factory CRT terminal buttons & missing-optional-parts modal.
    lay.factoryCloseBtn = Rectangle{panelX + panelW - 106.0f, panelY + 10.0f, 90.0f, 28.0f};
    lay.factoryExitBtn = Rectangle{panelX + panelW * 0.5f - 126.0f,
                                   panelY + panelH - 48.0f, 252.0f, 36.0f};
    const float mw = 480.0f;
    const float mh = 196.0f;
    lay.warnModal = Rectangle{panelX + (panelW - mw) * 0.5f,
                              panelY + (panelH - mh) * 0.5f, mw, mh};
    lay.warnProceedBtn = Rectangle{lay.warnModal.x + 36.0f,
                                   lay.warnModal.y + mh - 52.0f, 182.0f, 36.0f};
    lay.warnCancelBtn = Rectangle{lay.warnModal.x + mw - 218.0f,
                                  lay.warnModal.y + mh - 52.0f, 182.0f, 36.0f};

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

    // Small Robot Factory CRT Refit Terminal mode: handles ESC/exit validation,
    // missing-parts confirmation dialog, and full chassis + internal + weapon swapping!
    if (factoryTerminalMode_) {
        if (InputManager::uiBackPressed()) {
            if (factoryWarningOpen_) {
                factoryWarningOpen_ = false;
            } else {
                requestCloseFactoryTerminal(messageOut);
            }
            return false;
        }
        if (factoryWarningOpen_) {
            if (InputManager::uiConfirmPressed()) {
                if (CheckCollisionPointRec(mouse, layout.warnProceedBtn)) {
                    confirmCloseFactoryTerminal();
                    return false;
                }
                if (CheckCollisionPointRec(mouse, layout.warnCancelBtn)) {
                    factoryWarningOpen_ = false;
                    return false;
                }
            }
            return false;
        }
        if (InputManager::uiConfirmPressed()) {
            if (CheckCollisionPointRec(mouse, layout.factoryCloseBtn) ||
                CheckCollisionPointRec(mouse, layout.factoryExitBtn)) {
                requestCloseFactoryTerminal(messageOut);
                return false;
            }
        }
    } else {
        // Normal [U] Loadout overlay: top-bar Loadout / Skills tab switching.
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
    }

    bool changed = false;

    // Right-click an installed slot to remove it directly to Inventory:
    //  - Weapons (hands & shoulders) can always be swapped/unequipped in field [U] Loadout.
    //  - Robot body parts & internal parts require a Small Robot Factory terminal [E].
    if (InputManager::uiSecondaryPressed()) {
        const int slotHit = hitTestLoadoutSlot(layout, mouse);
        if (slotHit >= 0) {
            const Slot slot = static_cast<Slot>(slotHit);
            if (canEditSlotNow(slot, false)) {
                changed = unequipToInventory(slot, inventory, messageOut,
                                             factoryTerminalMode_, &player);
                if (changed) {
                    syncToRobot(player);
                }
                return changed;
            }
            if (isFactoryOnlySlot(slot) && messageOut != nullptr) {
                *messageOut = "VISIT A SMALL ROBOT FACTORY [E] TO CHANGE PARTS";
            }
            return false;
        }
    }

    // Begin drag on left-mouse press over an allowed item in Inventory or loadout slot.
    if (InputManager::uiConfirmPressed()) {
        const int rawInvHit = inventory.hitTestSlot(mouse);
        const int invHit = (rawInvHit >= 0) ? inventory.resolveHeadSlot(rawInvHit) : -1;
        if (invHit >= 0) {
            const InventorySlot s = inventory.slots()[static_cast<size_t>(invHit)];
            if (!s.empty()) {
                const ItemDef& def = Inventory::itemDef(s.id);
                if (def.isWeapon || (factoryTerminalMode_ && (def.isMechPart || isDashPartItem(s.id)))) {
                    dragSource_ = DragSource::InventorySlot;
                    dragInventoryIndex_ = invHit;
                    dragItem_ = s.id;
                } else if (!factoryTerminalMode_ && (def.isMechPart || isDashPartItem(s.id))) {
                    if (messageOut != nullptr) {
                        *messageOut = "VISIT A SMALL ROBOT FACTORY [E] TO CHANGE PARTS";
                    }
                }
            }
        } else {
            const int slotHit = hitTestLoadoutSlot(layout, mouse);
            if (slotHit >= 0) {
                const Slot slot = static_cast<Slot>(slotHit);
                if (canEditSlotNow(slot, false)) {
                    const ItemId item = weaponInSlot(slot);
                    if (item != ItemId::None) {
                        dragSource_ = DragSource::LoadoutSlot;
                        dragLoadoutSlot_ = slot;
                        dragItem_ = item;
                    }
                } else if (isFactoryOnlySlot(slot) && messageOut != nullptr) {
                    *messageOut = "VISIT A SMALL ROBOT FACTORY [E] TO CHANGE PARTS";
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
                    dragInventoryIndex_, static_cast<Slot>(slotHit), inventory,
                    messageOut, factoryTerminalMode_, &player);
            }
        } else if (dragSource_ == DragSource::LoadoutSlot) {
            if (overInventory) {
                changed = unequipToInventory(dragLoadoutSlot_, inventory, messageOut,
                                             factoryTerminalMode_, &player);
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
    const bool isSr3 = player.rig.build().robotClass == RobotClass::SmallSR3;
    const bool rifle = hasTwoHandedRifle();
    const float cx = area.x + area.width * 0.5f;

    ensurePortraitTextures();
    const Texture2D& portrait = isSr3
        ? Texture2D{}
        : (isScout
            ? (rifle && sr1RiflePortrait_.id != 0 ? sr1RiflePortrait_ : sr1Portrait_)
            : (rifle && sr2RiflePortrait_.id != 0 ? sr2RiflePortrait_ : sr2Portrait_));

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
        : (isSr3
               ? (rifle ? "CLASS: SR3 HEAVY [2H RIFLE]" : "CLASS: SR3 HEAVY")
               : (rifle ? "CLASS: SR2 STANDARD [2H RIFLE]" : "CLASS: SR2 STANDARD"));
    const int tw = MeasureText(classCaption, 13);
    DrawText(classCaption, static_cast<int>(cx - tw * 0.5f),
             static_cast<int>(area.y + area.height - 22.0f), 13,
             isSr3 ? Color{246, 132, 92, 235} : Color{140, 188, 235, 225});
}

void MechLoadout::drawSlotCard(const Rectangle& r, Slot slot, const PlayerRobot& player,
                               const SkillSystem* skills, bool hovered, bool dragSource,
                               bool dragValidTarget, bool dragInvalidTarget) const {
    const bool weaponSlot = isWeaponSlot(slot);
    const bool factoryOnly = isFactoryOnlySlot(slot);
    const bool editable = canEditSlotNow(slot, false);
    const ItemId installed = weaponInSlot(slot);
    const bool isCoreSlot = (slot == Slot::Head || slot == Slot::Torso || slot == Slot::Reactor);

    Color bg = factoryTerminalMode_
                   ? (hovered ? kTermSlotHover : kTermSlotBg)
                   : (hovered ? kSlotHoverBg : (weaponSlot ? kSlotWeaponBg : kSlotBg));
    Color border = factoryTerminalMode_
                       ? ((installed == ItemId::None && isCoreSlot) ? kTermMissingBorder : kTermBorder)
                       : (weaponSlot ? kSlotWeaponBorder : kSlotBorder);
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

    // Slot title header bar (plus subtle [FACTORY] lock badge when viewing [U] in the field).
    const Color titleCol =
        factoryTerminalMode_
            ? ((installed == ItemId::None && isCoreSlot) ? kTermMissingBorder : kTermText)
            : (weaponSlot ? Color{124, 214, 255, 255} : Color{148, 172, 202, 235});
    DrawText(slotTitle(slot), static_cast<int>(r.x + 8.0f), static_cast<int>(r.y + 6.0f),
             11, titleCol);
    if (!factoryTerminalMode_ && factoryOnly) {
        const char* lockTag = "FACTORY [E]";
        const int lw = MeasureText(lockTag, 9);
        DrawText(lockTag, static_cast<int>(r.x + r.width - lw - 6.0f),
                 static_cast<int>(r.y + 6.0f), 9, Color{138, 166, 192, 165});
    } else if (factoryTerminalMode_ && installed != ItemId::None) {
        const char* rmHint = "[RMB] REM";
        const int rw = MeasureText(rmHint, 9);
        DrawText(rmHint, static_cast<int>(r.x + r.width - rw - 6.0f),
                 static_cast<int>(r.y + 6.0f), 9, kTermMuted);
    }

    // Icon box on the left.
    const float iconSz = std::min(44.0f, r.height - 24.0f);
    const Rectangle iconBox{r.x + 8.0f, r.y + r.height - iconSz - 5.0f, iconSz, iconSz};
    DrawRectangleRec(iconBox, factoryTerminalMode_ ? Color{7, 16, 13, 228} : Color{12, 17, 26, 220});
    DrawRectangleLinesEx(iconBox, 1.0f,
                         factoryTerminalMode_ ? Color{48, 146, 108, 175} : Color{54, 72, 98, 180});

    const int textX = static_cast<int>(iconBox.x + iconBox.width + 8.0f);
    const int nameY = static_cast<int>(r.y + 22.0f);
    const int subY = static_cast<int>(r.y + 39.0f);

    if (slot == Slot::DashDrive) {
        if (dashUnit_ == ItemId::None) {
            DrawText("EMPTY", textX, nameY, 13, Color{96, 114, 140, 195});
            DrawText(editable ? "DROP DASH UNIT" : "FACTORY [E] TO INSTALL",
                     textX, subY, 10, Color{82, 102, 128, 185});
        } else {
            const ItemDef& def = Inventory::itemDef(dashUnit_);
            const DashPartSpec spec = dashPartSpecForItem(dashUnit_);
            const Color iconTint = dragSource ? Fade(def.accent, 0.35f) : def.accent;
            drawWeaponIcon(dashUnit_, iconBox, iconTint);
            DrawText(def.shortLabel, textX, nameY, 12,
                     dragSource ? Color{140, 152, 168, 160} : Color{236, 244, 255, 255});
            DrawText(TextFormat("%.0fu/s | %.1fu | %.0f%%",
                                spec.speedUnitsPerSec, spec.maxDistanceUnits,
                                spec.energyCost * 100.0f),
                     textX, subY, 10, def.accent);
        }
        return;
    }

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

    // Chassis & Internal parts (Head, Torso, Arms, Legs, Reactor, Jump Jets).
    if (installed == ItemId::None) {
        DrawText(isCoreSlot ? "MISSING (CORE)" : "EMPTY", textX, nameY, 12,
                 isCoreSlot ? kTermMissingBorder : Color{96, 114, 140, 195});
        DrawText(editable ? "DROP PART HERE" : "FACTORY [E] TO INSTALL",
                 textX, subY, 10, isCoreSlot ? kTermAmber : Color{82, 102, 128, 185});
        return;
    }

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

    drawStockPartIcon(slot, iconBox, dragSource ? Fade(accent, 0.35f) : accent);
    DrawText(stockPartName(slot, player.rig.build().partNames), textX, nameY, 12,
             dragSource ? Color{140, 152, 168, 160} : Color{226, 236, 248, 255});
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
    if (dragSource_ != DragSource::None || inventory.isContextMenuOpen()) return;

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
    // Dynamic vector prevents any out-of-bounds stack overflow (e.g. 5-line Missile Pod tooltips).
    std::vector<std::string> lines;
    lines.reserve(8);
    const auto addLine = [&](const char* text) {
        if (text != nullptr && text[0] != '\0') lines.emplace_back(text);
    };
    Color accent{112, 212, 255, 255};

    const auto fillWeaponTooltip = [&](ItemId item) {
        const ItemDef& def = Inventory::itemDef(item);
        title = def.name;
        const bool isT2 = def.tier >= 2;
        subtitle = def.shoulderWeapon
                       ? (isT2 ? "TIER 2 SHOULDER WEAPON (+20%)" : "SHOULDER WEAPON")
                       : (def.twoHanded ? (isT2 ? "TIER 2 TWO-HANDED (+20%)" : "TWO-HANDED WEAPON (BOTH HANDS)")
                                        : (isT2 ? "TIER 2 ONE-HANDED (+20%)" : "ONE-HANDED WEAPON"));
        accent = def.accent;
        if (isRocketPodItem(item)) {
            const bool mk2 = (item == ItemId::ShoulderRocketPodMk2);
            const bool t2 = (item == ItemId::ShoulderRocketPodT2);
            const float dmg =
                def.weaponDamage * (skills ? skills->weaponDamageMultiplier() : 1.0f);
            const float splash =
                (mk2 ? 14.0f : (t2 ? 12.0f : 10.0f)) *
                (skills ? skills->weaponDamageMultiplier() : 1.0f);
            const float cd =
                (mk2 ? 2.5f : (t2 ? 2.4f : 3.0f)) *
                (skills ? skills->kineticReloadMultiplier() : 1.0f);
            addLine(TextFormat("ENERGY USE: 0.0 (%.2fs RELOAD)", cd));
            addLine(TextFormat("DAMAGE: %.1f DIRECT (+%.1f SPLASH)", dmg, splash));
            addLine(TextFormat("RANGE: %.0f UNITS", def.weaponRange));
        } else if (isMissilePodItem(item)) {
            const bool t2 = (item == ItemId::ShoulderMissilePodT2);
            const float dmg =
                def.weaponDamage * (skills ? skills->weaponDamageMultiplier() : 1.0f);
            const float splash =
                (t2 ? 9.6f : 8.0f) * (skills ? skills->weaponDamageMultiplier() : 1.0f);
            const float cd =
                (t2 ? 4.8f : 6.0f) * (skills ? skills->kineticReloadMultiplier() : 1.0f);
            addLine(TextFormat("ENERGY USE: 0.0 (%.2fs RELOAD)", cd));
            addLine(TextFormat("DAMAGE: %.1f x 3 SALVO (+%.1f SPLASH)", dmg, splash));
            addLine(TextFormat("RANGE: %.0f UNITS  (0.5s LOCK-ON)", def.weaponRange));
            addLine("FIRE: MIDDLE MOUSE CLICK (LOCKED)");
        } else {
            const float cost =
                def.weaponEnergyUse * (skills ? skills->laserEnergyCostMultiplier() : 1.0f);
            const float dmg =
                def.weaponDamage * (skills ? skills->weaponDamageMultiplier() : 1.0f);
            const float aimRng =
                def.weaponRange * (skills ? skills->aimedRangeMultiplier() : 1.0f);
            addLine(TextFormat("ENERGY USE: %.2f / SHOT", cost));
            addLine(TextFormat("DAMAGE: %.1f", dmg));
            if (skills && skills->points(SkillId::ArmCircuits) > 0) {
                addLine(TextFormat("RANGE: %.0fu (%.0fu AIMED)", def.weaponRange, aimRng));
            } else {
                addLine(TextFormat("RANGE: %.0f UNITS", def.weaponRange));
            }
        }
        addLine(TextFormat("WEIGHT: %.1f TONS", def.unitWeightTons));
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
            addLine(TextFormat("STACK WEIGHT: %.2f / %.1f TONS",
                               s.weightTons, def.maxStackTons));
            addLine(TextFormat("REPAIR VALUE: %.2f SCRAP TONS (2X)",
                               s.weightTons * Inventory::kSteelScrapMultiplier));
            addLine("COUNTS DOUBLE AT REPAIR BAYS");
        } else if (isDashPartItem(s.id)) {
            const DashPartSpec spec = dashPartSpecForItem(s.id);
            title = def.name;
            subtitle = (def.tier >= 2) ? "TIER 2 DASH THRUSTER (+30% STATS)"
                                       : "DASH THRUSTER MODULE";
            accent = def.accent;
            addLine(TextFormat("DASH SPEED: %.1f u/s", spec.speedUnitsPerSec));
            addLine(TextFormat("MAX DISTANCE: %.1f UNITS", spec.maxDistanceUnits));
            addLine(TextFormat("ENERGY COST: %.0f%% DASH BAR", spec.energyCost * 100.0f));
            addLine(TextFormat("WEIGHT: %.1f TONS (1 SLOT)", def.unitWeightTons));
        } else if (def.isMechPart) {
            title = def.name;
            subtitle = (def.tier >= 2) ? "TIER 2 MECH PART (+30% ALL STATS)"
                                       : "SMALL ROBOT FACTORY MECH PART";
            accent = def.accent;
            if (isReactorPartItem(s.id)) {
                addLine(TextFormat("MAX ENERGY: %.0f | REGEN: %.1f/s",
                                   def.weaponEnergyUse, def.weaponDamage));
            } else if (isJumpJetsPartItem(s.id)) {
                addLine(TextFormat("JUMP FUEL: %.1fs | THRUST: %.1f u/s^2",
                                   def.weaponEnergyUse, def.weaponDamage));
            } else if (isTorsoPartItem(s.id)) {
                const float shieldVal = (s.id == ItemId::PartTorsoSR1) ? 140.0f
                                      : (s.id == ItemId::PartTorsoSR1T2) ? 182.0f
                                      : (def.tier >= 2 ? 260.0f : 200.0f);
                addLine(TextFormat("HIT POINTS: %.1f HP | SHIELD: %.0f",
                                   def.weaponDamage, shieldVal));
            } else if (isLegPartItem(s.id) && def.tier >= 2) {
                addLine(TextFormat("HIT POINTS: %.1f HP | +15%% SPEED",
                                   def.weaponDamage));
            } else {
                addLine(TextFormat("HIT POINTS: %.1f HP", def.weaponDamage));
            }
            addLine(TextFormat("WEIGHT: %.1f TONS (%d SLOT%s)",
                               def.unitWeightTons, def.slotCost,
                               def.slotCost == 1 ? "" : "S"));
            addLine("INSTALL AT ANY SMALL ROBOT FACTORY [E]");
        } else {
            title = def.name;
            subtitle = "SALVAGE MATERIAL";
            accent = def.accent;
            addLine(TextFormat("STACK WEIGHT: %.1f / %.1f TONS",
                               s.weightTons, def.maxStackTons));
            addLine("USED AT REPAIR BAYS");
        }
    } else {
        const Slot slot = static_cast<Slot>(hoverLoadout);
        if (slot == Slot::DashDrive) {
            if (dashUnit_ == ItemId::None) {
                title = "DASH UNIT";
                subtitle = "EMPTY THRUSTER SLOT";
                addLine("DASH DISABLED (NO UNIT EQUIPPED)");
                addLine(factoryTerminalMode_
                            ? "DRAG SR1 OR SR2 DASH PART FROM CARGO"
                            : "VISIT SMALL ROBOT FACTORY [E] TO INSTALL");
            } else {
                const ItemDef& def = Inventory::itemDef(dashUnit_);
                const DashPartSpec spec = dashPartSpecForItem(dashUnit_);
                title = def.name;
                subtitle = factoryTerminalMode_
                               ? "DASH UNIT  ([RMB] OR DRAG TO REMOVE)"
                               : "DASH UNIT  (CHANGE AT FACTORY [E])";
                accent = def.accent;
                addLine(TextFormat("DASH SPEED: %.1f u/s",
                                   spec.speedUnitsPerSec * player.moveSpeedMultiplier()));
                addLine(TextFormat("MAX DISTANCE: %.1f UNITS",
                                   spec.maxDistanceUnits * player.moveSpeedMultiplier()));
                addLine(TextFormat("ENERGY COST: %.0f%% MAX  (PROPORTIONAL)",
                                   spec.energyCost * 100.0f));
                addLine(TextFormat("FUEL: %.0f%% / %.0f%%  |  WEIGHT: %.1ft",
                                   player.dashFuel() * 100.0f,
                                   player.maxDashFuel() * 100.0f,
                                   def.unitWeightTons));
            }
        } else if (isWeaponSlot(slot)) {
            const ItemId item = weaponInSlot(slot);
            if (item == ItemId::None) {
                title = slotTitle(slot);
                subtitle = "EMPTY WEAPON HARDPOINT";
                addLine(isShoulderWeaponSlot(slot)
                            ? "DRAG SHOULDER WEAPON FROM CARGO"
                            : "DRAG PISTOL OR RIFLE FROM CARGO");
            } else {
                fillWeaponTooltip(item);
            }
        } else {
            const ItemId installed = weaponInSlot(slot);
            title = installed != ItemId::None
                        ? stockPartName(slot, player.rig.build().partNames)
                        : slotTitle(slot);
            subtitle = factoryTerminalMode_
                           ? (installed != ItemId::None ? "FACTORY REFIT SLOT  ([RMB] TO REMOVE)"
                                                        : "EMPTY FACTORY SLOT  (DRAG PART HERE)")
                           : "LOCKED IN FIELD  (CHANGE AT SMALL ROBOT FACTORY [E])";
            if (installed == ItemId::None) {
                accent = kTermMissingBorder;
                addLine("STATUS: NOT INSTALLED");
                addLine(factoryTerminalMode_
                            ? "DRAG COMPATIBLE PART FROM INVENTORY"
                            : "VISIT SMALL ROBOT FACTORY [E] TO INSTALL");
            } else {
                const auto fillLimb = [&](RobotPart part) {
                    const PartVitals& pv = player.parts[static_cast<int>(part)];
                    accent = partHealthColor(pv);
                    addLine(TextFormat("HIT POINTS: %.0f / %.0f HP", pv.health, pv.max));
                    addLine(pv.destroyed
                                ? "STATUS: DESTROYED (REPLACE AT FACTORY / REPAIR BAY)"
                                : (pv.health < pv.max ? "STATUS: DAMAGED" : "STATUS: OPERATIONAL"));
                    addLine(factoryTerminalMode_
                                ? "[RMB] REMOVE OR DRAG REPLACEMENT PART"
                                : "VISIT SMALL ROBOT FACTORY [E] TO CHANGE");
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
                        addLine(TextFormat("MAX ENERGY: %.0f", player.maxEnergy));
                        addLine(TextFormat("ENERGY REGEN SPEED: %.1f / SEC",
                                           player.energyRegenRate));
                        addLine(TextFormat("CURRENT CHARGE: %.0f / %.0f",
                                           player.energy, player.maxEnergy));
                        addLine(factoryTerminalMode_
                                    ? "REQUIRED CORE PART  ([RMB] TO REMOVE)"
                                    : "CHANGE AT SMALL ROBOT FACTORY [E]");
                        break;
                    case Slot::JumpJets:
                        accent = Color{245, 184, 82, 255};
                        addLine(TextFormat("JUMP FUEL AMOUNT: %.1f SEC",
                                           player.maxJumpjetFuel()));
                        addLine(TextFormat("PROPULSION POWER: %.1f u/s^2",
                                           PlayerRobot::kJumpjetThrust));
                        addLine(TextFormat("CURRENT FUEL: %.1f / %.1f SEC",
                                           player.jumpjetFuel(),
                                           player.maxJumpjetFuel()));
                        addLine(factoryTerminalMode_
                                    ? "[RMB] REMOVE OR DRAG REPLACEMENT PART"
                                    : "CHANGE AT SMALL ROBOT FACTORY [E]");
                        break;
                    default:
                        break;
                }
            }
        }
    }

    const float tipW = 282.0f;
    const float tipH = 54.0f + static_cast<float>(lines.size()) * 20.0f;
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

    for (size_t i = 0; i < lines.size(); ++i) {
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

    if (factoryTerminalMode_) {
        // Retro-CRT Small Robot Factory Refit Terminal (matching AllyFactorySystem style).
        DrawRectangleRec(layout.panel, kTermBg);
        DrawRectangle(static_cast<int>(layout.panel.x), static_cast<int>(layout.panel.y),
                      static_cast<int>(layout.panel.width), 46, kTermHeader);
        for (int sy = static_cast<int>(layout.panel.y) + 4;
             sy < static_cast<int>(layout.panel.y + layout.panel.height); sy += 4) {
            DrawLine(static_cast<int>(layout.panel.x + 2.0f), sy,
                     static_cast<int>(layout.panel.x + layout.panel.width - 2.0f), sy,
                     Color{40, 150, 108, 15});
        }
        DrawRectangleLinesEx(layout.panel, 2.2f, kTermBorder);
        DrawLine(static_cast<int>(layout.panel.x), static_cast<int>(layout.panel.y + 46.0f),
                 static_cast<int>(layout.panel.x + layout.panel.width),
                 static_cast<int>(layout.panel.y + 46.0f), kTermBorder);

        DrawText(TextFormat("%s  //  PLAYER MECH REFIT TERMINAL", factoryTitle_.c_str()),
                 static_cast<int>(layout.panel.x + 16.0f),
                 static_cast<int>(layout.panel.y + 14.0f), 16, kTermText);

        const bool closeHot = CheckCollisionPointRec(mouse, layout.factoryCloseBtn);
        DrawRectangleRec(layout.factoryCloseBtn,
                         closeHot ? Color{36, 78, 62, 245} : kTermSlotBg);
        DrawRectangleLinesEx(layout.factoryCloseBtn, 1.4f, kTermBorder);
        DrawText("[X] EXIT", static_cast<int>(layout.factoryCloseBtn.x + 16.0f),
                 static_cast<int>(layout.factoryCloseBtn.y + 8.0f), 12, kTermText);
    } else {
        // Main [U] Loadout / Skills panel frame + top tab bar.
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
                               ? "[U] / [ESC] CLOSE  |  DRAG WEAPONS  |  PARTS AT FACTORY [E]"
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
    }

    const int hoverSlot = hitTestLoadoutSlot(layout, mouse);

    // Center 2D robot image schematic.
    drawMechSchematic(layout.mechViewport, player);

    // Draw all 13 slots (7 left, 6 right).
    const bool dragging = dragSource_ != DragSource::None && dragItem_ != ItemId::None;
    for (int i = 0; i < static_cast<int>(Slot::Count); ++i) {
        const Slot slot = static_cast<Slot>(i);
        const bool isSrc =
            dragSource_ == DragSource::LoadoutSlot &&
            (dragLoadoutSlot_ == slot ||
             (isHandWeaponSlot(slot) && isHandWeaponSlot(dragLoadoutSlot_) && hasTwoHandedRifle()));
        const bool canEdit = canEditSlotNow(slot, false);
        const bool validTarget = dragging && canEdit && itemFitsSlot(dragItem_, slot);
        const bool invalidTarget = dragging && canEdit && !itemFitsSlot(dragItem_, slot);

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

    if (factoryTerminalMode_) {
        // Terminal instruction / live status line + [CONFIRM & EXIT] button.
        const std::string statusLine =
            !factoryStatus_.empty()
                ? factoryStatus_
                : "DRAG PARTS FROM INVENTORY TO INSTALL  |  [RMB] OR DRAG SLOT TO REMOVE";
        const int stW = MeasureText(statusLine.c_str(), 11);
        DrawText(statusLine.c_str(),
                 static_cast<int>(layout.panel.x + (layout.panel.width - stW) * 0.5f),
                 static_cast<int>(layout.factoryExitBtn.y - 18.0f), 11,
                 factoryStatusError_ ? kTermDanger : kTermMuted);

        const bool ready = hasRequiredCoreParts();
        const bool exitHot = CheckCollisionPointRec(mouse, layout.factoryExitBtn);
        const Color btnBg = ready
                                ? (exitHot ? Color{28, 128, 86, 250} : Color{18, 92, 62, 245})
                                : Color{48, 22, 22, 235};
        const Color btnBorder = ready ? kTermValid : kTermDanger;
        DrawRectangleRec(layout.factoryExitBtn, btnBg);
        DrawRectangleLinesEx(layout.factoryExitBtn, 2.0f, btnBorder);
        const char* btnLabel = ready ? "CONFIRM REFIT & EXIT" : "INSTALL CORE PARTS";
        const int bw = MeasureText(btnLabel, 14);
        DrawText(btnLabel,
                 static_cast<int>(layout.factoryExitBtn.x + (layout.factoryExitBtn.width - bw) * 0.5f),
                 static_cast<int>(layout.factoryExitBtn.y + 11.0f), 14,
                 ready ? WHITE : kTermDanger);
    } else {
        // Footer legend for normal [U] field Loadout view.
        DrawText("CHASSIS & INTERNALS  (CHANGE AT SMALL ROBOT FACTORY [E])",
                 static_cast<int>(layout.panel.x + 18.0f),
                 static_cast<int>(layout.panel.y + layout.panel.height - 20.0f),
                 11, Color{124, 152, 186, 200});
        const char* rightFoot = "WEAPON HARDPOINTS (FIELD SWAPPABLE)";
        DrawText(rightFoot,
                 static_cast<int>(layout.panel.x + layout.panel.width - 18.0f - MeasureText(rightFoot, 11)),
                 static_cast<int>(layout.panel.y + layout.panel.height - 20.0f),
                 11, Color{124, 204, 248, 210});
    }

    // Floating card while dragging with mouse.
    if (dragging) {
        const ItemDef& def = Inventory::itemDef(dragItem_);
        const Rectangle dragRect{dragMouse_.x - 30.0f, dragMouse_.y - 30.0f, 60.0f, 60.0f};
        DrawRectangleRec(dragRect, factoryTerminalMode_ ? kTermSlotHover : Color{18, 28, 44, 240});
        DrawRectangleLinesEx(dragRect, 2.0f, def.accent);
        drawWeaponIcon(dragItem_, dragRect, def.accent);
        DrawText(def.shortLabel, static_cast<int>(dragRect.x),
                 static_cast<int>(dragRect.y + dragRect.height + 4.0f), 11, WHITE);
    }

    // Missing optional parts confirmation dialog inside Small Robot Factory terminal.
    if (factoryTerminalMode_ && factoryWarningOpen_) {
        DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), Color{0, 0, 0, 145});
        DrawRectangleRec(layout.warnModal, Color{12, 22, 18, 252});
        DrawRectangleLinesEx(layout.warnModal, 2.2f, kTermAmber);
        DrawText("WARNING: MISSING OPTIONAL PARTS",
                 static_cast<int>(layout.warnModal.x + 22.0f),
                 static_cast<int>(layout.warnModal.y + 18.0f), 16, kTermAmber);
        const std::string miss = missingOptionalPartsSummary();
        DrawText("Your mech is missing:",
                 static_cast<int>(layout.warnModal.x + 22.0f),
                 static_cast<int>(layout.warnModal.y + 48.0f), 13, kTermText);
        DrawText(miss.c_str(),
                 static_cast<int>(layout.warnModal.x + 22.0f),
                 static_cast<int>(layout.warnModal.y + 70.0f), 12, kTermMissingBorder);
        DrawText("Do you want to proceed and exit anyway?",
                 static_cast<int>(layout.warnModal.x + 22.0f),
                 static_cast<int>(layout.warnModal.y + 104.0f), 13, WHITE);

        const bool pHot = CheckCollisionPointRec(mouse, layout.warnProceedBtn);
        const bool cHot = CheckCollisionPointRec(mouse, layout.warnCancelBtn);
        DrawRectangleRec(layout.warnProceedBtn,
                         pHot ? Color{40, 140, 92, 250} : Color{22, 92, 62, 245});
        DrawRectangleLinesEx(layout.warnProceedBtn, 1.8f, kTermValid);
        DrawText("PROCEED",
                 static_cast<int>(layout.warnProceedBtn.x + 54.0f),
                 static_cast<int>(layout.warnProceedBtn.y + 11.0f), 14, WHITE);

        DrawRectangleRec(layout.warnCancelBtn,
                         cHot ? Color{92, 38, 38, 250} : Color{56, 26, 26, 245});
        DrawRectangleLinesEx(layout.warnCancelBtn, 1.8f, kTermDanger);
        DrawText("CANCEL",
                 static_cast<int>(layout.warnCancelBtn.x + 58.0f),
                 static_cast<int>(layout.warnCancelBtn.y + 11.0f), 14, WHITE);
        return;
    }

    // Hover stat tooltip rendered on top of everything.
    drawTooltip(player, inventory, skills, layout, mouse);
}
