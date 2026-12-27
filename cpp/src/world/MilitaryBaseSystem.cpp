#include "world/MilitaryBaseSystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "ai/TacticalMap.hpp"
#include "core/MatchConfig.hpp"
#include "math/Geom.hpp"
#include "weapons/LaserSystem.hpp"
#include "world/Arena.hpp"
#include "world/DebrisSystem.hpp"

namespace {
// Industrial military fortress palette (dark slate concrete, armored gunmetal,
// warning crimson, foundry ember, and fusion reactor cyan).
constexpr Color kWallConcrete{78, 82, 88, 255};
constexpr Color kWallArmor{52, 58, 68, 255};
constexpr Color kDarkSteel{36, 42, 50, 255};
constexpr Color kTowerConcrete{86, 90, 96, 255};
constexpr Color kFactorySteel{64, 70, 80, 255};
constexpr Color kFactoryTrim{96, 102, 112, 255};
constexpr Color kHazardYellow{214, 166, 38, 255};
constexpr Color kCrimsonGlow{255, 58, 46, 255};
constexpr Color kAmberGlow{255, 162, 52, 255};
constexpr Color kFusionCyan{72, 218, 255, 255};
constexpr Color kHqWall{74, 82, 94, 255};
constexpr Color kHqFloor{98, 104, 112, 255};
constexpr Color kHqRamp{114, 118, 124, 255};
constexpr Color kTarmac{56, 58, 62, 255};

float wrapAngle(float a) { return std::atan2(std::sin(a), std::cos(a)); }

/** Compute linear height along an HQ ramp slab at world z. */
float rampHeightAtZ(const MilitaryBaseSystem::RampSlab& r, float z) {
    const float span = r.zEnd - r.zStart;
    if (std::fabs(span) < 1e-4f) return r.yStart;
    const float t = std::clamp((z - r.zStart) / span, 0.0f, 1.0f);
    return r.yStart + (r.yEnd - r.yStart) * t;
}

/** Compute outward unit normal on the face of an axis-aligned box at `pt`. */
Vector3 boxFaceNormalAt(const BoundingBox& box, const Vector3& pt) {
    const float dMinX = std::fabs(pt.x - box.min.x);
    const float dMaxX = std::fabs(pt.x - box.max.x);
    const float dMinY = std::fabs(pt.y - box.min.y);
    const float dMaxY = std::fabs(pt.y - box.max.y);
    const float dMinZ = std::fabs(pt.z - box.min.z);
    const float dMaxZ = std::fabs(pt.z - box.max.z);
    float best = dMinX;
    Vector3 n{-1.0f, 0.0f, 0.0f};
    if (dMaxX < best) { best = dMaxX; n = Vector3{1.0f, 0.0f, 0.0f}; }
    if (dMinY < best) { best = dMinY; n = Vector3{0.0f, -1.0f, 0.0f}; }
    if (dMaxY < best) { best = dMaxY; n = Vector3{0.0f, 1.0f, 0.0f}; }
    if (dMinZ < best) { best = dMinZ; n = Vector3{0.0f, 0.0f, -1.0f}; }
    if (dMaxZ < best) { n = Vector3{0.0f, 0.0f, 1.0f}; }
    return n;
}

/** Exact tilted OBB raycast for one HQ interior ramp slab. */
bool rayHitRamp(const MilitaryBaseSystem::RampSlab& r, const Ray& ray,
                float maxDist, float& bestT, Vector3& bestNormal) {
    const float zMin = std::min(r.zStart, r.zEnd);
    const float zMax = std::max(r.zStart, r.zEnd);
    const float run = zMax - zMin;
    const float rise = r.yEnd - r.yStart;
    const float dz = r.zEnd - r.zStart;
    const float len = std::sqrt(run * run + rise * rise);
    // Angle around X: positive slope along +Z pitches nose up (-X rotation in RH coords).
    const float pitchX = -std::atan2(rise, dz);
    const float thick = 0.7f;
    const Vector3 mid{(r.xMin + r.xMax) * 0.5f,
                      (r.yStart + r.yEnd) * 0.5f - thick * 0.5f,
                      (zMin + zMax) * 0.5f};

    const float cp = std::cos(-pitchX);
    const float sp = std::sin(-pitchX);
    const Vector3 relO = Vector3Subtract(ray.position, mid);
    const Ray localRay{
        Vector3{relO.x, relO.y * cp - relO.z * sp, relO.y * sp + relO.z * cp},
        Vector3{ray.direction.x,
                ray.direction.y * cp - ray.direction.z * sp,
                ray.direction.y * sp + ray.direction.z * cp},
    };
    const BoundingBox box{
        Vector3{-(r.xMax - r.xMin) * 0.5f, -thick * 0.5f, -len * 0.5f},
        Vector3{(r.xMax - r.xMin) * 0.5f, thick * 0.5f, len * 0.5f},
    };
    const float limit = std::min(maxDist, bestT);
    const float t = geom::rayAabb(localRay.position, localRay.direction, box, limit);
    if (t >= 0.0f && t < limit) {
        bestT = t;
        const Vector3 localPt = Vector3Add(localRay.position, Vector3Scale(localRay.direction, t));
        const Vector3 localN = boxFaceNormalAt(box, localPt);
        const float cpi = std::cos(pitchX);
        const float spi = std::sin(pitchX);
        bestNormal = Vector3{
            localN.x,
            localN.y * cpi - localN.z * spi,
            localN.y * spi + localN.z * cpi,
        };
        return true;
    }
    return false;
}
}  // namespace

// --- TurretEntity ------------------------------------------------------------

MilitaryBaseSystem::TurretEntity::TurretEntity(DamageSystem& ds,
                                               const Vector3& pivotWorld, int idx)
    : index(idx), pivot(pivotWorld), damageSystem_(&ds) {
    teamId = kEnemyTeam;
    health = maxHealth = kTurretHealth;
    shield = maxShield = kTurretShield;
    energy = maxEnergy = 100.0f;
    energyRegenRate = 20.0f;
    fireCooldown = 0.35f + 0.17f * static_cast<float>(idx);
    ds.registerEntity(*this);
}

MilitaryBaseSystem::TurretEntity::~TurretEntity() {
    if (damageSystem_ != nullptr) {
        damageSystem_->unregister(*this);
        damageSystem_ = nullptr;
    }
}

void MilitaryBaseSystem::TurretEntity::takeDamage(float amount,
                                                  const Vector3& /*hitPoint*/) {
    if (amount > 0.0f) flashTimer = 0.14f;
    if (health <= 0.0f) destroyed = true;
}

void MilitaryBaseSystem::TurretEntity::takeShieldDamage(float /*absorbed*/,
                                                        const Vector3& /*hitPoint*/) {
    flashTimer = 0.12f;
}

float MilitaryBaseSystem::TurretEntity::rayHit(const Ray& ray, float maxDist,
                                               RobotPart* partOut) const {
    if (destroyed || health <= 0.0f) return -1.0f;
    const BoundingBox box{
        Vector3{pivot.x - 2.3f, pivot.y - 1.4f, pivot.z - 2.3f},
        Vector3{pivot.x + 2.3f, pivot.y + 1.8f, pivot.z + 2.3f},
    };
    const RayCollision col = GetRayCollisionBox(ray, box);
    if (!col.hit || col.distance < 0.0f || col.distance > maxDist) return -1.0f;
    if (partOut != nullptr) *partOut = RobotPart::None;
    return col.distance;
}

bool MilitaryBaseSystem::TurretEntity::rayBounds(Vector3& minOut,
                                                 Vector3& maxOut) const {
    if (destroyed || health <= 0.0f) return false;
    minOut = Vector3{pivot.x - 2.4f, pivot.y - 1.5f, pivot.z - 2.4f};
    maxOut = Vector3{pivot.x + 2.4f, pivot.y + 1.9f, pivot.z + 2.4f};
    return true;
}

// --- MilitaryBaseSystem lifecycle --------------------------------------------

MilitaryBaseSystem::~MilitaryBaseSystem() {
    staticCache_.reset();
    turrets_.clear();
}

void MilitaryBaseSystem::shutdown(LightingSystem* lighting) {
    if (lighting != nullptr) {
        for (int id : lightIds_) {
            if (id >= 0) lighting->unregisterPointLight(id);
        }
    }
    lightIds_.clear();
    staticCache_.reset();
    turrets_.clear();
    solids_.clear();
    solidZones_.clear();
    hqRamps_.clear();
    staticVisuals_.clear();
    orders_.clear();
    footprints_.clear();
    powerCoilAnchors_.clear();
    spec_.enabled = false;
}

void MilitaryBaseSystem::configure(const MilitaryBaseSpec& spec,
                                   DamageSystem& damageSystem,
                                   LightingSystem* lighting) {
    shutdown(lighting);
    spec_ = spec;
    if (!spec_.enabled) return;

    buildGeometry(damageSystem, lighting);
}

void MilitaryBaseSystem::addSolidVisual(const Vector3& minPt, const Vector3& maxPt,
                                        Color color, SurfaceKind surface,
                                        bool blocksNav, bool walkableTop,
                                        bool ceilingBlock) {
    SolidBox sb;
    sb.min = minPt;
    sb.max = maxPt;
    sb.blocksNav = blocksNav;
    sb.walkableTop = walkableTop;
    sb.ceilingBlock = ceilingBlock;
    solids_.push_back(sb);

    VisualBox vb;
    vb.center = Vector3{(minPt.x + maxPt.x) * 0.5f,
                        (minPt.y + maxPt.y) * 0.5f,
                        (minPt.z + maxPt.z) * 0.5f};
    vb.size = Vector3{maxPt.x - minPt.x, maxPt.y - minPt.y, maxPt.z - minPt.z};
    vb.color = color;
    vb.surface = surface;
    staticVisuals_.push_back(vb);
}

void MilitaryBaseSystem::addDecorBox(const Vector3& center, const Vector3& size,
                                     Color color, SurfaceKind surface,
                                     bool emissive, float emissiveScale,
                                     float yaw, float pitch, float taper) {
    VisualBox vb;
    vb.center = center;
    vb.size = size;
    vb.color = color;
    vb.yaw = yaw;
    vb.pitch = pitch;
    vb.emissive = emissive;
    vb.emissiveScale = emissiveScale;
    vb.surface = surface;
    vb.taper = taper;
    staticVisuals_.push_back(vb);
}

void MilitaryBaseSystem::addDecorPrism(const Vector3& center, const Vector3& size,
                                       Color color, SurfaceKind surface,
                                       float taper, float yaw) {
    VisualBox vb;
    vb.center = center;
    vb.size = size;
    vb.color = color;
    vb.yaw = yaw;
    vb.surface = surface;
    vb.isPrism = true;
    vb.taper = taper;
    staticVisuals_.push_back(vb);
}

void MilitaryBaseSystem::buildGeometry(DamageSystem& damageSystem,
                                       LightingSystem* lighting) {
    const float cx = spec_.center.x;
    const float cz = spec_.center.z;
    const float hx = spec_.halfX;
    const float hz = spec_.halfZ;

    // Reinforced military compound tarmac floor + hazard lane markings.
    addDecorBox(Vector3{cx, 0.035f, cz}, Vector3{hx * 2.0f - 2.0f, 0.05f, hz * 2.0f - 2.0f},
                kTarmac, SurfaceKind::Asphalt);
    // Central spine road markings running straight between Front and Rear gates.
    for (float z = cz - hz + 10.0f; z <= cz + hz - 10.0f; z += 14.0f) {
        addDecorBox(Vector3{cx, 0.068f, z}, Vector3{0.55f, 0.02f, 5.5f},
                    kHazardYellow, SurfaceKind::Default);
    }
    for (const float side : {-1.0f, 1.0f}) {
        addDecorBox(Vector3{cx + side * 12.0f, 0.068f, cz},
                    Vector3{0.45f, 0.02f, hz * 2.0f - 16.0f},
                    kHazardYellow, SurfaceKind::Default);
    }

    const auto buildZone = [&](auto&& fn) {
        const size_t beginIdx = solids_.size();
        fn();
        const size_t endIdx = solids_.size();
        if (endIdx <= beginIdx) return;
        BoundingBox box{solids_[beginIdx].min, solids_[beginIdx].max};
        for (size_t i = beginIdx + 1; i < endIdx; ++i) {
            box.min.x = std::min(box.min.x, solids_[i].min.x);
            box.min.y = std::min(box.min.y, solids_[i].min.y);
            box.min.z = std::min(box.min.z, solids_[i].min.z);
            box.max.x = std::max(box.max.x, solids_[i].max.x);
            box.max.y = std::max(box.max.y, solids_[i].max.y);
            box.max.z = std::max(box.max.z, solids_[i].max.z);
        }
        solidZones_.push_back(SolidZone{box, beginIdx, endIdx});
    };

    buildZone([&]() { buildPerimeterAndTowers(damageSystem, lighting); });
    buildZone([&]() { buildSmallFactory(lighting); });
    buildZone([&]() { buildMediumFactory(lighting); });
    buildZone([&]() { buildLargeFactory(lighting); });
    buildZone([&]() { buildPowerStation(lighting); });
    buildZone([&]() { buildHeadquarters(lighting); });

    // 4 high-mast industrial floodlights illuminating the central spine road,
    // factory rollout aprons, power yard, and HQ facade at night.
    if (lighting != nullptr) {
        const Vector3 floodCoords[4] = {
            Vector3{-28.0f, 26.0f, 405.0f},  // SE Small Factory / Spine yard
            Vector3{ 32.0f, 26.0f, 412.0f},  // SW Medium Factory apron
            Vector3{-42.0f, 28.0f, 520.0f},  // NE Power Station / HQ north plaza
            Vector3{ 28.0f, 30.0f, 518.0f},  // NW Large Titan Factory apron
        };
        for (const Vector3& fp : floodCoords) {
            // Floodlight mast pole + glowing halogen lamp head.
            addDecorBox(Vector3{fp.x, fp.y * 0.5f, fp.z}, Vector3{0.9f, fp.y, 0.9f},
                        kDarkSteel, SurfaceKind::Metal);
            addDecorBox(Vector3{fp.x, fp.y + 0.5f, fp.z}, Vector3{2.4f, 0.7f, 2.4f},
                        Color{235, 242, 255, 255}, SurfaceKind::Default, true, 2.2f);
            const int lid = lighting->registerPointLight(
                fp, Vector3{0.85f, 0.92f, 1.0f}, 3.6f, 82.0f, false, 0, true);
            if (lid >= 0) lightIds_.push_back(lid);
        }
    }
}

void MilitaryBaseSystem::buildPerimeterAndTowers(DamageSystem& damageSystem,
                                                 LightingSystem* lighting) {
    const float cx = spec_.center.x;
    const float cz = spec_.center.z;
    const float xMin = cx - spec_.halfX;
    const float xMax = cx + spec_.halfX;
    const float zMin = cz - spec_.halfZ;  // Front (South) wall: +358
    const float zMax = cz + spec_.halfZ;  // Rear (North) wall: +578
    const float wH = spec_.wallHeight;    // 14u
    const float wT = spec_.wallThickness; // 4.5u
    const float gHalf = spec_.gateOpeningHalfW;  // 9.0u -> 18u opening
    const float gH = spec_.gateClearHeight;      // 18.5u clear height

    // --- 1. Fortified Perimeter Walls (leaving 18u openings for Front & Rear gates) ---
    // Front wall (South, z = zMin): West & East wings flanking Front Gate.
    addSolidVisual(Vector3{xMin, 0.0f, zMin - wT * 0.5f},
                   Vector3{cx - gHalf, wH, zMin + wT * 0.5f}, kWallConcrete);
    addSolidVisual(Vector3{cx + gHalf, 0.0f, zMin - wT * 0.5f},
                   Vector3{xMax, wH, zMin + wT * 0.5f}, kWallConcrete);
    // Rear wall (North, z = zMax): West & East wings flanking Rear Gate.
    addSolidVisual(Vector3{xMin, 0.0f, zMax - wT * 0.5f},
                   Vector3{cx - gHalf, wH, zMax + wT * 0.5f}, kWallConcrete);
    addSolidVisual(Vector3{cx + gHalf, 0.0f, zMax - wT * 0.5f},
                   Vector3{xMax, wH, zMax + wT * 0.5f}, kWallConcrete);
    // East & West full perimeter walls.
    addSolidVisual(Vector3{xMin - wT * 0.5f, 0.0f, zMin},
                   Vector3{xMin + wT * 0.5f, wH, zMax}, kWallConcrete);
    addSolidVisual(Vector3{xMax - wT * 0.5f, 0.0f, zMin},
                   Vector3{xMax + wT * 0.5f, wH, zMax}, kWallConcrete);

    // Heavy dark-steel armored parapet caps (solid to block laser fire over the
    // wall lip) & exterior buttress ribs along all 4 walls.
    const auto addWallDetailsX = [&](float zWall, float outSign) {
        addSolidVisual(Vector3{xMin, wH, zWall - (wT + 1.0f) * 0.5f},
                       Vector3{cx - gHalf, wH + 1.6f, zWall + (wT + 1.0f) * 0.5f},
                       kWallArmor, SurfaceKind::Metal, /*blocksNav=*/false);
        addSolidVisual(Vector3{cx + gHalf, wH, zWall - (wT + 1.0f) * 0.5f},
                       Vector3{xMax, wH + 1.6f, zWall + (wT + 1.0f) * 0.5f},
                       kWallArmor, SurfaceKind::Metal, /*blocksNav=*/false);
        for (float x = xMin + 18.0f; x <= xMax - 18.0f; x += 20.0f) {
            if (std::fabs(x - cx) < gHalf + 12.0f) continue;
            addDecorBox(Vector3{x, wH * 0.48f, zWall + outSign * (wT * 0.5f + 0.75f)},
                        Vector3{2.2f, wH * 0.96f, 1.5f}, kDarkSteel, SurfaceKind::Metal);
            addDecorBox(Vector3{x, wH - 1.2f, zWall + outSign * (wT * 0.5f + 1.55f)},
                        Vector3{1.4f, 0.45f, 0.25f}, kCrimsonGlow, SurfaceKind::Default, true, 1.5f);
        }
    };
    addWallDetailsX(zMin, -1.0f);
    addWallDetailsX(zMax, 1.0f);

    const auto addWallDetailsZ = [&](float xWall, float outSign) {
        addSolidVisual(Vector3{xWall - (wT + 1.0f) * 0.5f, wH, zMin},
                       Vector3{xWall + (wT + 1.0f) * 0.5f, wH + 1.6f, zMax},
                       kWallArmor, SurfaceKind::Metal, /*blocksNav=*/false);
        for (float z = zMin + 18.0f; z <= zMax - 18.0f; z += 22.0f) {
            addDecorBox(Vector3{xWall + outSign * (wT * 0.5f + 0.75f), wH * 0.48f, z},
                        Vector3{1.5f, wH * 0.96f, 2.2f}, kDarkSteel, SurfaceKind::Metal);
            addDecorBox(Vector3{xWall + outSign * (wT * 0.5f + 1.55f), wH - 1.2f, z},
                        Vector3{0.25f, 0.45f, 1.4f}, kCrimsonGlow, SurfaceKind::Default, true, 1.5f);
        }
    };
    addWallDetailsZ(xMin, -1.0f);
    addWallDetailsZ(xMax, 1.0f);

    // --- 2. Fortified Front & Rear Gatehouses + Animated Blast Gates ---
    const float gateZs[2] = {zMin, zMax};
    for (int g = 0; g < 2; ++g) {
        BlastGate& gate = gates_[static_cast<size_t>(g)];
        gate.center = Vector3{cx, 0.0f, gateZs[g]};
        gate.openingHalfW = gHalf;
        gate.clearHeight = gH;
        gate.thickness = 2.6f;
        gate.openFrac = 0.0f;
        gate.isFront = (g == 0);

        // Massive overhead armored gatehouse lintel spanning above y = 18.5..23.8u.
        addSolidVisual(Vector3{cx - gHalf - 2.0f, gH, gateZs[g] - 3.6f},
                       Vector3{cx + gHalf + 2.0f, gH + 5.2f, gateZs[g] + 3.6f},
                       kWallArmor, SurfaceKind::Metal, /*blocksNav=*/false,
                       /*walkableTop=*/false, /*ceilingBlock=*/true);
        // Crimson warning light bars across front & rear lintels.
        const float faceSign = (g == 0) ? -1.0f : 1.0f;
        addDecorBox(Vector3{cx, gH + 1.2f, gateZs[g] + faceSign * 3.75f},
                    Vector3{gHalf * 1.85f, 0.65f, 0.35f}, kCrimsonGlow,
                    SurfaceKind::Default, true, 1.8f);
        addDecorBox(Vector3{cx, gH + 3.6f, gateZs[g] + faceSign * 3.75f},
                    Vector3{gHalf * 1.40f, 0.45f, 0.35f}, kHazardYellow,
                    SurfaceKind::Metal);
        // Overhead steel gantry ribs above the gatehouse.
        for (const float gx : {-7.0f, 0.0f, 7.0f}) {
            addDecorBox(Vector3{cx + gx, gH + 6.4f, gateZs[g]},
                        Vector3{1.4f, 2.4f, 5.2f}, kDarkSteel, SurfaceKind::Metal);
        }
        if (lighting != nullptr) {
            const int lid = lighting->registerPointLight(
                Vector3{cx, gH - 1.2f, gateZs[g] + faceSign * 5.0f},
                Vector3{1.0f, 0.32f, 0.22f}, 2.4f, 34.0f, false, 0, true);
            if (lid >= 0) lightIds_.push_back(lid);
        }
    }

    // --- 3. 8 Fortified Guard Towers (2 flanking Front Gate, 2 flanking Rear Gate, 4 Corners) ---
    const Vector3 towerPositions[8] = {
        Vector3{cx - gHalf - 6.5f, 0.0f, zMin},  // 0: Front Gate East
        Vector3{cx + gHalf + 6.5f, 0.0f, zMin},  // 1: Front Gate West
        Vector3{cx - gHalf - 6.5f, 0.0f, zMax},  // 2: Rear Gate East
        Vector3{cx + gHalf + 6.5f, 0.0f, zMax},  // 3: Rear Gate West
        Vector3{xMin, 0.0f, zMin},               // 4: SE Corner
        Vector3{xMax, 0.0f, zMin},               // 5: SW Corner
        Vector3{xMin, 0.0f, zMax},               // 6: NE Corner
        Vector3{xMax, 0.0f, zMax},               // 7: NW Corner
    };

    constexpr float kTowerHalf = 5.4f;
    constexpr float kTowerH = 22.0f;
    for (int i = 0; i < 8; ++i) {
        const Vector3& tp = towerPositions[i];
        // Solid reinforced tower shaft.
        addSolidVisual(Vector3{tp.x - kTowerHalf, 0.0f, tp.z - kTowerHalf},
                       Vector3{tp.x + kTowerHalf, kTowerH, tp.z + kTowerHalf},
                       kTowerConcrete, SurfaceKind::Concrete);
        // Heavy armored lower plinth skirt + upper cantilevered parapet collar
        // (solid so lasers and downward turret shots cannot clip through them).
        const float plinthHalf = kTowerHalf * 1.12f;
        addSolidVisual(Vector3{tp.x - plinthHalf, 0.0f, tp.z - plinthHalf},
                       Vector3{tp.x + plinthHalf, 6.0f, tp.z + plinthHalf},
                       kWallArmor, SurfaceKind::Metal, /*blocksNav=*/false);
        const float collarHalf = kTowerHalf * 1.10f;
        addSolidVisual(Vector3{tp.x - collarHalf, kTowerH - 2.6f, tp.z - collarHalf},
                       Vector3{tp.x + collarHalf, kTowerH - 0.5f, tp.z + collarHalf},
                       kDarkSteel, SurfaceKind::Metal, /*blocksNav=*/false);
        // Rounded 8-sided armored corner bastion drums + crimson perimeter warning band.
        for (const float sx : {-1.0f, 1.0f}) {
            for (const float sz : {-1.0f, 1.0f}) {
                addDecorPrism(Vector3{tp.x + sx * (kTowerHalf + 0.15f), kTowerH * 0.5f,
                                      tp.z + sz * (kTowerHalf + 0.15f)},
                              Vector3{2.1f, kTowerH, 2.1f}, kDarkSteel, SurfaceKind::FacadeTrim, 0.96f);
            }
        }
        addDecorPrism(Vector3{tp.x, kTowerH + 0.4f, tp.z},
                      Vector3{kTowerHalf * 2.18f, 1.1f, kTowerHalf * 2.18f},
                      kWallArmor, SurfaceKind::FacadeTrim, 0.88f);
        addDecorBox(Vector3{tp.x, kTowerH - 2.6f, tp.z},
                    Vector3{kTowerHalf * 2.12f, 0.45f, kTowerHalf * 2.12f},
                    kCrimsonGlow, SurfaceKind::Default, true, 1.7f);
        // Elevated armored turret mounting pedestal atop the tower deck (solid,
        // giving barrels clean downward firing clearance over the tower roof lip
        // while solidly blocking steep shots straight through the tower itself).
        addSolidVisual(Vector3{tp.x - 1.9f, kTowerH, tp.z - 1.9f},
                       Vector3{tp.x + 1.9f, kTowerH + 2.55f, tp.z + 1.9f},
                       kDarkSteel, SurfaceKind::Metal, /*blocksNav=*/false);

        // Automated Dual-Rifle Turret mounted atop the elevated pedestal.
        const Vector3 pivot{tp.x, kTowerH + 3.55f, tp.z};
        auto turret = std::make_unique<TurretEntity>(damageSystem, pivot, i);
        // Orient outward by default (south for front towers, north for rear).
        turret->yaw = (tp.z < cz) ? PI : 0.0f;
        turrets_.push_back(std::move(turret));
    }
}

void MilitaryBaseSystem::buildSmallFactory(LightingSystem* lighting) {
    // Southeast Quadrant: Small Robot Factory (52u x 42u x 18u, open +X rollout bay).
    const float x0 = -142.0f, x1 = -90.0f;
    const float z0 = 381.0f, z1 = 423.0f;
    const float h = 18.0f;
    const float wallT = 3.0f;
    const float bayHalfZ = 6.2f;  // 12.4u clear bay width
    const float bayH = 11.5f;
    const float midZ = (z0 + z1) * 0.5f;  // 402.0f
    smallFactoryPad_ = Vector3{-104.0f, 0.0f, midZ};

    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "SMALL FACTORY", Color{235, 165, 72, 220}});

    // Back (-X), South (-Z), North (+Z) walls + Roof + Front (+X) flanking portal walls.
    addSolidVisual(Vector3{x0, 0.0f, z0}, Vector3{x0 + wallT, h, z1}, kFactorySteel, SurfaceKind::Metal);
    addSolidVisual(Vector3{x0, 0.0f, z0}, Vector3{x1, h, z0 + wallT}, kFactorySteel, SurfaceKind::Metal);
    addSolidVisual(Vector3{x0, 0.0f, z1 - wallT}, Vector3{x1, h, z1}, kFactorySteel, SurfaceKind::Metal);
    addSolidVisual(Vector3{x1 - wallT, 0.0f, z0}, Vector3{x1, h, midZ - bayHalfZ}, kFactorySteel, SurfaceKind::Metal);
    addSolidVisual(Vector3{x1 - wallT, 0.0f, midZ + bayHalfZ}, Vector3{x1, h, z1}, kFactorySteel, SurfaceKind::Metal);
    addSolidVisual(Vector3{x1 - wallT, bayH, midZ - bayHalfZ}, Vector3{x1, h, midZ + bayHalfZ},
                   kWallArmor, SurfaceKind::Metal, false, false, true);
    addSolidVisual(Vector3{x0, h - 1.4f, z0}, Vector3{x1, h, z1},
                   kDarkSteel, SurfaceKind::Metal, false, false, true);

    // Rounded 8-sided corner armor drums + sawtooth roof ridges + cylindrical smokestacks
    // + interior automated welder gantry arms hovering over the rollout assembly pad!
    for (const float cxC : {x0, x1}) {
        for (const float czC : {z0, z1}) {
            addDecorPrism(Vector3{cxC, h * 0.5f, czC}, Vector3{4.4f, h + 1.2f, 4.4f},
                          kDarkSteel, SurfaceKind::FacadeTrim, 0.96f);
            addDecorPrism(Vector3{cxC, 1.6f, czC}, Vector3{5.4f, 3.2f, 5.4f},
                          kWallArmor, SurfaceKind::Metal, 0.80f);
        }
    }
    for (int s = 0; s < 3; ++s) {
        const float sx = x0 + 10.0f + static_cast<float>(s) * 15.0f;
        addDecorBox(Vector3{sx, h + 1.8f, midZ}, Vector3{9.0f, 3.6f, (z1 - z0) - 4.0f},
                    kFactoryTrim, SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.72f);
    }
    for (const float sz : {z0 + 8.0f, z1 - 8.0f}) {
        addDecorPrism(Vector3{x0 + 8.0f, h + 6.8f, sz}, Vector3{4.4f, 13.6f, 4.4f},
                      kDarkSteel, SurfaceKind::Metal, 0.78f);
        addDecorPrism(Vector3{x0 + 8.0f, h + 10.5f, sz}, Vector3{4.3f, 1.1f, 4.3f},
                      kHazardYellow, SurfaceKind::FacadeTrim, 1.0f);
        addDecorBox(Vector3{x0 + 8.0f, h + 13.8f, sz}, Vector3{3.6f, 0.6f, 3.6f},
                    kAmberGlow, SurfaceKind::Default, true, 1.7f);
    }
    // Interior overhead assembly gantry & twin articulated robotic welder arms!
    addDecorBox(Vector3{smallFactoryPad_.x, bayH + 1.6f, midZ},
                Vector3{3.2f, 1.4f, (z1 - z0) - 8.0f}, kHazardYellow, SurfaceKind::Metal);
    for (const float wz : {midZ - 4.8f, midZ + 4.8f}) {
        addDecorPrism(Vector3{smallFactoryPad_.x, bayH - 1.2f, wz},
                      Vector3{1.1f, 4.2f, 1.1f}, kDarkSteel, SurfaceKind::Metal, 0.75f);
        addDecorBox(Vector3{smallFactoryPad_.x, bayH - 3.6f, wz + (wz < midZ ? 1.4f : -1.4f)},
                    Vector3{0.7f, 2.8f, 0.7f}, kFactoryTrim, SurfaceKind::Metal,
                    false, 1.0f, 0.0f, wz < midZ ? -0.45f : 0.45f);
    }
    // Hazard stripes & assembly pad glow in rollout portal.
    addDecorBox(Vector3{x1 + 0.35f, bayH + 0.7f, midZ}, Vector3{0.5f, 0.9f, bayHalfZ * 2.0f + 2.0f},
                kHazardYellow, SurfaceKind::Default);
    addDecorBox(Vector3{x1 + 0.45f, bayH + 2.1f, midZ}, Vector3{0.4f, 0.55f, bayHalfZ * 1.6f},
                kAmberGlow, SurfaceKind::Default, true, 1.8f);
    addDecorBox(Vector3{smallFactoryPad_.x, 0.14f, midZ}, Vector3{10.0f, 0.2f, 10.0f},
                kWallArmor, SurfaceKind::Metal);

    if (lighting != nullptr) {
        const int lid = lighting->registerPointLight(
            Vector3{x1 - 4.0f, bayH - 1.5f, midZ},
            Vector3{1.0f, 0.62f, 0.22f}, 2.6f, 34.0f, false, 0, true);
        if (lid >= 0) lightIds_.push_back(lid);
    }
}

void MilitaryBaseSystem::buildMediumFactory(LightingSystem* lighting) {
    // Southwest Quadrant: Bigger Medium Robot Factory (68u x 52u x 23u, open -X rollout bay).
    const float x0 = 58.0f, x1 = 126.0f;
    const float z0 = 386.0f, z1 = 438.0f;
    const float h = 23.0f;
    const float wallT = 3.5f;
    const float bayHalfZ = 7.8f;  // 15.6u clear bay width
    const float bayH = 14.5f;
    const float midZ = (z0 + z1) * 0.5f;  // 412.0f
    mediumFactoryPad_ = Vector3{74.0f, 0.0f, midZ};

    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "MEDIUM FACTORY", Color{240, 128, 56, 220}});

    // Back (+X), South (-Z), North (+Z), Front (-X) portal wings, header & roof.
    addSolidVisual(Vector3{x1 - wallT, 0.0f, z0}, Vector3{x1, h, z1}, kFactorySteel, SurfaceKind::Metal);
    addSolidVisual(Vector3{x0, 0.0f, z0}, Vector3{x1, h, z0 + wallT}, kFactorySteel, SurfaceKind::Metal);
    addSolidVisual(Vector3{x0, 0.0f, z1 - wallT}, Vector3{x1, h, z1}, kFactorySteel, SurfaceKind::Metal);
    addSolidVisual(Vector3{x0, 0.0f, z0}, Vector3{x0 + wallT, h, midZ - bayHalfZ}, kFactorySteel, SurfaceKind::Metal);
    addSolidVisual(Vector3{x0, 0.0f, midZ + bayHalfZ}, Vector3{x0 + wallT, h, z1}, kFactorySteel, SurfaceKind::Metal);
    addSolidVisual(Vector3{x0, bayH, midZ - bayHalfZ}, Vector3{x0 + wallT, h, midZ + bayHalfZ},
                   kWallArmor, SurfaceKind::Metal, false, false, true);
    addSolidVisual(Vector3{x0, h - 1.6f, z0}, Vector3{x1, h, z1},
                   kDarkSteel, SurfaceKind::Metal, false, false, true);

    // Rounded 8-sided corner bastion drums + FacadeTrim ribs + tapered cylindrical chimneys
    // + interior overhead robotic welder assembly bridge!
    for (const float cxC : {x0, x1}) {
        for (const float czC : {z0, z1}) {
            addDecorPrism(Vector3{cxC, h * 0.5f, czC}, Vector3{5.2f, h + 1.5f, 5.2f},
                          kDarkSteel, SurfaceKind::FacadeTrim, 0.96f);
            addDecorPrism(Vector3{cxC, 2.0f, czC}, Vector3{6.2f, 4.0f, 6.2f},
                          kWallArmor, SurfaceKind::Metal, 0.80f);
        }
    }
    for (float rx = x0 + 10.0f; rx <= x1 - 10.0f; rx += 14.0f) {
        addDecorBox(Vector3{rx, h * 0.5f, z0 - 0.8f}, Vector3{2.4f, h, 1.8f}, kDarkSteel, SurfaceKind::FacadeTrim);
        addDecorBox(Vector3{rx, h * 0.5f, z1 + 0.8f}, Vector3{2.4f, h, 1.8f}, kDarkSteel, SurfaceKind::FacadeTrim);
    }
    for (const float sz : {z0 + 11.0f, z1 - 11.0f}) {
        addDecorPrism(Vector3{x1 - 10.0f, h + 9.0f, sz}, Vector3{5.6f, 18.0f, 5.6f},
                      kDarkSteel, SurfaceKind::Metal, 0.76f);
        addDecorPrism(Vector3{x1 - 10.0f, h + 13.5f, sz}, Vector3{5.3f, 1.3f, 5.3f},
                      kHazardYellow, SurfaceKind::FacadeTrim, 1.0f);
        addDecorBox(Vector3{x1 - 10.0f, h + 18.2f, sz}, Vector3{4.4f, 0.7f, 4.4f},
                    kCrimsonGlow, SurfaceKind::Default, true, 1.8f);
    }
    // Interior robotic gantry crane & suspended assembly manipulators
    addDecorBox(Vector3{mediumFactoryPad_.x, bayH + 2.0f, midZ},
                Vector3{3.8f, 1.8f, (z1 - z0) - 10.0f}, kHazardYellow, SurfaceKind::Metal);
    for (const float wz : {midZ - 6.0f, midZ + 6.0f}) {
        addDecorPrism(Vector3{mediumFactoryPad_.x, bayH - 1.5f, wz},
                      Vector3{1.4f, 5.2f, 1.4f}, kDarkSteel, SurfaceKind::Metal, 0.75f);
    }
    // Overhead exterior rollout gantry rail projecting toward central spine road.
    addDecorBox(Vector3{x0 - 4.0f, bayH + 2.8f, midZ}, Vector3{9.0f, 2.2f, bayHalfZ * 2.4f},
                kWallArmor, SurfaceKind::Metal);
    addDecorBox(Vector3{x0 - 0.35f, bayH + 0.8f, midZ}, Vector3{0.5f, 1.0f, bayHalfZ * 2.0f + 2.0f},
                kHazardYellow, SurfaceKind::Default);
    addDecorBox(Vector3{x0 - 0.45f, bayH + 2.4f, midZ}, Vector3{0.4f, 0.65f, bayHalfZ * 1.6f},
                kAmberGlow, SurfaceKind::Default, true, 1.9f);
    addDecorBox(Vector3{mediumFactoryPad_.x, 0.14f, midZ}, Vector3{13.0f, 0.2f, 13.0f},
                kWallArmor, SurfaceKind::Metal);

    if (lighting != nullptr) {
        const int lid = lighting->registerPointLight(
            Vector3{x0 + 5.0f, bayH - 2.0f, midZ},
            Vector3{1.0f, 0.48f, 0.18f}, 3.0f, 40.0f, false, 0, true);
        if (lid >= 0) lightIds_.push_back(lid);
    }
}

void MilitaryBaseSystem::buildLargeFactory(LightingSystem* lighting) {
    // Northwest Quadrant: Colossal Large Robot (Titan) Factory (84u x 66u x 32u, open -X bay).
    const float x0 = 50.0f, x1 = 134.0f;
    const float z0 = 485.0f, z1 = 551.0f;
    const float h = 32.0f;
    const float wallT = 4.2f;
    const float bayHalfZ = 10.5f;  // 21.0u clear Titan rollout portal!
    const float bayH = 20.5f;      // clears 14.8u-tall Large Titans with huge headroom!
    const float midZ = (z0 + z1) * 0.5f;  // 518.0f
    largeFactoryPad_ = Vector3{68.0f, 0.0f, midZ};

    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "LARGE FACTORY", Color{238, 76, 62, 230}});

    addSolidVisual(Vector3{x1 - wallT, 0.0f, z0}, Vector3{x1, h, z1}, kWallArmor, SurfaceKind::Metal);
    addSolidVisual(Vector3{x0, 0.0f, z0}, Vector3{x1, h, z0 + wallT}, kWallArmor, SurfaceKind::Metal);
    addSolidVisual(Vector3{x0, 0.0f, z1 - wallT}, Vector3{x1, h, z1}, kWallArmor, SurfaceKind::Metal);
    addSolidVisual(Vector3{x0, 0.0f, z0}, Vector3{x0 + wallT, h, midZ - bayHalfZ}, kWallArmor, SurfaceKind::Metal);
    addSolidVisual(Vector3{x0, 0.0f, midZ + bayHalfZ}, Vector3{x0 + wallT, h, z1}, kWallArmor, SurfaceKind::Metal);
    addSolidVisual(Vector3{x0, bayH, midZ - bayHalfZ}, Vector3{x0 + wallT, h, midZ + bayHalfZ},
                   kDarkSteel, SurfaceKind::Metal, false, false, true);
    addSolidVisual(Vector3{x0, h - 2.0f, z0}, Vector3{x1, h, z1},
                   kDarkSteel, SurfaceKind::Metal, false, false, true);

    // Rounded colossal 8-sided corner bastion towers + gothic-industrial exo-frame arches
    // + tapered cylindrical blast chimneys + interior Titan gantry cradle!
    for (const float cxC : {x0, x1}) {
        for (const float czC : {z0, z1}) {
            addDecorPrism(Vector3{cxC, h * 0.5f, czC}, Vector3{6.4f, h + 2.4f, 6.4f},
                          kDarkSteel, SurfaceKind::FacadeTrim, 0.94f);
            addDecorPrism(Vector3{cxC, 2.5f, czC}, Vector3{7.8f, 5.0f, 7.8f},
                          kWallArmor, SurfaceKind::Metal, 0.80f);
        }
    }
    for (float rx = x0 + 12.0f; rx <= x1 - 12.0f; rx += 15.0f) {
        addDecorBox(Vector3{rx, h * 0.5f, z0 - 1.2f}, Vector3{3.0f, h + 3.0f, 2.6f},
                    kDarkSteel, SurfaceKind::FacadeTrim);
        addDecorBox(Vector3{rx, h * 0.5f, z1 + 1.2f}, Vector3{3.0f, h + 3.0f, 2.6f},
                    kDarkSteel, SurfaceKind::FacadeTrim);
        addDecorBox(Vector3{rx, h + 2.6f, midZ}, Vector3{3.0f, 2.8f, (z1 - z0) + 4.8f},
                    kFactoryTrim, SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.78f);
    }
    // Colossal dual cylindrical tapered blast chimneys rising to 48u with glowing crimson vents.
    for (const float sz : {z0 + 14.0f, z1 - 14.0f}) {
        addDecorPrism(Vector3{x1 - 14.0f, h + 8.0f, sz}, Vector3{7.6f, 16.0f, 7.6f},
                      kDarkSteel, SurfaceKind::Metal, 0.72f);
        addDecorPrism(Vector3{x1 - 14.0f, h + 12.5f, sz}, Vector3{6.8f, 1.6f, 6.8f},
                      kHazardYellow, SurfaceKind::FacadeTrim, 1.0f);
        addDecorBox(Vector3{x1 - 14.0f, h + 16.4f, sz}, Vector3{5.8f, 0.9f, 5.8f},
                    kCrimsonGlow, SurfaceKind::Default, true, 2.0f);
    }
    // Interior Titan overhead bridge crane & heavy twin hydraulic assembly arms
    addDecorBox(Vector3{largeFactoryPad_.x, bayH + 3.0f, midZ},
                Vector3{4.6f, 2.2f, (z1 - z0) - 12.0f}, kHazardYellow, SurfaceKind::Metal);
    for (const float wz : {midZ - 8.5f, midZ + 8.5f}) {
        addDecorPrism(Vector3{largeFactoryPad_.x, bayH - 1.5f, wz},
                      Vector3{1.9f, 6.8f, 1.9f}, kDarkSteel, SurfaceKind::Metal, 0.72f);
    }
    // Heavy Titan rollout overhead gantry crane & hazard warning fascia.
    addDecorBox(Vector3{x0 - 6.0f, bayH + 3.6f, midZ}, Vector3{13.0f, 3.0f, bayHalfZ * 2.3f},
                kDarkSteel, SurfaceKind::Metal);
    addDecorBox(Vector3{x0 - 0.45f, bayH + 1.1f, midZ}, Vector3{0.6f, 1.3f, bayHalfZ * 2.0f + 3.0f},
                kHazardYellow, SurfaceKind::Default);
    addDecorBox(Vector3{x0 - 0.55f, bayH + 3.2f, midZ}, Vector3{0.5f, 0.85f, bayHalfZ * 1.75f},
                kCrimsonGlow, SurfaceKind::Default, true, 2.0f);
    addDecorBox(Vector3{largeFactoryPad_.x, 0.16f, midZ}, Vector3{18.0f, 0.25f, 18.0f},
                kDarkSteel, SurfaceKind::Metal);

    if (lighting != nullptr) {
        const int lid = lighting->registerPointLight(
            Vector3{x0 + 6.0f, bayH - 2.5f, midZ},
            Vector3{1.0f, 0.30f, 0.18f}, 3.6f, 48.0f, false, 0, true);
        if (lid >= 0) lightIds_.push_back(lid);
    }
}

void MilitaryBaseSystem::buildPowerStation(LightingSystem* lighting) {
    // Northeast Quadrant: Large Fusion Power Station (72u x 56u, stacks up to 42u).
    const float x0 = -150.0f, x1 = -78.0f;
    const float z0 = 504.0f, z1 = 560.0f;
    const float hallH = 26.0f;

    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "POWER STATION", Color{74, 212, 255, 225}});

    // Main reinforced turbine & reactor containment hall.
    addSolidVisual(Vector3{x0, 0.0f, z0 + 14.0f}, Vector3{x1 - 12.0f, hallH, z1},
                   kWallArmor, SurfaceKind::Concrete);
    // Stepped octagonal domed reactor containment cupola atop the hall.
    addDecorPrism(Vector3{(x0 + x1 - 12.0f) * 0.5f, hallH + 3.6f, (z0 + 14.0f + z1) * 0.5f},
                  Vector3{44.0f, 7.2f, 34.0f}, kDarkSteel, SurfaceKind::FacadeTrim, 0.58f);
    addDecorPrism(Vector3{(x0 + x1 - 12.0f) * 0.5f, hallH + 8.2f, (z0 + 14.0f + z1) * 0.5f},
                  Vector3{22.0f, 2.6f, 18.0f}, kFactoryTrim, SurfaceKind::Metal, 0.35f);

    // 3 towering 8-sided hyperbolic-style cooling / plasma exhaust towers.
    for (int i = 0; i < 3; ++i) {
        const float sx = x0 + 12.0f + static_cast<float>(i) * 19.0f;
        const float sz = z1 - 10.0f;
        addDecorPrism(Vector3{sx, hallH + 8.5f, sz}, Vector3{9.2f, 17.0f, 9.2f},
                      kTowerConcrete, SurfaceKind::Concrete, 0.72f);
        addDecorPrism(Vector3{sx, hallH + 17.3f, sz}, Vector3{7.4f, 1.3f, 7.4f},
                      kDarkSteel, SurfaceKind::Metal, 1.08f);
        addDecorBox(Vector3{sx, hallH + 18.1f, sz}, Vector3{5.8f, 0.7f, 5.8f},
                    kFusionCyan, SurfaceKind::Default, true, 2.2f);
    }

    // 4 exposed cylindrical Fusion Capacitor Coils along the South transformer yard.
    for (int c = 0; c < 4; ++c) {
        const float cx = x0 + 10.0f + static_cast<float>(c) * 15.0f;
        const float cz = z0 + 6.5f;
        SolidBox sb;
        sb.min = Vector3{cx - 4.0f, 0.0f, cz - 4.0f};
        sb.max = Vector3{cx + 4.0f, 15.0f, cz + 4.0f};
        solids_.push_back(sb);
        addDecorPrism(Vector3{cx, 7.5f, cz}, Vector3{8.6f, 15.0f, 8.6f},
                      kDarkSteel, SurfaceKind::FacadeTrim, 0.92f);
        addDecorPrism(Vector3{cx, 15.6f, cz}, Vector3{7.2f, 1.8f, 7.2f},
                      kFactoryTrim, SurfaceKind::Metal, 0.45f);
        // Glowing cyan ring bands wrapping each fusion capacitor.
        for (const float ry : {4.5f, 8.5f, 12.5f}) {
            addDecorBox(Vector3{cx, ry, cz}, Vector3{8.8f, 0.85f, 8.8f},
                        kFusionCyan, SurfaceKind::Default, true, 2.0f);
        }
        powerCoilAnchors_.push_back(Vector3{cx, 16.6f, cz});
    }

    // High-voltage conduit busbar running East from the power yard toward HQ & Central Spine.
    addSolidVisual(Vector3{x1 - 12.0f, 0.0f, z0 + 18.0f},
                   Vector3{x1, 12.0f, z0 + 36.0f},
                   kFactorySteel, SurfaceKind::Metal);
    addDecorBox(Vector3{x1 - 6.0f, 13.0f, z0 + 27.0f}, Vector3{12.0f, 1.4f, 16.0f},
                kFusionCyan, SurfaceKind::Default, true, 1.6f);

    if (lighting != nullptr) {
        const int lid = lighting->registerPointLight(
            Vector3{(x0 + x1) * 0.5f, 14.0f, z0 + 4.0f},
            Vector3{0.28f, 0.84f, 1.0f}, 3.4f, 52.0f, false, 0, true);
        if (lid >= 0) lightIds_.push_back(lid);
    }
}

void MilitaryBaseSystem::buildHeadquarters(LightingSystem* lighting) {
    // Central-East Command Citadel: 48u (X) x 58u (Z), 4 high-ceiling walkable
    // storeys (13.0u per level -> 12.2u headroom for Small & Medium robots!)
    // with 3 wide (10u) interior switchback ramps connecting every floor.
    const float x0 = -68.0f, x1 = -20.0f;
    const float z0 = 425.0f, z1 = 483.0f;
    const float midX = (x0 + x1) * 0.5f;  // -44.0f
    const float midZ = (z0 + z1) * 0.5f;  // 454.0f
    const float wallT = 2.0f;
    const float totalH = kHqFloorHeight * static_cast<float>(kHqFloors);  // 52.0u

    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "COMMAND HQ", Color{168, 128, 255, 230}});

    // Interior ground pad slightly raised for clean architectural finish.
    addDecorBox(Vector3{midX, 0.06f, midZ}, Vector3{(x1 - x0) - 2.0f, 0.06f, (z1 - z0) - 2.0f},
                kHqFloor, SurfaceKind::Concrete);

    // --- 1. Perimeter Walls per Floor (with wide 14u entrances on Level 0 & windows above) ---
    for (int f = 0; f < kHqFloors; ++f) {
        const float yBot = static_cast<float>(f) * kHqFloorHeight;
        const float yTop = yBot + kHqFloorHeight;
        const bool navFloor = (f == 0);

        // North wall (z = z1): solid with panoramic upper window band.
        addSolidVisual(Vector3{x0, yBot, z1 - wallT}, Vector3{x1, yBot + 4.0f, z1},
                       kHqWall, SurfaceKind::Concrete, navFloor);
        addSolidVisual(Vector3{x0, yTop - 2.4f, z1 - wallT}, Vector3{x1, yTop, z1},
                       kWallArmor, SurfaceKind::Metal, false);
        for (const float px : {x0, x0 + 16.0f, x1 - 16.0f, x1 - wallT}) {
            addSolidVisual(Vector3{px, yBot, z1 - wallT}, Vector3{px + wallT, yTop, z1},
                           kDarkSteel, SurfaceKind::Metal, navFloor);
        }

        // East wall (x = x0): armored structural wall with window slits.
        addSolidVisual(Vector3{x0, yBot, z0}, Vector3{x0 + wallT, yBot + 4.2f, z1},
                       kHqWall, SurfaceKind::Concrete, navFloor);
        addSolidVisual(Vector3{x0, yTop - 2.4f, z0}, Vector3{x0 + wallT, yTop, z1},
                       kWallArmor, SurfaceKind::Metal, false);
        for (const float pz : {z0, z0 + 19.0f, z1 - 19.0f, z1 - wallT}) {
            addSolidVisual(Vector3{x0, yBot, pz}, Vector3{x0 + wallT, yTop, pz + wallT},
                           kDarkSteel, SurfaceKind::Metal, navFloor);
        }

        // South wall (z = z0): wide 14u x 11.8u open ground entrance on Level 0!
        if (f == 0) {
            addSolidVisual(Vector3{x0, yBot, z0}, Vector3{midX - 7.0f, yTop, z0 + wallT},
                           kHqWall, SurfaceKind::Concrete, true);
            addSolidVisual(Vector3{midX + 7.0f, yBot, z0}, Vector3{x1, yTop, z0 + wallT},
                           kHqWall, SurfaceKind::Concrete, true);
            addSolidVisual(Vector3{midX - 7.0f, yTop - 1.4f, z0},
                           Vector3{midX + 7.0f, yTop, z0 + wallT},
                           kWallArmor, SurfaceKind::Metal, false, false, true);
            addDecorBox(Vector3{midX, yTop - 0.7f, z0 - 0.25f}, Vector3{15.0f, 0.55f, 0.35f},
                        kCrimsonGlow, SurfaceKind::Default, true, 1.7f);
        } else {
            addSolidVisual(Vector3{x0, yBot, z0}, Vector3{x1, yBot + 3.8f, z0 + wallT},
                           kHqWall, SurfaceKind::Concrete, false);
            addSolidVisual(Vector3{x0, yTop - 2.4f, z0}, Vector3{x1, yTop, z0 + wallT},
                           kWallArmor, SurfaceKind::Metal, false);
            for (const float px : {x0, x0 + 16.0f, x1 - 16.0f, x1 - wallT}) {
                addSolidVisual(Vector3{px, yBot, z0}, Vector3{px + wallT, yTop, z0 + wallT},
                               kDarkSteel, SurfaceKind::Metal, false);
            }
        }

        // West wall (x = x1, facing Central Spine Road): wide 14u x 11.8u main portal on Level 0!
        if (f == 0) {
            addSolidVisual(Vector3{x1 - wallT, yBot, z0}, Vector3{x1, yTop, midZ - 7.0f},
                           kHqWall, SurfaceKind::Concrete, true);
            addSolidVisual(Vector3{x1 - wallT, yBot, midZ + 7.0f}, Vector3{x1, yTop, z1},
                           kHqWall, SurfaceKind::Concrete, true);
            addSolidVisual(Vector3{x1 - wallT, yTop - 1.4f, midZ - 7.0f},
                           Vector3{x1, yTop, midZ + 7.0f},
                           kWallArmor, SurfaceKind::Metal, false, false, true);
            addDecorBox(Vector3{x1 + 0.25f, yTop - 0.7f, midZ}, Vector3{0.35f, 0.55f, 15.0f},
                        kFusionCyan, SurfaceKind::Default, true, 1.8f);
        } else {
            addSolidVisual(Vector3{x1 - wallT, yBot, z0}, Vector3{x1, yBot + 3.8f, z1},
                           kHqWall, SurfaceKind::Concrete, false);
            addSolidVisual(Vector3{x1 - wallT, yTop - 2.4f, z0}, Vector3{x1, yTop, z1},
                           kWallArmor, SurfaceKind::Metal, false);
            for (const float pz : {z0, z0 + 19.0f, z1 - 19.0f, z1 - wallT}) {
                addSolidVisual(Vector3{x1 - wallT, yBot, pz}, Vector3{x1, yTop, pz + wallT},
                               kDarkSteel, SurfaceKind::Metal, false);
            }
        }
    }

    // --- 2. Three Wide Interior Switchback Ramps (10u wide, 38u run -> 19 deg slope) ---
    // Ramp 0->1: East inner wall (x in [-65.5, -55.5]), climbs z: 434 -> 472 (y: 0 -> 13)
    // Ramp 1->2: West inner wall (x in [-32.5, -22.5]), climbs z: 472 -> 434 (y: 13 -> 26)
    // Ramp 2->3: East inner wall (x in [-65.5, -55.5]), climbs z: 434 -> 472 (y: 26 -> 39)
    hqRamps_.push_back(RampSlab{-65.5f, -55.5f, 434.0f, 472.0f, 0.0f, kHqFloorHeight});
    hqRamps_.push_back(RampSlab{-32.5f, -22.5f, 472.0f, 434.0f, kHqFloorHeight, kHqFloorHeight * 2.0f});
    hqRamps_.push_back(RampSlab{-65.5f, -55.5f, 434.0f, 472.0f, kHqFloorHeight * 2.0f, kHqFloorHeight * 3.0f});

    // Visual sloped ramp deck meshes + luminous guide strips on ramp edges.
    for (const RampSlab& r : hqRamps_) {
        const float zMin = std::min(r.zStart, r.zEnd);
        const float zMax = std::max(r.zStart, r.zEnd);
        const float dz = r.zEnd - r.zStart;
        const float rise = r.yEnd - r.yStart;
        const float len = std::sqrt(dz * dz + rise * rise);
        const float pitch = -std::atan2(rise, dz);
        const float thick = 0.7f;
        const Vector3 mid{(r.xMin + r.xMax) * 0.5f,
                          (r.yStart + r.yEnd) * 0.5f - thick * 0.5f,
                          (zMin + zMax) * 0.5f};
        addDecorBox(mid, Vector3{r.xMax - r.xMin, thick, len}, kHqRamp,
                    SurfaceKind::Concrete, false, 1.0f, 0.0f, pitch);
        // Illuminated cyan guide strips along both ramp edges.
        for (const float ex : {r.xMin + 0.35f, r.xMax - 0.35f}) {
            addDecorBox(Vector3{ex, mid.y + thick * 0.52f, mid.z},
                        Vector3{0.25f, 0.14f, len * 0.96f},
                        kFusionCyan, SurfaceKind::Default, true, 1.4f, 0.0f, pitch);
        }
    }

    // --- 3. Upper Floor Slabs (Levels 1, 2, 3) with Exact Cutouts Over Ascending Ramps ---
    const float inX0 = x0 + wallT;  // -66
    const float inX1 = x1 - wallT;  // -22
    const float inZ0 = z0 + wallT;  // 427
    const float inZ1 = z1 - wallT;  // 481

    for (int level = 1; level < kHqFloors; ++level) {
        const float yTop = static_cast<float>(level) * kHqFloorHeight;
        const float yBot = yTop - kHqSlabThickness;
        const RampSlab& incomingRamp = hqRamps_[static_cast<size_t>(level - 1)];
        const float cutX0 = incomingRamp.xMin;
        const float cutX1 = incomingRamp.xMax;
        const float cutZ0 = std::min(incomingRamp.zStart, incomingRamp.zEnd);
        const float cutZ1 = std::max(incomingRamp.zStart, incomingRamp.zEnd);

        // Emit up to 4 non-overlapping floor strips framing the ramp stairwell cutout.
        if (cutX0 > inX0 + 0.2f) {
            addSolidVisual(Vector3{inX0, yBot, inZ0}, Vector3{cutX0, yTop, inZ1},
                           kHqFloor, SurfaceKind::Concrete, false, true, true);
        }
        if (cutX1 < inX1 - 0.2f) {
            addSolidVisual(Vector3{cutX1, yBot, inZ0}, Vector3{inX1, yTop, inZ1},
                           kHqFloor, SurfaceKind::Concrete, false, true, true);
        }
        if (cutZ0 > inZ0 + 0.2f) {
            addSolidVisual(Vector3{cutX0, yBot, inZ0}, Vector3{cutX1, yTop, cutZ0},
                           kHqFloor, SurfaceKind::Concrete, false, true, true);
        }
        if (cutZ1 < inZ1 - 0.2f) {
            addSolidVisual(Vector3{cutX0, yBot, cutZ1}, Vector3{cutX1, yTop, inZ1},
                           kHqFloor, SurfaceKind::Concrete, false, true, true);
        }

        // Waist-high safety railing along the open inner edge of the ramp stairwell.
        const float railX = (cutX0 < midX) ? (cutX1 + 0.35f) : (cutX0 - 0.35f);
        addSolidVisual(Vector3{railX - 0.3f, yTop, cutZ0},
                       Vector3{railX + 0.3f, yTop + 1.8f, cutZ1},
                       kHazardYellow, SurfaceKind::Metal, false, false, false);

        // Interior overhead ceiling strip lights on every floor!
        addDecorBox(Vector3{midX, yBot - 0.18f, midZ - 12.0f}, Vector3{18.0f, 0.25f, 1.1f},
                    Color{215, 236, 255, 255}, SurfaceKind::Default, true, 1.5f);
        addDecorBox(Vector3{midX, yBot - 0.18f, midZ + 12.0f}, Vector3{18.0f, 0.25f, 1.1f},
                    Color{215, 236, 255, 255}, SurfaceKind::Default, true, 1.5f);
    }

    // --- 4. Solid Armored Roof Deck + Towering Command Bridge & Communications Spire ---
    addSolidVisual(Vector3{x0, totalH - 1.2f, z0}, Vector3{x1, totalH, z1},
                   kDarkSteel, SurfaceKind::Metal, false, true, true);
    // Full-height 52u rounded cylindrical armored corner bastion towers + bases & crowns!
    for (const float sx : {x0 - 0.3f, x1 + 0.3f}) {
        for (const float sz : {z0 - 0.3f, z1 + 0.3f}) {
            addDecorPrism(Vector3{sx, totalH * 0.5f, sz}, Vector3{4.6f, totalH + 2.4f, 4.6f},
                          kDarkSteel, SurfaceKind::FacadeTrim, 0.94f);
            addDecorPrism(Vector3{sx, 2.2f, sz}, Vector3{5.8f, 4.4f, 5.8f},
                          kWallArmor, SurfaceKind::Metal, 0.78f);
            addDecorPrism(Vector3{sx, totalH + 2.4f, sz}, Vector3{4.6f, 2.4f, 4.6f},
                          kFactoryTrim, SurfaceKind::Metal, 0.45f);
        }
    }
    // Roof command bridge superstructure + cylindrical radar radome + spire.
    addDecorBox(Vector3{midX, totalH + 4.0f, midZ}, Vector3{26.0f, 8.0f, 30.0f},
                kWallArmor, SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.86f);
    addDecorBox(Vector3{midX, totalH + 5.4f, midZ}, Vector3{26.8f, 1.1f, 30.8f},
                kCrimsonGlow, SurfaceKind::Default, true, 2.0f);
    addDecorPrism(Vector3{midX, totalH + 10.5f, midZ + 6.0f}, Vector3{8.6f, 5.2f, 8.6f},
                  kFactoryTrim, SurfaceKind::FacadeTrim, 0.52f);
    addDecorPrism(Vector3{midX, totalH + 14.5f, midZ - 4.0f}, Vector3{3.0f, 15.0f, 3.0f},
                  kDarkSteel, SurfaceKind::Metal, 0.35f);
    addDecorBox(Vector3{midX, totalH + 22.4f, midZ - 4.0f}, Vector3{1.4f, 1.4f, 1.4f},
                kCrimsonGlow, SurfaceKind::Default, true, 2.6f);

    if (lighting != nullptr) {
        for (int f = 0; f < kHqFloors; ++f) {
            const float ly = static_cast<float>(f) * kHqFloorHeight + kHqFloorHeight - 2.0f;
            const int lid = lighting->registerPointLight(
                Vector3{midX, ly, midZ}, Vector3{0.78f, 0.88f, 1.0f},
                2.2f, 40.0f, false, 0, true);
            if (lid >= 0) lightIds_.push_back(lid);
        }
    }
}

// --- 3-Minute Factory Replacement Production ---------------------------------

void MilitaryBaseSystem::queueReplacement(RobotClass robotClass,
                                          const Vector3& destroyedPos,
                                          const Vector3& searchCenter) {
    if (!spec_.enabled) return;
    ProductionOrder order;
    order.robotClass = robotClass;
    order.targetPosition = destroyedPos;
    order.searchCenter = searchCenter;
    order.timeRemaining = kFactoryBuildDuration;
    orders_.push_back(order);
}

MilitaryBaseSystem::CompletedOrder MilitaryBaseSystem::buildCompletedOrder(
    const ProductionOrder& order) const {
    CompletedOrder out;
    out.robotClass = order.robotClass;
    out.targetPosition = order.targetPosition;
    out.searchCenter = order.searchCenter;

    const float cx = spec_.center.x;
    const float gateZ = spec_.center.z - spec_.halfZ;  // Front (South) gate: +358

    // Choose matching factory assembly pad & clear rollout path out the Front Gate.
    if (order.robotClass == RobotClass::Standard) {
        out.spawnPosition = smallFactoryPad_;
        out.spawnYaw = PI * 0.5f;  // facing +X out of bay
        out.rolloutWaypoints = {
            Vector3{-76.0f, 0.0f, smallFactoryPad_.z},
            Vector3{cx, 0.0f, smallFactoryPad_.z},
            Vector3{cx, 0.0f, gateZ + 18.0f},
            Vector3{cx, 0.0f, gateZ - 22.0f},
            order.targetPosition,
        };
    } else if (order.robotClass == RobotClass::Heavy) {
        out.spawnPosition = mediumFactoryPad_;
        out.spawnYaw = -PI * 0.5f;  // facing -X out of bay
        out.rolloutWaypoints = {
            Vector3{36.0f, 0.0f, mediumFactoryPad_.z},
            Vector3{cx, 0.0f, mediumFactoryPad_.z},
            Vector3{cx, 0.0f, gateZ + 18.0f},
            Vector3{cx, 0.0f, gateZ - 22.0f},
            order.targetPosition,
        };
    } else {
        out.spawnPosition = largeFactoryPad_;
        out.spawnYaw = -PI * 0.5f;  // facing -X out of Titan bay
        out.rolloutWaypoints = {
            Vector3{28.0f, 0.0f, largeFactoryPad_.z},
            Vector3{cx, 0.0f, largeFactoryPad_.z},
            Vector3{cx, 0.0f, gateZ + 18.0f},
            Vector3{cx, 0.0f, gateZ - 22.0f},
            order.targetPosition,
        };
    }
    return out;
}

std::vector<MilitaryBaseSystem::CompletedOrder>
MilitaryBaseSystem::advanceProductionOnly(float dt) {
    std::vector<CompletedOrder> completed;
    if (!spec_.enabled || dt <= 0.0f) return completed;
    for (size_t i = 0; i < orders_.size();) {
        orders_[i].timeRemaining -= dt;
        if (orders_[i].timeRemaining <= 0.0f) {
            completed.push_back(buildCompletedOrder(orders_[i]));
            orders_.erase(orders_.begin() + static_cast<long>(i));
        } else {
            ++i;
        }
    }
    return completed;
}

Vector3 MilitaryBaseSystem::turretMuzzleWorld(const TurretEntity& turret,
                                              bool leftBarrel) const {
    const float side = leftBarrel ? -1.45f : 1.45f;
    const float cy = std::cos(turret.yaw);
    const float sy = std::sin(turret.yaw);
    const float cp = std::cos(turret.pitch);
    const float sp = std::sin(turret.pitch);
    const Vector3 fwd{sy * cp, sp, cy * cp};
    const Vector3 right{cy, 0.0f, -sy};
    return Vector3Add(turret.pivot,
                      Vector3Add(Vector3Scale(fwd, 4.35f), Vector3Scale(right, side)));
}

std::vector<MilitaryBaseSystem::CompletedOrder> MilitaryBaseSystem::update(
    float dt,
    const Vector3& playerPos,
    bool playerAlive,
    const std::vector<Vector3>& allRobotPositions,
    const Arena& arena,
    const TacticalMap* tacticalMap,
    LaserSystem* laserSystem,
    DebrisSystem* debrisSystem,
    LightingSystem* lighting) {
    std::vector<CompletedOrder> completed;
    if (!spec_.enabled || dt <= 0.0f) return completed;

    // 1. Update Front & Rear fortified sliding blast gates.
    const float trigSq = kGateTriggerRadius * kGateTriggerRadius;
    for (BlastGate& gate : gates_) {
        bool shouldOpen = false;
        for (const Vector3& rp : allRobotPositions) {
            const float dx = rp.x - gate.center.x;
            const float dz = rp.z - gate.center.z;
            if (dx * dx + dz * dz <= trigSq && rp.y < gate.clearHeight) {
                shouldOpen = true;
                break;
            }
        }
        const float target = shouldOpen ? 1.0f : 0.0f;
        if (gate.openFrac < target) {
            gate.openFrac = std::min(target, gate.openFrac + kGateOpenSpeed * dt);
        } else if (gate.openFrac > target) {
            gate.openFrac = std::max(target, gate.openFrac - kGateOpenSpeed * 0.7f * dt);
        }
    }

    // 2. Update all 8 Automated Dual-Rifle Guard Tower Turrets.
    const Vector3 playerTarget = Vector3Add(playerPos, Vector3{0.0f, 3.6f, 0.0f});
    const float rangeSq = kTurretRange * kTurretRange;
    const float timeNow = lighting != nullptr ? lighting->time() : 0.0f;

    for (auto& tPtr : turrets_) {
        TurretEntity& t = *tPtr;
        if (t.flashTimer > 0.0f) t.flashTimer = std::max(0.0f, t.flashTimer - dt);

        if (t.health <= 0.0f) {
            if (!t.destroyed) {
                t.destroyed = true;
                t.targetLocked = false;
                if (debrisSystem != nullptr) {
                    debrisSystem->spawnBurst(t.pivot, 0.65f, 12, PieceType::Count);
                }
                if (lighting != nullptr) {
                    lighting->registerPointLight(t.pivot, Vector3{1.0f, 0.44f, 0.14f},
                                                 14.0f, 24.0f, false, 0, false, 0.45f);
                }
            }
            continue;
        }

        t.fireCooldown = std::max(0.0f, t.fireCooldown - dt);
        t.targetLocked = false;

        bool canEngage = false;
        if (playerAlive) {
            const float dSq = Vector3DistanceSqr(t.pivot, playerTarget);
            if (dSq <= rangeSq) {
                // Verify clear line of sight (not blocked by city buildings or walls).
                const Vector3 delta = Vector3Subtract(playerTarget, t.pivot);
                const float dist = std::sqrt(dSq);
                bool blocked = false;
                if (tacticalMap != nullptr && !tacticalMap->lineOfSight(t.pivot, playerTarget)) {
                    blocked = true;
                }
                if (!blocked && dist > 1.0f) {
                    float baseT = dist;
                    const Ray r{t.pivot, Vector3Scale(delta, 1.0f / dist)};
                    if (rayHit(r, dist - 2.0f, baseT) && baseT < dist - 2.0f) {
                        blocked = true;
                    }
                    // Also check Arena building boxes along the ray.
                    if (!blocked) {
                        const auto& cands = arena.rayCandidates(r.position, r.direction, dist - 2.0f);
                        for (const BuildingPiece* bp : cands) {
                            if (bp == nullptr || bp->health <= 0.0f) continue;
                            const float ht = bp->rayHit(r, dist - 2.0f, nullptr);
                            if (ht > 0.0f && ht < dist - 2.0f) {
                                blocked = true;
                                break;
                            }
                        }
                    }
                }
                canEngage = !blocked;
            }
        }

        if (canEngage) {
            t.targetLocked = true;
            const Vector3 delta = Vector3Subtract(playerTarget, t.pivot);
            const float horiz = std::sqrt(delta.x * delta.x + delta.z * delta.z);
            const float desiredYaw = std::atan2(delta.x, delta.z);
            const float desiredPitch = std::clamp(std::atan2(delta.y, std::max(0.5f, horiz)),
                                                  -0.75f, 0.45f);
            const float yawErr = wrapAngle(desiredYaw - t.yaw);
            const float turnAlpha = 1.0f - std::exp(-6.5f * dt);
            t.yaw = wrapAngle(t.yaw + yawErr * turnAlpha);
            t.pitch += (desiredPitch - t.pitch) * turnAlpha;

            // Fire twin physical projectile rifle bolts once barrels are closely
            // aligned (~4 deg), aiming along the turret's real barrel facing so
            // dodging out of the incoming laser bolts actually avoids damage.
            // Verify each barrel's muzzle and firing line clear the tower lip
            // and perimeter walls so turrets never shoot through their own tower.
            const float pitchErr = std::fabs(desiredPitch - t.pitch);
            if (std::fabs(yawErr) < 0.07f && pitchErr < 0.07f &&
                t.fireCooldown <= 0.0f && laserSystem != nullptr) {
                const Vector3 mL = turretMuzzleWorld(t, true);
                const Vector3 mR = turretMuzzleWorld(t, false);
                const float cy = std::cos(t.yaw);
                const float sy = std::sin(t.yaw);
                const float cp = std::cos(t.pitch);
                const float sp = std::sin(t.pitch);
                const Vector3 barrelDir{sy * cp, sp, cy * cp};
                const float targetDist = std::max(10.0f, Vector3Distance(t.pivot, playerTarget));
                const Vector3 barrelAim = Vector3Add(
                    t.pivot, Vector3Scale(barrelDir, targetDist));

                const auto barrelClear = [&](const Vector3& muzzle) {
                    // Check pivot -> muzzle does not clip the tower/pedestal.
                    const Vector3 toM = Vector3Subtract(muzzle, t.pivot);
                    const float mLen = Vector3Length(toM);
                    if (mLen > 0.05f) {
                        float hitT = mLen;
                        if (rayHit(Ray{t.pivot, Vector3Scale(toM, 1.0f / mLen)}, mLen, hitT)) {
                            return false;
                        }
                    }
                    // Check muzzle -> barrelAim does not clip our own tower or a base wall.
                    const Vector3 toAim = Vector3Subtract(barrelAim, muzzle);
                    const float aimLen = Vector3Length(toAim);
                    if (aimLen > 1.5f) {
                        const float checkLen = std::max(0.5f, aimLen - 1.5f);
                        float hitT = checkLen;
                        if (rayHit(Ray{muzzle, Vector3Scale(toAim, 1.0f / aimLen)},
                                   checkLen, hitT)) {
                            return false;
                        }
                    }
                    return true;
                };

                const bool leftOk = barrelClear(mL);
                const bool rightOk = barrelClear(mR);
                if (leftOk || rightOk) {
                    LaserShot shot{mL, mR, barrelAim, &t, leftOk, rightOk,
                                   Vector3{}, Vector3{}, false, false,
                                   kTurretWeaponRange, kTurretWeaponDamage};
                    laserSystem->fireProjectile(shot);
                    t.fireCooldown = kTurretFireCooldown;
                }
            }
        } else {
            // Menacing sentry sweep when idle.
            const float baseYaw = (t.pivot.z < spec_.center.z) ? PI : 0.0f;
            const float sweep = baseYaw + 0.65f * std::sin(timeNow * 0.65f +
                                                           static_cast<float>(t.index) * 1.1f);
            t.yaw = wrapAngle(t.yaw + wrapAngle(sweep - t.yaw) * (1.0f - std::exp(-2.2f * dt)));
            t.pitch += (-0.12f - t.pitch) * (1.0f - std::exp(-2.5f * dt));
        }
    }

    // 3. Advance 3-minute factory production queue.
    return advanceProductionOnly(dt);
}

// --- Physics, HQ Ramp/Floor Surface, and Raycast Queries ---------------------

bool MilitaryBaseSystem::inBaseBoundsXZ(float x, float z, float margin) const {
    if (!spec_.enabled) return false;
    return x >= spec_.center.x - spec_.halfX - margin &&
           x <= spec_.center.x + spec_.halfX + margin &&
           z >= spec_.center.z - spec_.halfZ - margin &&
           z <= spec_.center.z + spec_.halfZ + margin;
}

void MilitaryBaseSystem::collide(Vector3& pos, float radius, float bodyTop) const {
    if (!spec_.enabled || !inBaseBoundsXZ(pos.x, pos.z, radius + 12.0f)) return;

    // 1. Static solid walls, towers, factories, power station, and HQ walls
    //    (broadphase-filtered by sub-zone AABB to skip non-overlapping facilities).
    for (const SolidZone& z : solidZones_) {
        if (pos.x + radius < z.bounds.min.x || pos.x - radius > z.bounds.max.x ||
            pos.z + radius < z.bounds.min.z || pos.z - radius > z.bounds.max.z) {
            continue;
        }
        for (size_t i = z.beginIdx; i < z.endIdx; ++i) {
            const SolidBox& b = solids_[i];
            if (b.max.y <= pos.y + 0.12f) continue;
            if (b.min.y >= pos.y + bodyTop - 0.05f) continue;
            // Walkable HQ floor slabs only push if body is outside their horizontal interior.
            if (b.walkableTop &&
                pos.x >= b.min.x && pos.x <= b.max.x &&
                pos.z >= b.min.z && pos.z <= b.max.z) {
                continue;
            }
            const Vector3 center{(b.min.x + b.max.x) * 0.5f, 0.0f, (b.min.z + b.max.z) * 0.5f};
            const Vector3 half{(b.max.x - b.min.x) * 0.5f, 0.0f, (b.max.z - b.min.z) * 0.5f};
            geom::pushOutCircleObbXz(pos, radius, center, half, 0.0f);
        }
    }

    // 2. Closed blast gate leaves (retract smoothly as openFrac -> 1).
    for (const BlastGate& gate : gates_) {
        if (gate.openFrac >= 0.92f || pos.y >= gate.clearHeight) continue;
        const float leafW = gate.openingHalfW;
        const float slide = gate.openingHalfW * gate.openFrac;
        const float zHalf = gate.thickness * 0.5f;
        // Left leaf: [-leafW - slide, -slide], Right leaf: [+slide, +leafW + slide]
        const Vector3 leftC{gate.center.x - slide - leafW * 0.5f, 0.0f, gate.center.z};
        const Vector3 rightC{gate.center.x + slide + leafW * 0.5f, 0.0f, gate.center.z};
        const Vector3 half{leafW * 0.5f, 0.0f, zHalf};
        geom::pushOutCircleObbXz(pos, radius, leftC, half, 0.0f);
        geom::pushOutCircleObbXz(pos, radius, rightC, half, 0.0f);
    }
}

bool MilitaryBaseSystem::isBlockedXZ(const Vector3& pos, float radius,
                                     float levelY, float bodyTop) const {
    if (!spec_.enabled || !inBaseBoundsXZ(pos.x, pos.z, radius + 12.0f)) return false;
    // Note: Dynamic blast gates are intentionally NOT marked blocked in static
    // nav so TacticalMap paths factory robots seamlessly through the open gates!
    for (const SolidZone& z : solidZones_) {
        if (pos.x + radius < z.bounds.min.x || pos.x - radius > z.bounds.max.x ||
            pos.z + radius < z.bounds.min.z || pos.z - radius > z.bounds.max.z) {
            continue;
        }
        for (size_t i = z.beginIdx; i < z.endIdx; ++i) {
            const SolidBox& b = solids_[i];
            if (levelY < 0.25f && !b.blocksNav) continue;
            if (b.max.y <= levelY + 0.15f) continue;
            if (b.min.y >= levelY + bodyTop - 0.05f) continue;
            if (b.walkableTop &&
                pos.x >= b.min.x && pos.x <= b.max.x &&
                pos.z >= b.min.z && pos.z <= b.max.z) {
                continue;
            }
            if (pos.x + radius > b.min.x && pos.x - radius < b.max.x &&
                pos.z + radius > b.min.z && pos.z - radius < b.max.z) {
                return true;
            }
        }
    }
    return false;
}

float MilitaryBaseSystem::groundHeight(const Vector3& pos, float bodyY, float stepUp,
                                       bool* blockedOut) const {
    if (blockedOut != nullptr) *blockedOut = false;
    if (!spec_.enabled || !inBaseBoundsXZ(pos.x, pos.z, 4.0f)) return 0.0f;

    float best = 0.0f;
    constexpr float kMargin = 0.25f;

    // 1. Walkable HQ floor & roof slabs.
    for (const SolidBox& b : solids_) {
        if (!b.walkableTop) continue;
        if (pos.x < b.min.x - kMargin || pos.x > b.max.x + kMargin ||
            pos.z < b.min.z - kMargin || pos.z > b.max.z + kMargin) {
            continue;
        }
        if (b.max.y <= bodyY + stepUp && b.max.y > best) {
            best = b.max.y;
        }
    }

    // 2. HQ interior switchback ramps connecting floors 0->1->2->3.
    for (const RampSlab& r : hqRamps_) {
        const float zMin = std::min(r.zStart, r.zEnd);
        const float zMax = std::max(r.zStart, r.zEnd);
        if (pos.x < r.xMin - kMargin || pos.x > r.xMax + kMargin ||
            pos.z < zMin - kMargin || pos.z > zMax + kMargin) {
            continue;
        }
        const float ry = rampHeightAtZ(r, pos.z);
        if (ry <= bodyY + stepUp + 0.15f) {
            if (ry > best) best = ry;
        } else if (bodyY >= r.yStart - 0.5f && bodyY < ry - stepUp - 0.15f &&
                   ry - bodyY < 3.5f) {
            // Attempting to walk horizontally into the solid side of the ramp.
            if (blockedOut != nullptr) *blockedOut = true;
        }
    }
    return best;
}

float MilitaryBaseSystem::ceilingAbove(const Vector3& pos, float fromY) const {
    if (!spec_.enabled || !inBaseBoundsXZ(pos.x, pos.z, 4.0f)) return 1.0e30f;

    float best = 1.0e30f;
    for (const SolidBox& b : solids_) {
        if (!b.ceilingBlock) continue;
        if (pos.x < b.min.x || pos.x > b.max.x ||
            pos.z < b.min.z || pos.z > b.max.z) {
            continue;
        }
        if (b.min.y > fromY + 0.1f && b.min.y < best) {
            best = b.min.y;
        }
    }
    return best;
}

bool MilitaryBaseSystem::rayHit(const Ray& ray, float maxDistance,
                                float& hitDistOut, Vector3* normalOut) const {
    if (!spec_.enabled || maxDistance <= 0.0f) return false;

    // Fast broadphase AABB around the entire Military Base compound.
    // Use geom::rayAabb (NOT raylib's GetRayCollisionBox) so rays starting
    // INSIDE the compound (e.g. turret LOS and short projectile bolt steps)
    // properly return t = 0 <= maxDistance instead of the far exit distance.
    const BoundingBox baseBox{
        Vector3{spec_.center.x - spec_.halfX - 12.0f, -1.0f,
                spec_.center.z - spec_.halfZ - 12.0f},
        Vector3{spec_.center.x + spec_.halfX + 12.0f, 82.0f,
                spec_.center.z + spec_.halfZ + 12.0f},
    };
    if (geom::rayAabb(ray.position, ray.direction, baseBox, maxDistance) < 0.0f) {
        return false;
    }

    bool hit = false;
    float bestT = maxDistance;
    Vector3 bestNormal{0.0f, 1.0f, 0.0f};

    const auto testBox = [&](const BoundingBox& box) {
        const float t = geom::rayAabb(ray.position, ray.direction, box, bestT);
        if (t >= 0.0f && t < bestT) {
            hit = true;
            bestT = t;
            if (normalOut != nullptr) {
                const Vector3 pt =
                    Vector3Add(ray.position, Vector3Scale(ray.direction, t));
                bestNormal = boxFaceNormalAt(box, pt);
            }
        }
    };

    for (const SolidZone& z : solidZones_) {
        if (geom::rayAabb(ray.position, ray.direction, z.bounds, bestT) < 0.0f) continue;
        for (size_t i = z.beginIdx; i < z.endIdx; ++i) {
            testBox(BoundingBox{solids_[i].min, solids_[i].max});
        }
    }

    for (const BlastGate& gate : gates_) {
        if (gate.openFrac >= 0.92f) continue;
        const float leafW = gate.openingHalfW;
        const float slide = gate.openingHalfW * gate.openFrac;
        const float z0 = gate.center.z - gate.thickness * 0.5f;
        const float z1 = gate.center.z + gate.thickness * 0.5f;
        testBox(BoundingBox{
            Vector3{gate.center.x - slide - leafW, 0.0f, z0},
            Vector3{gate.center.x - slide, gate.clearHeight, z1}});
        testBox(BoundingBox{
            Vector3{gate.center.x + slide, 0.0f, z0},
            Vector3{gate.center.x + slide + leafW, gate.clearHeight, z1}});
    }

    for (const RampSlab& r : hqRamps_) {
        if (rayHitRamp(r, ray, maxDistance, bestT, bestNormal)) {
            hit = true;
        }
    }

    if (hit) {
        hitDistOut = bestT;
        if (normalOut != nullptr) *normalOut = bestNormal;
    }
    return hit;
}

// --- Rendering (Baked Static Mesh Cache + Dynamic Gates & Turrets) -----------

void MilitaryBaseSystem::ensureStaticCache(const LightingSystem& /*lighting*/) const {
    if (staticCache_) return;

    struct Acc {
        std::vector<float> pos;
        std::vector<float> nrm;
        std::vector<float> uv;
        std::vector<unsigned char> col;
        std::vector<unsigned short> idx;
    };
    Acc acc[kSurfaceKindCount];

    for (const VisualBox& vb : staticVisuals_) {
        if (vb.emissive) continue;  // emissive strips draw via lighting.drawCube for glow
        const int sIdx = static_cast<int>(vb.surface);
        Acc& a = acc[sIdx];
        const int neededVerts = vb.isPrism ? 48 : LightingSystem::kCubeVertexCount;
        if (a.pos.size() / 3 + static_cast<size_t>(neededVerts) >= 65500) continue;

        if (vb.isPrism) {
            const float tileSize = LightingSystem::tileSizeFor(vb.surface);
            const float rx0 = vb.size.x * 0.5f;
            const float rz0 = vb.size.z * 0.5f;
            const float rx1 = rx0 * std::clamp(vb.taper, 0.05f, 1.4f);
            const float rz1 = rz0 * std::clamp(vb.taper, 0.05f, 1.4f);
            const float y0 = vb.center.y - vb.size.y * 0.5f;
            const float y1 = vb.center.y + vb.size.y * 0.5f;
            const float slopeY = (rx0 - rx1) / std::max(0.1f, vb.size.y);
            const float cosY = std::cos(vb.yaw);
            const float sinY = std::sin(vb.yaw);

            const auto pushVert = [&](const Vector3& p, const Vector3& n, float u, float v) {
                const float aoMul =
                    (0.78f + 0.22f * std::clamp(p.y / 3.5f, 0.0f, 1.0f)) *
                    (n.y < -0.5f ? 0.80f : 1.0f);
                a.pos.push_back(p.x); a.pos.push_back(p.y); a.pos.push_back(p.z);
                a.nrm.push_back(n.x); a.nrm.push_back(n.y); a.nrm.push_back(n.z);
                a.uv.push_back(u);    a.uv.push_back(v);
                a.col.push_back(static_cast<unsigned char>(std::clamp(vb.color.r * aoMul, 0.0f, 255.0f)));
                a.col.push_back(static_cast<unsigned char>(std::clamp(vb.color.g * aoMul, 0.0f, 255.0f)));
                a.col.push_back(static_cast<unsigned char>(std::clamp(vb.color.b * aoMul, 0.0f, 255.0f)));
                a.col.push_back(vb.color.a);
            };
            const auto pushQuad = [&](unsigned short base) {
                a.idx.push_back(base); a.idx.push_back(static_cast<unsigned short>(base + 1));
                a.idx.push_back(static_cast<unsigned short>(base + 2));
                a.idx.push_back(base); a.idx.push_back(static_cast<unsigned short>(base + 2));
                a.idx.push_back(static_cast<unsigned short>(base + 3));
            };

            constexpr int kSides = 8;
            Vector3 bPts[kSides], tPts[kSides], sNrm[kSides];
            for (int k = 0; k < kSides; ++k) {
                const float ang = (2.0f * PI * static_cast<float>(k)) / static_cast<float>(kSides);
                const float ca = std::cos(ang), sa = std::sin(ang);
                const float lx0 = ca * rx0, lz0 = sa * rz0;
                const float lx1 = ca * rx1, lz1 = sa * rz1;
                bPts[k] = Vector3{vb.center.x + lx0 * cosY + lz0 * sinY, y0,
                                  vb.center.z - lx0 * sinY + lz0 * cosY};
                tPts[k] = Vector3{vb.center.x + lx1 * cosY + lz1 * sinY, y1,
                                  vb.center.z - lx1 * sinY + lz1 * cosY};
                const Vector3 ln = Vector3Normalize(Vector3{ca, slopeY, sa});
                sNrm[k] = Vector3{ln.x * cosY + ln.z * sinY, ln.y,
                                  -ln.x * sinY + ln.z * cosY};
            }
            const float circum = 2.0f * PI * std::max(rx0, rz0);
            for (int k = 0; k < kSides; ++k) {
                const int kn = (k + 1) % kSides;
                const unsigned short base = static_cast<unsigned short>(a.pos.size() / 3);
                const float u0 = (static_cast<float>(k) / static_cast<float>(kSides)) * (circum / tileSize);
                const float u1 = (static_cast<float>(k + 1) / static_cast<float>(kSides)) * (circum / tileSize);
                pushVert(bPts[kn], sNrm[kn], u1, y0 / tileSize);
                pushVert(bPts[k],  sNrm[k],  u0, y0 / tileSize);
                pushVert(tPts[k],  sNrm[k],  u0, y1 / tileSize);
                pushVert(tPts[kn], sNrm[kn], u1, y1 / tileSize);
                pushQuad(base);
            }
            const Vector3 topC{vb.center.x, y1, vb.center.z};
            const Vector3 upN{0.0f, 1.0f, 0.0f};
            for (int q = 0; q < 4; ++q) {
                const int k0 = q * 2, k1 = (k0 + 1) % kSides, k2 = (k0 + 2) % kSides;
                const unsigned short base = static_cast<unsigned short>(a.pos.size() / 3);
                pushVert(topC,     upN, topC.x / tileSize,     topC.z / tileSize);
                pushVert(tPts[k2], upN, tPts[k2].x / tileSize, tPts[k2].z / tileSize);
                pushVert(tPts[k1], upN, tPts[k1].x / tileSize, tPts[k1].z / tileSize);
                pushVert(tPts[k0], upN, tPts[k0].x / tileSize, tPts[k0].z / tileSize);
                pushQuad(base);
            }
            continue;
        }

        Vector3 vPos[LightingSystem::kCubeVertexCount];
        Vector3 vNrm[LightingSystem::kCubeVertexCount];
        Vector2 vUv[LightingSystem::kCubeVertexCount];
        const bool groundSeated =
            vb.pitch == 0.0f && (vb.center.y - vb.size.y * 0.5f) <= 0.12f;
        const uint8_t mask = groundSeated ? LightingSystem::kFaceNoBottom
                                          : LightingSystem::kFaceAll;
        const int vCount = LightingSystem::writeCubeVerticesMasked(
            vb.center, vb.size, vb.yaw, vb.pitch, 0.0f,
            LightingSystem::tileSizeFor(vb.surface), vb.taper, mask, vPos, vNrm, vUv);

        const unsigned short base = static_cast<unsigned short>(a.pos.size() / 3);
        for (int i = 0; i < vCount; ++i) {
            const float aoMul =
                (0.80f + 0.20f * std::clamp(vPos[i].y / 3.5f, 0.0f, 1.0f)) *
                (vNrm[i].y < -0.5f ? 0.80f : 1.0f);
            a.pos.push_back(vPos[i].x); a.pos.push_back(vPos[i].y); a.pos.push_back(vPos[i].z);
            a.nrm.push_back(vNrm[i].x); a.nrm.push_back(vNrm[i].y); a.nrm.push_back(vNrm[i].z);
            a.uv.push_back(vUv[i].x);   a.uv.push_back(vUv[i].y);
            a.col.push_back(static_cast<unsigned char>(std::clamp(vb.color.r * aoMul, 0.0f, 255.0f)));
            a.col.push_back(static_cast<unsigned char>(std::clamp(vb.color.g * aoMul, 0.0f, 255.0f)));
            a.col.push_back(static_cast<unsigned char>(std::clamp(vb.color.b * aoMul, 0.0f, 255.0f)));
            a.col.push_back(vb.color.a);
        }
        const int faceCount = vCount / 4;
        for (int face = 0; face < faceCount; ++face) {
            const unsigned short fb = static_cast<unsigned short>(base + face * 4);
            a.idx.push_back(fb);     a.idx.push_back(static_cast<unsigned short>(fb + 1));
            a.idx.push_back(static_cast<unsigned short>(fb + 2));
            a.idx.push_back(fb);     a.idx.push_back(static_cast<unsigned short>(fb + 2));
            a.idx.push_back(static_cast<unsigned short>(fb + 3));
        }
    }

    auto cache = std::make_unique<StaticCubeMeshCache>();
    for (int s = 0; s < kSurfaceKindCount; ++s) {
        const Acc& a = acc[s];
        if (a.pos.empty()) continue;
        Mesh m{};
        m.vertexCount = static_cast<int>(a.pos.size() / 3);
        m.triangleCount = static_cast<int>(a.idx.size() / 3);
        m.vertices = static_cast<float*>(RL_MALLOC(a.pos.size() * sizeof(float)));
        m.normals = static_cast<float*>(RL_MALLOC(a.nrm.size() * sizeof(float)));
        m.texcoords = static_cast<float*>(RL_MALLOC(a.uv.size() * sizeof(float)));
        m.colors = static_cast<unsigned char*>(RL_MALLOC(a.col.size()));
        m.indices = static_cast<unsigned short*>(RL_MALLOC(a.idx.size() * sizeof(unsigned short)));
        std::memcpy(m.vertices, a.pos.data(), a.pos.size() * sizeof(float));
        std::memcpy(m.normals, a.nrm.data(), a.nrm.size() * sizeof(float));
        std::memcpy(m.texcoords, a.uv.data(), a.uv.size() * sizeof(float));
        std::memcpy(m.colors, a.col.data(), a.col.size());
        std::memcpy(m.indices, a.idx.data(), a.idx.size() * sizeof(unsigned short));
        UploadMesh(&m, false);
        cache->meshes[s] = m;
    }
    staticCache_ = std::move(cache);
}

void MilitaryBaseSystem::drawBlastGate(const BlastGate& gate,
                                       const LightingSystem& lighting,
                                       const geom::Frustum* frustum,
                                       const Vector3& cameraPos) const {
    const Vector3 mid{gate.center.x, gate.clearHeight * 0.5f, gate.center.z};
    if (Vector3Distance(cameraPos, mid) > LightingSystem::kFogEnd + 24.0f) return;
    if (frustum != nullptr && !frustum->intersectsSphere(mid, 24.0f)) return;

    const float leafW = gate.openingHalfW;
    const float slide = gate.openingHalfW * gate.openFrac;
    const float h = gate.clearHeight - 0.3f;
    const Color statusCol = gate.openFrac > 0.25f ? Color{68, 245, 138, 255} : kCrimsonGlow;

    for (const float side : {-1.0f, 1.0f}) {
        const float cx = gate.center.x + side * (slide + leafW * 0.5f);
        // Main heavy armored blast door leaf.
        lighting.drawCube(Vector3{cx, h * 0.5f, gate.center.z},
                          Vector3{leafW - 0.12f, h, gate.thickness},
                          kWallArmor, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
        // Horizontal armored blast ribs & hazard trim across the gate face.
        for (const float ry : {2.2f, 9.0f, 15.6f}) {
            lighting.drawCube(Vector3{cx, ry, gate.center.z},
                              Vector3{leafW - 0.4f, 0.85f, gate.thickness + 0.32f},
                              ry < 3.0f ? kHazardYellow : kDarkSteel,
                              0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
        }
        // Emissive gate lock/open status bar.
        lighting.drawCube(Vector3{cx, h * 0.5f, gate.center.z},
                          Vector3{0.45f, h * 0.72f, gate.thickness + 0.38f},
                          statusCol, 0.0f, true, 1.8f);
    }
}

void MilitaryBaseSystem::drawTurret(const TurretEntity& turret,
                                    const LightingSystem& lighting,
                                    const geom::Frustum* frustum,
                                    const Vector3& cameraPos) const {
    if (Vector3Distance(cameraPos, turret.pivot) > LightingSystem::kFogEnd + 10.0f) return;
    if (frustum != nullptr && !frustum->intersectsSphere(turret.pivot, 7.0f)) return;

    if (turret.destroyed || turret.health <= 0.0f) {
        // Scorched ruined turret base ring.
        lighting.drawCube(Vector3{turret.pivot.x, turret.pivot.y - 0.6f, turret.pivot.z},
                          Vector3{3.6f, 0.9f, 3.6f}, Color{28, 28, 30, 255},
                          turret.yaw, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
        return;
    }

    const Color bodyCol = turret.flashTimer > 0.0f
                              ? ColorLerp(kWallArmor, WHITE, 0.55f)
                              : kWallArmor;
    const Color steelCol = turret.flashTimer > 0.0f
                               ? ColorLerp(kDarkSteel, WHITE, 0.55f)
                               : kDarkSteel;
    const float cy = std::cos(turret.yaw);
    const float sy = std::sin(turret.yaw);
    const float cp = std::cos(turret.pitch);
    const float sp = std::sin(turret.pitch);
    const Vector3 fwd{sy * cp, sp, cy * cp};
    const Vector3 right{cy, 0.0f, -sy};
    const Vector3 up{-sy * sp, cp, -cy * sp};

    // Armored rotating turret turret-housing & rear counterweight.
    lighting.drawCube(turret.pivot, Vector3{2.8f, 2.0f, 3.2f}, bodyCol,
                      turret.yaw, false, 1.0f, -turret.pitch, 0.0f, SurfaceKind::Metal);
    lighting.drawCube(Vector3Add(turret.pivot, Vector3Scale(up, 1.15f)),
                      Vector3{2.1f, 0.65f, 2.4f}, steelCol,
                      turret.yaw, false, 1.0f, -turret.pitch, 0.0f, SurfaceKind::Metal);
    // Glowing red targeting optic eye on front face.
    lighting.drawCube(Vector3Add(turret.pivot, Vector3Scale(fwd, 1.72f)),
                      Vector3{1.15f, 0.45f, 0.35f},
                      turret.targetLocked ? Color{255, 42, 32, 255} : kAmberGlow,
                      turret.yaw, true, turret.targetLocked ? 2.4f : 1.5f, -turret.pitch);

    // Twin side-mounted heavy Laser Rifles (left & right barrels)!
    for (const float side : {-1.45f, 1.45f}) {
        const Vector3 mountBase = Vector3Add(turret.pivot, Vector3Scale(right, side));
        // Rifle receiver & energy magazine box.
        lighting.drawCube(Vector3Add(mountBase, Vector3Scale(fwd, 0.7f)),
                          Vector3{0.72f, 0.85f, 2.4f}, steelCol,
                          turret.yaw, false, 1.0f, -turret.pitch, 0.0f, SurfaceKind::Metal);
        // Long dual-rail rifle barrel extending out to muzzle.
        lighting.drawCube(Vector3Add(mountBase, Vector3Scale(fwd, 2.85f)),
                          Vector3{0.34f, 0.42f, 3.1f}, kFactoryTrim,
                          turret.yaw, false, 1.0f, -turret.pitch, 0.0f, SurfaceKind::Metal);
        // Glowing accelerator strip + muzzle compensator tip.
        lighting.drawCube(Vector3Add(mountBase, Vector3Scale(fwd, 2.95f)),
                          Vector3{0.40f, 0.14f, 2.3f}, kCrimsonGlow,
                          turret.yaw, true, 1.6f, -turret.pitch);
        lighting.drawCube(Vector3Add(mountBase, Vector3Scale(fwd, 4.35f)),
                          Vector3{0.48f, 0.52f, 0.35f}, steelCol,
                          turret.yaw, false, 1.0f, -turret.pitch, 0.0f, SurfaceKind::Metal);
    }
}

void MilitaryBaseSystem::draw(const LightingSystem& lighting,
                              const geom::Frustum* frustum,
                              const Vector3& cameraPos, float /*timeSec*/) const {
    if (!spec_.enabled) return;

    const float baseRadius = std::hypot(spec_.halfX, spec_.halfZ) + 25.0f;
    if (Vector3Distance(cameraPos, spec_.center) > LightingSystem::kFogEnd + baseRadius) {
        return;
    }
    if (frustum != nullptr && !frustum->intersectsSphere(spec_.center, baseRadius)) {
        return;
    }

    // 1. Queue the entire static military base into surface-grouped static pass!
    ensureStaticCache(lighting);
    if (staticCache_) {
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            if (staticCache_->meshes[s].vertexCount > 0) {
                lighting.queueStaticCubeMesh(staticCache_->meshes[s],
                                             static_cast<SurfaceKind>(s));
            }
        }
    }

    // 2. Draw emissive trims/beacons (distance-culled cleanly to fog).
    const float fogSq = (LightingSystem::kFogEnd + 20.0f) * (LightingSystem::kFogEnd + 20.0f);
    for (const VisualBox& vb : staticVisuals_) {
        if (!vb.emissive) continue;
        if (Vector3DistanceSqr(cameraPos, vb.center) > fogSq) continue;
        lighting.drawCube(vb.center, vb.size, vb.color, vb.yaw, true,
                          vb.emissiveScale, vb.pitch);
    }

    // 3. Draw animated sliding Front & Rear blast gates.
    for (const BlastGate& gate : gates_) {
        drawBlastGate(gate, lighting, frustum, cameraPos);
    }

    // 4. Draw all 8 rotating automated dual-rifle guard tower turrets.
    for (const auto& turret : turrets_) {
        drawTurret(*turret, lighting, frustum, cameraPos);
    }
}

void MilitaryBaseSystem::drawEffects(const Vector3& cameraPos, float timeSec) const {
    if (!spec_.enabled) return;
    const float baseRadius = std::hypot(spec_.halfX, spec_.halfZ) + 25.0f;
    if (Vector3Distance(cameraPos, spec_.center) > LightingSystem::kFogEnd + baseRadius) {
        return;
    }

    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();

    const float pulse = 0.65f + 0.35f * std::sin(timeSec * 4.2f);

    // 1. High-voltage pulsing fusion plasma arcs atop the 4 Power Station capacitor coils.
    for (size_t i = 0; i < powerCoilAnchors_.size(); ++i) {
        const Vector3& p = powerCoilAnchors_[i];
        const float pLocal = 0.6f + 0.4f * std::sin(timeSec * 5.2f + static_cast<float>(i) * 1.4f);
        DrawSphere(p, 1.5f * pLocal, Color{72, 218, 255, static_cast<unsigned char>(125 * pLocal)});
        DrawSphere(p, 0.75f, Color{210, 248, 255, 190});
    }

    // 2. Active factory fabrication glow inside any factory currently building a robot!
    for (const ProductionOrder& order : orders_) {
        Vector3 pad = smallFactoryPad_;
        float r = 2.6f;
        Color col{255, 168, 56, 110};
        if (order.robotClass == RobotClass::Heavy) {
            pad = mediumFactoryPad_;
            r = 3.4f;
            col = Color{255, 118, 42, 120};
        } else if (order.robotClass == RobotClass::Large ||
                   order.robotClass == RobotClass::Titan) {
            pad = largeFactoryPad_;
            r = order.robotClass == RobotClass::Titan ? 5.8f : 4.6f;
            col = Color{255, 58, 46, 130};
        }
        const Vector3 beamCenter{pad.x, r * 1.4f, pad.z};
        DrawSphere(beamCenter, r * (0.75f + 0.25f * pulse), col);
        DrawCube(Vector3{pad.x, r * 1.5f, pad.z}, 0.8f, r * 3.0f, 0.8f,
                 Color{120, 232, 255, static_cast<unsigned char>(135 * pulse)});
    }

    rlEnableDepthMask();
    EndBlendMode();
}

// --- Save/Load Persistence ---------------------------------------------------

std::vector<bool> MilitaryBaseSystem::captureTurretDestroyed() const {
    std::vector<bool> out;
    out.reserve(turrets_.size());
    for (const auto& t : turrets_) {
        out.push_back(t->destroyed || t->health <= 0.0f);
    }
    return out;
}

void MilitaryBaseSystem::restoreState(const std::vector<bool>& turretDestroyed,
                                      const std::vector<ProductionOrder>& orders) {
    const size_t n = std::min(turrets_.size(), turretDestroyed.size());
    for (size_t i = 0; i < n; ++i) {
        if (turretDestroyed[i]) {
            turrets_[i]->destroyed = true;
            turrets_[i]->health = 0.0f;
            turrets_[i]->shield = 0.0f;
        }
    }
    orders_ = orders;
}
