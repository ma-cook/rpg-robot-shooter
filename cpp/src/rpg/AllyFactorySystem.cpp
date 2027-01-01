#include "rpg/AllyFactorySystem.hpp"

#include <algorithm>
#include <cmath>

#include "ai/AIRobot.hpp"
#include "core/Input.hpp"
#include "ui/MechLoadout.hpp"
#include "ui/ScrapIcon.hpp"

namespace {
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

void drawItemIconSimple(ItemId item, Rectangle r) {
    const float sz = std::max(10.0f, std::min(r.width, r.height) - 6.0f);
    const float ix = r.x + (r.width - sz) * 0.5f;
    const float iy = r.y + (r.height - sz) * 0.5f;
    const Color acc = Inventory::itemDef(item).accent;
    switch (item) {
        case ItemId::LaserPistol:
        case ItemId::LaserPistolMk2:
        case ItemId::LaserPistolT2:        ui::drawPistolIcon(ix, iy, sz, acc); break;
        case ItemId::LaserRifle:
        case ItemId::LaserRifleMk2:
        case ItemId::LaserRifleT2:         ui::drawRifleIcon(ix, iy, sz, acc); break;
        case ItemId::ShoulderRocketPod:
        case ItemId::ShoulderRocketPodMk2:
        case ItemId::ShoulderRocketPodT2:  ui::drawRocketPodIcon(ix, iy, sz, acc); break;
        case ItemId::ShoulderMissilePod:
        case ItemId::ShoulderMissilePodT2: ui::drawMissilePodIcon(ix, iy, sz, acc); break;
        case ItemId::PartHead:
        case ItemId::PartHeadT2:
        case ItemId::PartHeadSR1:
        case ItemId::PartHeadSR1T2:        ui::drawMechPartIcon(0, ix, iy, sz, acc); break;
        case ItemId::PartTorso:
        case ItemId::PartTorsoT2:
        case ItemId::PartTorsoSR1:
        case ItemId::PartTorsoSR1T2:       ui::drawMechPartIcon(1, ix, iy, sz, acc); break;
        case ItemId::PartArm:
        case ItemId::PartArmT2:
        case ItemId::PartArmSR1:
        case ItemId::PartArmSR1T2:         ui::drawMechPartIcon(2, ix, iy, sz, acc); break;
        case ItemId::PartLeg:
        case ItemId::PartLegT2:
        case ItemId::PartLegSR1:
        case ItemId::PartLegSR1T2:         ui::drawMechPartIcon(3, ix, iy, sz, acc); break;
        case ItemId::PartReactor:
        case ItemId::PartReactorT2:        ui::drawMechPartIcon(4, ix, iy, sz, acc); break;
        case ItemId::PartJumpJets:
        case ItemId::PartJumpJetsT2:
        case ItemId::PartJumpJetsSR1:
        case ItemId::PartJumpJetsSR1T2:    ui::drawMechPartIcon(5, ix, iy, sz, acc); break;
        case ItemId::PartDashSR2:
        case ItemId::PartDashSR1:
        case ItemId::PartDashSR2T2:
        case ItemId::PartDashSR1T2:        ui::drawMechPartIcon(6, ix, iy, sz, acc); break;
        default: break;
    }
}
}  // namespace

AllyFactorySystem::AllyFactorySystem()
    : displayRig_(standardBuild()) {
    resetToInitial();
}

void AllyFactorySystem::resetToInitial() {
    slots_.fill(ItemId::None);
    // Half-finished SR2 robot: starts with ONLY 1 leg (LeftLeg), Torso, and Head!
    slots_[static_cast<size_t>(Slot::Head)] = ItemId::PartHead;
    slots_[static_cast<size_t>(Slot::Torso)] = ItemId::PartTorso;
    slots_[static_cast<size_t>(Slot::LeftLeg)] = ItemId::PartLeg;
    poweredUp_ = false;
    mode_ = AllyCommandMode::Docked;
    sparePartsTaken_ = false;
    sparePartsRemaining_ = {
        ItemId::PartLeg,
        ItemId::PartArm,
        ItemId::PartJumpJets,
        ItemId::PartArm,
        ItemId::PartReactor,
    };
    terminalOpen_ = false;
    warningOpen_ = false;
    allyMenuOpen_ = false;
    terminalStatus_.clear();
    terminalStatusError_ = false;
    draggingFromInv_ = false;
    dragInvIdx_ = -1;
    dragItem_ = ItemId::None;
    syncDisplayRig();
}

void AllyFactorySystem::configure(const BasementSpec& basement, LightingSystem* lighting) {
    enabled_ = basement.enabled && basement.hasAllySideRoom;
    factoryPos_ = basement.allyFactoryPos;
    factoryYaw_ = -PI * 0.5f;  // face -X straight out through East side-room archway
    displayRig_.position = factoryPos_;
    displayRig_.yaw = factoryYaw_;
    displayRig_.pelvisYaw = factoryYaw_;
    displayRig_.setColors(0x223244u, 0x46e896u);
    displayRig_.setVisorColor(ColorHex(0x52c8ffu));
    if (lighting != nullptr) {
        displayRig_.setShader(lighting->getShader());
        displayRig_.setMetalTexture(lighting->robotMetalTexture(),
                                    &lighting->robotMetalNormalTexture());
        displayRig_.setWeaponTexture(lighting->weaponMetalTexture(),
                                     &lighting->weaponMetalNormalTexture());
    }
    syncDisplayRig();
}

const char* AllyFactorySystem::slotLabel(Slot slot) {
    switch (slot) {
        case Slot::Head:          return "HEAD";
        case Slot::Torso:         return "TORSO";
        case Slot::LeftArm:       return "LEFT ARM";
        case Slot::RightArm:      return "RIGHT ARM";
        case Slot::LeftLeg:       return "LEFT LEG";
        case Slot::RightLeg:      return "RIGHT LEG";
        case Slot::Reactor:       return "REACTOR";
        case Slot::JumpJets:      return "JUMP JETS";
        case Slot::LeftShoulder:  return "L. SHOULDER";
        case Slot::RightShoulder: return "R. SHOULDER";
        case Slot::LeftHand:      return "LEFT HAND";
        case Slot::RightHand:     return "RIGHT HAND";
        case Slot::Count: break;
    }
    return "";
}

bool AllyFactorySystem::itemFitsSlot(ItemId item, Slot slot) {
    if (item == ItemId::None) return false;
    const ItemDef& def = Inventory::itemDef(item);
    switch (slot) {
        case Slot::Head:     return MechLoadout::isHeadPartItem(item);
        case Slot::Torso:    return MechLoadout::isTorsoPartItem(item);
        case Slot::LeftArm:
        case Slot::RightArm: return MechLoadout::isArmPartItem(item);
        case Slot::LeftLeg:
        case Slot::RightLeg: return MechLoadout::isLegPartItem(item);
        case Slot::Reactor:  return MechLoadout::isReactorPartItem(item);
        case Slot::JumpJets: return MechLoadout::isJumpJetsPartItem(item);
        case Slot::LeftShoulder:
        case Slot::RightShoulder:
            return def.isWeapon && def.shoulderWeapon;
        case Slot::LeftHand:
        case Slot::RightHand:
            return def.isWeapon && !def.shoulderWeapon;
        case Slot::Count:
            break;
    }
    return false;
}

bool AllyFactorySystem::canPowerUp() const {
    return MechLoadout::isHeadPartItem(slots_[static_cast<size_t>(Slot::Head)]) &&
           MechLoadout::isTorsoPartItem(slots_[static_cast<size_t>(Slot::Torso)]) &&
           MechLoadout::isLegPartItem(slots_[static_cast<size_t>(Slot::LeftLeg)]) &&
           MechLoadout::isLegPartItem(slots_[static_cast<size_t>(Slot::RightLeg)]) &&
           MechLoadout::isArmPartItem(slots_[static_cast<size_t>(Slot::LeftArm)]) &&
           MechLoadout::isArmPartItem(slots_[static_cast<size_t>(Slot::RightArm)]) &&
           MechLoadout::isReactorPartItem(slots_[static_cast<size_t>(Slot::Reactor)]);
}

std::string AllyFactorySystem::missingCorePartsSummary() const {
    static constexpr Slot kCore[7] = {
        Slot::Head, Slot::Torso, Slot::LeftLeg, Slot::RightLeg,
        Slot::LeftArm, Slot::RightArm, Slot::Reactor,
    };
    std::string out;
    for (Slot s : kCore) {
        if (slots_[static_cast<size_t>(s)] == ItemId::None) {
            if (!out.empty()) out += ", ";
            out += slotLabel(s);
        }
    }
    return out;
}

bool AllyFactorySystem::hasMissingOptionalParts() const {
    static constexpr Slot kOpt[5] = {
        Slot::JumpJets, Slot::LeftShoulder, Slot::RightShoulder,
        Slot::LeftHand, Slot::RightHand,
    };
    for (Slot s : kOpt) {
        if (slots_[static_cast<size_t>(s)] == ItemId::None) return true;
    }
    return false;
}

std::string AllyFactorySystem::missingOptionalPartsSummary() const {
    static constexpr Slot kOpt[5] = {
        Slot::JumpJets, Slot::LeftShoulder, Slot::RightShoulder,
        Slot::LeftHand, Slot::RightHand,
    };
    std::string out;
    for (Slot s : kOpt) {
        if (slots_[static_cast<size_t>(s)] == ItemId::None) {
            if (!out.empty()) out += ", ";
            out += slotLabel(s);
        }
    }
    return out;
}

void AllyFactorySystem::syncDisplayRig() {
    displayRig_.position = factoryPos_;
    displayRig_.yaw = factoryYaw_;
    displayRig_.pelvisYaw = factoryYaw_;
    displayRig_.visible = !poweredUp_;

    displayRig_.partHidden[static_cast<int>(RobotPart::Head)] =
        (slots_[static_cast<size_t>(Slot::Head)] == ItemId::None);
    displayRig_.partHidden[static_cast<int>(RobotPart::Torso)] =
        (slots_[static_cast<size_t>(Slot::Torso)] == ItemId::None);
    displayRig_.partHidden[static_cast<int>(RobotPart::ArmL)] =
        (slots_[static_cast<size_t>(Slot::LeftArm)] == ItemId::None);
    displayRig_.partHidden[static_cast<int>(RobotPart::ArmR)] =
        (slots_[static_cast<size_t>(Slot::RightArm)] == ItemId::None);
    displayRig_.partHidden[static_cast<int>(RobotPart::LegL)] =
        (slots_[static_cast<size_t>(Slot::LeftLeg)] == ItemId::None);
    displayRig_.partHidden[static_cast<int>(RobotPart::LegR)] =
        (slots_[static_cast<size_t>(Slot::RightLeg)] == ItemId::None);

    const ItemId lh = slots_[static_cast<size_t>(Slot::LeftHand)];
    const ItemId rh = slots_[static_cast<size_t>(Slot::RightHand)];
    const ItemId ls = slots_[static_cast<size_t>(Slot::LeftShoulder)];
    const ItemId rs = slots_[static_cast<size_t>(Slot::RightShoulder)];
    const bool rifle = MechLoadout::isRifleItem(lh) && MechLoadout::isRifleItem(rh);
    const bool rightPistol = MechLoadout::isPistolItem(rh);
    const bool leftPistol = MechLoadout::isPistolItem(lh);
    displayRig_.setEquippedHandWeapons(rightPistol, leftPistol, rifle);
    displayRig_.setShoulderRockets(MechLoadout::isRocketPodItem(rs),
                                   MechLoadout::isRocketPodItem(ls));
    displayRig_.setShoulderMissiles(MechLoadout::isMissilePodItem(rs),
                                    MechLoadout::isMissilePodItem(ls));
    displayRig_.aimArms(0.0f, 0.0f);
    displayRig_.settleWalk(1.0f);
}

void AllyFactorySystem::applyLoadoutToAlly(AIRobot& ally) const {
    const ItemId lh = slots_[static_cast<size_t>(Slot::LeftHand)];
    const ItemId rh = slots_[static_cast<size_t>(Slot::RightHand)];
    const ItemId ls = slots_[static_cast<size_t>(Slot::LeftShoulder)];
    const ItemId rs = slots_[static_cast<size_t>(Slot::RightShoulder)];

    const bool rifle = MechLoadout::isRifleItem(lh) && MechLoadout::isRifleItem(rh);
    const bool rightPistol = MechLoadout::isPistolItem(rh);
    const bool leftPistol = MechLoadout::isPistolItem(lh);
    float range = 200.0f;
    float damage = 5.0f;
    if (rifle) {
        const ItemDef& def = Inventory::itemDef(lh);
        range = def.weaponRange;
        damage = def.weaponDamage;
    } else if (rightPistol || leftPistol) {
        float bestR = 0.0f;
        float dmgSum = 0.0f;
        int n = 0;
        if (rightPistol) {
            const ItemDef& d = Inventory::itemDef(rh);
            bestR = std::max(bestR, d.weaponRange);
            dmgSum += d.weaponDamage;
            ++n;
        }
        if (leftPistol) {
            const ItemDef& d = Inventory::itemDef(lh);
            bestR = std::max(bestR, d.weaponRange);
            dmgSum += d.weaponDamage;
            ++n;
        }
        range = bestR;
        damage = n > 0 ? (dmgSum / static_cast<float>(n)) : 5.0f;
    }
    RobotPartTiers allyTiers{};
    allyTiers.head = Inventory::isTier2Item(slots_[static_cast<size_t>(Slot::Head)]) ? 2 : 1;
    allyTiers.torso = Inventory::isTier2Item(slots_[static_cast<size_t>(Slot::Torso)]) ? 2 : 1;
    allyTiers.armL = Inventory::isTier2Item(slots_[static_cast<size_t>(Slot::LeftArm)]) ? 2 : 1;
    allyTiers.armR = Inventory::isTier2Item(slots_[static_cast<size_t>(Slot::RightArm)]) ? 2 : 1;
    allyTiers.legL = Inventory::isTier2Item(slots_[static_cast<size_t>(Slot::LeftLeg)]) ? 2 : 1;
    allyTiers.legR = Inventory::isTier2Item(slots_[static_cast<size_t>(Slot::RightLeg)]) ? 2 : 1;
    allyTiers.reactor = Inventory::isTier2Item(slots_[static_cast<size_t>(Slot::Reactor)]) ? 2 : 1;
    allyTiers.jumpJets = Inventory::isTier2Item(slots_[static_cast<size_t>(Slot::JumpJets)]) ? 2 : 1;
    allyTiers.handWeapon = (Inventory::isTier2Item(lh) || Inventory::isTier2Item(rh)) ? 2 : 1;
    allyTiers.shoulderRocket =
        (Inventory::isTier2Item(ls) && MechLoadout::isRocketPodItem(ls)) ||
        (Inventory::isTier2Item(rs) && MechLoadout::isRocketPodItem(rs))
            ? 2
            : 1;
    allyTiers.shoulderMissile =
        (Inventory::isTier2Item(ls) && MechLoadout::isMissilePodItem(ls)) ||
        (Inventory::isTier2Item(rs) && MechLoadout::isMissilePodItem(rs))
            ? 2
            : 1;
    ally.applyTieredLoadout(allyTiers);
    ally.rig.setEquippedHandWeapons(rightPistol, leftPistol, rifle, range, damage);
    ally.rig.setShoulderRockets(MechLoadout::isRocketPodItem(rs),
                                MechLoadout::isRocketPodItem(ls));
    ally.rig.setShoulderMissiles(MechLoadout::isMissilePodItem(rs),
                                 MechLoadout::isMissilePodItem(ls));
    ally.setJumpJetsInstalled(
        MechLoadout::isJumpJetsPartItem(slots_[static_cast<size_t>(Slot::JumpJets)]));
    for (int p = 0; p < kRobotPartCount; ++p) {
        ally.rig.partHidden[p] = false;
    }
}

bool AllyFactorySystem::collectSparePartsCache(Inventory& inventory, std::string* messageOut) {
    if (!enabled_ || sparePartsTaken_ || sparePartsRemaining_.empty()) return false;
    // Heavy mech parts occupy 4-5 slots (4-5t) each, so dispense every remaining
    // part that currently fits in the 10-slot / 10-ton cargo bay!
    std::vector<ItemId> leftover;
    std::string collectedNames;
    int takenCount = 0;
    for (ItemId id : sparePartsRemaining_) {
        const ItemDef& def = Inventory::itemDef(id);
        if (inventory.canFitItem(id) && inventory.addItem(id, def.unitWeightTons) > 1e-4f) {
            if (!collectedNames.empty()) collectedNames += ", ";
            collectedNames += def.shortLabel;
            ++takenCount;
        } else {
            leftover.push_back(id);
        }
    }
    if (takenCount == 0) {
        const ItemDef& nextDef = Inventory::itemDef(sparePartsRemaining_.front());
        if (messageOut) {
            *messageOut = TextFormat("NEED %d SLOTS & %.1ft FOR %s",
                                     nextDef.slotCost, nextDef.unitWeightTons, nextDef.name);
        }
        return false;
    }
    sparePartsRemaining_ = std::move(leftover);
    sparePartsTaken_ = sparePartsRemaining_.empty();
    if (messageOut) {
        if (sparePartsTaken_) {
            *messageOut = TextFormat("COLLECTED: %s (CRATE EMPTY)", collectedNames.c_str());
        } else {
            *messageOut = TextFormat("COLLECTED: %s (%d LEFT IN CRATE)",
                                     collectedNames.c_str(),
                                     static_cast<int>(sparePartsRemaining_.size()));
        }
    }
    return true;
}

bool AllyFactorySystem::installFromInventorySlot(int invSlotIdx, Slot targetSlot,
                                                 Inventory& inventory,
                                                 std::string* messageOut) {
    if (poweredUp_) {
        if (messageOut) *messageOut = "RETURN ALLY TO FACTORY FIRST TO CHANGE PARTS";
        return false;
    }
    const int headIdx = inventory.resolveHeadSlot(invSlotIdx);
    if (headIdx < 0) return false;
    const InventorySlot src = inventory.slots()[static_cast<size_t>(headIdx)];
    if (src.empty()) return false;
    if (!itemFitsSlot(src.id, targetSlot)) {
        if (messageOut) *messageOut = "PART DOES NOT FIT THIS SLOT";
        return false;
    }

    const ItemId newItem = src.id;
    const ItemDef& newDef = Inventory::itemDef(newItem);
    const bool isHand = (targetSlot == Slot::LeftHand || targetSlot == Slot::RightHand);
    const bool curRifle =
        MechLoadout::isRifleItem(slots_[static_cast<size_t>(Slot::LeftHand)]) &&
        MechLoadout::isRifleItem(slots_[static_cast<size_t>(Slot::RightHand)]);

    ItemId displaced[2] = {ItemId::None, ItemId::None};
    int displacedCount = 0;
    if (isHand) {
        if (newDef.twoHanded) {
            if (curRifle) {
                displaced[displacedCount++] = slots_[static_cast<size_t>(Slot::LeftHand)];
            } else {
                if (slots_[static_cast<size_t>(Slot::LeftHand)] != ItemId::None) {
                    displaced[displacedCount++] = slots_[static_cast<size_t>(Slot::LeftHand)];
                }
                if (slots_[static_cast<size_t>(Slot::RightHand)] != ItemId::None) {
                    displaced[displacedCount++] = slots_[static_cast<size_t>(Slot::RightHand)];
                }
            }
        } else if (curRifle) {
            displaced[displacedCount++] = slots_[static_cast<size_t>(Slot::LeftHand)];
        } else if (slots_[static_cast<size_t>(targetSlot)] != ItemId::None) {
            displaced[displacedCount++] = slots_[static_cast<size_t>(targetSlot)];
        }
    } else if (slots_[static_cast<size_t>(targetSlot)] != ItemId::None) {
        displaced[displacedCount++] = slots_[static_cast<size_t>(targetSlot)];
    }

    const float srcWt = src.weightTons;
    inventory.clearSlot(headIdx);
    int dispSlots = 0;
    float dispWt = 0.0f;
    for (int i = 0; i < displacedCount; ++i) {
        const ItemDef& d = Inventory::itemDef(displaced[i]);
        dispSlots += std::max(1, d.slotCost);
        dispWt += d.unitWeightTons;
    }
    if (dispSlots > inventory.freeSlotCount() || dispWt > inventory.remainingCapacityTons() + 1e-4f) {
        inventory.addItem(src.id, srcWt);
        if (messageOut) *messageOut = "NEED FREE INVENTORY SPACE TO SWAP PART";
        return false;
    }

    for (int i = 0; i < displacedCount; ++i) {
        inventory.addItem(displaced[i], Inventory::itemDef(displaced[i]).unitWeightTons);
    }

    if (isHand) {
        if (newDef.twoHanded) {
            slots_[static_cast<size_t>(Slot::LeftHand)] = newItem;
            slots_[static_cast<size_t>(Slot::RightHand)] = newItem;
        } else {
            if (curRifle) {
                slots_[static_cast<size_t>(Slot::LeftHand)] = ItemId::None;
                slots_[static_cast<size_t>(Slot::RightHand)] = ItemId::None;
            }
            slots_[static_cast<size_t>(targetSlot)] = newItem;
        }
    } else {
        slots_[static_cast<size_t>(targetSlot)] = newItem;
    }

    syncDisplayRig();
    warningOpen_ = false;
    terminalStatusError_ = false;
    terminalStatus_ = TextFormat("INSTALLED %s -> %s", newDef.name, slotLabel(targetSlot));
    if (messageOut) *messageOut = terminalStatus_;
    return true;
}

bool AllyFactorySystem::removeSlotToInventory(Slot sourceSlot, Inventory& inventory,
                                              std::string* messageOut) {
    if (poweredUp_) return false;
    const ItemId item = slots_[static_cast<size_t>(sourceSlot)];
    if (item == ItemId::None) return false;
    const ItemDef& def = Inventory::itemDef(item);
    if (!inventory.canFitItem(item)) {
        terminalStatusError_ = true;
        terminalStatus_ = TextFormat("NEED %d SLOTS & %.1ft TO REMOVE %s",
                                     def.slotCost, def.unitWeightTons, def.shortLabel);
        if (messageOut) *messageOut = terminalStatus_;
        return false;
    }

    inventory.addItem(item, def.unitWeightTons);
    const bool isHand = (sourceSlot == Slot::LeftHand || sourceSlot == Slot::RightHand);
    if (isHand && MechLoadout::isRifleItem(item)) {
        slots_[static_cast<size_t>(Slot::LeftHand)] = ItemId::None;
        slots_[static_cast<size_t>(Slot::RightHand)] = ItemId::None;
    } else {
        slots_[static_cast<size_t>(sourceSlot)] = ItemId::None;
    }
    syncDisplayRig();
    warningOpen_ = false;
    terminalStatusError_ = false;
    terminalStatus_ = TextFormat("REMOVED %s TO INVENTORY", def.name);
    if (messageOut) *messageOut = terminalStatus_;
    return true;
}

AllyFactorySystem::UiAction AllyFactorySystem::requestPowerUp(std::string* messageOut) {
    if (!canPowerUp()) {
        terminalStatusError_ = true;
        terminalStatus_ = "MISSING CORE PARTS: " + missingCorePartsSummary();
        if (messageOut) *messageOut = terminalStatus_;
        warningOpen_ = false;
        return UiAction::None;
    }
    if (hasMissingOptionalParts()) {
        warningOpen_ = true;
        terminalStatusError_ = false;
        terminalStatus_ = "OPTIONAL PARTS MISSING - CONFIRM PROCEED";
        if (messageOut) *messageOut = terminalStatus_;
        return UiAction::None;
    }
    warningOpen_ = false;
    return UiAction::PowerUpAlly;
}

AllyFactorySystem::UiAction AllyFactorySystem::confirmPowerUp() {
    warningOpen_ = false;
    if (!canPowerUp()) return UiAction::None;
    return UiAction::PowerUpAlly;
}

void AllyFactorySystem::markPoweredUp(AllyCommandMode initialMode) {
    poweredUp_ = true;
    mode_ = (initialMode == AllyCommandMode::Docked) ? AllyCommandMode::Follow : initialMode;
    terminalOpen_ = false;
    warningOpen_ = false;
    syncDisplayRig();
}

void AllyFactorySystem::markDocked() {
    poweredUp_ = false;
    mode_ = AllyCommandMode::Docked;
    allyMenuOpen_ = false;
    syncDisplayRig();
}

void AllyFactorySystem::openTerminal() {
    if (!enabled_ || poweredUp_) return;
    terminalOpen_ = true;
    warningOpen_ = false;
    allyMenuOpen_ = false;
    draggingFromInv_ = false;
    dragInvIdx_ = -1;
    dragItem_ = ItemId::None;
}

void AllyFactorySystem::closeTerminal() {
    terminalOpen_ = false;
    warningOpen_ = false;
    draggingFromInv_ = false;
    dragInvIdx_ = -1;
    dragItem_ = ItemId::None;
}

void AllyFactorySystem::openAllyMenu() {
    if (!poweredUp_) return;
    allyMenuOpen_ = true;
    terminalOpen_ = false;
}

void AllyFactorySystem::closeAllyMenu() { allyMenuOpen_ = false; }

AllyFactorySystem::PromptInfo AllyFactorySystem::queryPrompt(
    const Vector3& playerPos, const AIRobot* liveAlly) const {
    PromptInfo info{};
    if (!enabled_) return info;

    // 1. Live powered-up ally command link prompt when standing near the ally.
    if (poweredUp_ && liveAlly != nullptr && liveAlly->health > 0.0f) {
        const float distAlly = Vector3Distance(playerPos, liveAlly->position);
        if (distAlly <= kAllyInteractRange) {
            const char* modeTag =
                (mode_ == AllyCommandMode::Sentry)
                    ? "SENTRY"
                    : ((mode_ == AllyCommandMode::ReturningToFactory) ? "RETURNING" : "FOLLOW");
            info.visible = true;
            info.isAllyRobot = true;
            info.text = TextFormat("[E] COMMAND ALLY SR2  [%s]", modeTag);
            return info;
        }
    }

    // 2. Spare SR2 Parts Supply Crate in the South-East workshop corner.
    if (!sparePartsTaken_ && !sparePartsRemaining_.empty() &&
        std::fabs(playerPos.y - factoryPos_.y) < 5.0f) {
        const float dCrate = Vector3Distance(playerPos, sparePartsCratePos());
        if (dCrate <= 11.5f) {
            info.visible = true;
            info.isSpareCache = true;
            info.text = TextFormat("[E] COLLECT SPARE SR2 PARTS (%d LEFT IN CRATE)",
                                   static_cast<int>(sparePartsRemaining_.size()));
            return info;
        }
    }

    // 3. Basement Ally Factory Terminal prompt when standing near the assembly bay / console.
    if (!poweredUp_ && std::fabs(playerPos.y - factoryPos_.y) < 5.0f) {
        const Vector3 consolePos{factoryPos_.x - 10.0f, factoryPos_.y, factoryPos_.z - 10.5f};
        const float dBay = Vector3Distance(playerPos, factoryPos_);
        const float dCon = Vector3Distance(playerPos, consolePos);
        if (std::min(dBay, dCon) <= kFactoryInteractRange) {
            info.visible = true;
            info.isAllyRobot = false;
            info.text = "[E] ACCESS ALLY ROBOT FACTORY TERMINAL";
            return info;
        }
    }
    return info;
}

AllyFactorySystem::TerminalLayout AllyFactorySystem::computeTerminalLayout() const {
    TerminalLayout lay{};
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    const float panelW = std::min(780.0f, sw - 340.0f);
    const float panelH = std::min(620.0f, sh - 76.0f);
    const float px = std::max(18.0f, (sw - 300.0f - panelW) * 0.5f);
    const float py = (sh - panelH) * 0.5f;
    lay.panel = Rectangle{px, py, panelW, panelH};

    const float pad = 16.0f;
    const float topY = py + 52.0f;
    const float contentH = panelH - 124.0f;
    const float colW = 192.0f;
    const float midW = std::max(160.0f, panelW - colW * 2.0f - pad * 4.0f);
    lay.schematic = Rectangle{px + pad + colW + pad, topY, midW, contentH};

    const float rowGap = 7.0f;
    const float rowH = (contentH - rowGap * 5.0f) / 6.0f;
    static constexpr Slot kLeftCol[6] = {
        Slot::Head, Slot::Torso, Slot::LeftArm, Slot::LeftLeg, Slot::Reactor, Slot::JumpJets
    };
    static constexpr Slot kRightCol[6] = {
        Slot::RightArm, Slot::RightLeg, Slot::LeftShoulder,
        Slot::RightShoulder, Slot::LeftHand, Slot::RightHand
    };
    for (int i = 0; i < 6; ++i) {
        const float ry = topY + static_cast<float>(i) * (rowH + rowGap);
        lay.slots[static_cast<int>(kLeftCol[i])] = Rectangle{px + pad, ry, colW, rowH};
        lay.slots[static_cast<int>(kRightCol[i])] =
            Rectangle{px + panelW - pad - colW, ry, colW, rowH};
    }

    const float btnY = py + panelH - 52.0f;
    lay.powerUpBtn = Rectangle{px + panelW * 0.5f - 118.0f, btnY, 236.0f, 36.0f};
    lay.closeBtn = Rectangle{px + panelW - 106.0f, py + 10.0f, 90.0f, 28.0f};

    const float mw = 460.0f;
    const float mh = 196.0f;
    lay.warnModal = Rectangle{px + (panelW - mw) * 0.5f, py + (panelH - mh) * 0.5f, mw, mh};
    lay.warnProceedBtn = Rectangle{lay.warnModal.x + 36.0f, lay.warnModal.y + mh - 52.0f, 176.0f, 36.0f};
    lay.warnCancelBtn = Rectangle{lay.warnModal.x + mw - 212.0f, lay.warnModal.y + mh - 52.0f, 176.0f, 36.0f};
    return lay;
}

AllyFactorySystem::AllyMenuLayout AllyFactorySystem::computeAllyMenuLayout() const {
    AllyMenuLayout lay{};
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    const float pw = 420.0f;
    const float ph = 296.0f;
    const float px = (sw - pw) * 0.5f;
    const float py = (sh - ph) * 0.5f;
    lay.panel = Rectangle{px, py, pw, ph};
    lay.followBtn = Rectangle{px + 24.0f, py + 72.0f, pw - 48.0f, 48.0f};
    lay.sentryBtn = Rectangle{px + 24.0f, py + 130.0f, pw - 48.0f, 48.0f};
    lay.returnBtn = Rectangle{px + 24.0f, py + 188.0f, pw - 48.0f, 48.0f};
    lay.closeBtn  = Rectangle{px + pw * 0.5f - 76.0f, py + 248.0f, 152.0f, 32.0f};
    return lay;
}

int AllyFactorySystem::hitTestSlot(const TerminalLayout& lay, Vector2 mouse) const {
    for (int i = 0; i < kSlotCount; ++i) {
        if (CheckCollisionPointRec(mouse, lay.slots[i])) return i;
    }
    return -1;
}

AllyFactorySystem::UiAction AllyFactorySystem::updateUi(Inventory& inventory,
                                                        std::string* messageOut) {
    const Vector2 mouse = GetMousePosition();

    // 1. Live Ally [E] Command Menu handling.
    if (allyMenuOpen_) {
        if (InputManager::uiBackPressed()) {
            closeAllyMenu();
            return UiAction::None;
        }
        const AllyMenuLayout lay = computeAllyMenuLayout();
        if (InputManager::uiConfirmPressed()) {
            if (CheckCollisionPointRec(mouse, lay.followBtn)) {
                closeAllyMenu();
                return UiAction::CommandFollow;
            }
            if (CheckCollisionPointRec(mouse, lay.sentryBtn)) {
                closeAllyMenu();
                return UiAction::CommandSentry;
            }
            if (CheckCollisionPointRec(mouse, lay.returnBtn)) {
                closeAllyMenu();
                return UiAction::CommandReturnToFactory;
            }
            if (CheckCollisionPointRec(mouse, lay.closeBtn)) {
                closeAllyMenu();
                return UiAction::None;
            }
        }
        return UiAction::None;
    }

    if (!terminalOpen_) return UiAction::None;

    if (InputManager::uiBackPressed()) {
        if (warningOpen_) {
            warningOpen_ = false;
        } else {
            closeTerminal();
        }
        return UiAction::None;
    }

    const TerminalLayout lay = computeTerminalLayout();

    // Warning confirmation modal takes priority when open.
    if (warningOpen_) {
        if (InputManager::uiConfirmPressed()) {
            if (CheckCollisionPointRec(mouse, lay.warnProceedBtn)) {
                return confirmPowerUp();
            }
            if (CheckCollisionPointRec(mouse, lay.warnCancelBtn)) {
                warningOpen_ = false;
                return UiAction::None;
            }
        }
        return UiAction::None;
    }

    // Start drag from Inventory or click terminal buttons / remove installed slot.
    if (InputManager::uiConfirmPressed()) {
        if (CheckCollisionPointRec(mouse, lay.closeBtn)) {
            closeTerminal();
            return UiAction::None;
        }
        if (CheckCollisionPointRec(mouse, lay.powerUpBtn)) {
            return requestPowerUp(messageOut);
        }
        const int invHit = inventory.hitTestSlot(mouse);
        if (invHit >= 0) {
            const InventorySlot s = inventory.slots()[static_cast<size_t>(invHit)];
            if (!s.empty() &&
                (Inventory::itemDef(s.id).isMechPart || Inventory::itemDef(s.id).isWeapon)) {
                draggingFromInv_ = true;
                dragInvIdx_ = invHit;
                dragItem_ = s.id;
            }
        }
    }

    // Right-click an installed terminal slot to return that part/weapon to Inventory.
    if (InputManager::uiSecondaryPressed()) {
        const int slotHit = hitTestSlot(lay, mouse);
        if (slotHit >= 0) {
            removeSlotToInventory(static_cast<Slot>(slotHit), inventory, messageOut);
        }
    }

    // Drop dragged inventory part/weapon onto a compatible terminal slot!
    if (draggingFromInv_ && InputManager::uiConfirmReleased()) {
        const int slotHit = hitTestSlot(lay, mouse);
        if (slotHit >= 0) {
            installFromInventorySlot(dragInvIdx_, static_cast<Slot>(slotHit), inventory, messageOut);
        }
        draggingFromInv_ = false;
        dragInvIdx_ = -1;
        dragItem_ = ItemId::None;
    }

    return UiAction::None;
}

void AllyFactorySystem::drawRig() const {
    if (!enabled_ || poweredUp_) return;
    displayRig_.draw(RigLod::Full);
}

void AllyFactorySystem::drawScaffolding(const LightingSystem& lighting, float timeSec) const {
    if (!enabled_) return;

    const float fx = factoryPos_.x;
    const float fy = factoryPos_.y;
    const float fz = factoryPos_.z;
    const Color clampSteel = ColorHex(0x505c6c);
    const Color clampDark  = ColorHex(0x303844);
    const Color clampAmber = ColorHex(0xf0a832);
    const Color cableCol   = ColorHex(0x28303c);

    // 1. Mechanical factory support scaffolding & holding clamps gripping the SR2 upright!
    //    Retract slightly once powered up & deployed so the empty cradle looks ready.
    const float grip = poweredUp_ ? 0.0f : 1.0f;
    const float clampReach = 2.6f + 6.8f * grip;

    // Overhead twin steel suspension hoist cables + magnetic dorsal yoke holding torso upright.
    if (!poweredUp_) {
        for (const float cz : {-0.95f, 0.95f}) {
            lighting.drawCube(Vector3{fx + 0.35f, fy + 9.2f, fz + cz},
                              Vector3{0.20f, 8.2f, 0.20f}, cableCol, 0.0f, false, 1.0f,
                              0.0f, 0.0f, SurfaceKind::Metal);
        }
        // Armored overhead magnetic dorsal suspension clamp gripping the upper torso.
        lighting.drawCube(Vector3{fx + 0.45f, fy + 5.1f, fz},
                          Vector3{1.5f, 0.72f, 2.7f}, clampSteel, 0.0f, false, 1.0f,
                          0.0f, 0.0f, SurfaceKind::Metal);
        lighting.drawCube(Vector3{fx + 0.45f, fy + 5.45f, fz},
                          Vector3{1.1f, 0.22f, 2.2f}, clampAmber, 0.0f, true, 1.25f,
                          0.0f, 0.0f, SurfaceKind::Default);

        // Under-chassis hydraulic support stanchion beneath the missing Right Leg hip!
        if (slots_[static_cast<size_t>(Slot::RightLeg)] == ItemId::None) {
            lighting.drawCube(Vector3{fx, fy + 1.55f, fz + 0.72f},
                              Vector3{0.68f, 3.1f, 0.68f}, clampDark, 0.0f, false, 1.0f,
                              0.0f, 0.0f, SurfaceKind::Metal);
            lighting.drawCube(Vector3{fx, fy + 2.95f, fz + 0.72f},
                              Vector3{1.15f, 0.45f, 1.15f}, clampAmber, 0.0f, false, 1.0f,
                              0.0f, 0.0f, SurfaceKind::Metal);
        }
    }

    // Twin articulated horizontal hydraulic stabilizer arms extending from the flanking gantry pylons.
    for (const float side : {-1.0f, 1.0f}) {
        const float pylonZ = fz + side * 10.5f;
        const float armLen = clampReach;
        const float midZ = pylonZ - side * (armLen * 0.5f);
        lighting.drawCube(Vector3{fx + 0.2f, fy + 3.7f, midZ},
                          Vector3{0.62f, 0.68f, armLen}, clampSteel, 0.0f, false, 1.0f,
                          0.0f, 0.0f, SurfaceKind::Metal);
        // Locking claw jaw at the inner tip bracing the SR2's torso waist.
        const float jawZ = pylonZ - side * armLen;
        lighting.drawCube(Vector3{fx + 0.2f, fy + 3.7f, jawZ},
                          Vector3{1.45f, 1.15f, 0.48f}, clampAmber, 0.0f, false, 1.0f,
                          0.0f, 0.0f, SurfaceKind::Metal);
        // Diagonal brace strut down to the gantry base.
        lighting.drawCube(Vector3{fx + 0.2f, fy + 2.2f, pylonZ - side * 2.2f},
                          Vector3{0.44f, 3.2f, 0.44f}, clampDark, 0.0f, false, 1.0f,
                          side * 0.55f, 0.0f, SurfaceKind::Metal);
    }

    // 3. Spare SR2 Parts Supply Crate in the South-East workshop alcove.
    const Vector3 crate = sparePartsCratePos();
    const Color crateBody = sparePartsTaken_ ? ColorHex(0x283238) : ColorHex(0x2e4c44);
    const Color crateStrip = sparePartsTaken_ ? ColorHex(0x465258) : kTermBorder;
    lighting.drawCube(Vector3{crate.x, crate.y + 1.4f, crate.z},
                      Vector3{4.6f, 2.8f, 3.2f}, crateBody, 0.0f, false, 1.0f,
                      0.0f, 0.0f, SurfaceKind::Metal);
    lighting.drawCube(Vector3{crate.x, crate.y + 2.85f, crate.z},
                      Vector3{4.8f, 0.26f, 3.4f}, clampDark, 0.0f, false, 1.0f,
                      0.0f, 0.0f, SurfaceKind::Metal);
    lighting.drawCube(Vector3{crate.x - 2.34f, crate.y + 1.85f, crate.z},
                      Vector3{0.10f, 0.55f, 2.4f}, crateStrip, 0.0f, !sparePartsTaken_,
                      sparePartsTaken_ ? 1.0f : 1.35f, 0.0f, 0.0f, SurfaceKind::Default);
    (void)timeSec;
}

void AllyFactorySystem::drawEffects(float timeSec) const {
    if (!enabled_) return;
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    const float pulse = 0.65f + 0.35f * std::sin(timeSec * 3.8f);
    if (!poweredUp_) {
        // Green CRT terminal glow beacon above the console pedestal.
        const Vector3 conTop{factoryPos_.x - 10.0f, factoryPos_.y + 6.1f, factoryPos_.z - 10.5f};
        DrawSphere(conTop, 0.45f * pulse, Fade(kTermBorder, 0.70f * pulse));
        // Subtle vertical diagnostic laser scan beam over the half-finished SR2.
        const float scanY = factoryPos_.y + 1.2f + (0.5f + 0.5f * std::sin(timeSec * 2.2f)) * 4.8f;
        DrawCylinderWires(Vector3{factoryPos_.x, scanY, factoryPos_.z}, 2.4f, 2.4f, 0.08f, 12,
                          Fade(kTermBorder, 0.40f));
    }
    if (!sparePartsTaken_) {
        const Vector3 crateTop = Vector3Add(sparePartsCratePos(), Vector3{0.0f, 3.55f, 0.0f});
        DrawSphere(crateTop, 0.38f * pulse, Fade(kTermAmber, 0.72f * pulse));
    }
    rlEnableDepthMask();
    EndBlendMode();
}

void AllyFactorySystem::drawTerminalSchematic(const Rectangle& area) const {
    DrawRectangleRec(area, Color{4, 12, 10, 225});
    DrawRectangleLinesEx(area, 1.0f, Fade(kTermBorder, 0.55f));

    const float cx = area.x + area.width * 0.5f;
    const float s = std::min(area.width / 230.0f, area.height / 370.0f);
    const float top = area.y + (area.height - 340.0f * s) * 0.5f;

    auto drawPartBox = [&](Rectangle r, Slot slot, const char* tag, bool labelTop = false) {
        const bool present = slots_[static_cast<size_t>(slot)] != ItemId::None;
        if (present) {
            DrawRectangleRounded(r, 0.16f, 4, Color{24, 92, 72, 220});
            DrawRectangleRoundedLinesEx(r, 0.16f, 4, 1.8f, kTermBorder);
        } else {
            DrawRectangleRounded(r, 0.16f, 4, Color{42, 18, 16, 110});
            DrawRectangleRoundedLinesEx(r, 0.16f, 4, 1.5f, kTermMissingBorder);
        }
        const int tw = MeasureText(tag, 9);
        const float ty = labelTop ? (r.y + 7.0f) : (r.y + (r.height - 9.0f) * 0.5f);
        DrawText(tag, static_cast<int>(r.x + (r.width - tw) * 0.5f),
                 static_cast<int>(ty), 9,
                 present ? kTermText : kTermMissingBorder);
    };

    // Suspension hoist cables depicted in schematic while missing parts!
    DrawLineEx(Vector2{cx - 18.0f * s, area.y + 8.0f}, Vector2{cx - 18.0f * s, top + 64.0f * s},
               2.0f, Fade(kTermAmber, 0.55f));
    DrawLineEx(Vector2{cx + 18.0f * s, area.y + 8.0f}, Vector2{cx + 18.0f * s, top + 64.0f * s},
               2.0f, Fade(kTermAmber, 0.55f));

    // Head, Torso, Reactor, JumpJets, Arms, Legs, Shoulders
    drawPartBox(Rectangle{cx - 22.0f * s, top + 12.0f * s, 44.0f * s, 38.0f * s}, Slot::Head, "HEAD");
    drawPartBox(Rectangle{cx - 42.0f * s, top + 58.0f * s, 84.0f * s, 96.0f * s}, Slot::Torso, "TORSO", true);
    drawPartBox(Rectangle{cx - 18.0f * s, top + 90.0f * s, 36.0f * s, 36.0f * s}, Slot::Reactor, "CORE");
    drawPartBox(Rectangle{cx - 82.0f * s, top + 64.0f * s, 32.0f * s, 98.0f * s}, Slot::LeftArm, "L.ARM");
    drawPartBox(Rectangle{cx + 50.0f * s, top + 64.0f * s, 32.0f * s, 98.0f * s}, Slot::RightArm, "R.ARM");
    drawPartBox(Rectangle{cx - 38.0f * s, top + 162.0f * s, 32.0f * s, 128.0f * s}, Slot::LeftLeg, "L.LEG");
    drawPartBox(Rectangle{cx + 6.0f * s,  top + 162.0f * s, 32.0f * s, 128.0f * s}, Slot::RightLeg, "R.LEG");
    drawPartBox(Rectangle{cx - 86.0f * s, top + 20.0f * s, 34.0f * s, 32.0f * s}, Slot::LeftShoulder, "L.SH");
    drawPartBox(Rectangle{cx + 52.0f * s, top + 20.0f * s, 34.0f * s, 32.0f * s}, Slot::RightShoulder, "R.SH");

    const char* footer = canPowerUp() ? "CORE SYSTEMS: ONLINE READY" : "CORE SYSTEMS: INCOMPLETE";
    const int fw = MeasureText(footer, 11);
    DrawText(footer, static_cast<int>(cx - fw * 0.5f),
             static_cast<int>(area.y + area.height - 20.0f), 11,
             canPowerUp() ? kTermValid : kTermAmber);
}

void AllyFactorySystem::drawTerminalSlotCard(const Rectangle& r, Slot slot, bool hovered,
                                             bool dragValid, bool dragInvalid) const {
    const ItemId item = slots_[static_cast<size_t>(slot)];
    const bool filled = item != ItemId::None;
    const bool mandatory =
        (slot == Slot::Head || slot == Slot::Torso || slot == Slot::LeftArm ||
         slot == Slot::RightArm || slot == Slot::LeftLeg || slot == Slot::RightLeg ||
         slot == Slot::Reactor);

    DrawRectangleRec(r, hovered ? kTermSlotHover : kTermSlotBg);
    Color border = filled ? kTermBorder : (mandatory ? kTermMissingBorder : Fade(kTermMuted, 0.7f));
    if (dragValid) border = kTermValid;
    if (dragInvalid) border = kTermDanger;
    DrawRectangleLinesEx(r, (dragValid || hovered) ? 2.0f : 1.0f, border);

    DrawText(slotLabel(slot), static_cast<int>(r.x + 8.0f), static_cast<int>(r.y + 6.0f),
             10, kTermMuted);
    if (mandatory && !filled) {
        const char* req = "REQ";
        const int rw = MeasureText(req, 9);
        DrawText(req, static_cast<int>(r.x + r.width - rw - 7.0f),
                 static_cast<int>(r.y + 6.0f), 9, kTermMissingBorder);
    }

    const Rectangle iconR{r.x + 8.0f, r.y + 22.0f, 34.0f, r.height - 28.0f};
    if (filled) {
        drawItemIconSimple(item, iconR);
        const ItemDef& def = Inventory::itemDef(item);
        DrawText(def.shortLabel, static_cast<int>(r.x + 48.0f),
                 static_cast<int>(r.y + 24.0f), 12, def.accent);
        DrawText("[RMB] REMOVE", static_cast<int>(r.x + 48.0f),
                 static_cast<int>(r.y + 42.0f), 9, Fade(kTermMuted, 0.85f));
    } else {
        DrawRectangleLinesEx(iconR, 1.0f, Fade(border, 0.45f));
        DrawText(mandatory ? "MISSING PART" : "OPTIONAL / EMPTY",
                 static_cast<int>(r.x + 48.0f), static_cast<int>(r.y + 26.0f),
                 10, mandatory ? kTermMissingBorder : Fade(kTermMuted, 0.65f));
        DrawText("DRAG FROM CARGO", static_cast<int>(r.x + 48.0f),
                 static_cast<int>(r.y + 41.0f), 9, Fade(kTermMuted, 0.65f));
    }
}

void AllyFactorySystem::drawUi(const Inventory& inventory, const AIRobot* liveAlly) const {
    const Vector2 mouse = GetMousePosition();

    // 1. Live Ally [E] Command Menu overlay.
    if (allyMenuOpen_) {
        const AllyMenuLayout lay = computeAllyMenuLayout();
        DrawRectangleRec(lay.panel, kTermBg);
        DrawRectangleLinesEx(lay.panel, 2.0f, kTermBorder);
        DrawRectangle(static_cast<int>(lay.panel.x), static_cast<int>(lay.panel.y),
                      static_cast<int>(lay.panel.width), 46, kTermHeader);
        DrawText("// ALLY SR2-01 COMMAND TERMINAL", static_cast<int>(lay.panel.x + 16.0f),
                 static_cast<int>(lay.panel.y + 10.0f), 15, kTermText);
        const char* sub =
            liveAlly != nullptr
                ? TextFormat("STATUS: ONLINE  |  SHIELD %.0f  |  MODE: %s",
                             liveAlly->shield,
                             mode_ == AllyCommandMode::Sentry
                                 ? "SENTRY"
                                 : (mode_ == AllyCommandMode::ReturningToFactory ? "RETURNING" : "FOLLOW"))
                : "STATUS: ONLINE";
        DrawText(sub, static_cast<int>(lay.panel.x + 16.0f),
                 static_cast<int>(lay.panel.y + 30.0f), 11, kTermMuted);

        auto drawCmdBtn = [&](Rectangle r, const char* title, const char* desc, bool active) {
            const bool hov = CheckCollisionPointRec(mouse, r);
            DrawRectangleRec(r, active ? Color{20, 68, 52, 240}
                                       : (hov ? kTermSlotHover : kTermSlotBg));
            DrawRectangleLinesEx(r, (active || hov) ? 2.0f : 1.0f,
                                 active ? kTermValid : kTermBorder);
            DrawText(title, static_cast<int>(r.x + 14.0f), static_cast<int>(r.y + 8.0f),
                     14, active ? kTermValid : kTermText);
            DrawText(desc, static_cast<int>(r.x + 14.0f), static_cast<int>(r.y + 27.0f),
                     10, kTermMuted);
        };
        drawCmdBtn(lay.followBtn, "FOLLOW",
                   "Follow player & engage player's target or nearby threats",
                   mode_ == AllyCommandMode::Follow);
        drawCmdBtn(lay.sentryBtn, "SENTRY MODE",
                   "Hold current position & fire at any enemies in range",
                   mode_ == AllyCommandMode::Sentry);
        drawCmdBtn(lay.returnBtn, "RETURN TO FACTORY",
                   "Send back to Basement Factory-02 to change parts & weapons",
                   mode_ == AllyCommandMode::ReturningToFactory);

        const bool closeHov = CheckCollisionPointRec(mouse, lay.closeBtn);
        DrawRectangleRec(lay.closeBtn, closeHov ? kTermSlotHover : kTermSlotBg);
        DrawRectangleLinesEx(lay.closeBtn, 1.0f, kTermMuted);
        const char* cTxt = "CLOSE [ESC]";
        DrawText(cTxt,
                 static_cast<int>(lay.closeBtn.x + (lay.closeBtn.width - MeasureText(cTxt, 12)) * 0.5f),
                 static_cast<int>(lay.closeBtn.y + 10.0f), 12, kTermText);
        return;
    }

    if (!terminalOpen_) return;

    const TerminalLayout lay = computeTerminalLayout();
    DrawRectangleRec(lay.panel, kTermBg);
    DrawRectangleLinesEx(lay.panel, 2.0f, kTermBorder);
    // Subtle CRT scanline sheen across the terminal window.
    for (int sy = static_cast<int>(lay.panel.y) + 4;
         sy < static_cast<int>(lay.panel.y + lay.panel.height); sy += 4) {
        DrawLine(static_cast<int>(lay.panel.x + 2), sy,
                 static_cast<int>(lay.panel.x + lay.panel.width - 2), sy,
                 Color{64, 232, 162, 10});
    }

    // Header bar
    DrawRectangle(static_cast<int>(lay.panel.x + 1), static_cast<int>(lay.panel.y + 1),
                  static_cast<int>(lay.panel.width - 2), 42, kTermHeader);
    DrawText("// FACTORY-02 :: SR2 ALLY ASSEMBLY TERMINAL",
             static_cast<int>(lay.panel.x + 16.0f), static_cast<int>(lay.panel.y + 13.0f),
             15, kTermText);

    const bool closeHov = CheckCollisionPointRec(mouse, lay.closeBtn);
    DrawRectangleRec(lay.closeBtn, closeHov ? kTermSlotHover : kTermSlotBg);
    DrawRectangleLinesEx(lay.closeBtn, 1.0f, kTermBorder);
    DrawText("EXIT [ESC]", static_cast<int>(lay.closeBtn.x + 12.0f),
             static_cast<int>(lay.closeBtn.y + 8.0f), 11, kTermText);

    // Center schematic + 12 part/weapon slots
    drawTerminalSchematic(lay.schematic);
    for (int i = 0; i < kSlotCount; ++i) {
        const Slot s = static_cast<Slot>(i);
        const bool hov = !warningOpen_ && CheckCollisionPointRec(mouse, lay.slots[i]);
        const bool dragValid = draggingFromInv_ && itemFitsSlot(dragItem_, s);
        const bool dragInvalid = draggingFromInv_ && !dragValid && hov;
        drawTerminalSlotCard(lay.slots[i], s, hov, dragValid, dragInvalid);
    }

    // Terminal status line above POWER UP button
    if (!terminalStatus_.empty()) {
        const int sw = MeasureText(terminalStatus_.c_str(), 11);
        DrawText(terminalStatus_.c_str(),
                 static_cast<int>(lay.panel.x + (lay.panel.width - sw) * 0.5f),
                 static_cast<int>(lay.powerUpBtn.y - 16.0f), 11,
                 terminalStatusError_ ? kTermDanger : kTermAmber);
    }

    // POWER UP button
    const bool ready = canPowerUp();
    const bool pwrHov = !warningOpen_ && CheckCollisionPointRec(mouse, lay.powerUpBtn);
    const Color pwrBg = ready ? (pwrHov ? Color{30, 124, 86, 245} : Color{20, 92, 64, 240})
                              : Color{42, 26, 24, 220};
    DrawRectangleRec(lay.powerUpBtn, pwrBg);
    DrawRectangleLinesEx(lay.powerUpBtn, 2.0f, ready ? kTermValid : kTermMissingBorder);
    const char* pwrTxt = "POWER UP";
    const int pwW = MeasureText(pwrTxt, 16);
    DrawText(pwrTxt,
             static_cast<int>(lay.powerUpBtn.x + (lay.powerUpBtn.width - pwW) * 0.5f),
             static_cast<int>(lay.powerUpBtn.y + 10.0f), 16,
             ready ? Color{226, 255, 240, 255} : kTermMissingBorder);

    // Drag ghost following cursor
    if (draggingFromInv_ && dragItem_ != ItemId::None) {
        const Rectangle ghost{mouse.x - 28.0f, mouse.y - 24.0f, 56.0f, 48.0f};
        DrawRectangleRec(ghost, Color{12, 34, 28, 220});
        DrawRectangleLinesEx(ghost, 1.5f, kTermValid);
        drawItemIconSimple(dragItem_, ghost);
    }

    // Missing-optional-parts confirmation warning modal
    if (warningOpen_) {
        DrawRectangleRec(lay.panel, Color{0, 0, 0, 150});
        DrawRectangleRec(lay.warnModal, Color{14, 18, 16, 250});
        DrawRectangleLinesEx(lay.warnModal, 2.0f, kTermAmber);
        DrawText("WARNING: MISSING OPTIONAL PARTS",
                 static_cast<int>(lay.warnModal.x + 24.0f),
                 static_cast<int>(lay.warnModal.y + 18.0f), 15, kTermAmber);
        const std::string miss = missingOptionalPartsSummary();
        DrawText(TextFormat("UNINSTALLED: %s", miss.c_str()),
                 static_cast<int>(lay.warnModal.x + 24.0f),
                 static_cast<int>(lay.warnModal.y + 52.0f), 11, kTermText);
        DrawText("Do you want to proceed with POWER UP anyway?",
                 static_cast<int>(lay.warnModal.x + 24.0f),
                 static_cast<int>(lay.warnModal.y + 88.0f), 13, Color{230, 242, 236, 255});

        const bool proHov = CheckCollisionPointRec(mouse, lay.warnProceedBtn);
        DrawRectangleRec(lay.warnProceedBtn,
                         proHov ? Color{36, 134, 92, 245} : Color{22, 96, 66, 240});
        DrawRectangleLinesEx(lay.warnProceedBtn, 1.5f, kTermValid);
        const char* pLbl = "PROCEED";
        DrawText(pLbl,
                 static_cast<int>(lay.warnProceedBtn.x +
                                  (lay.warnProceedBtn.width - MeasureText(pLbl, 14)) * 0.5f),
                 static_cast<int>(lay.warnProceedBtn.y + 11.0f), 14, kTermText);

        const bool canHov = CheckCollisionPointRec(mouse, lay.warnCancelBtn);
        DrawRectangleRec(lay.warnCancelBtn,
                         canHov ? Color{96, 36, 34, 245} : Color{64, 26, 26, 240});
        DrawRectangleLinesEx(lay.warnCancelBtn, 1.5f, kTermDanger);
        const char* cLbl = "CANCEL";
        DrawText(cLbl,
                 static_cast<int>(lay.warnCancelBtn.x +
                                  (lay.warnCancelBtn.width - MeasureText(cLbl, 14)) * 0.5f),
                 static_cast<int>(lay.warnCancelBtn.y + 11.0f), 14, Color{255, 210, 210, 255});
    }

    (void)inventory;
}

SavedAllyFactoryState AllyFactorySystem::captureState(const AIRobot* liveAlly) const {
    SavedAllyFactoryState st{};
    st.poweredUp = poweredUp_;
    st.mode = mode_;
    st.slots = slots_;
    st.sparePartsTaken = sparePartsTaken_;
    if (poweredUp_ && liveAlly != nullptr) {
        st.hasLiveSnapshot = true;
        st.allyPosition = liveAlly->position;
        st.allyYaw = liveAlly->yaw;
        st.allyHealth = liveAlly->health;
        st.allyShield = liveAlly->shield;
    }
    return st;
}

void AllyFactorySystem::applyState(const SavedAllyFactoryState& state) {
    slots_ = state.slots;
    poweredUp_ = state.poweredUp;
    mode_ = state.mode;
    sparePartsTaken_ = state.sparePartsTaken;
    if (sparePartsTaken_) {
        sparePartsRemaining_.clear();
    } else if (sparePartsRemaining_.empty()) {
        sparePartsRemaining_ = {
            ItemId::PartLeg, ItemId::PartArm, ItemId::PartJumpJets,
            ItemId::PartArm, ItemId::PartReactor,
        };
    }
    terminalOpen_ = false;
    warningOpen_ = false;
    allyMenuOpen_ = false;
    syncDisplayRig();
}
