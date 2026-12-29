#include "world/ShippingContainerSystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "math/Geom.hpp"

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
    openStaticCache_.reset();
    openCacheBuilt_ = false;
    openCityCount_ = 0;
    openFactoryYardCount_ = 0;
    lootableCount_ = 0;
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

    openCacheBuilt_ = false;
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
    const float broadR = kHalfLength + kHalfWidth + radius + 1.5f;
    const float broadRSq = broadR * broadR;

    for (const Container& c : containers_) {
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

bool ShippingContainerSystem::isBlockedXZ(const Vector3& pos, float radius,
                                          float levelY, float bodyTop) const {
    const float broadR = kHalfLength + kHalfWidth + radius + 1.5f;
    const float broadRSq = broadR * broadR;
    for (const Container& c : containers_) {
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
    return false;
}

bool ShippingContainerSystem::rayHit(const Ray& ray, float maxDistance,
                                     float& hitDistOut, Vector3* normalOut) const {
    float bestT = maxDistance;
    bool hit = false;
    Vector3 bestN{0.0f, 1.0f, 0.0f};

    for (const Container& c : containers_) {
        const float sy = std::sin(c.yaw);
        const float cy = std::cos(c.yaw);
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
        if (c.opened && !hasSteel && !hasWeapon) continue;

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
        const char* wName = hasWeapon ? Inventory::itemDef(c.weaponItem).name : "";
        if (!c.opened) {
            if (hasSteel && hasWeapon) {
                info.text = TextFormat("[E] OPEN %s  (%.1ft STEEL + %s)",
                                       c.label.c_str(), c.steelRemainingTons, wName);
            } else {
                info.text = TextFormat("[E] OPEN %s", c.label.c_str());
            }
        } else if (hasSteel && hasWeapon) {
            info.text = TextFormat("[E] LOOT %s  (%.1ft STEEL + %s)",
                                   c.label.c_str(), c.steelRemainingTons, wName);
        } else if (hasSteel) {
            info.text = TextFormat("[E] LOOT %.1ft STEEL", c.steelRemainingTons);
        } else {
            info.text = TextFormat("[E] LOOT %s", wName);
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
        if (inventory.usedSlotCount() < Inventory::kSlotCount &&
            inventory.remainingCapacityTons() + 1e-4f >= def.unitWeightTons) {
            const float added = inventory.addItem(c.weaponItem, def.unitWeightTons);
            if (added >= def.unitWeightTons - 1e-3f) {
                c.weaponTaken = true;
                collectedWeapon = true;
                weaponName = def.name;
            }
        }
    }

    // Dim/remove the beacon light once the crate is fully looted.
    if (c.steelRemainingTons <= 1e-3f && c.weaponTaken &&
        lighting != nullptr && c.lightId >= 0) {
        lighting->unregisterPointLight(c.lightId);
        c.lightId = -1;
    }

    if (messageOut != nullptr) {
        if (collectedSteel > 1e-3f && collectedWeapon) {
            *messageOut = TextFormat("%s: +%.1ft STEEL (2X SCRAP) + %s",
                                     wasClosed ? "OPENED CRATE" : "LOOTED CRATE",
                                     collectedSteel, weaponName.c_str());
        } else if (collectedWeapon) {
            *messageOut = TextFormat("%s: +%s",
                                     wasClosed ? "OPENED CRATE" : "LOOTED CRATE",
                                     weaponName.c_str());
        } else if (collectedSteel > 1e-3f) {
            *messageOut = TextFormat("%s: +%.1ft STEEL (2X SCRAP)",
                                     wasClosed ? "OPENED CRATE" : "LOOTED CRATE",
                                     collectedSteel);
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
    openStaticCache_ = std::make_unique<StaticCubeMeshCache>();

    struct SurfaceBuf {
        std::vector<float> pos;
        std::vector<float> nrm;
        std::vector<float> uv;
        std::vector<unsigned char> col;
    };
    SurfaceBuf bufs[kSurfaceKindCount];

    auto appendBox = [&](SurfaceKind surf, const Vector3& center, const Vector3& size,
                         Color color, float yaw) {
        Vector3 vPos[LightingSystem::kCubeVertexCount];
        Vector3 vNrm[LightingSystem::kCubeVertexCount];
        Vector2 vUv[LightingSystem::kCubeVertexCount];
        LightingSystem::writeCubeVertices(
            center, size, yaw, 0.0f, 0.0f, LightingSystem::tileSizeFor(surf),
            1.0f, vPos, vNrm, vUv);
        SurfaceBuf& b = bufs[static_cast<int>(surf)];
        // 6 faces * 2 triangles * 3 vertices = 36 non-indexed vertices per cube.
        static constexpr int kQuadTri[6] = {0, 1, 2, 0, 2, 3};
        for (int face = 0; face < 6; ++face) {
            const int base = face * 4;
            for (int k = 0; k < 6; ++k) {
                const int vi = base + kQuadTri[k];
                b.pos.push_back(vPos[vi].x);
                b.pos.push_back(vPos[vi].y);
                b.pos.push_back(vPos[vi].z);
                b.nrm.push_back(vNrm[vi].x);
                b.nrm.push_back(vNrm[vi].y);
                b.nrm.push_back(vNrm[vi].z);
                b.uv.push_back(vUv[vi].x);
                b.uv.push_back(vUv[vi].y);
                b.col.push_back(color.r);
                b.col.push_back(color.g);
                b.col.push_back(color.b);
                b.col.push_back(color.a);
            }
        }
    };

    for (const Container& c : containers_) {
        if (c.isLootable) continue;  // lootable crates render dynamically so doors animate
        const Color body = c.bodyColor;
        const Color ribCol = darkenColor(body, 0.80f);
        const Color interiorCol = darkenColor(body, 0.52f);
        const float wt = kWallThick;

        auto addLocalBox = [&](float lx, float ly, float lz,
                               float sx, float sy, float sz,
                               Color col, SurfaceKind surf = SurfaceKind::Metal,
                               float localYaw = 0.0f) {
            appendBox(surf, localToWorld(c, lx, ly, lz), Vector3{sx, sy, sz},
                      col, c.yaw + localYaw);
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
    }

    for (int s = 0; s < kSurfaceKindCount; ++s) {
        const SurfaceBuf& b = bufs[s];
        if (b.pos.empty()) continue;
        Mesh mesh{};
        mesh.vertexCount = static_cast<int>(b.pos.size() / 3);
        mesh.triangleCount = mesh.vertexCount / 3;
        mesh.vertices = static_cast<float*>(RL_MALLOC(b.pos.size() * sizeof(float)));
        mesh.normals = static_cast<float*>(RL_MALLOC(b.nrm.size() * sizeof(float)));
        mesh.texcoords = static_cast<float*>(RL_MALLOC(b.uv.size() * sizeof(float)));
        mesh.colors = static_cast<unsigned char*>(RL_MALLOC(b.col.size() * sizeof(unsigned char)));
        std::memcpy(mesh.vertices, b.pos.data(), b.pos.size() * sizeof(float));
        std::memcpy(mesh.normals, b.nrm.data(), b.nrm.size() * sizeof(float));
        std::memcpy(mesh.texcoords, b.uv.data(), b.uv.size() * sizeof(float));
        std::memcpy(mesh.colors, b.col.data(), b.col.size() * sizeof(unsigned char));
        UploadMesh(&mesh, false);
        openStaticCache_->meshes[s] = mesh;
    }
}

void ShippingContainerSystem::draw(const LightingSystem& lighting,
                                   const geom::Frustum* frustum,
                                   const Vector3& cameraPos,
                                   float /*timeSec*/) const {
    if (containers_.empty()) return;

    // 1. All static open containers in one batched surface flush!
    ensureStaticCache(lighting);
    if (openStaticCache_) {
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            if (openStaticCache_->meshes[s].vertexCount > 0) {
                lighting.queueStaticCubeMesh(openStaticCache_->meshes[s],
                                             static_cast<SurfaceKind>(s));
            }
        }
    }

    // 2. Dynamic rendering for the 3 lootable factory containers (animated cargo doors
    //    + glowing supply racks inside!).
    const float maxDistSq = (LightingSystem::kFogEnd + 40.0f) * (LightingSystem::kFogEnd + 40.0f);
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

        // Main shell (floor, roof, side walls, back wall, ribs, frame).
        qBox(0.0f, wt * 0.5f, 0.0f, kHalfWidth * 2.0f, wt, kHalfLength * 2.0f, kInteriorFloor);
        qBox(0.0f, kHeight - wt * 0.5f, 0.0f, kHalfWidth * 2.0f, wt, kHalfLength * 2.0f, body);
        qBox(-(kHalfWidth - wt * 0.5f), kHeight * 0.5f, 0.0f,
             wt, kHeight - wt * 2.0f, kHalfLength * 2.0f, body);
        qBox(+(kHalfWidth - wt * 0.5f), kHeight * 0.5f, 0.0f,
             wt, kHeight - wt * 2.0f, kHalfLength * 2.0f, body);
        qBox(0.0f, kHeight * 0.5f, -(kHalfLength - wt * 0.5f),
             kHalfWidth * 2.0f - wt * 2.0f, kHeight - wt * 2.0f, wt, darkenColor(body, 0.55f));
        for (float rz = -kHalfLength + 1.1f; rz <= kHalfLength - 1.1f; rz += 1.5f) {
            qBox(-kHalfWidth - 0.07f, kHeight * 0.5f, rz,
                 0.14f, kHeight - 0.85f, 0.42f, ribCol, SurfaceKind::FacadeTrim);
            qBox(+kHalfWidth + 0.07f, kHeight * 0.5f, rz,
                 0.14f, kHeight - 0.85f, 0.42f, ribCol, SurfaceKind::FacadeTrim);
        }
        // Accent supply stripe along both sides & header.
        qBox(-kHalfWidth - 0.12f, kHeight - 0.72f, 0.0f, 0.10f, 0.36f, kHalfLength * 1.82f,
             c.accentColor, SurfaceKind::Default);
        qBox(+kHalfWidth + 0.12f, kHeight - 0.72f, 0.0f, 0.10f, 0.36f, kHalfLength * 1.82f,
             c.accentColor, SurfaceKind::Default);
        qBox(0.0f, kHeight - 0.24f, kHalfLength - 0.18f, kHalfWidth * 2.0f, 0.48f, 0.44f, kCornerSteel);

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
            // Vertical steel locking rod on each cargo door.
            const float rodInX = -side * (doorW * 0.72f);
            const float rx = rodInX * std::cos(ang);
            const float rz = -rodInX * std::sin(ang);
            qBox(hingeX + rx, kHeight * 0.5f, hingeZ + rz + 0.14f * std::cos(ang),
                 0.16f, doorH * 0.88f, 0.16f, kDoorLatchGold, SurfaceKind::Metal, ang);
        }

        // Visible interior loot pallets (steel alloy ingots + weapon case) inside the container!
        if (c.steelRemainingTons > 1e-3f) {
            qBox(-0.95f, 1.05f, 1.8f, 1.6f, 1.3f, 2.8f, Color{168, 206, 238, 255}, SurfaceKind::Metal);
        }
        if (!c.weaponTaken) {
            qBox(+0.95f, 0.95f, 1.8f, 1.5f, 1.1f, 3.2f, c.accentColor, SurfaceKind::Metal);
        }
    }
}

void ShippingContainerSystem::drawEffects(const Vector3& cameraPos, float timeSec) const {
    const float maxDistSq = 220.0f * 220.0f;
    bool began = false;
    for (const Container& c : containers_) {
        if (!c.isLootable) continue;
        const bool hasLoot = (c.steelRemainingTons > 1e-3f) || !c.weaponTaken;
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
        states.push_back(SavedContainerState{c.opened, c.steelRemainingTons, c.weaponTaken});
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
        if (c.steelRemainingTons <= 1e-3f && c.weaponTaken &&
            lighting != nullptr && c.lightId >= 0) {
            lighting->unregisterPointLight(c.lightId);
            c.lightId = -1;
        }
    }
}
