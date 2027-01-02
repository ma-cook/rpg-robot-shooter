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
    zoneCaches_.clear();
    if (damageSystem_ != nullptr) {
        for (const auto& piece : destructiblePieces_) {
            if (piece) damageSystem_->unregister(*piece);
        }
    }
    destructiblePieces_.clear();
    turrets_.clear();
}

void MilitaryBaseSystem::shutdown(LightingSystem* lighting) {
    if (lighting != nullptr) {
        for (int id : lightIds_) {
            if (id >= 0) lighting->unregisterPointLight(id);
        }
    }
    lightIds_.clear();
    zoneCaches_.clear();
    if (damageSystem_ != nullptr) {
        for (const auto& piece : destructiblePieces_) {
            if (piece) damageSystem_->unregister(*piece);
        }
    }
    destructiblePieces_.clear();
    pieceMeta_.clear();
    fallingPieceIndices_.clear();
    lastCheckedAlivePieces_ = -1;
    damageSystem_ = nullptr;
    turrets_.clear();
    solids_.clear();
    solidZones_.clear();
    hqRamps_.clear();
    staticVisuals_.clear();
    orders_.clear();
    footprints_.clear();
    powerCoilAnchors_.clear();
    basement_ = SubBasementSpec{};
    basementDoor_ = BasementDoor{};
    basementRampDebrisPieces_.clear();
    basementSr1Rig_.reset();
    spec_.enabled = false;
}

void MilitaryBaseSystem::configure(const MilitaryBaseSpec& spec,
                                   DamageSystem& damageSystem,
                                   LightingSystem* lighting) {
    shutdown(lighting);
    spec_ = spec;
    if (!spec_.enabled) return;

    damageSystem_ = &damageSystem;
    zoneCaches_.resize(kZoneCount);
    for (int z = 0; z < kZoneCount; ++z) {
        zoneCaches_[static_cast<size_t>(z)].dirtyFlag = std::make_unique<bool>(false);
    }
    currentZone_ = 0;

    // A ruined South Base has zero active surface lights, zero power, and zero live turrets,
    // while its sealed subterranean basement bunker retains dim backup emergency lighting
    // and metallic PBR textures for the inactive SR1 robot.
    buildGeometry(damageSystem, spec_.ruined ? nullptr : lighting, lighting);
}

bool MilitaryBaseSystem::pieceAlive(int pieceIndex) const {
    if (pieceIndex < 0) return true;
    if (pieceIndex >= static_cast<int>(destructiblePieces_.size())) return false;
    const auto& p = destructiblePieces_[static_cast<size_t>(pieceIndex)];
    return p != nullptr && p->health > 0.0f;
}

bool MilitaryBaseSystem::pieceStanding(int pieceIndex) const {
    if (pieceIndex < 0) return true;
    if (pieceIndex >= static_cast<int>(destructiblePieces_.size())) return false;
    const auto& p = destructiblePieces_[static_cast<size_t>(pieceIndex)];
    return p != nullptr && p->health > 0.0f && p->state == PieceState::Standing;
}

int MilitaryBaseSystem::registerDestructiblePiece(
    const Vector3& center, const Vector3& half, float yaw, float roll,
    Color color, SurfaceKind surface, PieceType pieceType, float maxHealth,
    int floorIndex) {
    if (damageSystem_ == nullptr) return -1;
    auto piece = std::make_unique<BuildingPiece>();
    piece->type = pieceType;
    piece->floorIndex = floorIndex;
    piece->center = center;
    piece->half = half;
    piece->yaw = yaw;
    piece->fallRoll = roll;
    piece->baseColor = color;
    piece->health = maxHealth;
    piece->maxHealth = maxHealth;
    piece->scorch = 1.0f;
    piece->baseScorch = 1.0f;
    piece->surfaceOverride = surface;
    piece->state = PieceState::Standing;
    if (currentZone_ >= 0 && currentZone_ < static_cast<int>(zoneCaches_.size())) {
        piece->ownerCacheDirty = zoneCaches_[static_cast<size_t>(currentZone_)].dirtyFlag.get();
    }
    damageSystem_->registerEntity(*piece);
    const int idx = static_cast<int>(destructiblePieces_.size());
    destructiblePieces_.push_back(std::move(piece));
    return idx;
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

int MilitaryBaseSystem::addSolidVisual(const Vector3& minPt, const Vector3& maxPt,
                                       Color color, SurfaceKind surface,
                                       bool blocksNav, bool walkableTop,
                                       bool ceilingBlock, PieceType pieceType,
                                       float maxHealth) {
    if (spec_.ruined) {
        color = Color{
            static_cast<unsigned char>(std::clamp(color.r * 0.72f + 6.0f, 0.0f, 255.0f)),
            static_cast<unsigned char>(std::clamp(color.g * 0.69f + 4.0f, 0.0f, 255.0f)),
            static_cast<unsigned char>(std::clamp(color.b * 0.66f + 2.0f, 0.0f, 255.0f)),
            color.a};
    }

    // Automatically subdivide long walls, wide floor/roof slabs, and tall tower
    // shafts into modular destructible BuildingPiece panels so shooting or
    // rocketing a wall blasts a clean local breach instead of erasing an entire wing.
    const float sx = std::max(0.01f, maxPt.x - minPt.x);
    const float sy = std::max(0.01f, maxPt.y - minPt.y);
    const float sz = std::max(0.01f, maxPt.z - minPt.z);
    const float maxHoriz = (walkableTop || ceilingBlock) ? 16.0f : 18.0f;
    const int nx = (sx > maxHoriz) ? std::max(1, static_cast<int>(std::ceil(sx / maxHoriz))) : 1;
    const int nz = (sz > maxHoriz) ? std::max(1, static_cast<int>(std::ceil(sz / maxHoriz))) : 1;
    const int ny = (sy > 15.0f) ? std::max(1, static_cast<int>(std::ceil(sy / 13.0f))) : 1;
    const float dx = sx / static_cast<float>(nx);
    const float dy = sy / static_cast<float>(ny);
    const float dz = sz / static_cast<float>(nz);
    const PieceType resolvedType =
        (walkableTop || ceilingBlock) ? PieceType::FloorPanel : pieceType;

    int lastIdx = -1;
    for (int iy = 0; iy < ny; ++iy) {
        const float y0 = minPt.y + static_cast<float>(iy) * dy;
        const float y1 = (iy == ny - 1) ? maxPt.y : (y0 + dy);
        const int floorIdx = std::max(0, static_cast<int>(std::floor(y0 / kHqFloorHeight)));
        for (int iz = 0; iz < nz; ++iz) {
            const float z0 = minPt.z + static_cast<float>(iz) * dz;
            const float z1 = (iz == nz - 1) ? maxPt.z : (z0 + dz);
            for (int ix = 0; ix < nx; ++ix) {
                const float x0 = minPt.x + static_cast<float>(ix) * dx;
                const float x1 = (ix == nx - 1) ? maxPt.x : (x0 + dx);
                const Vector3 tMin{x0, y0, z0};
                const Vector3 tMax{x1, y1, z1};
                const Vector3 center{(x0 + x1) * 0.5f, (y0 + y1) * 0.5f, (z0 + z1) * 0.5f};
                const Vector3 size{x1 - x0, y1 - y0, z1 - z0};

                const int pieceIdx = registerDestructiblePiece(
                    center, Vector3Scale(size, 0.5f), 0.0f, 0.0f,
                    color, surface, resolvedType, maxHealth, floorIdx);

                SolidBox sb;
                sb.min = tMin;
                sb.max = tMax;
                sb.blocksNav = blocksNav;
                sb.walkableTop = walkableTop;
                sb.ceilingBlock = ceilingBlock;
                sb.pieceIndex = pieceIdx;
                sb.zoneIndex = currentZone_;
                solids_.push_back(sb);

                VisualBox vb;
                vb.center = center;
                vb.size = size;
                vb.color = color;
                vb.surface = surface;
                vb.zoneIndex = currentZone_;
                vb.parentPieceIndex = pieceIdx;
                staticVisuals_.push_back(vb);
                lastIdx = pieceIdx;
            }
        }
    }
    return lastIdx;
}

void MilitaryBaseSystem::addDecorBox(const Vector3& center, const Vector3& size,
                                     Color color, SurfaceKind surface,
                                     bool emissive, float emissiveScale,
                                     float yaw, float pitch, float taper,
                                     int parentPiece) {
    // Ruined base is completely dead/unpowered: suppress all glowing strips & lamps.
    if (spec_.ruined && emissive) return;
    if (spec_.ruined) {
        color = Color{
            static_cast<unsigned char>(std::clamp(color.r * 0.72f + 6.0f, 0.0f, 255.0f)),
            static_cast<unsigned char>(std::clamp(color.g * 0.69f + 4.0f, 0.0f, 255.0f)),
            static_cast<unsigned char>(std::clamp(color.b * 0.66f + 2.0f, 0.0f, 255.0f)),
            color.a};
    }
    // Subdivide long horizontal architectural trim strips (perimeter wall belts,
    // factory cornices, dado rails) into <=16u chunks so each chunk links to the
    // exact modular wall panel behind it and disappears cleanly on wall breach!
    if (parentPiece < 0 && currentZone_ < 6 && center.y > 0.22f &&
        std::fabs(yaw) < 1e-4f && std::fabs(pitch) < 1e-4f) {
        constexpr float kMaxTrimSpan = 16.0f;
        if (size.x > kMaxTrimSpan && size.x >= size.z) {
            const int n = std::max(2, static_cast<int>(std::ceil(size.x / kMaxTrimSpan)));
            const float step = size.x / static_cast<float>(n);
            const float xStart = center.x - size.x * 0.5f;
            for (int i = 0; i < n; ++i) {
                VisualBox vb;
                vb.center = Vector3{xStart + (static_cast<float>(i) + 0.5f) * step,
                                    center.y, center.z};
                vb.size = Vector3{step, size.y, size.z};
                vb.color = color;
                vb.emissive = emissive;
                vb.emissiveScale = emissiveScale;
                vb.surface = surface;
                vb.taper = taper;
                vb.zoneIndex = currentZone_;
                vb.parentPieceIndex = -1;
                staticVisuals_.push_back(vb);
            }
            return;
        }
        if (size.z > kMaxTrimSpan && size.z > size.x) {
            const int n = std::max(2, static_cast<int>(std::ceil(size.z / kMaxTrimSpan)));
            const float step = size.z / static_cast<float>(n);
            const float zStart = center.z - size.z * 0.5f;
            for (int i = 0; i < n; ++i) {
                VisualBox vb;
                vb.center = Vector3{center.x, center.y,
                                    zStart + (static_cast<float>(i) + 0.5f) * step};
                vb.size = Vector3{size.x, size.y, step};
                vb.color = color;
                vb.emissive = emissive;
                vb.emissiveScale = emissiveScale;
                vb.surface = surface;
                vb.taper = taper;
                vb.zoneIndex = currentZone_;
                vb.parentPieceIndex = -1;
                staticVisuals_.push_back(vb);
            }
            return;
        }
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
    vb.zoneIndex = currentZone_;
    vb.parentPieceIndex = parentPiece;
    staticVisuals_.push_back(vb);
}

void MilitaryBaseSystem::addDecorPrism(const Vector3& center, const Vector3& size,
                                       Color color, SurfaceKind surface,
                                       float taper, float yaw, int parentPiece) {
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
    vb.zoneIndex = currentZone_;
    vb.parentPieceIndex = parentPiece;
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
            // Multi-pane louvered industrial foundry glazing (3 framed glowing bays
            // with recessed bezel backing, horizontal transom bar & brow hood).
            addDecorBox(Vector3{am, winMidY + winH * 0.5f + 0.22f, face + outSign * 0.56f},
                        Vector3{winW + 1.15f, 0.34f, 0.72f}, kDarkSteel,
                        SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.82f);
            addDecorBox(Vector3{am, winMidY - winH * 0.08f, face + outSign * 0.50f},
                        Vector3{winW - 0.35f, winH * 0.62f, 0.14f}, glowCol,
                        SurfaceKind::EmissivePanel, true, 1.38f);
            addDecorBox(Vector3{am, winMidY + winH * 0.04f, face + outSign * 0.56f},
                        Vector3{winW + 0.1f, 0.24f, 0.28f}, kDarkSteel,
                        SurfaceKind::Metal);
            for (const float mf : {-0.30f, 0.0f, 0.30f}) {
                addDecorBox(Vector3{am + winW * mf, winMidY, face + outSign * 0.58f},
                            Vector3{0.26f, winH + 0.2f, 0.32f}, kDarkSteel,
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
            addDecorBox(Vector3{face + outSign * 0.56f, winMidY + winH * 0.5f + 0.22f, am},
                        Vector3{0.72f, 0.34f, winW + 1.15f}, kDarkSteel,
                        SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.82f);
            addDecorBox(Vector3{face + outSign * 0.50f, winMidY - winH * 0.08f, am},
                        Vector3{0.14f, winH * 0.62f, winW - 0.35f}, glowCol,
                        SurfaceKind::EmissivePanel, true, 1.38f);
            addDecorBox(Vector3{face + outSign * 0.56f, winMidY + winH * 0.04f, am},
                        Vector3{0.28f, 0.24f, winW + 0.1f}, kDarkSteel,
                        SurfaceKind::Metal);
            for (const float mf : {-0.30f, 0.0f, 0.30f}) {
                addDecorBox(Vector3{face + outSign * 0.58f, winMidY, am + winW * mf},
                            Vector3{0.32f, winH + 0.2f, 0.26f}, kDarkSteel,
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

void MilitaryBaseSystem::addArmoredLightStrip(
    const Vector3& center, const Vector3& size, Color glowCol,
    float emissiveScale, int axis, int segments, bool addHood, bool isBasement) {
    // Emit a physical armored industrial light housing: recessed dark-steel
    // channel frame, structural steel divider ribs breaking the run into
    // segmented EmissivePanel diffuser modules, optional armored top visor
    // brow hood, and end-cap clamp brackets.
    const auto emitBox = [&](const Vector3& c, const Vector3& s, Color col,
                             SurfaceKind surf, bool em = false, float emScale = 1.0f,
                             float taper = 1.0f) {
        if (isBasement) {
            addBasementDecor(c, s, col, surf, em, emScale, 0.0f, 0.0f, taper);
        } else {
            addDecorBox(c, s, col, surf, em, emScale, 0.0f, 0.0f, taper);
        }
    };

    const Color housingCol = kDarkSteel;
    const Color ribCol{28, 33, 40, 255};
    const int segs = std::max(1, segments);

    // Outer recessed steel housing frame slightly proud in width/height.
    Vector3 frameSize = size;
    if (axis == 0) {          // runs along X
        frameSize.x += 0.44f;
        frameSize.y += 0.26f;
        frameSize.z = std::max(0.24f, size.z - 0.06f);
    } else if (axis == 2) {   // runs along Z
        frameSize.z += 0.44f;
        frameSize.y += 0.26f;
        frameSize.x = std::max(0.24f, size.x - 0.06f);
    } else {                  // runs along Y (vertical)
        frameSize.y += 0.44f;
        frameSize.x += 0.26f;
        frameSize.z += 0.26f;
    }
    emitBox(center, frameSize, housingCol, SurfaceKind::Metal);

    // Optional overhanging armored brow hood along top of horizontal strips.
    if (addHood && axis != 1) {
        Vector3 hoodSize = frameSize;
        hoodSize.y = std::max(0.22f, size.y * 0.34f);
        if (axis == 0) hoodSize.z += 0.42f;
        else hoodSize.x += 0.42f;
        emitBox(Vector3{center.x, center.y + frameSize.y * 0.5f + hoodSize.y * 0.35f, center.z},
                hoodSize, kFactoryTrim, SurfaceKind::FacadeTrim, false, 1.0f, 0.84f);
    }

    // Subdivide glowing diffuser bar into `segs` armored cells with physical
    // dark-steel cage dividers & end-cap clamps between cells.
    const float span = (axis == 0) ? size.x : ((axis == 2) ? size.z : size.y);
    const float ribThick = std::clamp(span * 0.028f, 0.16f, 0.38f);
    const float cellStep = span / static_cast<float>(segs);
    const float cellLen = std::max(0.22f, cellStep - ribThick);

    for (int i = 0; i < segs; ++i) {
        const float offset = -span * 0.5f + (static_cast<float>(i) + 0.5f) * cellStep;
        Vector3 segC = center;
        Vector3 segS = size;
        if (axis == 0) {
            segC.x += offset;
            segS.x = cellLen;
        } else if (axis == 2) {
            segC.z += offset;
            segS.z = cellLen;
        } else {
            segC.y += offset;
            segS.y = cellLen;
        }
        emitBox(segC, segS, glowCol, SurfaceKind::EmissivePanel, true, emissiveScale);
    }

    // End-caps + intermediate structural steel louver dividers proud of the glass face.
    for (int i = 0; i <= segs; ++i) {
        const float offset = -span * 0.5f + static_cast<float>(i) * cellStep;
        Vector3 ribC = center;
        Vector3 ribS = frameSize;
        if (axis == 0) {
            ribC.x += offset;
            ribS.x = (i == 0 || i == segs) ? (ribThick * 1.25f) : ribThick;
            ribS.y = frameSize.y + 0.08f;
            ribS.z = size.z + 0.14f;
        } else if (axis == 2) {
            ribC.z += offset;
            ribS.z = (i == 0 || i == segs) ? (ribThick * 1.25f) : ribThick;
            ribS.y = frameSize.y + 0.08f;
            ribS.x = size.x + 0.14f;
        } else {
            ribC.y += offset;
            ribS.y = (i == 0 || i == segs) ? (ribThick * 1.25f) : ribThick;
            ribS.x = size.x + 0.14f;
            ribS.z = size.z + 0.14f;
        }
        emitBox(ribC, ribS, ribCol, SurfaceKind::Metal);
    }
}

void MilitaryBaseSystem::addReactorCoreColumn(
    const Vector3& center, float width, float height, float depth,
    float faceSignX, Color glowCol, float emissiveScale) {
    // Heavy industrial fabrication reactor column: armored spine, top/bottom
    // manifold end-caps, segmented EmissivePanel plasma cells, and horizontal
    // containment clamp rings.
    const float spineOffset = -faceSignX * (depth * 0.5f + 0.45f);
    addDecorBox(Vector3{center.x + spineOffset, center.y, center.z},
                Vector3{depth + 1.15f, height + 2.2f, width + 1.4f},
                kDarkSteel, SurfaceKind::Metal);
    for (const float capSign : {-1.0f, 1.0f}) {
        addDecorBox(Vector3{center.x, center.y + capSign * (height * 0.5f + 0.55f), center.z},
                    Vector3{depth + 0.65f, 1.05f, width + 1.1f},
                    kFactoryTrim, SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.88f);
    }
    const int segs = std::clamp(static_cast<int>(std::lround(height / 2.2f)), 3, 6);
    addArmoredLightStrip(center, Vector3{depth, height, width}, glowCol, emissiveScale,
                         /*axis=*/1, segs, false, false);
    // Flanking vertical side containment guard rails.
    for (const float sideZ : {-1.0f, 1.0f}) {
        addDecorBox(Vector3{center.x + faceSignX * 0.08f, center.y,
                            center.z + sideZ * (width * 0.5f + 0.22f)},
                    Vector3{depth + 0.26f, height + 0.5f, 0.30f},
                    kFactoryTrim, SurfaceKind::Metal);
    }
}

void MilitaryBaseSystem::addBasementSolid(const Vector3& minPt, const Vector3& maxPt,
                                          Color color, SurfaceKind surface,
                                          bool blocksNav, bool walkableTop,
                                          bool ceilingBlock) {
    SolidBox sb;
    sb.min = minPt;
    sb.max = maxPt;
    sb.blocksNav = blocksNav;
    sb.walkableTop = walkableTop;
    sb.ceilingBlock = ceilingBlock;
    sb.pieceIndex = -1;
    sb.zoneIndex = currentZone_;
    solids_.push_back(sb);

    VisualBox vb;
    vb.center = Vector3{(minPt.x + maxPt.x) * 0.5f,
                        (minPt.y + maxPt.y) * 0.5f,
                        (minPt.z + maxPt.z) * 0.5f};
    vb.size = Vector3{maxPt.x - minPt.x, maxPt.y - minPt.y, maxPt.z - minPt.z};
    vb.color = color;
    vb.surface = surface;
    vb.zoneIndex = currentZone_;
    vb.parentPieceIndex = -1;
    staticVisuals_.push_back(vb);
}

void MilitaryBaseSystem::addBasementDecor(const Vector3& center, const Vector3& size,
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
    vb.zoneIndex = currentZone_;
    vb.parentPieceIndex = -1;
    staticVisuals_.push_back(vb);
}

void MilitaryBaseSystem::buildGeometry(DamageSystem& damageSystem,
                                       LightingSystem* lighting,
                                       LightingSystem* basementLighting) {
    const float cx = spec_.center.x;
    const float cz = spec_.center.z;
    const float hx = spec_.halfX;
    const float hz = spec_.halfZ;

    // Configure subterranean basement spec first so surface tarmac cuts cleanly around the ramp opening.
    basement_ = SubBasementSpec{};
    if (spec_.hasBasement) {
        basement_.enabled = true;
    }

    // Reinforced military compound tarmac floor + central spine road + factory rollout aprons!
    if (basement_.enabled) {
        const float tx0 = cx - hx + 1.0f;
        const float tx1 = cx + hx - 1.0f;
        const float tz0 = cz - hz + 1.0f;
        const float tz1 = cz + hz - 1.0f;
        const float rx0 = basement_.rampX - basement_.rampHalfWidth;
        const float rx1 = basement_.rampX + basement_.rampHalfWidth;
        const float rz0 = basement_.rampBottomZ;
        const float rz1 = basement_.rampTopZ;
        const auto addTarmacPatch = [&](float px0, float px1, float pz0, float pz1) {
            if (px1 - px0 <= 0.2f || pz1 - pz0 <= 0.2f) return;
            addDecorBox(Vector3{(px0 + px1) * 0.5f, 0.035f, (pz0 + pz1) * 0.5f},
                        Vector3{px1 - px0, 0.05f, pz1 - pz0},
                        kTarmac, SurfaceKind::Asphalt);
        };
        addTarmacPatch(tx0, rx0, tz0, tz1);   // East of ramp opening
        addTarmacPatch(rx1, tx1, tz0, tz1);   // West of ramp opening
        addTarmacPatch(rx0, rx1, tz0, rz0);   // South of ramp opening
        addTarmacPatch(rx0, rx1, rz1, tz1);   // North of ramp opening
    } else {
        addDecorBox(Vector3{cx, 0.035f, cz}, Vector3{hx * 2.0f - 2.0f, 0.05f, hz * 2.0f - 2.0f},
                    kTarmac, SurfaceKind::Asphalt);
    }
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
    // Cross-compound painted rollout apron spurs connecting Small, Medium & Large factories + HQ to central spine
    addDecorBox(Vector3{-51.0f, 0.062f, mapZ(402.0f)}, Vector3{76.0f, 0.02f, 10.0f},
                Color{68, 72, 78, 255}, SurfaceKind::IndustrialFloor);
    addDecorBox(Vector3{35.0f, 0.062f, mapZ(412.0f)}, Vector3{46.0f, 0.02f, 13.0f},
                Color{68, 72, 78, 255}, SurfaceKind::IndustrialFloor);
    addDecorBox(Vector3{31.0f, 0.062f, mapZ(518.0f)}, Vector3{38.0f, 0.02f, 18.0f},
                Color{68, 72, 78, 255}, SurfaceKind::IndustrialFloor);
    addDecorBox(Vector3{-14.0f, 0.062f, mapZ(454.0f)}, Vector3{16.0f, 0.02f, 13.0f},
                Color{68, 72, 78, 255}, SurfaceKind::IndustrialFloor);
    // Bold yellow/steel blast-gate threshold pads at Front and Rear gates
    for (const float gzPad : {cz - hz + 6.5f, cz + hz - 6.5f}) {
        addDecorBox(Vector3{cx, 0.066f, gzPad}, Vector3{22.0f, 0.025f, 4.5f},
                    kDarkSteel, SurfaceKind::Metal);
        addDecorBox(Vector3{cx, 0.082f, gzPad}, Vector3{20.4f, 0.018f, 0.55f},
                    kHazardYellow, SurfaceKind::Default);
    }

    const auto buildZone = [&](int zoneIdx, auto&& fn) {
        currentZone_ = zoneIdx;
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

    buildZone(0, [&]() { buildPerimeterAndTowers(damageSystem, lighting); });
    buildZone(1, [&]() { buildSmallFactory(lighting); });
    buildZone(2, [&]() { buildMediumFactory(lighting); });
    buildZone(3, [&]() { buildLargeFactory(lighting); });
    buildZone(4, [&]() { buildPowerStation(lighting); });
    buildZone(5, [&]() { buildHeadquarters(lighting); });
    if (basement_.enabled) {
        buildZone(6, [&]() { buildBasement(basementLighting); });
    }
    currentZone_ = 0;

    // Auto-link decorative facade trims, windows, parapets, buttresses, roof stacks,
    // and interior wall consoles in surface zones (0..5) to their nearest supporting
    // destructible BuildingPiece so destroying any wall/tower cleanly removes its trim!
    for (VisualBox& vb : staticVisuals_) {
        if (vb.zoneIndex >= 6 || vb.parentPieceIndex >= 0 || vb.center.y <= 0.22f) continue;
        int bestPiece = -1;
        float bestDistSq = 10.5f * 10.5f;
        for (const SolidBox& sb : solids_) {
            if (sb.pieceIndex < 0 || sb.zoneIndex != vb.zoneIndex) continue;
            const float px = std::clamp(vb.center.x, sb.min.x, sb.max.x);
            const float py = std::clamp(vb.center.y, sb.min.y, sb.max.y);
            const float pz = std::clamp(vb.center.z, sb.min.z, sb.max.z);
            const float dx = vb.center.x - px;
            const float dy = vb.center.y - py;
            const float dz = vb.center.z - pz;
            const float dSq = dx * dx + dy * dy + dz * dz;
            if (dSq < bestDistSq) {
                bestDistSq = dSq;
                bestPiece = sb.pieceIndex;
            }
        }
        if (bestPiece >= 0) {
            vb.parentPieceIndex = bestPiece;
        }
    }

    buildSupportGraph();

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
            // Heavy armored floodlight mast with bolted concrete base plinth, steel tower column,
            // cross-arm lamp bar & twin halogen floodlight pods!
            addDecorPrism(Vector3{fp.x, 1.1f, fp.z}, Vector3{2.8f, 2.2f, 2.8f},
                          kWallConcrete, SurfaceKind::FacadeTrim, 0.78f);
            addDecorBox(Vector3{fp.x, fp.y * 0.5f, fp.z}, Vector3{0.95f, fp.y, 0.95f},
                        kDarkSteel, SurfaceKind::Metal);
            addDecorBox(Vector3{fp.x, fp.y * 0.55f, fp.z}, Vector3{1.45f, 0.65f, 1.45f},
                        kHazardYellow, SurfaceKind::Metal);
            addDecorBox(Vector3{fp.x, fp.y + 0.15f, fp.z}, Vector3{4.2f, 0.55f, 1.6f},
                        kFactoryTrim, SurfaceKind::Metal);
            addDecorBox(Vector3{fp.x, fp.y + 0.62f, fp.z}, Vector3{3.6f, 0.55f, 1.4f},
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
                // Interior fortified sentry catwalk & guardrail along inside crest of perimeter wall
                const float inSign = -outSign;
                addDecorBox(Vector3{wx, wH - 1.2f, zWall + inSign * (wT * 0.5f + 1.45f)},
                            Vector3{wLen - 6.0f, 0.48f, 2.6f}, kDarkSteel, SurfaceKind::Metal);
                addDecorBox(Vector3{wx, wH + 0.15f, zWall + inSign * (wT * 0.5f + 2.65f)},
                            Vector3{wLen - 6.0f, 0.24f, 0.24f}, kFactoryTrim, SurfaceKind::Metal);
            }
            for (float x = xMin + 18.0f; x <= xMax - 18.0f; x += 20.0f) {
                if (std::fabs(x - cx) < gHalf + 12.0f) continue;
                addDecorPrism(Vector3{x, wH * 0.50f, zWall + outSign * (wT * 0.5f + 0.70f)},
                              Vector3{2.8f, wH + 0.8f, 2.4f}, kDarkSteel,
                              SurfaceKind::FacadeTrim, 0.90f);
                addArmoredLightStrip(
                    Vector3{x, wH - 1.2f, zWall + outSign * (wT * 0.5f + 1.85f)},
                    Vector3{1.7f, 0.52f, 0.28f}, accent, 1.60f, /*axis=*/0, /*segments=*/2, true);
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
            // Interior fortified sentry catwalk & guardrail along East/West perimeter walls
            const float inSign = -outSign;
            addDecorBox(Vector3{xWall + inSign * (wT * 0.5f + 1.45f), wH - 1.2f, wz},
                        Vector3{2.6f, 0.48f, wLen - 6.0f}, kDarkSteel, SurfaceKind::Metal);
            addDecorBox(Vector3{xWall + inSign * (wT * 0.5f + 2.65f), wH + 0.15f, wz},
                        Vector3{0.24f, 0.24f, wLen - 6.0f}, kFactoryTrim, SurfaceKind::Metal);
            for (float z = zMin + 18.0f; z <= zMax - 18.0f; z += 22.0f) {
                addDecorPrism(Vector3{xWall + outSign * (wT * 0.5f + 0.70f), wH * 0.50f, z},
                              Vector3{2.4f, wH + 0.8f, 2.8f}, kDarkSteel,
                              SurfaceKind::FacadeTrim, 0.90f);
                addArmoredLightStrip(
                    Vector3{xWall + outSign * (wT * 0.5f + 1.85f), wH - 1.2f, z},
                    Vector3{0.28f, 0.52f, 1.7f}, accent, 1.60f, /*axis=*/2, /*segments=*/2, true);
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
            // Cantilevered armored gatehouse visor awning + hydraulic gate-drive cylinders + radar mast
            addDecorBox(Vector3{cx, gH + 4.4f, gateZs[g] + faceSign * 4.6f},
                        Vector3{gHalf * 2.15f, 1.15f, 2.8f}, kDarkSteel,
                        SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.78f);
            for (const float hxSide : {-1.0f, 1.0f}) {
                addDecorBox(Vector3{cx + hxSide * (gHalf + 0.8f), gH + 2.2f, gateZs[g] + faceSign * 4.0f},
                            Vector3{3.6f, 1.25f, 1.25f}, kFactoryTrim, SurfaceKind::Metal);
                addDecorBox(Vector3{cx + hxSide * (gHalf + 2.0f), 1.05f, gateZs[g] + faceSign * 6.2f},
                            Vector3{1.4f, 2.1f, 3.2f}, kWallConcrete, SurfaceKind::FacadeTrim,
                            false, 1.0f, 0.0f, 0.0f, 0.68f);
            }
            // Armored 5-bay gatehouse overhead signal marquee with steel louver
            // dividers, brow visor hood, and flanking amber clearance strobes.
            addArmoredLightStrip(
                Vector3{cx, gH + 1.25f, gateZs[g] + faceSign * 3.78f},
                Vector3{gHalf * 1.68f, 0.82f, 0.36f}, accent, 1.85f,
                /*axis=*/0, /*segments=*/5, /*addHood=*/true);
            for (const float sxStrobe : {-1.0f, 1.0f}) {
                const float stX = cx + sxStrobe * (gHalf * 0.96f);
                addDecorBox(Vector3{stX, gH + 1.25f, gateZs[g] + faceSign * 3.76f},
                            Vector3{1.15f, 1.05f, 0.54f}, kDarkSteel, SurfaceKind::Metal);
                addDecorBox(Vector3{stX, gH + 1.25f, gateZs[g] + faceSign * 3.98f},
                            Vector3{0.68f, 0.58f, 0.22f}, kAmberGlow,
                            SurfaceKind::EmissivePanel, true, 1.75f);
            }
            addDecorBox(Vector3{cx, gH + 3.6f, gateZs[g] + faceSign * 3.75f},
                        Vector3{gHalf * 1.40f, 0.45f, 0.35f}, kHazardYellow,
                        SurfaceKind::Metal);
            for (const float gx : {-7.0f, 0.0f, 7.0f}) {
                addDecorBox(Vector3{cx + gx, gH + 6.4f, gateZs[g]},
                            Vector3{1.4f, 2.4f, 5.2f}, kDarkSteel, SurfaceKind::Metal);
            }
            // Central gatehouse sensor spire & armored twin beacon cage
            addDecorPrism(Vector3{cx, gH + 7.6f, gateZs[g]},
                          Vector3{1.4f, 5.2f, 1.4f}, kFactoryTrim, SurfaceKind::Metal, 0.45f);
            addDecorBox(Vector3{cx, gH + 10.4f, gateZs[g]},
                        Vector3{0.92f, 0.92f, 0.92f}, accent, SurfaceKind::EmissivePanel, true, 2.2f);
            addDecorBox(Vector3{cx, gH + 10.95f, gateZs[g]},
                        Vector3{1.12f, 0.24f, 1.12f}, kDarkSteel, SurfaceKind::Metal);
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
        const int towerShaftIdx = addSolidVisual(
            Vector3{tp.x - kTowerHalf, 0.0f, tp.z - kTowerHalf},
            Vector3{tp.x + kTowerHalf, tH, tp.z + kTowerHalf},
            kTowerConcrete, SurfaceKind::Concrete, true, false, false,
            PieceType::WallPanel, 110.0f);
        int turretSupportIdx = towerShaftIdx;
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
            // Segmented 4-face armored tower collar light-slots with steel mullions & hoods
            const float collarFace = kTowerHalf * 1.08f;
            for (const float fSign : {-1.0f, 1.0f}) {
                addArmoredLightStrip(
                    Vector3{tp.x, tH - 2.6f, tp.z + fSign * collarFace},
                    Vector3{kTowerHalf * 1.62f, 0.56f, 0.32f}, accent, 1.75f,
                    /*axis=*/0, /*segments=*/4, /*addHood=*/true);
                addArmoredLightStrip(
                    Vector3{tp.x + fSign * collarFace, tH - 2.6f, tp.z},
                    Vector3{0.32f, 0.56f, kTowerHalf * 1.62f}, accent, 1.75f,
                    /*axis=*/2, /*segments=*/4, /*addHood=*/true);
            }
            addDecorBox(Vector3{tp.x, 12.2f, tp.z},
                        Vector3{kTowerHalf * 2.08f, 3.2f, kTowerHalf * 2.08f},
                        kWallArmor, SurfaceKind::FacadeTrim);
            addDecorBox(Vector3{tp.x, 12.2f, tp.z},
                        Vector3{kTowerHalf * 2.14f, 1.15f, 5.4f},
                        kDarkSteel, SurfaceKind::Metal);
            addDecorBox(Vector3{tp.x, 12.2f, tp.z},
                        Vector3{5.4f, 1.15f, kTowerHalf * 2.14f},
                        kDarkSteel, SurfaceKind::Metal);
            // Mid-tower armored 3-pane observation slits (blast-shutter mullions + brow hoods)
            const float slitFace = kTowerHalf * 1.07f;
            for (const float fSign : {-1.0f, 1.0f}) {
                addArmoredLightStrip(
                    Vector3{tp.x + fSign * slitFace, 12.2f, tp.z},
                    Vector3{0.26f, 0.52f, 4.1f}, kAmberGlow, 1.45f,
                    /*axis=*/2, /*segments=*/3, /*addHood=*/true);
                addArmoredLightStrip(
                    Vector3{tp.x, 12.2f, tp.z + fSign * slitFace},
                    Vector3{4.1f, 0.52f, 0.26f}, kAmberGlow, 1.45f,
                    /*axis=*/0, /*segments=*/3, /*addHood=*/true);
            }
            turretSupportIdx = addSolidVisual(
                Vector3{tp.x - 1.9f, tH, tp.z - 1.9f},
                Vector3{tp.x + 1.9f, tH + 2.55f, tp.z + 1.9f},
                kDarkSteel, SurfaceKind::Metal, /*blocksNav=*/false, false, false,
                PieceType::WallPanel, 80.0f);
            // Exterior vertical steel service ladder + rooftop communications whip antenna
            const float ladSign = (tp.z < cz) ? 1.0f : -1.0f;
            addDecorBox(Vector3{tp.x, tH * 0.5f, tp.z + ladSign * (kTowerHalf + 0.32f)},
                        Vector3{1.15f, tH - 1.2f, 0.34f}, kFactoryTrim, SurfaceKind::Metal);
            addDecorPrism(Vector3{tp.x + (i % 2 == 0 ? -3.4f : 3.4f), tH + 4.4f, tp.z},
                          Vector3{0.42f, 7.6f, 0.42f}, kFactoryTrim, SurfaceKind::Metal, 0.38f);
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
            turret->supportPieceIndex = turretSupportIdx;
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
            addDecorBox(Vector3{x0 + 8.0f, h + 13.8f, sz}, Vector3{3.6f, 0.72f, 3.6f},
                        kAmberGlow, SurfaceKind::EmissivePanel, true, 1.75f);
            addDecorBox(Vector3{x0 + 8.0f, h + 14.32f, sz}, Vector3{4.0f, 0.28f, 4.0f},
                        kDarkSteel, SurfaceKind::Metal);
            for (const float vOff : {-1.85f, 1.85f}) {
                addDecorBox(Vector3{x0 + 8.0f + vOff, h + 13.8f, sz}, Vector3{0.26f, 1.05f, 0.75f},
                            kDarkSteel, SurfaceKind::Metal);
                addDecorBox(Vector3{x0 + 8.0f, h + 13.8f, sz + vOff}, Vector3{0.75f, 1.05f, 0.26f},
                            kDarkSteel, SurfaceKind::Metal);
            }
        }
    }
    // Interior overhead assembly gantry, rear fabrication core & articulated welder arms!
    if (!spec_.ruined) {
        addDecorBox(Vector3{smallFactoryPad_.x, bayH + 1.6f, midZ},
                    Vector3{3.2f, 1.4f, (z1 - z0) - 8.0f}, kHazardYellow, SurfaceKind::Metal);
        addDecorBox(Vector3{smallFactoryPad_.x, bayH + 0.5f, midZ},
                    Vector3{4.2f, 1.2f, 4.4f}, kDarkSteel, SurfaceKind::Metal);
        for (const float wz : {midZ - 4.8f, midZ + 4.8f}) {
            addDecorPrism(Vector3{smallFactoryPad_.x, bayH - 1.2f, wz},
                          Vector3{1.1f, 4.2f, 1.1f}, kDarkSteel, SurfaceKind::Metal, 0.75f);
            addDecorBox(Vector3{smallFactoryPad_.x, bayH - 3.6f, wz + (wz < midZ ? 1.4f : -1.4f)},
                        Vector3{0.7f, 2.8f, 0.7f}, kFactoryTrim, SurfaceKind::Metal,
                        false, 1.0f, 0.0f, wz < midZ ? -0.45f : 0.45f);
        }
        // Rear armored fabrication core columns & segmented plasma cells
        for (const float coreZ : {midZ - 7.5f, midZ, midZ + 7.5f}) {
            addReactorCoreColumn(Vector3{x0 + wallT + 1.55f, 6.2f, coreZ},
                                 1.5f, 7.8f, 0.30f, +1.0f, kAmberGlow, 1.65f);
        }
        addDecorBox(Vector3{x1 + 0.35f, bayH + 0.7f, midZ}, Vector3{0.5f, 0.9f, bayHalfZ * 2.0f + 2.0f},
                    kHazardYellow, SurfaceKind::Default);
        addArmoredLightStrip(Vector3{x1 + 0.48f, bayH + 2.15f, midZ},
                             Vector3{0.38f, 0.68f, bayHalfZ * 1.68f}, kAmberGlow, 1.85f,
                             /*axis=*/2, /*segments=*/4, /*addHood=*/true);
        // Exterior safety collision bollards flanking the Small Factory rollout portal
        for (const float bz : {midZ - bayHalfZ - 1.2f, midZ + bayHalfZ + 1.2f}) {
            addDecorPrism(Vector3{x1 + 2.0f, 1.15f, bz}, Vector3{0.95f, 2.3f, 0.95f},
                          kHazardYellow, SurfaceKind::Metal, 0.84f);
        }
    }
    addDecorBox(Vector3{smallFactoryPad_.x, 0.14f, midZ}, Vector3{10.0f, 0.2f, 10.0f},
                kWallArmor, SurfaceKind::Metal);
    if (!spec_.ruined) {
        for (const float sz : {midZ - 4.7f, midZ + 4.7f}) {
            addArmoredLightStrip(Vector3{smallFactoryPad_.x, 0.26f, sz},
                                 Vector3{9.2f, 0.08f, 0.36f}, kAmberGlow, 1.55f,
                                 /*axis=*/0, /*segments=*/4, false);
        }
    }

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
            addDecorBox(Vector3{x1 - 10.0f, h + 18.2f, sz}, Vector3{4.4f, 0.85f, 4.4f},
                        accent, SurfaceKind::EmissivePanel, true, 1.85f);
            addDecorBox(Vector3{x1 - 10.0f, h + 18.8f, sz}, Vector3{4.9f, 0.32f, 4.9f},
                        kDarkSteel, SurfaceKind::Metal);
            for (const float vOff : {-2.25f, 2.25f}) {
                addDecorBox(Vector3{x1 - 10.0f + vOff, h + 18.2f, sz}, Vector3{0.32f, 1.25f, 0.9f},
                            kDarkSteel, SurfaceKind::Metal);
                addDecorBox(Vector3{x1 - 10.0f, h + 18.2f, sz + vOff}, Vector3{0.9f, 1.25f, 0.32f},
                            kDarkSteel, SurfaceKind::Metal);
            }
        }
    }
    if (!spec_.ruined) {
        addDecorBox(Vector3{mediumFactoryPad_.x, bayH + 2.0f, midZ},
                    Vector3{3.8f, 1.8f, (z1 - z0) - 10.0f}, kHazardYellow, SurfaceKind::Metal);
        addDecorBox(Vector3{mediumFactoryPad_.x, bayH + 0.6f, midZ},
                    Vector3{5.0f, 1.4f, 5.4f}, kDarkSteel, SurfaceKind::Metal);
        for (const float wz : {midZ - 6.0f, midZ + 6.0f}) {
            addDecorPrism(Vector3{mediumFactoryPad_.x, bayH - 1.5f, wz},
                          Vector3{1.4f, 5.2f, 1.4f}, kDarkSteel, SurfaceKind::Metal, 0.75f);
        }
        // Rear fabrication core plasma columns & elevated interior inspection catwalks!
        for (const float coreZ : {midZ - 11.0f, midZ, midZ + 11.0f}) {
            addReactorCoreColumn(Vector3{x1 - wallT - 1.75f, 8.0f, coreZ},
                                 1.8f, 10.4f, 0.32f, -1.0f, kAmberGlow, 1.70f);
        }
        for (const float side : {-1.0f, 1.0f}) {
            const float catZ = (side < 0.0f) ? (z0 + wallT + 2.6f) : (z1 - wallT - 2.6f);
            addDecorBox(Vector3{(x0 + x1) * 0.5f, 10.2f, catZ},
                        Vector3{(x1 - x0) - wallT * 2.0f - 4.0f, 0.55f, 4.4f}, kDarkSteel, SurfaceKind::Metal);
            addDecorBox(Vector3{(x0 + x1) * 0.5f, 11.5f, catZ - side * 2.0f},
                        Vector3{(x1 - x0) - wallT * 2.0f - 4.0f, 0.24f, 0.24f}, kHazardYellow, SurfaceKind::Metal);
        }
        addDecorBox(Vector3{x0 - 4.0f, bayH + 2.8f, midZ}, Vector3{9.0f, 2.2f, bayHalfZ * 2.4f},
                    kWallArmor, SurfaceKind::Metal);
        addDecorBox(Vector3{x0 - 0.35f, bayH + 0.8f, midZ}, Vector3{0.5f, 1.0f, bayHalfZ * 2.0f + 2.0f},
                    kHazardYellow, SurfaceKind::Default);
        addArmoredLightStrip(Vector3{x0 - 0.48f, bayH + 2.45f, midZ},
                             Vector3{0.42f, 0.78f, bayHalfZ * 1.68f}, kAmberGlow, 1.90f,
                             /*axis=*/2, /*segments=*/5, /*addHood=*/true);
        for (const float bz : {midZ - bayHalfZ - 1.4f, midZ + bayHalfZ + 1.4f}) {
            addDecorPrism(Vector3{x0 - 2.2f, 1.3f, bz}, Vector3{1.1f, 2.6f, 1.1f},
                          kHazardYellow, SurfaceKind::Metal, 0.84f);
        }
    }
    addDecorBox(Vector3{mediumFactoryPad_.x, 0.14f, midZ}, Vector3{13.0f, 0.2f, 13.0f},
                kWallArmor, SurfaceKind::Metal);
    if (!spec_.ruined) {
        for (const float sz : {midZ - 6.2f, midZ + 6.2f}) {
            addArmoredLightStrip(Vector3{mediumFactoryPad_.x, 0.26f, sz},
                                 Vector3{12.0f, 0.08f, 0.40f}, kAmberGlow, 1.60f,
                                 /*axis=*/0, /*segments=*/5, false);
        }
    }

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
            addDecorBox(Vector3{x1 - 14.0f, h + 16.4f, sz}, Vector3{5.8f, 1.05f, 5.8f},
                        accent, SurfaceKind::EmissivePanel, true, 2.0f);
            addDecorBox(Vector3{x1 - 14.0f, h + 17.1f, sz}, Vector3{6.4f, 0.38f, 6.4f},
                        kDarkSteel, SurfaceKind::Metal);
            for (const float vOff : {-2.95f, 2.95f}) {
                addDecorBox(Vector3{x1 - 14.0f + vOff, h + 16.4f, sz}, Vector3{0.38f, 1.45f, 1.15f},
                            kDarkSteel, SurfaceKind::Metal);
                addDecorBox(Vector3{x1 - 14.0f, h + 16.4f, sz + vOff}, Vector3{1.15f, 1.45f, 0.38f},
                            kDarkSteel, SurfaceKind::Metal);
            }
        }
    }
    if (!spec_.ruined) {
        addDecorBox(Vector3{largeFactoryPad_.x, bayH + 3.0f, midZ},
                    Vector3{4.6f, 2.2f, (z1 - z0) - 12.0f}, kHazardYellow, SurfaceKind::Metal);
        addDecorBox(Vector3{largeFactoryPad_.x, bayH + 1.2f, midZ},
                    Vector3{6.4f, 1.8f, 7.0f}, kDarkSteel, SurfaceKind::Metal);
        for (const float wz : {midZ - 8.5f, midZ + 8.5f}) {
            addDecorPrism(Vector3{largeFactoryPad_.x, bayH - 1.5f, wz},
                          Vector3{1.9f, 6.8f, 1.9f}, kDarkSteel, SurfaceKind::Metal, 0.72f);
        }
        // Towering rear Titan fabrication reactor columns + elevated side inspection catwalks!
        for (const float coreZ : {midZ - 16.0f, midZ - 5.5f, midZ + 5.5f, midZ + 16.0f}) {
            addReactorCoreColumn(Vector3{x1 - wallT - 2.15f, 11.5f, coreZ},
                                 2.1f, 14.8f, 0.38f, -1.0f, accent, 1.85f);
        }
        for (const float side : {-1.0f, 1.0f}) {
            const float catZ = (side < 0.0f) ? (z0 + wallT + 3.2f) : (z1 - wallT - 3.2f);
            addDecorBox(Vector3{(x0 + x1) * 0.5f, 13.5f, catZ},
                        Vector3{(x1 - x0) - wallT * 2.0f - 6.0f, 0.65f, 5.2f}, kDarkSteel, SurfaceKind::Metal);
            addDecorBox(Vector3{(x0 + x1) * 0.5f, 14.9f, catZ - side * 2.4f},
                        Vector3{(x1 - x0) - wallT * 2.0f - 6.0f, 0.28f, 0.28f}, kHazardYellow, SurfaceKind::Metal);
        }
        addDecorBox(Vector3{x0 - 6.0f, bayH + 3.6f, midZ}, Vector3{13.0f, 3.0f, bayHalfZ * 2.3f},
                    kDarkSteel, SurfaceKind::Metal);
        addDecorBox(Vector3{x0 - 0.45f, bayH + 1.1f, midZ}, Vector3{0.6f, 1.3f, bayHalfZ * 2.0f + 3.0f},
                    kHazardYellow, SurfaceKind::Default);
        addArmoredLightStrip(Vector3{x0 - 0.58f, bayH + 3.25f, midZ},
                             Vector3{0.52f, 0.96f, bayHalfZ * 1.82f}, accent, 2.0f,
                             /*axis=*/2, /*segments=*/6, /*addHood=*/true);
        for (const float bz : {midZ - bayHalfZ - 1.8f, midZ + bayHalfZ + 1.8f}) {
            addDecorPrism(Vector3{x0 - 2.6f, 1.6f, bz}, Vector3{1.4f, 3.2f, 1.4f},
                          kHazardYellow, SurfaceKind::Metal, 0.84f);
        }
    }
    addDecorBox(Vector3{largeFactoryPad_.x, 0.16f, midZ}, Vector3{18.0f, 0.25f, 18.0f},
                kDarkSteel, SurfaceKind::Metal);
    if (!spec_.ruined) {
        for (const float sz : {midZ - 8.6f, midZ + 8.6f}) {
            addArmoredLightStrip(Vector3{largeFactoryPad_.x, 0.30f, sz},
                                 Vector3{16.8f, 0.10f, 0.48f}, accent, 1.80f,
                                 /*axis=*/0, /*segments=*/6, false);
        }
    }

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

    // 3 towering 8-sided hyperbolic-style cooling / plasma exhaust towers with structural rib rings.
    for (int i = 0; i < 3; ++i) {
        const float sx = x0 + 12.0f + static_cast<float>(i) * 19.0f;
        const float cH = spec_.ruined ? (i == 1 ? 12.0f : 6.2f) : 17.0f;
        addDecorPrism(Vector3{sx, hallH + cH * 0.5f, coolZ}, Vector3{9.2f, cH, 9.2f},
                      kTowerConcrete, SurfaceKind::Concrete, 0.72f);
        if (!spec_.ruined) {
            addDecorPrism(Vector3{sx, hallH + 6.0f, coolZ}, Vector3{9.0f, 0.85f, 9.0f},
                          kDarkSteel, SurfaceKind::Metal, 0.96f);
            addDecorPrism(Vector3{sx, hallH + 12.0f, coolZ}, Vector3{8.0f, 0.85f, 8.0f},
                          kDarkSteel, SurfaceKind::Metal, 0.96f);
            addDecorPrism(Vector3{sx, hallH + 17.3f, coolZ}, Vector3{7.4f, 1.3f, 7.4f},
                          kDarkSteel, SurfaceKind::Metal, 1.08f);
            addDecorBox(Vector3{sx, hallH + 18.1f, coolZ}, Vector3{5.8f, 0.85f, 5.8f},
                        kFusionCyan, SurfaceKind::EmissivePanel, true, 2.2f);
            addDecorBox(Vector3{sx, hallH + 18.65f, coolZ}, Vector3{6.4f, 0.34f, 6.4f},
                        kDarkSteel, SurfaceKind::Metal);
        }
    }

    // 4 exposed cylindrical Fusion Capacitor Coils + connecting overhead bus bridge & hazard apron!
    addDecorBox(Vector3{(x0 + x1 - 12.0f) * 0.5f, 0.08f, coilZ}, Vector3{60.0f, 0.04f, 11.5f},
                kDarkSteel, SurfaceKind::IndustrialFloor);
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
                addDecorBox(Vector3{cx, ry, coilZ}, Vector3{8.8f, 0.92f, 8.8f},
                            kFusionCyan, SurfaceKind::EmissivePanel, true, 2.0f);
                addDecorBox(Vector3{cx, ry + 0.58f, coilZ}, Vector3{9.05f, 0.22f, 9.05f},
                            kDarkSteel, SurfaceKind::Metal);
                addDecorBox(Vector3{cx, ry - 0.58f, coilZ}, Vector3{9.05f, 0.22f, 9.05f},
                            kDarkSteel, SurfaceKind::Metal);
            }
            // 4 vertical magnetic containment clamp ribs strapping the glowing coil rings
            for (const float rOff : {-4.45f, 4.45f}) {
                addDecorBox(Vector3{cx + rOff, 8.2f, coilZ}, Vector3{0.48f, 12.6f, 1.15f},
                            kFactoryTrim, SurfaceKind::Metal);
                addDecorBox(Vector3{cx, 8.2f, coilZ + rOff}, Vector3{1.15f, 12.6f, 0.48f},
                            kFactoryTrim, SurfaceKind::Metal);
            }
            // High-voltage conduit strut linking each capacitor coil into the turbine hall
            const float hallEdgeZ = (coilZ < (hallZ0 + hallZ1) * 0.5f) ? hallZ0 : hallZ1;
            addDecorBox(Vector3{cx, 11.2f, (coilZ + hallEdgeZ) * 0.5f},
                        Vector3{1.4f, 1.4f, std::fabs(hallEdgeZ - coilZ) + 2.0f},
                        kFactoryTrim, SurfaceKind::Metal);
            powerCoilAnchors_.push_back(Vector3{cx, 16.6f, coilZ});
        }
    }
    if (!spec_.ruined) {
        // Overhead steel service catwalk spanning all 4 capacitor coils
        addDecorBox(Vector3{x0 + 32.5f, 10.4f, coilZ}, Vector3{52.0f, 0.55f, 2.2f},
                    kFactoryTrim, SurfaceKind::Metal);
        addArmoredLightStrip(Vector3{x0 + 32.5f, 11.6f, coilZ}, Vector3{51.0f, 0.34f, 0.40f},
                             kFusionCyan, 1.7f, /*axis=*/0, /*segments=*/8, false);
    }

    // High-voltage conduit busbar running East from the power yard toward HQ & Central Spine.
    addSolidVisual(Vector3{x1 - 12.0f, 0.0f, busZ0},
                   Vector3{x1, spec_.ruined ? 6.5f : 12.0f, busZ1},
                   kFactorySteel, SurfaceKind::Metal);
    if (!spec_.ruined) {
        addDecorBox(Vector3{x1 - 6.0f, 13.0f, (busZ0 + busZ1) * 0.5f}, Vector3{12.0f, 1.4f, 16.0f},
                    kFusionCyan, SurfaceKind::EmissivePanel, true, 1.65f);
        for (const float bRib : {-5.2f, 0.0f, 5.2f}) {
            addDecorBox(Vector3{x1 - 6.0f, 13.05f, (busZ0 + busZ1) * 0.5f + bRib},
                        Vector3{12.4f, 1.65f, 0.65f}, kDarkSteel, SurfaceKind::Metal);
        }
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
                addArmoredLightStrip(
                    Vector3{midX, yTop - 0.7f, (wz0 + wz1) * 0.5f + glowOutSign * (wallT * 0.5f + 0.28f)},
                    Vector3{14.6f, 0.62f, 0.36f}, accent, 1.75f,
                    /*axis=*/0, /*segments=*/4, /*addHood=*/true);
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
            addArmoredLightStrip(
                Vector3{x1 + 0.28f, yTop - 0.7f, midZ}, Vector3{0.36f, 0.62f, 14.6f},
                kFusionCyan, 1.85f, /*axis=*/2, /*segments=*/4, /*addHood=*/true);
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

    // Visual sloped ramp deck meshes + heavy steel side stringers + luminous cyan guides.
    for (RampSlab& r : hqRamps_) {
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
        const int rFloor = std::max(0, static_cast<int>(std::floor(r.yStart / kHqFloorHeight)));
        const int rampPiece = registerDestructiblePiece(
            mid, Vector3{len * 0.5f, thick * 0.5f, (r.xMax - r.xMin) * 0.5f},
            PI * 0.5f, -pitch, kHqRamp, SurfaceKind::IndustrialFloor,
            PieceType::HighwayRamp, 95.0f, rFloor);
        r.pieceIndex = rampPiece;
        addDecorBox(mid, Vector3{r.xMax - r.xMin, thick, len}, kHqRamp,
                    SurfaceKind::IndustrialFloor, false, 1.0f, 0.0f, pitch, 1.0f, rampPiece);
        for (const float ex : {r.xMin + 0.35f, r.xMax - 0.35f}) {
            addDecorBox(Vector3{ex, mid.y + 0.12f, mid.z},
                        Vector3{0.42f, thick + 0.42f, len},
                        kDarkSteel, SurfaceKind::Metal, false, 1.0f, 0.0f, pitch, 1.0f, rampPiece);
            addDecorBox(Vector3{ex, mid.y + thick * 0.56f, mid.z},
                        Vector3{0.25f, 0.14f, len * 0.96f},
                        kFusionCyan, SurfaceKind::EmissivePanel, true, 1.45f, 0.0f, pitch, 1.0f, rampPiece);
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

        // Overhead steel ceiling I-beams, recessed lamp shrouds, and flush illuminated
        // tactical floor grid + wall-mounted command consoles & server racks per HQ deck!
        for (const float bz : {midZ - 18.0f, midZ, midZ + 18.0f}) {
            addDecorBox(Vector3{midX, yBot - 0.32f, bz}, Vector3{(inX1 - inX0) - 2.0f, 0.55f, 0.75f},
                        kDarkSteel, SurfaceKind::Metal);
        }
        for (const float lz : {midZ - 12.0f, midZ + 12.0f}) {
            addDecorBox(Vector3{midX, yBot - 0.12f, lz}, Vector3{19.0f, 0.22f, 1.65f},
                        kDarkSteel, SurfaceKind::Metal);
            addDecorBox(Vector3{midX, yBot - 0.26f, lz}, Vector3{18.0f, 0.20f, 1.05f},
                        Color{215, 236, 255, 255}, SurfaceKind::EmissivePanel, true, 1.55f);
        }
        if (!spec_.ruined) {
            // Flush illuminated tactical floor frame in the central operations deck (zero trip hazard!)
            const Color deckGlow = (level % 2 == 1) ? kFusionCyan : accent;
            addDecorBox(Vector3{midX, yTop + 0.03f, midZ}, Vector3{13.0f, 0.03f, 16.0f},
                        kDarkSteel, SurfaceKind::Metal);
            for (const float ez : {midZ - 7.8f, midZ + 7.8f}) {
                addDecorBox(Vector3{midX, yTop + 0.055f, ez}, Vector3{12.6f, 0.025f, 0.30f},
                            deckGlow, SurfaceKind::EmissivePanel, true, 1.55f);
            }
            for (const float ex : {midX - 6.3f, midX + 6.3f}) {
                addDecorBox(Vector3{ex, yTop + 0.055f, midZ}, Vector3{0.30f, 0.025f, 15.8f},
                            deckGlow, SurfaceKind::EmissivePanel, true, 1.55f);
            }
            // Wall-mounted tactical monitor console & flanking server rack on clear side opposite ramp
            const float consX = (cutX0 < midX) ? (inX1 - 2.2f) : (inX0 + 2.2f);
            const float screenFaceX = (cutX0 < midX) ? (consX - 1.55f) : (consX + 1.55f);
            addDecorBox(Vector3{consX, yTop + 1.6f, midZ}, Vector3{2.8f, 3.2f, 12.0f},
                        kDarkSteel, SurfaceKind::Metal);
            addArmoredLightStrip(Vector3{screenFaceX, yTop + 3.6f, midZ},
                                 Vector3{0.24f, 2.2f, 9.6f}, deckGlow, 1.6f,
                                 /*axis=*/2, /*segments=*/3, false);
            for (const float rz : {midZ - 11.5f, midZ + 11.5f}) {
                addDecorBox(Vector3{consX, yTop + 4.0f, rz}, Vector3{2.6f, 8.0f, 3.4f},
                            kDarkSteel, SurfaceKind::Metal);
                addArmoredLightStrip(Vector3{screenFaceX, yTop + 5.2f, rz},
                                     Vector3{0.18f, 3.6f, 1.8f}, kAmberGlow, 1.45f,
                                     /*axis=*/1, /*segments=*/3, false);
            }
        }
    }
    // Ground-floor HQ lobby tactical corridor strips & corner security kiosks (clear of portals & Ramp 0!)
    if (!spec_.ruined) {
        addDecorBox(Vector3{midX, 0.105f, midZ}, Vector3{13.0f, 0.025f, 14.0f},
                    kDarkSteel, SurfaceKind::Metal);
        for (const float ez : {midZ - 6.8f, midZ + 6.8f}) {
            addDecorBox(Vector3{midX, 0.125f, ez}, Vector3{12.6f, 0.02f, 0.30f},
                        kFusionCyan, SurfaceKind::EmissivePanel, true, 1.5f);
        }
        // Flanking security telemetry cabinets tucked against the West inner corners
        for (const float kz : {inZ0 + 4.5f, inZ1 - 4.5f}) {
            addDecorBox(Vector3{inX1 - 2.2f, 3.8f, kz}, Vector3{2.6f, 7.6f, 4.4f},
                        kDarkSteel, SurfaceKind::Metal);
            addArmoredLightStrip(Vector3{inX1 - 3.6f, 5.0f, kz},
                                 Vector3{0.18f, 2.2f, 2.8f}, kFusionCyan, 1.5f,
                                 /*axis=*/2, /*segments=*/2, false);
        }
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
        // Armored multi-bay Command Bridge observation viewport decks (5 framed bays/side)
        for (const float fSign : {-1.0f, 1.0f}) {
            addArmoredLightStrip(
                Vector3{midX, totalH + 5.45f, midZ + fSign * 14.1f},
                Vector3{22.0f, 1.25f, 0.44f}, accent, 2.0f,
                /*axis=*/0, /*segments=*/5, /*addHood=*/true);
            addArmoredLightStrip(
                Vector3{midX + fSign * 12.1f, totalH + 5.45f, midZ},
                Vector3{0.44f, 1.25f, 25.4f}, accent, 2.0f,
                /*axis=*/2, /*segments=*/6, /*addHood=*/true);
        }
        // Rooftop parapet battlements & twin tactical comms dish arrays flanking the Command Bridge!
        for (const float sideX : {x0 + 3.2f, x1 - 3.2f}) {
            addDecorBox(Vector3{sideX, totalH + 1.1f, midZ}, Vector3{1.2f, 2.2f, (z1 - z0) - 10.0f},
                        kDarkSteel, SurfaceKind::FacadeTrim);
        }
        for (const float dishX : {midX - 10.5f, midX + 10.5f}) {
            addDecorPrism(Vector3{dishX, totalH + 9.2f, mapZ(466.0f)}, Vector3{1.6f, 4.0f, 1.6f},
                          kDarkSteel, SurfaceKind::Metal, 0.72f);
            addDecorPrism(Vector3{dishX, totalH + 11.4f, mapZ(466.0f)}, Vector3{4.6f, 1.2f, 4.6f},
                          kFactoryTrim, SurfaceKind::FacadeTrim, 0.42f);
        }
        addDecorPrism(Vector3{midX, totalH + 10.5f, mapZ(460.0f)}, Vector3{8.6f, 5.2f, 8.6f},
                      kFactoryTrim, SurfaceKind::FacadeTrim, 0.52f);
        addDecorPrism(Vector3{midX, totalH + 14.5f, mapZ(450.0f)}, Vector3{3.0f, 15.0f, 3.0f},
                      kDarkSteel, SurfaceKind::Metal, 0.35f);
        addDecorBox(Vector3{midX, totalH + 22.4f, mapZ(450.0f)}, Vector3{1.4f, 1.4f, 1.4f},
                    accent, SurfaceKind::EmissivePanel, true, 2.6f);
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

void MilitaryBaseSystem::buildBasement(LightingSystem* lighting) {
    if (!basement_.enabled) return;

    const float fy = basement_.floorY;         // -13.0f
    const float cy = basement_.ceilingY;       //  -1.0f
    const float x0 = basement_.roomMinX;       // -118.0f
    const float x1 = basement_.roomMaxX;       //  -64.0f
    const float z0 = basement_.roomMinZ;       // -784.0f
    const float z1 = basement_.roomMaxZ;       // -730.0f
    const float rx0 = basement_.rampX - basement_.rampHalfWidth;  // -90.0f
    const float rx1 = basement_.rampX + basement_.rampHalfWidth;  // -80.0f
    const float rzBot = basement_.rampBottomZ; // -730.0f (y = -13.0f)
    const float rzTop = basement_.rampTopZ;    // -690.0f (y =   0.0f)
    const float wallT = 1.6f;

    const Color bunkerConcrete{68, 72, 78, 255};
    const Color bunkerFloor{84, 88, 94, 255};
    const Color bunkerCeiling{54, 58, 64, 255};
    const Color bunkerSteel{44, 50, 58, 255};
    const Color bunkerTrim{92, 98, 108, 255};
    const Color termCyan{68, 224, 212, 255};

    // World-map marker for the South Base subterranean bunker access.
    footprints_.push_back(FacilityFootprint{
        Vector2{rx0 - 2.0f, rzBot}, Vector2{rx1 + 2.0f, rzTop},
        "SUB-LEVEL B1", Color{74, 214, 198, 225}});

    // --- 1. Surface-to-Basement Concrete Ramp Trench & Portal Archway --------
    // East & West concrete retaining sidewalls running from basement floor up to
    // a 1.25u surface safety parapet curb along both flanks of the ramp opening.
    addBasementSolid(Vector3{rx0 - 1.2f, fy, rzBot}, Vector3{rx0, 1.25f, rzTop},
                     bunkerConcrete, SurfaceKind::Concrete, /*blocksNav=*/true);
    addBasementSolid(Vector3{rx1, fy, rzBot}, Vector3{rx1 + 1.2f, 1.25f, rzTop},
                     bunkerConcrete, SurfaceKind::Concrete, /*blocksNav=*/true);
    // Hazard yellow strips along the surface ramp parapet curbs + concrete end posts.
    for (const float sx : {rx0 - 0.6f, rx1 + 0.6f}) {
        addBasementDecor(Vector3{sx, 1.30f, (rzBot + rzTop) * 0.5f},
                         Vector3{1.24f, 0.14f, rzTop - rzBot},
                         kHazardYellow, SurfaceKind::Metal);
        addBasementDecor(Vector3{sx, 1.1f, rzTop + 0.5f},
                         Vector3{1.5f, 2.2f, 1.1f}, bunkerSteel, SurfaceKind::Metal);
    }
    // Surface bunker entrance hood over the south portal end (z in [-732, -722])
    // so the sub-level entrance is unmistakable across the South Base courtyard.
    addBasementSolid(Vector3{rx0 - 1.6f, 0.0f, rzBot - 1.6f},
                     Vector3{rx0, 4.6f, rzBot + 7.5f},
                     bunkerSteel, SurfaceKind::IndustrialWall, true);
    addBasementSolid(Vector3{rx1, 0.0f, rzBot - 1.6f},
                     Vector3{rx1 + 1.6f, 4.6f, rzBot + 7.5f},
                     bunkerSteel, SurfaceKind::IndustrialWall, true);
    addBasementSolid(Vector3{rx0 - 1.6f, 3.8f, rzBot - 1.6f},
                     Vector3{rx1 + 1.6f, 4.8f, rzBot + 7.5f},
                     bunkerSteel, SurfaceKind::Metal, false, false, true);
    // Armored segmented emergency cyan beacon bar on the bunker entrance hood front face.
    addArmoredLightStrip(Vector3{basement_.rampX, 4.25f, rzBot + 7.68f},
                         Vector3{9.0f, 0.48f, 0.26f}, termCyan, 1.50f,
                         /*axis=*/0, /*segments=*/4, /*addHood=*/true, /*isBasement=*/true);
    addBasementDecor(Vector3{basement_.rampX, 0.08f, rzTop + 1.5f},
                     Vector3{10.4f, 0.04f, 1.4f}, kHazardYellow, SurfaceKind::Metal);

    // Sloped ramp deck visual mesh (zStart = -730 -> y = -13, zEnd = -690 -> y = 0).
    {
        const float dz = rzTop - rzBot;      // +40.0f
        const float rise = 0.0f - fy;        // +13.0f
        const float len = std::sqrt(dz * dz + rise * rise);
        const float pitch = -std::atan2(rise, dz);
        const float thick = 0.75f;
        const Vector3 mid{basement_.rampX, (fy + 0.0f) * 0.5f - thick * 0.5f,
                          (rzBot + rzTop) * 0.5f};
        addBasementDecor(mid, Vector3{rx1 - rx0, thick, len},
                         bunkerFloor, SurfaceKind::IndustrialFloor, false, 1.0f, 0.0f, pitch);
        // Steel curb stringers + low-profile cyan ramp guide strips.
        for (const float ex : {rx0 + 0.32f, rx1 - 0.32f}) {
            addBasementDecor(Vector3{ex, mid.y + 0.14f, mid.z},
                             Vector3{0.44f, thick + 0.36f, len},
                             bunkerSteel, SurfaceKind::Metal, false, 1.0f, 0.0f, pitch);
            addBasementDecor(Vector3{ex, mid.y + thick * 0.56f, mid.z},
                             Vector3{0.22f, 0.12f, len * 0.94f},
                             termCyan, SurfaceKind::EmissivePanel, true, 1.35f, 0.0f, pitch);
        }
    }

    // --- 2. Subterranean Basement Chamber Shell (54u x 54u x 12u clear) ------
    // Reinforced concrete floor slab (y in [-13.8, -13.0]) and 1.0u ceiling slab (y in [-1.0, 0.0]).
    addBasementSolid(Vector3{x0 - wallT, fy - 0.8f, z0 - wallT},
                     Vector3{x1 + wallT, fy, z1 + wallT},
                     bunkerFloor, SurfaceKind::IndustrialFloor, false, false, false);
    addBasementSolid(Vector3{x0 - wallT, cy, z0 - wallT},
                     Vector3{x1 + wallT, 0.0f, z1 + wallT},
                     bunkerCeiling, SurfaceKind::Concrete, false, false, true);

    // North wall (z = z1 = -730) split around the 10u ramp doorway (x in [-90, -80]).
    addBasementSolid(Vector3{x0 - wallT, fy, z1}, Vector3{rx0, cy, z1 + wallT},
                     bunkerConcrete, SurfaceKind::IndustrialWall, false);
    addBasementSolid(Vector3{rx1, fy, z1}, Vector3{x1 + wallT, cy, z1 + wallT},
                     bunkerConcrete, SurfaceKind::IndustrialWall, false);
    // Doorway lintel beam above the ramp portal (10.8u clear headroom).
    addBasementSolid(Vector3{rx0, cy - 1.2f, z1}, Vector3{rx1, cy, z1 + wallT},
                     bunkerSteel, SurfaceKind::Metal, false, false, true);
    // Portal doorway steel frame jambs & segmented armored status bar.
    addArmoredLightStrip(Vector3{basement_.rampX, cy - 1.34f, z1 - 0.12f},
                         Vector3{9.2f, 0.34f, 0.26f}, termCyan, 1.45f,
                         /*axis=*/0, /*segments=*/4, /*addHood=*/false, /*isBasement=*/true);

    // --- 2b. Fortified Bunker Blast Door at the Bottom of the Ramp ----------
    // Heavy armored bulkhead surround, twin hydraulic slide actuators, steel
    // threshold track, manual override keypad panels (both sides), and twin
    // destructible/sliding fortified blast door leaves sealing z = rzBot.
    {
        const float doorZ = rzBot + 0.55f;
        const float doorH = 10.7f;
        const float leafW = basement_.rampHalfWidth;  // 5.0u per leaf (10u clear)
        const Color bulkheadCol{34, 40, 48, 255};
        const Color pistonCol{124, 134, 144, 255};

        // Reinforced armored bulkhead jambs flanking the doorway (both sides).
        for (const float side : {-1.0f, 1.0f}) {
            const float jx = basement_.rampX + side * (leafW + 0.42f);
            addBasementDecor(Vector3{jx, fy + doorH * 0.5f, doorZ},
                             Vector3{0.92f, doorH + 0.4f, 2.55f},
                             bulkheadCol, SurfaceKind::Metal);
            // Armored hydraulic slide pocket housing flanking the north wall face.
            addBasementDecor(Vector3{basement_.rampX + side * (leafW + 2.8f),
                                     fy + doorH * 0.5f, rzBot - 0.28f},
                             Vector3{4.6f, doorH + 0.6f, 0.62f},
                             bulkheadCol, SurfaceKind::Metal);
            // Horizontal hydraulic drive piston cylinders tucked under the lintel.
            addBasementDecor(Vector3{basement_.rampX + side * 2.65f,
                                     fy + doorH + 0.22f, doorZ + 0.92f},
                             Vector3{4.4f, 0.36f, 0.36f},
                             pistonCol, SurfaceKind::Metal);
        }
        // Heavy armored overhead bulkhead header shroud + hazard threshold track.
        addBasementDecor(Vector3{basement_.rampX, cy - 0.72f, doorZ},
                         Vector3{leafW * 2.0f + 2.4f, 1.45f, 2.75f},
                         bulkheadCol, SurfaceKind::Metal);
        addBasementDecor(Vector3{basement_.rampX, fy + 0.06f, doorZ},
                         Vector3{leafW * 2.0f + 0.4f, 0.12f, 2.4f},
                         bunkerSteel, SurfaceKind::Metal);
        addBasementDecor(Vector3{basement_.rampX, fy + 0.13f, doorZ + 1.15f},
                         Vector3{leafW * 2.0f, 0.05f, 0.42f},
                         kHazardYellow, SurfaceKind::Metal);
        addBasementDecor(Vector3{basement_.rampX, fy + 0.13f, doorZ - 1.15f},
                         Vector3{leafW * 2.0f, 0.05f, 0.42f},
                         kHazardYellow, SurfaceKind::Metal);
        // Manual override keypad housings mounted on the right jamb (ramp + interior faces).
        for (const float kz : {doorZ + 1.55f, doorZ - 1.45f}) {
            addBasementDecor(Vector3{rx1 - 0.15f, fy + 3.1f, kz},
                             Vector3{0.48f, 1.35f, 0.52f},
                             bulkheadCol, SurfaceKind::Metal);
        }

        basementDoor_ = BasementDoor{};
        basementDoor_.enabled = true;
        basementDoor_.center = Vector3{basement_.rampX, fy, doorZ};
        basementDoor_.openingHalfW = leafW;
        basementDoor_.clearHeight = doorH;
        basementDoor_.thickness = 1.65f;
        basementDoor_.openFrac = 0.0f;
        basementDoor_.targetOpen = false;

        // Register both heavy armored leaves as destructible BuildingPieces so
        // players can either press [E] to slide the bunker door open OR blast
        // through it with lasers/rockets/missiles!
        const Vector3 leafHalf{leafW * 0.5f - 0.04f, doorH * 0.5f - 0.05f,
                               basementDoor_.thickness * 0.5f};
        basementDoor_.leftPieceIndex = registerDestructiblePiece(
            Vector3{basement_.rampX - leafW * 0.5f, fy + doorH * 0.5f, doorZ},
            leafHalf, 0.0f, 0.0f, Color{48, 54, 64, 255},
            SurfaceKind::Metal, PieceType::Door, 240.0f, 0);
        basementDoor_.rightPieceIndex = registerDestructiblePiece(
            Vector3{basement_.rampX + leafW * 0.5f, fy + doorH * 0.5f, doorZ},
            leafHalf, 0.0f, 0.0f, Color{48, 54, 64, 255},
            SurfaceKind::Metal, PieceType::Door, 240.0f, 0);
    }

    // --- 2c. Pile of Destroyable Collapsed Debris Along the Basement Ramp ---
    // Layered concrete slabs, shattered bunker masonry chunks, and bent steel
    // girders choking the sloped ramp from z = -697 down to z = -723. Each
    // piece is destructible with physical collision & raycast hitboxes so the
    // player blasts a clear path down to the fortified bunker door!
    {
        struct RampDebrisSpec {
            float offX;    // offset from basement_.rampX (-4.0..+4.0)
            float z;       // world Z along ramp (-697..-723)
            float yLift;   // extra vertical offset above ramp deck (0 for base, >0 for stacked)
            float sx, sy, sz;
            float yaw;
            float pitch;
            SurfaceKind surface;
            Color color;
            float health;
            bool addRebar;
        };
        const Color cConcA{88, 86, 82, 255};
        const Color cConcB{74, 72, 68, 255};
        const Color cBrick{98, 76, 66, 255};
        const Color cSteel{46, 50, 56, 255};
        const Color cRust{84, 58, 46, 255};
        const float rampSlope = -std::atan2(0.0f - fy, rzTop - rzBot);  // matches ramp deck pitch

        const RampDebrisSpec kDebris[] = {
            // Upper-ramp spill (z ~ -698..-703): lower tumbled slabs hinting at the collapse
            {-2.7f, -698.5f, 0.0f, 3.6f, 1.55f, 3.1f,  0.34f, rampSlope + 0.14f, SurfaceKind::Concrete, cConcA, 60.0f, false},
            { 1.8f, -699.8f, 0.0f, 3.9f, 1.75f, 3.2f, -0.42f, rampSlope - 0.12f, SurfaceKind::Brick,    cBrick, 65.0f, false},
            {-0.3f, -701.8f, 0.0f, 3.4f, 1.85f, 3.0f,  0.22f, rampSlope + 0.18f, SurfaceKind::Concrete, cConcB, 70.0f, true},
            // Upper-mid barricade row (z ~ -704..-708): full-width blockage + stacked cap
            {-3.1f, -705.0f, 0.0f, 3.7f, 2.35f, 3.4f, -0.26f, rampSlope + 0.08f, SurfaceKind::Concrete, cConcB, 75.0f, true},
            { 0.1f, -705.8f, 0.0f, 3.8f, 2.45f, 3.5f,  0.18f, rampSlope - 0.10f, SurfaceKind::Brick,    cBrick, 80.0f, false},
            { 3.1f, -705.2f, 0.0f, 3.6f, 2.25f, 3.3f,  0.44f, rampSlope + 0.12f, SurfaceKind::Metal,    cSteel, 85.0f, true},
            {-1.2f, -706.2f, 2.0f, 3.3f, 1.65f, 2.9f, -0.52f, rampSlope + 0.24f, SurfaceKind::Concrete, cConcA, 65.0f, false},
            { 1.8f, -706.8f, 1.9f, 3.0f, 1.55f, 2.8f,  0.60f, rampSlope - 0.22f, SurfaceKind::Metal,    cRust,  70.0f, true},
            // Central deep rubble mound (z ~ -710..-715): highest stacked concrete & girders
            {-3.0f, -711.2f, 0.0f, 3.8f, 2.65f, 3.6f,  0.28f, rampSlope - 0.09f, SurfaceKind::Concrete, cConcA, 85.0f, true},
            { 0.2f, -712.0f, 0.0f, 4.1f, 2.80f, 3.8f, -0.15f, rampSlope + 0.11f, SurfaceKind::Concrete, cConcB, 90.0f, false},
            { 3.2f, -711.5f, 0.0f, 3.6f, 2.55f, 3.5f, -0.38f, rampSlope + 0.06f, SurfaceKind::Brick,    cBrick, 80.0f, false},
            {-1.6f, -712.4f, 2.3f, 3.5f, 1.85f, 3.1f,  0.46f, rampSlope - 0.20f, SurfaceKind::Concrete, cConcA, 70.0f, true},
            { 1.5f, -713.0f, 2.2f, 3.4f, 1.75f, 3.0f, -0.62f, rampSlope + 0.25f, SurfaceKind::Metal,    cSteel, 80.0f, true},
            {-0.1f, -713.2f, 3.6f, 2.8f, 1.35f, 2.6f,  0.82f, rampSlope - 0.16f, SurfaceKind::Brick,    cBrick, 55.0f, false},
            // Lower-ramp tumble (z ~ -717..-722): blocks bottom approach right before the door landing
            {-2.8f, -717.8f, 0.0f, 3.8f, 2.25f, 3.4f, -0.30f, rampSlope + 0.14f, SurfaceKind::Metal,    cRust,  80.0f, true},
            { 0.4f, -718.5f, 0.0f, 3.9f, 2.35f, 3.5f,  0.24f, rampSlope - 0.08f, SurfaceKind::Concrete, cConcB, 80.0f, false},
            { 3.0f, -718.0f, 0.0f, 3.5f, 2.10f, 3.2f,  0.50f, rampSlope + 0.10f, SurfaceKind::Concrete, cConcA, 75.0f, false},
            {-0.8f, -721.6f, 0.0f, 4.0f, 1.70f, 2.9f, -0.20f, rampSlope + 0.16f, SurfaceKind::Concrete, cConcA, 65.0f, true},
            { 2.3f, -722.2f, 0.0f, 3.3f, 1.55f, 2.7f,  0.42f, rampSlope - 0.14f, SurfaceKind::Brick,    cBrick, 60.0f, false},
        };

        for (size_t di = 0; di < sizeof(kDebris) / sizeof(kDebris[0]); ++di) {
            const RampDebrisSpec& d = kDebris[di];
            const float wx = std::clamp(basement_.rampX + d.offX, rx0 + 0.55f, rx1 - 0.55f);
            const float deckY = basementRampY(d.z);
            const float cyDebris = deckY + d.yLift + d.sy * 0.46f;
            const Vector3 center{wx, cyDebris, d.z};
            const Vector3 half{d.sx * 0.5f, d.sy * 0.5f, d.sz * 0.5f};

            const int pIdx = registerDestructiblePiece(
                center, half, d.yaw, 0.0f, d.color, d.surface,
                PieceType::Rubble, 5.0f, 0);
            if (pIdx < 0) continue;
            // Single laser shot destroys each ramp debris chunk and clears remnants immediately.
            destructiblePieces_[static_cast<size_t>(pIdx)]->skipDeathDebris = true;
            basementRampDebrisPieces_.push_back(pIdx);

            // Physical collision + ray-blocking SolidBox tied to this destructible chunk.
            const float padX = std::fabs(std::cos(d.yaw)) * half.x +
                               std::fabs(std::sin(d.yaw)) * half.z;
            const float padZ = std::fabs(std::sin(d.yaw)) * half.x +
                               std::fabs(std::cos(d.yaw)) * half.z;
            SolidBox sb;
            sb.min = Vector3{std::max(rx0, wx - padX * 0.86f),
                             deckY + d.yLift - 0.15f,
                             d.z - padZ * 0.86f};
            sb.max = Vector3{std::min(rx1, wx + padX * 0.86f),
                             cyDebris + half.y,
                             d.z + padZ * 0.86f};
            sb.blocksNav = false;
            sb.walkableTop = false;
            sb.ceilingBlock = false;
            sb.pieceIndex = pIdx;
            sb.zoneIndex = currentZone_;
            solids_.push_back(sb);

            // Chiseled rubble visual mesh baked into Zone 6 (auto-hides when destroyed).
            VisualBox vb;
            vb.center = center;
            vb.size = Vector3{d.sx, d.sy, d.sz};
            vb.color = d.color;
            vb.surface = d.surface;
            vb.yaw = d.yaw;
            vb.pitch = d.pitch;
            vb.taper = 0.82f + 0.03f * static_cast<float>(di % 4);
            vb.parentPieceIndex = pIdx;
            vb.zoneIndex = currentZone_;
            staticVisuals_.push_back(vb);

            // Optional protruding bent steel rebar / girder sticking out of the slab.
            if (d.addRebar) {
                VisualBox rb;
                const float sideSign = (di % 2 == 0) ? 1.0f : -1.0f;
                rb.center = Vector3{wx + sideSign * half.x * 0.45f,
                                    cyDebris + half.y * 0.55f, d.z + sideSign * 0.35f};
                rb.size = Vector3{0.22f, 0.22f, d.sz * 1.18f};
                rb.color = cRust;
                rb.surface = SurfaceKind::Metal;
                rb.yaw = d.yaw + sideSign * 0.45f;
                rb.pitch = d.pitch + 0.32f * sideSign;
                rb.taper = 0.92f;
                rb.parentPieceIndex = pIdx;
                rb.zoneIndex = currentZone_;
                staticVisuals_.push_back(rb);
            }
        }
    }

    // South, East, and West perimeter walls.
    addBasementSolid(Vector3{x0 - wallT, fy, z0 - wallT}, Vector3{x1 + wallT, cy, z0},
                     bunkerConcrete, SurfaceKind::IndustrialWall, false);
    addBasementSolid(Vector3{x0 - wallT, fy, z0}, Vector3{x0, cy, z1},
                     bunkerConcrete, SurfaceKind::IndustrialWall, false);
    addBasementSolid(Vector3{x1, fy, z0}, Vector3{x1 + wallT, cy, z1},
                     bunkerConcrete, SurfaceKind::IndustrialWall, false);

    // Interior concrete pilasters, steel dado bumper rail, ceiling I-beams & recessed LEDs.
    const float roomMidX = (x0 + x1) * 0.5f;
    const float roomMidZ = (z0 + z1) * 0.5f;
    for (float pz = z0 + 9.0f; pz <= z1 - 9.0f; pz += 12.0f) {
        addBasementDecor(Vector3{x0 + 0.45f, (fy + cy) * 0.5f, pz},
                         Vector3{0.9f, cy - fy, 1.4f}, bunkerSteel, SurfaceKind::Metal);
        addBasementDecor(Vector3{x1 - 0.45f, (fy + cy) * 0.5f, pz},
                         Vector3{0.9f, cy - fy, 1.4f}, bunkerSteel, SurfaceKind::Metal);
    }
    for (float px = x0 + 9.0f; px <= x1 - 9.0f; px += 12.0f) {
        addBasementDecor(Vector3{px, (fy + cy) * 0.5f, z0 + 0.45f},
                         Vector3{1.4f, cy - fy, 0.9f}, bunkerSteel, SurfaceKind::Metal);
    }
    // Lower steel wall dado & hazard trim.
    addBasementDecor(Vector3{x0 + 0.16f, fy + 1.0f, roomMidZ},
                     Vector3{0.30f, 2.0f, z1 - z0}, bunkerSteel, SurfaceKind::Metal);
    addBasementDecor(Vector3{x1 - 0.16f, fy + 1.0f, roomMidZ},
                     Vector3{0.30f, 2.0f, z1 - z0}, bunkerSteel, SurfaceKind::Metal);
    addBasementDecor(Vector3{roomMidX, fy + 1.0f, z0 + 0.16f},
                     Vector3{x1 - x0, 2.0f, 0.30f}, bunkerSteel, SurfaceKind::Metal);

    // Overhead steel I-beams + recessed emergency fluorescent strip fixtures.
    for (const float bz : {-742.0f, -756.0f, -770.0f}) {
        addBasementDecor(Vector3{roomMidX, cy - 0.32f, bz},
                         Vector3{x1 - x0 - 1.2f, 0.62f, 0.85f}, bunkerSteel, SurfaceKind::Metal);
        for (const float lx : {-104.0f, -85.0f, -72.0f}) {
            addBasementDecor(Vector3{lx, cy - 0.68f, bz},
                             Vector3{7.2f, 0.18f, 0.95f}, bunkerTrim, SurfaceKind::Metal);
            addBasementDecor(Vector3{lx, cy - 0.80f, bz},
                             Vector3{6.4f, 0.14f, 0.55f}, Color{198, 232, 245, 255},
                             SurfaceKind::EmissivePanel, true, 1.55f);
        }
    }

    // Floor safety walkway stripes from the ramp doorway directly to the Small Robot Factory!
    for (const float wx : {basement_.rampX - 4.4f, basement_.rampX + 4.4f}) {
        addBasementDecor(Vector3{wx, fy + 0.03f, -744.0f},
                         Vector3{0.36f, 0.03f, 26.0f}, kHazardYellow, SurfaceKind::Metal);
    }

    // Atmospheric bunker side-wall equipment: breaker cabinets, conduit stacks & supply racks.
    for (const float czCab : {-746.0f, -764.0f}) {
        addBasementSolid(Vector3{x1 - 2.4f, fy, czCab - 3.2f},
                         Vector3{x1, fy + 5.6f, czCab + 3.2f},
                         bunkerSteel, SurfaceKind::Metal, false);
        addArmoredLightStrip(Vector3{x1 - 2.48f, fy + 3.6f, czCab},
                             Vector3{0.16f, 1.35f, 3.6f}, kAmberGlow, 1.25f,
                             /*axis=*/2, /*segments=*/3, false, /*isBasement=*/true);
    }
    for (const float czRack : {-746.0f, -768.0f}) {
        addBasementSolid(Vector3{x0, fy, czRack - 3.4f},
                         Vector3{x0 + 2.4f, fy + 5.2f, czRack + 3.4f},
                         bunkerSteel, SurfaceKind::Metal, false);
        for (const float sy : {fy + 1.6f, fy + 3.4f}) {
            addBasementDecor(Vector3{x0 + 1.3f, sy, czRack},
                             Vector3{2.1f, 0.24f, 6.2f}, bunkerTrim, SurfaceKind::Metal);
        }
    }

    // --- 3. Small Robot Factory Assembly Bay (centered at (-85, -13, -764)) ---
    const Vector3 fp = basement_.factoryPos;
    const float fx = fp.x;
    const float fz = fp.z;

    // Raised octagonal/square steel assembly turntable pad (low 0.16u profile).
    addBasementDecor(Vector3{fx, fy + 0.08f, fz}, Vector3{11.8f, 0.16f, 11.8f},
                     bunkerSteel, SurfaceKind::Metal);
    addBasementDecor(Vector3{fx, fy + 0.17f, fz}, Vector3{8.6f, 0.05f, 8.6f},
                     Color{34, 40, 48, 255}, SurfaceKind::IndustrialFloor);
    for (const float edge : {-5.7f, 5.7f}) {
        addBasementDecor(Vector3{fx, fy + 0.17f, fz + edge}, Vector3{11.6f, 0.04f, 0.42f},
                         kHazardYellow, SurfaceKind::Metal);
        addBasementDecor(Vector3{fx + edge, fy + 0.17f, fz}, Vector3{0.42f, 0.04f, 11.6f},
                         kHazardYellow, SurfaceKind::Metal);
    }

    // Four heavy corner gantry stanchions + overhead steel bridge crane & hoist trolley.
    const float gHalf = 5.4f;
    const float gTop = fy + 10.6f;  // -2.4f (clears ceiling cleanly)
    for (const float sx : {-gHalf, gHalf}) {
        for (const float sz : {-gHalf, gHalf}) {
            addBasementSolid(Vector3{fx + sx - 0.55f, fy, fz + sz - 0.55f},
                             Vector3{fx + sx + 0.55f, gTop, fz + sz + 0.55f},
                             bunkerSteel, SurfaceKind::Metal, false);
            // Yellow hazard collar near base of each stanchion.
            addBasementDecor(Vector3{fx + sx, fy + 1.4f, fz + sz},
                             Vector3{1.22f, 0.48f, 1.22f}, kHazardYellow, SurfaceKind::Metal);
        }
    }
    // Overhead bridge rails connecting the 4 stanchions + central hoist carriage.
    for (const float sz : {-gHalf, gHalf}) {
        addBasementDecor(Vector3{fx, gTop - 0.35f, fz + sz},
                         Vector3{gHalf * 2.0f + 1.2f, 0.72f, 0.92f},
                         bunkerTrim, SurfaceKind::Metal);
    }
    for (const float sx : {-gHalf, gHalf}) {
        addBasementDecor(Vector3{fx + sx, gTop - 0.35f, fz},
                         Vector3{0.92f, 0.72f, gHalf * 2.0f + 1.2f},
                         bunkerTrim, SurfaceKind::Metal);
    }
    addBasementDecor(Vector3{fx, gTop - 0.45f, fz}, Vector3{gHalf * 2.0f, 0.55f, 1.35f},
                     kHazardYellow, SurfaceKind::Metal);
    addBasementDecor(Vector3{fx, gTop - 0.95f, fz}, Vector3{2.4f, 0.95f, 2.2f},
                     bunkerSteel, SurfaceKind::Metal);
    // Overhead diagnostic work-light cage mounted under the gantry hoist.
    addBasementDecor(Vector3{fx, gTop - 1.40f, fz}, Vector3{2.25f, 0.24f, 2.25f},
                     bunkerSteel, SurfaceKind::Metal);
    addBasementDecor(Vector3{fx, gTop - 1.50f, fz}, Vector3{1.90f, 0.14f, 1.90f},
                     termCyan, SurfaceKind::EmissivePanel, true, 1.65f);
    addBasementDecor(Vector3{fx, gTop - 1.54f, fz}, Vector3{2.02f, 0.14f, 0.18f},
                     bunkerSteel, SurfaceKind::Metal);
    addBasementDecor(Vector3{fx, gTop - 1.54f, fz}, Vector3{0.18f, 0.14f, 2.02f},
                     bunkerSteel, SurfaceKind::Metal);

    // Rear power/diagnostic backboard behind the inactive SR1 (z = fz - 5.2).
    addBasementSolid(Vector3{fx - 3.6f, fy, fz - 5.8f},
                     Vector3{fx + 3.6f, fy + 6.4f, fz - 4.7f},
                     bunkerSteel, SurfaceKind::IndustrialWall, false);
    addBasementDecor(Vector3{fx, fy + 4.4f, fz - 4.62f}, Vector3{4.8f, 1.8f, 0.16f},
                     Color{26, 36, 44, 255}, SurfaceKind::Metal);
    addArmoredLightStrip(Vector3{fx, fy + 5.65f, fz - 4.58f},
                         Vector3{5.0f, 0.34f, 0.20f}, termCyan, 1.45f,
                         /*axis=*/0, /*segments=*/3, /*addHood=*/true, /*isBasement=*/true);
    // Vertical gantry cables & twin mechanical waist-stabilizer arms cradling the inactive SR1!
    for (const float side : {-1.0f, 1.0f}) {
        // Vertical crane tether cables from hoist to SR1 shoulder mounts.
        addBasementDecor(Vector3{fx + side * 0.65f, fy + 6.8f, fz - 0.15f},
                         Vector3{0.09f, 5.4f, 0.09f}, bunkerTrim, SurfaceKind::Metal);
        // Side mechanical support pylons + articulated clamping arms reaching inward.
        const float pylonX = fx + side * 4.5f;
        addBasementDecor(Vector3{pylonX, fy + 2.7f, fz}, Vector3{0.72f, 5.4f, 0.95f},
                         bunkerSteel, SurfaceKind::Metal);
        addBasementDecor(Vector3{fx + side * 2.75f, fy + 3.25f, fz},
                         Vector3{3.3f, 0.36f, 0.44f}, bunkerTrim, SurfaceKind::Metal);
        addBasementDecor(Vector3{fx + side * 1.15f, fy + 3.25f, fz},
                         Vector3{0.42f, 0.95f, 1.05f}, kHazardYellow, SurfaceKind::Metal);
    }

    // Small Robot Factory CRT Control Terminal Console beside the assembly bay.
    const Vector3 tp = basement_.terminalPos;
    addBasementSolid(Vector3{tp.x - 1.25f, fy, tp.z - 1.05f},
                     Vector3{tp.x + 1.25f, fy + 3.8f, tp.z + 1.05f},
                     bunkerSteel, SurfaceKind::Metal, false);
    addBasementDecor(Vector3{tp.x, fy + 2.95f, tp.z + 1.06f},
                     Vector3{2.18f, 1.50f, 0.18f}, Color{22, 28, 36, 255}, SurfaceKind::Metal);
    addBasementDecor(Vector3{tp.x, fy + 2.95f, tp.z + 1.14f},
                     Vector3{1.86f, 1.20f, 0.10f}, termCyan, SurfaceKind::EmissivePanel, true, 1.55f);
    // Floor power conduit connecting terminal console to the assembly pad.
    addBasementDecor(Vector3{(tp.x + fx) * 0.5f, fy + 0.07f, (tp.z + fz) * 0.5f},
                     Vector3{11.5f, 0.14f, 0.55f}, bunkerSteel, SurfaceKind::Metal,
                     false, 1.0f, 0.62f);

    // Solid collision core around the inactive SR1 robot so players cannot clip through it.
    const RobotBuild sr1B = scoutSR1Build();
    {
        SolidBox sr1Col;
        sr1Col.min = Vector3{basement_.sr1Pos.x - sr1B.radius * 0.95f, fy,
                             basement_.sr1Pos.z - sr1B.radius * 0.95f};
        sr1Col.max = Vector3{basement_.sr1Pos.x + sr1B.radius * 0.95f,
                             basement_.sr1Pos.y + sr1B.topHeight,
                             basement_.sr1Pos.z + sr1B.radius * 0.95f};
        sr1Col.blocksNav = false;
        sr1Col.walkableTop = false;
        sr1Col.ceilingBlock = false;
        solids_.push_back(sr1Col);
    }

    // --- 4. Inactive SR1 Robot Rig Seated on the Factory Pad -----------------
    basementSr1Rig_ = std::make_unique<RobotRig>(sr1B);
    basementSr1Rig_->position = basement_.sr1Pos;
    basementSr1Rig_->yaw = 0.0f;  // facing North (+Z) directly toward the basement ramp entrance
    basementSr1Rig_->pelvisYaw = 0.0f;
    basementSr1Rig_->visible = true;
    // Dormant dark slate-gunmetal finish + unlit dark visor + unarmed standby stance.
    basementSr1Rig_->setColors(0x28323cu, 0x3c5464u);
    basementSr1Rig_->setVisorColor(Color{24, 34, 42, 255});
    basementSr1Rig_->setEquippedHandWeapons(false, false, false);
    basementSr1Rig_->setShoulderRockets(false, false);
    basementSr1Rig_->setShoulderMissiles(false, false);
    basementSr1Rig_->aimArms(-0.18f, 0.0f);
    basementSr1Rig_->settleWalk(1.0f);
    if (lighting != nullptr) {
        basementSr1Rig_->setShader(lighting->getShader());
        basementSr1Rig_->setMetalTexture(lighting->robotMetalTexture(),
                                         &lighting->robotMetalNormalTexture());
        basementSr1Rig_->setWeaponTexture(lighting->weaponMetalTexture(),
                                          &lighting->weaponMetalNormalTexture());
    }

    // --- 5. Subterranean Bunker Backup Lighting ------------------------------
    if (lighting != nullptr) {
        // Warm-neutral ramp doorway light, main chamber light, and cool factory key light
        // illuminating the inactive SR1 robot inside the gantry.
        const int lPortal = lighting->registerPointLight(
            Vector3{basement_.rampX, cy - 1.6f, rzBot + 3.0f},
            Vector3{0.92f, 0.84f, 0.68f}, 2.4f, 28.0f, false, 0, true);
        if (lPortal >= 0) lightIds_.push_back(lPortal);

        const int lHall = lighting->registerPointLight(
            Vector3{roomMidX, cy - 1.4f, -748.0f},
            Vector3{0.78f, 0.90f, 0.98f}, 2.8f, 38.0f, false, 0, true);
        if (lHall >= 0) lightIds_.push_back(lHall);

        const int lFactory = lighting->registerPointLight(
            Vector3{fx, cy - 2.0f, fz + 6.5f},
            Vector3{0.72f, 0.96f, 1.0f}, 3.4f, 32.0f, false, 0, true);
        if (lFactory >= 0) lightIds_.push_back(lFactory);
    }
}

bool MilitaryBaseSystem::inBasementHorizontalBounds(float x, float z,
                                                    float margin) const {
    if (!hasBasement()) return false;
    if (x >= basement_.roomMinX - margin && x <= basement_.roomMaxX + margin &&
        z >= basement_.roomMinZ - margin && z <= basement_.roomMaxZ + margin) {
        return true;
    }
    return inBasementRampOpening(x, z, margin);
}

bool MilitaryBaseSystem::inBasementRampOpening(float x, float z,
                                               float margin) const {
    if (!hasBasement()) return false;
    return z >= basement_.rampBottomZ - margin &&
           z <= basement_.rampTopZ + margin &&
           std::fabs(x - basement_.rampX) <= basement_.rampHalfWidth + margin;
}

float MilitaryBaseSystem::basementRampY(float z) const {
    if (!hasBasement()) return 0.0f;
    const float span = std::max(1.0f, basement_.rampTopZ - basement_.rampBottomZ);
    const float t = std::clamp((basement_.rampTopZ - z) / span, 0.0f, 1.0f);
    return basement_.floorY * t;
}

float MilitaryBaseSystem::basementGroundHeight(const Vector3& pos, float bodyY,
                                               float stepUp,
                                               bool* blockedOut) const {
    if (blockedOut != nullptr) *blockedOut = false;
    if (!hasBasement() || !inBasementHorizontalBounds(pos.x, pos.z, 6.0f)) {
        return 0.0f;
    }

    const bool onRampFootprint =
        pos.z >= basement_.rampBottomZ - 0.35f &&
        pos.z <= basement_.rampTopZ + 0.35f &&
        std::fabs(pos.x - basement_.rampX) <= basement_.rampHalfWidth + 0.25f;
    if (onRampFootprint) {
        const float ry = basementRampY(pos.z);
        if (ry > bodyY + stepUp + 0.25f) {
            if (blockedOut != nullptr) *blockedOut = true;
            return basement_.floorY;
        }
        return ry;
    }

    if (bodyY < basement_.ceilingY + 0.35f) {
        return basement_.floorY;
    }
    return 0.0f;
}

bool MilitaryBaseSystem::isBasementDoorPassable() const {
    if (!hasBasement() || !basementDoor_.enabled) return true;
    if (basementDoor_.openFrac >= 0.85f) return true;
    return !pieceAlive(basementDoor_.leftPieceIndex) &&
           !pieceAlive(basementDoor_.rightPieceIndex);
}

int MilitaryBaseSystem::aliveBasementRampDebrisCount() const {
    int alive = 0;
    for (int idx : basementRampDebrisPieces_) {
        if (pieceAlive(idx)) ++alive;
    }
    return alive;
}

MilitaryBaseSystem::BasementDoorPrompt
MilitaryBaseSystem::queryBasementDoorPrompt(const Vector3& playerPos) const {
    BasementDoorPrompt info{};
    if (!hasBasement() || !basementDoor_.enabled) return info;
    const bool anyLeafAlive = pieceAlive(basementDoor_.leftPieceIndex) ||
                              pieceAlive(basementDoor_.rightPieceIndex);
    if (!anyLeafAlive) return info;

    const Vector3 doorAnchor{basementDoor_.center.x,
                             basement_.floorY + 2.5f,
                             basementDoor_.center.z};
    if (std::fabs(playerPos.y - basement_.floorY) > 6.5f) return info;
    if (Vector3Distance(playerPos, doorAnchor) > 12.5f) return info;

    info.visible = true;
    info.text = basementDoor_.targetOpen
        ? "[E] CLOSE FORTIFIED BUNKER DOOR"
        : "[E] OPEN FORTIFIED BUNKER DOOR";
    return info;
}

bool MilitaryBaseSystem::toggleBasementDoor() {
    if (!hasBasement() || !basementDoor_.enabled) return false;
    const bool anyLeafAlive = pieceAlive(basementDoor_.leftPieceIndex) ||
                              pieceAlive(basementDoor_.rightPieceIndex);
    if (!anyLeafAlive) return false;
    basementDoor_.targetOpen = !basementDoor_.targetOpen;
    if (damageSystem_ != nullptr) {
        damageSystem_->notifyNavigationDirtyBox(
            Vector3{basementDoor_.center.x - basementDoor_.openingHalfW - 3.0f,
                    basement_.floorY, basementDoor_.center.z - 4.0f},
            Vector3{basementDoor_.center.x + basementDoor_.openingHalfW + 3.0f,
                    basement_.ceilingY + 2.0f, basementDoor_.center.z + 4.0f},
            false);
    }
    return true;
}

void MilitaryBaseSystem::updateBasementDoor(float dt, DebrisSystem* debrisSystem,
                                            LightingSystem* lighting) {
    if (!hasBasement() || !basementDoor_.enabled || dt <= 0.0f) return;

    // 1. Trigger directional blast debris if either armored door leaf was breached.
    const auto checkBreach = [&](int pieceIdx, bool& fxDone, float sideSign) {
        if (fxDone || pieceIdx < 0 || pieceAlive(pieceIdx)) return;
        fxDone = true;
        const Vector3 pos{
            basementDoor_.center.x + sideSign * (basementDoor_.openingHalfW * 0.5f),
            basement_.floorY + basementDoor_.clearHeight * 0.45f,
            basementDoor_.center.z};
        if (debrisSystem != nullptr) {
            debrisSystem->spawnDirectionalBurst(
                pos, Vector3{sideSign * 0.25f, 0.25f, -1.0f},
                14.0f, 3.8f, 10, PieceType::Door, basement_.floorY);
        }
        if (lighting != nullptr) {
            lighting->registerPointLight(
                pos, Vector3{1.0f, 0.65f, 0.25f}, 4.5f, 22.0f, false, 0, false, 0.25f);
        }
        if (damageSystem_ != nullptr) {
            damageSystem_->notifyNavigationDirtyBox(
                Vector3{basementDoor_.center.x - basementDoor_.openingHalfW - 3.0f,
                        basement_.floorY, basementDoor_.center.z - 4.0f},
                Vector3{basementDoor_.center.x + basementDoor_.openingHalfW + 3.0f,
                        basement_.ceilingY + 2.0f, basementDoor_.center.z + 4.0f},
                false);
        }
    };
    checkBreach(basementDoor_.leftPieceIndex, basementDoor_.leftBreachedFx, -1.0f);
    checkBreach(basementDoor_.rightPieceIndex, basementDoor_.rightBreachedFx, +1.0f);

    // 2. Smoothly slide intact door leaves open/closed and sync their live hitboxes.
    const float target = basementDoor_.targetOpen ? 1.0f : 0.0f;
    constexpr float kDoorSlideSpeed = 0.95f;
    if (basementDoor_.openFrac < target) {
        basementDoor_.openFrac = std::min(target, basementDoor_.openFrac + kDoorSlideSpeed * dt);
    } else if (basementDoor_.openFrac > target) {
        basementDoor_.openFrac = std::max(target, basementDoor_.openFrac - kDoorSlideSpeed * dt);
    }

    const float leafW = basementDoor_.openingHalfW;
    const float slide = leafW * basementDoor_.openFrac;
    if (basementDoor_.leftPieceIndex >= 0 &&
        static_cast<size_t>(basementDoor_.leftPieceIndex) < destructiblePieces_.size()) {
        if (auto& p = destructiblePieces_[static_cast<size_t>(basementDoor_.leftPieceIndex)]) {
            p->center.x = basementDoor_.center.x - slide - leafW * 0.5f;
        }
    }
    if (basementDoor_.rightPieceIndex >= 0 &&
        static_cast<size_t>(basementDoor_.rightPieceIndex) < destructiblePieces_.size()) {
        if (auto& p = destructiblePieces_[static_cast<size_t>(basementDoor_.rightPieceIndex)]) {
            p->center.x = basementDoor_.center.x + slide + leafW * 0.5f;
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
        // tacticalMap->lineOfSight() already tests arena.rayCandidates AND
        // arena.rayHitBasement (which tests militaryBase_->rayHit) — avoid
        // running the exact same raycasts a second time!
        if (tacticalMap != nullptr) {
            return tacticalMap->lineOfSight(from, to);
        }
        if (dist > 1.0f) {
            const Vector3 delta = Vector3Subtract(to, from);
            float baseT = dist;
            const Ray r{from, Vector3Scale(delta, 1.0f / dist)};
            const auto& cands = arena.rayCandidates(r.position, r.direction, dist - 2.0f);
            for (const BuildingPiece* bp : cands) {
                if (bp == nullptr || bp->health <= 0.0f) continue;
                const float ht = bp->rayHit(r, dist - 2.0f, nullptr);
                if (ht > 0.0f && ht < dist - 2.0f) {
                    return false;
                }
            }
            if (rayHit(r, dist - 2.0f, baseT) && baseT < dist - 2.0f) {
                return false;
            }
        }
        return true;
    };

    for (size_t tIdx = 0; tIdx < turrets_.size(); ++tIdx) {
        auto& tPtr = turrets_[tIdx];
        TurretEntity& t = *tPtr;
        if (t.flashTimer > 0.0f) t.flashTimer = std::max(0.0f, t.flashTimer - dt);

        // If the guard tower shaft supporting this turret was destroyed or collapsed,
        // collapse the turret too.
        if (t.health > 0.0f && t.supportPieceIndex >= 0 && !pieceStanding(t.supportPieceIndex)) {
            t.health = 0.0f;
            t.shield = 0.0f;
        }

        if (t.health <= 0.0f) {
            if (!t.destroyed) {
                t.destroyed = true;
                t.targetLocked = false;
                t.cachedCanEngage = false;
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

        // Stagger full LOS target acquisition at ~10 Hz per turret while keeping
        // smooth 60 Hz turret tracking & firing!
        t.losScanTimer -= dt;
        bool canEngage = t.cachedCanEngage;
        Vector3 aimTarget = t.cachedAimTarget;
        if (t.losScanTimer <= 0.0f) {
            t.losScanTimer = 0.10f + 0.008f * static_cast<float>(tIdx & 7u);
            canEngage = false;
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
            t.cachedCanEngage = canEngage;
            t.cachedAimTarget = aimTarget;
        } else if (canEngage && combatTargets == nullptr && !playerAlive) {
            canEngage = false;
            t.cachedCanEngage = false;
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

BuildingPiece* MilitaryBaseSystem::collide(Vector3& pos, float radius, float bodyTop) const {
    if (!spec_.enabled || !inBaseBoundsXZ(pos.x, pos.z, radius + 12.0f)) return nullptr;
    BuildingPiece* contacted = nullptr;

    // 1. Destructible walls, towers, factories, power station, and HQ walls
    //    (broadphase-filtered by sub-zone AABB to skip non-overlapping facilities).
    for (const SolidZone& z : solidZones_) {
        if (pos.x + radius < z.bounds.min.x || pos.x - radius > z.bounds.max.x ||
            pos.z + radius < z.bounds.min.z || pos.z - radius > z.bounds.max.z) {
            continue;
        }
        for (size_t i = z.beginIdx; i < z.endIdx; ++i) {
            const SolidBox& b = solids_[i];
            if (!pieceStanding(b.pieceIndex)) continue;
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
            if (geom::pushOutCircleObbXz(pos, radius, center, half, 0.0f) &&
                b.pieceIndex >= 0) {
                contacted = destructiblePieces_[static_cast<size_t>(b.pieceIndex)].get();
            }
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

    // 3. Fortified South Base basement bunker door leaves (block while closed & intact).
    if (basementDoor_.enabled && basementDoor_.openFrac < 0.90f &&
        pos.y < basement_.floorY + basementDoor_.clearHeight &&
        pos.y + bodyTop > basement_.floorY + 0.1f) {
        const float leafW = basementDoor_.openingHalfW;
        const float slide = leafW * basementDoor_.openFrac;
        const Vector3 half{leafW * 0.5f, 0.0f, basementDoor_.thickness * 0.5f};
        if (pieceAlive(basementDoor_.leftPieceIndex)) {
            const Vector3 leftC{basementDoor_.center.x - slide - leafW * 0.5f, 0.0f,
                                basementDoor_.center.z};
            if (geom::pushOutCircleObbXz(pos, radius, leftC, half, 0.0f) &&
                basementDoor_.leftPieceIndex >= 0) {
                contacted = destructiblePieces_[static_cast<size_t>(basementDoor_.leftPieceIndex)].get();
            }
        }
        if (pieceAlive(basementDoor_.rightPieceIndex)) {
            const Vector3 rightC{basementDoor_.center.x + slide + leafW * 0.5f, 0.0f,
                                 basementDoor_.center.z};
            if (geom::pushOutCircleObbXz(pos, radius, rightC, half, 0.0f) &&
                basementDoor_.rightPieceIndex >= 0) {
                contacted = destructiblePieces_[static_cast<size_t>(basementDoor_.rightPieceIndex)].get();
            }
        }
    }
    return contacted;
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
            if (!pieceStanding(b.pieceIndex)) continue;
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
        if (!b.walkableTop || !pieceStanding(b.pieceIndex)) continue;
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
        if (!pieceStanding(r.pieceIndex)) continue;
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
    if (basement_.enabled && inBasementHorizontalBounds(pos.x, pos.z, 2.0f) &&
        fromY < basement_.ceilingY && !inBasementRampOpening(pos.x, pos.z, -0.15f)) {
        best = std::min(best, basement_.ceilingY);
    }
    for (const SolidBox& b : solids_) {
        if (!b.ceilingBlock || !pieceStanding(b.pieceIndex)) continue;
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

    // Fast broadphase AABB around the entire Military Base compound (including
    // subterranean basement level when present).
    const float minBaseY = basement_.enabled ? (basement_.floorY - 2.0f) : -1.0f;
    const BoundingBox baseBox{
        Vector3{spec_.center.x - spec_.halfX - 12.0f, minBaseY,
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
            if (!pieceStanding(solids_[i].pieceIndex)) continue;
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

    if (basementDoor_.enabled && basementDoor_.openFrac < 0.90f) {
        const float leafW = basementDoor_.openingHalfW;
        const float slide = leafW * basementDoor_.openFrac;
        const float z0 = basementDoor_.center.z - basementDoor_.thickness * 0.5f;
        const float z1 = basementDoor_.center.z + basementDoor_.thickness * 0.5f;
        const float y0 = basement_.floorY;
        const float y1 = basement_.floorY + basementDoor_.clearHeight;
        if (pieceAlive(basementDoor_.leftPieceIndex)) {
            testBox(BoundingBox{
                Vector3{basementDoor_.center.x - slide - leafW, y0, z0},
                Vector3{basementDoor_.center.x - slide, y1, z1}});
        }
        if (pieceAlive(basementDoor_.rightPieceIndex)) {
            testBox(BoundingBox{
                Vector3{basementDoor_.center.x + slide, y0, z0},
                Vector3{basementDoor_.center.x + slide + leafW, y1, z1}});
        }
    }

    for (const RampSlab& r : hqRamps_) {
        if (!pieceStanding(r.pieceIndex)) continue;
        if (rayHitRamp(r, ray, maxDistance, bestT, bestNormal)) {
            hit = true;
        }
    }

    if (basement_.enabled) {
        const RampSlab bRamp{
            basement_.rampX - basement_.rampHalfWidth,
            basement_.rampX + basement_.rampHalfWidth,
            basement_.rampBottomZ,
            basement_.rampTopZ,
            basement_.floorY,
            0.0f,
        };
        if (rayHitRamp(bRamp, ray, maxDistance, bestT, bestNormal)) {
            hit = true;
        }
    }

    if (hit) {
        hitDistOut = bestT;
        if (normalOut != nullptr) *normalOut = bestNormal;
    }
    return hit;
}

// --- Rendering (Per-Zone Destructible Baked Mesh Caches + Gates & Turrets) ---

void MilitaryBaseSystem::bakeZoneCache(int zoneIdx) const {
    if (zoneIdx < 0 || zoneIdx >= static_cast<int>(zoneCaches_.size())) return;
    ZoneCache& zc = zoneCaches_[static_cast<size_t>(zoneIdx)];

    struct Acc {
        std::vector<float> pos;
        std::vector<float> nrm;
        std::vector<float> uv;
        std::vector<unsigned char> col;
        std::vector<unsigned short> idx;
    };
    Acc acc[kSurfaceKindCount];
    Vector3 bMin{1e30f, 1e30f, 1e30f};
    Vector3 bMax{-1e30f, -1e30f, -1e30f};
    bool any = false;

    const auto growBounds = [&](const Vector3& p) {
        bMin.x = std::min(bMin.x, p.x);
        bMin.y = std::min(bMin.y, p.y);
        bMin.z = std::min(bMin.z, p.z);
        bMax.x = std::max(bMax.x, p.x);
        bMax.y = std::max(bMax.y, p.y);
        bMax.z = std::max(bMax.z, p.z);
        any = true;
    };

    for (const VisualBox& vb : staticVisuals_) {
        if (vb.zoneIndex != zoneIdx) continue;
        if (!pieceStanding(vb.parentPieceIndex)) continue;

        Color tint = vb.color;
        if (!vb.emissive && vb.parentPieceIndex >= 0 &&
            vb.parentPieceIndex < static_cast<int>(destructiblePieces_.size())) {
            const BuildingPiece& p = *destructiblePieces_[static_cast<size_t>(vb.parentPieceIndex)];
            p.bakedScorch = p.scorch;
            const float ratio = std::clamp(p.health / std::max(1.0f, p.maxHealth), 0.0f, 1.0f);
            tint = ColorLerp(tint, Color{178, 45, 45, 255}, 0.35f * (1.0f - ratio));
            tint = Color{static_cast<unsigned char>(tint.r * p.scorch),
                         static_cast<unsigned char>(tint.g * p.scorch),
                         static_cast<unsigned char>(tint.b * p.scorch), tint.a};
        }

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
                a.col.push_back(static_cast<unsigned char>(std::clamp(tint.r * aoMul, 0.0f, 255.0f)));
                a.col.push_back(static_cast<unsigned char>(std::clamp(tint.g * aoMul, 0.0f, 255.0f)));
                a.col.push_back(static_cast<unsigned char>(std::clamp(tint.b * aoMul, 0.0f, 255.0f)));
                a.col.push_back(tint.a);
                growBounds(p);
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
        const float boxBottom = vb.center.y - vb.size.y * 0.5f;
        const bool groundSeated =
            vb.pitch == 0.0f && boxBottom >= -0.25f && boxBottom <= 0.12f;
        const uint8_t mask = groundSeated ? LightingSystem::kFaceNoBottom
                                          : LightingSystem::kFaceAll;
        const int vCount = LightingSystem::writeCubeVerticesMasked(
            vb.center, vb.size, vb.yaw, vb.pitch, 0.0f,
            LightingSystem::tileSizeFor(vb.surface), vb.taper, mask, vPos, vNrm, vUv);

        const unsigned short base = static_cast<unsigned short>(a.pos.size() / 3);
        const float eBoost = vb.emissive ? std::max(1.0f, vb.emissiveScale) : 1.0f;
        const unsigned char outAlpha = vb.emissive ? 0 : tint.a;
        for (int i = 0; i < vCount; ++i) {
            const float localH =
                (vPos[i].y < -0.5f && basement_.enabled) ? (vPos[i].y - basement_.floorY)
                                                         : vPos[i].y;
            const float aoMul = vb.emissive
                ? eBoost
                : ((0.80f + 0.20f * std::clamp(localH / 3.5f, 0.0f, 1.0f)) *
                   (vNrm[i].y < -0.5f ? 0.85f : 1.0f));
            a.pos.push_back(vPos[i].x); a.pos.push_back(vPos[i].y); a.pos.push_back(vPos[i].z);
            a.nrm.push_back(vNrm[i].x); a.nrm.push_back(vNrm[i].y); a.nrm.push_back(vNrm[i].z);
            a.uv.push_back(vUv[i].x);   a.uv.push_back(vUv[i].y);
            a.col.push_back(static_cast<unsigned char>(std::clamp(tint.r * aoMul, 0.0f, 255.0f)));
            a.col.push_back(static_cast<unsigned char>(std::clamp(tint.g * aoMul, 0.0f, 255.0f)));
            a.col.push_back(static_cast<unsigned char>(std::clamp(tint.b * aoMul, 0.0f, 255.0f)));
            a.col.push_back(outAlpha);
            growBounds(vPos[i]);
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
        RL_FREE(m.vertices);  m.vertices = nullptr;
        RL_FREE(m.normals);   m.normals = nullptr;
        RL_FREE(m.texcoords); m.texcoords = nullptr;
        RL_FREE(m.colors);    m.colors = nullptr;
        cache->meshes[s] = m;
    }

    zc.cache = std::move(cache);
    if (any) {
        zc.boundsMin = bMin;
        zc.boundsMax = bMax;
        zc.boundsCenter = Vector3Scale(Vector3Add(bMin, bMax), 0.5f);
        zc.boundsRadius = Vector3Length(Vector3Scale(Vector3Subtract(bMax, bMin), 0.5f));
    }
    int aliveInZone = 0;
    for (const auto& dp : destructiblePieces_) {
        if (dp && dp->health > 0.0f && dp->state == PieceState::Standing &&
            dp->ownerCacheDirty == zc.dirtyFlag.get()) {
            dp->bakedScorch = dp->scorch;
            ++aliveInZone;
        }
    }
    zc.lastAliveCount = aliveInZone;
    if (zc.dirtyFlag) *zc.dirtyFlag = false;
    zc.lastBakeTime = GetTime();
    zc.built = true;
}

void MilitaryBaseSystem::prewarmDrawCaches(const LightingSystem& /*lighting*/) const {
    if (!spec_.enabled) return;
    for (int z = 0; z < static_cast<int>(zoneCaches_.size()); ++z) {
        if (!zoneCaches_[static_cast<size_t>(z)].built) {
            bakeZoneCache(z);
        }
    }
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
        // Recessed armored vertical status light channel + segmented EmissivePanel
        // lock-status bays + protective steel cage rungs & deadbolt indicator LEDs.
        if (!spec_.ruined) {
            const float barH = h * 0.72f;
            const float barY0 = h * 0.5f - barH * 0.5f;
            // Armored dark-steel channel housing & top/bottom actuator caps.
            lighting.drawCube(Vector3{cx, h * 0.5f, gate.center.z},
                              Vector3{0.96f, barH + 0.75f, gate.thickness + 0.26f},
                              kDarkSteel, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
            for (const float capY : {barY0 - 0.32f, barY0 + barH + 0.32f}) {
                lighting.drawCube(Vector3{cx, capY, gate.center.z},
                                  Vector3{1.18f, 0.44f, gate.thickness + 0.46f},
                                  kFactoryTrim, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
            }
            // Segmented armored diffuser light cells with horizontal protective cage rungs.
            constexpr int kGateSegs = 6;
            const float segStep = barH / static_cast<float>(kGateSegs);
            for (int s = 0; s < kGateSegs; ++s) {
                const float sy = barY0 + (static_cast<float>(s) + 0.5f) * segStep;
                lighting.drawCube(Vector3{cx, sy, gate.center.z},
                                  Vector3{0.58f, segStep - 0.34f, gate.thickness + 0.40f},
                                  statusCol, 0.0f, true, 1.85f, 0.0f, 0.0f,
                                  SurfaceKind::EmissivePanel);
            }
            for (int r = 1; r < kGateSegs; ++r) {
                const float ry = barY0 + static_cast<float>(r) * segStep;
                lighting.drawCube(Vector3{cx, ry, gate.center.z},
                                  Vector3{1.06f, 0.26f, gate.thickness + 0.48f},
                                  kDarkSteel, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
            }
            // Central interlocking lock-seam bolt status nodes facing the center seam.
            const float seamX = cx - side * (leafW * 0.5f - 0.55f);
            for (const float ly : {4.8f, 9.0f, 13.2f}) {
                lighting.drawCube(Vector3{seamX, ly, gate.center.z},
                                  Vector3{0.62f, 0.85f, gate.thickness + 0.36f},
                                  kDarkSteel, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
                lighting.drawCube(Vector3{seamX, ly, gate.center.z},
                                  Vector3{0.28f, 0.42f, gate.thickness + 0.46f},
                                  kAmberGlow, 0.0f, true, 1.6f, 0.0f, 0.0f,
                                  SurfaceKind::EmissivePanel);
            }
        }
    }
}

void MilitaryBaseSystem::drawBasementDoor(const LightingSystem& lighting,
                                          const geom::Frustum* frustum,
                                          const Vector3& cameraPos) const {
    if (!basementDoor_.enabled) return;
    const Vector3 mid{basementDoor_.center.x,
                      basement_.floorY + basementDoor_.clearHeight * 0.5f,
                      basementDoor_.center.z};
    if (Vector3Distance(cameraPos, mid) > LightingSystem::kFogEnd + 18.0f) return;
    if (frustum != nullptr && !frustum->intersectsSphere(mid, 14.0f)) return;

    const float leafW = basementDoor_.openingHalfW;
    const float slide = leafW * basementDoor_.openFrac;
    const float h = basementDoor_.clearHeight;
    const float fy = basement_.floorY;
    const float dz = basementDoor_.center.z;
    const float thick = basementDoor_.thickness;
    const Color statusCol = basementDoor_.openFrac > 0.25f
        ? Color{68, 248, 144, 255}
        : Color{255, 108, 42, 255};
    const Color ribCol{32, 37, 45, 255};
    const Color boltCol{108, 116, 126, 255};
    const Color charredSteel{28, 32, 38, 255};

    const auto drawLeaf = [&](float sideSign, int pieceIdx) {
        if (!pieceAlive(pieceIdx)) {
            // Twisted, scorched steel door-leaf remnant buckled inward on the jamb.
            const float stubX = basementDoor_.center.x + sideSign * (leafW - 0.52f);
            lighting.drawCube(
                Vector3{stubX, fy + h * 0.30f, dz - 0.95f},
                Vector3{1.15f, h * 0.56f, 0.65f},
                charredSteel, sideSign * 0.42f, false, 1.0f, 0.08f, sideSign * 0.10f,
                SurfaceKind::Metal);
            lighting.drawCube(
                Vector3{stubX, fy + h * 0.72f, dz - 0.55f},
                Vector3{0.85f, h * 0.34f, 0.55f},
                ribCol, sideSign * -0.28f, false, 1.0f, -0.06f, 0.0f,
                SurfaceKind::Metal);
            return;
        }

        Color armorCol{52, 58, 68, 255};
        if (pieceIdx >= 0 && static_cast<size_t>(pieceIdx) < destructiblePieces_.size()) {
            if (const auto& dp = destructiblePieces_[static_cast<size_t>(pieceIdx)]) {
                const float ratio = std::clamp(dp->health / std::max(1.0f, dp->maxHealth), 0.0f, 1.0f);
                armorCol = ColorLerp(armorCol, Color{168, 48, 38, 255}, 0.38f * (1.0f - ratio));
                armorCol.r = static_cast<unsigned char>(armorCol.r * dp->scorch);
                armorCol.g = static_cast<unsigned char>(armorCol.g * dp->scorch);
                armorCol.b = static_cast<unsigned char>(armorCol.b * dp->scorch);
            }
        }

        const float cx = basementDoor_.center.x + sideSign * (slide + leafW * 0.5f);
        // Main heavy fortified steel blast leaf.
        lighting.drawCube(Vector3{cx, fy + h * 0.5f, dz},
                          Vector3{leafW - 0.08f, h - 0.08f, thick},
                          armorCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);

        // Heavy horizontal armored blast-reinforcement ribs (lower, middle, upper).
        for (const float ry : {fy + 1.55f, fy + h * 0.50f, fy + h - 1.55f}) {
            lighting.drawCube(Vector3{cx, ry, dz},
                              Vector3{leafW - 0.28f, 0.72f, thick + 0.32f},
                              ribCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
        }

        // Yellow-and-steel industrial hazard kickplate stripe along the lower face.
        lighting.drawCube(Vector3{cx, fy + 0.72f, dz},
                          Vector3{leafW - 0.32f, 0.42f, thick + 0.36f},
                          kHazardYellow, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);

        // Central interlocking blast-bolt lock plate & vertical deadbolt pins.
        const float seamX = cx - sideSign * (leafW * 0.5f - 0.36f);
        lighting.drawCube(Vector3{seamX, fy + h * 0.50f, dz},
                          Vector3{0.58f, h * 0.84f, thick + 0.36f},
                          ribCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
        for (const float by : {fy + 2.8f, fy + h * 0.50f, fy + h - 2.8f}) {
            lighting.drawCube(Vector3{seamX, by, dz},
                              Vector3{0.76f, 0.46f, thick + 0.48f},
                              boltCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
        }

        // Recessed armored vertical status light channel + segmented EmissivePanel
        // cells & horizontal steel cage rungs on both ramp & interior faces.
        const float statusX = cx + sideSign * (leafW * 0.20f);
        const float barH = h * 0.58f;
        const float barMidY = fy + h * 0.52f;
        const float barY0 = barMidY - barH * 0.5f;
        lighting.drawCube(Vector3{statusX, barMidY, dz},
                          Vector3{0.62f, barH + 0.52f, thick + 0.28f},
                          ribCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
        for (const float capY : {barY0 - 0.22f, barY0 + barH + 0.22f}) {
            lighting.drawCube(Vector3{statusX, capY, dz},
                              Vector3{0.76f, 0.32f, thick + 0.46f},
                              boltCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
        }
        constexpr int kDoorSegs = 4;
        const float segStep = barH / static_cast<float>(kDoorSegs);
        for (int s = 0; s < kDoorSegs; ++s) {
            const float sy = barY0 + (static_cast<float>(s) + 0.5f) * segStep;
            lighting.drawCube(Vector3{statusX, sy, dz},
                              Vector3{0.34f, segStep - 0.24f, thick + 0.42f},
                              statusCol, 0.0f, true, 1.65f, 0.0f, 0.0f,
                              SurfaceKind::EmissivePanel);
        }
        for (int r = 1; r < kDoorSegs; ++r) {
            const float ry = barY0 + static_cast<float>(r) * segStep;
            lighting.drawCube(Vector3{statusX, ry, dz},
                              Vector3{0.70f, 0.18f, thick + 0.48f},
                              ribCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
        }
    };

    drawLeaf(-1.0f, basementDoor_.leftPieceIndex);
    drawLeaf(+1.0f, basementDoor_.rightPieceIndex);

    // Framed keypad override screen + segmented security LED on both jamb faces.
    const bool anyAlive = pieceAlive(basementDoor_.leftPieceIndex) ||
                          pieceAlive(basementDoor_.rightPieceIndex);
    if (anyAlive) {
        const float rx1 = basement_.rampX + basement_.rampHalfWidth;
        for (const float kz : {dz + 1.84f, dz - 1.74f}) {
            lighting.drawCube(Vector3{rx1 - 0.15f, fy + 3.25f, kz},
                              Vector3{0.42f, 0.64f, 0.06f},
                              ribCol, 0.0f, false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
            lighting.drawCube(Vector3{rx1 - 0.15f, fy + 3.28f, kz + (kz > dz ? 0.03f : -0.03f)},
                              Vector3{0.30f, 0.44f, 0.06f},
                              statusCol, 0.0f, true, 1.65f, 0.0f, 0.0f,
                              SurfaceKind::EmissivePanel);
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
        // Hide the scorched base ring if the supporting guard tower collapsed or was blown up.
        if (turret.supportPieceIndex >= 0 && !pieceStanding(turret.supportPieceIndex)) return;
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

    const bool shadowPass = lighting.isShadowPass();
    const float cullMax = lighting.activeCullRange(20.0f);
    const float cullMaxSq = cullMax * cullMax;
    const float baseRadius = std::hypot(spec_.halfX, spec_.halfZ) + 25.0f;
    if (Vector3Distance(cameraPos, spec_.center) > cullMax + baseRadius) {
        return;
    }
    if (frustum != nullptr && !frustum->intersectsSphere(spec_.center, baseRadius)) {
        return;
    }

    // 1. Queue per-zone baked military base meshes, dynamically re-baking any
    //    zone whose destructible walls/buildings took damage or collapsed
    //    (skip lazy zone baking during shadow passes so shadows never steal budget).
    const double now = GetTime();
    for (int z = 0; z < static_cast<int>(zoneCaches_.size()); ++z) {
        ZoneCache& zc = zoneCaches_[static_cast<size_t>(z)];
        if (!shadowPass) {
            if (!zc.built) {
                bakeZoneCache(z);
            } else if (zc.dirtyFlag && *zc.dirtyFlag) {
                int aliveNow = 0;
                for (const auto& dp : destructiblePieces_) {
                    if (dp && dp->health > 0.0f && dp->state == PieceState::Standing &&
                        dp->ownerCacheDirty == zc.dirtyFlag.get()) {
                        ++aliveNow;
                    }
                }
                const bool structuralChange = (aliveNow != zc.lastAliveCount);
                // Zone 6 (South Base basement & ramp debris) re-bakes immediately on destruction
                // so blasted ramp debris chunks vanish on the exact next frame.
                const double cooldown =
                    structuralChange ? ((z == 6) ? 0.0 : 0.085) : 0.65;
                if ((now - zc.lastBakeTime) >= cooldown &&
                    ((z == 6 && structuralChange) ||
                     tryConsumeFrameMeshBakeBudget(/*criticalDestruction=*/structuralChange))) {
                    bakeZoneCache(z);
                }
            }
        }
        if (!zc.cache || zc.boundsRadius <= 0.0f) continue;
        const Vector3 clamped{
            std::clamp(cameraPos.x, zc.boundsMin.x, zc.boundsMax.x),
            std::clamp(cameraPos.y, zc.boundsMin.y, zc.boundsMax.y),
            std::clamp(cameraPos.z, zc.boundsMin.z, zc.boundsMax.z)};
        if (Vector3DistanceSqr(cameraPos, clamped) > cullMaxSq) continue;
        if (frustum != nullptr && !frustum->intersectsSphere(zc.boundsCenter, zc.boundsRadius + 4.0f)) {
            continue;
        }
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            if (zc.cache->meshes[s].vertexCount > 0) {
                lighting.queueStaticCubeMesh(zc.cache->meshes[s], static_cast<SurfaceKind>(s));
            }
        }
    }

    // 2. Draw dynamically falling & ground-resting collapsed wall/gate pieces!
    drawFallingPieces(lighting, frustum, cameraPos);

    // 3. Draw animated sliding Front & Rear blast gates.
    for (const BlastGate& gate : gates_) {
        drawBlastGate(gate, lighting, frustum, cameraPos);
    }

    // 3b. Draw fortified sliding/destructible South Base basement bunker door.
    if (basementDoor_.enabled) {
        drawBasementDoor(lighting, frustum, cameraPos);
    }

    // 4. Draw all 8 rotating automated dual-rifle guard tower turrets.
    for (const auto& turret : turrets_) {
        drawTurret(*turret, lighting, frustum, cameraPos);
    }
}

void MilitaryBaseSystem::buildSupportGraph() {
    const size_t nPieces = destructiblePieces_.size();
    pieceMeta_.clear();
    pieceMeta_.resize(nPieces);
    fallingPieceIndices_.clear();
    lastCheckedAlivePieces_ = static_cast<int>(nPieces);

    for (size_t i = 0; i < nPieces; ++i) {
        if (destructiblePieces_[i]) {
            pieceMeta_[i].initialCenter = destructiblePieces_[i]->center;
        }
    }
    for (size_t vi = 0; vi < staticVisuals_.size(); ++vi) {
        const int pIdx = staticVisuals_[vi].parentPieceIndex;
        if (pIdx >= 0 && static_cast<size_t>(pIdx) < nPieces) {
            pieceMeta_[static_cast<size_t>(pIdx)].childVisuals.push_back(static_cast<int>(vi));
            pieceMeta_[static_cast<size_t>(pIdx)].zoneIndex = staticVisuals_[vi].zoneIndex;
        }
    }

    // Link every elevated destructible piece (wall coping, upper guard tower shaft/collar/
    // pedestal, fortified gatehouse overhead lintels, upper factory/HQ walls & roof slabs)
    // to the structural pieces directly underneath or supporting it.
    for (const SolidBox& sb : solids_) {
        if (sb.pieceIndex < 0 || sb.zoneIndex >= 6 || sb.min.y <= 0.35f) continue;
        PieceCollapseMeta& meta = pieceMeta_[static_cast<size_t>(sb.pieceIndex)];
        meta.zoneIndex = sb.zoneIndex;

        // Pass 1: Direct vertical support — pieces whose top reaches at least (sb.min.y - 1.2)
        // and whose interior overlaps sb horizontally (> 0.5u in both X and Z, avoiding false
        // support from adjacent side-by-side wall panels that only share a 0-width seam!).
        for (const SolidBox& sup : solids_) {
            if (sup.pieceIndex < 0 || sup.pieceIndex == sb.pieceIndex) continue;
            if (sup.zoneIndex != sb.zoneIndex) continue;
            if (sup.min.y >= sb.min.y - 0.35f) continue;
            if (sup.max.y < sb.min.y - 1.2f) continue;
            const float ovX = std::min(sb.max.x, sup.max.x) - std::max(sb.min.x, sup.min.x);
            const float ovZ = std::min(sb.max.z, sup.max.z) - std::max(sb.min.z, sup.min.z);
            if (ovX > 0.5f && ovZ > 0.5f) {
                meta.supportPieces.push_back(sup.pieceIndex);
            }
        }

        // Pass 2: Fallback for overhead spans whose direct support is a sheared ruined tower
        // or flanking portal jamb walls (e.g., ruined South Base Front Gate lintel over a 13u
        // sheared tower stump, or wide factory/HQ doorway headers between two side jambs).
        if (meta.supportPieces.empty()) {
            float bestTopY = -1e30f;
            int bestLowerSup = -1;
            for (const SolidBox& sup : solids_) {
                if (sup.pieceIndex < 0 || sup.pieceIndex == sb.pieceIndex) continue;
                if (sup.zoneIndex != sb.zoneIndex) continue;
                if (sup.min.y >= sb.min.y - 0.35f) continue;
                const float ovX = std::min(sb.max.x, sup.max.x) - std::max(sb.min.x, sup.min.x);
                const float ovZ = std::min(sb.max.z, sup.max.z) - std::max(sb.min.z, sup.min.z);
                if (ovX > 0.5f && ovZ > 0.5f && sup.max.y > bestTopY) {
                    bestTopY = sup.max.y;
                    bestLowerSup = sup.pieceIndex;
                }
                // Flanking jamb wall touching the left/right or front/back side of a lintel.
                if (sup.max.y >= sb.min.y - 0.6f &&
                    ((ovX >= -0.6f && ovZ > 0.5f) || (ovZ >= -0.6f && ovX > 0.5f))) {
                    meta.supportPieces.push_back(sup.pieceIndex);
                }
            }
            if (meta.supportPieces.empty() && bestLowerSup >= 0) {
                meta.supportPieces.push_back(bestLowerSup);
            }
        }

        meta.hasSupport = !meta.supportPieces.empty();
    }
}

void MilitaryBaseSystem::updateStructuralCollapse(
    float dt,
    const std::vector<CollapseSystem::RobotTarget>& robots,
    DebrisSystem* debrisSystem,
    LightingSystem* /*lighting*/,
    SoundSystem* soundSystem) {
    if (!spec_.enabled || dt <= 0.0f || destructiblePieces_.empty()) return;

    // Fast path: O(1) check against zone dirty flags or DamageSystem revision
    // instead of scanning all destructiblePieces_ every frame!
    bool needsSupportCheck = false;
    for (int z = 0; z < static_cast<int>(zoneCaches_.size()) && z < 6; ++z) {
        if (zoneCaches_[static_cast<size_t>(z)].dirtyFlag &&
            *zoneCaches_[static_cast<size_t>(z)].dirtyFlag) {
            needsSupportCheck = true;
            break;
        }
    }
    const uint64_t curNavRev =
        damageSystem_ != nullptr ? damageSystem_->navigationRevision() : 0u;
    if (!needsSupportCheck && curNavRev != lastCollapseNavRev_) {
        needsSupportCheck = true;
    }
    if (needsSupportCheck) {
        lastCollapseNavRev_ = curNavRev;
    }

    if (needsSupportCheck) {
        int newlyCollapsedCount = 0;
        Vector3 collapseSoundPos{};
        bool triggeredAny = true;
        while (triggeredAny) {
            triggeredAny = false;
            for (size_t i = 0; i < destructiblePieces_.size(); ++i) {
                if (!pieceMeta_[i].hasSupport || !pieceStanding(static_cast<int>(i))) continue;
                bool anySupportStanding = false;
                for (int supIdx : pieceMeta_[i].supportPieces) {
                    if (pieceStanding(supIdx)) {
                        anySupportStanding = true;
                        break;
                    }
                }
                if (!anySupportStanding) {
                    BuildingPiece& p = *destructiblePieces_[i];
                    p.state = PieceState::Falling;
                    p.fallDelay = 0.03f * static_cast<float>(i % 4);
                    const float signX = ((i & 1u) == 0u) ? 1.0f : -1.0f;
                    const float signZ = (((i >> 1) & 1u) == 0u) ? 1.0f : -1.0f;
                    p.velocity = Vector3{signX * 0.65f, -1.4f, signZ * 0.55f};
                    p.spin = Vector3{signX * 0.72f, 0.12f, signZ * 0.54f};
                    if (p.ownerCacheDirty != nullptr) *p.ownerCacheDirty = true;
                    fallingPieceIndices_.push_back(static_cast<int>(i));
                    if (damageSystem_ != nullptr) {
                        damageSystem_->notifyNavigationDirtyBox(
                            Vector3Subtract(p.center, p.half),
                            Vector3Add(p.center, p.half), false);
                    }
                    if (newlyCollapsedCount == 0) collapseSoundPos = p.center;
                    ++newlyCollapsedCount;
                    triggeredAny = true;
                }
            }
        }
        if (newlyCollapsedCount >= 2 && soundSystem != nullptr) {
            soundSystem->playWeapon(WeaponSound::BuildingDestroyed, collapseSoundPos,
                                    /*isPlayer=*/false);
        }
        int standingCount = 0;
        for (const auto& p : destructiblePieces_) {
            if (p && p->health > 0.0f && p->state == PieceState::Standing) ++standingCount;
        }
        lastCheckedAlivePieces_ = standingCount;
    }

    if (fallingPieceIndices_.empty()) return;

    // Integrate gravity, tumble, robot crush damage, ground landing, and step-on crumbling.
    for (size_t fi = fallingPieceIndices_.size(); fi-- > 0;) {
        const int pIdx = fallingPieceIndices_[fi];
        BuildingPiece* piece = destructiblePieces_[static_cast<size_t>(pIdx)].get();
        PieceCollapseMeta& meta = pieceMeta_[static_cast<size_t>(pIdx)];
        if (piece == nullptr || piece->health <= 0.0f) {
            fallingPieceIndices_.erase(fallingPieceIndices_.begin() + static_cast<long>(fi));
            continue;
        }

        if (piece->state == PieceState::Falling) {
            if (piece->fallDelay > 0.0f) {
                piece->fallDelay = std::max(0.0f, piece->fallDelay - dt);
                continue;
            }
            piece->velocity.y -= CollapseSystem::kGravity * dt;
            piece->center = Vector3Add(piece->center, Vector3Scale(piece->velocity, dt));
            piece->fallPitch = std::clamp(piece->fallPitch + piece->spin.x * dt, -0.62f, 0.62f);
            piece->fallRoll = std::clamp(piece->fallRoll + piece->spin.z * dt, -0.62f, 0.62f);

            // Damage any robot struck by a falling wall/gate chunk (once per robot).
            if (damageSystem_ != nullptr) {
                const float rawDmg = CollapseSystem::kFallDamageMin +
                    CollapseSystem::kFallDamageScale *
                        (piece->half.x + piece->half.y + piece->half.z);
                const float baseDmg = std::clamp(
                    rawDmg, CollapseSystem::kFallDamageMin, CollapseSystem::kFallDamageMax);
                const float pBot = piece->center.y - piece->half.y;
                const float pTop = piece->center.y + piece->half.y;
                for (const CollapseSystem::RobotTarget& r : robots) {
                    if (r.entity == nullptr || r.position == nullptr ||
                        !damageSystem_->isAlive(*r.entity)) {
                        continue;
                    }
                    if (std::find(meta.hitRobots.begin(), meta.hitRobots.end(), r.entity) !=
                        meta.hitRobots.end()) {
                        continue;
                    }
                    if (pBot > r.position->y + r.height || pTop < r.position->y) continue;
                    const float rx = std::fabs(r.position->x - piece->center.x);
                    const float rz = std::fabs(r.position->z - piece->center.z);
                    if (rx <= piece->half.x + r.radius && rz <= piece->half.z + r.radius) {
                        meta.hitRobots.push_back(r.entity);
                        const float dmg = r.isTitan
                            ? (baseDmg * CollapseSystem::kTitanFallDamageMultiplier)
                            : baseDmg;
                        damageSystem_->applyDamage(*r.entity, dmg, piece->center, RobotPart::Torso);
                    }
                }
            }

            const float restY =
                std::max(0.45f, std::min(piece->half.x, std::min(piece->half.y, piece->half.z))) +
                CollapseSystem::kRestMargin;
            if (piece->center.y <= restY) {
                piece->center.y = restY;
                piece->velocity = Vector3{};
                piece->state = PieceState::Fallen;
                if (debrisSystem != nullptr) {
                    debrisSystem->spawnBurst(piece->center, 0.55f, 8, piece->type);
                }
            }
        } else if (piece->state == PieceState::Fallen && damageSystem_ != nullptr) {
            // Crumble resting rubble into debris when a robot steps over it.
            for (const CollapseSystem::RobotTarget& r : robots) {
                if (r.entity == nullptr || r.position == nullptr ||
                    !damageSystem_->isAlive(*r.entity)) {
                    continue;
                }
                if (r.position->y > piece->center.y + piece->half.y + 1.5f) continue;
                const float rx = std::fabs(r.position->x - piece->center.x);
                const float rz = std::fabs(r.position->z - piece->center.z);
                if (rx <= piece->half.x + r.radius * 0.85f &&
                    rz <= piece->half.z + r.radius * 0.85f) {
                    damageSystem_->applyDamage(*piece, piece->health + 1.0f, piece->center);
                    break;
                }
            }
        }
    }
}

void MilitaryBaseSystem::drawFallingPieces(const LightingSystem& lighting,
                                           const geom::Frustum* frustum,
                                           const Vector3& cameraPos) const {
    if (fallingPieceIndices_.empty()) return;

    for (int pIdx : fallingPieceIndices_) {
        if (pIdx < 0 || static_cast<size_t>(pIdx) >= destructiblePieces_.size()) continue;
        const BuildingPiece* p = destructiblePieces_[static_cast<size_t>(pIdx)].get();
        if (p == nullptr || p->health <= 0.0f || p->state == PieceState::Standing) continue;
        const float radius = std::hypot(p->half.x, std::hypot(p->half.y, p->half.z)) + 4.0f;
        if (Vector3Distance(cameraPos, p->center) > LightingSystem::kFogEnd + radius) continue;
        if (frustum != nullptr && !frustum->intersectsSphere(p->center, radius)) continue;

        const PieceCollapseMeta& meta = pieceMeta_[static_cast<size_t>(pIdx)];
        const float cp = std::cos(p->fallPitch), sp = std::sin(p->fallPitch);
        const float cr = std::cos(p->fallRoll), sr = std::sin(p->fallRoll);
        const float ratio = std::clamp(p->health / std::max(1.0f, p->maxHealth), 0.0f, 1.0f);

        for (int vIdx : meta.childVisuals) {
            if (vIdx < 0 || static_cast<size_t>(vIdx) >= staticVisuals_.size()) continue;
            const VisualBox& vb = staticVisuals_[static_cast<size_t>(vIdx)];
            // Rotate child offset around the falling piece center so attached battlements,
            // gatehouse visors, and beacons tumble cleanly together with their parent block.
            const Vector3 rel = Vector3Subtract(vb.center, meta.initialCenter);
            const Vector3 r1{rel.x, rel.y * cp - rel.z * sp, rel.y * sp + rel.z * cp};
            const Vector3 r2{r1.x * cr - r1.y * sr, r1.x * sr + r1.y * cr, r1.z};
            const Vector3 worldPos = Vector3Add(p->center, r2);

            Color tint = vb.color;
            if (!vb.emissive) {
                tint = ColorLerp(tint, Color{178, 45, 45, 255}, 0.35f * (1.0f - ratio));
                tint = Color{static_cast<unsigned char>(tint.r * p->scorch),
                             static_cast<unsigned char>(tint.g * p->scorch),
                             static_cast<unsigned char>(tint.b * p->scorch), tint.a};
            }
            lighting.drawCube(worldPos, vb.size, tint, vb.yaw, vb.emissive,
                              vb.emissiveScale, vb.pitch + p->fallPitch, p->fallRoll,
                              vb.surface);
        }
    }
}

void MilitaryBaseSystem::drawBasementRobot() const {
    if (!hasBasement() || !basementSr1Rig_) return;
    basementSr1Rig_->draw();
}

void MilitaryBaseSystem::drawEffects(const Vector3& cameraPos, float timeSec) const {
    if (!spec_.enabled) return;
    if (spec_.ruined && !basement_.enabled) return;
    const float baseRadius = std::hypot(spec_.halfX, spec_.halfZ) + 25.0f;
    if (Vector3Distance(cameraPos, spec_.center) > LightingSystem::kFogEnd + baseRadius) {
        return;
    }

    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();

    const float pulse = 0.65f + 0.35f * std::sin(timeSec * 4.2f);

    // Subterranean Small Robot Factory standby diagnostic beacon & soft standby ring
    // around the inactive SR1 robot (active even when surface base is ruined).
    if (basement_.enabled &&
        Vector3DistanceSqr(cameraPos, basement_.factoryPos) < 120.0f * 120.0f) {
        const Vector3 conTop{basement_.terminalPos.x, basement_.floorY + 4.35f,
                             basement_.terminalPos.z};
        DrawSphere(conTop, 0.34f * pulse, Color{68, 224, 212, static_cast<unsigned char>(150 * pulse)});
        const float ringY = basement_.floorY + 0.35f;
        DrawCylinderWires(Vector3{basement_.factoryPos.x, ringY, basement_.factoryPos.z},
                          3.8f, 3.8f, 0.06f, 16,
                          Color{68, 224, 212, static_cast<unsigned char>(78 * pulse)});
    }

    if (spec_.ruined) {
        rlEnableDepthMask();
        EndBlendMode();
        return;
    }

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
