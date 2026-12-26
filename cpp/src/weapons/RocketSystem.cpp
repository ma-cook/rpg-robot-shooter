#include "weapons/RocketSystem.hpp"

#include <algorithm>
#include <cmath>

#include "math/Geom.hpp"
#include "world/Arena.hpp"
#include "world/BuildingFactory.hpp"
#include "world/DebrisSystem.hpp"

namespace {
constexpr Color kRocketBodyColor = ColorHex(0x4a4f58);
constexpr Color kExhaustColor = ColorHex(0xffa040);
constexpr Color kBurstColor = ColorHex(0xff8030);
constexpr unsigned char kBurstAlpha = 200;
}  // namespace

RocketSystem::RocketSystem(DamageSystem& damageSystem, const Arena* arena,
                             DebrisSystem* debris, LightingSystem* lighting)
    : damageSystem_(damageSystem), arena_(arena), debris_(debris),
      lighting_(lighting) {
    bodyMesh_ = GenMeshCylinder(1.0f, 1.0f, 8);
    // raylib's GenMeshCylinder pivots at its base; center it like the laser
    // bolts do so the draw transform scales/translates around the midpoint.
    for (int i = 0; i < bodyMesh_.vertexCount; i++) {
        bodyMesh_.vertices[i * 3 + 1] -= 0.5f;
    }
    if (bodyMesh_.vboId != nullptr) {
        UpdateMeshBuffer(bodyMesh_, 0, bodyMesh_.vertices,
                         bodyMesh_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }
    sphereMesh_ = GenMeshSphere(1.0f, 8, 6);
    bodyMaterial_ = LoadMaterialDefault();
    bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = kRocketBodyColor;
    burstMaterial_ = LoadMaterialDefault();
}

RocketSystem::~RocketSystem() {
    UnloadMesh(bodyMesh_);
    UnloadMesh(sphereMesh_);
    UnloadMaterial(bodyMaterial_);
    UnloadMaterial(burstMaterial_);
}

bool RocketSystem::fire(const Vector3& origin, const Vector3& direction,
                        Damageable* source) {
    if (cooldownTimer_ > 0.0f) return false;
    cooldownTimer_ = activeCooldown();
    Rocket rocket;
    rocket.position = origin;
    Vector3 dir = direction;
    if (Vector3LengthSqr(dir) < 1e-8f) {
        dir = Vector3{0.0f, 0.0f, 1.0f};
    } else {
        dir = Vector3Normalize(dir);
    }
    rocket.velocity = Vector3Scale(dir, kCruiseSpeed);
    rocket.source = source;
    rocket.directDamage = kDirectDamage * playerDamageMult_;
    rocket.splashDamage = kSplashDamage * playerDamageMult_;
    rockets_.push_back(rocket);
    return true;
}

bool RocketSystem::fireIndependent(const Vector3& origin, const Vector3& direction,
                                   Damageable* source) {
    Rocket rocket;
    rocket.position = origin;
    Vector3 dir = direction;
    if (Vector3LengthSqr(dir) < 1e-8f) {
        dir = Vector3{0.0f, 0.0f, 1.0f};
    } else {
        dir = Vector3Normalize(dir);
    }
    rocket.velocity = Vector3Scale(dir, kCruiseSpeed);
    rocket.source = source;
    rockets_.push_back(rocket);
    return true;
}

RocketSystem::RocketState RocketSystem::rocketState(int index) const {
    RocketState state;
    if (index < 0 || index >= static_cast<int>(rockets_.size())) return state;
    const Rocket& rocket = rockets_[static_cast<size_t>(index)];
    state.position = rocket.position;
    state.velocity = rocket.velocity;
    state.traveled = rocket.traveled;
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
        // open basement ramp cutout). Basement floor/walls/pillars/ramp are
        // tested accurately via arena_->rayHitBasement below.
        if (dir.y < -1e-6f && prev.y > 0.0f) {
            const float tGround = -prev.y / dir.y;
            if (tGround <= segLen) {
                const float gx = prev.x + dir.x * tGround;
                const float gz = prev.z + dir.z * tGround;
                if (arena_ == nullptr || !arena_->inBasementRampOpening(gx, gz)) {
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
            if (arena_->rayHitBasement(ray, bestT, basementT) && basementT < bestT) {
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
                rocket.directDamage, rocket.splashDamage);
        rocket.age = kMaxAge;  // flagged for removal by update()
        return;
    }

    rocket.traveled += segLen;
    rocket.position = next;
}

void RocketSystem::explode(const Vector3& point, Damageable* direct,
                           RobotPart directPart, Damageable* source,
                           float directDamage, float splashDamage) {
    if (direct != nullptr && damageSystem_.isAlive(*direct)) {
        damageSystem_.applyDamage(*direct, directDamage, point, directPart);
    }

    // Splash: query spatial grid for nearby building pieces plus dynamic
    // entities (robots + debris) instead of copying and scanning the entire
    // ~100k-entity DamageSystem registry on every rocket detonation.
    const float splashSq = kSplashRadius * kSplashRadius;
    std::vector<Damageable*> splashTargets;
    const auto& dynamicEntities = damageSystem_.raycastEntities();
    splashTargets.reserve(dynamicEntities.size() + 64);
    for (Damageable* entity : dynamicEntities) {
        if (entity == nullptr || entity == direct || entity == source) continue;
        if (!damageSystem_.isAlive(*entity)) continue;
        if (Vector3DistanceSqr(entity->worldCenter(), point) <= splashSq) {
            splashTargets.push_back(entity);
        }
    }
    if (arena_ != nullptr) {
        for (BuildingPiece* piece : arena_->piecesInRadius(point, kSplashRadius)) {
            if (piece == nullptr || piece == direct || piece == source) continue;
            if (!damageSystem_.isAlive(*piece)) continue;
            if (Vector3DistanceSqr(piece->worldCenter(), point) <= splashSq) {
                splashTargets.push_back(piece);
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
                splashTargets.push_back(entity);
            }
        }
    }
    for (Damageable* target : splashTargets) {
        if (damageSystem_.isAlive(*target)) {
            damageSystem_.applyDamage(*target, splashDamage, point, RobotPart::None);
        }
    }

      // Explosion flash light: a split-second orange glow over the blast.
      if (lighting_ != nullptr) {
          lighting_->registerPointLight(point, Vector3{1.0f, 0.45f, 0.15f}, 14.0f,
                                        15.0f, false, 0, false,
                                        kExplosionDuration * 0.9f);
      }
      explosions_.push_back(Explosion{point, 0.0f});
    if (debris_ != nullptr) {
        debris_->spawnBurst(point, 1.0f, 4, PieceType::Rubble);
    }
}

void RocketSystem::update(float dt) {
    if (dt <= 0.0f) return;

    if (cooldownTimer_ > 0.0f) {
        cooldownTimer_ = std::max(0.0f, cooldownTimer_ - dt);
    }

    for (size_t i = rockets_.size(); i-- > 0;) {
        Rocket& rocket = rockets_[i];
        rocket.age += dt;

        // Phase 1 (motor burn): straight flight at cruise speed. Phase 2
        // (burnout, past kCruiseDistance): drag bleeds momentum while gravity
        // pulls the rocket down.
        if (rocket.traveled >= kCruiseDistance) {
            rocket.velocity.y -= kGravity * dt;
            const float drag = std::exp(-kBurnoutDrag * dt);
            rocket.velocity = Vector3Scale(rocket.velocity, drag);
        }

        integrate(rocket, dt);

        if (rocket.age >= kMaxAge || rocket.position.y < -25.0f) {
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
    Vector3 axis = rocket.velocity;
    if (Vector3LengthSqr(axis) < 1e-8f) axis = Vector3{0.0f, 1.0f, 0.0f};
    axis = Vector3Normalize(axis);
    const Quaternion q = QuaternionFromVector3ToVector3(Vector3{0.0f, 1.0f, 0.0f}, axis);
    const Matrix rotation = QuaternionToMatrix(q);
    const Matrix transform = MatrixMultiply(
        MatrixMultiply(MatrixScale(kRocketRadius, kRocketLength, kRocketRadius),
                       rotation),
        MatrixTranslate(rocket.position.x, rocket.position.y, rocket.position.z));
    DrawMesh(bodyMesh_, bodyMaterial_, transform);

    // Exhaust glow at the tail.
    const Vector3 tail = Vector3Add(rocket.position, Vector3Scale(axis, -kRocketLength * 0.5f));
    drawSphereBurst(tail, 0.22f, kExhaustColor);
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
    for (const Rocket& rocket : rockets_) {
        drawRocketBody(rocket);
    }

    if (!explosions_.empty()) {
        BeginBlendMode(BLEND_ADDITIVE);
        for (const Explosion& explosion : explosions_) {
            const float t = std::min(explosion.age / kExplosionDuration, 1.0f);
            // The burst grows to the blast radius while fading out.
            const float radius = 1.0f + (kSplashRadius - 1.0f) * t;
            Color color = kBurstColor;
            color.a = static_cast<unsigned char>(static_cast<float>(kBurstAlpha) *
                                                 (1.0f - t));
            drawSphereBurst(explosion.position, radius, color);
        }
        EndBlendMode();
    }
}
