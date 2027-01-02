#include "world/ShippingContainerSystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>

#include "math/Geom.hpp"
#include "world/BuildingFactory.hpp"

namespace {
constexpr Color kContainerPalette[6] = {
    Color{142,  56,  46, 255},  // weathered cargo red
    Color{ 44,  74, 102, 255},  // maritime steel blue
    Color{ 44,  94,  90, 255},  // oxidized industrial teal
    Color{144, 108,  46, 255},  // dusty freight ochre
    Color{ 68,  84,  56, 255},  // military olive drab
    Color{ 72,  80,  90, 255},  // gunmetal freight slate
};
constexpr Color kFrameDark{42, 46, 54, 255};
constexpr Color kCornerSteel{56, 62, 72, 255};
constexpr Color kInteriorFloor{74, 70, 64, 255};
constexpr Color kDoorLatchGold{232, 178, 56, 255};

uint32_t hashU32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float hashFloat01(uint32_t x) {
    return static_cast<float>(hashU32(x) & 0x00ffffffu) / 16777216.0f;
}

Color darkenColor(Color c, float scale) {
    return Color{
        static_cast<unsigned char>(std::clamp(c.r * scale, 0.0f, 255.0f)),
        static_cast<unsigned char>(std::clamp(c.g * scale, 0.0f, 255.0f)),
        static_cast<unsigned char>(std::clamp(c.b * scale, 0.0f, 255.0f)),
        c.a,
    };
}

/** Transform local point `(lx, ly, lz)` around container `(pos, yaw)` to world space. */
Vector3 localToWorld(const ShippingContainerSystem::Container& c,
                     float lx, float ly, float lz) {
    const float sy = std::sin(c.yaw);
    const float cy = std::cos(c.yaw);
    return Vector3{
        c.position.x + lx * cy + lz * sy,
        c.position.y + ly,
        c.position.z - lx * sy + lz * cy,
    };
}

/** Check whether a candidate city-map XZ spot is truly empty and clear of all world features. */
bool isCitySpotClear(const Vector3& pos, float yaw, const CityLayout& layout,
                     const std::vector<ShippingContainerSystem::Container>& existing) {
    constexpr float kClearR = 9.5f;
    const float halfArena = layout.arenaSize * 0.5f - 36.0f;
    if (std::fabs(pos.x) > halfArena || std::fabs(pos.z) > halfArena) return false;

    // Keep Central Complex, circular plaza road, and basement ramp approach completely clear.
    if (pos.x * pos.x + pos.z * pos.z < 128.0f * 128.0f) return false;
    if (layout.basement.enabled) {
        if (std::fabs(pos.x - layout.basement.rampX) < layout.basement.rampHalfWidth + 18.0f &&
            pos.z >= layout.basement.rampTopZ - 26.0f &&
            pos.z <= layout.basement.rampBottomZ + 18.0f) {
            return false;
        }
    }

    // Keep North & South Military Bases clear.
    const auto overlapsBase = [&](const MilitaryBaseSpec& mb) {
        if (!mb.enabled) return false;
        return pos.x >= mb.center.x - mb.halfX - 24.0f &&
               pos.x <= mb.center.x + mb.halfX + 24.0f &&
               pos.z >= mb.center.z - mb.halfZ - 28.0f &&
               pos.z <= mb.center.z + mb.halfZ + 28.0f;
    };
    if (overlapsBase(layout.militaryBase) || overlapsBase(layout.southMilitaryBase)) {
        return false;
    }

    // Keep East Weapons Factory compound clear (gets its own dedicated yard containers).
    if (layout.weaponsFactory.enabled) {
        const WeaponsFactorySpec& wf = layout.weaponsFactory;
        if (pos.x >= wf.center.x - wf.halfX - 18.0f &&
            pos.x <= wf.center.x + wf.halfX + 18.0f &&
            pos.z >= wf.center.z - wf.halfZ - 18.0f &&
            pos.z <= wf.center.z + wf.halfZ + 18.0f) {
            return false;
        }
    }

    // Keep North Frontier canyon / bridge / mountains clear.
    if (layout.northFrontier.enabled && pos.z > layout.northFrontier.southRimZ - 24.0f) {
        return false;
    }

    // Keep South Raised Railway corridor clear.
    if (layout.railway.enabled &&
        std::fabs(pos.z - layout.railway.z) < layout.railway.width * 0.5f + 12.0f) {
        return false;
    }

    // Keep Repair Bays clear.
    for (const RepairBaySpec& rb : layout.repairBays) {
        const float dx = pos.x - rb.position.x;
        const float dz = pos.z - rb.position.z;
        if (dx * dx + dz * dz < 26.0f * 26.0f) return false;
    }

    // Keep all Roads clear (padded OBB check).
    for (const CityRoad& road : layout.roads) {
        if (geom::pointNearObbXz(pos, kClearR + 2.5f, road.center, road.half, road.yaw)) {
            return false;
        }
    }

    // Keep Oval Highway, East/West Branches, and Ramps clear.
    {
        BuildingSpec probe{};
        probe.position = pos;
        probe.yaw = yaw;
        probe.footprintScaleX = 1.0f;
        probe.footprintScaleZ = 1.0f;
        if (buildingOverlapsHighway(probe, layout.highway, 4.0f)) return false;
    }

    // Keep all city Buildings clear.
    for (const BuildingSpec& b : layout.buildings) {
        const float sx = b.footprintScaleX > 0.1f ? b.footprintScaleX : 1.0f;
        const float sz = b.footprintScaleZ > 0.1f ? b.footprintScaleZ : 1.0f;
        const float bRad = 8.2f * std::max(sx, sz) + kClearR;
        const float dx = pos.x - b.position.x;
        const float dz = pos.z - b.position.z;
        if (dx * dx + dz * dz < bRad * bRad) return false;
    }

    // Keep Hills clear.
    for (const HillSpec& h : layout.hills) {
        const float dx = pos.x - h.position.x;
        const float dz = pos.z - h.position.z;
        const float r = h.radius + kClearR;
        if (dx * dx + dz * dz < r * r) return false;
    }

    // Keep comfortable spacing from previously placed containers.
    for (const auto& other : existing) {
        const float dx = pos.x - other.position.x;
        const float dz = pos.z - other.position.z;
        if (dx * dx + dz * dz < 24.0f * 24.0f) return false;
    }

    return true;
}
}  // namespace

ShippingContainerSystem::~ShippingContainerSystem() { shutdown(nullptr); }

void ShippingContainerSystem::shutdown(LightingSystem* lighting) {
    if (lighting != nullptr) {
        for (Container& c : containers_) {
            if (c.lightId >= 0) {
                lighting->unregisterPointLight(c.lightId);
                c.lightId = -1;
            }
        }
    }
    containers_.clear();
    staticTiles_.clear();
    queryCells_.clear();
    openCacheBuilt_ = false;
    openCityCount_ = 0;
    openFactoryYardCount_ = 0;
    lootableCount_ = 0;
    factoryLootableCount_ = 0;
}

int ShippingContainerSystem::zoneLootableCount(LootZone zone) const {
    int count = 0;
    for (const Container& c : containers_) {
        if (c.isLootable && c.lootZone == zone) ++count;
    }
    return count;
}

void ShippingContainerSystem::configure(const CityLayout& layout,
                                        LightingSystem* lighting) {
    shutdown(lighting);

    // 1. Place the 3 UNOPENED lootable shipping containers inside the 3 Weapons
    //    Factory production halls (Handgun Plant, Rifle Arsenal, Rocket Foundry).
    //    Each contains 1.0 ton of Steel (2x scrap value) + 1 upgraded Mk-II weapon!
    if (layout.weaponsFactory.enabled) {
        struct FactoryLootDef {
            int buildingIdx;
            Vector3 pos;
            float yaw;
            Color bodyCol;
            Color accentCol;
            const char* label;
            ItemId weapon;
        };
        const FactoryLootDef lootDefs[3] = {
            // Building 0: Handgun Assembly Plant — Ground Extra Room 1 (x in [-292..-270], z in [-89..-48])
            {0, Vector3{-284.0f, 0.0f, -67.0f}, PI * 0.5f,
             Color{38, 76, 110, 255}, Color{84, 245, 224, 255},
             "HANDGUN FACTORY CRATE", ItemId::LaserPistolMk2},
            // Building 1: Rifle Manufacturing Arsenal — Ground Extra Room 0 (x in [-300..-274], z in [28..79])
            {1, Vector3{-290.0f, 0.0f, +52.0f}, PI * 0.5f,
             Color{58, 80, 52, 255}, Color{255, 214, 86, 255},
             "RIFLE FACTORY CRATE", ItemId::LaserRifleMk2},
            // Building 2: Shoulder Rocket Foundry — Ground Extra Room 0 (x in [-410..-380], z in [-130..-49])
            {2, Vector3{-398.0f, 0.0f, -66.0f}, PI * 0.5f,
             Color{108, 48, 40, 255}, Color{255, 168, 54, 255},
             "ROCKET FACTORY CRATE", ItemId::ShoulderRocketPodMk2},
        };
        for (const FactoryLootDef& def : lootDefs) {
            Container c;
            c.position = def.pos;
            c.yaw = def.yaw;
            c.bodyColor = def.bodyCol;
            c.accentColor = def.accentCol;
            c.inWeaponsFactory = true;
            c.isLootable = true;
            c.lootZone = LootZone::WeaponsFactory;
            c.opened = false;
            c.doorOpenFrac = 0.0f;
            c.factoryBuildingIdx = def.buildingIdx;
            c.label = def.label;
            c.steelRemainingTons = 1.0f;
            c.weaponItem = def.weapon;
            c.weaponTaken = false;
            if (lighting != nullptr) {
                const Vector3 beaconPos = localToWorld(c, 0.0f, kHeight + 1.0f, kHalfLength + 0.6f);
                c.lightId = lighting->registerPointLight(
                    beaconPos,
                    Vector3{static_cast<float>(def.accentCol.r) / 255.0f,
                            static_cast<float>(def.accentCol.g) / 255.0f,
                            static_cast<float>(def.accentCol.b) / 255.0f},
                    3.2f, 24.0f, false, 0, false);
            }
            containers_.push_back(std::move(c));
            ++lootableCount_;
            ++factoryLootableCount_;
        }

        // 2. Scatter OPEN shipping containers across the empty yard areas of the
        //    East Weapons Factory compound (cleanly avoiding buildings, highway
        //    corridor z in [-12, +12], propellant silos, and patrol lanes).
        struct YardSpot {
            Vector3 pos;
            float yaw;
            int colorIdx;
        };
        const YardSpot yardSpots[8] = {
            {Vector3{-234.0f, 0.0f, -28.0f},  0.14f, 0},
            {Vector3{-264.0f, 0.0f, -26.0f}, -0.18f, 1},
            {Vector3{-234.0f, 0.0f, +18.0f},  1.52f, 2},
            {Vector3{-272.0f, 0.0f, +17.0f},  0.10f, 3},
            {Vector3{-307.0f, 0.0f, -68.0f},  0.04f, 4},
            {Vector3{-307.0f, 0.0f, +58.0f}, -0.06f, 5},
            {Vector3{-346.0f, 0.0f, +116.0f}, 1.48f, 0},
            {Vector3{-394.0f, 0.0f, +118.0f}, 0.24f, 2},
        };
        for (const YardSpot& ys : yardSpots) {
            Container c;
            c.position = ys.pos;
            c.yaw = ys.yaw;
            c.bodyColor = kContainerPalette[ys.colorIdx % 6];
            c.accentColor = kDoorLatchGold;
            c.inWeaponsFactory = true;
            c.isLootable = false;
            c.opened = true;
            c.doorOpenFrac = 1.0f;
            containers_.push_back(std::move(c));
            ++openFactoryYardCount_;
        }
    }

    // 2b. Place 3 UNOPENED Tier-2 supply shipping containers in EACH of:
    //       - South Robot Base (3 crates)
    //       - Central Tower Building (3 crates, one in each ground-floor hall)
    //       - North Robot Base (3 crates)
    //     Each crate contains a random selection of Tier-2 weapons, 1 or 2
    //     Tier-2 SR1/SR2/Internal robot parts, and some Steel (0.5t or 1.0t).
    {
        static constexpr ItemId kTier2Weapons[4] = {
            ItemId::LaserPistolT2,
            ItemId::LaserRifleT2,
            ItemId::ShoulderRocketPodT2,
            ItemId::ShoulderMissilePodT2,
        };
        static constexpr ItemId kTier2RobotParts[13] = {
            ItemId::PartHeadT2,
            ItemId::PartTorsoT2,
            ItemId::PartArmT2,
            ItemId::PartLegT2,
            ItemId::PartHeadSR1T2,
            ItemId::PartTorsoSR1T2,
            ItemId::PartArmSR1T2,
            ItemId::PartLegSR1T2,
            ItemId::PartReactorT2,
            ItemId::PartJumpJetsT2,
            ItemId::PartJumpJetsSR1T2,
            ItemId::PartDashSR2T2,
            ItemId::PartDashSR1T2,
        };
        uint32_t lootRng = static_cast<uint32_t>(GetRandomValue(1, 0x7fffffff)) ^ 0xA53C9E1Du;
        auto nextLootU32 = [&]() {
            lootRng = hashU32(lootRng + 0x9E3779B9u);
            return lootRng;
        };

        auto spawnTier2SupplyCrate = [&](LootZone zone, const Vector3& pos, float yaw,
                                         Color bodyCol, Color accentCol, const char* label) {
            Container c;
            c.position = pos;
            c.yaw = yaw;
            c.bodyColor = bodyCol;
            c.accentColor = accentCol;
            c.inWeaponsFactory = false;
            c.isLootable = true;
            c.lootZone = zone;
            c.opened = false;
            c.doorOpenFrac = 0.0f;
            c.factoryBuildingIdx = -1;
            c.label = label;
            // Some Steel (0.5t or 1.0t), 1 random Tier 2 weapon, and strictly 1 or 2 Tier 2 robot parts.
            c.steelRemainingTons = (nextLootU32() % 2u == 0u) ? 1.0f : 0.5f;
            c.weaponItem = kTier2Weapons[nextLootU32() % 4u];
            c.weaponTaken = false;
            const int partCount = 1 + static_cast<int>(nextLootU32() % 2u);  // strictly 1 or 2
            const size_t firstIdx = nextLootU32() % 13u;
            c.extraLoot.push_back(LootEntry{kTier2RobotParts[firstIdx], false});
            if (partCount >= 2) {
                size_t secondIdx = nextLootU32() % 13u;
                if (secondIdx == firstIdx) secondIdx = (secondIdx + 1u) % 13u;
                c.extraLoot.push_back(LootEntry{kTier2RobotParts[secondIdx], false});
            }
            if (lighting != nullptr) {
                const Vector3 beaconPos = localToWorld(c, 0.0f, kHeight + 1.0f, kHalfLength + 0.6f);
                c.lightId = lighting->registerPointLight(
                    beaconPos,
                    Vector3{static_cast<float>(accentCol.r) / 255.0f,
                            static_cast<float>(accentCol.g) / 255.0f,
                            static_cast<float>(accentCol.b) / 255.0f},
                    3.2f, 24.0f, false, 0, false);
            }
            containers_.push_back(std::move(c));
            ++lootableCount_;
        };

        auto mapBaseZ = [](const MilitaryBaseSpec& mb, float refZ) {
            const float dz = refZ - 468.0f;
            return mb.center.z + (mb.mirrorZ ? -dz : dz);
        };

        // 3 containers in the South Robot Base (open yard aprons clear of buildings & rubble).
        if (layout.southMilitaryBase.enabled) {
            const MilitaryBaseSpec& smb = layout.southMilitaryBase;
            const float cx = smb.center.x;
            spawnTier2SupplyCrate(
                LootZone::SouthBase, Vector3{cx - 56.0f, 0.0f, mapBaseZ(smb, 396.0f)}, PI * 0.5f,
                Color{42, 78, 96, 255}, Color{255, 214, 92, 255}, "SOUTH BASE CRATE #1");
            spawnTier2SupplyCrate(
                LootZone::SouthBase, Vector3{cx + 96.0f, 0.0f, mapBaseZ(smb, 462.0f)}, -PI * 0.5f,
                Color{48, 82, 74, 255}, Color{255, 214, 92, 255}, "SOUTH BASE CRATE #2");
            spawnTier2SupplyCrate(
                LootZone::SouthBase, Vector3{cx - 38.0f, 0.0f, mapBaseZ(smb, 548.0f)},
                smb.mirrorZ ? 0.0f : PI,
                Color{68, 76, 92, 255}, Color{255, 214, 92, 255}, "SOUTH BASE CRATE #3");
        }

        // 3 containers inside the Central Tower Building (one in each 60u x 48u ground-floor room,
        // completely clear of portals, side doors, central dividers, highway corridor, and ramp).
        if (layout.centralTower.enabled) {
            const float cx = layout.centralTower.center.x;
            const float cz = layout.centralTower.center.z;
            spawnTier2SupplyCrate(
                LootZone::CentralTower, Vector3{cx + 16.5f, 0.0f, cz - 34.5f}, -PI * 0.5f,
                Color{38, 72, 108, 255}, Color{92, 244, 232, 255}, "CENTRAL TOWER CRATE #1");
            spawnTier2SupplyCrate(
                LootZone::CentralTower, Vector3{cx - 17.5f, 0.0f, cz + 17.5f}, PI * 0.5f,
                Color{54, 72, 98, 255}, Color{92, 244, 232, 255}, "CENTRAL TOWER CRATE #2");
            spawnTier2SupplyCrate(
                LootZone::CentralTower, Vector3{cx + 16.5f, 0.0f, cz + 32.5f}, -PI * 0.5f,
                Color{44, 84, 96, 255}, Color{92, 244, 232, 255}, "CENTRAL TOWER CRATE #3");
        }

        // 3 containers in the North Robot Base (open yard aprons clear of buildings & spine road).
        if (layout.militaryBase.enabled) {
            const MilitaryBaseSpec& nmb = layout.militaryBase;
            const float cx = nmb.center.x;
            spawnTier2SupplyCrate(
                LootZone::NorthBase, Vector3{cx - 56.0f, 0.0f, mapBaseZ(nmb, 396.0f)}, PI * 0.5f,
                Color{104, 48, 44, 255}, Color{255, 178, 66, 255}, "NORTH BASE CRATE #1");
            spawnTier2SupplyCrate(
                LootZone::NorthBase, Vector3{cx + 96.0f, 0.0f, mapBaseZ(nmb, 462.0f)}, -PI * 0.5f,
                Color{92, 54, 44, 255}, Color{255, 178, 66, 255}, "NORTH BASE CRATE #2");
            spawnTier2SupplyCrate(
                LootZone::NorthBase, Vector3{cx - 38.0f, 0.0f, mapBaseZ(nmb, 548.0f)},
                nmb.mirrorZ ? 0.0f : PI,
                Color{78, 52, 58, 255}, Color{255, 178, 66, 255}, "NORTH BASE CRATE #3");
        }
    }

    // 3. Scatter OPEN shipping containers across empty lots of the city map!
    const int targetCityCount = (layout.arenaSize >= 900.0f) ? 32 : 10;
    const float span = layout.arenaSize * 0.5f - 44.0f;
    uint32_t seed = 0x5C01A7u ^ static_cast<uint32_t>(layout.buildings.size() * 2654435761u);
    for (int attempt = 0; attempt < 900 && openCityCount_ < targetCityCount; ++attempt) {
        const float rx = (hashFloat01(seed + static_cast<uint32_t>(attempt * 3 + 1)) * 2.0f - 1.0f) * span;
        const float rz = (hashFloat01(seed + static_cast<uint32_t>(attempt * 3 + 2)) * 2.0f - 1.0f) * span;
        const float angStep = static_cast<float>(hashU32(seed + static_cast<uint32_t>(attempt * 3 + 3)) % 8u);
        const float yaw = angStep * (PI * 0.25f) +
                          (hashFloat01(seed + static_cast<uint32_t>(attempt * 5 + 7)) - 0.5f) * 0.22f;
        const Vector3 cand{rx, 0.0f, rz};
        if (!isCitySpotClear(cand, yaw, layout, containers_)) continue;

        Container c;
        c.position = cand;
        c.yaw = yaw;
        c.bodyColor = kContainerPalette[static_cast<size_t>(openCityCount_) % 6u];
        c.accentColor = kDoorLatchGold;
        c.inWeaponsFactory = false;
        c.isLootable = false;
        c.opened = true;
        c.doorOpenFrac = 1.0f;
        containers_.push_back(std::move(c));
        ++openCityCount_;
    }

    buildSpatialQueryGrid();
    openCacheBuilt_ = false;
}

void ShippingContainerSystem::buildSpatialQueryGrid() {
    queryCells_.clear();
    queryVisitStamp_.assign(containers_.size(), 0u);
    queryStamp_ = 0u;
    if (containers_.empty()) {
        gridCols_ = 0;
        gridRows_ = 0;
        return;
    }
    float minX = 1e30f, minZ = 1e30f, maxX = -1e30f, maxZ = -1e30f;
    for (Container& c : containers_) {
        c.cosYaw = std::cos(c.yaw);
        c.sinYaw = std::sin(c.yaw);
        const float ex = std::fabs(c.cosYaw) * (kHalfWidth + 0.35f) +
                         std::fabs(c.sinYaw) * (kHalfLength + 0.35f);
        const float ez = std::fabs(c.sinYaw) * (kHalfWidth + 0.35f) +
                         std::fabs(c.cosYaw) * (kHalfLength + 0.35f);
        c.worldBox.min = Vector3{c.position.x - ex, c.position.y - 0.1f, c.position.z - ez};
        c.worldBox.max = Vector3{c.position.x + ex, c.position.y + kHeight + 0.3f, c.position.z + ez};
        minX = std::min(minX, c.worldBox.min.x);
        minZ = std::min(minZ, c.worldBox.min.z);
        maxX = std::max(maxX, c.worldBox.max.x);
        maxZ = std::max(maxZ, c.worldBox.max.z);
    }
    gridMinX_ = std::floor(minX / kQueryCellSize) * kQueryCellSize;
    gridMinZ_ = std::floor(minZ / kQueryCellSize) * kQueryCellSize;
    gridCols_ = std::max(1, static_cast<int>(std::ceil((maxX - gridMinX_) / kQueryCellSize)) + 1);
    gridRows_ = std::max(1, static_cast<int>(std::ceil((maxZ - gridMinZ_) / kQueryCellSize)) + 1);
    queryCells_.resize(static_cast<size_t>(gridCols_ * gridRows_));
    for (size_t i = 0; i < containers_.size(); ++i) {
        const Container& c = containers_[i];
        const int x0 = std::clamp(static_cast<int>(std::floor((c.worldBox.min.x - gridMinX_) / kQueryCellSize)), 0, gridCols_ - 1);
        const int x1 = std::clamp(static_cast<int>(std::floor((c.worldBox.max.x - gridMinX_) / kQueryCellSize)), 0, gridCols_ - 1);
        const int z0 = std::clamp(static_cast<int>(std::floor((c.worldBox.min.z - gridMinZ_) / kQueryCellSize)), 0, gridRows_ - 1);
        const int z1 = std::clamp(static_cast<int>(std::floor((c.worldBox.max.z - gridMinZ_) / kQueryCellSize)), 0, gridRows_ - 1);
        for (int cz = z0; cz <= z1; ++cz) {
            for (int cx = x0; cx <= x1; ++cx) {
                queryCells_[static_cast<size_t>(cz * gridCols_ + cx)].push_back(static_cast<uint16_t>(i));
            }
        }
    }
}

void ShippingContainerSystem::update(float dt) {
    if (dt <= 0.0f) return;
    for (Container& c : containers_) {
        if (!c.isLootable) continue;
        const float target = c.opened ? 1.0f : 0.0f;
        if (c.doorOpenFrac < target) {
            c.doorOpenFrac = std::min(target, c.doorOpenFrac + dt * 1.65f);
        } else if (c.doorOpenFrac > target) {
            c.doorOpenFrac = std::max(target, c.doorOpenFrac - dt * 1.65f);
        }
    }
}

void ShippingContainerSystem::collide(Vector3& pos, float radius, float bodyTop) const {
    if (queryCells_.empty()) return;
    const float broadR = kHalfLength + kHalfWidth + radius + 1.5f;
    const float broadRSq = broadR * broadR;
    const int x0 = std::clamp(static_cast<int>(std::floor((pos.x - radius - gridMinX_) / kQueryCellSize)), 0, gridCols_ - 1);
    const int x1 = std::clamp(static_cast<int>(std::floor((pos.x + radius - gridMinX_) / kQueryCellSize)), 0, gridCols_ - 1);
    const int z0 = std::clamp(static_cast<int>(std::floor((pos.z - radius - gridMinZ_) / kQueryCellSize)), 0, gridRows_ - 1);
    const int z1 = std::clamp(static_cast<int>(std::floor((pos.z + radius - gridMinZ_) / kQueryCellSize)), 0, gridRows_ - 1);
    if (++queryStamp_ == 0u) {
        std::fill(queryVisitStamp_.begin(), queryVisitStamp_.end(), 0u);
        queryStamp_ = 1u;
    }

    for (int cz = z0; cz <= z1; ++cz) {
        for (int cx = x0; cx <= x1; ++cx) {
            for (const uint16_t idx : queryCells_[static_cast<size_t>(cz * gridCols_ + cx)]) {
                if (queryVisitStamp_[idx] == queryStamp_) continue;
                queryVisitStamp_[idx] = queryStamp_;
                const Container& c = containers_[idx];
                if (pos.y >= c.position.y + kHeight - 0.1f) continue;
                if (pos.y + bodyTop <= c.position.y + 0.1f) continue;
                const float dx = pos.x - c.position.x;
                const float dz = pos.z - c.position.z;
                if (dx * dx + dz * dz > broadRSq) continue;

                if (!c.opened) {
                    // Sealed container: solid exterior OBB.
                    geom::pushOutCircleObbXz(pos, radius, c.position,
                                             Vector3{kHalfWidth, 0.0f, kHalfLength}, c.yaw);
                } else {
                    // Open container: hollow walk-in interior bounded by left, right, and rear walls.
                    const float wt = kWallThick * 0.5f;
                    const Vector3 leftCenter = localToWorld(c, -(kHalfWidth - wt), 0.0f, 0.0f);
                    const Vector3 rightCenter = localToWorld(c, +(kHalfWidth - wt), 0.0f, 0.0f);
                    const Vector3 backCenter = localToWorld(c, 0.0f, 0.0f, -(kHalfLength - wt));
                    geom::pushOutCircleObbXz(pos, radius, leftCenter,
                                             Vector3{wt, 0.0f, kHalfLength}, c.yaw);
                    geom::pushOutCircleObbXz(pos, radius, rightCenter,
                                             Vector3{wt, 0.0f, kHalfLength}, c.yaw);
                    geom::pushOutCircleObbXz(pos, radius, backCenter,
                                             Vector3{kHalfWidth, 0.0f, wt}, c.yaw);
                }
            }
        }
    }
}

bool ShippingContainerSystem::isBlockedXZ(const Vector3& pos, float radius,
                                          float levelY, float bodyTop) const {
    if (queryCells_.empty()) return false;
    const float broadR = kHalfLength + kHalfWidth + radius + 1.5f;
    const float broadRSq = broadR * broadR;
    const int x0 = std::clamp(static_cast<int>(std::floor((pos.x - radius - gridMinX_) / kQueryCellSize)), 0, gridCols_ - 1);
    const int x1 = std::clamp(static_cast<int>(std::floor((pos.x + radius - gridMinX_) / kQueryCellSize)), 0, gridCols_ - 1);
    const int z0 = std::clamp(static_cast<int>(std::floor((pos.z - radius - gridMinZ_) / kQueryCellSize)), 0, gridRows_ - 1);
    const int z1 = std::clamp(static_cast<int>(std::floor((pos.z + radius - gridMinZ_) / kQueryCellSize)), 0, gridRows_ - 1);
    if (++queryStamp_ == 0u) {
        std::fill(queryVisitStamp_.begin(), queryVisitStamp_.end(), 0u);
        queryStamp_ = 1u;
    }
    for (int cz = z0; cz <= z1; ++cz) {
        for (int cx = x0; cx <= x1; ++cx) {
            for (const uint16_t idx : queryCells_[static_cast<size_t>(cz * gridCols_ + cx)]) {
                if (queryVisitStamp_[idx] == queryStamp_) continue;
                queryVisitStamp_[idx] = queryStamp_;
                const Container& c = containers_[idx];
                if (levelY >= c.position.y + kHeight - 0.1f) continue;
                if (levelY + bodyTop <= c.position.y + 0.1f) continue;
                const float dx = pos.x - c.position.x;
                const float dz = pos.z - c.position.z;
                if (dx * dx + dz * dz > broadRSq) continue;
                if (geom::pointNearObbXz(pos, radius, c.position,
                                         Vector3{kHalfWidth, 0.0f, kHalfLength}, c.yaw)) {
                    return true;
                }
            }
        }
    }
    return false;
}

bool ShippingContainerSystem::rayHit(const Ray& ray, float maxDistance,
                                     float& hitDistOut, Vector3* normalOut) const {
    if (queryCells_.empty() || maxDistance <= 0.0f) return false;
    float bestT = maxDistance;
    bool hit = false;
    Vector3 bestN{0.0f, 1.0f, 0.0f};

    // Ray segment XZ AABB clipped to the 64u container spatial grid (0 trig per container!).
    const Vector3 endPt = Vector3Add(ray.position, Vector3Scale(ray.direction, maxDistance));
    const float rMinX = std::min(ray.position.x, endPt.x);
    const float rMaxX = std::max(ray.position.x, endPt.x);
    const float rMinZ = std::min(ray.position.z, endPt.z);
    const float rMaxZ = std::max(ray.position.z, endPt.z);
    const int x0 = static_cast<int>(std::floor((rMinX - gridMinX_) / kQueryCellSize));
    const int x1 = static_cast<int>(std::floor((rMaxX - gridMinX_) / kQueryCellSize));
    const int z0 = static_cast<int>(std::floor((rMinZ - gridMinZ_) / kQueryCellSize));
    const int z1 = static_cast<int>(std::floor((rMaxZ - gridMinZ_) / kQueryCellSize));
    if (x1 < 0 || x0 >= gridCols_ || z1 < 0 || z0 >= gridRows_) return false;
    const int cx0 = std::max(0, x0), cx1 = std::min(gridCols_ - 1, x1);
    const int cz0 = std::max(0, z0), cz1 = std::min(gridRows_ - 1, z1);

    if (++queryStamp_ == 0u) {
        std::fill(queryVisitStamp_.begin(), queryVisitStamp_.end(), 0u);
        queryStamp_ = 1u;
    }

    for (int cz = cz0; cz <= cz1; ++cz) {
        for (int cx = cx0; cx <= cx1; ++cx) {
            for (const uint16_t idx : queryCells_[static_cast<size_t>(cz * gridCols_ + cx)]) {
                if (queryVisitStamp_[idx] == queryStamp_) continue;
                queryVisitStamp_[idx] = queryStamp_;
                const Container& c = containers_[idx];
                if (geom::rayAabb(ray.position, ray.direction, c.worldBox, bestT) < 0.0f) continue;

                const float sy = c.sinYaw;
                const float cy = c.cosYaw;
                // Transform ray into container-local space (x right, y up, z toward doors).
                const Vector3 rel = Vector3Subtract(ray.position, c.position);
                const Vector3 lOrig{rel.x * cy - rel.z * sy, rel.y, rel.x * sy + rel.z * cy};
                const Vector3 lDir{ray.direction.x * cy - ray.direction.z * sy,
                                   ray.direction.y,
                                   ray.direction.x * sy + ray.direction.z * cy};

                // Broadphase against outer container shell.
                const BoundingBox outer{
                    Vector3{-kHalfWidth - 0.2f, 0.0f, -kHalfLength - 0.2f},
                    Vector3{ kHalfWidth + 0.2f, kHeight + 0.2f, kHalfLength + 0.2f},
                };
                const float tOuter = geom::rayAabb(lOrig, lDir, outer, bestT);
                if (tOuter < 0.0f) continue;

                auto testLocalBox = [&](const BoundingBox& box) {
                    const float t = geom::rayAabb(lOrig, lDir, box, bestT);
                    if (t >= 0.0f && t < bestT) {
                        bestT = t;
                        hit = true;
                        if (normalOut != nullptr) {
                            const Vector3 p = Vector3Add(lOrig, Vector3Scale(lDir, t));
                            float d = std::fabs(p.x - box.min.x);
                            Vector3 ln{-1.0f, 0.0f, 0.0f};
                            if (std::fabs(p.x - box.max.x) < d) { d = std::fabs(p.x - box.max.x); ln = Vector3{1, 0, 0}; }
                            if (std::fabs(p.y - box.min.y) < d) { d = std::fabs(p.y - box.min.y); ln = Vector3{0, -1, 0}; }
                            if (std::fabs(p.y - box.max.y) < d) { d = std::fabs(p.y - box.max.y); ln = Vector3{0, 1, 0}; }
                            if (std::fabs(p.z - box.min.z) < d) { d = std::fabs(p.z - box.min.z); ln = Vector3{0, 0, -1}; }
                            if (std::fabs(p.z - box.max.z) < d) { ln = Vector3{0, 0, 1}; }
                            bestN = Vector3{ln.x * cy + ln.z * sy, ln.y, -ln.x * sy + ln.z * cy};
                        }
                    }
                };

                if (!c.opened) {
                    testLocalBox(BoundingBox{
                        Vector3{-kHalfWidth, 0.0f, -kHalfLength},
                        Vector3{ kHalfWidth, kHeight, kHalfLength},
                    });
                } else {
                    // Left wall, right wall, rear wall, roof, and floor slab.
                    testLocalBox(BoundingBox{Vector3{-kHalfWidth, 0.0f, -kHalfLength},
                                             Vector3{-kHalfWidth + kWallThick, kHeight, kHalfLength}});
                    testLocalBox(BoundingBox{Vector3{ kHalfWidth - kWallThick, 0.0f, -kHalfLength},
                                             Vector3{ kHalfWidth, kHeight, kHalfLength}});
                    testLocalBox(BoundingBox{Vector3{-kHalfWidth, 0.0f, -kHalfLength},
                                             Vector3{ kHalfWidth, kHeight, -kHalfLength + kWallThick}});
                    testLocalBox(BoundingBox{Vector3{-kHalfWidth, kHeight - kWallThick, -kHalfLength},
                                             Vector3{ kHalfWidth, kHeight, kHalfLength}});
                    testLocalBox(BoundingBox{Vector3{-kHalfWidth, 0.0f, -kHalfLength},
                                             Vector3{ kHalfWidth, kWallThick, kHalfLength}});
                }
            }
        }
    }

    if (hit) {
        hitDistOut = bestT;
        if (normalOut != nullptr) *normalOut = bestN;
    }
    return hit;
}

ShippingContainerSystem::PromptInfo ShippingContainerSystem::queryPrompt(
    const Vector3& playerPos) const {
    PromptInfo info{};
    float bestDistSq = kInteractRange * kInteractRange;

    for (size_t i = 0; i < containers_.size(); ++i) {
        const Container& c = containers_[i];
        if (!c.isLootable) continue;
        const bool hasSteel = c.steelRemainingTons > 1e-3f;
        const bool hasWeapon = !c.weaponTaken && c.weaponItem != ItemId::None;
        int extraRem = 0;
        ItemId firstExtra = ItemId::None;
        for (const LootEntry& e : c.extraLoot) {
            if (!e.taken && e.id != ItemId::None) {
                if (firstExtra == ItemId::None) firstExtra = e.id;
                ++extraRem;
            }
        }
        if (c.opened && !hasSteel && !hasWeapon && extraRem == 0) continue;

        // Measure from the front cargo-door face so approaching the doors feels natural.
        const Vector3 frontPt = localToWorld(c, 0.0f, 0.0f, kHalfLength * 0.55f);
        const float dy = std::fabs(playerPos.y - c.position.y);
        if (dy > 6.0f) continue;
        const float dx = playerPos.x - frontPt.x;
        const float dz = playerPos.z - frontPt.z;
        const float distSq = dx * dx + dz * dz;
        if (distSq > bestDistSq) continue;

        bestDistSq = distSq;
        info.visible = true;
        info.containerIndex = static_cast<int>(i);
        std::string summary;
        if (hasSteel) {
            summary += TextFormat("%.1ft STEEL", c.steelRemainingTons);
        }
        if (hasWeapon) {
            if (!summary.empty()) summary += " + ";
            summary += Inventory::itemDef(c.weaponItem).name;
        }
        if (extraRem > 0) {
            if (!summary.empty()) summary += " + ";
            if (extraRem == 1) {
                summary += Inventory::itemDef(firstExtra).name;
            } else {
                summary += TextFormat("%d T2 PARTS", extraRem);
            }
        }
        const char* verb = c.opened ? "LOOT" : "OPEN";
        if (!summary.empty()) {
            info.text = TextFormat("[E] %s %s  (%s)", verb, c.label.c_str(), summary.c_str());
        } else {
            info.text = TextFormat("[E] %s %s", verb, c.label.c_str());
        }
    }
    return info;
}

bool ShippingContainerSystem::tryInteract(const Vector3& playerPos,
                                          Inventory& inventory,
                                          std::string* messageOut,
                                          LightingSystem* lighting) {
    const PromptInfo prompt = queryPrompt(playerPos);
    if (!prompt.visible || prompt.containerIndex < 0) return false;

    Container& c = containers_[static_cast<size_t>(prompt.containerIndex)];
    const bool wasClosed = !c.opened;
    c.opened = true;

    float collectedSteel = 0.0f;
    if (c.steelRemainingTons > 1e-3f) {
        collectedSteel = inventory.addItem(ItemId::Steel, c.steelRemainingTons);
        c.steelRemainingTons = std::max(0.0f, c.steelRemainingTons - collectedSteel);
        if (c.steelRemainingTons < 1e-3f) c.steelRemainingTons = 0.0f;
    }

    bool collectedWeapon = false;
    std::string weaponName;
    if (!c.weaponTaken && c.weaponItem != ItemId::None) {
        const ItemDef& def = Inventory::itemDef(c.weaponItem);
        if (inventory.canFitItem(c.weaponItem)) {
            const float added = inventory.addItem(c.weaponItem, def.unitWeightTons);
            if (added >= def.unitWeightTons - 1e-3f) {
                c.weaponTaken = true;
                collectedWeapon = true;
                weaponName = def.name;
            }
        }
    }

    std::vector<std::string> collectedParts;
    int partsStillLeft = 0;
    for (LootEntry& entry : c.extraLoot) {
        if (entry.taken || entry.id == ItemId::None) continue;
        const ItemDef& def = Inventory::itemDef(entry.id);
        if (inventory.canFitItem(entry.id)) {
            const float added = inventory.addItem(entry.id, def.unitWeightTons);
            if (added >= def.unitWeightTons - 1e-3f) {
                entry.taken = true;
                collectedParts.push_back(def.name);
                continue;
            }
        }
        ++partsStillLeft;
    }

    // Dim/remove the beacon light once the crate is completely empty.
    const bool allEmpty =
        (c.steelRemainingTons <= 1e-3f) &&
        (c.weaponTaken || c.weaponItem == ItemId::None) &&
        (partsStillLeft == 0);
    if (allEmpty && lighting != nullptr && c.lightId >= 0) {
        lighting->unregisterPointLight(c.lightId);
        c.lightId = -1;
    }

    if (messageOut != nullptr) {
        std::string gained;
        if (collectedSteel > 1e-3f) {
            gained += TextFormat("+%.1ft STEEL", collectedSteel);
        }
        if (collectedWeapon) {
            if (!gained.empty()) gained += " ";
            gained += "+" + weaponName;
        }
        for (const std::string& pName : collectedParts) {
            if (!gained.empty()) gained += " ";
            gained += "+" + pName;
        }
        if (!gained.empty()) {
            *messageOut = TextFormat("%s: %s%s",
                                     wasClosed ? "OPENED CRATE" : "LOOTED CRATE",
                                     gained.c_str(),
                                     (!allEmpty ? " (MORE INSIDE - CLEAR SPACE)" : ""));
        } else {
            *messageOut = wasClosed
                              ? "OPENED CRATE (CARGO FULL - CLEAR SPACE TO LOOT)"
                              : "CARGO FULL - CLEAR SPACE TO LOOT CRATE";
        }
    }
    return true;
}

void ShippingContainerSystem::ensureStaticCache(const LightingSystem& /*lighting*/) const {
    if (openCacheBuilt_) return;
    openCacheBuilt_ = true;
    staticTiles_.clear();

    // Partition ALL static container shells (40 open containers + static hulls of
    // all 12 lootable containers!) into indexed 300u spatial tiles so distant
    // containers are cleanly frustum/range-culled in main, Z-prepass, AND shadow passes!
    struct TileAccum {
        BakedSurfaceBuffers buf;
        Vector3 bMin{1e30f, 1e30f, 1e30f};
        Vector3 bMax{-1e30f, -1e30f, -1e30f};
        bool any = false;
    };
    std::unordered_map<uint64_t, TileAccum> tiles;
    const auto tileKey = [](int tx, int tz) -> uint64_t {
        return (static_cast<uint64_t>(static_cast<uint32_t>(tx)) << 32) |
               static_cast<uint64_t>(static_cast<uint32_t>(tz));
    };

    for (const Container& c : containers_) {
        const int tx = static_cast<int>(std::floor(c.position.x / kRenderTileSize));
        const int tz = static_cast<int>(std::floor(c.position.z / kRenderTileSize));
        TileAccum& ta = tiles[tileKey(tx, tz)];
        ta.bMin.x = std::min(ta.bMin.x, c.worldBox.min.x - 1.5f);
        ta.bMin.y = std::min(ta.bMin.y, c.worldBox.min.y);
        ta.bMin.z = std::min(ta.bMin.z, c.worldBox.min.z - 1.5f);
        ta.bMax.x = std::max(ta.bMax.x, c.worldBox.max.x + 1.5f);
        ta.bMax.y = std::max(ta.bMax.y, c.worldBox.max.y + 0.5f);
        ta.bMax.z = std::max(ta.bMax.z, c.worldBox.max.z + 1.5f);
        ta.any = true;

        const Color body = c.bodyColor;
        const Color ribCol = darkenColor(body, 0.80f);
        const Color interiorCol = darkenColor(body, c.isLootable ? 0.55f : 0.52f);
        const float wt = kWallThick;

        auto addLocalBox = [&](float lx, float ly, float lz,
                               float sx, float sy, float sz,
                               Color col, SurfaceKind surf = SurfaceKind::Metal,
                               float localYaw = 0.0f) {
            ta.buf.appendBox(surf, localToWorld(c, lx, ly, lz), Vector3{sx, sy, sz},
                             c.yaw + localYaw, 0.0f, 0.0f, col);
        };

        // Floor slab & corrugated roof slab.
        addLocalBox(0.0f, wt * 0.5f, 0.0f, kHalfWidth * 2.0f, wt, kHalfLength * 2.0f,
                    kInteriorFloor, SurfaceKind::Metal);
        addLocalBox(0.0f, kHeight - wt * 0.5f, 0.0f, kHalfWidth * 2.0f, wt, kHalfLength * 2.0f,
                    body, SurfaceKind::Metal);
        // Left, right, and rear walls.
        addLocalBox(-(kHalfWidth - wt * 0.5f), kHeight * 0.5f, 0.0f,
                    wt, kHeight - wt * 2.0f, kHalfLength * 2.0f, body, SurfaceKind::Metal);
        addLocalBox(+(kHalfWidth - wt * 0.5f), kHeight * 0.5f, 0.0f,
                    wt, kHeight - wt * 2.0f, kHalfLength * 2.0f, body, SurfaceKind::Metal);
        addLocalBox(0.0f, kHeight * 0.5f, -(kHalfLength - wt * 0.5f),
                    kHalfWidth * 2.0f - wt * 2.0f, kHeight - wt * 2.0f, wt, interiorCol, SurfaceKind::Metal);

        if (!c.isLootable) {
            // Corrugated vertical steel side ribs + roof ribs.
            for (float rz = -kHalfLength + 1.0f; rz <= kHalfLength - 1.0f; rz += 1.35f) {
                addLocalBox(-kHalfWidth - 0.07f, kHeight * 0.5f, rz,
                            0.14f, kHeight - 0.85f, 0.42f, ribCol, SurfaceKind::FacadeTrim);
                addLocalBox(+kHalfWidth + 0.07f, kHeight * 0.5f, rz,
                            0.14f, kHeight - 0.85f, 0.42f, ribCol, SurfaceKind::FacadeTrim);
                addLocalBox(0.0f, kHeight + 0.06f, rz,
                            kHalfWidth * 2.0f - 0.7f, 0.12f, 0.42f, ribCol, SurfaceKind::FacadeTrim);
            }
            // Heavy structural perimeter rails & 8 ISO steel corner castings.
            for (const float sx : {-kHalfWidth + 0.18f, kHalfWidth - 0.18f}) {
                addLocalBox(sx, 0.24f, 0.0f, 0.44f, 0.48f, kHalfLength * 2.0f + 0.12f, kFrameDark);
                addLocalBox(sx, kHeight - 0.24f, 0.0f, 0.44f, 0.48f, kHalfLength * 2.0f + 0.12f, kFrameDark);
                for (const float sz : {-kHalfLength + 0.18f, kHalfLength - 0.18f}) {
                    addLocalBox(sx, kHeight * 0.5f, sz, 0.46f, kHeight, 0.46f, kCornerSteel);
                }
            }
            addLocalBox(0.0f, kHeight - 0.24f, kHalfLength - 0.18f,
                        kHalfWidth * 2.0f, 0.48f, 0.44f, kCornerSteel);
            addLocalBox(0.0f, 0.20f, kHalfLength - 0.18f,
                        kHalfWidth * 2.0f, 0.40f, 0.44f, kCornerSteel);
            // Wide-open front cargo doors swung outward (~118 deg).
            const float doorW = kHalfWidth - wt;
            const float doorH = kHeight - wt * 2.0f;
            constexpr float kOpenAng = 2.06f;
            for (const float side : {-1.0f, 1.0f}) {
                const float hingeX = side * (kHalfWidth - wt * 0.5f);
                const float hingeZ = kHalfLength - wt * 0.5f;
                const float ang = side * (-kOpenAng);
                const float inwardX = -side * (doorW * 0.5f);
                const float ox = inwardX * std::cos(ang);
                const float oz = -inwardX * std::sin(ang);
                addLocalBox(hingeX + ox, kHeight * 0.5f, hingeZ + oz,
                            doorW, doorH, 0.22f, ribCol, SurfaceKind::Metal, ang);
            }
        } else {
            // Static side ribs + supply stripe + header for lootable containers
            // (only animated cargo doors & remaining loot pallets emit dynamically!).
            for (float rz = -kHalfLength + 1.1f; rz <= kHalfLength - 1.1f; rz += 1.5f) {
                addLocalBox(-kHalfWidth - 0.07f, kHeight * 0.5f, rz,
                            0.14f, kHeight - 0.85f, 0.42f, ribCol, SurfaceKind::FacadeTrim);
                addLocalBox(+kHalfWidth + 0.07f, kHeight * 0.5f, rz,
                            0.14f, kHeight - 0.85f, 0.42f, ribCol, SurfaceKind::FacadeTrim);
            }
            addLocalBox(-kHalfWidth - 0.12f, kHeight - 0.72f, 0.0f, 0.10f, 0.36f, kHalfLength * 1.82f,
                        c.accentColor, SurfaceKind::Default);
            addLocalBox(+kHalfWidth + 0.12f, kHeight - 0.72f, 0.0f, 0.10f, 0.36f, kHalfLength * 1.82f,
                        c.accentColor, SurfaceKind::Default);
            addLocalBox(0.0f, kHeight - 0.24f, kHalfLength - 0.18f, kHalfWidth * 2.0f, 0.48f, 0.44f, kCornerSteel);
        }
    }

    staticTiles_.reserve(tiles.size());
    for (auto& kv : tiles) {
        TileAccum& ta = kv.second;
        if (!ta.any) continue;
        SpatialTile tile;
        tile.boundsMin = ta.bMin;
        tile.boundsMax = ta.bMax;
        tile.boundsCenter = Vector3Scale(Vector3Add(ta.bMin, ta.bMax), 0.5f);
        tile.boundsRadius = Vector3Length(Vector3Scale(Vector3Subtract(ta.bMax, ta.bMin), 0.5f));
        tile.cache = std::make_unique<StaticCubeMeshCache>();
        uploadBakedSurfaceBuffers(ta.buf, *tile.cache);
        staticTiles_.push_back(std::move(tile));
    }
}

void ShippingContainerSystem::draw(const LightingSystem& lighting,
                                   const geom::Frustum* frustum,
                                   const Vector3& cameraPos,
                                   float /*timeSec*/) const {
    if (containers_.empty()) return;

    const float cullRange = lighting.activeCullRange(24.0f);
    const float cullRangeSq = cullRange * cullRange;

    // 1. Frustum- and range-culled indexed spatial tiles for all container shells!
    ensureStaticCache(lighting);
    for (const SpatialTile& tile : staticTiles_) {
        if (!tile.cache) continue;
        const Vector3 clamped{
            std::clamp(cameraPos.x, tile.boundsMin.x, tile.boundsMax.x),
            std::clamp(cameraPos.y, tile.boundsMin.y, tile.boundsMax.y),
            std::clamp(cameraPos.z, tile.boundsMin.z, tile.boundsMax.z)};
        if (Vector3DistanceSqr(cameraPos, clamped) > cullRangeSq) continue;
        if (frustum != nullptr &&
            !frustum->intersectsSphere(tile.boundsCenter, tile.boundsRadius)) {
            continue;
        }
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            if (tile.cache->meshes[s].vertexCount > 0) {
                lighting.queueStaticCubeMesh(tile.cache->meshes[s],
                                             static_cast<SurfaceKind>(s));
            }
        }
    }

    // 2. Dynamic rendering ONLY for animated cargo doors & remaining loot pallets
    //    on the 12 lootable containers (static shells already baked into spatial tiles!).
    const float maxDist = lighting.activeCullRange(40.0f);
    const float maxDistSq = maxDist * maxDist;
    const bool shadowPass = lighting.isShadowPass();
    for (const Container& c : containers_) {
        if (!c.isLootable) continue;
        const float dx = c.position.x - cameraPos.x;
        const float dz = c.position.z - cameraPos.z;
        if (dx * dx + dz * dz > maxDistSq) continue;
        if (frustum != nullptr &&
            !frustum->intersectsSphere(Vector3{c.position.x, c.position.y + kHeight * 0.5f, c.position.z},
                                       kHalfLength + 3.0f)) {
            continue;
        }

        const Color body = c.bodyColor;
        const Color ribCol = darkenColor(body, 0.80f);
        const float wt = kWallThick;
        auto qBox = [&](float lx, float ly, float lz,
                        float sx, float sy, float sz,
                        Color col, SurfaceKind surf = SurfaceKind::Metal,
                        float localYaw = 0.0f) {
            lighting.drawCube(localToWorld(c, lx, ly, lz), Vector3{sx, sy, sz}, col,
                              c.yaw + localYaw, false, 1.0f, 0.0f, 0.0f, surf);
        };

        // Twin animated front cargo doors (0 = sealed shut, 1 = swung 118 deg open).
        const float doorW = kHalfWidth - wt;
        const float doorH = kHeight - wt * 2.0f;
        const float swing = c.doorOpenFrac * 2.06f;
        for (const float side : {-1.0f, 1.0f}) {
            const float hingeX = side * (kHalfWidth - wt * 0.5f);
            const float hingeZ = kHalfLength - wt * 0.5f;
            const float ang = side * (-swing);
            const float inwardX = -side * (doorW * 0.5f);
            const float ox = inwardX * std::cos(ang);
            const float oz = -inwardX * std::sin(ang);
            qBox(hingeX + ox, kHeight * 0.5f, hingeZ + oz,
                 doorW, doorH, 0.24f, ribCol, SurfaceKind::Metal, ang);
            if (!shadowPass) {
                // Vertical steel locking rod on each cargo door.
                const float rodInX = -side * (doorW * 0.72f);
                const float rx = rodInX * std::cos(ang);
                const float rz = -rodInX * std::sin(ang);
                qBox(hingeX + rx, kHeight * 0.5f, hingeZ + rz + 0.14f * std::cos(ang),
                     0.16f, doorH * 0.88f, 0.16f, kDoorLatchGold, SurfaceKind::Metal, ang);
            }
        }

        // Visible interior loot pallets (skipped in shadow pass).
        if (!shadowPass) {
            if (c.steelRemainingTons > 1e-3f) {
                qBox(-0.95f, 1.05f, 1.8f, 1.6f, 1.3f, 2.8f, Color{168, 206, 238, 255}, SurfaceKind::Metal);
            }
            if (!c.weaponTaken && c.weaponItem != ItemId::None) {
                qBox(+0.95f, 0.95f, 1.8f, 1.5f, 1.1f, 3.2f, c.accentColor, SurfaceKind::Metal);
            }
            int partSlot = 0;
            for (const LootEntry& entry : c.extraLoot) {
                if (entry.taken || entry.id == ItemId::None) continue;
                const float px = (partSlot == 0) ? -0.95f : +0.95f;
                qBox(px, 1.25f, -2.1f, 1.7f, 1.7f, 2.4f, Color{246, 198, 72, 255}, SurfaceKind::Metal);
                ++partSlot;
            }
        }
    }
}

void ShippingContainerSystem::drawEffects(const Vector3& cameraPos, float timeSec) const {
    const float maxDistSq = 220.0f * 220.0f;
    bool began = false;
    for (const Container& c : containers_) {
        if (!c.isLootable) continue;
        bool hasExtra = false;
        for (const LootEntry& e : c.extraLoot) {
            if (!e.taken && e.id != ItemId::None) {
                hasExtra = true;
                break;
            }
        }
        const bool hasLoot = (c.steelRemainingTons > 1e-3f) ||
                             (!c.weaponTaken && c.weaponItem != ItemId::None) || hasExtra;
        if (!hasLoot && c.opened) continue;

        const float dx = c.position.x - cameraPos.x;
        const float dz = c.position.z - cameraPos.z;
        if (dx * dx + dz * dz > maxDistSq) continue;

        if (!began) {
            BeginBlendMode(BLEND_ADDITIVE);
            rlDisableDepthMask();
            began = true;
        }
        const float pulse = 0.65f + 0.35f * std::sin(timeSec * 4.5f);
        const Color glow = Fade(c.accentColor, 0.72f * pulse);
        // Glowing security seal bar on the front doors + overhead status beacon.
        const Vector3 sealPos = localToWorld(c, 0.0f, kHeight * 0.56f, kHalfLength + 0.18f);
        const Vector3 topBeacon = localToWorld(c, 0.0f, kHeight + 0.55f, kHalfLength - 0.4f);
        if (!c.opened) {
            DrawSphere(sealPos, 0.48f * pulse, glow);
        }
        DrawSphere(topBeacon, 0.55f * pulse, glow);
        DrawCylinderEx(topBeacon, Vector3Add(topBeacon, Vector3{0.0f, 2.2f, 0.0f}),
                       0.12f, 0.03f, 6, Fade(c.accentColor, 0.36f * pulse));
    }
    if (began) {
        rlEnableDepthMask();
        EndBlendMode();
    }
}

std::vector<SavedContainerState> ShippingContainerSystem::captureLootStates() const {
    std::vector<SavedContainerState> states;
    for (const Container& c : containers_) {
        if (!c.isLootable) continue;
        SavedContainerState st;
        st.opened = c.opened;
        st.steelRemainingTons = c.steelRemainingTons;
        st.weaponTaken = c.weaponTaken;
        st.weaponItem = c.weaponItem;
        st.extraLoot.reserve(c.extraLoot.size());
        for (const LootEntry& e : c.extraLoot) {
            st.extraLoot.emplace_back(e.id, e.taken);
        }
        states.push_back(std::move(st));
    }
    return states;
}

void ShippingContainerSystem::applyLootStates(const std::vector<SavedContainerState>& states,
                                              LightingSystem* lighting) {
    size_t idx = 0;
    for (Container& c : containers_) {
        if (!c.isLootable) continue;
        if (idx >= states.size()) break;
        const SavedContainerState& st = states[idx++];
        c.opened = st.opened;
        c.doorOpenFrac = st.opened ? 1.0f : 0.0f;
        c.steelRemainingTons = std::max(0.0f, st.steelRemainingTons);
        c.weaponTaken = st.weaponTaken;
        if (st.weaponItem != ItemId::None) {
            c.weaponItem = st.weaponItem;
        }
        if (!st.extraLoot.empty()) {
            c.extraLoot.clear();
            c.extraLoot.reserve(st.extraLoot.size());
            for (const auto& [id, taken] : st.extraLoot) {
                c.extraLoot.push_back(LootEntry{id, taken});
            }
        }
        bool anyExtraLeft = false;
        for (const LootEntry& e : c.extraLoot) {
            if (!e.taken && e.id != ItemId::None) {
                anyExtraLeft = true;
                break;
            }
        }
        if (c.steelRemainingTons <= 1e-3f && c.weaponTaken && !anyExtraLeft &&
            lighting != nullptr && c.lightId >= 0) {
            lighting->unregisterPointLight(c.lightId);
            c.lightId = -1;
        }
    }
}
