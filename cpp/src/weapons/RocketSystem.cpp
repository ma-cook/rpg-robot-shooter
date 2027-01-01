#include "weapons/RocketSystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "audio/SoundSystem.hpp"
#include "math/Geom.hpp"
#include "rlgl.h"
#include "world/Arena.hpp"
#include "world/BuildingFactory.hpp"
#include "world/DebrisSystem.hpp"

namespace {
constexpr Color kRocketBodyColor = ColorHex(0x4a4f58);
constexpr Color kExhaustColor = ColorHex(0xffa040);
constexpr Color kBurstColor = ColorHex(0xff8030);
constexpr unsigned char kBurstAlpha = 200;

/**
 * Build a sharp, slanted hard-surface finned missile mesh oriented along +Y
 * (nose tip at +0.58, rear exhaust nozzle at -0.52): 6-sided razor nosecone,
 * faceted hexagonal fuselage, 4 swept delta tail fins, and 4 forward canards.
 */
Mesh makeSharpRocketMesh() {
    std::vector<float> pos;
    std::vector<float> nrm;
    std::vector<float> uv;

    const auto addTri = [&](const Vector3& a, const Vector3& b, const Vector3& c) {
        const Vector3 e1 = Vector3Subtract(b, a);
        const Vector3 e2 = Vector3Subtract(c, a);
        Vector3 n = Vector3CrossProduct(e1, e2);
        const float len = Vector3Length(n);
        if (len < 1e-7f) return;
        n = Vector3Scale(n, 1.0f / len);
        for (const Vector3& v : {a, b, c}) {
            pos.push_back(v.x);
            pos.push_back(v.y);
            pos.push_back(v.z);
            nrm.push_back(n.x);
            nrm.push_back(n.y);
            nrm.push_back(n.z);
            const float uCoord = (std::atan2(v.z, v.x) / (2.0f * PI)) + 0.5f;
            const float vCoord = std::clamp((v.y + 0.55f) / 1.15f, 0.0f, 1.0f);
            uv.push_back(uCoord);
            uv.push_back(vCoord);
        }
    };
    const auto addQuad = [&](const Vector3& a, const Vector3& b,
                             const Vector3& c, const Vector3& d) {
        addTri(a, b, c);
        addTri(a, c, d);
    };

    // 6-sided faceted rocket fuselage rings from rear nozzle to razor nose tip.
    struct Ring { float y; float r; };
    static constexpr Ring kRings[] = {
        {-0.52f, 0.72f},  // rear exhaust nozzle lip
        {-0.36f, 1.02f},  // tail skirt flare
        { 0.14f, 1.00f},  // forward body shoulder
        { 0.24f, 0.86f},  // seeker collar step
        { 0.58f, 0.05f},  // razor-pointed warhead tip
    };
    constexpr int kSides = 6;
    constexpr int kRingCount = static_cast<int>(sizeof(kRings) / sizeof(kRings[0]));
    Vector3 rings[kRingCount][kSides];
    for (int r = 0; r < kRingCount; ++r) {
        for (int s = 0; s < kSides; ++s) {
            const float a = (2.0f * PI * static_cast<float>(s)) / static_cast<float>(kSides);
            rings[r][s] = Vector3{std::cos(a) * kRings[r].r, kRings[r].y,
                                  std::sin(a) * kRings[r].r};
        }
    }
    for (int r = 0; r + 1 < kRingCount; ++r) {
        for (int s = 0; s < kSides; ++s) {
            const int sn = (s + 1) % kSides;
            addQuad(rings[r][sn], rings[r][s], rings[r + 1][s], rings[r + 1][sn]);
        }
    }
    // Cap nose tip & rear nozzle cleanly.
    const Vector3 noseTip{0.0f, 0.60f, 0.0f};
    const Vector3 tailCenter{0.0f, -0.52f, 0.0f};
    for (int s = 0; s < kSides; ++s) {
        const int sn = (s + 1) % kSides;
        addTri(rings[kRingCount - 1][sn], rings[kRingCount - 1][s], noseTip);
        addTri(rings[0][s], rings[0][sn], tailCenter);
    }

    // Add 4 swept sharp delta tail fins + 4 smaller forward canard fins!
    const auto addSweptFin = [&](float angle, float yLead, float yTrail,
                                 float rootR, float tipR, float tipBackY, float halfT) {
        const float ca = std::cos(angle);
        const float sa = std::sin(angle);
        const float tx = -sa * halfT;
        const float tz = ca * halfT;
        const Vector3 rL{ca * rootR, yLead, sa * rootR};
        const Vector3 rT{ca * rootR, yTrail, sa * rootR};
        const Vector3 oT{ca * tipR, tipBackY, sa * tipR};
        const Vector3 oM{ca * tipR, tipBackY + (yLead - yTrail) * 0.36f, sa * tipR};
        const Vector3 offP{tx, 0.0f, tz};
        const Vector3 offN{-tx, 0.0f, -tz};
        // Both sides + sharp leading/trailing edges
        addQuad(Vector3Add(rT, offP), Vector3Add(oT, offP),
                Vector3Add(oM, offP), Vector3Add(rL, offP));
        addQuad(Vector3Add(rL, offN), Vector3Add(oM, offN),
                Vector3Add(oT, offN), Vector3Add(rT, offN));
        addQuad(Vector3Add(rL, offP), Vector3Add(oM, offP),
                Vector3Add(oM, offN), Vector3Add(rL, offN));
        addQuad(Vector3Add(oM, offP), Vector3Add(oT, offP),
                Vector3Add(oT, offN), Vector3Add(oM, offN));
        addQuad(Vector3Add(oT, offP), Vector3Add(rT, offP),
                Vector3Add(rT, offN), Vector3Add(oT, offN));
    };
    for (int f = 0; f < 4; ++f) {
        const float ang = static_cast<float>(f) * (PI * 0.5f) + PI * 0.25f;
        // Large swept rear delta stabilizer fins
        addSweptFin(ang, -0.10f, -0.44f, 0.85f, 2.25f, -0.50f, 0.09f);
        // Smaller sharp forward guidance canard blades
        addSweptFin(ang, 0.24f, 0.08f, 0.80f, 1.48f, 0.04f, 0.07f);
    }

    Mesh mesh{};
    const int vCount = static_cast<int>(pos.size() / 3);
    mesh.vertexCount = vCount;
    mesh.triangleCount = vCount / 3;
    mesh.vertices = static_cast<float*>(RL_MALLOC(pos.size() * sizeof(float)));
    mesh.normals = static_cast<float*>(RL_MALLOC(nrm.size() * sizeof(float)));
    mesh.texcoords = static_cast<float*>(RL_MALLOC(uv.size() * sizeof(float)));
    std::memcpy(mesh.vertices, pos.data(), pos.size() * sizeof(float));
    std::memcpy(mesh.normals, nrm.data(), nrm.size() * sizeof(float));
    std::memcpy(mesh.texcoords, uv.data(), uv.size() * sizeof(float));
    UploadMesh(&mesh, false);
    return mesh;
}
}  // namespace

RocketSystem::RocketSystem(DamageSystem& damageSystem, const Arena* arena,
                             DebrisSystem* debris, LightingSystem* lighting)
    : damageSystem_(damageSystem), arena_(arena), debris_(debris),
      lighting_(lighting) {
    bodyMesh_ = makeSharpRocketMesh();
    sphereMesh_ = GenMeshSphere(1.0f, 8, 6);
    bodyMaterial_ = LoadMaterialDefault();
    bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = kRocketBodyColor;
    burstMaterial_ = LoadMaterialDefault();
}

RocketSystem::~RocketSystem() {
    UnloadMesh(bodyMesh_);
    UnloadMesh(sphereMesh_);
    bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id = rlGetTextureIdDefault();
    UnloadMaterial(bodyMaterial_);
    UnloadMaterial(burstMaterial_);
}

void RocketSystem::setWeaponTexture(const Texture2D& texture) {
    if (texture.id == 0) return;
    bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = texture;
    bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = ColorHex(0x8fa2b8);
}

bool RocketSystem::fire(const Vector3& origin, const Vector3& direction,
                        Damageable* source, bool upgradedMk2,
                        float extraDamageMult, int powerChargeTier, bool tier2) {
    if (cooldownTimer_ > 0.0f) return false;
    rocketPodMk2_ = upgradedMk2;
    rocketPodTier2_ = (!upgradedMk2 && tier2);
    cooldownTimer_ = activeCooldown();
    Rocket rocket;
    rocket.position = origin;
    Vector3 dir = direction;
    if (Vector3LengthSqr(dir) < 1e-8f) {
        dir = Vector3{0.0f, 0.0f, 1.0f};
    } else {
        dir = Vector3Normalize(dir);
    }
    const float mult = playerDamageMult_ * std::max(0.1f, extraDamageMult);
    rocket.velocity = Vector3Scale(dir, kCruiseSpeed);
    rocket.source = source;
    rocket.directDamage =
        (upgradedMk2 ? kMk2DirectDamage : (tier2 ? kT2DirectDamage : kDirectDamage)) * mult;
    rocket.splashDamage =
        (upgradedMk2 ? kMk2SplashDamage : (tier2 ? kT2SplashDamage : kSplashDamage)) * mult;
    rocket.cruiseDistance =
        upgradedMk2 ? kMk2CruiseDistance : (tier2 ? kT2CruiseDistance : kCruiseDistance);
    rocket.powerChargeTier = powerChargeTier;
    rockets_.push_back(rocket);
    return true;
}

bool RocketSystem::fireIndependent(const Vector3& origin, const Vector3& direction,
                                   Damageable* source, float damageMult,
                                   int powerChargeTier, bool tier2) {
    Rocket rocket;
    rocket.position = origin;
    Vector3 dir = direction;
    if (Vector3LengthSqr(dir) < 1e-8f) {
        dir = Vector3{0.0f, 0.0f, 1.0f};
    } else {
        dir = Vector3Normalize(dir);
    }
    const float mult = std::max(0.1f, damageMult);
    rocket.velocity = Vector3Scale(dir, kCruiseSpeed);
    rocket.source = source;
    rocket.directDamage = (tier2 ? kT2DirectDamage : kDirectDamage) * mult;
    rocket.splashDamage = (tier2 ? kT2SplashDamage : kSplashDamage) * mult;
    rocket.cruiseDistance = tier2 ? kT2CruiseDistance : kCruiseDistance;
    rocket.powerChargeTier = powerChargeTier;
    rockets_.push_back(rocket);
    return true;
}

Vector3 RocketSystem::computeArtilleryVelocity(const Vector3& origin,
                                               const Vector3& target,
                                               float* pitchOut) {
    Vector3 horiz{target.x - origin.x, 0.0f, target.z - origin.z};
    float dist = Vector3Length(horiz);
    if (dist < 1.0f) {
        horiz = Vector3{0.0f, 0.0f, 1.0f};
        dist = 1.0f;
    } else {
        horiz = Vector3Scale(horiz, 1.0f / dist);
    }
    const float clampedDist = std::min(dist, kArtilleryMaxRange);
    // Smooth parabolic flight time yielding a dramatic high arc from 25u..500u
    // (~1.7s at 40u, ~4.6s at 300u, ~6.0s at 500u with ~45 deg launch angle).
    const float flightTime = std::clamp(std::sqrt(clampedDist * 0.072f), 0.85f, 6.2f);
    const float vx = horiz.x * (clampedDist / flightTime);
    const float vz = horiz.z * (clampedDist / flightTime);
    const float dy = target.y - origin.y;
    const float vy = (dy + 0.5f * kArtilleryGravity * flightTime * flightTime) / flightTime;
    if (pitchOut != nullptr) {
        const float vh = std::hypot(vx, vz);
        *pitchOut = std::clamp(std::atan2(vy, std::max(1e-4f, vh)), 0.12f, 1.25f);
    }
    return Vector3{vx, vy, vz};
}

bool RocketSystem::fireArtilleryShell(const Vector3& origin,
                                      const Vector3& launchVelocity,
                                      Damageable* source, float damageMult,
                                      int powerChargeTier) {
    if (Vector3LengthSqr(launchVelocity) < 1.0f) return false;
    const float mult = std::max(0.1f, damageMult);
    Rocket shell;
    shell.position = origin;
    shell.velocity = launchVelocity;
    shell.source = source;
    shell.directDamage = kArtilleryDirectDamage * mult;
    shell.splashDamage = kArtillerySplashDamage * mult;
    shell.splashRadius = kArtillerySplashRadius;
    shell.gravity = kArtilleryGravity;
    shell.isArtillery = true;
    shell.powerChargeTier = powerChargeTier;
    rockets_.push_back(shell);
    return true;
}

bool RocketSystem::fireMissileSalvo(const Vector3 origins[3],
                                    const Vector3& launchDirection,
                                    Damageable* source,
                                    const Damageable* homingTarget,
                                    const Vector3& initialTargetPos,
                                    float targetAimHeight,
                                    bool isPlayer,
                                    float extraDamageMult,
                                    int powerChargeTier,
                                    bool tier2) {
    if (isPlayer) {
        if (missileCooldownTimer_ > 0.0f) return false;
        missilePodTier2_ = tier2;
        missileCooldownTimer_ = activeMissileCooldown();
    }

    Vector3 dir = launchDirection;
    if (Vector3LengthSqr(dir) < 1e-8f) {
        dir = Vector3{0.0f, 0.0f, 1.0f};
    } else {
        dir = Vector3Normalize(dir);
    }

    // Build orthonormal basis around launchDirection for subtle 3-tube fan spread.
    const Vector3 worldUp =
        std::fabs(dir.y) > 0.94f ? Vector3{0.0f, 0.0f, 1.0f} : Vector3{0.0f, 1.0f, 0.0f};
    const Vector3 right = Vector3Normalize(Vector3CrossProduct(worldUp, dir));
    const Vector3 up = Vector3Normalize(Vector3CrossProduct(dir, right));

    // Upward launch pitch extends the initial climb phase so lofted salvos
    // rise cleanly over intervening buildings before arcing down onto the target.
    const float upPitch = std::asin(std::clamp(dir.y, -1.0f, 1.0f));
    const float climbSec =
        upPitch > 0.10f ? std::clamp(0.16f + upPitch * 0.72f, 0.16f, 0.95f) : 0.12f;

    const Vector2 fan[kMissileSalvoCount] = {
        {-0.048f, -0.022f},  // tube 0: slight left-lower fan
        { 0.0f,    0.042f},  // tube 1: slight upper fan
        { 0.048f, -0.022f},  // tube 2: slight right-lower fan
    };
    const float dmgMult = (isPlayer ? playerDamageMult_ : 1.0f) * std::max(0.1f, extraDamageMult);

    for (int t = 0; t < kMissileSalvoCount; ++t) {
        Vector3 tubeDir = Vector3Add(
            dir, Vector3Add(Vector3Scale(right, fan[t].x), Vector3Scale(up, fan[t].y)));
        tubeDir = Vector3Normalize(tubeDir);

        Rocket m;
        m.position = origins[t];
        m.velocity = Vector3Scale(tubeDir, kMissileSpeed);
        m.launchDelay = static_cast<float>(t) * kMissileSalvoStagger;
        m.source = source;
        m.directDamage = (tier2 ? kMissileT2DirectDamage : kMissileDirectDamage) * dmgMult;
        m.splashDamage = (tier2 ? kMissileT2SplashDamage : kMissileSplashDamage) * dmgMult;
        m.splashRadius = kMissileSplashRadius;
        m.gravity = 0.0f;
        m.isHomingMissile = true;
        m.homingTarget = homingTarget;
        m.lastTargetPos = initialTargetPos;
        m.targetAimHeight = targetAimHeight;
        m.climbDuration = climbSec;
        m.maxRange = tier2 ? kMissileT2MaxRange : kMissileMaxRange;
        m.speed = kMissileSpeed;
        m.launchedSound = (t == 0);  // tube 0 sound played by caller; tubes 1 & 2 on release
        m.powerChargeTier = powerChargeTier;
        rockets_.push_back(m);
    }
    return true;
}

int RocketSystem::homingMissileCount() const {
    int count = 0;
    for (const Rocket& r : rockets_) {
        if (r.isHomingMissile) ++count;
    }
    return count;
}

RocketSystem::RocketState RocketSystem::rocketState(int index) const {
    RocketState state;
    if (index < 0 || index >= static_cast<int>(rockets_.size())) return state;
    const Rocket& rocket = rockets_[static_cast<size_t>(index)];
    state.position = rocket.position;
    state.velocity = rocket.velocity;
    state.traveled = rocket.traveled;
    state.isHomingMissile = rocket.isHomingMissile;
    state.powerChargeTier = rocket.powerChargeTier;
    return state;
}

void RocketSystem::integrate(Rocket& rocket, float dt) {
    const Vector3 prev = rocket.position;
    const Vector3 delta = Vector3Scale(rocket.velocity, dt);
    const Vector3 next = Vector3Add(prev, delta);
    const float segLen = Vector3Length(delta);

    float bestT = segLen;
    Damageable* hitEntity = nullptr;
    RobotPart hitPart = RobotPart::None;
    bool hit = false;
    Vector3 hitDirection = Vector3{0.0f, -1.0f, 0.0f};

    if (segLen > 1e-6f) {
        const Vector3 dir = Vector3Scale(delta, 1.0f / segLen);
        const Ray ray{prev, dir};
        hitDirection = dir;

        // Ground plane: a descending segment crossing y = 0 (outside the
        // open basement ramp cutout and East cratered terrain, which is tested
        // accurately via arena_->rayHitBasement -> rayHitTerrain below).
        if (dir.y < -1e-6f && prev.y > 0.0f) {
            const float tGround = -prev.y / dir.y;
            if (tGround <= segLen) {
                const float gx = prev.x + dir.x * tGround;
                const float gz = prev.z + dir.z * tGround;
                const bool inCraterZone =
                    arena_ != nullptr && !arena_->craters().empty() &&
                    gx < -arena_->size() * 0.5f + 4.0f;
                if (arena_ == nullptr ||
                    (!arena_->inBasementRampOpening(gx, gz) && !inCraterZone)) {
                    bestT = tGround;
                    hit = true;
                }
            }
        }

        // Dynamic entities: robots + debris chunks (pieces are spatially
        // indexed by the arena and tested separately).
        for (Damageable* entity : damageSystem_.raycastEntities()) {
            if (entity == rocket.source || !damageSystem_.isAlive(*entity)) continue;
            Vector3 boundsMin{};
            Vector3 boundsMax{};
            if (entity->rayBounds(boundsMin, boundsMax) &&
                geom::rayAabb(prev, dir, boundsMin, boundsMax, bestT) < 0.0f) {
                continue;
            }
            RobotPart part = RobotPart::None;
            const float t = entity->rayHit(ray, bestT, &part);
            if (t >= 0.0f && t < bestT) {
                bestT = t;
                hitEntity = entity;
                hitPart = part;
                hit = true;
            }
        }

        if (arena_ != nullptr) {
            // Static building pieces via the spatial grid broadphase.
            for (BuildingPiece* piece :
                 arena_->rayCandidates(prev, dir, bestT)) {
                if (piece == nullptr || piece == rocket.source ||
                    !damageSystem_.isAlive(*piece)) {
                    continue;
                }
                const float t = piece->rayHit(ray, bestT, nullptr);
                if (t >= 0.0f && t < bestT) {
                    bestT = t;
                    hitEntity = piece;
                    hitPart = RobotPart::None;
                    hit = true;
                }
            }
            // Boundary walls & central underground basement geometry.
            for (const BoundingBox& box : arena_->obstacles()) {
                const float t = geom::rayAabb(prev, dir, box, bestT);
                if (t >= 0.0f && t < bestT) {
                    bestT = t;
                    hitEntity = nullptr;  // level geometry: splash only
                    hitPart = RobotPart::None;
                    hit = true;
                }
            }
            float basementT = 0.0f;
            // Avoid floating-point tie-breaks wiping out a destructible BuildingPiece
            // hit on CentralTower / WeaponsFactory / MilitaryBase.
            const float baseEps = (hitEntity != nullptr) ? 0.08f : 0.0f;
            if (arena_->rayHitBasement(ray, bestT, basementT) && basementT < bestT - baseEps) {
                bestT = basementT;
                hitEntity = nullptr;
                hitPart = RobotPart::None;
                hit = true;
            }
        }
    }

    if (hit && bestT <= segLen) {
        const Vector3 point = Vector3Add(prev, Vector3Scale(hitDirection, bestT));
        explode(point, hitEntity, hitPart, rocket.source,
                rocket.directDamage, rocket.splashDamage,
                rocket.splashRadius, rocket.isArtillery, rocket.powerChargeTier);
        rocket.age = kMaxAge;  // flagged for removal by update()
        return;
    }

    rocket.traveled += segLen;
    rocket.position = next;
}

void RocketSystem::explode(const Vector3& point, Damageable* direct,
                           RobotPart directPart, Damageable* source,
                           float directDamage, float splashDamage,
                           float splashRadius, bool isArtillery,
                           int powerChargeTier) {
    const float buildingMult =
        isArtillery ? kArtilleryBuildingDamageMult : kRocketBuildingDamageMult;
    const auto scaledDamageFor = [&](const Damageable* target, float baseDmg) -> float {
        if (target != nullptr && dynamic_cast<const BuildingPiece*>(target) != nullptr) {
            return baseDmg * buildingMult;
        }
        return baseDmg;
    };

    if (direct != nullptr && damageSystem_.isAlive(*direct)) {
        damageSystem_.applyDamage(*direct, scaledDamageFor(direct, directDamage),
                                  point, directPart);
    }

    // Splash: query spatial grid for nearby building pieces plus dynamic
    // entities (robots + debris) instead of copying and scanning the entire
    // ~100k-entity DamageSystem registry on every rocket detonation.
    const float splashSq = splashRadius * splashRadius;
    splashScratch_.clear();
    const auto& dynamicEntities = damageSystem_.raycastEntities();
    splashScratch_.reserve(dynamicEntities.size() + 64);
    for (Damageable* entity : dynamicEntities) {
        if (entity == nullptr || entity == direct) continue;
        // Standard shoulder rockets stay self-splash immune; heavy artillery
        // explosions CAN damage their own Titan shooter if detonated too close.
        if (!isArtillery && entity == source) continue;
        if (!damageSystem_.isAlive(*entity)) continue;
        if (Vector3DistanceSqr(entity->worldCenter(), point) <= splashSq) {
            splashScratch_.push_back(entity);
        }
    }
    if (arena_ != nullptr) {
        for (BuildingPiece* piece : arena_->piecesInRadius(point, splashRadius)) {
            if (piece == nullptr || piece == direct || piece == source) continue;
            if (!damageSystem_.isAlive(*piece)) continue;
            if (Vector3DistanceSqr(piece->worldCenter(), point) <= splashSq) {
                splashScratch_.push_back(piece);
            }
        }
    } else {
        // Fallback for unit tests without an Arena attached.
        const std::vector<Damageable*> allEntities = damageSystem_.entities();
        for (Damageable* entity : allEntities) {
            if (entity == nullptr || entity == direct || entity == source) continue;
            if (!entity->raySpatiallyIndexed) continue;
            if (!damageSystem_.isAlive(*entity)) continue;
            if (Vector3DistanceSqr(entity->worldCenter(), point) <= splashSq) {
                splashScratch_.push_back(entity);
            }
        }
    }
    for (Damageable* target : splashScratch_) {
        if (damageSystem_.isAlive(*target)) {
            damageSystem_.applyDamage(*target, scaledDamageFor(target, splashDamage),
                                      point, RobotPart::None);
        }
    }

    // Explosion flash light: orange for normal/Lv1, electric purple for Lv2.
    if (lighting_ != nullptr) {
        const Vector3 lightCol =
            (powerChargeTier >= 2) ? Vector3{0.72f, 0.24f, 1.0f}
                                   : Vector3{1.0f, 0.48f, 0.12f};
        lighting_->registerPointLight(
            point, lightCol,
            isArtillery ? 22.0f : 14.0f,
            isArtillery ? 26.0f : 15.0f,
            false, 0, false, kExplosionDuration * 0.9f);
    }
    if (sound_ != nullptr) {
        sound_->playWeapon(isArtillery ? WeaponSound::ArtilleryExplosion
                                       : WeaponSound::RocketExplosion,
                           point, false);
    }
    explosions_.push_back(Explosion{point, 0.0f, splashRadius, powerChargeTier});
    if (debris_ != nullptr) {
        debris_->spawnBurst(point, isArtillery ? 1.55f : 1.0f,
                            isArtillery ? 8 : 4, PieceType::Rubble);
    }
}

void RocketSystem::update(float dt) {
    if (dt <= 0.0f) return;

    if (cooldownTimer_ > 0.0f) {
        cooldownTimer_ = std::max(0.0f, cooldownTimer_ - dt);
    }
    if (missileCooldownTimer_ > 0.0f) {
        missileCooldownTimer_ = std::max(0.0f, missileCooldownTimer_ - dt);
    }

    for (size_t i = rockets_.size(); i-- > 0;) {
        Rocket& rocket = rockets_[i];
        if (rocket.launchDelay > 0.0f) {
            rocket.launchDelay -= dt;
            if (rocket.launchDelay > 0.0f) continue;
            if (!rocket.launchedSound) {
                rocket.launchedSound = true;
                if (sound_ != nullptr) {
                    sound_->playWeapon(WeaponSound::Rocket, rocket.position, false);
                }
                if (lighting_ != nullptr) {
                    lighting_->registerPointLight(rocket.position, Vector3{1.0f, 0.36f, 0.24f},
                                                  4.0f, 14.0f, false, 0, false, 0.12f);
                }
            }
        }
        rocket.age += dt;

        if (rocket.isHomingMissile) {
            // Update live target aim point while locked target survives.
            if (rocket.homingTarget != nullptr && damageSystem_.isAlive(*rocket.homingTarget)) {
                Vector3 liveCenter = rocket.homingTarget->worldCenter();
                liveCenter.y += rocket.targetAimHeight;
                rocket.lastTargetPos = liveCenter;
            }
            // After initial launch-angle climb (clearing buildings when lofted),
            // smoothly steer toward the locked target at constant missile speed.
            if (rocket.age >= rocket.climbDuration) {
                const Vector3 toTarget = Vector3Subtract(rocket.lastTargetPos, rocket.position);
                const float toLen = Vector3Length(toTarget);
                if (toLen > 0.25f) {
                    const Vector3 desired = Vector3Scale(toTarget, 1.0f / toLen);
                    Vector3 cur = rocket.velocity;
                    const float curLen = Vector3Length(cur);
                    cur = (curLen > 1e-5f) ? Vector3Scale(cur, 1.0f / curLen) : desired;
                    const float dot = std::clamp(Vector3DotProduct(cur, desired), -1.0f, 1.0f);
                    const float angle = std::acos(dot);
                    // Tighten turn rate as missile approaches terminal homing phase.
                    const float turnRate = (toLen < 35.0f) ? (kMissileTurnRate * 1.65f) : kMissileTurnRate;
                    const float maxStep = turnRate * dt;
                    Vector3 newDir = desired;
                    if (angle > maxStep && angle > 1e-4f) {
                        const float blend = maxStep / angle;
                        // Slerp along great circle between cur and desired.
                        const float sinA = std::sin(angle);
                        const float w0 = std::sin((1.0f - blend) * angle) / sinA;
                        const float w1 = std::sin(blend * angle) / sinA;
                        newDir = Vector3Normalize(
                            Vector3Add(Vector3Scale(cur, w0), Vector3Scale(desired, w1)));
                    }
                    rocket.velocity = Vector3Scale(newDir, rocket.speed);
                }
            }
        } else if (rocket.isArtillery) {
            // Pure ballistic gravity arc from launch until impact (up to 500u).
            rocket.velocity.y -= rocket.gravity * dt;
        } else if (rocket.traveled >= rocket.cruiseDistance) {
            // Phase 1 (motor burn): straight flight at cruise speed. Phase 2
            // (burnout, past kCruiseDistance): drag bleeds momentum while gravity
            // pulls the rocket down.
            rocket.velocity.y -= rocket.gravity * dt;
            const float drag = std::exp(-kBurnoutDrag * dt);
            rocket.velocity = Vector3Scale(rocket.velocity, drag);
        }

        integrate(rocket, dt);

        if (rocket.age >= kMaxAge || rocket.position.y < -48.0f ||
            (rocket.isHomingMissile && rocket.traveled >= rocket.maxRange)) {
            rockets_.erase(rockets_.begin() + static_cast<long>(i));
            continue;
        }
    }

    for (size_t i = explosions_.size(); i-- > 0;) {
        explosions_[i].age += dt;
        if (explosions_[i].age >= kExplosionDuration) {
            explosions_.erase(explosions_.begin() + static_cast<long>(i));
        }
    }
}

void RocketSystem::drawRocketBody(const Rocket& rocket) const {
    if (rocket.launchDelay > 0.0f) return;
    Vector3 axis = rocket.velocity;
    if (Vector3LengthSqr(axis) < 1e-8f) axis = Vector3{0.0f, 1.0f, 0.0f};
    axis = Vector3Normalize(axis);
    const Quaternion q = QuaternionFromVector3ToVector3(Vector3{0.0f, 1.0f, 0.0f}, axis);
    const Matrix rotation = QuaternionToMatrix(q);
    const float rScale = rocket.isArtillery
                             ? kRocketRadius * 2.35f
                             : (rocket.isHomingMissile ? kRocketRadius * 0.85f : kRocketRadius);
    const float lScale = rocket.isArtillery
                             ? kRocketLength * 2.15f
                             : (rocket.isHomingMissile ? kRocketLength * 0.94f : kRocketLength);
    const Matrix transform = MatrixMultiply(
        MatrixMultiply(MatrixScale(rScale, lScale, rScale),
                       rotation),
        MatrixTranslate(rocket.position.x, rocket.position.y, rocket.position.z));
    DrawMesh(bodyMesh_, bodyMaterial_, transform);

    // Exhaust glow / incandescent artillery shell tracer at the tail.
    const Vector3 tail = Vector3Add(rocket.position, Vector3Scale(axis, -lScale * 0.5f));
    const Color exhaustCol =
        (rocket.powerChargeTier >= 2)
            ? ColorHex(0xb838ff)
            : ((rocket.powerChargeTier == 1)
                   ? ColorHex(0xff8418)
                   : (rocket.isHomingMissile ? ColorHex(0xff4238) : kExhaustColor));
    const float glowBoost = rocket.powerChargeTier >= 2 ? 1.10f
                            : (rocket.powerChargeTier == 1 ? 1.05f : 1.0f);
    drawSphereBurst(tail, (rocket.isArtillery ? 0.46f : (rocket.isHomingMissile ? 0.22f : 0.20f)) * glowBoost,
                    exhaustCol);
    if (rocket.isHomingMissile || rocket.powerChargeTier > 0) {
        const Vector3 nose = Vector3Add(rocket.position, Vector3Scale(axis, lScale * 0.48f));
        const Color noseCol =
            (rocket.powerChargeTier >= 2)
                ? ColorHex(0xd67aff)
                : ((rocket.powerChargeTier == 1) ? ColorHex(0xffa638) : ColorHex(0xff2a3c));
        drawSphereBurst(nose, (rocket.powerChargeTier > 0 ? 0.11f : 0.12f) * glowBoost, noseCol);
    }
}

void RocketSystem::drawSphereBurst(const Vector3& position, float radius,
                                   const Color& color) const {
    burstMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = color;
    const Matrix transform = MatrixMultiply(
        MatrixScale(radius, radius, radius),
        MatrixTranslate(position.x, position.y, position.z));
    DrawMesh(sphereMesh_, burstMaterial_, transform);
}

void RocketSystem::draw() const {
    bool anyCharged = false;
    for (const Rocket& rocket : rockets_) {
        drawRocketBody(rocket);
        if (rocket.launchDelay <= 0.0f && rocket.powerChargeTier > 0) {
            anyCharged = true;
        }
    }

    if (anyCharged || !explosions_.empty()) {
        BeginBlendMode(BLEND_ADDITIVE);
        rlDisableDepthMask();
        // Compact Level 1 Orange / Level 2 Purple additive energy glow hugging charged projectiles.
        if (anyCharged) {
            for (const Rocket& rocket : rockets_) {
                if (rocket.launchDelay > 0.0f || rocket.powerChargeTier <= 0) continue;
                const Color auraCol = (rocket.powerChargeTier >= 2)
                                          ? Color{186, 62, 255, 96}
                                          : Color{255, 132, 24, 96};
                const Color outerCol = (rocket.powerChargeTier >= 2)
                                           ? Color{144, 34, 245, 44}
                                           : Color{255, 96, 16, 44};
                const float baseR = rocket.isArtillery ? 0.44f : 0.21f;
                drawSphereBurst(rocket.position, baseR, auraCol);
                drawSphereBurst(rocket.position, baseR * 1.32f, outerCol);
            }
        }
        for (const Explosion& explosion : explosions_) {
            const float t = std::min(explosion.age / kExplosionDuration, 1.0f);
            // The burst grows to the blast radius while fading out.
            const float radius = 1.0f + (explosion.maxRadius - 1.0f) * t;
            Color color = (explosion.powerChargeTier >= 2)
                              ? ColorHex(0xb438ff)
                              : ((explosion.powerChargeTier == 1) ? ColorHex(0xff8418) : kBurstColor);
            color.a = static_cast<unsigned char>(static_cast<float>(kBurstAlpha) *
                                                 (1.0f - t));
            drawSphereBurst(explosion.position, radius, color);
        }
        rlEnableDepthMask();
        EndBlendMode();
    }
}
