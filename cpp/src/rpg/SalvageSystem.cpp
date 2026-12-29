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
    if (pos.y >= -0.45f && !arena->inBasementRampOpening(pos.x, pos.z, 0.35f)) {
        const float hill = arena->hillGroundHeight(pos);
        if (hill > 1e-4f) y = std::max(y, hill);
    }
    return y;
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
}

void SalvageSystem::setShader(const Shader& shader) {
    shader_ = shader;
    if (scrapMeshReady_ && shader_.id != 0) {
        scrapMaterial_.shader = shader_;
    }
    if (rifleMeshReady_ && shader_.id != 0) {
        rifleMaterial_.shader = shader_;
    }
}

void SalvageSystem::setMetalTexture(const Texture2D& texture) {
    metalTexture_ = texture;
    if (scrapMeshReady_ && metalTexture_.id != 0) {
        scrapMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = metalTexture_;
    }
    if (rifleMeshReady_ && metalTexture_.id != 0) {
        rifleMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = metalTexture_;
    }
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
    if (metalTexture_.id != 0) {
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
        case PieceKind::ScrapMetal:   return "SCRAP METAL";
        case PieceKind::DroppedRifle: return "LASER RIFLE";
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

    // 3. Medium (Heavy), Large, and Titan mechs fling a Laser Rifle outward
    //    when their torso explodes so the player can pick it up with [E].
    if (b.robotClass == RobotClass::Heavy || b.robotClass == RobotClass::Large ||
        b.robotClass == RobotClass::Titan) {
        const size_t rifleWreckIdx = wrecks_.size();
        SalvageWreck rifleWreck;
        rifleWreck.owner = nullptr;
        rifleWreck.deathCause = cause;
        rifleWreck.itemId = ItemId::LaserRifle;
        rifleWreck.scrapRemaining = Inventory::itemDef(ItemId::LaserRifle).unitWeightTons;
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

        // Flung arms: ballistic arc, tumble spin, ground bounce, and slide settle.
        p.velocity.y -= kGravity * dt;
        p.position = Vector3Add(p.position, Vector3Scale(p.velocity, dt));
        p.rotation = Vector3Add(p.rotation, Vector3Scale(p.spin, dt));

        // Clamp inside arena walls if present.
        if (arena != nullptr) {
            const float limit = arena->size() * 0.5f - Arena::kWallThickness - p.restRadius;
            if (p.position.x < -limit) { p.position.x = -limit; p.velocity.x *= -0.4f; }
            if (p.position.x >  limit) { p.position.x =  limit; p.velocity.x *= -0.4f; }
            if (p.position.z < -limit) { p.position.z = -limit; p.velocity.z *= -0.4f; }
            if (p.position.z >  limit) { p.position.z =  limit; p.velocity.z *= -0.4f; }
        }

        const float floorY = surfaceFloorAt(p.position, arena);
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
        if (piece.wreckIndex >= wrecks_.size()) continue;
        const SalvageWreck& wreck = wrecks_[piece.wreckIndex];
        if (wreck.collected || wreck.scrapRemaining <= 1e-4f) continue;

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
        const float score = dist + alignPenalty;
        if (score < bestScore) {
            bestScore = score;
            best = ExamineTarget{piece.wreckIndex, i, worldPos, piece.kind,
                                 wreck.itemId, wreck.scrapRemaining, dist};
        }
    }
    return best;
}

float SalvageSystem::examine(const ExamineTarget& target, Inventory& inventory,
                             std::string* messageOut) {
    if (target.wreckIndex >= wrecks_.size()) return 0.0f;
    SalvageWreck& wreck = wrecks_[target.wreckIndex];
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
                break;
        }
    }
}

void SalvageSystem::clear() {
    wrecks_.clear();
    pieces_.clear();
    flashes_.clear();
    hasUnsettledPieces_ = false;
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
}

void SalvageSystem::drawEffects(const Vector3& playerPos, float timeSec) const {
    if (flashes_.empty() && pieces_.empty()) return;

    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();

    // 1. Torso explosion expanding fireballs.
    for (const ExplosionFlash& flash : flashes_) {
        const float t = std::clamp(flash.age / flash.duration, 0.0f, 1.0f);
        const float r = flash.maxRadius * (0.25f + 0.75f * std::sqrt(t));
        const unsigned char alpha =
            static_cast<unsigned char>(210.0f * (1.0f - t) * (1.0f - t));
        DrawSphere(flash.position, r, Color{255, 120, 35, alpha});
        DrawSphere(flash.position, r * 0.55f, Color{255, 235, 160, alpha});
    }

    // 2. Subtle pulsing salvage beacon above uncollected wreckage pieces nearby
    //    so flung arms and fallen bodies stay readable in the dark city.
    const float pulse = 0.65f + 0.35f * std::sin(timeSec * 4.5f);
    for (const SalvagePiece& piece : pieces_) {
        if (piece.wreckIndex >= wrecks_.size()) continue;
        const SalvageWreck& wreck = wrecks_[piece.wreckIndex];
        if (wreck.collected || wreck.scrapRemaining <= 1e-4f) continue;

        const Vector3 pos = pieceInteractPos(piece);
        if (Vector3DistanceSqr(playerPos, pos) > 36.0f * 36.0f) continue;

        const Vector3 beaconPos{pos.x, pos.y + 0.72f + 0.14f * pulse, pos.z};
        const unsigned char a = static_cast<unsigned char>(155.0f * pulse);
        Color col = wreck.deathCause == RobotDeathCause::HeadDestroyed
                        ? Color{120, 235, 255, a}
                        : Color{245, 178, 76, a};
        if (piece.kind == PieceKind::DroppedRifle) {
            col = Color{90, 245, 255, static_cast<unsigned char>(215.0f * pulse)};
        }
        DrawCube(beaconPos, 0.26f, 0.26f, 0.26f, col);
        DrawSphere(beaconPos, 0.34f * pulse, Fade(col, 0.45f));
    }

    rlEnableDepthMask();
    EndBlendMode();
}
