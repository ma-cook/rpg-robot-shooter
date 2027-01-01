#include "weapons/LaserSystem.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "rlgl.h"

#include "audio/SoundSystem.hpp"
#include "core/MatchConfig.hpp"
#include "math/Geom.hpp"
#include "world/BuildingFactory.hpp"

namespace {
// Richer, higher-contrast plasma palette: vivid saturated outer glow ->
// bright hot mid-sheath -> near-white incandescent core.
constexpr Color kPlayerOuterColor = ColorHex(0x2892ff);
constexpr Color kAiOuterColor     = ColorHex(0xff2c24);
constexpr Color kPlayerMidColor   = ColorHex(0x88d4ff);
constexpr Color kAiMidColor       = ColorHex(0xff8468);
constexpr Color kPlayerCoreColor  = ColorHex(0xf2faff);
constexpr Color kAiCoreColor      = ColorHex(0xfff1eb);
// Reactor Power Charge projectile glow overrides:
// Level 1 (+30% damage) -> vivid orange plasma glow
// Level 2 (+60% damage) -> vivid purple plasma glow
constexpr Color kChargeLv1OuterColor = ColorHex(0xff7414);
constexpr Color kChargeLv1MidColor   = ColorHex(0xffb84d);
constexpr Color kChargeLv1CoreColor  = ColorHex(0xfff5de);
constexpr Color kChargeLv2OuterColor = ColorHex(0xa828ff);
constexpr Color kChargeLv2MidColor   = ColorHex(0xd87eff);
constexpr Color kChargeLv2CoreColor  = ColorHex(0xfaf0ff);

void boltPalette(bool friendly, int powerTier, Color& outer, Color& mid, Color& core) {
    if (powerTier >= 2) {
        outer = kChargeLv2OuterColor;
        mid = kChargeLv2MidColor;
        core = kChargeLv2CoreColor;
    } else if (powerTier == 1) {
        outer = kChargeLv1OuterColor;
        mid = kChargeLv1MidColor;
        core = kChargeLv1CoreColor;
    } else {
        outer = friendly ? kPlayerOuterColor : kAiOuterColor;
        mid = friendly ? kPlayerMidColor : kAiMidColor;
        core = friendly ? kPlayerCoreColor : kAiCoreColor;
    }
}

Vector3 boltLightColor(bool friendly, int powerTier) {
    if (powerTier >= 2) return Vector3{0.72f, 0.24f, 1.0f};
    if (powerTier == 1) return Vector3{1.0f, 0.52f, 0.12f};
    return friendly ? Vector3{0.28f, 0.65f, 1.0f} : Vector3{1.0f, 0.25f, 0.20f};
}

constexpr unsigned char kOuterAlpha = static_cast<unsigned char>(0.36f * 255.0f);
constexpr unsigned char kMidAlpha   = static_cast<unsigned char>(0.62f * 255.0f);
constexpr unsigned char kCoreAlpha  = static_cast<unsigned char>(0.95f * 255.0f);

Material makeBeamMaterial(Color color, unsigned char alpha) {
    Material material = LoadMaterialDefault();
    color.a = alpha;
    material.maps[MATERIAL_MAP_DIFFUSE].color = color;
    return material;
}

Color scaleAlpha(Color c, float alpha01) {
    c.a = static_cast<unsigned char>(std::clamp(alpha01 * 255.0f, 0.0f, 255.0f));
    return c;
}

/** Smooth 64x64 radial bloom texture with hot core and zero edge clipping. */
Texture2D makeRadialGlowTexture() {
    constexpr int kSize = 64;
    std::vector<unsigned char> pixels(static_cast<size_t>(kSize * kSize * 4), 255);
    for (int y = 0; y < kSize; ++y) {
        const float dy = (static_cast<float>(y) + 0.5f) / static_cast<float>(kSize) * 2.0f - 1.0f;
        for (int x = 0; x < kSize; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f) / static_cast<float>(kSize) * 2.0f - 1.0f;
            const float r = std::sqrt(dx * dx + dy * dy);
            float a = 0.0f;
            if (r < 1.0f) {
                const float edge = 1.0f - r;
                // Soft outer Gaussian glow + concentrated bright heart.
                const float outer = std::exp(-3.6f * r * r) * edge * edge;
                const float core = std::exp(-16.0f * r * r) * edge;
                a = std::clamp(outer * 0.78f + core * 0.65f, 0.0f, 1.0f);
            }
            const size_t idx = static_cast<size_t>((y * kSize + x) * 4);
            pixels[idx + 0] = 255;
            pixels[idx + 1] = 255;
            pixels[idx + 2] = 255;
            pixels[idx + 3] = static_cast<unsigned char>(std::lround(a * 255.0f));
        }
    }
    Image img{};
    img.data = pixels.data();
    img.width = kSize;
    img.height = kSize;
    img.mipmaps = 1;
    img.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    Texture2D tex = LoadTextureFromImage(img);
    SetTextureFilter(tex, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(tex, TEXTURE_WRAP_CLAMP);
    return tex;
}

/** Smooth 64x64 volumetric plasma-streak texture (u = cross-width, v = tail->head). */
Texture2D makeBeamGlowTexture() {
    constexpr int kSize = 64;
    std::vector<unsigned char> pixels(static_cast<size_t>(kSize * kSize * 4), 255);
    for (int y = 0; y < kSize; ++y) {
        // v = 0 at tail, v = 1 at leading head tip.
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kSize);
        // Smooth comet envelope: gentle taper from tail -> intense peak near head (v ~ 0.80) -> soft round nose.
        float along = 0.0f;
        if (v < 0.80f) {
            const float t = v / 0.80f;
            along = std::pow(t, 0.72f);
        } else {
            const float t = (1.0f - v) / 0.20f;
            along = std::sin(std::clamp(t, 0.0f, 1.0f) * PI * 0.5f);
        }
        // Fade outer pixel rows cleanly to 0 to avoid clamp streak artifacts.
        const float vEdge = std::min(1.0f, std::min(v, 1.0f - v) * 14.0f);
        for (int x = 0; x < kSize; ++x) {
            const float du = (static_cast<float>(x) + 0.5f) / static_cast<float>(kSize) * 2.0f - 1.0f;
            const float ad = std::fabs(du);
            float across = 0.0f;
            if (ad < 1.0f) {
                const float e = 1.0f - ad;
                const float softHalo = std::exp(-4.2f * ad * ad) * e * e;
                const float brightCore = std::exp(-18.0f * ad * ad) * e;
                across = std::clamp(softHalo * 0.80f + brightCore * 0.55f, 0.0f, 1.0f);
            }
            const float a = std::clamp(along * across * vEdge, 0.0f, 1.0f);
            const size_t idx = static_cast<size_t>((y * kSize + x) * 4);
            pixels[idx + 0] = 255;
            pixels[idx + 1] = 255;
            pixels[idx + 2] = 255;
            pixels[idx + 3] = static_cast<unsigned char>(std::lround(a * 255.0f));
        }
    }
    Image img{};
    img.data = pixels.data();
    img.width = kSize;
    img.height = kSize;
    img.mipmaps = 1;
    img.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    Texture2D tex = LoadTextureFromImage(img);
    SetTextureFilter(tex, TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(tex, TEXTURE_WRAP_CLAMP);
    return tex;
}
}  // namespace

LaserSystem::LaserSystem(DamageSystem& damageSystem, const Arena* arena,
                         LightingSystem* lighting)
    : damageSystem_(damageSystem), arena_(arena), lighting_(lighting),
      beamRange_(kBeamRange) {
    cylinder_ = GenMeshCylinder(1.0f, 1.0f, 10);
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
    radialGlowTex_ = makeRadialGlowTexture();
    beamGlowTex_ = makeBeamGlowTexture();
    playerOuterMaterial_ = makeBeamMaterial(kPlayerOuterColor, kOuterAlpha);
    aiOuterMaterial_ = makeBeamMaterial(kAiOuterColor, kOuterAlpha);
    playerMidMaterial_ = makeBeamMaterial(kPlayerMidColor, kMidAlpha);
    aiMidMaterial_ = makeBeamMaterial(kAiMidColor, kMidAlpha);
    playerCoreMaterial_ = makeBeamMaterial(kPlayerCoreColor, kCoreAlpha);
    aiCoreMaterial_ = makeBeamMaterial(kAiCoreColor, kCoreAlpha);
}

LaserSystem::~LaserSystem() {
    UnloadMesh(cylinder_);
    if (radialGlowTex_.id != 0) UnloadTexture(radialGlowTex_);
    if (beamGlowTex_.id != 0) UnloadTexture(beamGlowTex_);
    UnloadMaterial(playerOuterMaterial_);
    UnloadMaterial(aiOuterMaterial_);
    UnloadMaterial(playerMidMaterial_);
    UnloadMaterial(aiMidMaterial_);
    UnloadMaterial(playerCoreMaterial_);
    UnloadMaterial(aiCoreMaterial_);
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
        totalDamage += fireBolt(shot.muzzleLeft, shot.aimPoint, shot.source, range,
                                damage, shot.weaponKind, shot.powerChargeTier);
    }
    if (fireRight) {
        totalDamage += fireBolt(shot.muzzleRight, shot.aimPoint, shot.source, range,
                                damage, shot.weaponKind, shot.powerChargeTier);
    }
    if (fireShoulderLeft) {
        totalDamage += fireBolt(shot.muzzleShoulderLeft, shot.aimPoint, shot.source,
                                range, damage, shot.weaponKind, shot.powerChargeTier);
    }
    if (fireShoulderRight) {
        totalDamage += fireBolt(shot.muzzleShoulderRight, shot.aimPoint, shot.source,
                                range, damage, shot.weaponKind, shot.powerChargeTier);
    }
    return totalDamage;
}

void LaserSystem::fireProjectile(const LaserShot& shot) {
    const float range = shot.range > 0.0f ? shot.range : beamRange_;
    const float damage = shot.damage > 0.0f ? shot.damage : kBeamDamage;
    if (shot.fireLeft) {
        spawnProjectileBolt(shot.muzzleLeft, shot.aimPoint, shot.source, range, damage,
                            shot.weaponKind, shot.powerChargeTier);
    }
    if (shot.fireRight) {
        spawnProjectileBolt(shot.muzzleRight, shot.aimPoint, shot.source, range, damage,
                            shot.weaponKind, shot.powerChargeTier);
    }
    if (shot.fireShoulderLeft) {
        spawnProjectileBolt(shot.muzzleShoulderLeft, shot.aimPoint, shot.source, range,
                            damage, shot.weaponKind, shot.powerChargeTier);
    }
    if (shot.fireShoulderRight) {
        spawnProjectileBolt(shot.muzzleShoulderRight, shot.aimPoint, shot.source, range,
                            damage, shot.weaponKind, shot.powerChargeTier);
    }
}

void LaserSystem::spawnProjectileBolt(const Vector3& muzzle, const Vector3& aimPoint,
                                      const Damageable* source, float range, float damage,
                                      LaserWeaponKind weaponKind, int powerChargeTier) {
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
    bolt.weaponKind = weaponKind;
    bolt.powerChargeTier = powerChargeTier;
    lastSpawnedPowerTier_ = powerChargeTier;
    bolts_.push_back(bolt);

    if (flashes_.size() < 64) {
        flashes_.push_back(Flash{muzzle, friendly, true, 0.0f, weaponKind, powerChargeTier});
    }
    if (lighting_ != nullptr && muzzleFlashLightCooldown_ <= 0.0f) {
        const Vector3 flashColor = boltLightColor(friendly, powerChargeTier);
        lighting_->registerPointLight(muzzle, flashColor, 4.0f, 7.5f, false, 0,
                                      false, kMuzzleFlashLifetime);
        muzzleFlashLightCooldown_ = 0.045f;
    }
}

LaserSystem::BeamTrace LaserSystem::traceBeam(const Vector3& muzzle,
                                              const Vector3& aimPoint,
                                              const Damageable* source,
                                              float rangeOverride,
                                              bool includeDebris) const {
    BeamTrace trace{};
    trace.end = muzzle;

    // Direction: from the muzzle toward the aim point (a full 3D aim, so
    // raised/lowered arms and camera pitch are respected).
    Vector3 direction = Vector3Subtract(aimPoint, muzzle);
    if (Vector3LengthSqr(direction) < 1e-8f) return trace;
    direction = Vector3Normalize(direction);

    // --- Raycast: first obstacle or opposing entity along the ray -----------
    // Player shots include transient debris chunks (shootable air rubble),
    // while AI shots / friendly-fire checks / turret steps use the combat-only
    // entity list (~46 robots instead of ~200 entities).
    const Ray ray{muzzle, direction};
    float bestT = rangeOverride > 0.0f ? rangeOverride : beamRange_;
    const auto& candidates =
        includeDebris ? damageSystem_.raycastEntities()
                      : damageSystem_.raycastCombatEntities();
    for (Damageable* entity : candidates) {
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
        // Avoid floating-point tie-breaks overwriting a destructible BuildingPiece
        // hit on CentralTower / WeaponsFactory / MilitaryBase with nullptr.
        const float baseEps = (trace.entity != nullptr) ? 0.08f : 0.0f;
        if (arena_->rayHitBasement(ray, bestT, basementT) && basementT < bestT - baseEps) {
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
        const BeamTrace trace =
            traceBeam(muzzle, shot.aimPoint, shot.source, range, /*includeDebris=*/false);
        return trace.entity != nullptr && trace.entity != shot.source &&
               trace.entity->teamId == shot.source->teamId &&
               damageSystem_.isAlive(*trace.entity);
    };
    return (shot.fireLeft && hitsAlly(shot.muzzleLeft)) ||
           (shot.fireRight && hitsAlly(shot.muzzleRight)) ||
           (shot.fireShoulderLeft && hitsAlly(shot.muzzleShoulderLeft)) ||
           (shot.fireShoulderRight && hitsAlly(shot.muzzleShoulderRight));
}

void LaserSystem::playImpactSound(const Damageable& /*target*/, RobotPart part,
                                  bool hadShield, LaserWeaponKind weaponKind,
                                  const Vector3& impactPoint) const {
    if (sound_ == nullptr) return;
    if (hadShield) {
        const WeaponSound sfx = (weaponKind == LaserWeaponKind::Rifle)
                                    ? WeaponSound::RifleShieldHit
                                    : WeaponSound::HandgunShieldHit;
        sound_->playWeapon(sfx, impactPoint, false);
    } else if (part != RobotPart::None) {
        const WeaponSound sfx = (weaponKind == LaserWeaponKind::Rifle)
                                    ? WeaponSound::RifleRobotHit
                                    : WeaponSound::HandgunRobotHit;
        sound_->playWeapon(sfx, impactPoint, false);
    }
}

float LaserSystem::fireBolt(const Vector3& muzzle, const Vector3& aimPoint,
                            const Damageable* source, float range, float damage,
                            LaserWeaponKind weaponKind, int powerChargeTier) {
    const float maxRange = range > 0.0f ? range : beamRange_;
    const float boltDamage = damage > 0.0f ? damage : kBeamDamage;
    const bool includeDebris = (source == nullptr || source->teamId == kPlayerTeam);
    const BeamTrace trace = traceBeam(muzzle, aimPoint, source, maxRange, includeDebris);
    const Vector3& end = trace.end;

    // --- Damage --------------------------------------------------------------
    // The ray test above is the authoritative, instant hit (hitscan): any
    // entity hit here is by construction the opposing robot or a damageable
    // world object (piece, debris chunk). Robot hits carry the struck body
    // section so the damage lands in that section's health pool. The bolt
    // spawned below is purely the visual of this resolved shot in flight.
    float damageDealt = 0.0f;
    if (trace.entity != nullptr && damageSystem_.isAlive(*trace.entity)) {
        const bool hadShield = trace.entity->shield > 0.0f;
        damageSystem_.applyDamage(*trace.entity, boltDamage, end, trace.part);
        playImpactSound(*trace.entity, trace.part, hadShield, weaponKind, end);
        damageDealt = boltDamage;
    }

    // --- Bolt ------------------------------------------------------------------
    const float distance = Vector3Distance(muzzle, end);
    if (distance >= 0.01f) {
        // Friendly shots (player's team) are blue; hostile shots are red
        // (overridden to orange for Lv1 power charge or purple for Lv2).
        const bool friendly = source != nullptr && source->teamId == kPlayerTeam;

        Bolt bolt{};
        bolt.origin = muzzle;  // exactly the current muzzle tip
        bolt.direction = Vector3Scale(Vector3Subtract(end, muzzle), 1.0f / distance);
        bolt.end = end;
        bolt.distance = distance;
        bolt.friendly = friendly;
        bolt.weaponKind = weaponKind;
        bolt.powerChargeTier = powerChargeTier;
        lastSpawnedPowerTier_ = powerChargeTier;
        // Anything closer than max range clipped the ray (robot, building
        // piece, arena wall) — burst there when the bolt arrives.
        bolt.impact = trace.distance < maxRange - 0.5f;
        bolts_.push_back(bolt);

        if (flashes_.size() < 64) {
            flashes_.push_back(Flash{muzzle, friendly, true, 0.0f, weaponKind, powerChargeTier});
        }
        // Matching flash light: throttled so 100/s rotary gatling bolts don't
        // spam dynamic point lights every millisecond.
        if (lighting_ != nullptr && muzzleFlashLightCooldown_ <= 0.0f) {
            const Vector3 flashColor = boltLightColor(friendly, powerChargeTier);
            lighting_->registerPointLight(muzzle, flashColor, 4.0f, 7.5f, false, 0,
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
          const float step = boltSpeedFor(bolt.weaponKind) * dt;
          const float nextTraveled = std::min(bolt.distance, prevTraveled + step);

          if (bolt.projectile && step > 1e-5f) {
              const Vector3 segStart =
                  Vector3Add(bolt.origin, Vector3Scale(bolt.direction, prevTraveled));
              const float segLen = nextTraveled - prevTraveled;
              const Vector3 segAim =
                  Vector3Add(segStart, Vector3Scale(bolt.direction, segLen));
              const BeamTrace hit =
                  traceBeam(segStart, segAim, bolt.source, segLen, /*includeDebris=*/false);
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
                      const bool hadShield = hitEntity->shield > 0.0f;
                      damageSystem_.applyDamage(*hitEntity, bolt.damage, impactPt, hitPart);
                      playImpactSound(*hitEntity, hitPart, hadShield, bolt.weaponKind,
                                      impactPt);
                  }
                  if (flashes_.size() < 64) {
                      flashes_.push_back(Flash{impactPt, bolt.friendly, false, 0.0f,
                                               bolt.weaponKind, bolt.powerChargeTier});
                  }
                  if (lighting_ != nullptr && impactFlashLightCooldown_ <= 0.0f) {
                      const Vector3 flashColor = boltLightColor(bolt.friendly, bolt.powerChargeTier);
                      lighting_->registerPointLight(impactPt, flashColor, 6.0f, 10.5f,
                                                    false, 0, false, kImpactLifetime);
                      impactFlashLightCooldown_ = 0.045f;
                  }
                  bolts_.erase(bolts_.begin() + static_cast<long>(i));
                  continue;
              }
          }

          bolt.traveled = nextTraveled;
          if (bolt.traveled >= bolt.distance) {
              if (bolt.impact) {
                  if (flashes_.size() < 64) {
                      flashes_.push_back(Flash{bolt.end, bolt.friendly, false, 0.0f,
                                               bolt.weaponKind, bolt.powerChargeTier});
                  }
                  // Impact flash light where the bolt detonates (throttled for gatlings).
                  if (lighting_ != nullptr && impactFlashLightCooldown_ <= 0.0f) {
                      const Vector3 flashColor = boltLightColor(bolt.friendly, bolt.powerChargeTier);
                      lighting_->registerPointLight(bolt.end, flashColor, 6.0f, 10.5f,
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

void LaserSystem::draw(const Vector3& cameraPos) const {
    if (bolts_.empty() && flashes_.empty()) return;

    // Additive blending with depth-write disabled so nested energy layers and
    // soft bloom halos never self-occlude or leave sharp polygon seams.
    // All bolt plasma sheaths, white-hot inner cores, and crossed star flares
    // share ONE batched RL_QUADS draw call (0 per-bolt DrawMesh calls even
    // during 150-bolt multi-robot + Titan gatling firefights).
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    rlDisableBackfaceCulling();

    if (beamGlowTex_.id != 0) {
        rlDrawRenderBatchActive();
        rlActiveTextureSlot(0);
        rlSetTexture(beamGlowTex_.id);
        int emittedQuads = 0;
        const auto ensureBatchRoom = [&](int neededQuads) {
            if (emittedQuads + neededQuads > 900) {
                rlEnd();
                rlDrawRenderBatchActive();
                rlBegin(RL_QUADS);
                emittedQuads = 0;
            }
            emittedQuads += neededQuads;
        };
        rlCheckRenderBatchLimit(960 * 4);
        rlBegin(RL_QUADS);

        for (const Bolt& bolt : bolts_) {
            const BoltDimensions dim = dimensionsFor(bolt.weaponKind);
            const float headDist = std::min(bolt.traveled, bolt.distance);
            const float tailDist = std::max(0.0f, headDist - dim.length);
            const float length = headDist - tailDist;
            if (length < 0.01f) continue;

            ensureBatchRoom(3);
            // Extend the soft feathered aura slightly past tail & nose so the
            // glow smoothly wraps both ends of the plasma slug.
            const float extTail = std::max(0.0f, tailDist - dim.length * 0.24f);
            const float extHead = std::min(bolt.distance, headDist + dim.length * 0.14f);
            const Vector3 rTail = Vector3Add(bolt.origin, Vector3Scale(bolt.direction, extTail));
            const Vector3 rHead = Vector3Add(bolt.origin, Vector3Scale(bolt.direction, extHead));

            const Vector3 head = Vector3Add(bolt.origin, Vector3Scale(bolt.direction, headDist));
            const float coreLen = length * 0.88f;
            const Vector3 coreTail = Vector3Subtract(head, Vector3Scale(bolt.direction, coreLen));

            Color outerC{}, midC{}, coreC{};
            boltPalette(bolt.friendly, bolt.powerChargeTier, outerC, midC, coreC);
            const float auraBoost = bolt.powerChargeTier >= 2 ? 1.08f
                                    : (bolt.powerChargeTier == 1 ? 1.04f : 1.0f);

            // 1. Soft colored bloom sheath (kept compact on power-charged bolts)
            emitBeamRibbon(rTail, rHead, cameraPos, dim.glowRadius * 4.6f * auraBoost,
                           scaleAlpha(outerC, bolt.powerChargeTier > 0 ? 0.60f : 0.64f));
            // 2. Luminous mid plasma sheath
            emitBeamRibbon(rTail, rHead, cameraPos, dim.glowRadius * 1.95f * auraBoost,
                           scaleAlpha(midC, 0.86f));
            // 3. Incandescent white-hot inner plasma core (replaces 3 DrawMesh cylinders)
            emitBeamRibbon(coreTail, head, cameraPos, dim.coreRadius * 2.1f,
                           scaleAlpha(coreC, 0.98f));
        }

        // Crisp 4-point crossed lens-flare spikes on fresh muzzle flashes & impacts.
        for (const Flash& flash : flashes_) {
            const float life = flash.muzzle ? kMuzzleFlashLifetime : kImpactLifetime;
            const float t = std::min(flash.age / life, 1.0f);
            if (t >= 0.78f) continue;
            ensureBatchRoom(2);
            const float fade = 1.0f - (t / 0.78f);
            const float starAlpha = fade * fade * 0.78f;
            const BoltDimensions dim = dimensionsFor(flash.weaponKind);
            const float baseR =
                (flash.muzzle ? kMuzzleFlashRadius * (0.85f + 0.55f * t)
                              : (0.22f + kImpactRadius * 0.85f * t)) * dim.flashScale;

            Vector3 toCam = Vector3Subtract(cameraPos, flash.position);
            if (Vector3LengthSqr(toCam) < 1e-6f) continue;
            toCam = Vector3Normalize(toCam);
            const Vector3 refUp = (std::fabs(toCam.y) > 0.92f)
                                      ? Vector3{1.0f, 0.0f, 0.0f}
                                      : Vector3{0.0f, 1.0f, 0.0f};
            const Vector3 right = Vector3Normalize(Vector3CrossProduct(refUp, toCam));
            const Vector3 up = Vector3Normalize(Vector3CrossProduct(toCam, right));

            Color fOuter{}, fMid{}, fCore{};
            boltPalette(flash.friendly, flash.powerChargeTier, fOuter, fMid, fCore);
            const Color spikeCol = scaleAlpha(fMid, starAlpha);
            const float spikeHalfLen = baseR * (flash.muzzle ? 2.15f : 2.35f);
            const float spikeHalfW = baseR * 0.24f;
            emitBillboardQuad(flash.position, right, up, spikeHalfLen, spikeHalfW, spikeCol);
            emitBillboardQuad(flash.position, up, Vector3Negate(right),
                              spikeHalfLen * 0.78f, spikeHalfW * 0.90f, spikeCol);
        }

        rlEnd();
        rlDrawRenderBatchActive();
    }

    // 3. Soft camera-facing radial bloom halos for comet heads, muzzle pops,
    //    and expanding impact bursts (batched with radialGlowTex_).
    if (radialGlowTex_.id != 0) {
        rlActiveTextureSlot(0);
        rlSetTexture(radialGlowTex_.id);
        const int maxQuads = static_cast<int>(bolts_.size() * 2 + flashes_.size() * 3);
        rlCheckRenderBatchLimit(maxQuads * 4);
        rlBegin(RL_QUADS);

        const auto basisFor = [&](const Vector3& pos, Vector3& rightOut, Vector3& upOut) {
            Vector3 toCam = Vector3Subtract(cameraPos, pos);
            if (Vector3LengthSqr(toCam) < 1e-6f) {
                rightOut = Vector3{1.0f, 0.0f, 0.0f};
                upOut = Vector3{0.0f, 1.0f, 0.0f};
                return;
            }
            toCam = Vector3Normalize(toCam);
            const Vector3 refUp = (std::fabs(toCam.y) > 0.92f)
                                      ? Vector3{1.0f, 0.0f, 0.0f}
                                      : Vector3{0.0f, 1.0f, 0.0f};
            rightOut = Vector3Normalize(Vector3CrossProduct(refUp, toCam));
            upOut = Vector3Normalize(Vector3CrossProduct(toCam, rightOut));
        };

        for (const Bolt& bolt : bolts_) {
            const BoltDimensions dim = dimensionsFor(bolt.weaponKind);
            const float headDist = std::min(bolt.traveled, bolt.distance);
            const Vector3 head = Vector3Add(bolt.origin, Vector3Scale(bolt.direction, headDist));
            Vector3 right{}, up{};
            basisFor(head, right, up);

            Color outerC{}, midC{}, coreC{};
            boltPalette(bolt.friendly, bolt.powerChargeTier, outerC, midC, coreC);
            const float headBoost = bolt.powerChargeTier >= 2 ? 1.06f
                                    : (bolt.powerChargeTier == 1 ? 1.03f : 1.0f);

            // Soft colored comet halo around the leading edge
            const float outerR = dim.glowRadius * 4.4f * headBoost;
            emitBillboardQuad(head, right, up, outerR, outerR,
                              scaleAlpha(outerC, bolt.powerChargeTier > 0 ? 0.62f : 0.78f));
            // Intense white-hot pinpoint flare at the bolt tip
            const float coreR = dim.coreRadius * 4.6f;
            emitBillboardQuad(head, right, up, coreR, coreR, scaleAlpha(coreC, 0.92f));
        }

        for (const Flash& flash : flashes_) {
            const float life = flash.muzzle ? kMuzzleFlashLifetime : kImpactLifetime;
            const float t = std::min(flash.age / life, 1.0f);
            const float fade = 1.0f - t;
            const float softFade = fade * std::sqrt(fade);
            const BoltDimensions dim = dimensionsFor(flash.weaponKind);

            const float radius =
                (flash.muzzle ? kMuzzleFlashRadius * (0.65f + 0.55f * t)
                              : (0.16f + (kImpactRadius - 0.16f) * std::sqrt(t))) *
                dim.flashScale;

            Vector3 right{}, up{};
            basisFor(flash.position, right, up);

            Color outerC{}, midC{}, coreC{};
            boltPalette(flash.friendly, flash.powerChargeTier, outerC, midC, coreC);

            // Wide soft colored bloom -> bright mid halo -> incandescent heart
            emitBillboardQuad(flash.position, right, up, radius * 2.15f, radius * 2.15f,
                              scaleAlpha(outerC, 0.68f * softFade));
            emitBillboardQuad(flash.position, right, up, radius * 1.15f, radius * 1.15f,
                              scaleAlpha(midC, 0.82f * softFade));
            emitBillboardQuad(flash.position, right, up, radius * 0.52f, radius * 0.52f,
                              scaleAlpha(coreC, 0.95f * fade * fade));
        }

        rlEnd();
        rlDrawRenderBatchActive();
        rlSetTexture(rlGetTextureIdDefault());
    }

    rlEnableBackfaceCulling();
    rlEnableDepthMask();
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

void LaserSystem::emitBeamRibbon(const Vector3& tail, const Vector3& head,
                                 const Vector3& cameraPos, float halfWidth,
                                 const Color& color) {
    const Vector3 seg = Vector3Subtract(head, tail);
    const float lenSq = Vector3LengthSqr(seg);
    if (lenSq < 1e-6f) return;
    const Vector3 dir = Vector3Scale(seg, 1.0f / std::sqrt(lenSq));
    const Vector3 mid = Vector3Scale(Vector3Add(tail, head), 0.5f);
    Vector3 toCam = Vector3Subtract(cameraPos, mid);
    if (Vector3LengthSqr(toCam) < 1e-6f) return;
    toCam = Vector3Normalize(toCam);

    Vector3 side = Vector3CrossProduct(dir, toCam);
    const float sideLenSq = Vector3LengthSqr(side);
    if (sideLenSq < 1e-5f) {
        // Looking nearly straight down the bolt axis; fall back to any perpendicular axis.
        const Vector3 fallback = (std::fabs(dir.y) > 0.9f)
                                     ? Vector3{1.0f, 0.0f, 0.0f}
                                     : Vector3{0.0f, 1.0f, 0.0f};
        side = Vector3Normalize(Vector3CrossProduct(dir, fallback));
    } else {
        side = Vector3Scale(side, 1.0f / std::sqrt(sideLenSq));
    }
    const Vector3 s = Vector3Scale(side, halfWidth);

    const Vector3 tL = Vector3Subtract(tail, s);
    const Vector3 tR = Vector3Add(tail, s);
    const Vector3 hR = Vector3Add(head, s);
    const Vector3 hL = Vector3Subtract(head, s);

    rlColor4ub(color.r, color.g, color.b, color.a);
    rlTexCoord2f(0.0f, 0.0f); rlVertex3f(tL.x, tL.y, tL.z);
    rlTexCoord2f(1.0f, 0.0f); rlVertex3f(tR.x, tR.y, tR.z);
    rlTexCoord2f(1.0f, 1.0f); rlVertex3f(hR.x, hR.y, hR.z);
    rlTexCoord2f(0.0f, 1.0f); rlVertex3f(hL.x, hL.y, hL.z);
}

void LaserSystem::emitBillboardQuad(const Vector3& position, const Vector3& right,
                                    const Vector3& up, float halfW, float halfH,
                                    const Color& color) {
    const Vector3 rx = Vector3Scale(right, halfW);
    const Vector3 uy = Vector3Scale(up, halfH);

    const Vector3 bl = Vector3Subtract(Vector3Subtract(position, rx), uy);
    const Vector3 br = Vector3Subtract(Vector3Add(position, rx), uy);
    const Vector3 tr = Vector3Add(Vector3Add(position, rx), uy);
    const Vector3 tl = Vector3Add(Vector3Subtract(position, rx), uy);

    rlColor4ub(color.r, color.g, color.b, color.a);
    rlTexCoord2f(0.0f, 1.0f); rlVertex3f(bl.x, bl.y, bl.z);
    rlTexCoord2f(1.0f, 1.0f); rlVertex3f(br.x, br.y, br.z);
    rlTexCoord2f(1.0f, 0.0f); rlVertex3f(tr.x, tr.y, tr.z);
    rlTexCoord2f(0.0f, 0.0f); rlVertex3f(tl.x, tl.y, tl.z);
}
