#include "weapons/LaserSystem.hpp"

#include "core/MatchConfig.hpp"
#include "math/Geom.hpp"
#include "world/BuildingFactory.hpp"

namespace {
constexpr Color kPlayerBoltColor = ColorHex(0x4da3ff);
constexpr Color kAiBoltColor = ColorHex(0xff4d4d);
constexpr Color kPlayerCoreColor = ColorHex(0xd8ecff);
constexpr Color kAiCoreColor = ColorHex(0xffd9d9);
/** Glow/core material alphas (JS beam opacity was 0.9). */
constexpr unsigned char kGlowAlpha = static_cast<unsigned char>(0.55f * 255.0f);
constexpr unsigned char kCoreAlpha = static_cast<unsigned char>(0.90f * 255.0f);

Material makeBeamMaterial(Color color, unsigned char alpha) {
    Material material = LoadMaterialDefault();
    color.a = alpha;
    material.maps[MATERIAL_MAP_DIFFUSE].color = color;
    return material;
}
}  // namespace

LaserSystem::LaserSystem(DamageSystem& damageSystem, const Arena* arena,
                         LightingSystem* lighting)
    : damageSystem_(damageSystem), arena_(arena), lighting_(lighting),
      beamRange_(kBeamRange) {
    cylinder_ = GenMeshCylinder(1.0f, 1.0f, 6);
    // raylib's GenMeshCylinder pivots at its base (y in [0,1]) and uploads the
    // mesh immediately, so shift the vertices down by half a unit and refresh
    // the GPU buffer; the draw transform scales/translates around the midpoint.
    for (int i = 0; i < cylinder_.vertexCount; i++) {
        cylinder_.vertices[i * 3 + 1] -= 0.5f;
    }
    if (cylinder_.vboId != nullptr) {
        UpdateMeshBuffer(cylinder_, 0, cylinder_.vertices,
                         cylinder_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }
    sphere_ = GenMeshSphere(1.0f, 10, 8);
    playerGlowMaterial_ = makeBeamMaterial(kPlayerBoltColor, kGlowAlpha);
    aiGlowMaterial_ = makeBeamMaterial(kAiBoltColor, kGlowAlpha);
    playerCoreMaterial_ = makeBeamMaterial(kPlayerCoreColor, kCoreAlpha);
    aiCoreMaterial_ = makeBeamMaterial(kAiCoreColor, kCoreAlpha);
    flashMaterial_ = LoadMaterialDefault();
}

LaserSystem::~LaserSystem() {
    UnloadMesh(cylinder_);
    UnloadMesh(sphere_);
    UnloadMaterial(playerGlowMaterial_);
    UnloadMaterial(aiGlowMaterial_);
    UnloadMaterial(playerCoreMaterial_);
    UnloadMaterial(aiCoreMaterial_);
    UnloadMaterial(flashMaterial_);
}

float LaserSystem::fire(const LaserShot& shot) {
    float totalDamage = 0.0f;

    // Energy transaction: each bolt costs kLaserCostPerBolt from the source's
    // pool. Sources without a pool (maxEnergy <= 0) fire free. Barrels the
    // source cannot afford are skipped — a partial volley beats no volley.
    bool fireLeft = shot.fireLeft;
    bool fireRight = shot.fireRight;
    bool fireShoulderLeft = shot.fireShoulderLeft;
    bool fireShoulderRight = shot.fireShoulderRight;
    const float costPerBolt =
        shot.energyCost >= 0.0f ? shot.energyCost : kLaserCostPerBolt;
    if (shot.source != nullptr && shot.source->maxEnergy > 0.0f && costPerBolt > 1e-4f) {
        int affordable = static_cast<int>(
            shot.source->energy / costPerBolt + 1.0e-4f);
        const auto chargeBarrel = [&](bool& enabled) {
            enabled = enabled && affordable > 0;
            if (enabled) {
                --affordable;
                damageSystem_.spendEnergy(*shot.source, costPerBolt);
            }
        };
        chargeBarrel(fireLeft);
        chargeBarrel(fireRight);
        chargeBarrel(fireShoulderLeft);
        chargeBarrel(fireShoulderRight);
    }

    const float range = shot.range > 0.0f ? shot.range : beamRange_;
    const float damage = shot.damage > 0.0f ? shot.damage : kBeamDamage;

    // One shot per surviving, affordable barrel; each runs muzzle -> aimPoint.
    if (fireLeft) {
        totalDamage += fireBolt(shot.muzzleLeft, shot.aimPoint, shot.source, range, damage);
    }
    if (fireRight) {
        totalDamage += fireBolt(shot.muzzleRight, shot.aimPoint, shot.source, range, damage);
    }
    if (fireShoulderLeft) {
        totalDamage += fireBolt(shot.muzzleShoulderLeft, shot.aimPoint, shot.source,
                                range, damage);
    }
    if (fireShoulderRight) {
        totalDamage += fireBolt(shot.muzzleShoulderRight, shot.aimPoint, shot.source,
                                range, damage);
    }
    return totalDamage;
}

void LaserSystem::fireProjectile(const LaserShot& shot) {
    const float range = shot.range > 0.0f ? shot.range : beamRange_;
    const float damage = shot.damage > 0.0f ? shot.damage : kBeamDamage;
    if (shot.fireLeft) {
        spawnProjectileBolt(shot.muzzleLeft, shot.aimPoint, shot.source, range, damage);
    }
    if (shot.fireRight) {
        spawnProjectileBolt(shot.muzzleRight, shot.aimPoint, shot.source, range, damage);
    }
    if (shot.fireShoulderLeft) {
        spawnProjectileBolt(shot.muzzleShoulderLeft, shot.aimPoint, shot.source, range, damage);
    }
    if (shot.fireShoulderRight) {
        spawnProjectileBolt(shot.muzzleShoulderRight, shot.aimPoint, shot.source, range, damage);
    }
}

void LaserSystem::spawnProjectileBolt(const Vector3& muzzle, const Vector3& aimPoint,
                                      const Damageable* source, float range, float damage) {
    Vector3 dir = Vector3Subtract(aimPoint, muzzle);
    if (Vector3LengthSqr(dir) < 1e-8f) return;
    dir = Vector3Normalize(dir);

    const float maxRange = range > 0.0f ? range : beamRange_;
    const bool friendly = source != nullptr && source->teamId == kPlayerTeam;

    Bolt bolt{};
    bolt.origin = muzzle;
    bolt.direction = dir;
    bolt.end = Vector3Add(muzzle, Vector3Scale(dir, maxRange));
    bolt.distance = maxRange;
    bolt.traveled = 0.0f;
    bolt.friendly = friendly;
    bolt.impact = false;
    bolt.projectile = true;
    bolt.damage = damage > 0.0f ? damage : kBeamDamage;
    bolt.source = source;
    bolts_.push_back(bolt);

    flashes_.push_back(Flash{muzzle, friendly, true, 0.0f});
    if (lighting_ != nullptr) {
        const Vector3 flashColor = friendly ? Vector3{0.35f, 0.62f, 1.0f}
                                            : Vector3{1.0f, 0.3f, 0.25f};
        lighting_->registerPointLight(muzzle, flashColor, 3.5f, 6.0f, false, 0,
                                      false, kMuzzleFlashLifetime);
    }
}

LaserSystem::BeamTrace LaserSystem::traceBeam(const Vector3& muzzle,
                                              const Vector3& aimPoint,
                                              const Damageable* source,
                                              float rangeOverride) const {
    BeamTrace trace{};
    trace.end = muzzle;

    // Direction: from the muzzle toward the aim point (a full 3D aim, so
    // raised/lowered arms and camera pitch are respected).
    Vector3 direction = Vector3Subtract(aimPoint, muzzle);
    if (Vector3LengthSqr(direction) < 1e-8f) return trace;
    direction = Vector3Normalize(direction);

    // --- Raycast: first obstacle or opposing entity along the ray -----------
    // Target list: every live registered entity except the source (so a shot
    // can never clip its own arm and self-damage), plus the arena's boundary
    // walls. Dead entities are skipped — a destroyed piece stops blocking
    // shots the moment it dies. The ray also reports which robot body section
    // (torso/head/arm/leg) it struck so damage can be routed there.
    const Ray ray{muzzle, direction};
    float bestT = rangeOverride > 0.0f ? rangeOverride : beamRange_;
    for (Damageable* entity : damageSystem_.raycastEntities()) {
        if (entity == source || !damageSystem_.isAlive(*entity)) continue;
        // Broadphase: entities that publish a conservative AABB are skipped
        // entirely when the (shrinking) ray misses their bounds — this keeps
        // the per-shot cost near O(visible pieces) instead of O(all pieces).
        Vector3 boundsMin{};
        Vector3 boundsMax{};
        if (entity->rayBounds(boundsMin, boundsMax) &&
            geom::rayAabb(muzzle, direction, boundsMin, boundsMax, bestT) < 0.0f) {
            continue;
        }
        RobotPart part = RobotPart::None;
        const float t = entity->rayHit(ray, bestT, &part);
        if (t >= 0.0f && t < bestT) {
            bestT = t;
            trace.entity = entity;
            trace.part = part;
        }
    }
    if (arena_) {
        for (BuildingPiece* piece : arena_->rayCandidates(muzzle, direction, bestT)) {
            if (piece == nullptr || piece == source || !damageSystem_.isAlive(*piece)) continue;
            RobotPart part = RobotPart::None;
            const float t = piece->rayHit(ray, bestT, &part);
            if (t >= 0.0f && t < bestT) {
                bestT = t;
                trace.entity = piece;
                trace.part = part;
            }
        }
        for (const BoundingBox& box : arena_->obstacles()) {
            const float t = geom::rayAabb(muzzle, direction, box, bestT);
            if (t >= 0.0f && t < bestT) {
                bestT = t;
                trace.entity = nullptr;  // level geometry blocks the shot
                trace.part = RobotPart::None;
            }
        }
        float basementT = 0.0f;
        if (arena_->rayHitBasement(ray, bestT, basementT) && basementT < bestT) {
            bestT = basementT;
            trace.entity = nullptr;
            trace.part = RobotPart::None;
        }
    }

    trace.end = Vector3Add(muzzle, Vector3Scale(direction, bestT));
    trace.distance = bestT;
    return trace;
}

bool LaserSystem::wouldHitFriendly(const LaserShot& shot) const {
    if (shot.source == nullptr) return false;

    const float range = shot.range > 0.0f ? shot.range : beamRange_;
    const auto hitsAlly = [&](const Vector3& muzzle) {
        const BeamTrace trace = traceBeam(muzzle, shot.aimPoint, shot.source, range);
        return trace.entity != nullptr && trace.entity != shot.source &&
               trace.entity->teamId == shot.source->teamId &&
               damageSystem_.isAlive(*trace.entity);
    };
    return (shot.fireLeft && hitsAlly(shot.muzzleLeft)) ||
           (shot.fireRight && hitsAlly(shot.muzzleRight)) ||
           (shot.fireShoulderLeft && hitsAlly(shot.muzzleShoulderLeft)) ||
           (shot.fireShoulderRight && hitsAlly(shot.muzzleShoulderRight));
}

float LaserSystem::fireBolt(const Vector3& muzzle, const Vector3& aimPoint,
                            const Damageable* source, float range, float damage) {
    const float maxRange = range > 0.0f ? range : beamRange_;
    const float boltDamage = damage > 0.0f ? damage : kBeamDamage;
    const BeamTrace trace = traceBeam(muzzle, aimPoint, source, maxRange);
    const Vector3& end = trace.end;

    // --- Damage --------------------------------------------------------------
    // The ray test above is the authoritative, instant hit (hitscan): any
    // entity hit here is by construction the opposing robot or a damageable
    // world object (piece, debris chunk). Robot hits carry the struck body
    // section so the damage lands in that section's health pool. The bolt
    // spawned below is purely the visual of this resolved shot in flight.
    float damageDealt = 0.0f;
    if (trace.entity != nullptr && damageSystem_.isAlive(*trace.entity)) {
        damageSystem_.applyDamage(*trace.entity, boltDamage, end, trace.part);
        damageDealt = boltDamage;
    }

    // --- Bolt ------------------------------------------------------------------
    const float distance = Vector3Distance(muzzle, end);
    if (distance >= 0.01f) {
        // Friendly shots (player's team) are blue; hostile shots are red.
        const bool friendly = source != nullptr && source->teamId == kPlayerTeam;

        Bolt bolt{};
        bolt.origin = muzzle;  // exactly the current muzzle tip
        bolt.direction = Vector3Scale(Vector3Subtract(end, muzzle), 1.0f / distance);
        bolt.end = end;
        bolt.distance = distance;
        bolt.friendly = friendly;
        // Anything closer than max range clipped the ray (robot, building
        // piece, arena wall) — burst there when the bolt arrives.
        bolt.impact = trace.distance < maxRange - 0.5f;
        bolts_.push_back(bolt);

        if (flashes_.size() < 64) {
            flashes_.push_back(Flash{muzzle, friendly, true, 0.0f});
        }
        // Matching flash light: throttled so 100/s rotary gatling bolts don't
        // spam dynamic point lights every millisecond.
        if (lighting_ != nullptr && muzzleFlashLightCooldown_ <= 0.0f) {
            const Vector3 flashColor = friendly ? Vector3{0.35f, 0.62f, 1.0f}
                                                : Vector3{1.0f, 0.3f, 0.25f};
            lighting_->registerPointLight(muzzle, flashColor, 3.5f, 6.0f, false, 0,
                                          false, kMuzzleFlashLifetime);
            muzzleFlashLightCooldown_ = 0.045f;
        }
      }

      return damageDealt;
  }

void LaserSystem::update(float dt) {
    if (muzzleFlashLightCooldown_ > 0.0f) {
        muzzleFlashLightCooldown_ = std::max(0.0f, muzzleFlashLightCooldown_ - dt);
    }
    if (impactFlashLightCooldown_ > 0.0f) {
        impactFlashLightCooldown_ = std::max(0.0f, impactFlashLightCooldown_ - dt);
    }
      for (size_t i = bolts_.size(); i-- > 0;) {
          Bolt& bolt = bolts_[i];
          const float prevTraveled = bolt.traveled;
          const float step = kBoltSpeed * dt;
          const float nextTraveled = std::min(bolt.distance, prevTraveled + step);

          if (bolt.projectile && step > 1e-5f) {
              const Vector3 segStart =
                  Vector3Add(bolt.origin, Vector3Scale(bolt.direction, prevTraveled));
              const float segLen = nextTraveled - prevTraveled;
              const Vector3 segAim =
                  Vector3Add(segStart, Vector3Scale(bolt.direction, segLen));
              const BeamTrace hit =
                  traceBeam(segStart, segAim, bolt.source, segLen);
              // Ground plane check (y = 0 outside basement ramp opening).
              float hitDist = hit.distance;
              Damageable* hitEntity = hit.entity;
              RobotPart hitPart = hit.part;
              bool hitSomething = (hit.distance < segLen - 1e-4f) || (hit.entity != nullptr);
              if (bolt.direction.y < -1e-6f && segStart.y > 0.0f) {
                  const float tGround = -segStart.y / bolt.direction.y;
                  if (tGround >= 0.0f && tGround < hitDist) {
                      const float gx = segStart.x + bolt.direction.x * tGround;
                      const float gz = segStart.z + bolt.direction.z * tGround;
                      if (arena_ == nullptr || !arena_->inBasementRampOpening(gx, gz)) {
                          hitDist = tGround;
                          hitEntity = nullptr;
                          hitPart = RobotPart::None;
                          hitSomething = true;
                      }
                  }
              }

              if (hitSomething) {
                  const Vector3 impactPt =
                      Vector3Add(segStart, Vector3Scale(bolt.direction, hitDist));
                  if (hitEntity != nullptr && damageSystem_.isAlive(*hitEntity)) {
                      damageSystem_.applyDamage(*hitEntity, bolt.damage, impactPt, hitPart);
                  }
                  flashes_.push_back(Flash{impactPt, bolt.friendly, false, 0.0f});
                  if (lighting_ != nullptr) {
                      const Vector3 flashColor = bolt.friendly
                                                     ? Vector3{0.35f, 0.62f, 1.0f}
                                                     : Vector3{1.0f, 0.3f, 0.25f};
                      lighting_->registerPointLight(impactPt, flashColor, 5.0f, 8.0f,
                                                    false, 0, false, kImpactLifetime);
                  }
                  bolts_.erase(bolts_.begin() + static_cast<long>(i));
                  continue;
              }
          }

          bolt.traveled = nextTraveled;
          if (bolt.traveled >= bolt.distance) {
              if (bolt.impact) {
                  if (flashes_.size() < 64) {
                      flashes_.push_back(Flash{bolt.end, bolt.friendly, false, 0.0f});
                  }
                  // Impact flash light where the bolt detonates (throttled for gatlings).
                  if (lighting_ != nullptr && impactFlashLightCooldown_ <= 0.0f) {
                      const Vector3 flashColor = bolt.friendly
                                                     ? Vector3{0.35f, 0.62f, 1.0f}
                                                     : Vector3{1.0f, 0.3f, 0.25f};
                      lighting_->registerPointLight(bolt.end, flashColor, 5.0f, 8.0f,
                                                    false, 0, false, kImpactLifetime);
                      impactFlashLightCooldown_ = 0.045f;
                  }
              }
              bolts_.erase(bolts_.begin() + static_cast<long>(i));
          }
      }
    for (size_t i = flashes_.size(); i-- > 0;) {
        Flash& flash = flashes_[i];
        flash.age += dt;
        if (flash.age >= (flash.muzzle ? kMuzzleFlashLifetime : kImpactLifetime)) {
            flashes_.erase(flashes_.begin() + static_cast<long>(i));
        }
    }
}

void LaserSystem::draw() const {
    if (bolts_.empty() && flashes_.empty()) return;

    // Additive blending keeps bolts a bright overlay that never dims the
    // scene (the JS used AdditiveBlending + depthWrite:false).
    BeginBlendMode(BLEND_ADDITIVE);

    for (const Bolt& bolt : bolts_) {
        const Material& coreMaterial = bolt.friendly ? playerCoreMaterial_ : aiCoreMaterial_;
        const Material& glowMaterial = bolt.friendly ? playerGlowMaterial_ : aiGlowMaterial_;

        // Head-first slug: the leading edge is `traveled` along the ray and
        // the tail trails kBoltLength behind (clamped at the muzzle, so the
        // bolt visibly grows out of the barrel when fired).
        const float headDist = std::min(bolt.traveled, bolt.distance);
        const float tailDist = std::max(0.0f, headDist - kBoltLength);
        const Vector3 head = Vector3Add(bolt.origin, Vector3Scale(bolt.direction, headDist));
        const float length = headDist - tailDist;

        if (length >= 0.01f) {
            const Vector3 tail =
                Vector3Add(bolt.origin, Vector3Scale(bolt.direction, tailDist));
            drawSlug(tail, head, length, kBoltCoreRadius, coreMaterial);
            drawSlug(tail, head, length, kBoltGlowRadius, glowMaterial);
        }

        // Comet flare at the head so the bolt reads while in flight.
        drawSphereFlash(head, kBoltCoreRadius * 1.8f, coreMaterial.maps[MATERIAL_MAP_DIFFUSE].color);
        drawSphereFlash(head, kBoltGlowRadius * 1.7f, glowMaterial.maps[MATERIAL_MAP_DIFFUSE].color);
    }

    for (const Flash& flash : flashes_) {
        const float life = flash.muzzle ? kMuzzleFlashLifetime : kImpactLifetime;
        const float t = std::min(flash.age / life, 1.0f);
        const float fade = 1.0f - t;
        // The impact burst expands; the muzzle pop shrinks slightly as it dies.
        const float radius =
            flash.muzzle ? kMuzzleFlashRadius * (0.45f + 0.55f * t)
                         : 0.10f + (kImpactRadius - 0.10f) * t;

        Color glow = flash.friendly ? kPlayerBoltColor : kAiBoltColor;
        Color core = flash.friendly ? kPlayerCoreColor : kAiCoreColor;
        glow.a = static_cast<unsigned char>(static_cast<float>(kGlowAlpha) * fade);
        core.a = static_cast<unsigned char>(static_cast<float>(kCoreAlpha) * fade);

        drawSphereFlash(flash.position, radius, glow);
        drawSphereFlash(flash.position, radius * 0.55f, core);
    }

    EndBlendMode();
}

void LaserSystem::drawSlug(const Vector3& tail, const Vector3& head, float length,
                           float radius, const Material& material) const {
    // Orient the +Y cylinder along (head - tail), centered midway.
    // raymath composes left-to-right as b*a, so T*R*S is built as
    // MatrixMultiply(MatrixMultiply(S, R), T).
    const Vector3 axis = Vector3Normalize(Vector3Subtract(head, tail));
    const Quaternion q = QuaternionFromVector3ToVector3(Vector3{0.0f, 1.0f, 0.0f}, axis);
    const Matrix rotation = QuaternionToMatrix(q);
    const Vector3 mid{
        (tail.x + head.x) * 0.5f,
        (tail.y + head.y) * 0.5f,
        (tail.z + head.z) * 0.5f,
    };
    const Matrix transform = MatrixMultiply(
        MatrixMultiply(MatrixScale(radius, length, radius), rotation),
        MatrixTranslate(mid.x, mid.y, mid.z));
    DrawMesh(cylinder_, material, transform);
}

void LaserSystem::drawSphereFlash(const Vector3& position, float radius,
                                  const Color& color) const {
    flashMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = color;
    const Matrix transform = MatrixMultiply(
        MatrixScale(radius, radius, radius),
        MatrixTranslate(position.x, position.y, position.z));
    DrawMesh(sphere_, flashMaterial_, transform);
}
