#include "world/MilitaryBaseSystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "ai/TacticalMap.hpp"
#include "audio/SoundSystem.hpp"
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
                                               const Vector3& pivotWorld, int idx,
                                               int owningTeam)
    : index(idx), pivot(pivotWorld), damageSystem_(&ds) {
    teamId = owningTeam;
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

    // A ruined South Base has zero active lights, zero power, and zero live turrets.
    buildGeometry(damageSystem, spec_.ruined ? nullptr : lighting);
}

Color MilitaryBaseSystem::primaryAccentColor() const {
    if (!spec_.ruined && spec_.teamId == kPlayerTeam) {
        return Color{64, 182, 255, 255};
    }
    return kCrimsonGlow;
}

void MilitaryBaseSystem::addRubbleCluster(const Vector3& center, float radiusX,
                                          float radiusZ, int pieces,
                                          unsigned int seed) {
    unsigned int rng = seed ^ 0x9E3779B9u;
    const auto next01 = [&]() {
        rng = rng * 1664525u + 1013904223u;
        return static_cast<float>((rng >> 8) & 0xFFFFu) / 65535.0f;
    };
    for (int i = 0; i < pieces; ++i) {
        const float ox = (next01() * 2.0f - 1.0f) * radiusX;
        const float oz = (next01() * 2.0f - 1.0f) * radiusZ;
        const float sx = 1.6f + next01() * 3.8f;
        const float sy = 0.7f + next01() * 1.9f;
        const float sz = 1.6f + next01() * 3.8f;
        const float yaw = next01() * 3.14159f;
        const float pitch = (next01() - 0.5f) * 0.42f;
        const bool darkSteel = (i % 3 == 0);
        addDecorBox(Vector3{center.x + ox, center.y + sy * 0.45f, center.z + oz},
                    Vector3{sx, sy, sz},
                    darkSteel ? Color{36, 38, 42, 255} : Color{64, 62, 60, 255},
                    darkSteel ? SurfaceKind::Metal : SurfaceKind::Concrete,
                    false, 1.0f, yaw, pitch, 0.85f);
    }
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

    if (spec_.ruined) {
        color = Color{
            static_cast<unsigned char>(std::clamp(color.r * 0.72f + 6.0f, 0.0f, 255.0f)),
            static_cast<unsigned char>(std::clamp(color.g * 0.69f + 4.0f, 0.0f, 255.0f)),
            static_cast<unsigned char>(std::clamp(color.b * 0.66f + 2.0f, 0.0f, 255.0f)),
            color.a};
    }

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
    // Ruined base is completely dead/unpowered: suppress all glowing strips & lamps.
    if (spec_.ruined && emissive) return;
    if (spec_.ruined) {
        color = Color{
            static_cast<unsigned char>(std::clamp(color.r * 0.72f + 6.0f, 0.0f, 255.0f)),
            static_cast<unsigned char>(std::clamp(color.g * 0.69f + 4.0f, 0.0f, 255.0f)),
            static_cast<unsigned char>(std::clamp(color.b * 0.66f + 2.0f, 0.0f, 255.0f)),
            color.a};
    }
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
    if (spec_.ruined) {
        color = Color{
            static_cast<unsigned char>(std::clamp(color.r * 0.72f + 6.0f, 0.0f, 255.0f)),
            static_cast<unsigned char>(std::clamp(color.g * 0.69f + 4.0f, 0.0f, 255.0f)),
            static_cast<unsigned char>(std::clamp(color.b * 0.66f + 2.0f, 0.0f, 255.0f)),
            color.a};
    }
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

void MilitaryBaseSystem::addDetailedFactoryFacade(
    float x0, float x1, float z0, float z1, float y0, float y1,
    bool alongX, float outSign, Color panelCol, Color trimCol, Color glowCol,
    float skipCenter, float skipHalf) {
    const float h = y1 - y0;
    const float span = alongX ? (x1 - x0) : (z1 - z0);
    if (span < 6.0f || h < 6.0f) return;

    const float face = alongX ? (outSign > 0.0f ? z1 : z0) : (outSign > 0.0f ? x1 : x0);
    const int bays = std::max(2, static_cast<int>(std::lround(span / 14.0f)));
    const float step = span / static_cast<float>(bays);

    const float midX = (x0 + x1) * 0.5f;
    const float midZ = (z0 + z1) * 0.5f;
    const auto addBand = [&](float by, float bh, float proj, Color c, float taper = 0.88f) {
        if (alongX) {
            if (skipHalf > 0.1f && std::fabs(midX - skipCenter) < span * 0.5f) {
                const float lEnd = skipCenter - skipHalf;
                const float rStart = skipCenter + skipHalf;
                if (lEnd > x0 + 1.0f) {
                    addDecorBox(Vector3{(x0 + lEnd) * 0.5f, by, face + outSign * (proj * 0.5f)},
                                Vector3{lEnd - x0, bh, proj}, c, SurfaceKind::FacadeTrim,
                                false, 1.0f, 0.0f, 0.0f, taper);
                }
                if (x1 > rStart + 1.0f) {
                    addDecorBox(Vector3{(rStart + x1) * 0.5f, by, face + outSign * (proj * 0.5f)},
                                Vector3{x1 - rStart, bh, proj}, c, SurfaceKind::FacadeTrim,
                                false, 1.0f, 0.0f, 0.0f, taper);
                }
                return;
            }
            addDecorBox(Vector3{midX, by, face + outSign * (proj * 0.5f)},
                        Vector3{span, bh, proj}, c, SurfaceKind::FacadeTrim,
                        false, 1.0f, 0.0f, 0.0f, taper);
        } else {
            if (skipHalf > 0.1f && std::fabs(midZ - skipCenter) < span * 0.5f) {
                const float lEnd = skipCenter - skipHalf;
                const float rStart = skipCenter + skipHalf;
                if (lEnd > z0 + 1.0f) {
                    addDecorBox(Vector3{face + outSign * (proj * 0.5f), by, (z0 + lEnd) * 0.5f},
                                Vector3{proj, bh, lEnd - z0}, c, SurfaceKind::FacadeTrim,
                                false, 1.0f, 0.0f, 0.0f, taper);
                }
                if (z1 > rStart + 1.0f) {
                    addDecorBox(Vector3{face + outSign * (proj * 0.5f), by, (rStart + z1) * 0.5f},
                                Vector3{proj, bh, z1 - rStart}, c, SurfaceKind::FacadeTrim,
                                false, 1.0f, 0.0f, 0.0f, taper);
                }
                return;
            }
            addDecorBox(Vector3{face + outSign * (proj * 0.5f), by, midZ},
                        Vector3{proj, bh, span}, c, SurfaceKind::FacadeTrim,
                        false, 1.0f, 0.0f, 0.0f, taper);
        }
    };
    addBand(y0 + 1.1f, 2.2f, 0.72f, kDarkSteel, 0.76f);
    addBand(y0 + h * 0.52f, 0.95f, 0.62f, trimCol, 0.90f);
    addBand(y1 - 0.65f, 1.35f, 0.95f, kDarkSteel, 0.80f);

    for (int b = 0; b < bays; ++b) {
        const float a0 = (alongX ? x0 : z0) + static_cast<float>(b) * step;
        const float a1 = a0 + step;
        const float am = (a0 + a1) * 0.5f;
        if (skipHalf > 0.1f && std::fabs(am - skipCenter) < skipHalf + step * 0.42f) {
            continue;
        }
        const float bayW = step - 2.6f;
        const float lowerMidY = y0 + h * 0.27f;
        const float lowerH = std::max(2.2f, h * 0.34f);
        const float winMidY = y0 + h * 0.73f;
        const float winH = std::clamp(h * 0.24f, 2.4f, 5.2f);
        const float winW = std::max(3.6f, bayW * 0.74f);

        if (alongX) {
            addDecorBox(Vector3{am, lowerMidY, face + outSign * 0.24f},
                        Vector3{bayW, lowerH, 0.44f}, panelCol, SurfaceKind::FacadeTrim,
                        false, 1.0f, 0.0f, 0.0f, 0.94f);
            addDecorBox(Vector3{a0 + 0.6f, y0 + h * 0.5f, face + outSign * 0.42f},
                        Vector3{1.2f, h - 1.2f, 0.85f}, trimCol, SurfaceKind::FacadeTrim);
            addDecorBox(Vector3{am, winMidY, face + outSign * 0.22f},
                        Vector3{winW + 0.9f, winH + 0.9f, 0.46f}, kDarkSteel,
                        SurfaceKind::Metal);
            addDecorBox(Vector3{am, winMidY - winH * 0.5f - 0.32f, face + outSign * 0.46f},
                        Vector3{winW + 1.3f, 0.46f, 0.82f}, trimCol,
                        SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.84f);
            addDecorBox(Vector3{am, winMidY, face + outSign * 0.42f},
                        Vector3{winW, winH, 0.16f}, Color{36, 46, 56, 255},
                        SurfaceKind::Metal);
            addDecorBox(Vector3{am, winMidY - winH * 0.22f, face + outSign * 0.52f},
                        Vector3{winW - 0.4f, winH * 0.32f, 0.12f}, glowCol,
                        SurfaceKind::Default, true, 1.25f);
            for (const float mf : {-0.26f, 0.26f}) {
                addDecorBox(Vector3{am + winW * mf, winMidY, face + outSign * 0.54f},
                            Vector3{0.26f, winH + 0.2f, 0.30f}, kDarkSteel,
                            SurfaceKind::Metal);
            }
            if (b % 2 == 0) {
                addDecorPrism(Vector3{a1 - 0.9f, y0 + h * 0.5f, face + outSign * 0.65f},
                              Vector3{0.72f, h - 1.6f, 0.72f}, kFactoryTrim,
                              SurfaceKind::Metal, 1.0f);
            }
        } else {
            addDecorBox(Vector3{face + outSign * 0.24f, lowerMidY, am},
                        Vector3{0.44f, lowerH, bayW}, panelCol, SurfaceKind::FacadeTrim,
                        false, 1.0f, 0.0f, 0.0f, 0.94f);
            addDecorBox(Vector3{face + outSign * 0.42f, y0 + h * 0.5f, a0 + 0.6f},
                        Vector3{0.85f, h - 1.2f, 1.2f}, trimCol, SurfaceKind::FacadeTrim);
            addDecorBox(Vector3{face + outSign * 0.22f, winMidY, am},
                        Vector3{0.46f, winH + 0.9f, winW + 0.9f}, kDarkSteel,
                        SurfaceKind::Metal);
            addDecorBox(Vector3{face + outSign * 0.46f, winMidY - winH * 0.5f - 0.32f, am},
                        Vector3{0.82f, 0.46f, winW + 1.3f}, trimCol,
                        SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.84f);
            addDecorBox(Vector3{face + outSign * 0.42f, winMidY, am},
                        Vector3{0.16f, winH, winW}, Color{36, 46, 56, 255},
                        SurfaceKind::Metal);
            addDecorBox(Vector3{face + outSign * 0.52f, winMidY - winH * 0.22f, am},
                        Vector3{0.12f, winH * 0.32f, winW - 0.4f}, glowCol,
                        SurfaceKind::Default, true, 1.25f);
            for (const float mf : {-0.26f, 0.26f}) {
                addDecorBox(Vector3{face + outSign * 0.54f, winMidY, am + winW * mf},
                            Vector3{0.30f, winH + 0.2f, 0.26f}, kDarkSteel,
                            SurfaceKind::Metal);
            }
            if (b % 2 == 0) {
                addDecorPrism(Vector3{face + outSign * 0.65f, y0 + h * 0.5f, a1 - 0.9f},
                              Vector3{0.72f, h - 1.6f, 0.72f}, kFactoryTrim,
                              SurfaceKind::Metal, 1.0f);
            }
        }
    }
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
    const Vector3 floodCoords[4] = {
        Vector3{-28.0f, 26.0f, mapZ(405.0f)},  // SE Small Factory / Spine yard
        Vector3{ 32.0f, 26.0f, mapZ(412.0f)},  // SW Medium Factory apron
        Vector3{-42.0f, 28.0f, mapZ(520.0f)},  // NE Power Station / HQ north plaza
        Vector3{ 28.0f, 30.0f, mapZ(518.0f)},  // NW Large Titan Factory apron
    };
    if (spec_.ruined) {
        // Snapped/bent dead floodlight masts + battle craters across the yard.
        for (int i = 0; i < 4; ++i) {
            const Vector3& fp = floodCoords[i];
            const float mastH = (i % 2 == 0) ? fp.y * 0.48f : fp.y * 0.72f;
            const float lean = (i % 2 == 0) ? 0.32f : -0.18f;
            addDecorBox(Vector3{fp.x, mastH * 0.5f, fp.z}, Vector3{0.9f, mastH, 0.9f},
                        kDarkSteel, SurfaceKind::Metal, false, 1.0f, 0.0f, lean);
        }
        addRubbleCluster(Vector3{cx - 18.0f, 0.0f, mapZ(408.0f)}, 10.0f, 10.0f, 7, 101u);
        addRubbleCluster(Vector3{cx + 22.0f, 0.0f, mapZ(455.0f)}, 12.0f, 12.0f, 8, 202u);
        addRubbleCluster(Vector3{cx - 8.0f,  0.0f, mapZ(520.0f)}, 11.0f, 11.0f, 7, 303u);
    } else if (lighting != nullptr) {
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
    const float zMin = cz - spec_.halfZ;  // South wall
    const float zMax = cz + spec_.halfZ;  // North wall
    const float wH = spec_.wallHeight;    // 14u
    const float wT = spec_.wallThickness; // 4.5u
    const float gHalf = spec_.gateOpeningHalfW;  // 9.0u -> 18u opening
    const float gH = spec_.gateClearHeight;      // 18.5u clear height
    const Color accent = primaryAccentColor();

    // --- 1. Fortified Perimeter Walls (leaving 18u openings for Front & Rear gates) ---
    if (spec_.ruined) {
        // Half-destroyed perimeter walls: alternating scarred intact wall bays and
        // blasted-out breached gaps with jagged low rubble stumps & debris piles!
        const auto addRuinedWallX = [&](float zWall, float a0, float a1, unsigned int seed) {
            constexpr int kSegs = 4;
            const float step = (a1 - a0) / static_cast<float>(kSegs);
            for (int s = 0; s < kSegs; ++s) {
                const float sx0 = a0 + static_cast<float>(s) * step;
                const float sx1 = sx0 + step;
                const bool breached = ((s + static_cast<int>(seed)) % 2 == 0);
                if (breached) {
                    // Blown-out wall section: low jagged flank stumps + rubble pile.
                    addSolidVisual(Vector3{sx0, 0.0f, zWall - wT * 0.5f},
                                   Vector3{sx0 + step * 0.28f, wH * 0.34f, zWall + wT * 0.5f},
                                   kWallConcrete);
                    addSolidVisual(Vector3{sx1 - step * 0.25f, 0.0f, zWall - wT * 0.5f},
                                   Vector3{sx1, wH * 0.24f, zWall + wT * 0.5f},
                                   kWallConcrete);
                    addRubbleCluster(Vector3{(sx0 + sx1) * 0.5f, 0.0f, zWall},
                                     step * 0.38f, 5.5f, 6, seed + static_cast<unsigned int>(s * 31));
                } else {
                    const float segH = (s % 3 == 0) ? wH * 0.88f : wH;
                    addSolidVisual(Vector3{sx0, 0.0f, zWall - wT * 0.5f},
                                   Vector3{sx1, segH, zWall + wT * 0.5f}, kWallConcrete);
                    addSolidVisual(Vector3{sx0, segH, zWall - (wT + 1.0f) * 0.5f},
                                   Vector3{sx1, segH + 1.3f, zWall + (wT + 1.0f) * 0.5f},
                                   kWallArmor, SurfaceKind::Metal, /*blocksNav=*/false);
                }
            }
        };
        const auto addRuinedWallZ = [&](float xWall, unsigned int seed) {
            constexpr int kSegs = 6;
            const float step = (zMax - zMin) / static_cast<float>(kSegs);
            for (int s = 0; s < kSegs; ++s) {
                const float sz0 = zMin + static_cast<float>(s) * step;
                const float sz1 = sz0 + step;
                const bool breached = ((s + static_cast<int>(seed)) % 2 == 1);
                if (breached) {
                    addSolidVisual(Vector3{xWall - wT * 0.5f, 0.0f, sz0},
                                   Vector3{xWall + wT * 0.5f, wH * 0.32f, sz0 + step * 0.28f},
                                   kWallConcrete);
                    addRubbleCluster(Vector3{xWall, 0.0f, (sz0 + sz1) * 0.5f},
                                     5.5f, step * 0.38f, 6, seed + static_cast<unsigned int>(s * 43));
                } else {
                    const float segH = (s % 2 == 0) ? wH : wH * 0.82f;
                    addSolidVisual(Vector3{xWall - wT * 0.5f, 0.0f, sz0},
                                   Vector3{xWall + wT * 0.5f, segH, sz1}, kWallConcrete);
                    addSolidVisual(Vector3{xWall - (wT + 1.0f) * 0.5f, segH, sz0},
                                   Vector3{xWall + (wT + 1.0f) * 0.5f, segH + 1.3f, sz1},
                                   kWallArmor, SurfaceKind::Metal, /*blocksNav=*/false);
                }
            }
        };
        addRuinedWallX(zMin, xMin, cx - gHalf, 1u);
        addRuinedWallX(zMin, cx + gHalf, xMax, 2u);
        addRuinedWallX(zMax, xMin, cx - gHalf, 3u);
        addRuinedWallX(zMax, cx + gHalf, xMax, 4u);
        addRuinedWallZ(xMin, 5u);
        addRuinedWallZ(xMax, 6u);
    } else {
        // Intact fortified perimeter walls.
        addSolidVisual(Vector3{xMin, 0.0f, zMin - wT * 0.5f},
                       Vector3{cx - gHalf, wH, zMin + wT * 0.5f}, kWallConcrete);
        addSolidVisual(Vector3{cx + gHalf, 0.0f, zMin - wT * 0.5f},
                       Vector3{xMax, wH, zMin + wT * 0.5f}, kWallConcrete);
        addSolidVisual(Vector3{xMin, 0.0f, zMax - wT * 0.5f},
                       Vector3{cx - gHalf, wH, zMax + wT * 0.5f}, kWallConcrete);
        addSolidVisual(Vector3{cx + gHalf, 0.0f, zMax - wT * 0.5f},
                       Vector3{xMax, wH, zMax + wT * 0.5f}, kWallConcrete);
        addSolidVisual(Vector3{xMin - wT * 0.5f, 0.0f, zMin},
                       Vector3{xMin + wT * 0.5f, wH, zMax}, kWallConcrete);
        addSolidVisual(Vector3{xMax - wT * 0.5f, 0.0f, zMin},
                       Vector3{xMax + wT * 0.5f, wH, zMax}, kWallConcrete);

        const auto addWallDetailsX = [&](float zWall, float outSign) {
            addSolidVisual(Vector3{xMin, wH, zWall - (wT + 1.0f) * 0.5f},
                           Vector3{cx - gHalf, wH + 1.6f, zWall + (wT + 1.0f) * 0.5f},
                           kWallArmor, SurfaceKind::Metal, /*blocksNav=*/false);
            addSolidVisual(Vector3{cx + gHalf, wH, zWall - (wT + 1.0f) * 0.5f},
                           Vector3{xMax, wH + 1.6f, zWall + (wT + 1.0f) * 0.5f},
                           kWallArmor, SurfaceKind::Metal, /*blocksNav=*/false);
            for (const auto& wing : {std::pair<float, float>{xMin, cx - gHalf},
                                     std::pair<float, float>{cx + gHalf, xMax}}) {
                const float wx = (wing.first + wing.second) * 0.5f;
                const float wLen = wing.second - wing.first;
                addDecorBox(Vector3{wx, 1.25f, zWall + outSign * (wT * 0.5f + 0.55f)},
                            Vector3{wLen, 2.5f, 1.3f}, kWallArmor, SurfaceKind::FacadeTrim,
                            false, 1.0f, 0.0f, 0.0f, 0.65f);
                addDecorBox(Vector3{wx, wH * 0.52f, zWall},
                            Vector3{wLen, 0.95f, wT + 0.85f}, kFactoryTrim,
                            SurfaceKind::FacadeTrim);
                addDecorBox(Vector3{wx, 2.75f, zWall + outSign * (wT * 0.5f + 0.30f)},
                            Vector3{wLen - 4.0f, 0.42f, 0.26f}, kHazardYellow,
                            SurfaceKind::Default);
            }
            for (float x = xMin + 18.0f; x <= xMax - 18.0f; x += 20.0f) {
                if (std::fabs(x - cx) < gHalf + 12.0f) continue;
                addDecorPrism(Vector3{x, wH * 0.50f, zWall + outSign * (wT * 0.5f + 0.70f)},
                              Vector3{2.8f, wH + 0.8f, 2.4f}, kDarkSteel,
                              SurfaceKind::FacadeTrim, 0.90f);
                addDecorBox(Vector3{x, wH - 1.2f, zWall + outSign * (wT * 0.5f + 1.85f)},
                            Vector3{1.5f, 0.48f, 0.26f}, accent,
                            SurfaceKind::Default, true, 1.55f);
                addDecorBox(Vector3{x, wH + 2.35f, zWall + outSign * (wT * 0.35f)},
                            Vector3{6.5f, 1.6f, 1.6f}, kDarkSteel, SurfaceKind::FacadeTrim,
                            false, 1.0f, 0.0f, 0.0f, 0.86f);
                const float bx = x + 10.0f;
                if (bx <= xMax - 14.0f && std::fabs(bx - cx) >= gHalf + 13.0f) {
                    addDecorBox(Vector3{bx, wH * 0.50f, zWall},
                                Vector3{14.2f, wH - 4.2f, wT + 0.40f}, kWallArmor,
                                SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.96f);
                    addDecorBox(Vector3{bx, wH * 0.74f, zWall + outSign * (wT * 0.5f + 0.32f)},
                                Vector3{6.4f, 1.15f, 0.30f}, kDarkSteel, SurfaceKind::Metal);
                }
            }
        };
        addWallDetailsX(zMin, -1.0f);
        addWallDetailsX(zMax, 1.0f);

        const auto addWallDetailsZ = [&](float xWall, float outSign) {
            addSolidVisual(Vector3{xWall - (wT + 1.0f) * 0.5f, wH, zMin},
                           Vector3{xWall + (wT + 1.0f) * 0.5f, wH + 1.6f, zMax},
                           kWallArmor, SurfaceKind::Metal, /*blocksNav=*/false);
            const float wz = (zMin + zMax) * 0.5f;
            const float wLen = zMax - zMin;
            addDecorBox(Vector3{xWall + outSign * (wT * 0.5f + 0.55f), 1.25f, wz},
                        Vector3{1.3f, 2.5f, wLen}, kWallArmor, SurfaceKind::FacadeTrim,
                        false, 1.0f, 0.0f, 0.0f, 0.65f);
            addDecorBox(Vector3{xWall, wH * 0.52f, wz},
                        Vector3{wT + 0.85f, 0.95f, wLen}, kFactoryTrim,
                        SurfaceKind::FacadeTrim);
            addDecorBox(Vector3{xWall + outSign * (wT * 0.5f + 0.30f), 2.75f, wz},
                        Vector3{0.26f, 0.42f, wLen - 4.0f}, kHazardYellow,
                        SurfaceKind::Default);
            for (float z = zMin + 18.0f; z <= zMax - 18.0f; z += 22.0f) {
                addDecorPrism(Vector3{xWall + outSign * (wT * 0.5f + 0.70f), wH * 0.50f, z},
                              Vector3{2.4f, wH + 0.8f, 2.8f}, kDarkSteel,
                              SurfaceKind::FacadeTrim, 0.90f);
                addDecorBox(Vector3{xWall + outSign * (wT * 0.5f + 1.85f), wH - 1.2f, z},
                            Vector3{0.26f, 0.48f, 1.5f}, accent,
                            SurfaceKind::Default, true, 1.55f);
                addDecorBox(Vector3{xWall + outSign * (wT * 0.35f), wH + 2.35f, z},
                            Vector3{1.6f, 1.6f, 6.5f}, kDarkSteel, SurfaceKind::FacadeTrim,
                            false, 1.0f, 0.0f, 0.0f, 0.86f);
                const float bz = z + 11.0f;
                if (bz <= zMax - 14.0f) {
                    addDecorBox(Vector3{xWall, wH * 0.50f, bz},
                                Vector3{wT + 0.40f, wH - 4.2f, 15.6f}, kWallArmor,
                                SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.96f);
                    addDecorBox(Vector3{xWall + outSign * (wT * 0.5f + 0.32f), wH * 0.74f, bz},
                                Vector3{0.30f, 1.15f, 6.4f}, kDarkSteel, SurfaceKind::Metal);
                }
            }
        };
        addWallDetailsZ(xMin, -1.0f);
        addWallDetailsZ(xMax, 1.0f);
    }

    // --- 2. Fortified Front & Rear Gatehouses + Animated Blast Gates ---
    // Front Gate always faces the city center (-Z for North Base, +Z for South Base).
    const float gateZs[2] = {spec_.mirrorZ ? zMax : zMin,
                             spec_.mirrorZ ? zMin : zMax};
    for (int g = 0; g < 2; ++g) {
        BlastGate& gate = gates_[static_cast<size_t>(g)];
        gate.center = Vector3{cx, 0.0f, gateZs[g]};
        gate.openingHalfW = gHalf;
        gate.clearHeight = gH;
        gate.thickness = 2.6f;
        gate.openFrac = spec_.ruined ? ((g == 0) ? 0.74f : 0.66f) : 0.0f;
        gate.isFront = (g == 0);

        const float faceSign = (gateZs[g] < cz) ? -1.0f : 1.0f;
        if (spec_.ruined && g == 1) {
            // Rear gatehouse lintel collapsed on one side in the ruined base.
            addSolidVisual(Vector3{cx - gHalf - 2.0f, gH, gateZs[g] - 3.6f},
                           Vector3{cx - 1.5f, gH + 4.4f, gateZs[g] + 3.6f},
                           kWallArmor, SurfaceKind::Metal, /*blocksNav=*/false,
                           /*walkableTop=*/false, /*ceilingBlock=*/true);
            addRubbleCluster(Vector3{cx + 5.0f, 0.0f, gateZs[g] + faceSign * 4.5f},
                             6.0f, 5.0f, 6, 707u);
        } else {
            addSolidVisual(Vector3{cx - gHalf - 2.0f, gH, gateZs[g] - 3.6f},
                           Vector3{cx + gHalf + 2.0f, gH + 5.2f, gateZs[g] + 3.6f},
                           kWallArmor, SurfaceKind::Metal, /*blocksNav=*/false,
                           /*walkableTop=*/false, /*ceilingBlock=*/true);
            addDecorBox(Vector3{cx, gH + 1.2f, gateZs[g] + faceSign * 3.75f},
                        Vector3{gHalf * 1.85f, 0.65f, 0.35f}, accent,
                        SurfaceKind::Default, true, 1.8f);
            addDecorBox(Vector3{cx, gH + 3.6f, gateZs[g] + faceSign * 3.75f},
                        Vector3{gHalf * 1.40f, 0.45f, 0.35f}, kHazardYellow,
                        SurfaceKind::Metal);
            for (const float gx : {-7.0f, 0.0f, 7.0f}) {
                addDecorBox(Vector3{cx + gx, gH + 6.4f, gateZs[g]},
                            Vector3{1.4f, 2.4f, 5.2f}, kDarkSteel, SurfaceKind::Metal);
            }
        }
        if (lighting != nullptr) {
            const Vector3 lightRgb = (spec_.teamId == kPlayerTeam)
                                         ? Vector3{0.28f, 0.72f, 1.0f}
                                         : Vector3{1.0f, 0.32f, 0.22f};
            const int lid = lighting->registerPointLight(
                Vector3{cx, gH - 1.2f, gateZs[g] + faceSign * 5.0f},
                lightRgb, 2.4f, 34.0f, false, 0, true);
            if (lid >= 0) lightIds_.push_back(lid);
        }
    }

    // --- 3. 8 Fortified Guard Towers (2 flanking Front Gate, 2 flanking Rear Gate, 4 Corners) ---
    const Vector3 towerPositions[8] = {
        Vector3{cx - gHalf - 6.5f, 0.0f, gateZs[0]},  // 0: Front Gate East
        Vector3{cx + gHalf + 6.5f, 0.0f, gateZs[0]},  // 1: Front Gate West
        Vector3{cx - gHalf - 6.5f, 0.0f, gateZs[1]},  // 2: Rear Gate East
        Vector3{cx + gHalf + 6.5f, 0.0f, gateZs[1]},  // 3: Rear Gate West
        Vector3{xMin, 0.0f, gateZs[0]},               // 4: Front-East Corner
        Vector3{xMax, 0.0f, gateZs[0]},               // 5: Front-West Corner
        Vector3{xMin, 0.0f, gateZs[1]},               // 6: Rear-East Corner
        Vector3{xMax, 0.0f, gateZs[1]},               // 7: Rear-West Corner
    };

    constexpr float kTowerHalf = 5.4f;
    constexpr float kTowerH = 22.0f;
    for (int i = 0; i < 8; ++i) {
        const Vector3& tp = towerPositions[i];
        const bool shearedTower = spec_.ruined && (i == 0 || i == 3 || i == 5 || i == 6);
        const float tH = shearedTower ? (13.0f + static_cast<float>(i % 3) * 1.4f) : kTowerH;
        // Solid reinforced tower shaft.
        addSolidVisual(Vector3{tp.x - kTowerHalf, 0.0f, tp.z - kTowerHalf},
                       Vector3{tp.x + kTowerHalf, tH, tp.z + kTowerHalf},
                       kTowerConcrete, SurfaceKind::Concrete);
        const float plinthHalf = kTowerHalf * 1.12f;
        addSolidVisual(Vector3{tp.x - plinthHalf, 0.0f, tp.z - plinthHalf},
                       Vector3{tp.x + plinthHalf, 6.0f, tp.z + plinthHalf},
                       kWallArmor, SurfaceKind::Metal, /*blocksNav=*/false);
        if (!shearedTower) {
            const float collarHalf = kTowerHalf * 1.10f;
            addSolidVisual(Vector3{tp.x - collarHalf, tH - 2.6f, tp.z - collarHalf},
                           Vector3{tp.x + collarHalf, tH - 0.5f, tp.z + collarHalf},
                           kDarkSteel, SurfaceKind::Metal, /*blocksNav=*/false);
            for (const float sx : {-1.0f, 1.0f}) {
                for (const float sz : {-1.0f, 1.0f}) {
                    addDecorPrism(Vector3{tp.x + sx * (kTowerHalf + 0.15f), tH * 0.5f,
                                          tp.z + sz * (kTowerHalf + 0.15f)},
                                  Vector3{2.1f, tH, 2.1f}, kDarkSteel, SurfaceKind::FacadeTrim, 0.96f);
                }
            }
            addDecorPrism(Vector3{tp.x, tH + 0.4f, tp.z},
                          Vector3{kTowerHalf * 2.18f, 1.1f, kTowerHalf * 2.18f},
                          kWallArmor, SurfaceKind::FacadeTrim, 0.88f);
            addDecorBox(Vector3{tp.x, tH - 2.6f, tp.z},
                        Vector3{kTowerHalf * 2.12f, 0.45f, kTowerHalf * 2.12f},
                        accent, SurfaceKind::Default, true, 1.7f);
            addDecorBox(Vector3{tp.x, 12.2f, tp.z},
                        Vector3{kTowerHalf * 2.08f, 3.2f, kTowerHalf * 2.08f},
                        kWallArmor, SurfaceKind::FacadeTrim);
            addDecorBox(Vector3{tp.x, 12.2f, tp.z},
                        Vector3{kTowerHalf * 2.14f, 0.95f, 5.2f},
                        kDarkSteel, SurfaceKind::Metal);
            addDecorBox(Vector3{tp.x, 12.2f, tp.z},
                        Vector3{5.2f, 0.95f, kTowerHalf * 2.14f},
                        kDarkSteel, SurfaceKind::Metal);
            addDecorBox(Vector3{tp.x, 12.2f, tp.z},
                        Vector3{kTowerHalf * 2.16f, 0.34f, 3.8f},
                        kAmberGlow, SurfaceKind::Default, true, 1.35f);
            addDecorBox(Vector3{tp.x, 12.2f, tp.z},
                        Vector3{3.8f, 0.34f, kTowerHalf * 2.16f},
                        kAmberGlow, SurfaceKind::Default, true, 1.35f);
            addSolidVisual(Vector3{tp.x - 1.9f, tH, tp.z - 1.9f},
                           Vector3{tp.x + 1.9f, tH + 2.55f, tp.z + 1.9f},
                           kDarkSteel, SurfaceKind::Metal, /*blocksNav=*/false);
        } else {
            // Jagged rubble cap on sheared ruined tower + base debris.
            addRubbleCluster(Vector3{tp.x, tH, tp.z}, 3.6f, 3.6f, 4, 800u + static_cast<unsigned int>(i * 19));
            addRubbleCluster(Vector3{tp.x, 0.0f, tp.z + (tp.z < cz ? -7.5f : 7.5f)},
                             5.5f, 5.5f, 5, 850u + static_cast<unsigned int>(i * 23));
        }

        if (spec_.ruined) {
            // Non-functional destroyed scorched turret wreck atop standing towers (0 live turrets!).
            if (!shearedTower) {
                addDecorBox(Vector3{tp.x, tH + 3.0f, tp.z}, Vector3{3.4f, 1.0f, 3.4f},
                            Color{26, 26, 28, 255}, SurfaceKind::Metal, false, 1.0f,
                            0.45f * static_cast<float>(i), 0.16f);
            }
        } else {
            // Automated Dual-Rifle Turret mounted atop the elevated pedestal.
            const Vector3 pivot{tp.x, tH + 3.55f, tp.z};
            auto turret = std::make_unique<TurretEntity>(damageSystem, pivot, i, spec_.teamId);
            turret->yaw = (tp.z < cz) ? PI : 0.0f;
            turrets_.push_back(std::move(turret));
        }
    }
}

void MilitaryBaseSystem::buildSmallFactory(LightingSystem* lighting) {
    // Small Robot Factory (52u x 42u x 18u, open +X rollout bay).
    const float x0 = -142.0f, x1 = -90.0f;
    const auto [z0, z1] = mapZSpan(381.0f, 423.0f);
    const float h = 18.0f;
    const float wallT = 3.0f;
    const float bayHalfZ = 6.2f;  // 12.4u clear bay width
    const float bayH = 11.5f;
    const float midZ = (z0 + z1) * 0.5f;
    smallFactoryPad_ = Vector3{-104.0f, 0.0f, midZ};

    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "SMALL FACTORY", Color{235, 165, 72, 220}});

    const float backH = spec_.ruined ? h * 0.52f : h;
    const float sideZ1H = spec_.ruined ? h * 0.44f : h;

    // Back (-X), South (-Z), North (+Z) walls + Roof + Front (+X) flanking portal walls
    // clad in corrugated riveted IndustrialWall steel + full detailed IndustrialFloor bay!
    addSolidVisual(Vector3{x0, 0.0f, z0}, Vector3{x0 + wallT, backH, z1}, kFactorySteel, SurfaceKind::IndustrialWall);
    addSolidVisual(Vector3{x0, 0.0f, z0}, Vector3{x1, h, z0 + wallT}, kFactorySteel, SurfaceKind::IndustrialWall);
    addSolidVisual(Vector3{x0, 0.0f, z1 - wallT}, Vector3{x1, sideZ1H, z1}, kFactorySteel, SurfaceKind::IndustrialWall);
    addSolidVisual(Vector3{x1 - wallT, 0.0f, z0}, Vector3{x1, h, midZ - bayHalfZ}, kFactorySteel, SurfaceKind::IndustrialWall);
    addSolidVisual(Vector3{x1 - wallT, 0.0f, midZ + bayHalfZ}, Vector3{x1, sideZ1H, z1}, kFactorySteel, SurfaceKind::IndustrialWall);
    addDecorBox(Vector3{(x0 + x1) * 0.5f, 0.06f, midZ},
                Vector3{(x1 - x0) - wallT * 2.0f, 0.08f, (z1 - z0) - wallT * 2.0f},
                Color{96, 102, 110, 255}, SurfaceKind::IndustrialFloor);
    // Rollout guide tracks + interior steel dado ribs & roof trusses
    for (const float rz : {midZ - 4.4f, midZ + 4.4f}) {
        addDecorBox(Vector3{(x0 + x1) * 0.5f + 4.0f, 0.115f, rz},
                    Vector3{(x1 - x0) - 12.0f, 0.03f, 0.42f},
                    kHazardYellow, SurfaceKind::Metal);
    }
    for (float rx = x0 + 10.0f; rx <= x1 - 10.0f; rx += 12.0f) {
        addDecorBox(Vector3{rx, h * 0.5f, z0 + wallT + 0.35f}, Vector3{0.85f, h - 2.0f, 0.7f}, kDarkSteel, SurfaceKind::Metal);
        addDecorBox(Vector3{rx, sideZ1H * 0.5f, z1 - wallT - 0.35f}, Vector3{0.85f, sideZ1H - 2.0f, 0.7f}, kDarkSteel, SurfaceKind::Metal);
    }
    addDecorBox(Vector3{(x0 + x1) * 0.5f, 1.15f, z0 + wallT + 0.18f},
                Vector3{(x1 - x0) - wallT * 2.0f, 2.3f, 0.32f}, kDarkSteel, SurfaceKind::Metal);
    addDecorBox(Vector3{(x0 + x1) * 0.5f, 1.15f, z1 - wallT - 0.18f},
                Vector3{(x1 - x0) - wallT * 2.0f, 2.3f, 0.32f}, kDarkSteel, SurfaceKind::Metal);
    addDecorBox(Vector3{x0 + wallT + 0.18f, 1.15f, midZ},
                Vector3{0.32f, 2.3f, (z1 - z0) - wallT * 2.0f}, kDarkSteel, SurfaceKind::Metal);
    if (!spec_.ruined) {
        addSolidVisual(Vector3{x1 - wallT, bayH, midZ - bayHalfZ}, Vector3{x1, h, midZ + bayHalfZ},
                       kWallArmor, SurfaceKind::Metal, false, false, true);
        addSolidVisual(Vector3{x0, h - 1.4f, z0}, Vector3{x1, h, z1},
                       kDarkSteel, SurfaceKind::Metal, false, false, true);
    } else {
        // Half-collapsed roof: only a jagged front-south sliver remains, interior caved in!
        addSolidVisual(Vector3{x0 + 22.0f, h - 1.4f, z0}, Vector3{x1, h, midZ - 2.0f},
                       kDarkSteel, SurfaceKind::Metal, false, false, true);
        addRubbleCluster(Vector3{(x0 + x1) * 0.5f, 0.0f, midZ + 4.0f}, 16.0f, 12.0f, 10, 1111u);
    }

    // City-grade architectural wall facades: recessed panels, framed clerestory
    // foundry windows, belt courses, exterior pipes & rooftop HVAC chillers!
    addDetailedFactoryFacade(x0, x1, z0, z1, 0.0f, h, true, -1.0f, kWallArmor, kFactoryTrim, kAmberGlow);
    if (!spec_.ruined) {
        addDetailedFactoryFacade(x0, x1, z0, z1, 0.0f, h, true, +1.0f, kWallArmor, kFactoryTrim, kAmberGlow);
        addDetailedFactoryFacade(x0, x1, z0, z1, 0.0f, h, false, -1.0f, kWallArmor, kFactoryTrim, kAmberGlow);
    }
    addDetailedFactoryFacade(x0, x1, z0, z1, 0.0f, h, false, +1.0f, kWallArmor, kFactoryTrim, kAmberGlow,
                             midZ, bayHalfZ + 1.2f);
    if (!spec_.ruined) {
        for (const float hxC : {x0 + 20.0f, x1 - 14.0f}) {
            addDecorBox(Vector3{hxC, h + 1.5f, z0 + 9.0f}, Vector3{6.0f, 3.0f, 4.2f},
                        kWallArmor, SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0.90f);
        }
    }

    // Rounded 8-sided corner armor drums + sawtooth roof ridges + cylindrical smokestacks
    for (const float cxC : {x0, x1}) {
        for (const float czC : {z0, z1}) {
            const float cH = (spec_.ruined && czC == z1) ? (h * 0.48f) : h;
            addDecorPrism(Vector3{cxC, cH * 0.5f, czC}, Vector3{4.4f, cH + 1.2f, 4.4f},
                          kDarkSteel, SurfaceKind::FacadeTrim, 0.96f);
            addDecorPrism(Vector3{cxC, 1.6f, czC}, Vector3{5.4f, 3.2f, 5.4f},
                          kWallArmor, SurfaceKind::Metal, 0.80f);
        }
    }
    if (!spec_.ruined) {
        for (int s = 0; s < 3; ++s) {
            const float sx = x0 + 10.0f + static_cast<float>(s) * 15.0f;
            addDecorBox(Vector3{sx, h + 1.8f, midZ}, Vector3{9.0f, 3.6f, (z1 - z0) - 4.0f},
                        kFactoryTrim, SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.72f);
        }
    }
    for (const float sz : {z0 + 8.0f, z1 - 8.0f}) {
        const float stackH = spec_.ruined ? ((sz < midZ) ? 7.5f : 4.2f) : 13.6f;
        const float stackBase = spec_.ruined ? backH : h;
        addDecorPrism(Vector3{x0 + 8.0f, stackBase + stackH * 0.5f, sz}, Vector3{4.4f, stackH, 4.4f},
                      kDarkSteel, SurfaceKind::Metal, 0.78f);
        if (!spec_.ruined) {
            addDecorPrism(Vector3{x0 + 8.0f, h + 10.5f, sz}, Vector3{4.3f, 1.1f, 4.3f},
                          kHazardYellow, SurfaceKind::FacadeTrim, 1.0f);
            addDecorBox(Vector3{x0 + 8.0f, h + 13.8f, sz}, Vector3{3.6f, 0.6f, 3.6f},
                        kAmberGlow, SurfaceKind::Default, true, 1.7f);
        }
    }
    // Interior overhead assembly gantry & twin articulated robotic welder arms!
    if (!spec_.ruined) {
        addDecorBox(Vector3{smallFactoryPad_.x, bayH + 1.6f, midZ},
                    Vector3{3.2f, 1.4f, (z1 - z0) - 8.0f}, kHazardYellow, SurfaceKind::Metal);
        for (const float wz : {midZ - 4.8f, midZ + 4.8f}) {
            addDecorPrism(Vector3{smallFactoryPad_.x, bayH - 1.2f, wz},
                          Vector3{1.1f, 4.2f, 1.1f}, kDarkSteel, SurfaceKind::Metal, 0.75f);
            addDecorBox(Vector3{smallFactoryPad_.x, bayH - 3.6f, wz + (wz < midZ ? 1.4f : -1.4f)},
                        Vector3{0.7f, 2.8f, 0.7f}, kFactoryTrim, SurfaceKind::Metal,
                        false, 1.0f, 0.0f, wz < midZ ? -0.45f : 0.45f);
        }
        addDecorBox(Vector3{x1 + 0.35f, bayH + 0.7f, midZ}, Vector3{0.5f, 0.9f, bayHalfZ * 2.0f + 2.0f},
                    kHazardYellow, SurfaceKind::Default);
        addDecorBox(Vector3{x1 + 0.45f, bayH + 2.1f, midZ}, Vector3{0.4f, 0.55f, bayHalfZ * 1.6f},
                    kAmberGlow, SurfaceKind::Default, true, 1.8f);
    }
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
    // Bigger Medium Robot Factory (68u x 52u x 23u, open -X rollout bay).
    const float x0 = 58.0f, x1 = 126.0f;
    const auto [z0, z1] = mapZSpan(386.0f, 438.0f);
    const float h = 23.0f;
    const float wallT = 3.5f;
    const float bayHalfZ = 7.8f;  // 15.6u clear bay width
    const float bayH = 14.5f;
    const float midZ = (z0 + z1) * 0.5f;
    mediumFactoryPad_ = Vector3{74.0f, 0.0f, midZ};
    const Color accent = primaryAccentColor();

    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "MEDIUM FACTORY", Color{240, 128, 56, 220}});

    const float backH = spec_.ruined ? h * 0.48f : h;
    const float sideZ0H = spec_.ruined ? h * 0.42f : h;

    // Back (+X), South (-Z), North (+Z), Front (-X) portal wings clad in
    // corrugated IndustrialWall + full detailed IndustrialFloor bay & dado ribs!
    addSolidVisual(Vector3{x1 - wallT, 0.0f, z0}, Vector3{x1, backH, z1}, kFactorySteel, SurfaceKind::IndustrialWall);
    addSolidVisual(Vector3{x0, 0.0f, z0}, Vector3{x1, sideZ0H, z0 + wallT}, kFactorySteel, SurfaceKind::IndustrialWall);
    addSolidVisual(Vector3{x0, 0.0f, z1 - wallT}, Vector3{x1, h, z1}, kFactorySteel, SurfaceKind::IndustrialWall);
    addSolidVisual(Vector3{x0, 0.0f, z0}, Vector3{x0 + wallT, sideZ0H, midZ - bayHalfZ}, kFactorySteel, SurfaceKind::IndustrialWall);
    addSolidVisual(Vector3{x0, 0.0f, midZ + bayHalfZ}, Vector3{x0 + wallT, h, z1}, kFactorySteel, SurfaceKind::IndustrialWall);
    addDecorBox(Vector3{(x0 + x1) * 0.5f, 0.06f, midZ},
                Vector3{(x1 - x0) - wallT * 2.0f, 0.08f, (z1 - z0) - wallT * 2.0f},
                Color{96, 102, 110, 255}, SurfaceKind::IndustrialFloor);
    for (const float rz : {midZ - 5.8f, midZ + 5.8f}) {
        addDecorBox(Vector3{(x0 + x1) * 0.5f - 4.0f, 0.115f, rz},
                    Vector3{(x1 - x0) - 14.0f, 0.03f, 0.48f},
                    kHazardYellow, SurfaceKind::Metal);
    }
    for (float rx = x0 + 12.0f; rx <= x1 - 12.0f; rx += 14.0f) {
        addDecorBox(Vector3{rx, sideZ0H * 0.5f, z0 + wallT + 0.38f}, Vector3{1.0f, sideZ0H - 2.2f, 0.78f}, kDarkSteel, SurfaceKind::Metal);
        addDecorBox(Vector3{rx, h * 0.5f, z1 - wallT - 0.38f}, Vector3{1.0f, h - 2.2f, 0.78f}, kDarkSteel, SurfaceKind::Metal);
    }
    addDecorBox(Vector3{(x0 + x1) * 0.5f, 1.3f, z0 + wallT + 0.20f},
                Vector3{(x1 - x0) - wallT * 2.0f, 2.6f, 0.36f}, kDarkSteel, SurfaceKind::Metal);
    addDecorBox(Vector3{(x0 + x1) * 0.5f, 1.3f, z1 - wallT - 0.20f},
                Vector3{(x1 - x0) - wallT * 2.0f, 2.6f, 0.36f}, kDarkSteel, SurfaceKind::Metal);
    addDecorBox(Vector3{x1 - wallT - 0.20f, 1.3f, midZ},
                Vector3{0.36f, 2.6f, (z1 - z0) - wallT * 2.0f}, kDarkSteel, SurfaceKind::Metal);
    if (!spec_.ruined) {
        addSolidVisual(Vector3{x0, bayH, midZ - bayHalfZ}, Vector3{x0 + wallT, h, midZ + bayHalfZ},
                       kWallArmor, SurfaceKind::Metal, false, false, true);
        addSolidVisual(Vector3{x0, h - 1.6f, z0}, Vector3{x1, h, z1},
                       kDarkSteel, SurfaceKind::Metal, false, false, true);
    } else {
        addSolidVisual(Vector3{x0, h - 1.6f, midZ + 4.0f}, Vector3{x0 + 36.0f, h, z1},
                       kDarkSteel, SurfaceKind::Metal, false, false, true);
        addRubbleCluster(Vector3{(x0 + x1) * 0.5f, 0.0f, midZ - 5.0f}, 20.0f, 15.0f, 11, 2222u);
    }

    if (!spec_.ruined) {
        addDetailedFactoryFacade(x0, x1, z0, z1, 0.0f, h, true, -1.0f, kWallArmor, kFactoryTrim, kAmberGlow);
        addDetailedFactoryFacade(x0, x1, z0, z1, 0.0f, h, false, +1.0f, kWallArmor, kFactoryTrim, kAmberGlow);
    }
    addDetailedFactoryFacade(x0, x1, z0, z1, 0.0f, h, true, +1.0f, kWallArmor, kFactoryTrim, kAmberGlow);
    addDetailedFactoryFacade(x0, x1, z0, z1, 0.0f, h, false, -1.0f, kWallArmor, kFactoryTrim, kAmberGlow,
                             midZ, bayHalfZ + 1.5f);
    if (!spec_.ruined) {
        for (const float hxC : {x0 + 18.0f, x0 + 38.0f}) {
            addDecorBox(Vector3{hxC, h + 1.8f, midZ}, Vector3{7.2f, 3.6f, 5.2f},
                        kWallArmor, SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0.88f);
        }
    }

    for (const float cxC : {x0, x1}) {
        for (const float czC : {z0, z1}) {
            const float cH = (spec_.ruined && (czC == z0 || cxC == x1)) ? (h * 0.48f) : h;
            addDecorPrism(Vector3{cxC, cH * 0.5f, czC}, Vector3{5.2f, cH + 1.5f, 5.2f},
                          kDarkSteel, SurfaceKind::FacadeTrim, 0.96f);
            addDecorPrism(Vector3{cxC, 2.0f, czC}, Vector3{6.2f, 4.0f, 6.2f},
                          kWallArmor, SurfaceKind::Metal, 0.80f);
        }
    }
    if (!spec_.ruined) {
        for (float rx = x0 + 10.0f; rx <= x1 - 10.0f; rx += 14.0f) {
            addDecorBox(Vector3{rx, h * 0.5f, z0 - 0.8f}, Vector3{2.4f, h, 1.8f}, kDarkSteel, SurfaceKind::FacadeTrim);
            addDecorBox(Vector3{rx, h * 0.5f, z1 + 0.8f}, Vector3{2.4f, h, 1.8f}, kDarkSteel, SurfaceKind::FacadeTrim);
        }
    }
    for (const float sz : {z0 + 11.0f, z1 - 11.0f}) {
        const float stackH = spec_.ruined ? ((sz > midZ) ? 9.5f : 5.0f) : 18.0f;
        const float stackBase = spec_.ruined ? backH : h;
        addDecorPrism(Vector3{x1 - 10.0f, stackBase + stackH * 0.5f, sz}, Vector3{5.6f, stackH, 5.6f},
                      kDarkSteel, SurfaceKind::Metal, 0.76f);
        if (!spec_.ruined) {
            addDecorPrism(Vector3{x1 - 10.0f, h + 13.5f, sz}, Vector3{5.3f, 1.3f, 5.3f},
                          kHazardYellow, SurfaceKind::FacadeTrim, 1.0f);
            addDecorBox(Vector3{x1 - 10.0f, h + 18.2f, sz}, Vector3{4.4f, 0.7f, 4.4f},
                        accent, SurfaceKind::Default, true, 1.8f);
        }
    }
    if (!spec_.ruined) {
        addDecorBox(Vector3{mediumFactoryPad_.x, bayH + 2.0f, midZ},
                    Vector3{3.8f, 1.8f, (z1 - z0) - 10.0f}, kHazardYellow, SurfaceKind::Metal);
        for (const float wz : {midZ - 6.0f, midZ + 6.0f}) {
            addDecorPrism(Vector3{mediumFactoryPad_.x, bayH - 1.5f, wz},
                          Vector3{1.4f, 5.2f, 1.4f}, kDarkSteel, SurfaceKind::Metal, 0.75f);
        }
        addDecorBox(Vector3{x0 - 4.0f, bayH + 2.8f, midZ}, Vector3{9.0f, 2.2f, bayHalfZ * 2.4f},
                    kWallArmor, SurfaceKind::Metal);
        addDecorBox(Vector3{x0 - 0.35f, bayH + 0.8f, midZ}, Vector3{0.5f, 1.0f, bayHalfZ * 2.0f + 2.0f},
                    kHazardYellow, SurfaceKind::Default);
        addDecorBox(Vector3{x0 - 0.45f, bayH + 2.4f, midZ}, Vector3{0.4f, 0.65f, bayHalfZ * 1.6f},
                    kAmberGlow, SurfaceKind::Default, true, 1.9f);
    }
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
    // Colossal Large Robot (Titan) Factory (84u x 66u x 32u, open -X bay).
    const float x0 = 50.0f, x1 = 134.0f;
    const auto [z0, z1] = mapZSpan(485.0f, 551.0f);
    const float h = 32.0f;
    const float wallT = 4.2f;
    const float bayHalfZ = 10.5f;  // 21.0u clear Titan rollout portal!
    const float bayH = 20.5f;      // clears 14.8u-tall Large Titans with huge headroom!
    const float midZ = (z0 + z1) * 0.5f;
    largeFactoryPad_ = Vector3{68.0f, 0.0f, midZ};
    const Color accent = primaryAccentColor();

    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "LARGE FACTORY", Color{238, 76, 62, 230}});

    const float backH = spec_.ruined ? h * 0.46f : h;
    const float sideZ1H = spec_.ruined ? h * 0.42f : h;

    addSolidVisual(Vector3{x1 - wallT, 0.0f, z0}, Vector3{x1, backH, z1}, kWallArmor, SurfaceKind::IndustrialWall);
    addSolidVisual(Vector3{x0, 0.0f, z0}, Vector3{x1, h, z0 + wallT}, kWallArmor, SurfaceKind::IndustrialWall);
    addSolidVisual(Vector3{x0, 0.0f, z1 - wallT}, Vector3{x1, sideZ1H, z1}, kWallArmor, SurfaceKind::IndustrialWall);
    addSolidVisual(Vector3{x0, 0.0f, z0}, Vector3{x0 + wallT, h, midZ - bayHalfZ}, kWallArmor, SurfaceKind::IndustrialWall);
    addSolidVisual(Vector3{x0, 0.0f, midZ + bayHalfZ}, Vector3{x0 + wallT, sideZ1H, z1}, kWallArmor, SurfaceKind::IndustrialWall);
    addDecorBox(Vector3{(x0 + x1) * 0.5f, 0.06f, midZ},
                Vector3{(x1 - x0) - wallT * 2.0f, 0.08f, (z1 - z0) - wallT * 2.0f},
                Color{92, 98, 106, 255}, SurfaceKind::IndustrialFloor);
    for (const float rz : {midZ - 8.0f, midZ + 8.0f}) {
        addDecorBox(Vector3{(x0 + x1) * 0.5f - 5.0f, 0.115f, rz},
                    Vector3{(x1 - x0) - 16.0f, 0.03f, 0.58f},
                    kHazardYellow, SurfaceKind::Metal);
    }
    for (float rx = x0 + 14.0f; rx <= x1 - 14.0f; rx += 16.0f) {
        addDecorBox(Vector3{rx, h * 0.5f, z0 + wallT + 0.45f}, Vector3{1.2f, h - 2.4f, 0.90f}, kDarkSteel, SurfaceKind::Metal);
        addDecorBox(Vector3{rx, sideZ1H * 0.5f, z1 - wallT - 0.45f}, Vector3{1.2f, sideZ1H - 2.4f, 0.90f}, kDarkSteel, SurfaceKind::Metal);
    }
    addDecorBox(Vector3{(x0 + x1) * 0.5f, 1.55f, z0 + wallT + 0.22f},
                Vector3{(x1 - x0) - wallT * 2.0f, 3.1f, 0.42f}, kDarkSteel, SurfaceKind::Metal);
    addDecorBox(Vector3{(x0 + x1) * 0.5f, 1.55f, z1 - wallT - 0.22f},
                Vector3{(x1 - x0) - wallT * 2.0f, 3.1f, 0.42f}, kDarkSteel, SurfaceKind::Metal);
    addDecorBox(Vector3{x1 - wallT - 0.22f, 1.55f, midZ},
                Vector3{0.42f, 3.1f, (z1 - z0) - wallT * 2.0f}, kDarkSteel, SurfaceKind::Metal);
    if (!spec_.ruined) {
        addSolidVisual(Vector3{x0, bayH, midZ - bayHalfZ}, Vector3{x0 + wallT, h, midZ + bayHalfZ},
                       kDarkSteel, SurfaceKind::Metal, false, false, true);
        addSolidVisual(Vector3{x0, h - 2.0f, z0}, Vector3{x1, h, z1},
                       kDarkSteel, SurfaceKind::Metal, false, false, true);
    } else {
        // Half-caved colossal roof + fallen bridge crane girder wreckage inside.
        addSolidVisual(Vector3{x0, h - 2.0f, z0}, Vector3{x0 + 42.0f, h, midZ - 4.0f},
                       kDarkSteel, SurfaceKind::Metal, false, false, true);
        addDecorBox(Vector3{largeFactoryPad_.x + 12.0f, 3.8f, midZ + 6.0f},
                    Vector3{4.6f, 2.2f, 36.0f}, kHazardYellow, SurfaceKind::Metal,
                    false, 1.0f, 0.35f, 0.24f);
        addRubbleCluster(Vector3{(x0 + x1) * 0.5f, 0.0f, midZ + 4.0f}, 24.0f, 18.0f, 14, 3333u);
    }

    addDetailedFactoryFacade(x0, x1, z0, z1, 0.0f, h * 0.5f, true, -1.0f, kFactorySteel, kFactoryTrim, accent);
    addDetailedFactoryFacade(x0, x1, z0, z1, h * 0.5f, h, true, -1.0f, kFactorySteel, kFactoryTrim, accent);
    if (!spec_.ruined) {
        addDetailedFactoryFacade(x0, x1, z0, z1, 0.0f, h * 0.5f, true, +1.0f, kFactorySteel, kFactoryTrim, accent);
        addDetailedFactoryFacade(x0, x1, z0, z1, h * 0.5f, h, true, +1.0f, kFactorySteel, kFactoryTrim, accent);
        addDetailedFactoryFacade(x0, x1, z0, z1, 0.0f, h * 0.5f, false, +1.0f, kFactorySteel, kFactoryTrim, accent);
        addDetailedFactoryFacade(x0, x1, z0, z1, h * 0.5f, h, false, +1.0f, kFactorySteel, kFactoryTrim, accent);
    }
    addDetailedFactoryFacade(x0, x1, z0, z1, 0.0f, h, false, -1.0f, kFactorySteel, kFactoryTrim, accent,
                             midZ, bayHalfZ + 1.8f);

    for (const float cxC : {x0, x1}) {
        for (const float czC : {z0, z1}) {
            const float cH = (spec_.ruined && (czC == z1 || cxC == x1)) ? (h * 0.48f) : h;
            addDecorPrism(Vector3{cxC, cH * 0.5f, czC}, Vector3{6.4f, cH + 2.4f, 6.4f},
                          kDarkSteel, SurfaceKind::FacadeTrim, 0.94f);
            addDecorPrism(Vector3{cxC, 2.5f, czC}, Vector3{7.8f, 5.0f, 7.8f},
                          kWallArmor, SurfaceKind::Metal, 0.80f);
        }
    }
    if (!spec_.ruined) {
        for (float rx = x0 + 12.0f; rx <= x1 - 12.0f; rx += 15.0f) {
            addDecorBox(Vector3{rx, h * 0.5f, z0 - 1.2f}, Vector3{3.0f, h + 3.0f, 2.6f},
                        kDarkSteel, SurfaceKind::FacadeTrim);
            addDecorBox(Vector3{rx, h * 0.5f, z1 + 1.2f}, Vector3{3.0f, h + 3.0f, 2.6f},
                        kDarkSteel, SurfaceKind::FacadeTrim);
            addDecorBox(Vector3{rx, h + 2.6f, midZ}, Vector3{3.0f, 2.8f, (z1 - z0) + 4.8f},
                        kFactoryTrim, SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.78f);
        }
    }
    for (const float sz : {z0 + 14.0f, z1 - 14.0f}) {
        const float stackH = spec_.ruined ? ((sz < midZ) ? 9.0f : 4.5f) : 16.0f;
        const float stackBase = spec_.ruined ? backH : h;
        addDecorPrism(Vector3{x1 - 14.0f, stackBase + stackH * 0.5f, sz}, Vector3{7.6f, stackH, 7.6f},
                      kDarkSteel, SurfaceKind::Metal, 0.72f);
        if (!spec_.ruined) {
            addDecorPrism(Vector3{x1 - 14.0f, h + 12.5f, sz}, Vector3{6.8f, 1.6f, 6.8f},
                          kHazardYellow, SurfaceKind::FacadeTrim, 1.0f);
            addDecorBox(Vector3{x1 - 14.0f, h + 16.4f, sz}, Vector3{5.8f, 0.9f, 5.8f},
                        accent, SurfaceKind::Default, true, 2.0f);
        }
    }
    if (!spec_.ruined) {
        addDecorBox(Vector3{largeFactoryPad_.x, bayH + 3.0f, midZ},
                    Vector3{4.6f, 2.2f, (z1 - z0) - 12.0f}, kHazardYellow, SurfaceKind::Metal);
        for (const float wz : {midZ - 8.5f, midZ + 8.5f}) {
            addDecorPrism(Vector3{largeFactoryPad_.x, bayH - 1.5f, wz},
                          Vector3{1.9f, 6.8f, 1.9f}, kDarkSteel, SurfaceKind::Metal, 0.72f);
        }
        addDecorBox(Vector3{x0 - 6.0f, bayH + 3.6f, midZ}, Vector3{13.0f, 3.0f, bayHalfZ * 2.3f},
                    kDarkSteel, SurfaceKind::Metal);
        addDecorBox(Vector3{x0 - 0.45f, bayH + 1.1f, midZ}, Vector3{0.6f, 1.3f, bayHalfZ * 2.0f + 3.0f},
                    kHazardYellow, SurfaceKind::Default);
        addDecorBox(Vector3{x0 - 0.55f, bayH + 3.2f, midZ}, Vector3{0.5f, 0.85f, bayHalfZ * 1.75f},
                    accent, SurfaceKind::Default, true, 2.0f);
    }
    addDecorBox(Vector3{largeFactoryPad_.x, 0.16f, midZ}, Vector3{18.0f, 0.25f, 18.0f},
                kDarkSteel, SurfaceKind::Metal);

    if (lighting != nullptr) {
        const Vector3 lightRgb = (spec_.teamId == kPlayerTeam)
                                     ? Vector3{0.28f, 0.72f, 1.0f}
                                     : Vector3{1.0f, 0.30f, 0.18f};
        const int lid = lighting->registerPointLight(
            Vector3{x0 + 6.0f, bayH - 2.5f, midZ},
            lightRgb, 3.6f, 48.0f, false, 0, true);
        if (lid >= 0) lightIds_.push_back(lid);
    }
}

void MilitaryBaseSystem::buildPowerStation(LightingSystem* lighting) {
    // Large Fusion Power Station (72u x 56u, stacks up to 42u).
    const float x0 = -150.0f, x1 = -78.0f;
    const auto [z0, z1] = mapZSpan(504.0f, 560.0f);
    const auto [hallZ0, hallZ1] = mapZSpan(518.0f, 560.0f);
    const auto [busZ0, busZ1] = mapZSpan(522.0f, 540.0f);
    const float coolZ = mapZ(550.0f);
    const float coilZ = mapZ(510.5f);
    const float yardLightZ = mapZ(508.0f);
    const float hallH = spec_.ruined ? 14.5f : 26.0f;

    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "POWER STATION", Color{74, 212, 255, 225}});

    // Main reinforced turbine & reactor containment hall + detailed paneled facades.
    addSolidVisual(Vector3{x0, 0.0f, hallZ0}, Vector3{x1 - 12.0f, hallH, hallZ1},
                   kWallArmor, SurfaceKind::IndustrialWall);
    addDetailedFactoryFacade(x0, x1 - 12.0f, hallZ0, hallZ1, 0.0f, hallH, true, -1.0f,
                             kFactorySteel, kFactoryTrim, kFusionCyan);
    addDetailedFactoryFacade(x0, x1 - 12.0f, hallZ0, hallZ1, 0.0f, hallH, true, +1.0f,
                             kFactorySteel, kFactoryTrim, kFusionCyan);
    addDetailedFactoryFacade(x0, x1 - 12.0f, hallZ0, hallZ1, 0.0f, hallH, false, -1.0f,
                             kFactorySteel, kFactoryTrim, kFusionCyan);
    if (!spec_.ruined) {
        addDecorPrism(Vector3{(x0 + x1 - 12.0f) * 0.5f, hallH + 3.6f, (hallZ0 + hallZ1) * 0.5f},
                      Vector3{44.0f, 7.2f, 34.0f}, kDarkSteel, SurfaceKind::FacadeTrim, 0.58f);
        addDecorPrism(Vector3{(x0 + x1 - 12.0f) * 0.5f, hallH + 8.2f, (hallZ0 + hallZ1) * 0.5f},
                      Vector3{22.0f, 2.6f, 18.0f}, kFactoryTrim, SurfaceKind::Metal, 0.35f);
    } else {
        // Shattered half-dome wreckage atop the darkened hall.
        addRubbleCluster(Vector3{(x0 + x1 - 12.0f) * 0.5f, hallH, (hallZ0 + hallZ1) * 0.5f},
                         18.0f, 12.0f, 8, 4444u);
    }

    // 3 towering 8-sided hyperbolic-style cooling / plasma exhaust towers.
    for (int i = 0; i < 3; ++i) {
        const float sx = x0 + 12.0f + static_cast<float>(i) * 19.0f;
        const float cH = spec_.ruined ? (i == 1 ? 12.0f : 6.2f) : 17.0f;
        addDecorPrism(Vector3{sx, hallH + cH * 0.5f, coolZ}, Vector3{9.2f, cH, 9.2f},
                      kTowerConcrete, SurfaceKind::Concrete, 0.72f);
        if (!spec_.ruined) {
            addDecorPrism(Vector3{sx, hallH + 17.3f, coolZ}, Vector3{7.4f, 1.3f, 7.4f},
                          kDarkSteel, SurfaceKind::Metal, 1.08f);
            addDecorBox(Vector3{sx, hallH + 18.1f, coolZ}, Vector3{5.8f, 0.7f, 5.8f},
                        kFusionCyan, SurfaceKind::Default, true, 2.2f);
        }
    }

    // 4 exposed cylindrical Fusion Capacitor Coils along the transformer yard.
    for (int c = 0; c < 4; ++c) {
        const float cx = x0 + 10.0f + static_cast<float>(c) * 15.0f;
        const float coilH = spec_.ruined ? ((c % 2 == 0) ? 7.5f : 11.0f) : 15.0f;
        SolidBox sb;
        sb.min = Vector3{cx - 4.0f, 0.0f, coilZ - 4.0f};
        sb.max = Vector3{cx + 4.0f, coilH, coilZ + 4.0f};
        solids_.push_back(sb);
        addDecorPrism(Vector3{cx, coilH * 0.5f, coilZ}, Vector3{8.6f, coilH, 8.6f},
                      kDarkSteel, SurfaceKind::FacadeTrim, 0.92f);
        if (!spec_.ruined) {
            addDecorPrism(Vector3{cx, 15.6f, coilZ}, Vector3{7.2f, 1.8f, 7.2f},
                          kFactoryTrim, SurfaceKind::Metal, 0.45f);
            for (const float ry : {4.5f, 8.5f, 12.5f}) {
                addDecorBox(Vector3{cx, ry, coilZ}, Vector3{8.8f, 0.85f, 8.8f},
                            kFusionCyan, SurfaceKind::Default, true, 2.0f);
            }
            powerCoilAnchors_.push_back(Vector3{cx, 16.6f, coilZ});
        }
    }

    // High-voltage conduit busbar running East from the power yard toward HQ & Central Spine.
    addSolidVisual(Vector3{x1 - 12.0f, 0.0f, busZ0},
                   Vector3{x1, spec_.ruined ? 6.5f : 12.0f, busZ1},
                   kFactorySteel, SurfaceKind::Metal);
    if (!spec_.ruined) {
        addDecorBox(Vector3{x1 - 6.0f, 13.0f, (busZ0 + busZ1) * 0.5f}, Vector3{12.0f, 1.4f, 16.0f},
                    kFusionCyan, SurfaceKind::Default, true, 1.6f);
    }

    if (lighting != nullptr) {
        const int lid = lighting->registerPointLight(
            Vector3{(x0 + x1) * 0.5f, 14.0f, yardLightZ},
            Vector3{0.28f, 0.84f, 1.0f}, 3.4f, 52.0f, false, 0, true);
        if (lid >= 0) lightIds_.push_back(lid);
    }
}

void MilitaryBaseSystem::buildHeadquarters(LightingSystem* lighting) {
    // Central-East Command Citadel: 48u (X) x 58u (Z), 4 high-ceiling walkable
    // storeys (13.0u per level -> 12.2u headroom for Small & Medium robots!)
    // with 3 wide (10u) interior switchback ramps connecting every floor.
    const float x0 = -68.0f, x1 = -20.0f;
    const auto [z0, z1] = mapZSpan(425.0f, 483.0f);
    const float midX = (x0 + x1) * 0.5f;  // -44.0f
    const float midZ = (z0 + z1) * 0.5f;
    const float wallT = 2.0f;
    const int activeFloors = spec_.ruined ? 2 : kHqFloors;
    const float totalH = kHqFloorHeight * static_cast<float>(activeFloors);
    const bool entranceAtZ0 = !spec_.mirrorZ;
    const Color accent = primaryAccentColor();

    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "COMMAND HQ", Color{168, 128, 255, 230}});

    // Interior ground pad using detailed IndustrialFloor (saw-cut slabs, tread plates, drains).
    addDecorBox(Vector3{midX, 0.06f, midZ}, Vector3{(x1 - x0) - 2.0f, 0.06f, (z1 - z0) - 2.0f},
                kHqFloor, SurfaceKind::IndustrialFloor);

    // --- 1. Perimeter Walls per Floor (with wide 14u entrances on Level 0 & windows above) ---
    for (int f = 0; f < activeFloors; ++f) {
        const float yBot = static_cast<float>(f) * kHqFloorHeight;
        const float yTop = yBot + kHqFloorHeight;
        const bool navFloor = (f == 0);
        const bool shearedUpper = spec_.ruined && (f == activeFloors - 1);

        const auto buildWallZ = [&](float wz0, float wz1, bool hasEntrance, float glowOutSign) {
            if (f == 0 && hasEntrance) {
                addSolidVisual(Vector3{x0, yBot, wz0}, Vector3{midX - 7.0f, yTop, wz1},
                               kHqWall, SurfaceKind::IndustrialWall, true);
                addSolidVisual(Vector3{midX + 7.0f, yBot, wz0}, Vector3{x1, yTop, wz1},
                               kHqWall, SurfaceKind::IndustrialWall, true);
                addSolidVisual(Vector3{midX - 7.0f, yTop - 1.4f, wz0},
                               Vector3{midX + 7.0f, yTop, wz1},
                               kWallArmor, SurfaceKind::Metal, false, false, true);
                addDecorBox(Vector3{midX, yTop - 0.7f, (wz0 + wz1) * 0.5f + glowOutSign * (wallT * 0.5f + 0.25f)},
                            Vector3{15.0f, 0.55f, 0.35f}, accent, SurfaceKind::Default, true, 1.7f);
            } else {
                addSolidVisual(Vector3{x0, yBot, wz0}, Vector3{x1, yBot + 4.0f, wz1},
                               kHqWall, SurfaceKind::IndustrialWall, navFloor);
                if (!shearedUpper) {
                    addSolidVisual(Vector3{x0, yTop - 2.4f, wz0}, Vector3{x1, yTop, wz1},
                                   kWallArmor, SurfaceKind::Metal, false);
                }
                for (const float px : {x0, x0 + 16.0f, x1 - 16.0f, x1 - wallT}) {
                    const float colTop = shearedUpper ? (yBot + kHqFloorHeight * 0.55f) : yTop;
                    addSolidVisual(Vector3{px, yBot, wz0}, Vector3{px + wallT, colTop, wz1},
                                   kDarkSteel, SurfaceKind::Metal, navFloor);
                }
            }
        };

        // Z = z0 & Z = z1 walls (wide Level-0 entrance always faces Front Gate plaza).
        buildWallZ(z0, z0 + wallT, entranceAtZ0, -1.0f);
        buildWallZ(z1 - wallT, z1, !entranceAtZ0, +1.0f);

        // East wall (x = x0): armored structural wall with window slits.
        addSolidVisual(Vector3{x0, yBot, z0}, Vector3{x0 + wallT, yBot + 4.2f, z1},
                       kHqWall, SurfaceKind::IndustrialWall, navFloor);
        if (!shearedUpper) {
            addSolidVisual(Vector3{x0, yTop - 2.4f, z0}, Vector3{x0 + wallT, yTop, z1},
                           kWallArmor, SurfaceKind::Metal, false);
        }
        for (const float pz : {z0, z0 + 19.0f, z1 - 19.0f, z1 - wallT}) {
            const float colTop = shearedUpper ? (yBot + kHqFloorHeight * 0.62f) : yTop;
            addSolidVisual(Vector3{x0, yBot, pz}, Vector3{x0 + wallT, colTop, pz + wallT},
                           kDarkSteel, SurfaceKind::Metal, navFloor);
        }

        // West wall (x = x1, facing Central Spine Road): wide 14u x 11.8u main portal on Level 0!
        if (f == 0) {
            addSolidVisual(Vector3{x1 - wallT, yBot, z0}, Vector3{x1, yTop, midZ - 7.0f},
                           kHqWall, SurfaceKind::IndustrialWall, true);
            addSolidVisual(Vector3{x1 - wallT, yBot, midZ + 7.0f}, Vector3{x1, yTop, z1},
                           kHqWall, SurfaceKind::IndustrialWall, true);
            addSolidVisual(Vector3{x1 - wallT, yTop - 1.4f, midZ - 7.0f},
                           Vector3{x1, yTop, midZ + 7.0f},
                           kWallArmor, SurfaceKind::Metal, false, false, true);
            addDecorBox(Vector3{x1 + 0.25f, yTop - 0.7f, midZ}, Vector3{0.35f, 0.55f, 15.0f},
                        kFusionCyan, SurfaceKind::Default, true, 1.8f);
        } else {
            addSolidVisual(Vector3{x1 - wallT, yBot, z0}, Vector3{x1, yBot + 3.8f, z1},
                           kHqWall, SurfaceKind::IndustrialWall, false);
            if (!shearedUpper) {
                addSolidVisual(Vector3{x1 - wallT, yTop - 2.4f, z0}, Vector3{x1, yTop, z1},
                               kWallArmor, SurfaceKind::Metal, false);
            }
            for (const float pz : {z0, z0 + 19.0f, z1 - 19.0f, z1 - wallT}) {
                const float colTop = shearedUpper ? (yBot + kHqFloorHeight * 0.50f) : yTop;
                addSolidVisual(Vector3{x1 - wallT, yBot, pz}, Vector3{x1, colTop, pz + wallT},
                               kDarkSteel, SurfaceKind::Metal, false);
            }
        }
    }

    // --- 2. Wide Interior Switchback Ramps (10u wide, 38u run -> 19 deg slope) ---
    const float rampZA = mapZ(434.0f);
    const float rampZB = mapZ(472.0f);
    hqRamps_.push_back(RampSlab{-65.5f, -55.5f, rampZA, rampZB, 0.0f, kHqFloorHeight});
    if (!spec_.ruined) {
        hqRamps_.push_back(RampSlab{-32.5f, -22.5f, rampZB, rampZA, kHqFloorHeight, kHqFloorHeight * 2.0f});
        hqRamps_.push_back(RampSlab{-65.5f, -55.5f, rampZA, rampZB, kHqFloorHeight * 2.0f, kHqFloorHeight * 3.0f});
    }

    // Visual sloped ramp deck meshes + luminous guide strips on ramp edges.
    for (const RampSlab& r : hqRamps_) {
        const float rzMin = std::min(r.zStart, r.zEnd);
        const float rzMax = std::max(r.zStart, r.zEnd);
        const float dz = r.zEnd - r.zStart;
        const float rise = r.yEnd - r.yStart;
        const float len = std::sqrt(dz * dz + rise * rise);
        const float pitch = -std::atan2(rise, dz);
        const float thick = 0.7f;
        const Vector3 mid{(r.xMin + r.xMax) * 0.5f,
                          (r.yStart + r.yEnd) * 0.5f - thick * 0.5f,
                          (rzMin + rzMax) * 0.5f};
        addDecorBox(mid, Vector3{r.xMax - r.xMin, thick, len}, kHqRamp,
                    SurfaceKind::IndustrialFloor, false, 1.0f, 0.0f, pitch);
        for (const float ex : {r.xMin + 0.35f, r.xMax - 0.35f}) {
            addDecorBox(Vector3{ex, mid.y + thick * 0.52f, mid.z},
                        Vector3{0.25f, 0.14f, len * 0.96f},
                        kFusionCyan, SurfaceKind::Default, true, 1.4f, 0.0f, pitch);
        }
    }

    // --- 3. Upper Floor Slabs with Exact Cutouts Over Ascending Ramps ---
    const float inX0 = x0 + wallT;
    const float inX1 = x1 - wallT;
    const float inZ0 = z0 + wallT;
    const float inZ1 = z1 - wallT;

    for (int level = 1; level < activeFloors; ++level) {
        const float yTop = static_cast<float>(level) * kHqFloorHeight;
        const float yBot = yTop - kHqSlabThickness;
        const RampSlab& incomingRamp = hqRamps_[static_cast<size_t>(level - 1)];
        const float cutX0 = incomingRamp.xMin;
        const float cutX1 = incomingRamp.xMax;
        const float cutZ0 = std::min(incomingRamp.zStart, incomingRamp.zEnd);
        const float cutZ1 = std::max(incomingRamp.zStart, incomingRamp.zEnd);

        if (cutX0 > inX0 + 0.2f) {
            addSolidVisual(Vector3{inX0, yBot, inZ0}, Vector3{cutX0, yTop, inZ1},
                           kHqFloor, SurfaceKind::IndustrialFloor, false, true, true);
        }
        if (cutX1 < inX1 - 0.2f) {
            addSolidVisual(Vector3{cutX1, yBot, inZ0}, Vector3{inX1, yTop, inZ1},
                           kHqFloor, SurfaceKind::IndustrialFloor, false, true, true);
        }
        if (cutZ0 > inZ0 + 0.2f) {
            addSolidVisual(Vector3{cutX0, yBot, inZ0}, Vector3{cutX1, yTop, cutZ0},
                           kHqFloor, SurfaceKind::IndustrialFloor, false, true, true);
        }
        if (cutZ1 < inZ1 - 0.2f) {
            addSolidVisual(Vector3{cutX0, yBot, cutZ1}, Vector3{cutX1, yTop, inZ1},
                           kHqFloor, SurfaceKind::IndustrialFloor, false, true, true);
        }

        const float railX = (cutX0 < midX) ? (cutX1 + 0.45f) : (cutX0 - 0.45f);
        const float rZ0 = cutZ0 + (incomingRamp.zEnd < incomingRamp.zStart ? 1.4f : 0.2f);
        const float rZ1 = cutZ1 - (incomingRamp.zEnd > incomingRamp.zStart ? 1.4f : 0.2f);
        if (rZ1 > rZ0 + 1.0f) {
            addSolidVisual(Vector3{railX - 0.25f, yTop, rZ0},
                           Vector3{railX + 0.25f, yTop + 1.6f, rZ1},
                           kHazardYellow, SurfaceKind::Metal, false, false, false);
        }

        addDecorBox(Vector3{midX, yBot - 0.18f, midZ - 12.0f}, Vector3{18.0f, 0.25f, 1.1f},
                    Color{215, 236, 255, 255}, SurfaceKind::Default, true, 1.5f);
        addDecorBox(Vector3{midX, yBot - 0.18f, midZ + 12.0f}, Vector3{18.0f, 0.25f, 1.1f},
                    Color{215, 236, 255, 255}, SurfaceKind::Default, true, 1.5f);
    }

    // --- 4. Roof Deck + Towering Command Bridge & Spire (blown off in ruined base!) ---
    if (!spec_.ruined) {
        addSolidVisual(Vector3{x0, totalH - 1.2f, z0}, Vector3{x1, totalH, z1},
                       kDarkSteel, SurfaceKind::Metal, false, true, true);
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
        addDecorBox(Vector3{midX, totalH + 4.0f, midZ}, Vector3{26.0f, 8.0f, 30.0f},
                    kWallArmor, SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.86f);
        addDecorBox(Vector3{midX, totalH + 5.4f, midZ}, Vector3{26.8f, 1.1f, 30.8f},
                    accent, SurfaceKind::Default, true, 2.0f);
        addDecorPrism(Vector3{midX, totalH + 10.5f, mapZ(460.0f)}, Vector3{8.6f, 5.2f, 8.6f},
                      kFactoryTrim, SurfaceKind::FacadeTrim, 0.52f);
        addDecorPrism(Vector3{midX, totalH + 14.5f, mapZ(450.0f)}, Vector3{3.0f, 15.0f, 3.0f},
                      kDarkSteel, SurfaceKind::Metal, 0.35f);
        addDecorBox(Vector3{midX, totalH + 22.4f, mapZ(450.0f)}, Vector3{1.4f, 1.4f, 1.4f},
                    accent, SurfaceKind::Default, true, 2.6f);
    } else {
        // Sheared lower corner buttresses + collapsed upper-floor concrete debris on Level 1!
        for (const float sx : {x0 - 0.3f, x1 + 0.3f}) {
            for (const float sz : {z0 - 0.3f, z1 + 0.3f}) {
                const float bH = (sx == x0) ? (totalH * 0.95f) : (totalH * 0.72f);
                addDecorPrism(Vector3{sx, bH * 0.5f, sz}, Vector3{4.6f, bH, 4.6f},
                              kDarkSteel, SurfaceKind::FacadeTrim, 0.94f);
            }
        }
        addRubbleCluster(Vector3{midX + 4.0f, kHqFloorHeight, midZ}, 14.0f, 16.0f, 10, 5555u);
        addRubbleCluster(Vector3{midX - 6.0f, 0.0f, midZ + 4.0f}, 10.0f, 12.0f, 7, 5556u);
    }

    if (lighting != nullptr) {
        for (int f = 0; f < activeFloors; ++f) {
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
    if (!spec_.enabled || spec_.ruined) return;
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
    const float gateZ = gates_[0].center.z;            // Front gate (+358 North, -610 South)
    const float outSign = spec_.mirrorZ ? 1.0f : -1.0f;  // exit direction toward city center

    // Choose matching factory assembly pad & clear rollout path out the Front Gate.
    // The Small Robot Factory builds both SR1 (ScoutSR1) and SR2 (Standard) units!
    if (order.robotClass == RobotClass::Standard ||
        order.robotClass == RobotClass::ScoutSR1) {
        out.spawnPosition = smallFactoryPad_;
        out.spawnYaw = PI * 0.5f;  // facing +X out of bay
        out.rolloutWaypoints = {
            Vector3{-76.0f, 0.0f, smallFactoryPad_.z},
            Vector3{cx, 0.0f, smallFactoryPad_.z},
            Vector3{cx, 0.0f, gateZ - outSign * 18.0f},
            Vector3{cx, 0.0f, gateZ + outSign * 22.0f},
            order.targetPosition,
        };
    } else if (order.robotClass == RobotClass::Heavy) {
        out.spawnPosition = mediumFactoryPad_;
        out.spawnYaw = -PI * 0.5f;  // facing -X out of bay
        out.rolloutWaypoints = {
            Vector3{36.0f, 0.0f, mediumFactoryPad_.z},
            Vector3{cx, 0.0f, mediumFactoryPad_.z},
            Vector3{cx, 0.0f, gateZ - outSign * 18.0f},
            Vector3{cx, 0.0f, gateZ + outSign * 22.0f},
            order.targetPosition,
        };
    } else {
        out.spawnPosition = largeFactoryPad_;
        out.spawnYaw = -PI * 0.5f;  // facing -X out of Titan bay
        out.rolloutWaypoints = {
            Vector3{28.0f, 0.0f, largeFactoryPad_.z},
            Vector3{cx, 0.0f, largeFactoryPad_.z},
            Vector3{cx, 0.0f, gateZ - outSign * 18.0f},
            Vector3{cx, 0.0f, gateZ + outSign * 22.0f},
            order.targetPosition,
        };
    }
    return out;
}

std::vector<MilitaryBaseSystem::CompletedOrder>
MilitaryBaseSystem::advanceProductionOnly(float dt) {
    std::vector<CompletedOrder> completed;
    if (!spec_.enabled || spec_.ruined || dt <= 0.0f) return completed;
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
    LightingSystem* lighting,
    SoundSystem* soundSystem,
    const std::vector<TurretTarget>* combatTargets) {
    std::vector<CompletedOrder> completed;
    if (!spec_.enabled || spec_.ruined || dt <= 0.0f) return completed;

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
    const float rangeSq = kTurretRange * kTurretRange;
    const float timeNow = lighting != nullptr ? lighting->time() : 0.0f;

    const auto hasClearSight = [&](const Vector3& from, const Vector3& to, float dist) {
        if (tacticalMap != nullptr && !tacticalMap->lineOfSight(from, to)) {
            return false;
        }
        if (dist > 1.0f) {
            const Vector3 delta = Vector3Subtract(to, from);
            float baseT = dist;
            const Ray r{from, Vector3Scale(delta, 1.0f / dist)};
            if (rayHit(r, dist - 2.0f, baseT) && baseT < dist - 2.0f) {
                return false;
            }
            const auto& cands = arena.rayCandidates(r.position, r.direction, dist - 2.0f);
            for (const BuildingPiece* bp : cands) {
                if (bp == nullptr || bp->health <= 0.0f) continue;
                const float ht = bp->rayHit(r, dist - 2.0f, nullptr);
                if (ht > 0.0f && ht < dist - 2.0f) {
                    return false;
                }
            }
        }
        return true;
    };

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
        Vector3 aimTarget{};
        if (combatTargets != nullptr) {
            float bestDistSq = rangeSq;
            for (const TurretTarget& cand : *combatTargets) {
                if (spec_.teamId >= 0 && cand.teamId == spec_.teamId) continue;
                const Vector3 pt = Vector3Add(cand.position, Vector3{0.0f, cand.aimHeight, 0.0f});
                const float dSq = Vector3DistanceSqr(t.pivot, pt);
                if (dSq > bestDistSq) continue;
                const float dist = std::sqrt(dSq);
                if (!hasClearSight(t.pivot, pt, dist)) continue;
                bestDistSq = dSq;
                aimTarget = pt;
                canEngage = true;
            }
        } else if (playerAlive && spec_.teamId != kPlayerTeam) {
            const Vector3 pt = Vector3Add(playerPos, Vector3{0.0f, 3.6f, 0.0f});
            const float dSq = Vector3DistanceSqr(t.pivot, pt);
            if (dSq <= rangeSq && hasClearSight(t.pivot, pt, std::sqrt(dSq))) {
                aimTarget = pt;
                canEngage = true;
            }
        }

        if (canEngage) {
            t.targetLocked = true;
            const Vector3 delta = Vector3Subtract(aimTarget, t.pivot);
            const float horiz = std::sqrt(delta.x * delta.x + delta.z * delta.z);
            const float desiredYaw = std::atan2(delta.x, delta.z);
            const float desiredPitch = std::clamp(std::atan2(delta.y, std::max(0.5f, horiz)),
                                                  -0.75f, 0.45f);
            const float yawErr = wrapAngle(desiredYaw - t.yaw);
            const float turnAlpha = 1.0f - std::exp(-6.5f * dt);
            t.yaw = wrapAngle(t.yaw + yawErr * turnAlpha);
            t.pitch += (desiredPitch - t.pitch) * turnAlpha;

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
                const float targetDist = std::max(10.0f, Vector3Distance(t.pivot, aimTarget));
                const Vector3 barrelAim = Vector3Add(
                    t.pivot, Vector3Scale(barrelDir, targetDist));

                const auto barrelClear = [&](const Vector3& muzzle) {
                    const Vector3 toM = Vector3Subtract(muzzle, t.pivot);
                    const float mLen = Vector3Length(toM);
                    if (mLen > 0.05f) {
                        float hitT = mLen;
                        if (rayHit(Ray{t.pivot, Vector3Scale(toM, 1.0f / mLen)}, mLen, hitT)) {
                            return false;
                        }
                    }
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
                                   kTurretWeaponRange, kTurretWeaponDamage, -1.0f,
                                   LaserWeaponKind::Rifle};
                    laserSystem->fireProjectile(shot);
                    if (soundSystem != nullptr) {
                        soundSystem->playWeapon(WeaponSound::Rifle, t.pivot, false);
                    }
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
            // Walkable HQ floor slabs are stepped onto via groundHeight(), never
            // an invisible lip blocking robots at the top of an interior ramp!
            if (b.walkableTop) {
                if (b.max.y <= pos.y + 2.2f) continue;
                if (pos.x >= b.min.x - 0.15f && pos.x <= b.max.x + 0.15f &&
                    pos.z >= b.min.z - 0.15f && pos.z <= b.max.z + 0.15f) {
                    continue;
                }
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
            if (b.walkableTop) {
                if (b.max.y <= levelY + 2.2f) continue;
                if (pos.x >= b.min.x - 0.15f && pos.x <= b.max.x + 0.15f &&
                    pos.z >= b.min.z - 0.15f && pos.z <= b.max.z + 0.15f) {
                    continue;
                }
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
        const float eBoost = vb.emissive ? std::max(1.0f, vb.emissiveScale) : 1.0f;
        const unsigned char outAlpha = vb.emissive ? 0 : vb.color.a;
        for (int i = 0; i < vCount; ++i) {
            const float aoMul = vb.emissive
                ? eBoost
                : ((0.80f + 0.20f * std::clamp(vPos[i].y / 3.5f, 0.0f, 1.0f)) *
                   (vNrm[i].y < -0.5f ? 0.80f : 1.0f));
            a.pos.push_back(vPos[i].x); a.pos.push_back(vPos[i].y); a.pos.push_back(vPos[i].z);
            a.nrm.push_back(vNrm[i].x); a.nrm.push_back(vNrm[i].y); a.nrm.push_back(vNrm[i].z);
            a.uv.push_back(vUv[i].x);   a.uv.push_back(vUv[i].y);
            a.col.push_back(static_cast<unsigned char>(std::clamp(vb.color.r * aoMul, 0.0f, 255.0f)));
            a.col.push_back(static_cast<unsigned char>(std::clamp(vb.color.g * aoMul, 0.0f, 255.0f)));
            a.col.push_back(static_cast<unsigned char>(std::clamp(vb.color.b * aoMul, 0.0f, 255.0f)));
            a.col.push_back(outAlpha);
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
    const Color accent = primaryAccentColor();
    const Color statusCol = gate.openFrac > 0.25f ? Color{68, 245, 138, 255} : accent;
    const Color doorCol = spec_.ruined ? Color{40, 42, 46, 255} : kWallArmor;

    for (const float side : {-1.0f, 1.0f}) {
        const float cx = gate.center.x + side * (slide + leafW * 0.5f);
        const float leafH = (spec_.ruined && side > 0.0f) ? (h * 0.62f) : h;
        const float ruinedYaw = spec_.ruined ? (side * 0.08f) : 0.0f;
        // Main heavy armored blast door leaf.
        lighting.drawCube(Vector3{cx, leafH * 0.5f, gate.center.z},
                          Vector3{leafW - 0.12f, leafH, gate.thickness},
                          doorCol, ruinedYaw, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
        // Horizontal armored blast ribs & hazard trim across the gate face.
        for (const float ry : {2.2f, 9.0f, 15.6f}) {
            if (ry > leafH - 0.8f) continue;
            const Color ribCol =
                ry < 3.0f ? (spec_.ruined ? Color{128, 98, 28, 255} : kHazardYellow) : kDarkSteel;
            lighting.drawCube(Vector3{cx, ry, gate.center.z},
                              Vector3{leafW - 0.4f, 0.85f, gate.thickness + 0.32f},
                              ribCol, ruinedYaw, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
        }
        // Emissive gate lock/open status bar (suppressed on dead ruined gates).
        if (!spec_.ruined) {
            lighting.drawCube(Vector3{cx, h * 0.5f, gate.center.z},
                              Vector3{0.45f, h * 0.72f, gate.thickness + 0.38f},
                              statusCol, 0.0f, true, 1.8f);
        }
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
    const Color accent = primaryAccentColor();
    // Glowing targeting optic eye on front face (blue for allied South Base, crimson for hostile).
    lighting.drawCube(Vector3Add(turret.pivot, Vector3Scale(fwd, 1.72f)),
                      Vector3{1.15f, 0.45f, 0.35f},
                      turret.targetLocked ? accent : kAmberGlow,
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
                          Vector3{0.40f, 0.14f, 2.3f}, accent,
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

    // 1. Queue the entire static military base (including baked emissives)
    //    into the surface-grouped static pass!
    ensureStaticCache(lighting);
    if (staticCache_) {
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            if (staticCache_->meshes[s].vertexCount > 0) {
                lighting.queueStaticCubeMesh(staticCache_->meshes[s],
                                             static_cast<SurfaceKind>(s));
            }
        }
    }

    // 2. Draw animated sliding Front & Rear blast gates.
    for (const BlastGate& gate : gates_) {
        drawBlastGate(gate, lighting, frustum, cameraPos);
    }

    // 4. Draw all 8 rotating automated dual-rifle guard tower turrets.
    for (const auto& turret : turrets_) {
        drawTurret(*turret, lighting, frustum, cameraPos);
    }
}

void MilitaryBaseSystem::drawEffects(const Vector3& cameraPos, float timeSec) const {
    if (!spec_.enabled || spec_.ruined) return;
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
