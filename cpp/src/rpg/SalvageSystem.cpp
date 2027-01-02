#include "rpg/SalvageSystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "world/Arena.hpp"
#include "world/BuildingFactory.hpp"
#include "world/DebrisSystem.hpp"
#include "world/LightingSystem.hpp"

namespace {
constexpr float kGravity = 22.0f;
constexpr float kTipGravity = 5.4f;
constexpr float kMaxFallPitch = PI * 0.485f;
constexpr float kExplosionDebrisSize = 0.72f;
constexpr int kExplosionDebrisCount = 16;

uint32_t scrapHash(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float scrapRand01(uint32_t seed) {
    return static_cast<float>(scrapHash(seed) & 0xFFFFu) / 65535.0f;
}

/** Append an oriented flat-shaded box to a procedural scrap-metal mesh buffer. */
void appendScrapBox(std::vector<float>& pos, std::vector<float>& nrm,
                    std::vector<float>& uv, std::vector<unsigned short>& idx,
                    const Vector3& center, const Vector3& half,
                    const Vector3& euler) {
    const Matrix rot = MatrixRotateXYZ(euler);
    const auto xformPt = [&](const Vector3& p) {
        return Vector3Add(center, Vector3Transform(p, rot));
    };
    const auto xformN = [&](const Vector3& n) {
        return Vector3Normalize(Vector3Transform(n, rot));
    };
    const auto addFace = [&](const Vector3& n, const Vector3& c0, const Vector3& c1,
                             const Vector3& c2, const Vector3& c3) {
        const unsigned short base = static_cast<unsigned short>(pos.size() / 3);
        const Vector3 wn = xformN(n);
        const Vector3 pts[4] = {xformPt(c0), xformPt(c1), xformPt(c2), xformPt(c3)};
        const Vector2 uvs[4] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
        for (int i = 0; i < 4; ++i) {
            pos.push_back(pts[i].x); pos.push_back(pts[i].y); pos.push_back(pts[i].z);
            nrm.push_back(wn.x);     nrm.push_back(wn.y);     nrm.push_back(wn.z);
            uv.push_back(uvs[i].x);  uv.push_back(uvs[i].y);
        }
        idx.push_back(base); idx.push_back(static_cast<unsigned short>(base + 1));
        idx.push_back(static_cast<unsigned short>(base + 2));
        idx.push_back(base); idx.push_back(static_cast<unsigned short>(base + 2));
        idx.push_back(static_cast<unsigned short>(base + 3));
    };
    const float x = half.x, y = half.y, z = half.z;
    addFace({0, 0, 1},  {-x, -y, z},  {x, -y, z},  {x, y, z},   {-x, y, z});
    addFace({0, 0, -1}, {x, -y, -z},  {-x, -y, -z}, {-x, y, -z}, {x, y, -z});
    addFace({1, 0, 0},  {x, -y, z},   {x, -y, -z}, {x, y, -z},  {x, y, z});
    addFace({-1, 0, 0}, {-x, -y, -z}, {-x, -y, z}, {-x, y, z},  {-x, y, -z});
    addFace({0, 1, 0},  {-x, y, z},   {x, y, z},   {x, y, -z},  {-x, y, -z});
    addFace({0, -1, 0}, {-x, -y, -z}, {x, -y, -z}, {x, -y, z},  {-x, -y, z});
}

float surfaceFloorAt(const Vector3& pos, const Arena* arena) {
    if (arena == nullptr) return pos.y < -0.5f ? -14.4f : 0.0f;
    float y = arena->basementGroundHeight(pos, pos.y, 1.5f, nullptr);
    const bool undergroundBasement =
        arena->inBasementHorizontalBounds(pos.x, pos.z, 6.0f) && pos.y < -0.45f;
    if (!undergroundBasement && !arena->inBasementRampOpening(pos.x, pos.z, 0.35f)) {
        const float terrain = arena->terrainGroundHeight(pos);
        if (std::fabs(terrain) > 1e-4f) {
            y = (y < -0.01f) ? std::max(y, terrain) : terrain;
        }
    }
    return y;
}

Color reactorCoreColor(ReactorChargeType type, bool consumed) {
    if (consumed) return ColorHex(0x283036);
    switch (type) {
        case ReactorChargeType::Laser:   return ColorHex(0x2aff74);  // vivid glowing green
        case ReactorChargeType::Rocket:  return ColorHex(0xff8c1a);  // vivid glowing orange
        case ReactorChargeType::Missile: return ColorHex(0xff2c30);  // vivid glowing red
        case ReactorChargeType::None:    break;
    }
    return ColorHex(0x283036);
}
}  // namespace

SalvageSystem::~SalvageSystem() {
    if (scrapMeshReady_) {
        scrapMaterial_.shader.id = rlGetShaderIdDefault();
        scrapMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id = 0;
        UnloadMaterial(scrapMaterial_);
        UnloadMesh(scrapMesh_);
        scrapMeshReady_ = false;
    }
    if (rifleMeshReady_) {
        rifleMaterial_.shader.id = rlGetShaderIdDefault();
        rifleMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id = 0;
        UnloadMaterial(rifleMaterial_);
        UnloadMesh(rifleMesh_);
        rifleMeshReady_ = false;
    }
    if (reactorMeshesReady_) {
        reactorCavityMat_.shader.id = rlGetShaderIdDefault();
        reactorShardMat_.shader.id = rlGetShaderIdDefault();
        reactorCoreMat_.shader.id = rlGetShaderIdDefault();
        reactorShardMat_.maps[MATERIAL_MAP_DIFFUSE].texture.id = 0;
        UnloadMaterial(reactorCavityMat_);
        UnloadMaterial(reactorShardMat_);
        UnloadMaterial(reactorCoreMat_);
        UnloadMesh(reactorCavityMesh_);
        UnloadMesh(reactorCoreMesh_);
        reactorMeshesReady_ = false;
    }
}

void SalvageSystem::setShader(const Shader& shader) {
    shader_ = shader;
    if (scrapMeshReady_ && shader_.id != 0) {
        scrapMaterial_.shader = shader_;
    }
    if (rifleMeshReady_ && shader_.id != 0) {
        rifleMaterial_.shader = shader_;
    }
    if (reactorMeshesReady_ && shader_.id != 0) {
        reactorCavityMat_.shader = shader_;
        reactorShardMat_.shader = shader_;
    }
}

void SalvageSystem::setMetalTexture(const Texture2D& texture) {
    metalTexture_ = texture;
    if (scrapMeshReady_ && metalTexture_.id != 0) {
        scrapMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = metalTexture_;
    }
    if (rifleMeshReady_ && weaponTexture_.id == 0 && metalTexture_.id != 0) {
        rifleMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = metalTexture_;
    }
    if (reactorMeshesReady_ && metalTexture_.id != 0) {
        reactorShardMat_.maps[MATERIAL_MAP_DIFFUSE].texture = metalTexture_;
    }
}

void SalvageSystem::setWeaponTexture(const Texture2D& texture) {
    weaponTexture_ = texture;
    if (rifleMeshReady_ && weaponTexture_.id != 0) {
        rifleMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = weaponTexture_;
    }
}

void SalvageSystem::ensureReactorMeshes() const {
    if (reactorMeshesReady_) return;
    reactorCavityMesh_ = GenMeshCube(1.0f, 1.0f, 1.0f);
    reactorCoreMesh_ = GenMeshSphere(1.0f, 10, 8);
    reactorCavityMat_ = LoadMaterialDefault();
    if (shader_.id != 0) reactorCavityMat_.shader = shader_;
    reactorCavityMat_.maps[MATERIAL_MAP_DIFFUSE].color = ColorHex(0x0b0e13);

    reactorShardMat_ = LoadMaterialDefault();
    if (shader_.id != 0) reactorShardMat_.shader = shader_;
    if (metalTexture_.id != 0) {
        reactorShardMat_.maps[MATERIAL_MAP_DIFFUSE].texture = metalTexture_;
    }
    reactorShardMat_.maps[MATERIAL_MAP_DIFFUSE].color = ColorHex(0x2c343e);

    // Unlit emissive-look core material so the exposed reactor glows vividly
    // right out of the cracked armor hole even in deep night shadows.
    reactorCoreMat_ = LoadMaterialDefault();
    reactorCoreMat_.maps[MATERIAL_MAP_DIFFUSE].color = ColorHex(0x2aff74);
    reactorMeshesReady_ = true;
}

void SalvageSystem::recountActiveReactors() {
    int n = 0;
    for (const SalvageWreck& w : wrecks_) {
        if (w.reactorType != ReactorChargeType::None && !w.reactorConsumed) {
            ++n;
        }
    }
    activeReactorCount_ = n;
    activeReactorsDirty_ = true;
}

void SalvageSystem::refreshActiveReactorCache() const {
    if (!activeReactorsDirty_ && !hasUnsettledPieces_) return;
    activeReactorsCache_.clear();
    if (activeReactorCount_ > 0) {
        for (size_t i = 0; i < pieces_.size(); ++i) {
            const SalvagePiece& p = pieces_[i];
            const bool isBodyReactor = (p.kind == PieceKind::FallenBody);
            const bool isEjectedReactor = (p.kind == PieceKind::EjectedReactor);
            if ((!isBodyReactor && !isEjectedReactor) || p.wreckIndex >= wrecks_.size()) continue;
            const SalvageWreck& w = wrecks_[p.wreckIndex];
            if (w.reactorType == ReactorChargeType::None || w.reactorConsumed) continue;
            if (isBodyReactor && std::fabs(p.fallPitch) < 0.75f) continue;
            if (isEjectedReactor && !p.settled && std::fabs(p.velocity.y) > 3.5f) continue;
            const float torsoW = (w.owner != nullptr) ? w.owner->build().torsoTopWidth : 1.2f;
            CachedActiveReactor cr{};
            cr.wreckIndex = p.wreckIndex;
            cr.pieceIndex = i;
            cr.worldPos = reactorWorldPos(p);
            cr.groundY = isEjectedReactor ? (p.position.y - p.restRadius) : p.position.y;
            cr.type = w.reactorType;
            cr.baseRadius = isEjectedReactor ? 1.85f : (torsoW * 1.45f);
            cr.isEjected = isEjectedReactor;
            activeReactorsCache_.push_back(cr);
        }
    }
    activeReactorsDirty_ = false;
}

void SalvageSystem::ensureScrapMesh() const {
    if (scrapMeshReady_) return;

    // Industrial twisted scrap metal pile: sheared steel armor plate +
    // bent structural I-beam girder + diagonal rebar strut.
    std::vector<float> pos, nrm, uv;
    std::vector<unsigned short> idx;
    appendScrapBox(pos, nrm, uv, idx,
                   Vector3{0.0f, 0.0f, 0.0f}, Vector3{0.68f, 0.11f, 0.48f},
                   Vector3{0.08f, 0.12f, -0.06f});
    appendScrapBox(pos, nrm, uv, idx,
                   Vector3{0.18f, 0.16f, -0.08f}, Vector3{0.82f, 0.13f, 0.14f},
                   Vector3{-0.18f, 0.42f, 0.22f});
    appendScrapBox(pos, nrm, uv, idx,
                   Vector3{-0.22f, 0.14f, 0.16f}, Vector3{0.44f, 0.10f, 0.36f},
                   Vector3{0.26f, -0.55f, -0.18f});
    appendScrapBox(pos, nrm, uv, idx,
                   Vector3{-0.06f, 0.24f, -0.12f}, Vector3{0.10f, 0.12f, 0.62f},
                   Vector3{0.12f, 0.85f, 0.32f});

    const int vCount = static_cast<int>(pos.size() / 3);
    const int tCount = static_cast<int>(idx.size() / 3);
    scrapMesh_ = Mesh{};
    scrapMesh_.vertexCount = vCount;
    scrapMesh_.triangleCount = tCount;
    scrapMesh_.vertices = static_cast<float*>(RL_MALLOC(pos.size() * sizeof(float)));
    scrapMesh_.normals = static_cast<float*>(RL_MALLOC(nrm.size() * sizeof(float)));
    scrapMesh_.texcoords = static_cast<float*>(RL_MALLOC(uv.size() * sizeof(float)));
    scrapMesh_.indices = static_cast<unsigned short*>(RL_MALLOC(idx.size() * sizeof(unsigned short)));
    std::memcpy(scrapMesh_.vertices, pos.data(), pos.size() * sizeof(float));
    std::memcpy(scrapMesh_.normals, nrm.data(), nrm.size() * sizeof(float));
    std::memcpy(scrapMesh_.texcoords, uv.data(), uv.size() * sizeof(float));
    std::memcpy(scrapMesh_.indices, idx.data(), idx.size() * sizeof(unsigned short));
    UploadMesh(&scrapMesh_, false);

    scrapMaterial_ = LoadMaterialDefault();
    if (shader_.id != 0) scrapMaterial_.shader = shader_;
    if (metalTexture_.id != 0) {
        scrapMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = metalTexture_;
    }
    // Warm oxidized bronze-steel matching the 2D Scrap Metal icon.
    scrapMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = ColorHex(0xc89858);
    scrapMeshReady_ = true;
}

void SalvageSystem::ensureRifleMesh() const {
    if (rifleMeshReady_) return;

    // Detailed dropped mech precision Laser Rifle lying along local +Z so it
    // reads unmistakably on the asphalt when flung from a destroyed Medium/Large mech.
    std::vector<float> pos, nrm, uv;
    std::vector<unsigned short> idx;
    // Shoulder buttstock (-Z) + buttpad.
    appendScrapBox(pos, nrm, uv, idx,
                   Vector3{0.0f, 0.04f, -0.92f}, Vector3{0.12f, 0.19f, 0.44f},
                   Vector3{0.0f, 0.0f, 0.0f});
    appendScrapBox(pos, nrm, uv, idx,
                   Vector3{0.0f, 0.02f, -1.36f}, Vector3{0.14f, 0.24f, 0.07f},
                   Vector3{0.0f, 0.0f, 0.0f});
    // Main armored rifle receiver & handguard shroud.
    appendScrapBox(pos, nrm, uv, idx,
                   Vector3{0.0f, 0.12f, 0.14f}, Vector3{0.15f, 0.18f, 0.72f},
                   Vector3{0.0f, 0.0f, 0.0f});
    // Rear pistol grip + energy magazine + forward vertical foregrip.
    appendScrapBox(pos, nrm, uv, idx,
                   Vector3{0.0f, -0.18f, -0.34f}, Vector3{0.09f, 0.22f, 0.11f},
                   Vector3{-0.22f, 0.0f, 0.0f});
    appendScrapBox(pos, nrm, uv, idx,
                   Vector3{0.0f, -0.18f, 0.16f}, Vector3{0.10f, 0.20f, 0.15f},
                   Vector3{0.16f, 0.0f, 0.0f});
    appendScrapBox(pos, nrm, uv, idx,
                   Vector3{0.0f, -0.14f, 0.62f}, Vector3{0.08f, 0.18f, 0.09f},
                   Vector3{0.12f, 0.0f, 0.0f});
    // Dorsal rail + armored combat optic scope.
    appendScrapBox(pos, nrm, uv, idx,
                   Vector3{0.0f, 0.36f, 0.04f}, Vector3{0.10f, 0.10f, 0.36f},
                   Vector3{0.0f, 0.0f, 0.0f});
    // Twin accelerator rails + central barrel + heavy muzzle brake (+Z).
    appendScrapBox(pos, nrm, uv, idx,
                   Vector3{0.0f, 0.20f, 1.18f}, Vector3{0.09f, 0.06f, 0.56f},
                   Vector3{0.0f, 0.0f, 0.0f});
    appendScrapBox(pos, nrm, uv, idx,
                   Vector3{0.0f, 0.04f, 1.18f}, Vector3{0.09f, 0.06f, 0.56f},
                   Vector3{0.0f, 0.0f, 0.0f});
    appendScrapBox(pos, nrm, uv, idx,
                   Vector3{0.0f, 0.12f, 1.72f}, Vector3{0.15f, 0.19f, 0.11f},
                   Vector3{0.0f, 0.0f, 0.0f});

    const int vCount = static_cast<int>(pos.size() / 3);
    const int tCount = static_cast<int>(idx.size() / 3);
    rifleMesh_ = Mesh{};
    rifleMesh_.vertexCount = vCount;
    rifleMesh_.triangleCount = tCount;
    rifleMesh_.vertices = static_cast<float*>(RL_MALLOC(pos.size() * sizeof(float)));
    rifleMesh_.normals = static_cast<float*>(RL_MALLOC(nrm.size() * sizeof(float)));
    rifleMesh_.texcoords = static_cast<float*>(RL_MALLOC(uv.size() * sizeof(float)));
    rifleMesh_.indices = static_cast<unsigned short*>(RL_MALLOC(idx.size() * sizeof(unsigned short)));
    std::memcpy(rifleMesh_.vertices, pos.data(), pos.size() * sizeof(float));
    std::memcpy(rifleMesh_.normals, nrm.data(), nrm.size() * sizeof(float));
    std::memcpy(rifleMesh_.texcoords, uv.data(), uv.size() * sizeof(float));
    std::memcpy(rifleMesh_.indices, idx.data(), idx.size() * sizeof(unsigned short));
    UploadMesh(&rifleMesh_, false);

    rifleMaterial_ = LoadMaterialDefault();
    if (shader_.id != 0) rifleMaterial_.shader = shader_;
    if (weaponTexture_.id != 0) {
        rifleMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = weaponTexture_;
    } else if (metalTexture_.id != 0) {
        rifleMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = metalTexture_;
    }
    rifleMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = ColorHex(0xa8bdd4);
    rifleMeshReady_ = true;
}

const char* SalvageSystem::pieceLabel(PieceKind kind) {
    switch (kind) {
        case PieceKind::FallenBody:   return "FALLEN ROBOT";
        case PieceKind::Legs:         return "FALLEN LEGS";
        case PieceKind::ArmLeft:
        case PieceKind::ArmRight:     return "DETACHED ARM";
        case PieceKind::ScrapMetal:     return "SCRAP METAL";
        case PieceKind::DroppedRifle:   return "LASER RIFLE";
        case PieceKind::EjectedReactor: return "REACTOR CORE";
    }
    return "WRECKAGE";
}

void SalvageSystem::spawnFromRobot(const AIRobot& robot, const Arena* arena,
                                   DebrisSystem* debris, LightingSystem* lighting) {
    // Avoid duplicating wreckage if death callback fires twice.
    for (const SalvageWreck& existing : wrecks_) {
        if (existing.owner == &robot) return;
    }

    RobotDeathCause cause = robot.deathCause();
    if (cause == RobotDeathCause::None) {
        cause = robot.parts[static_cast<int>(RobotPart::Head)].destroyed
                    ? RobotDeathCause::HeadDestroyed
                    : RobotDeathCause::TorsoExploded;
    }

    const size_t wreckIdx = wrecks_.size();
    SalvageWreck wreck;
    wreck.owner = &robot;
    wreck.deathCause = cause;
    wreck.scrapRemaining = (cause == RobotDeathCause::HeadDestroyed)
                               ? Inventory::kHeadKillScrapTons
                               : Inventory::kTorsoExplosionScrapTons;
    wreck.collected = false;
    {
        // Both head-destroyed (cracked-open torso) and torso-destroyed (ejected
        // reactor flung onto the ground) robots drop a random glowing reactor
        // power charge (Green = Laser, Orange = Rocket, Red = Missile).
        static constexpr ReactorChargeType kChoices[3] = {
            ReactorChargeType::Laser,    // Green
            ReactorChargeType::Rocket,   // Orange
            ReactorChargeType::Missile,  // Red
        };
        wreck.reactorType = kChoices[GetRandomValue(0, 2)];
        wreck.reactorConsumed = false;
        ++activeReactorCount_;
    }
    // Base 10% chance a destroyed robot yields an intact lootable mech part from its body/limbs
    // (Arm = 4t/4 slots, Leg = 5t/5 slots, Reactor = 4t/4 slots, small internals = 1t/1 slot),
    // with Arm and Leg drops 50% more likely (weight 3 vs base weight 2, scaling the overall
    // drop threshold by totalWeight / (2 * poolCount) so non-limb drop rates stay unchanged
    // while intact Arms and Legs each drop at exactly 1.5x their base probability).
    if (partDropChance_ > 0.0f) {
        const RobotPartTiers& pt = robot.partTiers();
        struct PoolEntry {
            ItemId id = ItemId::None;
            int weight = 2;
        };
        PoolEntry pool[12]{};
        int poolCount = 0;
        int totalWeight = 0;
        const auto addEntry = [&](ItemId id, int weight) {
            if (poolCount >= 12) return;
            pool[poolCount++] = PoolEntry{id, weight};
            totalWeight += weight;
        };
        const RobotClass cls = robot.build().robotClass;
        const bool isSR1 = (cls == RobotClass::ScoutSR1);
        const bool anyArmIntact = !robot.rig.armDestroyed[0] || !robot.rig.armDestroyed[1];
        const bool anyLegIntact = !robot.rig.legDestroyed[0] || !robot.rig.legDestroyed[1];
        if (anyArmIntact) {
            const bool armT2 = (!robot.rig.armDestroyed[0] && pt.armL >= 2) ||
                               (!robot.rig.armDestroyed[1] && pt.armR >= 2);
            const ItemId armId = isSR1 ? (armT2 ? ItemId::PartArmSR1T2 : ItemId::PartArmSR1)
                                       : (armT2 ? ItemId::PartArmT2 : ItemId::PartArm);
            addEntry(armId, 3);  // 1.5x (+50%)
        }
        if (anyLegIntact) {
            const bool legT2 = (!robot.rig.legDestroyed[0] && pt.legL >= 2) ||
                               (!robot.rig.legDestroyed[1] && pt.legR >= 2);
            const ItemId legId = isSR1 ? (legT2 ? ItemId::PartLegSR1T2 : ItemId::PartLegSR1)
                                       : (legT2 ? ItemId::PartLegT2 : ItemId::PartLeg);
            addEntry(legId, 3);  // 1.5x (+50%)
        }
        addEntry((pt.reactor >= 2) ? ItemId::PartReactorT2 : ItemId::PartReactor, 2);
        const ItemId jetsId = isSR1 ? ((pt.jumpJets >= 2) ? ItemId::PartJumpJetsSR1T2 : ItemId::PartJumpJetsSR1)
                                    : ((pt.jumpJets >= 2) ? ItemId::PartJumpJetsT2 : ItemId::PartJumpJets);
        addEntry(jetsId, 2);
        if (cls == RobotClass::ScoutSR1) {
            addEntry((pt.dash >= 2) ? ItemId::PartDashSR1T2 : ItemId::PartDashSR1, 2);
        } else if (cls != RobotClass::Titan) {
            addEntry((pt.dash >= 2) ? ItemId::PartDashSR2T2 : ItemId::PartDashSR2, 2);
        }
        if (cause != RobotDeathCause::HeadDestroyed) {
            const ItemId headId = isSR1 ? ((pt.head >= 2) ? ItemId::PartHeadSR1T2 : ItemId::PartHeadSR1)
                                        : ((pt.head >= 2) ? ItemId::PartHeadT2 : ItemId::PartHead);
            addEntry(headId, 2);
        }
        if (pt.handWeapon >= 2 && (cls == RobotClass::Standard || cls == RobotClass::ScoutSR1 ||
                                   cls == RobotClass::SmallSR3)) {
            addEntry(ItemId::LaserPistolT2, 2);
        }
        if (pt.shoulderRocket >= 2 && (robot.build().shoulderRocketRight || robot.build().shoulderRocketLeft)) {
            addEntry(ItemId::ShoulderRocketPodT2, 2);
        }
        if (pt.shoulderMissile >= 2 && robot.hasShoulderMissile()) {
            addEntry(ItemId::ShoulderMissilePodT2, 2);
        }
        if (poolCount > 0 && totalWeight > 0) {
            const float effectiveChance = std::clamp(
                partDropChance_ * (static_cast<float>(totalWeight) /
                                   static_cast<float>(poolCount * 2)),
                0.0f, 1.0f);
            const int dropThreshold = static_cast<int>(std::lround(effectiveChance * 1000.0f));
            const int dropRoll = GetRandomValue(0, 999);
            if (dropThreshold > 0 && dropRoll < dropThreshold) {
                int pick = GetRandomValue(0, totalWeight - 1);
                ItemId chosen = pool[poolCount - 1].id;
                for (int i = 0; i < poolCount; ++i) {
                    if (pick < pool[i].weight) {
                        chosen = pool[i].id;
                        break;
                    }
                    pick -= pool[i].weight;
                }
                wreck.lootPartId = chosen;
                wreck.lootPartCollected = false;
            }
        }
    }
    wrecks_.push_back(wreck);

    const RobotBuild& b = robot.build();
    const float scaleRatio = std::max(0.8f, b.topHeight / 7.37f);

    if (cause == RobotDeathCause::HeadDestroyed) {
        // Head shot: spark burst at the shattered head, while the intact
        // headless chassis tips stiffly over onto the ground.
        const Vector3 headPos = robot.rig.headCenterWorld();
        if (debris != nullptr) {
            debris->spawnBurst(headPos, 0.45f * scaleRatio, 6, PieceType::Count);
        }
        if (lighting != nullptr) {
            lighting->registerPointLight(headPos, Vector3{1.0f, 0.65f, 0.25f},
                                         8.0f, 12.0f, false, 0, false, 0.28f);
        }

        SalvagePiece body;
        body.wreckIndex = wreckIdx;
        body.kind = PieceKind::FallenBody;
        body.position = robot.position;
        body.yaw = robot.yaw;
        body.fallPitch = 0.04f;
        body.fallAngularVel = 0.45f;
        body.fallSign = 1.0f;  // topples forward onto the ground
        body.restRadius = b.torsoTopDepth * 0.55f;
        body.glowScale = std::clamp(b.torsoTopWidth, 1.0f, 1.65f);
        body.spawnedUnderground = (robot.position.y < -1.0f);
        body.settled = false;
        pieces_.push_back(body);
        hasUnsettledPieces_ = true;
        return;
    }

    // Torso destroyed: fiery explosion rips apart the center torso, the legs
    // topple to the ground, and any surviving arms fling outward through the air.
    const Vector3 torsoPos =
        Vector3Add(robot.position, Vector3{0.0f, b.torsoTopY, 0.0f});
    if (debris != nullptr) {
        debris->spawnBurst(torsoPos, kExplosionDebrisSize * scaleRatio,
                           kExplosionDebrisCount, PieceType::Count);
    }
    if (lighting != nullptr) {
        lighting->registerPointLight(torsoPos, Vector3{1.0f, 0.42f, 0.12f},
                                     18.0f, 22.0f * scaleRatio, false, 0, false, 0.48f);
    }
    flashes_.push_back(ExplosionFlash{torsoPos, 0.0f, 0.45f, 4.4f * scaleRatio});

    // 1. Fallen legs + pelvis toppling right where the robot stood.
    {
        SalvagePiece legs;
        legs.wreckIndex = wreckIdx;
        legs.kind = PieceKind::Legs;
        legs.position = robot.position;
        legs.yaw = robot.rig.pelvisYaw;
        legs.fallPitch = 0.05f;
        legs.fallAngularVel = 0.65f;
        legs.fallSign = (wreckIdx % 2 == 0) ? 1.0f : -1.0f;
        legs.restRadius = b.thighWidth * 0.65f;
        legs.settled = false;
        pieces_.push_back(legs);
    }

    // 2. Surviving arms flung outward from the exploding torso.
    const float cosY = std::cos(robot.yaw);
    const float sinY = std::sin(robot.yaw);
    const Vector3 rightVec{cosY, 0.0f, -sinY};
    const Vector3 fwdVec{sinY, 0.0f, cosY};
    for (const bool left : {true, false}) {
        if (robot.rig.armDestroyed[left ? 0 : 1]) continue;
        const float side = left ? -1.0f : 1.0f;
        const Vector3 startPos = robot.rig.armBurstPoint(left);
        // Strong lateral + slight forward/backward fling away from torso blast.
        const float lateralSpeed = (10.5f + static_cast<float>((wreckIdx * 3 + (left ? 1 : 2)) % 5)) *
                                   std::min(1.5f, scaleRatio);
        const float fwdSpeed = (left ? 3.2f : -2.6f) * std::min(1.4f, scaleRatio);
        const float upSpeed = (8.2f + (left ? 1.4f : 0.4f)) * std::min(1.35f, scaleRatio);

        SalvagePiece arm;
        arm.wreckIndex = wreckIdx;
        arm.kind = left ? PieceKind::ArmLeft : PieceKind::ArmRight;
        arm.position = startPos;
        arm.velocity = Vector3{
            rightVec.x * side * lateralSpeed + fwdVec.x * fwdSpeed,
            upSpeed,
            rightVec.z * side * lateralSpeed + fwdVec.z * fwdSpeed,
        };
        arm.rotation = Vector3{0.0f, robot.yaw, 0.0f};
        arm.spin = Vector3{side * 5.2f, left ? 3.8f : -4.4f, -side * 6.0f};
        arm.yaw = robot.yaw;
        arm.restRadius = std::max(0.35f, b.upperArmWidth * 0.65f);
        arm.settled = false;
        pieces_.push_back(arm);
        hasUnsettledPieces_ = true;
    }

    // 3. Medium (MR1/MR2/MR3), Large, and Titan mechs fling a Laser Rifle outward
    //    when their torso explodes so the player can pick it up with [E].
    if (b.robotClass == RobotClass::Heavy || b.robotClass == RobotClass::MediumMR1 ||
        b.robotClass == RobotClass::MediumMR3 || b.robotClass == RobotClass::Large ||
        b.robotClass == RobotClass::Titan) {
        const ItemId droppedRifleId =
            (robot.partTiers().handWeapon >= 2) ? ItemId::LaserRifleT2 : ItemId::LaserRifle;
        const size_t rifleWreckIdx = wrecks_.size();
        SalvageWreck rifleWreck;
        rifleWreck.owner = nullptr;
        rifleWreck.deathCause = cause;
        rifleWreck.itemId = droppedRifleId;
        rifleWreck.scrapRemaining = Inventory::itemDef(droppedRifleId).unitWeightTons;
        rifleWreck.collected = false;
        wrecks_.push_back(rifleWreck);

        const float flingSide = (wreckIdx % 2 == 0) ? 1.0f : -1.0f;
        const float fwdSpeed = 7.8f * std::min(1.4f, scaleRatio);
        const float sideSpeed = 5.4f * flingSide * std::min(1.4f, scaleRatio);
        const float upSpeed = 9.2f * std::min(1.35f, scaleRatio);

        SalvagePiece rifle;
        rifle.wreckIndex = rifleWreckIdx;
        rifle.kind = PieceKind::DroppedRifle;
        rifle.position = Vector3Add(torsoPos, Vector3Scale(fwdVec, b.torsoTopDepth * 0.9f));
        rifle.velocity = Vector3{
            fwdVec.x * fwdSpeed + rightVec.x * sideSpeed,
            upSpeed,
            fwdVec.z * fwdSpeed + rightVec.z * sideSpeed,
        };
        rifle.rotation = Vector3{0.25f, robot.yaw + 0.5f * flingSide, 0.0f};
        rifle.spin = Vector3{4.6f * flingSide, 5.8f, -3.9f * flingSide};
        rifle.yaw = robot.yaw;
        rifle.restRadius = 0.24f;
        rifle.settled = false;
        pieces_.push_back(rifle);
        hasUnsettledPieces_ = true;
    }

    // 4. Ejected glowing reactor power-charge pickup flings out of the
    //    destroyed torso in a high, clearly visible glowing arc and lands on
    //    the ground for the player (or AI) to use!
    {
        const uint32_t rSeed =
            static_cast<uint32_t>(wreckIdx) * 2654435761u ^ 0x5EED42u;
        const float ejectAngle = robot.yaw + (scrapRand01(rSeed + 1u) - 0.5f) * 1.4f;
        const float horizSpeed =
            (5.2f + scrapRand01(rSeed + 2u) * 2.6f) * std::min(1.25f, scaleRatio);
        const float upSpeed =
            (9.2f + scrapRand01(rSeed + 3u) * 2.4f) * std::min(1.25f, scaleRatio);

        SalvagePiece core;
        core.wreckIndex = wreckIdx;
        core.kind = PieceKind::EjectedReactor;
        core.position = Vector3Add(
            torsoPos, Vector3{std::sin(ejectAngle) * (b.torsoTopDepth * 0.65f),
                              0.45f * scaleRatio,
                              std::cos(ejectAngle) * (b.torsoTopDepth * 0.65f)});
        core.velocity = Vector3{
            std::sin(ejectAngle) * horizSpeed,
            upSpeed,
            std::cos(ejectAngle) * horizSpeed,
        };
        core.rotation = Vector3{0.35f, ejectAngle, 0.25f};
        core.spin = Vector3{
            (scrapRand01(rSeed + 4u) - 0.5f) * 9.0f,
            (scrapRand01(rSeed + 5u) - 0.5f) * 8.0f,
            (scrapRand01(rSeed + 6u) - 0.5f) * 9.0f,
        };
        core.yaw = ejectAngle;
        core.restRadius = 0.52f * std::clamp(scaleRatio, 0.90f, 1.45f);
        core.glowScale = std::clamp(b.torsoTopWidth, 1.0f, 1.65f);
        core.spawnedUnderground = (robot.position.y < -1.0f);
        core.settled = false;
        pieces_.push_back(core);
        hasUnsettledPieces_ = true;

        // Colored reactor-ejection pulse light matching Green/Orange/Red core.
        if (lighting != nullptr) {
            const Color rc = reactorCoreColor(wreck.reactorType, false);
            lighting->registerPointLight(
                core.position,
                Vector3{rc.r / 255.0f, rc.g / 255.0f, rc.b / 255.0f},
                10.0f, 18.0f * scaleRatio, false, 0, false, 0.95f);
        }
    }
    (void)arena;
}

void SalvageSystem::spawnFromDestroyedBuilding(const Building& building,
                                               const Arena* arena,
                                               LightingSystem* lighting,
                                               bool preDestroyed) {
    const size_t wreckIdx = wrecks_.size();
    SalvageWreck wreck;
    wreck.owner = nullptr;
    wreck.deathCause = RobotDeathCause::TorsoExploded;
    wreck.scrapRemaining = Inventory::kBuildingScrapTons;  // 1.0 ton per destroyed building
    wreck.collected = false;
    wrecks_.push_back(wreck);

    const float spanX = std::max(8.0f, building.boundsMax.x - building.boundsMin.x);
    const float spanZ = std::max(8.0f, building.boundsMax.z - building.boundsMin.z);
    const float footR = std::max(6.0f, 0.5f * std::max(spanX, spanZ));
    const Vector3 center{building.origin.x, 0.0f, building.origin.z};

    const uint32_t baseSeed =
        static_cast<uint32_t>(std::fabs(center.x * 73.0f + center.z * 131.0f)) ^
        static_cast<uint32_t>(wreckIdx * 2654435761u);

    if (!preDestroyed && lighting != nullptr) {
        lighting->registerPointLight(
            Vector3{center.x, 4.5f, center.z}, Vector3{1.0f, 0.52f, 0.18f},
            14.0f, footR * 2.4f, false, 0, false, 0.55f);
    }

    const float limit = arena != nullptr
                            ? (arena->size() * 0.5f - Arena::kWallThickness - 1.5f)
                            : 280.0f;

    for (int i = 0; i < kBuildingScrapChunks; ++i) {
        const uint32_t seed = baseSeed + static_cast<uint32_t>(i) * 977u;
        const float baseAngle =
            (2.0f * PI * static_cast<float>(i)) / static_cast<float>(kBuildingScrapChunks);
        const float angle = baseAngle + (scrapRand01(seed + 1u) - 0.5f) * 0.65f;
        const float ca = std::cos(angle);
        const float sa = std::sin(angle);

        SalvagePiece chunk;
        chunk.wreckIndex = wreckIdx;
        chunk.kind = PieceKind::ScrapMetal;
        chunk.restRadius = 0.24f;
        chunk.yaw = scrapRand01(seed + 2u) * 2.0f * PI;

        if (preDestroyed) {
            // Already-destroyed ruin: scatter settled scrap metal around the perimeter.
            const float dist = footR + 2.2f + scrapRand01(seed + 3u) * 6.5f;
            float px = std::clamp(center.x + ca * dist, -limit, limit);
            float pz = std::clamp(center.z + sa * dist, -limit, limit);
            if (arena != nullptr && arena->inBasementRampOpening(px, pz, 1.5f)) {
                px = std::clamp(center.x - ca * dist, -limit, limit);
                pz = std::clamp(center.z - sa * dist, -limit, limit);
            }
            const float floorY = surfaceFloorAt(Vector3{px, 0.5f, pz}, arena);
            chunk.position = Vector3{px, floorY + chunk.restRadius, pz};
            chunk.rotation = Vector3{
                (scrapRand01(seed + 4u) - 0.5f) * 0.22f,
                chunk.yaw,
                (scrapRand01(seed + 5u) - 0.5f) * 0.22f,
            };
            chunk.settled = true;
        } else {
            // Live building collapse: fling scrap metal outward and upward so it
            // arcs through the air, bounces, and scatters on the ground near the building!
            const float startDist = footR * (0.45f + scrapRand01(seed + 6u) * 0.45f);
            const float startY = 2.4f + scrapRand01(seed + 7u) * 4.2f;
            chunk.position = Vector3{
                std::clamp(center.x + ca * startDist, -limit, limit),
                startY,
                std::clamp(center.z + sa * startDist, -limit, limit),
            };
            const float radialSpeed = 9.5f + scrapRand01(seed + 8u) * 8.0f;
            const float upSpeed = 7.2f + scrapRand01(seed + 9u) * 5.8f;
            chunk.velocity = Vector3{ca * radialSpeed, upSpeed, sa * radialSpeed};
            chunk.rotation = Vector3{
                scrapRand01(seed + 10u) * PI,
                chunk.yaw,
                scrapRand01(seed + 11u) * PI,
            };
            chunk.spin = Vector3{
                (scrapRand01(seed + 12u) - 0.5f) * 11.0f,
                (scrapRand01(seed + 13u) - 0.5f) * 9.0f,
                (scrapRand01(seed + 14u) - 0.5f) * 11.0f,
            };
            chunk.settled = false;
            hasUnsettledPieces_ = true;
        }
        pieces_.push_back(chunk);
    }
}

void SalvageSystem::update(float dt, const Arena* arena) {
    if (dt <= 0.0f) return;

    if (hasUnsettledPieces_) {
        bool anyActive = false;
        for (SalvagePiece& p : pieces_) {
            if (p.settled) continue;
            anyActive = true;

        if (p.kind == PieceKind::FallenBody || p.kind == PieceKind::Legs) {
            // Keep base resting on the local ground while tipping over.
            const float groundY = surfaceFloorAt(p.position, arena);
            if (p.position.y > groundY) {
                p.velocity.y -= kGravity * dt;
                p.position.y = std::max(groundY, p.position.y + p.velocity.y * dt);
                if (p.position.y <= groundY) p.velocity.y = 0.0f;
            } else {
                p.position.y = groundY;
            }

            // Gravity-accelerated topple until slamming flat onto the ground.
            const float sinTilt = std::max(0.18f, std::fabs(std::sin(p.fallPitch)));
            p.fallAngularVel += kTipGravity * sinTilt * dt;
            p.fallPitch += p.fallSign * p.fallAngularVel * dt;
            if (std::fabs(p.fallPitch) >= kMaxFallPitch) {
                p.fallPitch = p.fallSign * kMaxFallPitch;
                if (p.fallAngularVel > 1.35f) {
                    // Heavy metallic bounce on impact.
                    p.fallAngularVel = -p.fallAngularVel * 0.24f;
                } else if (std::fabs(p.fallAngularVel) < 0.35f &&
                           p.position.y <= groundY + 0.02f) {
                    p.fallAngularVel = 0.0f;
                    p.settled = true;
                }
            }
            continue;
        }

        // Flung arms, rifles, scrap, and ejected reactors: ballistic arc, bounce, and settle.
        p.velocity.y -= kGravity * dt;
        const Vector3 prevPos = p.position;
        p.position = Vector3Add(p.position, Vector3Scale(p.velocity, dt));
        p.rotation = Vector3Add(p.rotation, Vector3Scale(p.spin, dt));

        // Keep flung reactors bouncing cleanly off walls/buildings/basement walls
        // instead of clipping inside walls or escaping the underground basement.
        if (arena != nullptr) {
            if (p.kind == PieceKind::EjectedReactor) {
                Vector3 testPos = p.position;
                testPos.y = p.position.y - p.restRadius;
                (void)arena->collide(testPos, p.restRadius * 1.15f, p.restRadius * 2.2f);
                if (std::fabs(testPos.x - p.position.x) > 1e-3f) {
                    p.position.x = testPos.x;
                    p.velocity.x *= -0.45f;
                }
                if (std::fabs(testPos.z - p.position.z) > 1e-3f) {
                    p.position.z = testPos.z;
                    p.velocity.z *= -0.45f;
                }
                if (p.spawnedUnderground && arena->basement().enabled) {
                    const float ceilY = arena->basement().ceilingY - p.restRadius - 0.2f;
                    if (p.position.y > ceilY) {
                        p.position.y = ceilY;
                        if (p.velocity.y > 0.0f) p.velocity.y *= -0.35f;
                    }
                }
            } else {
                const float limit = arena->size() * 0.5f - Arena::kWallThickness - p.restRadius;
                if (p.position.x < -limit) { p.position.x = -limit; p.velocity.x *= -0.4f; }
                if (p.position.x >  limit) { p.position.x =  limit; p.velocity.x *= -0.4f; }
                if (p.position.z < -limit) { p.position.z = -limit; p.velocity.z *= -0.4f; }
                if (p.position.z >  limit) { p.position.z =  limit; p.velocity.z *= -0.4f; }
            }
        }
        (void)prevPos;

        float floorY = surfaceFloorAt(p.position, arena);
        if (p.spawnedUnderground && arena != nullptr && arena->basement().enabled &&
            floorY > arena->basement().ceilingY) {
            floorY = arena->basement().floorY;
        }
        if (p.position.y < floorY + p.restRadius) {
            p.position.y = floorY + p.restRadius;
            if (p.velocity.y < -1.8f) {
                p.velocity.y *= -0.34f;
                p.velocity.x *= 0.55f;
                p.velocity.z *= 0.55f;
                p.spin = Vector3Scale(p.spin, 0.45f);
            } else {
                p.velocity.y = 0.0f;
                p.velocity.x *= std::exp(-8.0f * dt);
                p.velocity.z *= std::exp(-8.0f * dt);
                p.spin = Vector3Scale(p.spin, std::exp(-10.0f * dt));
                // Level the arm/rifle flat along the ground as it settles.
                if (Vector3LengthSqr(p.velocity) < 0.04f) {
                    p.velocity = Vector3{};
                    p.spin = Vector3{};
                    p.rotation.x = 0.0f;
                    if (p.kind == PieceKind::DroppedRifle) {
                        p.rotation.z = PI * 0.5f;  // lie flat on its side
                    } else if (p.kind == PieceKind::EjectedReactor) {
                        p.rotation.z = 0.0f;       // rest upright on the ground
                    }
                    p.settled = true;
                }
            }
        }
        }
        hasUnsettledPieces_ = anyActive;
    }

    for (size_t i = flashes_.size(); i-- > 0;) {
        flashes_[i].age += dt;
        if (flashes_[i].age >= flashes_[i].duration) {
            flashes_.erase(flashes_.begin() + static_cast<long>(i));
        }
    }
}

Vector3 SalvageSystem::pieceInteractPos(const SalvagePiece& piece) const {
    if (piece.wreckIndex >= wrecks_.size() || wrecks_[piece.wreckIndex].owner == nullptr) {
        return piece.position;
    }
    const RobotBuild& b = wrecks_[piece.wreckIndex].owner->build();
    if (piece.kind == PieceKind::FallenBody) {
        // Center of the fallen torso lying along the fall direction.
        const float horiz = b.torsoTopY * 0.55f * std::sin(piece.fallPitch);
        const float vert = std::max(0.6f, b.torsoTopY * 0.55f * std::cos(piece.fallPitch));
        return Vector3{
            piece.position.x + std::sin(piece.yaw) * horiz,
            piece.position.y + vert,
            piece.position.z + std::cos(piece.yaw) * horiz,
        };
    }
    if (piece.kind == PieceKind::Legs) {
        const float horiz = b.legHeight * 0.55f * std::sin(piece.fallPitch);
        const float vert = std::max(0.5f, b.legHeight * 0.55f * std::cos(piece.fallPitch));
        return Vector3{
            piece.position.x + std::sin(piece.yaw) * horiz,
            piece.position.y + vert,
            piece.position.z + std::cos(piece.yaw) * horiz,
        };
    }
    return piece.position;
}

Vector3 SalvageSystem::reactorWorldPos(const SalvagePiece& piece) const {
    if (piece.kind == PieceKind::EjectedReactor) {
        return piece.position;
    }
    if (piece.kind != PieceKind::FallenBody || piece.wreckIndex >= wrecks_.size() ||
        wrecks_[piece.wreckIndex].owner == nullptr) {
        return piece.position;
    }
    const RobotBuild& b = wrecks_[piece.wreckIndex].owner->build();
    // Exact transform matching RobotRig::drawFallenBody:
    // torso center sits at local (0, torsoTopY, skySide * torsoTopDepth * 0.48),
    // where skySide = -1 when toppled forward (fallPitch >= 0) so the breach opens skyward.
    const float lift = b.torsoTopDepth * 0.56f * std::fabs(std::sin(piece.fallPitch));
    const float skyLocalZ = (piece.fallPitch >= 0.0f ? -1.0f : 1.0f) * (b.torsoTopDepth * 0.48f);
    const Vector3 localPt{0.0f, b.torsoTopY * 0.94f, skyLocalZ};
    Matrix xf = MatrixRotateX(piece.fallPitch);
    xf = MatrixMultiply(xf, MatrixRotateY(piece.yaw));
    xf = MatrixMultiply(xf, MatrixTranslate(piece.position.x, piece.position.y + lift,
                                            piece.position.z));
    return Vector3Transform(localPt, xf);
}

std::optional<SalvageSystem::ReactorSpot> SalvageSystem::findReactorUnderRobot(
    const Vector3& robotPos, float robotRadius) const {
    if (activeReactorCount_ <= 0) return std::nullopt;
    refreshActiveReactorCache();
    std::optional<ReactorSpot> best;
    float bestDistSq = 1e30f;
    for (const CachedActiveReactor& cr : activeReactorsCache_) {
        if (std::fabs(robotPos.y - cr.groundY) > 3.2f) continue;
        const float chargeR = std::max(4.4f, cr.baseRadius + robotRadius);
        const float dx = robotPos.x - cr.worldPos.x;
        const float dz = robotPos.z - cr.worldPos.z;
        const float dSq = dx * dx + dz * dz;
        if (dSq <= chargeR * chargeR && dSq < bestDistSq) {
            bestDistSq = dSq;
            best = ReactorSpot{cr.wreckIndex, cr.pieceIndex, cr.worldPos, cr.type, chargeR};
        }
    }
    return best;
}

std::optional<SalvageSystem::ReactorSpot> SalvageSystem::findNearestActiveReactor(
    const Vector3& robotPos, float maxDist,
    bool wantLaser, bool wantRocket, bool wantMissile) const {
    if (activeReactorCount_ <= 0) return std::nullopt;
    refreshActiveReactorCache();
    std::optional<ReactorSpot> best;
    float bestDistSq = maxDist * maxDist;
    for (const CachedActiveReactor& cr : activeReactorsCache_) {
        if (cr.type == ReactorChargeType::Laser && !wantLaser) continue;
        if (cr.type == ReactorChargeType::Rocket && !wantRocket) continue;
        if (cr.type == ReactorChargeType::Missile && !wantMissile) continue;
        if (std::fabs(robotPos.y - cr.groundY) > 5.0f) continue;
        const float dx = robotPos.x - cr.worldPos.x;
        const float dz = robotPos.z - cr.worldPos.z;
        const float dSq = dx * dx + dz * dz;
        if (dSq < bestDistSq) {
            bestDistSq = dSq;
            best = ReactorSpot{cr.wreckIndex, cr.pieceIndex, cr.worldPos, cr.type,
                               std::max(4.4f, cr.baseRadius)};
        }
    }
    return best;
}

bool SalvageSystem::consumeReactor(size_t wreckIndex) {
    if (wreckIndex >= wrecks_.size()) return false;
    SalvageWreck& w = wrecks_[wreckIndex];
    if (w.reactorType == ReactorChargeType::None || w.reactorConsumed) return false;
    w.reactorConsumed = true;
    recountActiveReactors();
    return true;
}

void SalvageSystem::setWreckReactorType(size_t wreckIndex, ReactorChargeType type,
                                        bool consumed) {
    if (wreckIndex >= wrecks_.size()) return;
    wrecks_[wreckIndex].reactorType = type;
    wrecks_[wreckIndex].reactorConsumed = consumed;
    recountActiveReactors();
}

void SalvageSystem::setWreckLootPart(size_t wreckIndex, ItemId partId, bool collected) {
    if (wreckIndex >= wrecks_.size()) return;
    wrecks_[wreckIndex].lootPartId = partId;
    wrecks_[wreckIndex].lootPartCollected = collected;
}

std::optional<SalvageSystem::ExamineTarget> SalvageSystem::findExamineTarget(
    const Vector3& playerPos, const Vector3& cameraPos,
    const Vector3& cameraDir) const {
    const Vector3 lookDir = Vector3LengthSqr(cameraDir) > 1e-6f
                                ? Vector3Normalize(cameraDir)
                                : Vector3{0.0f, 0.0f, 1.0f};
    std::optional<ExamineTarget> best;
    float bestScore = 1e30f;

    for (size_t i = 0; i < pieces_.size(); ++i) {
        const SalvagePiece& piece = pieces_[i];
        if (piece.kind == PieceKind::EjectedReactor) continue;
        if (piece.wreckIndex >= wrecks_.size()) continue;
        const SalvageWreck& wreck = wrecks_[piece.wreckIndex];
        const bool hasScrap = !wreck.collected && wreck.scrapRemaining > 1e-4f;
        const bool hasPart = wreck.lootPartId != ItemId::None && !wreck.lootPartCollected;
        if (!hasScrap && !hasPart) continue;

        const Vector3 worldPos = pieceInteractPos(piece);
        // Horizontal + modest vertical distance check so towering mechs can
        // examine pieces lying at their feet comfortably.
        const float dx = worldPos.x - playerPos.x;
        const float dz = worldPos.z - playerPos.z;
        const float dy = (worldPos.y - playerPos.y) * 0.5f;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist > kExamineRange) continue;

        // Prefer pieces near the center of the player's view, while still
        // allowing close-by pieces at the player's feet to be examined easily.
        Vector3 toPiece = Vector3Subtract(worldPos, cameraPos);
        const float camDist = Vector3Length(toPiece);
        float alignPenalty = 0.0f;
        if (camDist > 1e-4f) {
            const float dot = Vector3DotProduct(Vector3Scale(toPiece, 1.0f / camDist), lookDir);
            alignPenalty = (1.0f - std::clamp(dot, -1.0f, 1.0f)) * 4.0f;
        }
        // Subtle priority bonus when pointing at the matching limb (arm/leg) for a part drop.
        float partBonus = 0.0f;
        if (hasPart) {
            if ((wreck.lootPartId == ItemId::PartArm || wreck.lootPartId == ItemId::PartArmT2 ||
                 wreck.lootPartId == ItemId::PartArmSR1 || wreck.lootPartId == ItemId::PartArmSR1T2) &&
                (piece.kind == PieceKind::ArmLeft || piece.kind == PieceKind::ArmRight)) {
                partBonus = -1.2f;
            } else if ((wreck.lootPartId == ItemId::PartLeg || wreck.lootPartId == ItemId::PartLegT2 ||
                        wreck.lootPartId == ItemId::PartLegSR1 || wreck.lootPartId == ItemId::PartLegSR1T2) &&
                       piece.kind == PieceKind::Legs) {
                partBonus = -1.2f;
            }
        }
        const float score = dist + alignPenalty + partBonus;
        if (score < bestScore) {
            bestScore = score;
            best = ExamineTarget{piece.wreckIndex, i, worldPos, piece.kind,
                                 wreck.itemId,
                                 hasPart ? wreck.lootPartId : ItemId::None,
                                 hasScrap ? wreck.scrapRemaining : 0.0f, dist};
        }
    }
    return best;
}

float SalvageSystem::examine(const ExamineTarget& target, Inventory& inventory,
                             std::string* messageOut) {
    if (target.wreckIndex >= wrecks_.size()) return 0.0f;
    SalvageWreck& wreck = wrecks_[target.wreckIndex];

    // 1. If this destroyed robot rolled an intact 10% lootable mech part, loot it first!
    if (wreck.lootPartId != ItemId::None && !wreck.lootPartCollected) {
        const ItemDef& partDef = Inventory::itemDef(wreck.lootPartId);
        if (!inventory.canFitItem(wreck.lootPartId)) {
            if (messageOut != nullptr) {
                *messageOut = TextFormat("NEED %d SLOTS & %.1ft FOR %s",
                                         partDef.slotCost, partDef.unitWeightTons,
                                         partDef.name);
            }
            return 0.0f;
        }
        const float addedPart = inventory.addItem(wreck.lootPartId, partDef.unitWeightTons);
        if (addedPart <= 1e-4f) return 0.0f;
        wreck.lootPartCollected = true;
        if (messageOut != nullptr) {
            *messageOut = TextFormat("LOOTED %s (%.1ft | %d SLOT%s)",
                                     partDef.name, addedPart, partDef.slotCost,
                                     partDef.slotCost == 1 ? "" : "S");
        }
        return addedPart;
    }

    if (wreck.collected || wreck.scrapRemaining <= 1e-4f) return 0.0f;

    const ItemDef& def = Inventory::itemDef(wreck.itemId);
    if (def.isWeapon) {
        if (inventory.usedSlotCount() >= Inventory::kSlotCount ||
            inventory.remainingCapacityTons() + 1e-4f < def.unitWeightTons) {
            if (messageOut != nullptr) {
                *messageOut = TextFormat("CARGO FULL (NEED 1 SLOT & %.1ft FOR %s)",
                                         def.unitWeightTons, def.shortLabel);
            }
            return 0.0f;
        }
        const float added = inventory.addItem(wreck.itemId, def.unitWeightTons);
        if (added <= 1e-4f) return 0.0f;
        wreck.scrapRemaining = 0.0f;
        wreck.collected = true;
        if (messageOut != nullptr) {
            *messageOut = TextFormat("+1 %s (%.1ft) - PRESS [U] TO EQUIP",
                                     def.shortLabel, added);
        }
        return added;
    }

    const float added = inventory.addItem(wreck.itemId, wreck.scrapRemaining);
    if (added <= 1e-4f) {
        if (messageOut != nullptr) {
            *messageOut = TextFormat("CARGO FULL (%.1f / %.1f TONS)",
                                     inventory.totalWeightTons(),
                                     Inventory::kMaxWeightTons);
        }
        return 0.0f;
    }

    wreck.scrapRemaining = std::max(0.0f, wreck.scrapRemaining - added);
    if (wreck.scrapRemaining <= 1e-3f) {
        wreck.scrapRemaining = 0.0f;
        wreck.collected = true;
    }
    if (messageOut != nullptr) {
        *messageOut = TextFormat("+%.1ft SCRAP METAL (%.1f / %.1ft)",
                                 added, inventory.totalWeightTons(),
                                 Inventory::kMaxWeightTons);
    }
    return added;
}

void SalvageSystem::draw(const geom::Frustum* frustum,
                         const Vector3* cameraPos) const {
    const float maxDistSq = LightingSystem::kFogEnd * LightingSystem::kFogEnd;
    for (const SalvagePiece& piece : pieces_) {
        if (piece.wreckIndex >= wrecks_.size()) continue;
        const SalvageWreck& wreck = wrecks_[piece.wreckIndex];

        if (piece.kind == PieceKind::ScrapMetal) {
            if (wreck.collected || wreck.scrapRemaining <= 1e-4f) continue;
            if (cameraPos != nullptr &&
                Vector3DistanceSqr(*cameraPos, piece.position) > maxDistSq) {
                continue;
            }
            if (frustum != nullptr && !frustum->intersectsSphere(piece.position, 1.8f)) {
                continue;
            }
            ensureScrapMesh();
            Matrix xf = MatrixRotateXYZ(piece.rotation);
            xf = MatrixMultiply(xf, MatrixTranslate(piece.position.x, piece.position.y,
                                                    piece.position.z));
            DrawMesh(scrapMesh_, scrapMaterial_, xf);
            continue;
        }

        if (piece.kind == PieceKind::DroppedRifle) {
            if (wreck.collected || wreck.scrapRemaining <= 1e-4f) continue;
            if (cameraPos != nullptr &&
                Vector3DistanceSqr(*cameraPos, piece.position) > maxDistSq) {
                continue;
            }
            if (frustum != nullptr && !frustum->intersectsSphere(piece.position, 2.4f)) {
                continue;
            }
            ensureRifleMesh();
            Matrix xf = MatrixRotateXYZ(piece.rotation);
            xf = MatrixMultiply(xf, MatrixTranslate(piece.position.x, piece.position.y,
                                                    piece.position.z));
            DrawMesh(rifleMesh_, rifleMaterial_, xf);
            continue;
        }

        if (piece.kind == PieceKind::EjectedReactor) {
            if (wreck.reactorType == ReactorChargeType::None) continue;
            if (cameraPos != nullptr &&
                Vector3DistanceSqr(*cameraPos, piece.position) > maxDistSq) {
                continue;
            }
            if (frustum != nullptr && !frustum->intersectsSphere(piece.position, 2.8f)) {
                continue;
            }
            ensureReactorMeshes();
            const float s = std::clamp(piece.glowScale > 0.1f ? (piece.glowScale * 0.72f)
                                                               : (piece.restRadius / 0.42f),
                                       0.95f, 1.55f);
            Matrix baseXf = MatrixRotateXYZ(piece.rotation);
            baseXf = MatrixMultiply(baseXf, MatrixTranslate(piece.position.x, piece.position.y,
                                                            piece.position.z));
            // Open-cage armored reactor containment rings & slender corner struts so the
            // vivid glowing reactor core is brightly visible from every angle.
            for (const float capY : {-0.46f * s, 0.46f * s}) {
                Matrix capXf = MatrixMultiply(
                    MatrixScale(0.64f * s, 0.10f * s, 0.64f * s),
                    MatrixTranslate(0.0f, capY, 0.0f));
                DrawMesh(reactorCavityMesh_, reactorShardMat_, MatrixMultiply(capXf, baseXf));
            }
            for (const float sx : {-0.34f * s, 0.34f * s}) {
                for (const float sz : {-0.34f * s, 0.34f * s}) {
                    Matrix ribXf = MatrixMultiply(
                        MatrixScale(0.07f * s, 0.88f * s, 0.07f * s),
                        MatrixTranslate(sx, 0.0f, sz));
                    DrawMesh(reactorCavityMesh_, reactorCavityMat_, MatrixMultiply(ribXf, baseXf));
                }
            }
            // Prominent glowing green / orange / red reactor core filling the open cage.
            reactorCoreMat_.maps[MATERIAL_MAP_DIFFUSE].color =
                reactorCoreColor(wreck.reactorType, wreck.reactorConsumed);
            Matrix coreXf = MatrixScale(0.42f * s, 0.40f * s, 0.42f * s);
            DrawMesh(reactorCoreMesh_, reactorCoreMat_, MatrixMultiply(coreXf, baseXf));
            continue;
        }

        const AIRobot* owner = wreck.owner;
        if (owner == nullptr) continue;

        const Vector3 center = pieceInteractPos(piece);
        // Fog/distance cull dead robot wreckage so off-district corpses cost 0 draw calls.
        if (cameraPos != nullptr &&
            Vector3DistanceSqr(*cameraPos, center) > maxDistSq) {
            continue;
        }
        const float boundR = piece.kind == PieceKind::FallenBody
                                 ? owner->build().topHeight
                                 : owner->build().legHeight * 1.4f;
        if (frustum != nullptr && !frustum->intersectsSphere(center, boundR)) continue;

        switch (piece.kind) {
            case PieceKind::FallenBody:
                owner->rig.drawFallenBody(piece.position, piece.yaw, piece.fallPitch,
                                          /*omitHead=*/true);
                // Cracked-open torso hole revealing the glowing green/orange/red reactor!
                if (wreck.reactorType != ReactorChargeType::None &&
                    std::fabs(piece.fallPitch) >= 0.45f) {
                    ensureReactorMeshes();
                    const RobotBuild& b = owner->build();
                    const float lift =
                        b.torsoTopDepth * 0.56f * std::fabs(std::sin(piece.fallPitch));
                    const float skySign = (piece.fallPitch >= 0.0f) ? -1.0f : 1.0f;
                    Matrix bodyXf = MatrixRotateX(piece.fallPitch);
                    bodyXf = MatrixMultiply(bodyXf, MatrixRotateY(piece.yaw));
                    bodyXf = MatrixMultiply(
                        bodyXf, MatrixTranslate(piece.position.x, piece.position.y + lift,
                                                piece.position.z));

                    const float holeW = b.torsoTopWidth * 0.58f;
                    const float holeH = b.torsoTopHeight * 0.68f;
                    const float surfZ = skySign * (b.torsoTopDepth * 0.49f);
                    // 1. Dark recessed armor hole cracked into the torso casing.
                    Matrix cavXf = MatrixMultiply(
                        MatrixScale(holeW, holeH, b.torsoTopDepth * 0.16f),
                        MatrixTranslate(0.0f, b.torsoTopY * 0.94f, surfZ));
                    DrawMesh(reactorCavityMesh_, reactorCavityMat_,
                             MatrixMultiply(cavXf, bodyXf));

                    // 2. 4 jagged sheared steel armor plates peeled outward around the hole.
                    const float petalZ = surfZ + skySign * (b.torsoTopDepth * 0.11f);
                    struct Petal { float ox; float oy; float sx; float sy; float rx; float ry; };
                    const Petal petals[4] = {
                        {-holeW * 0.54f, 0.0f, holeW * 0.24f, holeH * 0.85f, 0.0f,  skySign * 0.52f},
                        { holeW * 0.54f, 0.0f, holeW * 0.24f, holeH * 0.85f, 0.0f, -skySign * 0.52f},
                        {0.0f,  holeH * 0.52f, holeW * 0.88f, holeH * 0.24f, -skySign * 0.48f, 0.0f},
                        {0.0f, -holeH * 0.52f, holeW * 0.88f, holeH * 0.24f,  skySign * 0.48f, 0.0f},
                    };
                    for (const Petal& pt : petals) {
                        Matrix pXf = MatrixScale(pt.sx, pt.sy, b.torsoTopDepth * 0.08f);
                        pXf = MatrixMultiply(pXf, MatrixRotateXYZ(Vector3{pt.rx, pt.ry, 0.0f}));
                        pXf = MatrixMultiply(
                            pXf, MatrixTranslate(pt.ox, b.torsoTopY * 0.94f + pt.oy, petalZ));
                        DrawMesh(reactorCavityMesh_, reactorShardMat_,
                                 MatrixMultiply(pXf, bodyXf));
                    }

                    // 3. Exposed glowing reactor core seated inside the cracked cavity.
                    const float coreR = std::min(holeW, holeH) * 0.36f;
                    reactorCoreMat_.maps[MATERIAL_MAP_DIFFUSE].color =
                        reactorCoreColor(wreck.reactorType, wreck.reactorConsumed);
                    Matrix coreXf = MatrixMultiply(
                        MatrixScale(coreR, coreR, coreR * 0.85f),
                        MatrixTranslate(0.0f, b.torsoTopY * 0.94f,
                                        surfZ + skySign * (coreR * 0.28f)));
                    DrawMesh(reactorCoreMesh_, reactorCoreMat_,
                             MatrixMultiply(coreXf, bodyXf));
                }
                break;
            case PieceKind::Legs:
                owner->rig.drawDetachedLegs(piece.position, piece.yaw, piece.fallPitch);
                break;
            case PieceKind::ArmLeft:
                owner->rig.drawDetachedArm(piece.position, piece.rotation, true);
                break;
            case PieceKind::ArmRight:
                owner->rig.drawDetachedArm(piece.position, piece.rotation, false);
                break;
            case PieceKind::ScrapMetal:
            case PieceKind::DroppedRifle:
            case PieceKind::EjectedReactor:
                break;
        }
    }
}

void SalvageSystem::clear() {
    wrecks_.clear();
    pieces_.clear();
    flashes_.clear();
    hasUnsettledPieces_ = false;
    activeReactorCount_ = 0;
}

void SalvageSystem::restoreState(std::vector<SalvageWreck> wrecks,
                                 std::vector<SalvagePiece> pieces) {
    wrecks_ = std::move(wrecks);
    pieces_ = std::move(pieces);
    flashes_.clear();
    hasUnsettledPieces_ = false;
    for (const SalvagePiece& p : pieces_) {
        if (p.kind == PieceKind::DroppedRifle && p.wreckIndex < wrecks_.size()) {
            wrecks_[p.wreckIndex].itemId = ItemId::LaserRifle;
        }
        if (!p.settled) {
            hasUnsettledPieces_ = true;
        }
    }
    recountActiveReactors();
}

void SalvageSystem::drawEffects(const Vector3& cameraPos, float timeSec,
                                const geom::Frustum* frustum) const {
    if (flashes_.empty() && pieces_.empty()) return;

    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();

    // 1. Torso explosion expanding fireballs.
    for (const ExplosionFlash& flash : flashes_) {
        if (frustum != nullptr && !frustum->intersectsSphere(flash.position, flash.maxRadius + 1.0f)) {
            continue;
        }
        const float t = std::clamp(flash.age / flash.duration, 0.0f, 1.0f);
        const float r = flash.maxRadius * (0.25f + 0.75f * std::sqrt(t));
        const unsigned char alpha =
            static_cast<unsigned char>(210.0f * (1.0f - t) * (1.0f - t));
        DrawSphere(flash.position, r, Color{255, 120, 35, alpha});
        DrawSphere(flash.position, r * 0.55f, Color{255, 235, 160, alpha});
    }

    // 2. Glowing exposed reactors (cracked open inside head-killed fallen torsos
    //    AND ejected reactor pickups flung out of torso-destroyed robots),
    //    colored Green = lasers, Orange = rockets, Red = missiles!
    const float pulse = 0.65f + 0.35f * std::sin(timeSec * 4.5f);
    const float fastPulse = 0.72f + 0.28f * std::sin(timeSec * 8.2f);
    for (const SalvagePiece& piece : pieces_) {
        const bool isBodyReactor = (piece.kind == PieceKind::FallenBody);
        const bool isEjectedReactor = (piece.kind == PieceKind::EjectedReactor);
        if ((!isBodyReactor && !isEjectedReactor) || piece.wreckIndex >= wrecks_.size()) continue;
        const SalvageWreck& wreck = wrecks_[piece.wreckIndex];
        if (wreck.reactorType == ReactorChargeType::None || wreck.reactorConsumed) continue;
        if (isBodyReactor && std::fabs(piece.fallPitch) < 0.45f) continue;

        if (Vector3DistanceSqr(cameraPos, piece.position) > 118.0f * 118.0f) continue;
        const Vector3 rPos = reactorWorldPos(piece);
        if (Vector3DistanceSqr(cameraPos, rPos) > 110.0f * 110.0f) continue;
        if (frustum != nullptr && !frustum->intersectsSphere(rPos, 3.0f)) continue;

        const float scale =
            (piece.glowScale > 0.1f)
                ? piece.glowScale
                : ((wreck.owner != nullptr)
                       ? std::clamp(wreck.owner->build().torsoTopWidth, 1.0f, 1.65f)
                       : 1.25f);
        const Color c = reactorCoreColor(wreck.reactorType, false);
        const Vector3 glowCenter{rPos.x, rPos.y + 0.06f * scale, rPos.z};
        // Identical vivid plasma aura for BOTH head-destroyed cracked-torso reactors
        // and torso-ejected ground reactors (wraps cleanly outside the solid core so
        // it is unmistakable in night streets & the dark basement without flooding screen).
        DrawSphere(glowCenter, 0.24f * scale * fastPulse, Color{255, 255, 255, 200});
        DrawSphere(glowCenter, 0.48f * scale * pulse, Fade(c, 0.58f));
        DrawSphere(glowCenter, 0.76f * scale * (0.88f + 0.12f * pulse), Fade(c, 0.24f));
        const float ringPhase = std::fmod(timeSec * 0.85f, 1.0f);
        const float ringY = rPos.y + 0.12f + ringPhase * 0.62f * scale;
        const float ringAlpha = (1.0f - ringPhase) * 0.55f;
        DrawCylinderWires(Vector3{rPos.x, ringY, rPos.z}, 0.44f * scale, 0.44f * scale,
                          0.04f, 12, Fade(c, ringAlpha));

        // While the torso-ejected reactor is flying through the air, render a bright
        // trailing energy streak behind its velocity vector so the ejection arc is
        // immediately readable right out of the exploding torso!
        if (isEjectedReactor && !piece.settled && Vector3LengthSqr(piece.velocity) > 2.0f) {
            const Vector3 backDir = Vector3Normalize(Vector3Negate(piece.velocity));
            for (int t = 1; t <= 5; ++t) {
                const float frac = static_cast<float>(t) / 5.0f;
                const Vector3 tp = Vector3Add(rPos, Vector3Scale(backDir, frac * 2.8f));
                const float tr = (0.34f - 0.05f * static_cast<float>(t)) * scale;
                DrawSphere(tp, std::max(0.08f, tr), Fade(c, 0.52f * (1.0f - frac * 0.75f)));
            }
        }
    }

    // 3. Subtle pulsing salvage beacon above uncollected wreckage pieces nearby
    //    so flung arms, fallen bodies, and 10% intact mech parts stay readable.
    for (const SalvagePiece& piece : pieces_) {
        if (piece.kind == PieceKind::EjectedReactor) continue;
        if (piece.wreckIndex >= wrecks_.size()) continue;
        const SalvageWreck& wreck = wrecks_[piece.wreckIndex];
        const bool hasPart = wreck.lootPartId != ItemId::None && !wreck.lootPartCollected;
        const bool hasScrap = !wreck.collected && wreck.scrapRemaining > 1e-4f;
        if (!hasPart && !hasScrap) continue;

        if (Vector3DistanceSqr(cameraPos, piece.position) > 44.0f * 44.0f) continue;
        const Vector3 pos = pieceInteractPos(piece);
        if (Vector3DistanceSqr(cameraPos, pos) > 36.0f * 36.0f) continue;
        if (frustum != nullptr && !frustum->intersectsSphere(pos, 2.0f)) continue;

        const Vector3 beaconPos{pos.x, pos.y + 0.72f + 0.14f * pulse, pos.z};
        const unsigned char a = static_cast<unsigned char>(155.0f * pulse);
        Color col = wreck.deathCause == RobotDeathCause::HeadDestroyed
                        ? Color{120, 235, 255, a}
                        : Color{245, 178, 76, a};
        if (hasPart) {
            col = Color{84, 255, 188, static_cast<unsigned char>(220.0f * pulse)};
        } else if (piece.kind == PieceKind::DroppedRifle) {
            col = Color{90, 245, 255, static_cast<unsigned char>(215.0f * pulse)};
        }
        DrawCube(beaconPos, 0.26f, 0.26f, 0.26f, col);
        DrawSphere(beaconPos, 0.34f * pulse, Fade(col, 0.45f));
    }

    rlEnableDepthMask();
    EndBlendMode();
}
