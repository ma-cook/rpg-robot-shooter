#include "rpg/SaveSystem.hpp"

#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace {
constexpr const char* kHeaderMagic = "ROBOT_DUEL_SAVE";

void writeParts(std::ostream& os, const PartVitals* parts) {
    for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
        os << ' ' << parts[i].health << ' ' << parts[i].max << ' '
           << (parts[i].destroyed ? 1 : 0);
    }
}

bool readParts(std::istream& is, PartVitals* parts) {
    for (int i = 0; i < static_cast<int>(RobotPart::Count); ++i) {
        int destroyed = 0;
        if (!(is >> parts[i].health >> parts[i].max >> destroyed)) return false;
        parts[i].destroyed = destroyed != 0;
    }
    return true;
}
}  // namespace

std::string SaveSystem::slotFilePath(int slotIndex, const std::string& dir) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "slot_%02d.sav", slotIndex + 1);
    return (std::filesystem::path(dir) / buf).string();
}

std::string SaveSystem::currentTimestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &now);
#else
    localtime_r(&now, &tmBuf);
#endif
    char out[32];
    std::strftime(out, sizeof(out), "%Y-%m-%d_%H:%M", &tmBuf);
    return std::string(out);
}

const char* SaveSystem::modeLabel(MatchMode mode) {
    switch (mode) {
        case MatchMode::Survival: return "New Game";
        case MatchMode::Duel:     return "Duel";
        case MatchMode::Team:     return "Team";
        case MatchMode::FFA:      return "FFA";
    }
    return "Match";
}

bool SaveSystem::saveToSlot(int slotIndex, const GameSaveData& data,
                            const std::string& dir) {
    if (slotIndex < 0 || slotIndex >= kSlotCount) return false;

    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) return false;

    const std::string path = slotFilePath(slotIndex, dir);
    std::ofstream out(path, std::ios::out | std::ios::trunc);
    if (!out.is_open()) return false;

    const std::string ts = data.timestamp.empty() ? currentTimestamp() : data.timestamp;
    float cargoTons = 0.0f;
    for (const InventorySlot& s : data.inventorySlots) {
        if (!s.empty()) cargoTons += s.weightTons;
    }

    out << std::fixed << std::setprecision(4);
    out << kHeaderMagic << ' ' << kSaveVersion << '\n';
    out << "META " << ts << ' ' << static_cast<int>(data.config.mode) << ' '
        << data.aliveEnemies << ' ' << data.totalEnemies << ' '
        << data.playerHealth << ' ' << cargoTons << '\n';
    out << "CONFIG " << static_cast<int>(data.config.mode) << ' '
        << data.config.ffaAiCount << ' ' << data.config.alliedAiCount << ' '
        << data.config.enemyAiCount << ' ' << data.config.survivalAiCount << '\n';

    out << "PLAYER "
        << data.playerPosition.x << ' ' << data.playerPosition.y << ' ' << data.playerPosition.z
        << ' ' << data.playerYaw << ' ' << data.playerPelvisYaw << ' ' << data.cameraPitch
        << ' ' << (data.firstPerson ? 1 : 0)
        << ' ' << data.playerHealth << ' ' << data.playerShield << ' ' << data.playerEnergy
        << ' ' << data.jumpjetFuel << ' ' << data.dashFuel
        << ' ' << (data.playerArmDestroyed[0] ? 1 : 0)
        << ' ' << (data.playerArmDestroyed[1] ? 1 : 0)
        << ' ' << (data.playerLegDestroyed[0] ? 1 : 0)
        << ' ' << (data.playerLegDestroyed[1] ? 1 : 0);
    writeParts(out, data.playerParts);
    out << '\n';

    out << "INVENTORY " << Inventory::kSlotCount << '\n';
    for (const InventorySlot& slot : data.inventorySlots) {
        out << static_cast<int>(slot.id) << ' ' << slot.weightTons << '\n';
    }

    out << "AI_COUNT " << data.aiRobots.size() << '\n';
    for (const SavedAiRobot& ai : data.aiRobots) {
        out << static_cast<int>(ai.robotClass) << ' ' << ai.teamId
            << ' ' << ai.position.x << ' ' << ai.position.y << ' ' << ai.position.z
            << ' ' << ai.yaw << ' ' << ai.pelvisYaw
            << ' ' << ai.health << ' ' << ai.shield << ' ' << ai.energy
            << ' ' << static_cast<int>(ai.deathCause)
            << ' ' << (ai.visible ? 1 : 0)
            << ' ' << (ai.armDestroyed[0] ? 1 : 0)
            << ' ' << (ai.armDestroyed[1] ? 1 : 0)
            << ' ' << (ai.legDestroyed[0] ? 1 : 0)
            << ' ' << (ai.legDestroyed[1] ? 1 : 0);
        writeParts(out, ai.parts);
        out << '\n';
    }

    out << "WRECK_COUNT " << data.wrecks.size() << '\n';
    for (const SavedWreck& w : data.wrecks) {
        out << w.ownerIndex << ' ' << static_cast<int>(w.deathCause) << ' '
            << w.scrapRemaining << ' ' << (w.collected ? 1 : 0) << '\n';
    }

    out << "SALVAGE_COUNT " << data.salvagePieces.size() << '\n';
    for (const SavedPiece& p : data.salvagePieces) {
        out << p.wreckIndex << ' ' << static_cast<int>(p.kind)
            << ' ' << p.position.x << ' ' << p.position.y << ' ' << p.position.z
            << ' ' << p.velocity.x << ' ' << p.velocity.y << ' ' << p.velocity.z
            << ' ' << p.rotation.x << ' ' << p.rotation.y << ' ' << p.rotation.z
            << ' ' << p.spin.x << ' ' << p.spin.y << ' ' << p.spin.z
            << ' ' << p.yaw << ' ' << p.fallPitch << ' ' << p.fallAngularVel
            << ' ' << p.fallSign << ' ' << p.restRadius << ' ' << (p.settled ? 1 : 0) << '\n';
    }

    out << "DESTROYED_PIECES " << data.destroyedBuildingPieces.size() << '\n';
    for (const auto& [bIdx, pIdx] : data.destroyedBuildingPieces) {
        out << bIdx << ' ' << pIdx << '\n';
    }

    out << "REPAIR_BAYS " << data.repairBayDamaged.size() << '\n';
    for (bool damaged : data.repairBayDamaged) {
        out << (damaged ? 1 : 0) << '\n';
    }

    out << "MAP_REVEAL " << data.mapRevealPoints.size() << '\n';
    for (const Vector2& pt : data.mapRevealPoints) {
        out << pt.x << ' ' << pt.y << '\n';
    }

    out << "PLAYER_EXP " << data.playerLevel << ' ' << data.playerExp << ' '
        << data.playerTotalExp << '\n';

    out << "LOADOUT "
        << static_cast<int>(data.playerLeftHand) << ' '
        << static_cast<int>(data.playerRightHand) << ' '
        << static_cast<int>(data.playerLeftShoulder) << ' '
        << static_cast<int>(data.playerRightShoulder) << '\n';

    out << "DASH_UNIT " << static_cast<int>(data.playerDashUnit) << '\n';

    if (data.hasPlayerChassisParts) {
        out << "PLAYER_PARTS";
        for (ItemId id : data.playerChassisParts) {
            out << ' ' << static_cast<int>(id);
        }
        out << '\n';
    }

    out << "MILITARY_BASE " << data.baseTurretDestroyed.size() << ' '
        << data.factoryOrders.size() << '\n';
    for (bool dead : data.baseTurretDestroyed) {
        out << (dead ? 1 : 0) << '\n';
    }
    for (const SavedFactoryOrder& o : data.factoryOrders) {
        out << static_cast<int>(o.robotClass) << ' '
            << o.targetPosition.x << ' ' << o.targetPosition.y << ' ' << o.targetPosition.z << ' '
            << o.searchCenter.x << ' ' << o.searchCenter.y << ' ' << o.searchCenter.z << ' '
            << o.timeRemaining << '\n';
    }

    out << "SKILLS " << data.unspentSkillPoints << ' ' << SkillSystem::kSkillCount;
    for (int pts : data.skillPoints) {
        out << ' ' << pts;
    }
    out << '\n';

    out << "PLAYER_MECH " << static_cast<int>(data.config.starterMech) << '\n';

    out << "CONTAINERS " << data.lootContainers.size() << '\n';
    for (const SavedContainerState& c : data.lootContainers) {
        out << (c.opened ? 1 : 0) << ' ' << c.steelRemainingTons << ' '
            << (c.weaponTaken ? 1 : 0) << '\n';
    }

    if (data.hasAllyFactoryState) {
        const SavedAllyFactoryState& af = data.allyFactoryState;
        out << "ALLY_FACTORY " << (af.poweredUp ? 1 : 0) << ' '
            << static_cast<int>(af.mode) << ' '
            << (af.hasLiveSnapshot ? 1 : 0) << ' '
            << (af.sparePartsTaken ? 1 : 0) << ' '
            << af.allyPosition.x << ' ' << af.allyPosition.y << ' ' << af.allyPosition.z << ' '
            << af.allyYaw << ' ' << af.allyHealth << ' ' << af.allyShield;
        for (ItemId id : af.slots) {
            out << ' ' << static_cast<int>(id);
        }
        out << '\n';
    }

    out << "WRECK_REACTORS " << data.wrecks.size() << '\n';
    for (const SavedWreck& w : data.wrecks) {
        out << static_cast<int>(w.reactorType) << ' ' << (w.reactorConsumed ? 1 : 0) << '\n';
    }

    if (data.hasPowerChargeState) {
        out << "POWER_CHARGE "
            << data.playerPowerTier[0] << ' ' << data.playerPowerTimer[0] << ' '
            << data.playerPowerTier[1] << ' ' << data.playerPowerTimer[1] << ' '
            << data.playerPowerTier[2] << ' ' << data.playerPowerTimer[2] << '\n';
    }

    out << "INVENTORY_LINKS " << Inventory::kSlotCount;
    for (const InventorySlot& slot : data.inventorySlots) {
        out << ' ' << slot.headSlot;
    }
    out << '\n';

    out << "WRECK_PARTS " << data.wrecks.size() << '\n';
    for (const SavedWreck& w : data.wrecks) {
        out << static_cast<int>(w.lootPartId) << ' ' << (w.lootPartCollected ? 1 : 0) << '\n';
    }

    if (!data.basementStorageContainers.empty()) {
        out << "BASEMENT_STORAGE " << data.basementStorageContainers.size() << '\n';
        for (const SavedStorageContainer& c : data.basementStorageContainers) {
            for (const InventorySlot& s : c.slots) {
                out << static_cast<int>(s.id) << ' ' << s.weightTons << ' ' << s.headSlot << ' ';
            }
            out << '\n';
        }
    }

    if (!data.lootContainers.empty()) {
        out << "CONTAINERS_EXTRA " << data.lootContainers.size() << '\n';
        for (const SavedContainerState& c : data.lootContainers) {
            out << static_cast<int>(c.weaponItem) << ' ' << c.extraLoot.size();
            for (const auto& [itemId, taken] : c.extraLoot) {
                out << ' ' << static_cast<int>(itemId) << ' ' << (taken ? 1 : 0);
            }
            out << '\n';
        }
    }

    out.flush();
    return out.good();
}

SaveSlotSummary SaveSystem::readSlotSummary(int slotIndex, const std::string& dir) {
    SaveSlotSummary summary;
    summary.slotIndex = slotIndex;
    if (slotIndex < 0 || slotIndex >= kSlotCount) return summary;

    std::ifstream in(slotFilePath(slotIndex, dir));
    if (!in.is_open()) return summary;

    std::string magic;
    int version = 0;
    if (!(in >> magic >> version) || magic != kHeaderMagic || version != kSaveVersion) {
        return summary;
    }

    std::string tag;
    int modeInt = 0;
    if (!(in >> tag >> summary.timestamp >> modeInt >> summary.aliveEnemies >>
          summary.totalEnemies >> summary.playerHealth >> summary.cargoTons) ||
        tag != "META") {
        return summary;
    }
    summary.mode = static_cast<MatchMode>(modeInt);
    summary.occupied = true;
    return summary;
}

std::array<SaveSlotSummary, SaveSystem::kSlotCount> SaveSystem::listAllSlots(
    const std::string& dir) {
    std::array<SaveSlotSummary, kSlotCount> result{};
    for (int i = 0; i < kSlotCount; ++i) {
        result[static_cast<size_t>(i)] = readSlotSummary(i, dir);
    }
    return result;
}

bool SaveSystem::loadFromSlot(int slotIndex, GameSaveData& outData,
                              const std::string& dir) {
    if (slotIndex < 0 || slotIndex >= kSlotCount) return false;
    std::ifstream in(slotFilePath(slotIndex, dir));
    if (!in.is_open()) return false;

    GameSaveData loaded;
    std::string magic;
    if (!(in >> magic >> loaded.version) || magic != kHeaderMagic ||
        loaded.version != kSaveVersion) {
        return false;
    }

    std::string tag;
    int metaMode = 0;
    float metaHealth = 0.0f;
    float metaCargo = 0.0f;
    if (!(in >> tag >> loaded.timestamp >> metaMode >> loaded.aliveEnemies >>
          loaded.totalEnemies >> metaHealth >> metaCargo) ||
        tag != "META") {
        return false;
    }

    int cfgMode = 0;
    if (!(in >> tag >> cfgMode >> loaded.config.ffaAiCount >>
          loaded.config.alliedAiCount >> loaded.config.enemyAiCount >>
          loaded.config.survivalAiCount) ||
        tag != "CONFIG") {
        return false;
    }
    loaded.config.mode = static_cast<MatchMode>(cfgMode);
    loaded.config = loaded.config.normalized();

    int fp = 1;
    int pa0 = 0, pa1 = 0, pl0 = 0, pl1 = 0;
    if (!(in >> tag >> loaded.playerPosition.x >> loaded.playerPosition.y >>
          loaded.playerPosition.z >> loaded.playerYaw >> loaded.playerPelvisYaw >>
          loaded.cameraPitch >> fp >> loaded.playerHealth >> loaded.playerShield >>
          loaded.playerEnergy >> loaded.jumpjetFuel >> loaded.dashFuel >>
          pa0 >> pa1 >> pl0 >> pl1) ||
        tag != "PLAYER") {
        return false;
    }
    loaded.firstPerson = fp != 0;
    loaded.playerArmDestroyed[0] = pa0 != 0;
    loaded.playerArmDestroyed[1] = pa1 != 0;
    loaded.playerLegDestroyed[0] = pl0 != 0;
    loaded.playerLegDestroyed[1] = pl1 != 0;
    if (!readParts(in, loaded.playerParts)) return false;

    int invCount = 0;
    if (!(in >> tag >> invCount) || tag != "INVENTORY" || invCount < 0) return false;
    for (int i = 0; i < invCount; ++i) {
        int itemId = 0;
        float weight = 0.0f;
        if (!(in >> itemId >> weight)) return false;
        if (i < Inventory::kSlotCount) {
            loaded.inventorySlots[static_cast<size_t>(i)] =
                InventorySlot{static_cast<ItemId>(itemId), weight};
        }
    }

    size_t aiCount = 0;
    if (!(in >> tag >> aiCount) || tag != "AI_COUNT") return false;
    loaded.aiRobots.reserve(aiCount);
    for (size_t i = 0; i < aiCount; ++i) {
        SavedAiRobot ai;
        int cls = 0, cause = 0, vis = 1;
        int a0 = 0, a1 = 0, l0 = 0, l1 = 0;
        if (!(in >> cls >> ai.teamId >> ai.position.x >> ai.position.y >> ai.position.z >>
              ai.yaw >> ai.pelvisYaw >> ai.health >> ai.shield >> ai.energy >>
              cause >> vis >> a0 >> a1 >> l0 >> l1)) {
            return false;
        }
        ai.robotClass = static_cast<RobotClass>(cls);
        ai.deathCause = static_cast<RobotDeathCause>(cause);
        ai.visible = vis != 0;
        ai.armDestroyed[0] = a0 != 0;
        ai.armDestroyed[1] = a1 != 0;
        ai.legDestroyed[0] = l0 != 0;
        ai.legDestroyed[1] = l1 != 0;
        if (!readParts(in, ai.parts)) return false;
        loaded.aiRobots.push_back(ai);
    }

    size_t wreckCount = 0;
    if (!(in >> tag >> wreckCount) || tag != "WRECK_COUNT") return false;
    loaded.wrecks.reserve(wreckCount);
    for (size_t i = 0; i < wreckCount; ++i) {
        SavedWreck w;
        int cause = 0, col = 0;
        if (!(in >> w.ownerIndex >> cause >> w.scrapRemaining >> col)) return false;
        w.deathCause = static_cast<RobotDeathCause>(cause);
        w.collected = col != 0;
        loaded.wrecks.push_back(w);
    }

    size_t pieceCount = 0;
    if (!(in >> tag >> pieceCount) || tag != "SALVAGE_COUNT") return false;
    loaded.salvagePieces.reserve(pieceCount);
    for (size_t i = 0; i < pieceCount; ++i) {
        SavedPiece p;
        int kind = 0, settled = 0;
        if (!(in >> p.wreckIndex >> kind >>
              p.position.x >> p.position.y >> p.position.z >>
              p.velocity.x >> p.velocity.y >> p.velocity.z >>
              p.rotation.x >> p.rotation.y >> p.rotation.z >>
              p.spin.x >> p.spin.y >> p.spin.z >>
              p.yaw >> p.fallPitch >> p.fallAngularVel >>
              p.fallSign >> p.restRadius >> settled)) {
            return false;
        }
        p.kind = static_cast<SalvageSystem::PieceKind>(kind);
        p.settled = settled != 0;
        loaded.salvagePieces.push_back(p);
    }

    size_t destroyedCount = 0;
    if (!(in >> tag >> destroyedCount) || tag != "DESTROYED_PIECES") return false;
    loaded.destroyedBuildingPieces.reserve(destroyedCount);
    for (size_t i = 0; i < destroyedCount; ++i) {
        int bIdx = -1, pIdx = -1;
        if (!(in >> bIdx >> pIdx)) return false;
        loaded.destroyedBuildingPieces.emplace_back(bIdx, pIdx);
    }

    // Optional trailing sections (backward-compatible with earlier saves).
    std::string optTag;
    while (in >> optTag) {
        if (optTag == "REPAIR_BAYS") {
            size_t bayCount = 0;
            if (!(in >> bayCount)) break;
            loaded.repairBayDamaged.reserve(bayCount);
            for (size_t i = 0; i < bayCount; ++i) {
                int dmg = 1;
                if (!(in >> dmg)) break;
                loaded.repairBayDamaged.push_back(dmg != 0);
            }
        } else if (optTag == "MAP_REVEAL") {
            size_t ptCount = 0;
            if (!(in >> ptCount)) break;
            loaded.mapRevealPoints.reserve(ptCount);
            for (size_t i = 0; i < ptCount; ++i) {
                Vector2 pt{};
                if (!(in >> pt.x >> pt.y)) break;
                loaded.mapRevealPoints.push_back(pt);
            }
        } else if (optTag == "PLAYER_EXP") {
            if (!(in >> loaded.playerLevel >> loaded.playerExp >> loaded.playerTotalExp)) {
                break;
            }
        } else if (optTag == "LOADOUT") {
            int lh = 0, rh = 0, ls = 0, rs = 0;
            if (!(in >> lh >> rh >> ls >> rs)) break;
            loaded.playerLeftHand = static_cast<ItemId>(lh);
            loaded.playerRightHand = static_cast<ItemId>(rh);
            loaded.playerLeftShoulder = static_cast<ItemId>(ls);
            loaded.playerRightShoulder = static_cast<ItemId>(rs);
        } else if (optTag == "DASH_UNIT") {
            int du = 0;
            if (!(in >> du)) break;
            loaded.hasDashUnit = true;
            loaded.playerDashUnit = static_cast<ItemId>(du);
        } else if (optTag == "PLAYER_PARTS") {
            bool ok = true;
            for (size_t i = 0; i < loaded.playerChassisParts.size(); ++i) {
                int pid = 0;
                if (!(in >> pid)) { ok = false; break; }
                loaded.playerChassisParts[i] = static_cast<ItemId>(pid);
            }
            if (!ok) break;
            loaded.hasPlayerChassisParts = true;
        } else if (optTag == "MILITARY_BASE") {
            size_t tCount = 0, oCount = 0;
            if (!(in >> tCount >> oCount)) break;
            loaded.baseTurretDestroyed.reserve(tCount);
            for (size_t i = 0; i < tCount; ++i) {
                int dead = 0;
                if (!(in >> dead)) break;
                loaded.baseTurretDestroyed.push_back(dead != 0);
            }
            loaded.factoryOrders.reserve(oCount);
            for (size_t i = 0; i < oCount; ++i) {
                SavedFactoryOrder o;
                int cls = 0;
                if (!(in >> cls >> o.targetPosition.x >> o.targetPosition.y >> o.targetPosition.z >>
                      o.searchCenter.x >> o.searchCenter.y >> o.searchCenter.z >> o.timeRemaining)) {
                    break;
                }
                o.robotClass = static_cast<RobotClass>(cls);
                loaded.factoryOrders.push_back(o);
            }
        } else if (optTag == "SKILLS") {
            size_t skillCount = 0;
            if (!(in >> loaded.unspentSkillPoints >> skillCount)) break;
            for (size_t i = 0; i < skillCount; ++i) {
                int pts = 0;
                if (!(in >> pts)) break;
                if (i < static_cast<size_t>(SkillSystem::kSkillCount)) {
                    loaded.skillPoints[i] = pts;
                }
            }
        } else if (optTag == "PLAYER_MECH") {
            int mechId = 0;
            if (!(in >> mechId)) break;
            if (mechId == static_cast<int>(StarterMech::SR1)) {
                loaded.config.starterMech = StarterMech::SR1;
            } else if (mechId == static_cast<int>(StarterMech::SR3)) {
                loaded.config.starterMech = StarterMech::SR3;
            } else {
                loaded.config.starterMech = StarterMech::SR2;
            }
        } else if (optTag == "CONTAINERS") {
            size_t cCount = 0;
            if (!(in >> cCount)) break;
            loaded.lootContainers.reserve(cCount);
            for (size_t i = 0; i < cCount; ++i) {
                SavedContainerState c{};
                int op = 0, wt = 0;
                if (!(in >> op >> c.steelRemainingTons >> wt)) break;
                c.opened = (op != 0);
                c.weaponTaken = (wt != 0);
                loaded.lootContainers.push_back(c);
            }
        } else if (optTag == "ALLY_FACTORY") {
            SavedAllyFactoryState af{};
            int pUp = 0, modeInt = 0, hasSnap = 0, spareTaken = 0;
            if (!(in >> pUp >> modeInt >> hasSnap >> spareTaken >>
                  af.allyPosition.x >> af.allyPosition.y >> af.allyPosition.z >>
                  af.allyYaw >> af.allyHealth >> af.allyShield)) {
                break;
            }
            af.poweredUp = (pUp != 0);
            af.mode = static_cast<AllyCommandMode>(modeInt);
            af.hasLiveSnapshot = (hasSnap != 0);
            af.sparePartsTaken = (spareTaken != 0);
            bool ok = true;
            for (size_t i = 0; i < af.slots.size(); ++i) {
                int sid = 0;
                if (!(in >> sid)) {
                    ok = false;
                    break;
                }
                af.slots[i] = static_cast<ItemId>(sid);
            }
            if (!ok) break;
            loaded.hasAllyFactoryState = true;
            loaded.allyFactoryState = af;
        } else if (optTag == "WRECK_REACTORS") {
            size_t rCount = 0;
            if (!(in >> rCount)) break;
            for (size_t i = 0; i < rCount; ++i) {
                int rType = 0, rCons = 0;
                if (!(in >> rType >> rCons)) break;
                if (i < loaded.wrecks.size()) {
                    loaded.wrecks[i].reactorType = static_cast<ReactorChargeType>(rType);
                    loaded.wrecks[i].reactorConsumed = (rCons != 0);
                }
            }
        } else if (optTag == "POWER_CHARGE") {
            if (!(in >> loaded.playerPowerTier[0] >> loaded.playerPowerTimer[0] >>
                  loaded.playerPowerTier[1] >> loaded.playerPowerTimer[1] >>
                  loaded.playerPowerTier[2] >> loaded.playerPowerTimer[2])) {
                break;
            }
            loaded.hasPowerChargeState = true;
        } else if (optTag == "INVENTORY_LINKS") {
            int linkCount = 0;
            if (!(in >> linkCount)) break;
            for (int i = 0; i < linkCount; ++i) {
                int head = -1;
                if (!(in >> head)) break;
                if (i < Inventory::kSlotCount) {
                    loaded.inventorySlots[static_cast<size_t>(i)].headSlot = head;
                }
            }
        } else if (optTag == "WRECK_PARTS") {
            size_t pCount = 0;
            if (!(in >> pCount)) break;
            for (size_t i = 0; i < pCount; ++i) {
                int pid = 0, pCol = 0;
                if (!(in >> pid >> pCol)) break;
                if (i < loaded.wrecks.size()) {
                    loaded.wrecks[i].lootPartId = static_cast<ItemId>(pid);
                    loaded.wrecks[i].lootPartCollected = (pCol != 0);
                }
            }
        } else if (optTag == "BASEMENT_STORAGE") {
            size_t stCount = 0;
            if (!(in >> stCount)) break;
            loaded.basementStorageContainers.reserve(stCount);
            bool ok = true;
            for (size_t i = 0; i < stCount; ++i) {
                SavedStorageContainer c{};
                for (int s = 0; s < Inventory::kSlotCount; ++s) {
                    int sid = 0, head = -1;
                    float wt = 0.0f;
                    if (!(in >> sid >> wt >> head)) {
                        ok = false;
                        break;
                    }
                    c.slots[static_cast<size_t>(s)] =
                        InventorySlot{static_cast<ItemId>(sid), wt, head};
                }
                if (!ok) break;
                loaded.basementStorageContainers.push_back(c);
            }
        } else if (optTag == "CONTAINERS_EXTRA") {
            size_t exCount = 0;
            if (!(in >> exCount)) break;
            for (size_t i = 0; i < exCount; ++i) {
                int wItem = 0;
                size_t nExtra = 0;
                if (!(in >> wItem >> nExtra)) break;
                std::vector<std::pair<ItemId, bool>> extras;
                extras.reserve(nExtra);
                bool ok = true;
                for (size_t k = 0; k < nExtra; ++k) {
                    int eid = 0, etaken = 0;
                    if (!(in >> eid >> etaken)) {
                        ok = false;
                        break;
                    }
                    extras.emplace_back(static_cast<ItemId>(eid), etaken != 0);
                }
                if (!ok) break;
                if (i < loaded.lootContainers.size()) {
                    loaded.lootContainers[i].weaponItem = static_cast<ItemId>(wItem);
                    loaded.lootContainers[i].extraLoot = std::move(extras);
                }
            }
        } else {
            break;
        }
    }

    outData = std::move(loaded);
    return true;
}
