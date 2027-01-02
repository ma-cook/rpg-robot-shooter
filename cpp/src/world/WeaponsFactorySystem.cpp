#include "world/WeaponsFactorySystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "math/Geom.hpp"

namespace {
// Weathered, run-down industrial weapons-factory palette (stained concrete,
// rusted corrugated iron, oxidized grime, faded caution stripes, flickering amber).
constexpr Color kWornConcrete{106, 100, 92, 255};
constexpr Color kCrackedConcrete{86, 82, 76, 255};
constexpr Color kPanelRecess{74, 72, 68, 255};
constexpr Color kRustMetal{112, 70, 50, 255};
constexpr Color kDarkRust{68, 48, 40, 255};
constexpr Color kWeatheredSteel{66, 72, 80, 255};
constexpr Color kFrameSteel{52, 58, 66, 255};
constexpr Color kWindowGlass{44, 62, 76, 255};
constexpr Color kGrimeFloor{88, 86, 82, 255};
constexpr Color kRampConcrete{112, 108, 100, 255};
constexpr Color kFadedHazard{198, 152, 44, 255};
constexpr Color kYardAsphalt{60, 58, 56, 255};
constexpr Color kRubbleGray{84, 80, 74, 255};
constexpr Color kLampAmber{255, 178, 76, 255};
constexpr Color kTestCyan{76, 212, 240, 255};
constexpr Color kRocketOrange{236, 108, 42, 255};
constexpr Color kFurnaceRed{245, 76, 44, 255};

constexpr float kWallPieceHealth = 75.0f;
constexpr float kBuildingWallHealth = 90.0f;
constexpr float kPartitionHealth = 65.0f;
constexpr float kSlabPieceHealth = 110.0f;
constexpr float kEquipPieceHealth = 55.0f;

float rampHeightAtZ(const WeaponsFactorySystem::RampSlab& r, float z) {
    const float span = r.zEnd - r.zStart;
    if (std::fabs(span) < 1e-4f) return r.yStart;
    const float t = std::clamp((z - r.zStart) / span, 0.0f, 1.0f);
    return r.yStart + (r.yEnd - r.yStart) * t;
}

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

bool rayHitRamp(const WeaponsFactorySystem::RampSlab& r, const Ray& ray,
                float maxDist, float& bestT, Vector3& bestNormal) {
    const float zMin = std::min(r.zStart, r.zEnd);
    const float zMax = std::max(r.zStart, r.zEnd);
    const float run = zMax - zMin;
    const float rise = r.yEnd - r.yStart;
    const float dz = r.zEnd - r.zStart;
    const float len = std::sqrt(run * run + rise * rise);
    const float pitchX = -std::atan2(rise, dz);
    const float thick = 0.75f;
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
        const Vector3 localPt =
            Vector3Add(localRay.position, Vector3Scale(localRay.direction, t));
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

WeaponsFactorySystem::~WeaponsFactorySystem() { shutdown(nullptr); }

void WeaponsFactorySystem::shutdown(LightingSystem* lighting) {
    if (lighting != nullptr) {
        for (int id : lightIds_) {
            if (id >= 0) lighting->unregisterPointLight(id);
        }
    }
    if (damageSystem_ != nullptr) {
        for (const auto& piece : destructiblePieces_) {
            if (piece) damageSystem_->unregister(*piece);
        }
    }
    lightIds_.clear();
    zoneCaches_.clear();
    destructiblePieces_.clear();
    solids_.clear();
    solidZones_.clear();
    ramps_.clear();
    staticVisuals_.clear();
    footprints_.clear();
    patrols_.clear();
    standingWallSegments_ = 0;
    collapsedWallSegments_ = 0;
    wallPieceCount_ = 0;
    buildingPieceCount_ = 0;
    damageSystem_ = nullptr;
    spec_.enabled = false;
}

void WeaponsFactorySystem::configure(const WeaponsFactorySpec& spec,
                                     DamageSystem* damageSystem,
                                     LightingSystem* lighting) {
    shutdown(lighting);
    spec_ = spec;
    damageSystem_ = damageSystem;
    if (!spec_.enabled) return;

    zoneCaches_.resize(kZoneCount);
    for (int z = 0; z < kZoneCount; ++z) {
        zoneCaches_[static_cast<size_t>(z)].dirtyFlag = std::make_unique<bool>(false);
    }

    buildGeometry(damageSystem, lighting);
    buildPatrolRoutes();
}

bool WeaponsFactorySystem::pieceAlive(int pieceIndex) const {
    if (pieceIndex < 0) return true;
    if (pieceIndex >= static_cast<int>(destructiblePieces_.size())) return false;
    const auto& p = destructiblePieces_[static_cast<size_t>(pieceIndex)];
    return p != nullptr && p->health > 0.0f;
}

int WeaponsFactorySystem::addDestructibleSolid(
    const Vector3& minPt, const Vector3& maxPt, Color color, SurfaceKind surface,
    PieceType pieceType, float maxHealth, bool blocksNav, bool walkableTop,
    bool ceilingBlock) {
    const Vector3 center{(minPt.x + maxPt.x) * 0.5f,
                         (minPt.y + maxPt.y) * 0.5f,
                         (minPt.z + maxPt.z) * 0.5f};
    const Vector3 size{maxPt.x - minPt.x, maxPt.y - minPt.y, maxPt.z - minPt.z};
    int pieceIdx = -1;

    if (damageSystem_ != nullptr) {
        auto piece = std::make_unique<BuildingPiece>();
        piece->type = pieceType;
        piece->center = center;
        piece->half = Vector3Scale(size, 0.5f);
        piece->yaw = 0.0f;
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
        pieceIdx = static_cast<int>(destructiblePieces_.size());
        destructiblePieces_.push_back(std::move(piece));
        if (currentZone_ == 0) ++wallPieceCount_;
        else if (currentZone_ >= 1 && currentZone_ <= 3) ++buildingPieceCount_;
    }

    SolidBox sb;
    sb.min = minPt;
    sb.max = maxPt;
    sb.blocksNav = blocksNav;
    sb.walkableTop = walkableTop;
    sb.ceilingBlock = ceilingBlock;
    sb.pieceIndex = pieceIdx;
    solids_.push_back(sb);

    VisualBox vb;
    vb.center = center;
    vb.size = size;
    vb.color = color;
    vb.surface = surface;
    vb.zoneIndex = currentZone_;
    vb.parentPieceIndex = pieceIdx;
    staticVisuals_.push_back(vb);
    return pieceIdx;
}

void WeaponsFactorySystem::addSolidVisual(const Vector3& minPt, const Vector3& maxPt,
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

void WeaponsFactorySystem::addDecorBox(const Vector3& center, const Vector3& size,
                                       Color color, SurfaceKind surface,
                                       bool emissive, float emissiveScale,
                                       float yaw, float pitch, float roll,
                                       float taper, int parentPiece) {
    VisualBox vb;
    vb.center = center;
    vb.size = size;
    vb.color = color;
    vb.yaw = yaw;
    vb.pitch = pitch;
    vb.roll = roll;
    vb.emissive = emissive;
    vb.emissiveScale = emissiveScale;
    vb.surface = surface;
    vb.taper = taper;
    vb.zoneIndex = currentZone_;
    vb.parentPieceIndex = parentPiece;
    staticVisuals_.push_back(vb);
}

void WeaponsFactorySystem::addDecorPrism(const Vector3& center, const Vector3& size,
                                         Color color, SurfaceKind surface,
                                         float taper, float yaw, int parentPiece) {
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

void WeaponsFactorySystem::addDecorHorizCyl(const Vector3& center, const Vector3& size,
                                            Color color, SurfaceKind surface,
                                            float yaw, int parentPiece) {
    VisualBox vb;
    vb.center = center;
    vb.size = size;
    vb.color = color;
    vb.yaw = yaw;
    vb.surface = surface;
    vb.isHorizCyl = true;
    vb.zoneIndex = currentZone_;
    vb.parentPieceIndex = parentPiece;
    staticVisuals_.push_back(vb);
}

void WeaponsFactorySystem::addDetailedExteriorBay(
    float x0, float x1, float y0, float y1, float z0, float z1,
    bool alongX, float outSign, bool withWindow,
    Color wallCol, Color trimCol, Color windowGlow, bool blocksNav) {
    const float h = y1 - y0;
    const float span = alongX ? (x1 - x0) : (z1 - z0);
    const float midX = (x0 + x1) * 0.5f;
    const float midZ = (z0 + z1) * 0.5f;
    const float midY = (y0 + y1) * 0.5f;
    const float outFace = alongX ? (outSign > 0.0f ? z1 : z0) : (outSign > 0.0f ? x1 : x0);

    if (withWindow && span >= 9.0f && h >= 8.0f) {
        // Framed industrial clerestory window integrated directly into a solid
        // wall bay (spandrel + header + flanking piers = zero floating frames!).
        const float winBot = y0 + 4.4f;
        const float winTop = y1 - 2.6f;
        const float pierW = std::clamp(span * 0.19f, 2.0f, 3.2f);

        // Lower spandrel + upper lintel + left/right flanking wall piers
        // using corrugated riveted IndustrialWall cladding + interior steel wainscot!
        const int pLow = addDestructibleSolid(
            Vector3{x0, y0, z0}, Vector3{x1, winBot, z1},
            wallCol, SurfaceKind::IndustrialWall, PieceType::WallPanel,
            kBuildingWallHealth, blocksNav);
        const int pTop = addDestructibleSolid(
            Vector3{x0, winTop, z0}, Vector3{x1, y1, z1},
            wallCol, SurfaceKind::IndustrialWall, PieceType::WallPanel,
            kBuildingWallHealth * 0.85f, false);
        int pSideA = pLow;
        int pSideB = pLow;
        if (alongX) {
            pSideA = addDestructibleSolid(
                Vector3{x0, winBot, z0}, Vector3{x0 + pierW, winTop, z1},
                wallCol, SurfaceKind::IndustrialWall, PieceType::WallPanel,
                kBuildingWallHealth * 0.75f, blocksNav);
            pSideB = addDestructibleSolid(
                Vector3{x1 - pierW, winBot, z0}, Vector3{x1, winTop, z1},
                wallCol, SurfaceKind::IndustrialWall, PieceType::WallPanel,
                kBuildingWallHealth * 0.75f, blocksNav);
        } else {
            pSideA = addDestructibleSolid(
                Vector3{x0, winBot, z0}, Vector3{x1, winTop, z0 + pierW},
                wallCol, SurfaceKind::IndustrialWall, PieceType::WallPanel,
                kBuildingWallHealth * 0.75f, blocksNav);
            pSideB = addDestructibleSolid(
                Vector3{x0, winBot, z1 - pierW}, Vector3{x1, winTop, z1},
                wallCol, SurfaceKind::IndustrialWall, PieceType::WallPanel,
                kBuildingWallHealth * 0.75f, blocksNav);
        }

        // Destructible framed industrial window glass + steel mullions + bullnose sill!
        const float winSpan = span - pierW * 2.0f;
        const float winH = winTop - winBot;
        const float winMidY = (winBot + winTop) * 0.5f;
        const int pGlass = alongX
            ? addDestructibleSolid(
                  Vector3{x0 + pierW, winBot + 0.15f, midZ - 0.22f},
                  Vector3{x1 - pierW, winTop - 0.15f, midZ + 0.22f},
                  kWindowGlass, SurfaceKind::Metal, PieceType::WindowGlass,
                  28.0f, false)
            : addDestructibleSolid(
                  Vector3{midX - 0.22f, winBot + 0.15f, z0 + pierW},
                  Vector3{midX + 0.22f, winTop - 0.15f, z1 - pierW},
                  kWindowGlass, SurfaceKind::Metal, PieceType::WindowGlass,
                  28.0f, false);

        // Projecting concrete/steel window sill + recessed lintel hood (linked to pLow/pTop)
        if (alongX) {
            addDecorBox(Vector3{midX, winBot + 0.08f, outFace + outSign * 0.32f},
                        Vector3{winSpan + 0.9f, 0.42f, 0.75f}, trimCol,
                        SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 0.85f, pLow);
            addDecorBox(Vector3{midX, winTop + 0.18f, outFace + outSign * 0.28f},
                        Vector3{winSpan + 1.1f, 0.52f, 0.68f}, kFrameSteel,
                        SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 0.90f, pTop);
            // Vertical & horizontal steel window frame mullions (linked to pGlass)
            for (const float frac : {-0.26f, 0.26f}) {
                addDecorBox(Vector3{midX + winSpan * frac, winMidY, midZ},
                            Vector3{0.26f, winH, 0.62f}, kFrameSteel,
                            SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pGlass);
            }
            addDecorBox(Vector3{midX, winMidY, midZ},
                        Vector3{winSpan, 0.24f, 0.58f}, kFrameSteel,
                        SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pGlass);
            // Subtle warm interior light glow along lower window edge
            addDecorBox(Vector3{midX, winBot + 0.65f, outFace + outSign * 0.06f},
                        Vector3{winSpan - 0.5f, 0.26f, 0.14f}, windowGlow,
                        SurfaceKind::Default, true, 1.15f, 0, 0, 0, 1.0f, pGlass);
            // Lower spandrel recessed FacadeTrim relief frame
            addDecorBox(Vector3{midX, y0 + 2.2f, outFace + outSign * 0.18f},
                        Vector3{span - 1.8f, 3.0f, 0.36f}, kPanelRecess,
                        SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 0.96f, pLow);
            // Flanking pier vertical trim ribs + interior dado rail & sill trim
            addDecorBox(Vector3{x0 + pierW * 0.5f, winMidY, outFace + outSign * 0.20f},
                        Vector3{0.55f, winH + 0.4f, 0.44f}, trimCol,
                        SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 1.0f, pSideA);
            addDecorBox(Vector3{x1 - pierW * 0.5f, winMidY, outFace + outSign * 0.20f},
                        Vector3{0.55f, winH + 0.4f, 0.44f}, trimCol,
                        SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 1.0f, pSideB);
            const float inFaceZ = outSign > 0.0f ? z0 : z1;
            addDecorBox(Vector3{midX, y0 + 1.15f, inFaceZ - outSign * 0.16f},
                        Vector3{span - 0.4f, 2.3f, 0.30f}, kFrameSteel,
                        SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 0.94f, pLow);
            addDecorBox(Vector3{midX, y0 + 2.38f, inFaceZ - outSign * 0.22f},
                        Vector3{span - 0.6f, 0.22f, 0.16f}, kFadedHazard,
                        SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pLow);
        } else {
            addDecorBox(Vector3{outFace + outSign * 0.32f, winBot + 0.08f, midZ},
                        Vector3{0.75f, 0.42f, winSpan + 0.9f}, trimCol,
                        SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 0.85f, pLow);
            addDecorBox(Vector3{outFace + outSign * 0.28f, winTop + 0.18f, midZ},
                        Vector3{0.68f, 0.52f, winSpan + 1.1f}, kFrameSteel,
                        SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 0.90f, pTop);
            for (const float frac : {-0.26f, 0.26f}) {
                addDecorBox(Vector3{midX, winMidY, midZ + winSpan * frac},
                            Vector3{0.62f, winH, 0.26f}, kFrameSteel,
                            SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pGlass);
            }
            addDecorBox(Vector3{midX, winMidY, midZ},
                        Vector3{0.58f, 0.24f, winSpan}, kFrameSteel,
                        SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pGlass);
            addDecorBox(Vector3{outFace + outSign * 0.06f, winBot + 0.65f, midZ},
                        Vector3{0.14f, 0.26f, winSpan - 0.5f}, windowGlow,
                        SurfaceKind::Default, true, 1.15f, 0, 0, 0, 1.0f, pGlass);
            addDecorBox(Vector3{outFace + outSign * 0.18f, y0 + 2.2f, midZ},
                        Vector3{0.36f, 3.0f, span - 1.8f}, kPanelRecess,
                        SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 0.96f, pLow);
            addDecorBox(Vector3{outFace + outSign * 0.20f, winMidY, z0 + pierW * 0.5f},
                        Vector3{0.44f, winH + 0.4f, 0.55f}, trimCol,
                        SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 1.0f, pSideA);
            addDecorBox(Vector3{outFace + outSign * 0.20f, winMidY, z1 - pierW * 0.5f},
                        Vector3{0.44f, winH + 0.4f, 0.55f}, trimCol,
                        SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 1.0f, pSideB);
            const float inFaceX = outSign > 0.0f ? x0 : x1;
            addDecorBox(Vector3{inFaceX - outSign * 0.16f, y0 + 1.15f, midZ},
                        Vector3{0.30f, 2.3f, span - 0.4f}, kFrameSteel,
                        SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 0.94f, pLow);
            addDecorBox(Vector3{inFaceX - outSign * 0.22f, y0 + 2.38f, midZ},
                        Vector3{0.16f, 0.22f, span - 0.6f}, kFadedHazard,
                        SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pLow);
        }
        return;
    }

    // Solid architectural wall bay with corrugated IndustrialWall cladding,
    // exterior FacadeTrim relief + louver box, and interior steel dado, vertical
    // H-beam pilaster & overhead conduit pipe run (no blank grey/brown slabs!).
    const int pWall = addDestructibleSolid(
        Vector3{x0, y0, z0}, Vector3{x1, y1, z1},
        wallCol, SurfaceKind::IndustrialWall, PieceType::WallPanel,
        kBuildingWallHealth, blocksNav);
    if (alongX) {
        addDecorBox(Vector3{midX, midY, outFace + outSign * 0.18f},
                    Vector3{std::max(1.2f, span - 2.0f), h - 2.4f, 0.36f},
                    kPanelRecess, SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 0.96f, pWall);
        addDecorBox(Vector3{midX, y0 + 0.85f, outFace + outSign * 0.24f},
                    Vector3{span, 1.7f, 0.50f}, kCrackedConcrete,
                    SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 0.84f, pWall);
        if (span >= 7.5f) {
            addDecorBox(Vector3{midX, y0 + h * 0.62f, outFace + outSign * 0.42f},
                        Vector3{3.2f, 2.2f, 0.55f}, kFrameSteel,
                        SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 0.92f, pWall);
        }
        // Interior steel dado kickplate + vertical structural rib + conduit pipe
        const float inFaceZ = outSign > 0.0f ? z0 : z1;
        addDecorBox(Vector3{midX, y0 + 1.15f, inFaceZ - outSign * 0.16f},
                    Vector3{span - 0.4f, 2.3f, 0.30f}, kFrameSteel,
                    SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 0.94f, pWall);
        addDecorBox(Vector3{midX, y0 + 2.38f, inFaceZ - outSign * 0.22f},
                    Vector3{span - 0.6f, 0.22f, 0.16f}, kFadedHazard,
                    SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pWall);
        addDecorBox(Vector3{x0 + 0.55f, midY, inFaceZ - outSign * 0.34f},
                    Vector3{0.75f, h - 0.8f, 0.65f}, kWeatheredSteel,
                    SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pWall);
        addDecorHorizCyl(Vector3{midX, y1 - 2.2f, inFaceZ - outSign * 0.38f},
                         Vector3{span - 0.6f, 0.42f, 0.42f}, kRustMetal,
                         SurfaceKind::Metal, 0.0f, pWall);
    } else {
        addDecorBox(Vector3{outFace + outSign * 0.18f, midY, midZ},
                    Vector3{0.36f, h - 2.4f, std::max(1.2f, span - 2.0f)},
                    kPanelRecess, SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 0.96f, pWall);
        addDecorBox(Vector3{outFace + outSign * 0.24f, y0 + 0.85f, midZ},
                    Vector3{0.50f, 1.7f, span}, kCrackedConcrete,
                    SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 0.84f, pWall);
        if (span >= 7.5f) {
            addDecorBox(Vector3{outFace + outSign * 0.42f, y0 + h * 0.62f, midZ},
                        Vector3{0.55f, 2.2f, 3.2f}, kFrameSteel,
                        SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 0.92f, pWall);
        }
        const float inFaceX = outSign > 0.0f ? x0 : x1;
        addDecorBox(Vector3{inFaceX - outSign * 0.16f, y0 + 1.15f, midZ},
                    Vector3{0.30f, 2.3f, span - 0.4f}, kFrameSteel,
                    SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 0.94f, pWall);
        addDecorBox(Vector3{inFaceX - outSign * 0.22f, y0 + 2.38f, midZ},
                    Vector3{0.16f, 0.22f, span - 0.6f}, kFadedHazard,
                    SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pWall);
        addDecorBox(Vector3{inFaceX - outSign * 0.34f, midY, z0 + 0.55f},
                    Vector3{0.65f, h - 0.8f, 0.75f}, kWeatheredSteel,
                    SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pWall);
        addDecorHorizCyl(Vector3{inFaceX - outSign * 0.38f, y1 - 2.2f, midZ},
                         Vector3{span - 0.6f, 0.42f, 0.42f}, kRustMetal,
                         SurfaceKind::Metal, PI * 0.5f, pWall);
    }
}

void WeaponsFactorySystem::addPartitionWallZ(
    float xWall, float wallT, float z0, float z1, float y0, float y1,
    float doorZ, float doorW, Color wallCol, Color trimCol, bool blocksNav) {
    const float halfT = wallT * 0.5f;
    const float doorHalf = doorW * 0.5f;
    const float doorTop = std::min(y1 - 0.6f, y0 + kDoorHeight);
    const auto trimSegment = [&](float segZ0, float segZ1, int pid) {
        const float len = segZ1 - segZ0;
        if (len < 1.5f) return;
        const float mz = (segZ0 + segZ1) * 0.5f;
        // Steel kickplate dado + yellow safety band + horizontal conduit along both faces
        addDecorBox(Vector3{xWall, y0 + 1.05f, mz},
                    Vector3{wallT + 0.24f, 2.1f, len - 0.3f},
                    kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pid);
        addDecorBox(Vector3{xWall, y0 + 2.22f, mz},
                    Vector3{wallT + 0.30f, 0.24f, len - 0.4f},
                    kFadedHazard, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pid);
        addDecorBox(Vector3{xWall, y1 - 1.4f, mz},
                    Vector3{wallT + 0.28f, 0.45f, len - 0.4f},
                    trimCol, SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 1.0f, pid);
    };
    if (doorZ > z0 + doorHalf + 1.5f && doorZ < z1 - doorHalf - 1.5f) {
        const int pA = addDestructibleSolid(Vector3{xWall - halfT, y0, z0},
                             Vector3{xWall + halfT, y1, doorZ - doorHalf},
                             wallCol, SurfaceKind::IndustrialWall, PieceType::WallPanel,
                             kPartitionHealth, blocksNav);
        trimSegment(z0, doorZ - doorHalf, pA);
        const int pB = addDestructibleSolid(Vector3{xWall - halfT, y0, doorZ + doorHalf},
                             Vector3{xWall + halfT, y1, z1},
                             wallCol, SurfaceKind::IndustrialWall, PieceType::WallPanel,
                             kPartitionHealth, blocksNav);
        trimSegment(doorZ + doorHalf, z1, pB);
        const int pHdr = addDestructibleSolid(
            Vector3{xWall - halfT, doorTop, doorZ - doorHalf},
            Vector3{xWall + halfT, y1, doorZ + doorHalf},
            trimCol, SurfaceKind::Metal, PieceType::DoorFrame,
            kPartitionHealth * 0.75f, false, false, true);
        // Hazard header trim + steel jamb pillars framing the doorway.
        addDecorBox(Vector3{xWall, doorTop + 0.35f, doorZ},
                    Vector3{wallT + 0.28f, 0.55f, doorW + 1.4f},
                    kFadedHazard, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pHdr);
        for (const float jz : {doorZ - doorHalf - 0.32f, doorZ + doorHalf + 0.32f}) {
            addDecorBox(Vector3{xWall, (y0 + doorTop) * 0.5f, jz},
                        Vector3{wallT + 0.34f, doorTop - y0, 0.55f},
                        kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pHdr);
        }
    } else {
        const int pAll = addDestructibleSolid(Vector3{xWall - halfT, y0, z0},
                             Vector3{xWall + halfT, y1, z1},
                             wallCol, SurfaceKind::IndustrialWall, PieceType::WallPanel,
                             kPartitionHealth, blocksNav);
        trimSegment(z0, z1, pAll);
    }
}

void WeaponsFactorySystem::addPartitionWallX(
    float zWall, float wallT, float x0, float x1, float y0, float y1,
    float doorX, float doorW, Color wallCol, Color trimCol, bool blocksNav) {
    const float halfT = wallT * 0.5f;
    const float doorHalf = doorW * 0.5f;
    const float doorTop = std::min(y1 - 0.6f, y0 + kDoorHeight);
    const auto trimSegment = [&](float segX0, float segX1, int pid) {
        const float len = segX1 - segX0;
        if (len < 1.5f) return;
        const float mx = (segX0 + segX1) * 0.5f;
        addDecorBox(Vector3{mx, y0 + 1.05f, zWall},
                    Vector3{len - 0.3f, 2.1f, wallT + 0.24f},
                    kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pid);
        addDecorBox(Vector3{mx, y0 + 2.22f, zWall},
                    Vector3{len - 0.4f, 0.24f, wallT + 0.30f},
                    kFadedHazard, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pid);
        addDecorBox(Vector3{mx, y1 - 1.4f, zWall},
                    Vector3{len - 0.4f, 0.45f, wallT + 0.28f},
                    trimCol, SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 1.0f, pid);
    };
    if (doorX > x0 + doorHalf + 1.5f && doorX < x1 - doorHalf - 1.5f) {
        const int pA = addDestructibleSolid(Vector3{x0, y0, zWall - halfT},
                             Vector3{doorX - doorHalf, y1, zWall + halfT},
                             wallCol, SurfaceKind::IndustrialWall, PieceType::WallPanel,
                             kPartitionHealth, blocksNav);
        trimSegment(x0, doorX - doorHalf, pA);
        const int pB = addDestructibleSolid(Vector3{doorX + doorHalf, y0, zWall - halfT},
                             Vector3{x1, y1, zWall + halfT},
                             wallCol, SurfaceKind::IndustrialWall, PieceType::WallPanel,
                             kPartitionHealth, blocksNav);
        trimSegment(doorX + doorHalf, x1, pB);
        const int pHdr = addDestructibleSolid(
            Vector3{doorX - doorHalf, doorTop, zWall - halfT},
            Vector3{doorX + doorHalf, y1, zWall + halfT},
            trimCol, SurfaceKind::Metal, PieceType::DoorFrame,
            kPartitionHealth * 0.75f, false, false, true);
        addDecorBox(Vector3{doorX, doorTop + 0.35f, zWall},
                    Vector3{doorW + 1.4f, 0.55f, wallT + 0.28f},
                    kFadedHazard, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pHdr);
    } else {
        const int pAll = addDestructibleSolid(Vector3{x0, y0, zWall - halfT},
                             Vector3{x1, y1, zWall + halfT},
                             wallCol, SurfaceKind::IndustrialWall, PieceType::WallPanel,
                             kPartitionHealth, blocksNav);
        trimSegment(x0, x1, pAll);
    }
}

void WeaponsFactorySystem::buildGeometry(DamageSystem* /*damageSystem*/,
                                         LightingSystem* lighting) {
    const float cx = spec_.center.x;
    const float cz = spec_.center.z;
    const float hx = spec_.halfX;
    const float hz = spec_.halfZ;

    // Cracked industrial concrete/asphalt compound yard floor + faded lane markings.
    currentZone_ = 4;
    addDecorBox(Vector3{cx, 0.032f, cz}, Vector3{hx * 2.0f - 2.0f, 0.05f, hz * 2.0f - 2.0f},
                kYardAsphalt, SurfaceKind::Asphalt);
    for (float x = cx - hx + 14.0f; x <= cx + hx - 14.0f; x += 14.0f) {
        addDecorBox(Vector3{x, 0.065f, 0.0f}, Vector3{5.0f, 0.02f, 0.5f},
                    kFadedHazard, SurfaceKind::Default);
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

    buildZone(0, [&]() { buildHalfCollapsedPerimeterWalls(lighting); });
    buildZone(1, [&]() { buildHandgunPlant(lighting); });
    buildZone(2, [&]() { buildRifleArsenal(lighting); });
    buildZone(3, [&]() { buildRocketFoundry(lighting); });
    buildZone(4, [&]() { buildExteriorYardDetails(lighting); });

    // Flickering weathered yard floodlight masts for atmospheric night readability.
    currentZone_ = 4;
    if (lighting != nullptr) {
        const Vector3 yardLights[5] = {
            Vector3{-210.0f, 18.0f, -18.0f},
            Vector3{-305.0f, 20.0f,  16.0f},
            Vector3{-305.0f, 20.0f, -40.0f},
            Vector3{-364.0f, 22.0f,  84.0f},
            Vector3{-260.0f, 20.0f,  14.0f},
        };
        for (int i = 0; i < 5; ++i) {
            const Vector3& lp = yardLights[i];
            addDecorPrism(Vector3{lp.x, lp.y * 0.5f, lp.z}, Vector3{0.85f, lp.y, 0.85f},
                          kDarkRust, SurfaceKind::Metal, 0.72f);
            addDecorBox(Vector3{lp.x, lp.y + 0.4f, lp.z}, Vector3{2.1f, 0.55f, 2.1f},
                        kLampAmber, SurfaceKind::Default, true, 1.9f);
            const int lid = lighting->registerPointLight(
                lp, Vector3{1.0f, 0.72f, 0.36f}, 3.1f, 75.0f,
                /*flickers=*/(i % 2 == 1), static_cast<uint32_t>(0x7711u + i * 97u), true);
            if (lid >= 0) lightIds_.push_back(lid);
        }
    }
}

void WeaponsFactorySystem::buildHalfCollapsedPerimeterWalls(LightingSystem* /*lighting*/) {
    const float xMin = spec_.center.x - spec_.halfX;  // -422 (East)
    const float xMax = spec_.center.x + spec_.halfX;  // -202 (West, facing city)
    const float zMin = spec_.center.z - spec_.halfZ;  // -146 (South)
    const float zMax = spec_.center.z + spec_.halfZ;  // +146 (North)
    const float wH = spec_.wallHeight;                // 11.0u
    const float wT = spec_.wallThickness;             // 3.5u

    // Each standing perimeter wall segment splits into 2 shootable/destructible
    // concrete wall panels decked with stepped plinths, recessed FacadeTrim
    // armor reliefs, rounded corner pilasters, hazard stripes, and steel caps!
    const auto emitSegmentX = [&](float sx0, float sx1, float zWall, bool standing, int seed) {
        const float len = sx1 - sx0;
        const float midX = (sx0 + sx1) * 0.5f;
        if (standing) {
            ++standingWallSegments_;
            const float halfLen = len * 0.5f;
            for (int sub = 0; sub < 2; ++sub) {
                const float px0 = sx0 + static_cast<float>(sub) * halfLen;
                const float px1 = px0 + halfLen;
                const float pmx = (px0 + px1) * 0.5f;
                const int pid = addDestructibleSolid(
                    Vector3{px0, 0.0f, zWall - wT * 0.5f},
                    Vector3{px1, wH, zWall + wT * 0.5f},
                    kWornConcrete, SurfaceKind::Concrete, PieceType::WallPanel,
                    kWallPieceHealth, true);
                // Stepped concrete foundation plinth + recessed architectural relief panel
                addDecorBox(Vector3{pmx, 0.9f, zWall},
                            Vector3{halfLen - 0.1f, 1.8f, wT + 0.9f},
                            kCrackedConcrete, SurfaceKind::FacadeTrim, false, 1.0f,
                            0, 0, 0, 0.82f, pid);
                addDecorBox(Vector3{pmx, wH * 0.52f, zWall},
                            Vector3{halfLen - 2.6f, wH - 3.6f, wT + 0.36f},
                            kPanelRecess, SurfaceKind::FacadeTrim, false, 1.0f,
                            0, 0, 0, 0.96f, pid);
                // Rusted steel armored parapet coping cap + hazard stripe band
                addDecorBox(Vector3{pmx, wH + 0.55f, zWall},
                            Vector3{halfLen, 1.1f, wT + 0.95f},
                            kRustMetal, SurfaceKind::FacadeTrim, false, 1.0f,
                            0, 0, 0, 0.85f, pid);
                addDecorBox(Vector3{pmx, 2.25f, zWall},
                            Vector3{halfLen - 0.8f, 0.42f, wT + 0.48f},
                            kFadedHazard, SurfaceKind::Default, false, 1.0f,
                            0, 0, 0, 1.0f, pid);
                // Rounded 8-sided riveted steel buttress column at panel joint
                addDecorPrism(Vector3{px0 + 0.9f, wH * 0.52f, zWall},
                              Vector3{2.4f, wH + 1.5f, wT + 1.4f},
                              kDarkRust, SurfaceKind::FacadeTrim, 0.92f, 0.0f, pid);
            }
        } else {
            ++collapsedWallSegments_;
            const float stubLen = std::min(4.4f, len * 0.20f);
            const int pid = addDestructibleSolid(
                Vector3{sx0, 0.0f, zWall - wT * 0.5f},
                Vector3{sx0 + stubLen, 3.8f, zWall + wT * 0.5f},
                kCrackedConcrete, SurfaceKind::Concrete, PieceType::WallPanel,
                40.0f, true);
            addDecorBox(Vector3{sx0 + stubLen + 0.9f, 2.5f, zWall},
                        Vector3{2.1f, 0.22f, 0.22f}, kDarkRust, SurfaceKind::Metal,
                        false, 1.0f, 0, 0, 0, 1.0f, pid);
            addDecorBox(Vector3{sx0 + stubLen + 0.6f, 1.5f, zWall + 0.6f},
                        Vector3{1.5f, 0.20f, 0.20f}, kDarkRust, SurfaceKind::Metal,
                        false, 1.0f, 0, 0, 0, 1.0f, pid);
            const float outSign = (seed & 1) ? 1.0f : -1.0f;
            addDecorBox(Vector3{midX + 1.5f, 0.65f, zWall + outSign * 4.4f},
                        Vector3{len * 0.40f, 1.1f, 3.4f}, kRubbleGray,
                        SurfaceKind::Concrete, false, 1.0f, 0.22f * outSign, 0.14f, 0.12f);
            addDecorBox(Vector3{midX - 3.2f, 0.45f, zWall - outSign * 3.1f},
                        Vector3{3.6f, 0.9f, 2.5f}, kCrackedConcrete,
                        SurfaceKind::Concrete, false, 1.0f, -0.35f, 0.08f, -0.10f);
        }
    };

    const auto emitSegmentZ = [&](float sz0, float sz1, float xWall, bool standing, int seed) {
        const float len = sz1 - sz0;
        const float midZ = (sz0 + sz1) * 0.5f;
        if (standing) {
            ++standingWallSegments_;
            const float halfLen = len * 0.5f;
            for (int sub = 0; sub < 2; ++sub) {
                const float pz0 = sz0 + static_cast<float>(sub) * halfLen;
                const float pz1 = pz0 + halfLen;
                const float pmz = (pz0 + pz1) * 0.5f;
                const int pid = addDestructibleSolid(
                    Vector3{xWall - wT * 0.5f, 0.0f, pz0},
                    Vector3{xWall + wT * 0.5f, wH, pz1},
                    kWornConcrete, SurfaceKind::Concrete, PieceType::WallPanel,
                    kWallPieceHealth, true);
                addDecorBox(Vector3{xWall, 0.9f, pmz},
                            Vector3{wT + 0.9f, 1.8f, halfLen - 0.1f},
                            kCrackedConcrete, SurfaceKind::FacadeTrim, false, 1.0f,
                            0, 0, 0, 0.82f, pid);
                addDecorBox(Vector3{xWall, wH * 0.52f, pmz},
                            Vector3{wT + 0.36f, wH - 3.6f, halfLen - 2.6f},
                            kPanelRecess, SurfaceKind::FacadeTrim, false, 1.0f,
                            0, 0, 0, 0.96f, pid);
                addDecorBox(Vector3{xWall, wH + 0.55f, pmz},
                            Vector3{wT + 0.95f, 1.1f, halfLen},
                            kRustMetal, SurfaceKind::FacadeTrim, false, 1.0f,
                            0, 0, 0, 0.85f, pid);
                addDecorBox(Vector3{xWall, 2.25f, pmz},
                            Vector3{wT + 0.48f, 0.42f, halfLen - 0.8f},
                            kFadedHazard, SurfaceKind::Default, false, 1.0f,
                            0, 0, 0, 1.0f, pid);
                addDecorPrism(Vector3{xWall, wH * 0.52f, pz0 + 0.9f},
                              Vector3{wT + 1.4f, wH + 1.5f, 2.4f},
                              kDarkRust, SurfaceKind::FacadeTrim, 0.92f, 0.0f, pid);
            }
        } else {
            ++collapsedWallSegments_;
            const float stubLen = std::min(4.4f, len * 0.20f);
            const int pid = addDestructibleSolid(
                Vector3{xWall - wT * 0.5f, 0.0f, sz0},
                Vector3{xWall + wT * 0.5f, 3.6f, sz0 + stubLen},
                kCrackedConcrete, SurfaceKind::Concrete, PieceType::WallPanel,
                40.0f, true);
            addDecorBox(Vector3{xWall, 2.3f, sz0 + stubLen + 0.8f},
                        Vector3{0.22f, 0.22f, 1.9f}, kDarkRust, SurfaceKind::Metal,
                        false, 1.0f, 0, 0, 0, 1.0f, pid);
            const float outSign = (seed & 1) ? 1.0f : -1.0f;
            addDecorBox(Vector3{xWall + outSign * 4.4f, 0.65f, midZ + 1.2f},
                        Vector3{3.4f, 1.1f, len * 0.40f}, kRubbleGray,
                        SurfaceKind::Concrete, false, 1.0f, 0.18f * outSign, 0.10f, 0.14f);
            addDecorBox(Vector3{xWall - outSign * 3.0f, 0.45f, midZ - 3.0f},
                        Vector3{2.4f, 0.85f, 3.5f}, kCrackedConcrete,
                        SurfaceKind::Concrete, false, 1.0f, -0.32f, -0.09f, 0.10f);
        }
    };

    // North & South walls: 6 segments each (3 standing, 3 collapsed = 50% collapsed).
    constexpr int kSegX = 6;
    const float stepX = (xMax - xMin) / static_cast<float>(kSegX);
    for (int i = 0; i < kSegX; ++i) {
        const float sx0 = xMin + static_cast<float>(i) * stepX;
        const float sx1 = sx0 + stepX;
        emitSegmentX(sx0, sx1, zMin, (i % 2 == 0), i);
        emitSegmentX(sx0, sx1, zMax, ((i + 1) % 2 == 0), i + 7);
    }

    // East & West walls: 8 segments each (4 standing, 4 collapsed = 50% collapsed),
    // keeping both West entrance and East elevated highway passage (z in [-36, +36]) wide open.
    constexpr int kSegZ = 8;
    const float stepZ = (zMax - zMin) / static_cast<float>(kSegZ);
    static constexpr bool kWestStand[8] = {true, false, true, false, false, true, false, true};
    static constexpr bool kEastStand[8] = {false, true, false, false, false, true, true, true};
    for (int i = 0; i < kSegZ; ++i) {
        const float sz0 = zMin + static_cast<float>(i) * stepZ;
        const float sz1 = sz0 + stepZ;
        emitSegmentZ(sz0, sz1, xMax, kWestStand[i], i + 20);
        emitSegmentZ(sz0, sz1, xMin, kEastStand[i], i + 30);
    }

    // Destructible weathered entry gate towers flanking the West main highway gateway
    // (tall enough to clear the 9.6u East raised highway passing straight beneath!).
    for (const float gz : {-16.5f, 16.5f}) {
        const int gid = addDestructibleSolid(
            Vector3{xMax - 2.4f, 0.0f, gz - 2.4f},
            Vector3{xMax + 2.4f, 25.0f, gz + 2.4f},
            kRustMetal, SurfaceKind::FacadeTrim, PieceType::Pillar, 95.0f, true);
        addDecorPrism(Vector3{xMax, 12.5f, gz}, Vector3{5.6f, 25.2f, 5.6f},
                      kDarkRust, SurfaceKind::FacadeTrim, 0.88f, 0.0f, gid);
        addDecorBox(Vector3{xMax + 2.75f, 21.5f, gz}, Vector3{0.35f, 0.75f, 3.0f},
                    kLampAmber, SurfaceKind::Default, true, 1.65f, 0, 0, 0, 1.0f, gid);
    }
    // High steel overhead gantry beam spanning cleanly above the East raised highway.
    addDecorBox(Vector3{xMax, 24.8f, 0.0f}, Vector3{2.4f, 1.8f, 35.0f},
                kDarkRust, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.02f, 0.0f);
}

void WeaponsFactorySystem::addRampedBuildingShell(
    int buildingIndex, float x0, float x1, float z0, float z1, int floors,
    const std::vector<RampSlab>& bldRamps, const RoomSpec& rooms,
    float doorSouthX, float doorNorthX, float doorWestZ,
    Color wallCol, Color trimCol, Color floorCol, Color accentGlow,
    LightingSystem* lighting, float highwayGapHalfZ) {
    const float wallT = 2.0f;
    const float totalH = static_cast<float>(floors) * kFloorHeight;
    const float doorHalf = kDoorWidth * 0.5f;
    const float inX0 = x0 + wallT;
    const float inX1 = x1 - wallT;
    const float inZ0 = z0 + wallT;
    const float inZ1 = z1 - wallT;
    const float midX = (x0 + x1) * 0.5f;
    const float midZ = (z0 + z1) * 0.5f;

    // Detailed industrial ground floor pad (saw-cut concrete slabs, bolted
    // diamond-tread plates, slotted drainage grates, oil stains) + safety aisle
    // hazard markings and steel grating runners along the main assembly hall.
    addDecorBox(Vector3{midX, 0.06f, midZ},
                Vector3{(x1 - x0) - 0.8f, 0.08f, (z1 - z0) - 0.8f},
                floorCol, SurfaceKind::IndustrialFloor);
    {
        const float hallMidX = (rooms.annexX1 + inX1) * 0.5f;
        const float hallHalfW = (inX1 - rooms.annexX1) * 0.5f;
        const float aisleLen = (inZ1 - inZ0) - 8.0f;
        if (aisleLen > 12.0f && hallHalfW > 8.0f) {
            // Twin faded-yellow industrial safety aisle guide strips
            for (const float side : {-1.0f, 1.0f}) {
                const float lx = hallMidX + side * std::min(hallHalfW - 3.5f, 11.5f);
                addDecorBox(Vector3{lx, 0.115f, midZ},
                            Vector3{0.34f, 0.025f, aisleLen},
                            kFadedHazard, SurfaceKind::Metal);
            }
            // Bolted dark-steel floor trench drain strip running down the aisle
            addDecorBox(Vector3{hallMidX, 0.112f, midZ},
                        Vector3{1.4f, 0.022f, aisleLen * 0.88f},
                        kFrameSteel, SurfaceKind::Metal);
        }
    }

    // Helper: subdivide a wall span along X into detailed ~16u architectural bays
    // per floor, skipping the ground-floor doorway opening if present.
    const auto emitWallBaysX = [&](float zA, float zB, float outSign, float doorX) {
        const float span = x1 - x0;
        const int bays = std::max(3, static_cast<int>(std::lround(span / 17.0f)));
        const float step = span / static_cast<float>(bays);
        for (int f = 0; f < floors; ++f) {
            const float y0 = static_cast<float>(f) * kFloorHeight;
            const float y1 = y0 + kFloorHeight;
            const bool navF = (f == 0);
            const bool hasDoor = (f == 0) && (doorX > x0 + 5.0f && doorX < x1 - 5.0f);
            if (hasDoor) {
                // Split left & right of doorway into detailed bays, plus lintel header
                const float dL = doorX - doorHalf;
                const float dR = doorX + doorHalf;
                const auto emitRun = [&](float rx0, float rx1, int seedOff) {
                    const float rSpan = rx1 - rx0;
                    if (rSpan < 1.0f) return;
                    const int nb = std::max(1, static_cast<int>(std::lround(rSpan / 16.0f)));
                    const float bs = rSpan / static_cast<float>(nb);
                    for (int b = 0; b < nb; ++b) {
                        const float bx0 = rx0 + static_cast<float>(b) * bs;
                        const float bx1 = (b + 1 == nb) ? rx1 : (bx0 + bs);
                        const bool win = ((b + seedOff) % 2 == 0) && (bx1 - bx0 >= 9.5f);
                        addDetailedExteriorBay(bx0, bx1, y0, y1, zA, zB, true, outSign,
                                               win, wallCol, trimCol, accentGlow, navF);
                    }
                };
                emitRun(x0, dL, 0);
                emitRun(dR, x1, 1);
                const int pHdr = addDestructibleSolid(
                    Vector3{dL, kDoorHeight, zA}, Vector3{dR, y1, zB},
                    trimCol, SurfaceKind::Metal, PieceType::DoorFrame,
                    kBuildingWallHealth * 0.7f, false, false, true);
                const float faceZ = outSign > 0.0f ? (zB + 0.14f) : (zA - 0.14f);
                addDecorBox(Vector3{doorX, kDoorHeight + 0.5f, faceZ},
                            Vector3{kDoorWidth + 2.2f, 0.85f, 0.28f},
                            kFadedHazard, SurfaceKind::Metal, false, 1.0f,
                            0, 0, 0, 1.0f, pHdr);
                addDecorBox(Vector3{doorX, kDoorHeight + 1.25f, faceZ + outSign * 2.1f},
                            Vector3{kDoorWidth + 3.8f, 0.9f, 4.2f}, kDarkRust,
                            SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 0.72f, pHdr);
            } else {
                for (int b = 0; b < bays; ++b) {
                    const float bx0 = x0 + static_cast<float>(b) * step;
                    const float bx1 = (b + 1 == bays) ? x1 : (bx0 + step);
                    const bool win = ((b + f) % 2 == 0) || (f >= 1);
                    addDetailedExteriorBay(bx0, bx1, y0, y1, zA, zB, true, outSign,
                                           win, wallCol, trimCol, accentGlow, navF);
                }
            }
        }
    };

    const auto emitWallBaysZ = [&](float xA, float xB, float outSign, float doorZ) {
        const float zStart = z0 + wallT;
        const float zEnd = z1 - wallT;
        const float span = zEnd - zStart;
        const int bays = std::max(3, static_cast<int>(std::lround(span / 17.0f)));
        const float step = span / static_cast<float>(bays);
        const bool hasHwyGap = highwayGapHalfZ > 0.5f &&
                               (-highwayGapHalfZ > zStart + 2.0f) &&
                               (highwayGapHalfZ < zEnd - 2.0f);
        for (int f = 0; f < floors; ++f) {
            const float y0 = static_cast<float>(f) * kFloorHeight;
            const float y1 = y0 + kFloorHeight;
            const bool navF = (f == 0);
            const auto emitRun = [&](float rz0, float rz1, int seedOff) {
                const float rSpan = rz1 - rz0;
                if (rSpan < 1.0f) return;
                const int nb = std::max(1, static_cast<int>(std::lround(rSpan / 16.0f)));
                const float bs = rSpan / static_cast<float>(nb);
                for (int b = 0; b < nb; ++b) {
                    const float bz0 = rz0 + static_cast<float>(b) * bs;
                    const float bz1 = (b + 1 == nb) ? rz1 : (bz0 + bs);
                    const bool win = ((b + seedOff) % 2 == 0) && (bz1 - bz0 >= 9.5f);
                    addDetailedExteriorBay(xA, xB, y0, y1, bz0, bz1, false, outSign,
                                           win, wallCol, trimCol, accentGlow, navF);
                }
            };
            if (hasHwyGap && f <= 1) {
                // Wide framed viaduct portal opening through Floors 0 & 1 so the
                // East raised highway slices cleanly through the building!
                emitRun(zStart, -highwayGapHalfZ, f);
                emitRun(highwayGapHalfZ, zEnd, f + 2);
                const float faceX = outSign > 0.0f ? (xB + 0.16f) : (xA - 0.16f);
                if (f == 1) {
                    const int pHdr = addDestructibleSolid(
                        Vector3{xA, y1 - 1.8f, -highwayGapHalfZ},
                        Vector3{xB, y1, highwayGapHalfZ},
                        trimCol, SurfaceKind::Metal, PieceType::DoorFrame,
                        kBuildingWallHealth, false, false, true);
                    addDecorBox(Vector3{faceX, y1 - 0.9f, 0.0f},
                                Vector3{0.34f, 0.95f, highwayGapHalfZ * 2.0f + 2.4f},
                                kFadedHazard, SurfaceKind::Metal, false, 1.0f,
                                0, 0, 0, 1.0f, pHdr);
                    for (const float pz : {-highwayGapHalfZ - 0.6f, highwayGapHalfZ + 0.6f}) {
                        addDecorPrism(Vector3{(xA + xB) * 0.5f, kFloorHeight, pz},
                                      Vector3{3.0f, kFloorHeight * 2.0f, 1.8f},
                                      kDarkRust, SurfaceKind::Metal, 0.96f, 0.0f, pHdr);
                    }
                }
                continue;
            }
            const bool hasDoor = (f == 0) && (doorZ > zStart + 5.0f && doorZ < zEnd - 5.0f);
            if (hasDoor) {
                const float dL = doorZ - doorHalf;
                const float dR = doorZ + doorHalf;
                emitRun(zStart, dL, 0);
                emitRun(dR, zEnd, 1);
                const int pHdr = addDestructibleSolid(
                    Vector3{xA, kDoorHeight, dL}, Vector3{xB, y1, dR},
                    trimCol, SurfaceKind::Metal, PieceType::DoorFrame,
                    kBuildingWallHealth * 0.7f, false, false, true);
                const float faceX = outSign > 0.0f ? (xB + 0.14f) : (xA - 0.14f);
                addDecorBox(Vector3{faceX, kDoorHeight + 0.5f, doorZ},
                            Vector3{0.28f, 0.85f, kDoorWidth + 2.2f},
                            kFadedHazard, SurfaceKind::Metal, false, 1.0f,
                            0, 0, 0, 1.0f, pHdr);
                addDecorBox(Vector3{faceX + outSign * 2.1f, kDoorHeight + 1.25f, doorZ},
                            Vector3{4.2f, 0.9f, kDoorWidth + 3.8f}, kDarkRust,
                            SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 0.72f, pHdr);
                for (const float bz : {doorZ - doorHalf - 1.2f, doorZ + doorHalf + 1.2f}) {
                    addDecorPrism(Vector3{faceX + outSign * 1.6f, 0.95f, bz},
                                  Vector3{0.68f, 1.9f, 0.68f}, kFadedHazard,
                                  SurfaceKind::Metal, 0.85f, 0.0f, pHdr);
                }
            } else {
                for (int b = 0; b < bays; ++b) {
                    const float bz0 = zStart + static_cast<float>(b) * step;
                    const float bz1 = (b + 1 == bays) ? zEnd : (bz0 + step);
                    const bool win = ((b + f) % 2 == 0) || (f >= 1);
                    addDetailedExteriorBay(xA, xB, y0, y1, bz0, bz1, false, outSign,
                                           win, wallCol, trimCol, accentGlow, navF);
                }
            }
        }
    };

    // --- 1. Detailed Destructible Exterior Perimeter Walls (all 4 sides) ---
    emitWallBaysX(z0, z0 + wallT, -1.0f, doorSouthX);
    emitWallBaysX(z1 - wallT, z1, +1.0f, doorNorthX);
    emitWallBaysZ(x0, x0 + wallT, -1.0f, -999.0f);
    emitWallBaysZ(x1 - wallT, x1, +1.0f, doorWestZ);

    // Rounded 8-sided industrial corner drums + plinths + capitals + vertical drainpipes
    for (const float cxCorner : {x0, x1}) {
        for (const float czCorner : {z0, z1}) {
            addDecorPrism(Vector3{cxCorner, totalH * 0.5f, czCorner},
                          Vector3{3.8f, totalH + 1.0f, 3.8f}, trimCol,
                          SurfaceKind::FacadeTrim, 1.0f);
            addDecorPrism(Vector3{cxCorner, 1.6f, czCorner},
                          Vector3{4.9f, 3.2f, 4.9f}, kDarkRust,
                          SurfaceKind::Metal, 0.80f);
            addDecorPrism(Vector3{cxCorner, totalH + 0.6f, czCorner},
                          Vector3{4.4f, 1.4f, 4.4f}, kDarkRust,
                          SurfaceKind::Metal, 0.72f);
        }
    }
    // Exterior vertical industrial exhaust/drain pipes running up facades
    for (float px = x0 + 18.0f; px <= x1 - 18.0f; px += 28.0f) {
        addDecorPrism(Vector3{px, totalH * 0.5f, z0 - 0.55f},
                      Vector3{0.62f, totalH - 1.0f, 0.62f}, kWeatheredSteel,
                      SurfaceKind::Metal, 1.0f);
        addDecorPrism(Vector3{px, totalH * 0.5f, z1 + 0.55f},
                      Vector3{0.62f, totalH - 1.0f, 0.62f}, kWeatheredSteel,
                      SurfaceKind::Metal, 1.0f);
    }

    // Bullnose rounded horizontal floor belt courses & cantilevered roof cornices
    for (int level = 1; level <= floors; ++level) {
        const float by = static_cast<float>(level) * kFloorHeight;
        const float thick = (level == floors) ? 1.15f : 0.78f;
        addDecorHorizCyl(Vector3{midX, by, z0 - 0.35f},
                         Vector3{x1 - x0 + 0.8f, thick, thick}, trimCol,
                         SurfaceKind::FacadeTrim, 0.0f);
        addDecorHorizCyl(Vector3{midX, by, z1 + 0.35f},
                         Vector3{x1 - x0 + 0.8f, thick, thick}, trimCol,
                         SurfaceKind::FacadeTrim, 0.0f);
        addDecorHorizCyl(Vector3{x0 - 0.35f, by, midZ},
                         Vector3{z1 - z0 + 0.8f, thick, thick}, trimCol,
                         SurfaceKind::FacadeTrim, PI * 0.5f);
        addDecorHorizCyl(Vector3{x1 + 0.35f, by, midZ},
                         Vector3{z1 - z0 + 0.8f, thick, thick}, trimCol,
                         SurfaceKind::FacadeTrim, PI * 0.5f);
    }

    // --- 2. Extra Interior Rooms: 2 on Ground Floor (Floor 0) + 1 on 2nd Floor (Floor 1) ---
    {
        const float partT = 1.6f;
        const float partX = rooms.annexX1;
        const bool clipPartForHwy = highwayGapHalfZ > 0.5f &&
                                    rooms.splitZ < -highwayGapHalfZ &&
                                    inZ1 > highwayGapHalfZ;
        // Ground Floor: separating East annex from Main Hall with 2 wide doorways
        addPartitionWallZ(partX, partT, inZ0, rooms.splitZ, 0.0f, kFloorHeight - kSlabThickness,
                          rooms.doorRoom0Z, kDoorWidth, wallCol, trimCol, true);
        if (clipPartForHwy) {
            // Keep the raised highway corridor z in [-highwayGapHalfZ, +highwayGapHalfZ]
            // completely unobstructed through the annex partition wall!
            if (-highwayGapHalfZ - rooms.splitZ > 2.0f) {
                addPartitionWallZ(partX, partT, rooms.splitZ, -highwayGapHalfZ,
                                  0.0f, kFloorHeight - kSlabThickness,
                                  -999.0f, 0.0f, wallCol, trimCol, true);
            }
            if (inZ1 - highwayGapHalfZ > 2.0f) {
                addPartitionWallZ(partX, partT, highwayGapHalfZ, inZ1,
                                  0.0f, kFloorHeight - kSlabThickness,
                                  rooms.doorRoom1Z, kDoorWidth, wallCol, trimCol, true);
            }
        } else {
            addPartitionWallZ(partX, partT, rooms.splitZ, inZ1, 0.0f, kFloorHeight - kSlabThickness,
                              rooms.doorRoom1Z, kDoorWidth, wallCol, trimCol, true);
        }
        // Divider wall splitting the East annex into 2 separate ground-floor rooms
        addPartitionWallX(rooms.splitZ, partT, inX0, partX - partT * 0.5f,
                          0.0f, kFloorHeight - kSlabThickness,
                          /*doorX=*/-999.0f, 0.0f, wallCol, trimCol, true);

        // Furnish & light Ground-Floor Extra Room A (Tooling & Fabrication Lab)
        const float rmMidX = (inX0 + partX) * 0.5f;
        const float rmAMidZ = (inZ0 + rooms.splitZ) * 0.5f;
        const float rmBMidZ = clipPartForHwy
                                  ? (highwayGapHalfZ + inZ1) * 0.5f
                                  : (rooms.splitZ + inZ1) * 0.5f;
        const float rmW = (partX - partT * 0.5f) - inX0;

        // Shared annex-room industrial detailing helper (floor grates, doorway hazard mat,
        // overhead ceiling cross-beams, light fixture shroud, and wall pipe runs).
        const auto detailAnnexRoom = [&](float zA, float zB, float floorY, float ceilY,
                                         float doorZ, Color roomAccent) {
            const float rLen = zB - zA;
            if (rLen < 12.0f || rmW < 8.0f) return;
            const float rzMid = (zA + zB) * 0.5f;
            // Recessed steel perimeter floor trim & doorway threshold hazard mat
            addDecorBox(Vector3{rmMidX, floorY + 0.09f, rzMid},
                        Vector3{rmW - 3.6f, 0.025f, rLen - 4.0f},
                        kFrameSteel, SurfaceKind::IndustrialFloor);
            if (doorZ > zA + 2.0f && doorZ < zB - 2.0f) {
                addDecorBox(Vector3{partX - partT * 0.5f - 1.4f, floorY + 0.11f, doorZ},
                            Vector3{2.2f, 0.025f, kDoorWidth - 0.8f},
                            kFadedHazard, SurfaceKind::Metal);
            }
            // Overhead structural ceiling beams + recessed industrial lamp fixture shroud
            for (const float frac : {0.25f, 0.50f, 0.75f}) {
                const float bz = zA + rLen * frac;
                addDecorBox(Vector3{rmMidX, ceilY - 0.32f, bz},
                            Vector3{rmW - 0.8f, 0.52f, 0.62f},
                            kFrameSteel, SurfaceKind::Metal);
            }
            addDecorBox(Vector3{rmMidX, ceilY - 0.14f, rzMid},
                        Vector3{7.4f, 0.24f, 1.35f},
                        kFrameSteel, SurfaceKind::Metal);
            addDecorBox(Vector3{rmMidX, ceilY - 0.28f, rzMid},
                        Vector3{6.5f, 0.18f, 0.82f},
                        kLampAmber, SurfaceKind::Default, true, 1.45f);
            // Overhead wall coolant pipe along East interior wall
            addDecorHorizCyl(Vector3{inX0 + 0.55f, ceilY - 1.8f, rzMid},
                             Vector3{rLen - 3.0f, 0.42f, 0.42f},
                             kRustMetal, SurfaceKind::Metal, PI * 0.5f);
            // Wall-mounted electrical breaker cabinet & telemetry strip near doorway jamb
            const float cabZ = (doorZ + kDoorWidth * 0.5f + 3.2f < zB - 2.2f)
                                   ? (doorZ + kDoorWidth * 0.5f + 2.4f)
                                   : (zA + 3.0f);
            addDecorBox(Vector3{partX - partT * 0.5f - 0.55f, floorY + 4.4f, cabZ},
                        Vector3{0.85f, 3.2f, 2.2f}, kFrameSteel, SurfaceKind::Metal);
            addDecorBox(Vector3{partX - partT * 0.5f - 1.02f, floorY + 5.1f, cabZ},
                        Vector3{0.12f, 0.75f, 1.5f}, roomAccent, SurfaceKind::Default, true, 1.35f);
        };

        detailAnnexRoom(inZ0, rooms.splitZ, 0.0f, kFloorHeight - kSlabThickness,
                        rooms.doorRoom0Z, accentGlow);
        const int benchA = addDestructibleSolid(
            Vector3{inX0 + 1.2f, 0.0f, rmAMidZ - 5.0f},
            Vector3{inX0 + 6.4f, 2.4f, rmAMidZ + 5.0f},
            kWeatheredSteel, SurfaceKind::Metal, PieceType::Container, kEquipPieceHealth, true);
        // Multi-tier fabrication workbench: overhead light hood, tool gantry posts, & telemetry screen
        addDecorBox(Vector3{inX0 + 3.8f, 3.3f, rmAMidZ}, Vector3{2.4f, 1.4f, 6.2f},
                    accentGlow, SurfaceKind::Default, true, 1.35f, 0, 0, 0, 1.0f, benchA);
        for (const float pz : {-4.4f, 4.4f}) {
            addDecorBox(Vector3{inX0 + 2.0f, 4.6f, rmAMidZ + pz},
                        Vector3{0.45f, 4.8f, 0.45f}, kFrameSteel, SurfaceKind::Metal,
                        false, 1.0f, 0, 0, 0, 1.0f, benchA);
        }
        addDecorBox(Vector3{inX0 + 3.4f, 6.8f, rmAMidZ}, Vector3{3.6f, 0.55f, 9.6f},
                    kDarkRust, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, benchA);
        // Corner steel parts locker tucked against South partition wall (clear of crate & patrol)
        addDecorBox(Vector3{inX0 + 3.2f, 3.2f, inZ0 + 1.4f},
                    Vector3{4.6f, 6.4f, 2.2f}, kFrameSteel, SurfaceKind::Metal);
        addDecorBox(Vector3{inX0 + 3.2f, 5.4f, inZ0 + 2.58f},
                    Vector3{3.4f, 0.28f, 0.14f}, kFadedHazard, SurfaceKind::Default, true, 1.25f);

        // Furnish & light Ground-Floor Extra Room B (Quality Control & Ordnance Storage)
        const float rmBZ0 = clipPartForHwy ? highwayGapHalfZ : rooms.splitZ;
        detailAnnexRoom(rmBZ0, inZ1, 0.0f, kFloorHeight - kSlabThickness,
                        rooms.doorRoom1Z, kTestCyan);
        const float benchBHalfZ = clipPartForHwy ? 3.8f : 5.5f;
        const int benchB = addDestructibleSolid(
            Vector3{inX0 + 1.2f, 0.0f, rmBMidZ - benchBHalfZ},
            Vector3{inX0 + 6.4f, 2.8f, rmBMidZ + benchBHalfZ},
            kDarkRust, SurfaceKind::Metal, PieceType::Container, kEquipPieceHealth, true);
        addDecorBox(Vector3{inX0 + 3.8f, 3.6f, rmBMidZ}, Vector3{2.2f, 1.2f, benchBHalfZ * 1.25f},
                    kTestCyan, SurfaceKind::Default, true, 1.35f, 0, 0, 0, 1.0f, benchB);
        // Wall-mounted 3-shelf ordnance parts rack tucked against North wall (clear of crates!)
        addDecorBox(Vector3{rmMidX, 3.6f, inZ1 - 1.3f}, Vector3{9.2f, 7.2f, 1.8f},
                    kFrameSteel, SurfaceKind::Metal);
        for (const float sy : {1.8f, 4.0f, 6.2f}) {
            addDecorBox(Vector3{rmMidX, sy, inZ1 - 1.5f}, Vector3{8.6f, 0.24f, 1.6f},
                        kFadedHazard, SurfaceKind::Metal);
            addDecorBox(Vector3{rmMidX - 2.2f, sy + 0.65f, inZ1 - 1.4f},
                        Vector3{2.8f, 1.0f, 1.2f}, kWeatheredSteel, SurfaceKind::Metal);
            addDecorBox(Vector3{rmMidX + 2.2f, sy + 0.65f, inZ1 - 1.4f},
                        Vector3{2.6f, 1.0f, 1.2f}, kRustMetal, SurfaceKind::Metal);
        }

        // 2nd Floor (Floor 1): 1 Extra Room in the East annex (Foreman Control & Telemetry Office)
        const float f1Bot = kFloorHeight;
        const float f1Top = kFloorHeight * 2.0f - kSlabThickness;
        addPartitionWallZ(partX, partT, rooms.floor1Z0, rooms.floor1Z1, f1Bot, f1Top,
                          rooms.doorFloor1Z, kDoorWidth, wallCol, trimCol, false);
        if (rooms.floor1Z0 > inZ0 + 2.0f) {
            addPartitionWallX(rooms.floor1Z0, partT, inX0, partX, f1Bot, f1Top,
                              -999.0f, 0.0f, wallCol, trimCol, false);
        }
        if (rooms.floor1Z1 < inZ1 - 2.0f) {
            addPartitionWallX(rooms.floor1Z1, partT, inX0, partX, f1Bot, f1Top,
                              -999.0f, 0.0f, wallCol, trimCol, false);
        }
        const float rm1MidZ = (rooms.floor1Z0 + rooms.floor1Z1) * 0.5f;
        detailAnnexRoom(rooms.floor1Z0, rooms.floor1Z1, f1Bot, f1Top,
                        rooms.doorFloor1Z, accentGlow);
        const int console1 = addDestructibleSolid(
            Vector3{inX0 + 1.4f, f1Bot, rm1MidZ - 6.5f},
            Vector3{inX0 + 6.8f, f1Bot + 2.8f, rm1MidZ + 6.5f},
            kWeatheredSteel, SurfaceKind::Metal, PieceType::Container, kEquipPieceHealth, false);
        // 3-panel angled supervisory monitor bank + overhead cable conduit + corner server racks
        for (int m = -1; m <= 1; ++m) {
            const float mz = rm1MidZ + static_cast<float>(m) * 4.0f;
            addDecorBox(Vector3{inX0 + 3.4f, f1Bot + 4.3f, mz},
                        Vector3{0.55f, 2.3f, 3.4f}, kFrameSteel, SurfaceKind::Metal,
                        false, 1.0f, 0, 0, 0.14f, 1.0f, console1);
            addDecorBox(Vector3{inX0 + 3.74f, f1Bot + 4.3f, mz},
                        Vector3{0.14f, 1.75f, 2.8f},
                        (m == 0) ? accentGlow : kTestCyan,
                        SurfaceKind::Default, true, 1.45f, 0, 0, 0.14f, 1.0f, console1);
        }
        addDecorBox(Vector3{inX0 + 5.2f, f1Bot + 2.95f, rm1MidZ},
                    Vector3{2.4f, 0.28f, 11.4f}, kFrameSteel, SurfaceKind::Metal,
                    false, 1.0f, 0, 0, -0.35f, 1.0f, console1);
        for (const float sz : {rooms.floor1Z0 + 2.6f, rooms.floor1Z1 - 2.6f}) {
            addDecorBox(Vector3{inX0 + 2.4f, f1Bot + 4.2f, sz},
                        Vector3{2.6f, 8.4f, 3.2f}, kFrameSteel, SurfaceKind::Metal);
            addDecorBox(Vector3{inX0 + 3.76f, f1Bot + 5.8f, sz},
                        Vector3{0.14f, 3.6f, 1.8f}, kTestCyan, SurfaceKind::Default, true, 1.3f);
        }

        if (lighting != nullptr) {
            const int lid0 = lighting->registerPointLight(
                Vector3{rmMidX, kFloorHeight - 2.4f, rmAMidZ},
                Vector3{1.0f, 0.78f, 0.48f}, 2.1f, 36.0f, false, 0, true);
            if (lid0 >= 0) lightIds_.push_back(lid0);
            const int lidB = lighting->registerPointLight(
                Vector3{rmMidX, kFloorHeight - 2.4f, rmBMidZ},
                Vector3{0.88f, 0.92f, 1.0f}, 2.0f, 36.0f, false, 0, true);
            if (lidB >= 0) lightIds_.push_back(lidB);
            const int lid1 = lighting->registerPointLight(
                Vector3{rmMidX, f1Bot + kFloorHeight - 2.4f, rm1MidZ},
                Vector3{0.82f, 0.92f, 1.0f}, 2.1f, 38.0f, false, 0, true);
            if (lid1 >= 0) lightIds_.push_back(lid1);
        }
    }

    // --- 3. Register & render wide 9.0u unobstructed interior ramps with steel stringers ---
    for (const RampSlab& r : bldRamps) {
        ramps_.push_back(r);
        const float zMin = std::min(r.zStart, r.zEnd);
        const float zMax = std::max(r.zStart, r.zEnd);
        const float dz = r.zEnd - r.zStart;
        const float rise = r.yEnd - r.yStart;
        const float len = std::sqrt(dz * dz + rise * rise);
        const float pitch = -std::atan2(rise, dz);
        const float thick = 0.75f;
        const Vector3 mid{(r.xMin + r.xMax) * 0.5f,
                          (r.yStart + r.yEnd) * 0.5f - thick * 0.5f,
                          (zMin + zMax) * 0.5f};
        addDecorBox(mid, Vector3{r.xMax - r.xMin, thick, len}, kRampConcrete,
                    SurfaceKind::IndustrialFloor, false, 1.0f, 0.0f, pitch);
        for (const float ex : {r.xMin + 0.3f, r.xMax - 0.3f}) {
            // Heavy steel side stringer curb + illuminated amber safety rail strip
            addDecorBox(Vector3{ex, mid.y + 0.15f, mid.z},
                        Vector3{0.42f, thick + 0.45f, len},
                        kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0.0f, pitch);
            addDecorBox(Vector3{ex, mid.y + thick * 0.58f, mid.z},
                        Vector3{0.22f, 0.14f, len * 0.96f},
                        kFadedHazard, SurfaceKind::Default, true, 1.2f, 0.0f, pitch);
        }
    }

    // --- 4. Destructible upper floor slabs with exact stairwell cutouts ---
    for (int level = 1; level < floors; ++level) {
        const float yTop = static_cast<float>(level) * kFloorHeight;
        const float yBot = yTop - kSlabThickness;
        const RampSlab& incoming = bldRamps[static_cast<size_t>(level - 1)];
        const float cutX0 = incoming.xMin;
        const float cutX1 = incoming.xMax;
        const float cutZ0 = std::min(incoming.zStart, incoming.zEnd);
        const float cutZ1 = std::max(incoming.zStart, incoming.zEnd);

        const auto emitSlab = [&](float sx0, float sx1, float sz0, float sz1) {
            if (sx1 <= sx0 + 0.2f || sz1 <= sz0 + 0.2f) return;
            if (level == 1 && highwayGapHalfZ > 0.5f &&
                sz0 < highwayGapHalfZ && sz1 > -highwayGapHalfZ) {
                // Split Floor-1 slab cleanly around the elevated highway tunnel atrium!
                if (sz0 < -highwayGapHalfZ - 0.2f) {
                    addDestructibleSolid(Vector3{sx0, yBot, sz0},
                                         Vector3{sx1, yTop, -highwayGapHalfZ},
                                         floorCol, SurfaceKind::IndustrialFloor, PieceType::FloorPanel,
                                         kSlabPieceHealth, false, true, true);
                }
                if (sz1 > highwayGapHalfZ + 0.2f) {
                    addDestructibleSolid(Vector3{sx0, yBot, highwayGapHalfZ},
                                         Vector3{sx1, yTop, sz1},
                                         floorCol, SurfaceKind::IndustrialFloor, PieceType::FloorPanel,
                                         kSlabPieceHealth, false, true, true);
                }
                return;
            }
            addDestructibleSolid(Vector3{sx0, yBot, sz0}, Vector3{sx1, yTop, sz1},
                                 floorCol, SurfaceKind::IndustrialFloor, PieceType::FloorPanel,
                                 kSlabPieceHealth, false, true, true);
        };

        emitSlab(inX0, cutX0, inZ0, inZ1);
        emitSlab(cutX1, inX1, inZ0, inZ1);
        emitSlab(cutX0, cutX1, inZ0, cutZ0);
        emitSlab(cutX0, cutX1, cutZ1, inZ1);

        // Shortened inner-edge safety railing (stops 1.2u clear of top landing so
        // robots turning off the ramp never snag on the rail end!).
        const float hallMidX = (rooms.annexX1 + inX1) * 0.5f;
        const float railX = (cutX0 < hallMidX) ? (cutX1 + 0.45f) : (cutX0 - 0.45f);
        const float rZ0 = cutZ0 + (incoming.zEnd < incoming.zStart ? 1.4f : 0.2f);
        const float rZ1 = cutZ1 - (incoming.zEnd > incoming.zStart ? 1.4f : 0.2f);
        if (rZ1 > rZ0 + 1.0f) {
            addDestructibleSolid(Vector3{railX - 0.22f, yTop, rZ0},
                                 Vector3{railX + 0.22f, yTop + 1.5f, rZ1},
                                 kFadedHazard, SurfaceKind::Metal, PieceType::HighwayRail,
                                 40.0f, false, false, false);
        }

        // Overhead steel ceiling I-beams, galvanized HVAC ventilation ducts,
        // recessed industrial light shrouds & upper-floor safety aisle lines!
        const float hallSpanX = (inX1 - rooms.annexX1) - 1.2f;
        for (float bz = inZ0 + 14.0f; bz <= inZ1 - 14.0f; bz += 18.0f) {
            if (level == 1 && highwayGapHalfZ > 0.5f && std::fabs(bz) < highwayGapHalfZ + 2.5f) {
                continue;
            }
            addDecorBox(Vector3{hallMidX, yBot - 0.34f, bz},
                        Vector3{hallSpanX, 0.60f, 0.76f},
                        kFrameSteel, SurfaceKind::Metal);
        }
        // Longitudinal ceiling HVAC duct & dual recessed ceiling light fixtures per floor
        if (!(level == 1 && highwayGapHalfZ > 0.5f)) {
            addDecorBox(Vector3{inX1 - 3.6f, yBot - 0.95f, midZ},
                        Vector3{1.9f, 1.1f, (inZ1 - inZ0) - 14.0f},
                        kWeatheredSteel, SurfaceKind::Metal);
            for (const float fz : {inZ0 + (inZ1 - inZ0) * 0.30f, inZ0 + (inZ1 - inZ0) * 0.70f}) {
                addDecorBox(Vector3{hallMidX, yBot - 0.14f, fz},
                            Vector3{hallSpanX * 0.44f, 0.22f, 1.35f},
                            kFrameSteel, SurfaceKind::Metal);
                addDecorBox(Vector3{hallMidX, yBot - 0.28f, fz},
                            Vector3{hallSpanX * 0.40f, 0.18f, 0.80f},
                            kLampAmber, SurfaceKind::Default, true, 1.4f);
            }
            // Upper-floor yellow safety walkway edge strips
            addDecorBox(Vector3{hallMidX - std::min(hallSpanX * 0.32f, 10.5f), yTop + 0.03f, midZ},
                        Vector3{0.28f, 0.02f, (inZ1 - inZ0) - 16.0f},
                        kFadedHazard, SurfaceKind::Metal);
        } else {
            // Rocket Foundry Floor 1 split around highway tunnel: lights on South & North wings
            for (const float fz : {inZ0 + 26.0f, inZ0 + 58.0f, inZ1 - 12.0f}) {
                addDecorBox(Vector3{hallMidX, yBot - 0.14f, fz},
                            Vector3{hallSpanX * 0.42f, 0.22f, 1.35f},
                            kFrameSteel, SurfaceKind::Metal);
                addDecorBox(Vector3{hallMidX, yBot - 0.28f, fz},
                            Vector3{hallSpanX * 0.38f, 0.18f, 0.80f},
                            kLampAmber, SurfaceKind::Default, true, 1.4f);
            }
        }
    }

    // --- 5. Destructible weathered corrugated roof + HVAC units & cylindrical vents ---
    const float roofZGap0 = midZ - 6.0f;
    const float roofZGap1 = midZ + 6.0f;
    const int pRoofS = addDestructibleSolid(
        Vector3{x0, totalH - 1.0f, z0}, Vector3{x1, totalH, roofZGap0},
        kDarkRust, SurfaceKind::Metal, PieceType::FloorPanel, kSlabPieceHealth, false, true, true);
    const int pRoofN = addDestructibleSolid(
        Vector3{x0, totalH - 1.0f, roofZGap1}, Vector3{x1, totalH, z1},
        kDarkRust, SurfaceKind::Metal, PieceType::FloorPanel, kSlabPieceHealth, false, true, true);
    for (float tx = x0 + 8.0f; tx <= x1 - 8.0f; tx += 12.0f) {
        addDecorBox(Vector3{tx, totalH - 0.4f, midZ},
                    Vector3{0.75f, 0.9f, (roofZGap1 - roofZGap0) + 1.0f},
                    kRustMetal, SurfaceKind::Metal);
    }
    // Rooftop HVAC chiller housings with louvered vents + cylindrical exhaust fans
    for (float vx = x0 + 14.0f; vx <= x1 - 14.0f; vx += 22.0f) {
        addDecorPrism(Vector3{vx, totalH + 1.5f, z0 + 6.5f},
                      Vector3{2.6f, 3.0f, 2.6f}, kWeatheredSteel,
                      SurfaceKind::Metal, 0.72f, 0.0f, pRoofS);
        addDecorBox(Vector3{vx, totalH + 1.6f, z1 - 7.5f},
                    Vector3{5.4f, 3.2f, 3.8f}, kWeatheredSteel,
                    SurfaceKind::FacadeTrim, false, 1.0f, 0, 0, 0, 0.92f, pRoofN);
        addDecorBox(Vector3{vx, totalH + 1.8f, z1 - 5.5f},
                    Vector3{4.4f, 2.0f, 0.25f}, kDarkRust,
                    SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pRoofN);
    }

    // Interior main-hall warm-amber industrial point lights on each floor.
    const float hallMidX = (rooms.annexX1 + inX1) * 0.5f;
    if (lighting != nullptr) {
        for (int f = 0; f < floors; ++f) {
            const float ly = static_cast<float>(f) * kFloorHeight + kFloorHeight - 2.2f;
            const int lid = lighting->registerPointLight(
                Vector3{hallMidX, ly, midZ}, Vector3{1.0f, 0.78f, 0.46f},
                2.5f, 52.0f, /*flickers=*/((f + buildingIndex) % 2 == 1),
                static_cast<uint32_t>(0x33A0u + buildingIndex * 131 + f * 37), true);
            if (lid >= 0) lightIds_.push_back(lid);
        }
    }
}

void WeaponsFactorySystem::buildHandgunPlant(LightingSystem* lighting) {
    // Building 0 (Smallest): Expanded Handgun Assembly Plant
    // Footprint: 76u x 86u (6,536 u^2), 2 stories (26u high), 1 wide ramp,
    // 2 extra ground-floor rooms + 1 extra 2nd-floor room!
    const float x0 = -294.0f, x1 = -218.0f;
    const float z0 = -132.0f, z1 = -46.0f;
    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "HANDGUN PLANT",
        Color{110, 210, 245, 225}, 2, 2, 1});

    RoomSpec rooms{};
    rooms.annexX0 = x0 + 2.0f;
    rooms.annexX1 = -270.0f;
    rooms.splitZ = -89.0f;
    rooms.doorRoom0Z = -110.0f;
    rooms.doorRoom1Z = -67.0f;
    rooms.floor1Z0 = z0 + 2.0f;
    rooms.floor1Z1 = -76.0f;
    rooms.doorFloor1Z = -104.0f;

    std::vector<RampSlab> bRamps;
    // Ramp 0: 9.0u wide, climbs North from -116 to -80 (y: 0 -> 13), unobstructed landing [-80..-48]!
    bRamps.push_back(RampSlab{0, -266.0f, -257.0f, -116.0f, -80.0f, 0.0f, kFloorHeight});

    addRampedBuildingShell(0, x0, x1, z0, z1, 2, bRamps, rooms,
                           /*doorSouthX=*/-999.0f, /*doorNorthX=*/-244.0f,
                           /*doorWestZ=*/-89.0f,
                           kWornConcrete, kRustMetal, kGrimeFloor, kTestCyan, lighting);

    // Ground floor: central CNC pistol assembly conveyor bench in Main Hall
    const int pConv = addDestructibleSolid(
        Vector3{-248.0f, 0.0f, -108.0f}, Vector3{-240.0f, 2.2f, -72.0f},
        kWeatheredSteel, SurfaceKind::Metal, PieceType::Container, kEquipPieceHealth, true);
    addDecorBox(Vector3{-244.0f, 2.35f, -90.0f}, Vector3{5.8f, 0.25f, 34.0f},
                kDarkRust, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pConv);
    // Conveyor side guide rails & end-of-line CNC operator terminal kiosk
    for (const float rx : {-247.3f, -240.7f}) {
        addDecorBox(Vector3{rx, 2.55f, -90.0f}, Vector3{0.35f, 0.55f, 35.0f},
                    kFadedHazard, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pConv);
    }
    addDecorBox(Vector3{-244.0f, 3.6f, -73.0f}, Vector3{4.6f, 2.6f, 1.4f},
                kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pConv);
    addDecorBox(Vector3{-244.0f, 3.9f, -72.22f}, Vector3{3.6f, 1.4f, 0.16f},
                kTestCyan, SurfaceKind::Default, true, 1.5f, 0, 0, 0, 1.0f, pConv);
    // 3 overhead robotic micro-welding gantry arches straddling the pistol conveyor!
    for (const float gz : {-102.0f, -90.0f, -78.0f}) {
        for (const float gx : {-247.6f, -240.4f}) {
            addDecorBox(Vector3{gx, 5.2f, gz}, Vector3{0.75f, 6.4f, 0.85f},
                        kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pConv);
        }
        addDecorBox(Vector3{-244.0f, 8.2f, gz}, Vector3{8.2f, 0.85f, 1.15f},
                    kRustMetal, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pConv);
        addDecorBox(Vector3{-244.0f, 6.5f, gz}, Vector3{0.65f, 2.5f, 0.65f},
                    kWeatheredSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pConv);
        addDecorBox(Vector3{-244.0f, 5.1f, gz}, Vector3{0.48f, 0.42f, 0.48f},
                    kTestCyan, SurfaceKind::Default, true, 1.65f, 0, 0, 0, 1.0f, pConv);
    }
    for (int p = 0; p < 5; ++p) {
        const float pz = -103.0f + static_cast<float>(p) * 6.5f;
        addDecorBox(Vector3{-244.0f, 3.05f, pz - 0.8f}, Vector3{0.75f, 1.3f, 0.85f},
                    kDarkRust, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.18f, 0.0f, 1.0f, pConv);
        addDecorBox(Vector3{-244.0f, 3.75f, pz + 0.4f}, Vector3{0.85f, 0.85f, 3.2f},
                    kWeatheredSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pConv);
        addDecorBox(Vector3{-244.0f, 3.85f, pz + 1.0f}, Vector3{0.92f, 0.22f, 2.1f},
                    kTestCyan, SurfaceKind::Default, true, 1.4f, 0, 0, 0, 1.0f, pConv);
    }
    addDecorBox(Vector3{-244.0f, 8.9f, -90.0f}, Vector3{1.4f, 0.9f, 34.0f},
                kRustMetal, SurfaceKind::Metal);

    // Floor 1 (y = 13.0): Handgun ballistic test range bench with armored target hood
    // & twin laser-chronograph sensor arches!
    const float f1 = kFloorHeight;
    const int pBench1 = addDestructibleSolid(
        Vector3{-248.0f, f1, -104.0f}, Vector3{-240.0f, f1 + 2.4f, -78.0f},
        kWeatheredSteel, SurfaceKind::Metal, PieceType::Container, kEquipPieceHealth, false);
    addDecorBox(Vector3{-244.0f, f1 + 4.4f, -102.6f}, Vector3{6.4f, 4.2f, 2.4f},
                kDarkRust, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 0.90f, pBench1);
    addDecorBox(Vector3{-244.0f, f1 + 4.2f, -101.3f}, Vector3{4.6f, 2.4f, 0.35f},
                kTestCyan, SurfaceKind::Default, true, 1.5f, 0, 0, 0, 1.0f, pBench1);
    for (const float cz : {-94.0f, -84.0f}) {
        addDecorBox(Vector3{-244.0f, f1 + 5.2f, cz}, Vector3{5.8f, 0.55f, 0.65f},
                    kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pBench1);
        for (const float cx : {-246.8f, -241.2f}) {
            addDecorBox(Vector3{cx, f1 + 3.8f, cz}, Vector3{0.45f, 2.8f, 0.55f},
                        kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pBench1);
        }
        addDecorBox(Vector3{-244.0f, f1 + 4.85f, cz}, Vector3{4.2f, 0.16f, 0.16f},
                    kTestCyan, SurfaceKind::Default, true, 1.4f, 0, 0, 0, 1.0f, pBench1);
    }

    // Exterior pistol silhouette emblem mounted on dark riveted steel signboard backing!
    addDecorBox(Vector3{x1 + 0.24f, 18.2f, -89.0f}, Vector3{0.28f, 7.6f, 16.4f},
                kFrameSteel, SurfaceKind::FacadeTrim);
    addDecorBox(Vector3{x1 + 0.45f, 19.2f, -89.0f}, Vector3{0.45f, 2.4f, 12.0f},
                kWeatheredSteel, SurfaceKind::Metal);
    addDecorBox(Vector3{x1 + 0.45f, 16.5f, -92.5f}, Vector3{0.45f, 3.6f, 3.2f},
                kDarkRust, SurfaceKind::Metal);
    addDecorBox(Vector3{x1 + 0.72f, 19.3f, -88.0f}, Vector3{0.25f, 0.55f, 9.0f},
                kTestCyan, SurfaceKind::Default, true, 1.7f);
}

void WeaponsFactorySystem::buildRifleArsenal(LightingSystem* lighting) {
    // Building 1 (Medium): Expanded Rifle Manufacturing Arsenal
    // Footprint: 86u x 106u (9,116 u^2), 3 stories (39u high), 2 wide ramps,
    // 2 extra ground-floor rooms + 1 extra 2nd-floor room!
    const float x0 = -302.0f, x1 = -216.0f;
    const float z0 = +26.0f,  z1 = +132.0f;
    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "RIFLE ARSENAL",
        Color{118, 232, 178, 225}, 3, 2, 1});

    RoomSpec rooms{};
    rooms.annexX0 = x0 + 2.0f;
    rooms.annexX1 = -274.0f;
    rooms.splitZ = +79.0f;
    rooms.doorRoom0Z = +52.0f;
    rooms.doorRoom1Z = +106.0f;
    rooms.floor1Z0 = +50.0f;
    rooms.floor1Z1 = z1 - 2.0f;
    rooms.doorFloor1Z = +92.0f;

    std::vector<RampSlab> bRamps;
    // Ramp 0: Ground -> Floor 1 (9.0u wide, climbs North +44 -> +80)
    bRamps.push_back(RampSlab{1, -270.0f, -261.0f, 44.0f, 80.0f, 0.0f, kFloorHeight});
    // Ramp 1: Floor 1 -> Floor 2 (9.0u wide, climbs South +108 -> +72, switchback!)
    bRamps.push_back(RampSlab{1, -229.0f, -220.0f, 108.0f, 72.0f, kFloorHeight, kFloorHeight * 2.0f});

    addRampedBuildingShell(1, x0, x1, z0, z1, 3, bRamps, rooms,
                           /*doorSouthX=*/-245.0f, /*doorNorthX=*/-999.0f,
                           /*doorWestZ=*/79.0f,
                           kWornConcrete, kWeatheredSteel, kGrimeFloor, kTestCyan, lighting);

    // Ground floor: long-barrel boring lathe bench with headstocks, overhead hoist rail & coolant tanks
    const int pLathe = addDestructibleSolid(
        Vector3{-250.0f, 0.0f, 52.0f}, Vector3{-241.0f, 2.4f, 104.0f},
        kWeatheredSteel, SurfaceKind::Metal, PieceType::Container, kEquipPieceHealth, true);
    for (const float lx : {-249.4f, -241.6f}) {
        addDecorBox(Vector3{lx, 2.65f, 78.0f}, Vector3{0.45f, 0.55f, 51.0f},
                    kFadedHazard, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pLathe);
    }
    // Overhead barrel-hoist monorail beam + pulley carriage spanning above the lathe
    addDecorBox(Vector3{-245.5f, 9.4f, 78.0f}, Vector3{1.3f, 0.95f, 50.0f},
                kRustMetal, SurfaceKind::Metal);
    addDecorBox(Vector3{-245.5f, 8.3f, 76.0f}, Vector3{2.4f, 1.3f, 3.2f},
                kFrameSteel, SurfaceKind::Metal);
    for (int r = 0; r < 3; ++r) {
        const float rz = 60.0f + static_cast<float>(r) * 16.0f;
        // Heavy spindle headstock + tailstock clamp + overhead coolant hood
        addDecorBox(Vector3{-245.5f, 3.8f, rz - 4.8f}, Vector3{4.6f, 3.0f, 2.2f},
                    kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pLathe);
        addDecorBox(Vector3{-245.5f, 3.3f, rz - 2.6f}, Vector3{1.1f, 1.5f, 3.4f},
                    kDarkRust, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pLathe);
        addDecorBox(Vector3{-245.5f, 3.6f, rz + 2.2f}, Vector3{0.75f, 0.9f, 7.6f},
                    kWeatheredSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pLathe);
        addDecorBox(Vector3{-245.5f, 4.45f, rz - 1.2f}, Vector3{0.65f, 0.65f, 2.6f},
                    kRustMetal, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pLathe);
        addDecorBox(Vector3{-245.5f, 3.65f, rz + 2.5f}, Vector3{0.84f, 0.25f, 6.2f},
                    kTestCyan, SurfaceKind::Default, true, 1.6f, 0, 0, 0, 1.0f, pLathe);
    }

    // Floor 1 (y = 13.0): Plasma-coil barrel calibration rig with copper busbars & capacitor banks
    const float f1 = kFloorHeight;
    const int pCal = addDestructibleSolid(
        Vector3{-250.0f, f1, 58.0f}, Vector3{-241.0f, f1 + 2.6f, 94.0f},
        kDarkRust, SurfaceKind::Metal, PieceType::Container, kEquipPieceHealth, false);
    for (const float bx : {-248.2f, -242.8f}) {
        addDecorHorizCyl(Vector3{bx, f1 + 5.6f, 76.0f}, Vector3{30.0f, 0.45f, 0.45f},
                         kRustMetal, SurfaceKind::Metal, PI * 0.5f, pCal);
    }
    for (const float cz : {64.0f, 76.0f, 88.0f}) {
        addDecorBox(Vector3{-245.5f, f1 + 4.4f, cz}, Vector3{5.0f, 3.6f, 0.9f},
                    kWeatheredSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pCal);
        addDecorBox(Vector3{-245.5f, f1 + 4.4f, cz}, Vector3{3.2f, 1.8f, 1.05f},
                    kTestCyan, SurfaceKind::Default, true, 1.5f, 0, 0, 0, 1.0f, pCal);
    }
    addDecorBox(Vector3{-245.5f, f1 + 4.2f, 93.0f}, Vector3{6.4f, 3.2f, 1.8f},
                kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pCal);
    addDecorBox(Vector3{-245.5f, f1 + 4.5f, 93.96f}, Vector3{4.2f, 1.4f, 0.16f},
                kLampAmber, SurfaceKind::Default, true, 1.45f, 0, 0, 0, 1.0f, pCal);

    // Floor 2 (y = 26.0): Multi-tier upper rifle storage racks with racked glowing rifle barrels
    const float f2 = kFloorHeight * 2.0f;
    const int pRack = addDestructibleSolid(
        Vector3{-250.0f, f2, 62.0f}, Vector3{-241.0f, f2 + 3.2f, 92.0f},
        kWeatheredSteel, SurfaceKind::Metal, PieceType::Container, kEquipPieceHealth, false);
    for (const float ry : {f2 + 4.6f, f2 + 6.4f}) {
        addDecorBox(Vector3{-245.5f, ry, 77.0f}, Vector3{6.2f, 0.35f, 27.0f},
                    kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pRack);
        for (const float rx : {-247.4f, -243.6f}) {
            addDecorBox(Vector3{rx, ry + 0.52f, 77.0f}, Vector3{0.55f, 0.55f, 23.0f},
                        kTestCyan, SurfaceKind::Default, true, 1.25f, 0, 0, 0, 1.0f, pRack);
        }
    }
    for (const float pz : {64.0f, 77.0f, 90.0f}) {
        for (const float px : {-248.6f, -242.4f}) {
            addDecorBox(Vector3{px, f2 + 5.2f, pz}, Vector3{0.55f, 4.4f, 0.55f},
                        kFadedHazard, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pRack);
        }
    }

    // Exterior giant rifle relief sign mounted on riveted steel backing plate!
    addDecorBox(Vector3{x1 + 0.24f, 27.6f, 79.0f}, Vector3{0.28f, 6.8f, 32.0f},
                kFrameSteel, SurfaceKind::FacadeTrim);
    addDecorBox(Vector3{x1 + 0.45f, 28.0f, 79.0f}, Vector3{0.45f, 2.2f, 28.0f},
                kWeatheredSteel, SurfaceKind::Metal);
    addDecorBox(Vector3{x1 + 0.45f, 26.0f, 70.0f}, Vector3{0.45f, 3.2f, 6.2f},
                kDarkRust, SurfaceKind::Metal);
    addDecorBox(Vector3{x1 + 0.72f, 28.2f, 82.0f}, Vector3{0.25f, 0.55f, 19.0f},
                kTestCyan, SurfaceKind::Default, true, 1.8f);
}

void WeaponsFactorySystem::buildRocketFoundry(LightingSystem* lighting) {
    // Building 2 (Largest): Expanded Shoulder-Mounted Rocket Foundry
    // Footprint: 98u x 166u (16,268 u^2), 3 towering stories (39u + 3 smokestacks to 56u),
    // 2 wide ramps, 2 extra ground-floor rooms + 1 extra 2nd-floor room!
    const float x0 = -412.0f, x1 = -314.0f;
    const float z0 = -132.0f, z1 = +34.0f;
    footprints_.push_back(FacilityFootprint{
        Vector2{x0, z0}, Vector2{x1, z1}, "ROCKET FOUNDRY",
        Color{245, 146, 72, 225}, 3, 2, 1});

    RoomSpec rooms{};
    rooms.annexX0 = x0 + 2.0f;
    rooms.annexX1 = -380.0f;
    rooms.splitZ = -49.0f;
    rooms.doorRoom0Z = -90.0f;
    rooms.doorRoom1Z = +21.0f;
    rooms.floor1Z0 = -96.0f;
    rooms.floor1Z1 = -24.0f;
    rooms.doorFloor1Z = -58.0f;

    std::vector<RampSlab> bRamps;
    // Ramp 0: Ground -> Floor 1 (9.0u wide, climbs North -98 -> -62)
    bRamps.push_back(RampSlab{2, -376.0f, -367.0f, -98.0f, -62.0f, 0.0f, kFloorHeight});
    // Ramp 1: Floor 1 -> Floor 2 (9.0u wide, climbs South -16 -> -52, switchback!)
    bRamps.push_back(RampSlab{2, -327.0f, -318.0f, -16.0f, -52.0f, kFloorHeight, kFloorHeight * 2.0f});

    // Cut a 22.4u-wide x 24.2u-tall framed highway tunnel straight through the
    // Rocket Foundry (z in [-11.2, +11.2]) so the East raised highway slices cleanly through!
    addRampedBuildingShell(2, x0, x1, z0, z1, 3, bRamps, rooms,
                           /*doorSouthX=*/-999.0f, /*doorNorthX=*/-347.0f,
                           /*doorWestZ=*/-24.0f,
                           kCrackedConcrete, kRustMetal, kGrimeFloor, kRocketOrange,
                           lighting, /*highwayGapHalfZ=*/11.2f);

    // Ground floor: Heavy ordnance conveyor, warhead assembly cradles & overhead bridge crane!
    const int pOrd = addDestructibleSolid(
        Vector3{-355.0f, 0.0f, -96.0f}, Vector3{-341.0f, 2.8f, -24.0f},
        kDarkRust, SurfaceKind::Metal, PieceType::Container, kEquipPieceHealth * 1.3f, true);
    for (const float ox : {-354.5f, -341.5f}) {
        addDecorBox(Vector3{ox, 3.05f, -60.0f}, Vector3{0.55f, 0.65f, 71.0f},
                    kFadedHazard, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pOrd);
    }
    for (int m = 0; m < 5; ++m) {
        const float mz = -88.0f + static_cast<float>(m) * 14.0f;
        addDecorBox(Vector3{-348.0f, 4.4f, mz}, Vector3{3.6f, 3.2f, 7.2f},
                    kWeatheredSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pOrd);
        addDecorBox(Vector3{-348.0f, 4.4f, mz + 4.3f}, Vector3{2.4f, 2.2f, 1.8f},
                    kRocketOrange, SurfaceKind::Default, true, 1.55f, 0, 0, 0, 1.0f, pOrd);
        addDecorBox(Vector3{-348.0f, 4.4f, mz - 1.5f}, Vector3{3.8f, 3.4f, 1.1f},
                    kFadedHazard, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pOrd);
        // Twin flanking hydraulic warhead clamping jaws on every second cradle
        if (m % 2 == 0) {
            for (const float side : {-1.0f, 1.0f}) {
                addDecorBox(Vector3{-348.0f + side * 4.4f, 4.6f, mz},
                            Vector3{1.1f, 3.6f, 1.4f}, kFrameSteel, SurfaceKind::Metal,
                            false, 1.0f, 0, 0, side * 0.25f, 1.0f, pOrd);
            }
        }
    }
    // Overhead heavy yellow bridge-crane girder + central hoist winch carriage
    addDecorBox(Vector3{-348.0f, 10.6f, -60.0f}, Vector3{44.0f, 1.4f, 3.2f},
                kFadedHazard, SurfaceKind::Metal);
    addDecorBox(Vector3{-348.0f, 9.3f, -60.0f}, Vector3{5.4f, 1.8f, 4.4f},
                kFrameSteel, SurfaceKind::Metal);
    addDecorBox(Vector3{-348.0f, 8.2f, -60.0f}, Vector3{3.4f, 0.30f, 2.6f},
                kRocketOrange, SurfaceKind::Default, true, 1.4f);

    // Floor 1 (y = 13.0): Cylindrical propellant mixing vats, overhead pipe manifolds & exhaust hoods
    const float f1 = kFloorHeight;
    const int pVats = addDestructibleSolid(
        Vector3{-355.0f, f1, -88.0f}, Vector3{-341.0f, f1 + 4.2f, -34.0f},
        kRustMetal, SurfaceKind::Metal, PieceType::Container, kEquipPieceHealth, false);
    addDecorHorizCyl(Vector3{-348.0f, f1 + 9.4f, -61.0f}, Vector3{42.0f, 1.1f, 1.1f},
                     kFrameSteel, SurfaceKind::Metal, PI * 0.5f, pVats);
    for (const float vz : {-78.0f, -61.0f, -44.0f}) {
        addDecorPrism(Vector3{-348.0f, f1 + 6.4f, vz}, Vector3{5.2f, 4.8f, 5.2f},
                      kWeatheredSteel, SurfaceKind::FacadeTrim, 0.88f, 0.0f, pVats);
        addDecorBox(Vector3{-348.0f, f1 + 5.8f, vz}, Vector3{5.0f, 0.7f, 5.0f},
                    kFurnaceRed, SurfaceKind::Default, true, 1.6f, 0, 0, 0, 1.0f, pVats);
        // Overhead conical exhaust riser venting propellant fumes into ceiling manifold
        addDecorPrism(Vector3{-348.0f, f1 + 10.6f, vz}, Vector3{3.2f, 3.4f, 3.2f},
                      kDarkRust, SurfaceKind::Metal, 0.65f, 0.0f, pVats);
    }

    // Floor 2 (y = 26.0): 3 angled 4-tube rocket pod staging cradles & guidance test tower
    const float f2 = kFloorHeight * 2.0f;
    const int pStage = addDestructibleSolid(
        Vector3{-355.0f, f2, -84.0f}, Vector3{-341.0f, f2 + 3.0f, -36.0f},
        kWeatheredSteel, SurfaceKind::Metal, PieceType::Container, kEquipPieceHealth, false);
    for (const float pz : {-76.0f, -60.0f, -44.0f}) {
        addDecorBox(Vector3{-348.0f, f2 + 4.8f, pz}, Vector3{5.2f, 3.4f, 7.6f},
                    kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0.0f, -0.18f, 0.0f, 1.0f, pStage);
        addDecorBox(Vector3{-348.0f, f2 + 5.3f, pz + 3.9f}, Vector3{4.2f, 2.4f, 0.35f},
                    kRocketOrange, SurfaceKind::Default, true, 1.55f, 0.0f, -0.18f, 0.0f, 1.0f, pStage);
    }
    addDecorBox(Vector3{-348.0f, f2 + 5.4f, -82.0f}, Vector3{6.4f, 4.8f, 2.2f},
                kDarkRust, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, pStage);
    addDecorBox(Vector3{-348.0f, f2 + 6.0f, -80.82f}, Vector3{4.6f, 2.2f, 0.16f},
                kTestCyan, SurfaceKind::Default, true, 1.45f, 0, 0, 0, 1.0f, pStage);

    // 3 towering 8-sided tapered foundry smokestacks atop the roof (y = 56u)
    const float totalH = 3.0f * kFloorHeight;
    for (int s = 0; s < 3; ++s) {
        const float sz = -96.0f + static_cast<float>(s) * 44.0f;
        addDecorPrism(Vector3{x0 + 12.0f, totalH + 8.5f, sz}, Vector3{6.6f, 17.0f, 6.6f},
                      kDarkRust, SurfaceKind::Metal, 0.76f);
        addDecorPrism(Vector3{x0 + 12.0f, totalH + 13.8f, sz}, Vector3{6.4f, 1.4f, 6.4f},
                      kFadedHazard, SurfaceKind::FacadeTrim, 1.0f);
        addDecorPrism(Vector3{x0 + 12.0f, totalH + 17.2f, sz}, Vector3{5.6f, 0.9f, 5.6f},
                      kWeatheredSteel, SurfaceKind::Metal, 1.08f);
        addDecorBox(Vector3{x0 + 12.0f, totalH + 17.7f, sz}, Vector3{3.6f, 0.7f, 3.6f},
                    kFurnaceRed, SurfaceKind::Default, true, 1.85f);
    }

    // Exterior giant 4-cell rocket-pod relief sign mounted on riveted steel backing!
    addDecorBox(Vector3{x1 + 0.24f, 28.0f, -47.0f}, Vector3{0.28f, 8.6f, 29.0f},
                kFrameSteel, SurfaceKind::FacadeTrim);
    addDecorBox(Vector3{x1 + 0.45f, 28.0f, -49.0f}, Vector3{0.55f, 5.2f, 22.0f},
                kWeatheredSteel, SurfaceKind::FacadeTrim);
    addDecorBox(Vector3{x1 + 0.70f, 28.0f, -36.5f}, Vector3{0.45f, 3.8f, 4.8f},
                kRocketOrange, SurfaceKind::Default, true, 1.85f);
}

void WeaponsFactorySystem::buildExteriorYardDetails(LightingSystem* /*lighting*/) {
    // Northwest exterior propellant silo yard (x in [-410, -322], z in [+56, +132]):
    // 3 destructible 8-sided cylindrical domed propellant silos + ladders + catwalk + feed pipes
    for (int i = 0; i < 3; ++i) {
        const float sx = -396.0f + static_cast<float>(i) * 24.0f;
        const int sid = addDestructibleSolid(
            Vector3{sx - 4.8f, 0.0f, 82.0f}, Vector3{sx + 4.8f, 18.0f, 91.6f},
            kRustMetal, SurfaceKind::FacadeTrim, PieceType::Container, 85.0f, true);
        addDecorPrism(Vector3{sx, 9.0f, 86.8f}, Vector3{11.4f, 18.0f, 11.4f},
                      kRustMetal, SurfaceKind::FacadeTrim, 0.98f, 0.0f, sid);
        addDecorPrism(Vector3{sx, 14.2f, 86.8f}, Vector3{12.0f, 1.2f, 12.0f},
                      kFadedHazard, SurfaceKind::Metal, 1.0f, 0.0f, sid);
        addDecorPrism(Vector3{sx, 19.6f, 86.8f}, Vector3{10.8f, 3.4f, 10.8f},
                      kDarkRust, SurfaceKind::Metal, 0.34f, 0.0f, sid);
        // Vertical exterior inspection ladder & top pressure-relief vent cap
        addDecorBox(Vector3{sx, 9.2f, 92.65f}, Vector3{0.95f, 17.6f, 0.32f},
                    kFrameSteel, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, sid);
        addDecorPrism(Vector3{sx, 21.8f, 86.8f}, Vector3{2.4f, 1.6f, 2.4f},
                      kWeatheredSteel, SurfaceKind::Metal, 0.80f, 0.0f, sid);
    }
    addDecorBox(Vector3{-372.0f, 18.2f, 86.8f}, Vector3{52.0f, 0.6f, 2.4f},
                kWeatheredSteel, SurfaceKind::Metal);
    addDecorBox(Vector3{-372.0f, 19.5f, 88.0f}, Vector3{52.0f, 0.24f, 0.24f},
                kFadedHazard, SurfaceKind::Metal);
    addDecorBox(Vector3{-372.0f, 19.5f, 85.6f}, Vector3{52.0f, 0.24f, 0.24f},
                kFadedHazard, SurfaceKind::Metal);
    addDecorHorizCyl(Vector3{-372.0f, 13.5f, 60.0f}, Vector3{52.0f, 2.4f, 2.4f},
                     kDarkRust, SurfaceKind::Metal, PI * 0.5f);
    for (const float pz : {46.0f, 60.0f, 74.0f}) {
        addDecorPrism(Vector3{-372.0f, 6.75f, pz}, Vector3{1.1f, 13.5f, 1.1f},
                      kWeatheredSteel, SurfaceKind::Metal, 0.85f);
    }

    // Destructible weathered weapon-crate stacks with steel pallets & amber banding straps.
    const int stA = addDestructibleSolid(
        Vector3{-310.0f, 0.0f, -124.0f}, Vector3{-300.0f, 3.6f, -110.0f},
        kRustMetal, SurfaceKind::Metal, PieceType::Container, 45.0f, true);
    addDecorBox(Vector3{-305.0f, 1.8f, -117.0f}, Vector3{10.4f, 0.35f, 14.4f},
                kFadedHazard, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, stA);
    const int stB = addDestructibleSolid(
        Vector3{-310.0f, 0.0f, 108.0f}, Vector3{-302.0f, 3.4f, 124.0f},
        kWeatheredSteel, SurfaceKind::Metal, PieceType::Container, 45.0f, true);
    addDecorBox(Vector3{-306.0f, 1.7f, 116.0f}, Vector3{8.4f, 0.35f, 16.4f},
                kFadedHazard, SurfaceKind::Metal, false, 1.0f, 0, 0, 0, 1.0f, stB);
}

void WeaponsFactorySystem::buildPatrolRoutes() {
    patrols_.clear();

    // --- Building 0: Expanded Handgun Plant (2 Small + 1 Medium) ---
    // Visits Main Hall, Ground Extra Rooms A & B, climbs Ramp 0, visits Floor 1 + Extra Room!
    const std::vector<Vector3> handgunLoop = {
        Vector3{-230.0f, 0.0f, -56.0f},
        Vector3{-230.0f, 0.0f, -122.0f},
        Vector3{-261.5f, 0.0f, -122.0f},          // Ramp 0 foot
        Vector3{-261.5f, kFloorHeight, -62.0f},   // Past Ramp 0 top onto Floor 1
        Vector3{-230.0f, kFloorHeight, -62.0f},
        Vector3{-230.0f, kFloorHeight, -118.0f},
        Vector3{-254.0f, kFloorHeight, -104.0f},  // Approach Floor 1 extra room door
        Vector3{-280.0f, kFloorHeight, -104.0f},  // Inside Floor 1 extra room!
        Vector3{-254.0f, kFloorHeight, -104.0f},
        Vector3{-261.5f, kFloorHeight, -62.0f},   // Down Ramp 0
        Vector3{-261.5f, 0.0f, -122.0f},
    };
    patrols_.push_back(PatrolAssignment{0, RobotClass::Standard,
                                        Vector3{-230.0f, 0.0f, -56.0f}, handgunLoop});
    patrols_.push_back(PatrolAssignment{0, RobotClass::Standard,
                                        Vector3{-230.0f, 0.0f, -122.0f},
                                        {Vector3{-256.0f, 0.0f, -110.0f},
                                         Vector3{-280.0f, 0.0f, -110.0f},  // Ground Room A
                                         Vector3{-256.0f, 0.0f, -110.0f},
                                         Vector3{-230.0f, 0.0f, -67.0f},
                                         Vector3{-280.0f, 0.0f, -67.0f},   // Ground Room B
                                         Vector3{-230.0f, 0.0f, -67.0f},
                                         Vector3{-230.0f, 0.0f, -122.0f}}});
    patrols_.push_back(PatrolAssignment{0, RobotClass::Heavy,
                                        Vector3{-261.5f, 0.0f, -122.0f},
                                        {handgunLoop[3], handgunLoop[4], handgunLoop[5],
                                         handgunLoop[6], handgunLoop[7], handgunLoop[8],
                                         handgunLoop[9], handgunLoop[10], handgunLoop[1],
                                         handgunLoop[0]}});

    // --- Building 1: Expanded Rifle Arsenal (1 Small + 2 Medium) ---
    const std::vector<Vector3> rifleLoop = {
        Vector3{-232.0f, 0.0f, 38.0f},
        Vector3{-232.0f, 0.0f, 120.0f},
        Vector3{-265.5f, 0.0f, 120.0f},
        Vector3{-265.5f, 0.0f, 38.0f},                // Ramp 0 foot
        Vector3{-265.5f, kFloorHeight, 94.0f},        // Past Ramp 0 top onto Floor 1
        Vector3{-286.0f, kFloorHeight, 92.0f},        // Inside Floor 1 extra room!
        Vector3{-260.0f, kFloorHeight, 92.0f},
        Vector3{-224.5f, kFloorHeight, 118.0f},       // Ramp 1 foot (Floor 1)
        Vector3{-224.5f, kFloorHeight * 2.0f, 52.0f}, // Past Ramp 1 top onto Floor 2
        Vector3{-260.0f, kFloorHeight * 2.0f, 52.0f},
        Vector3{-260.0f, kFloorHeight * 2.0f, 116.0f},
        Vector3{-224.5f, kFloorHeight * 2.0f, 52.0f}, // Down Ramp 1
        Vector3{-224.5f, kFloorHeight, 118.0f},
        Vector3{-265.5f, kFloorHeight, 94.0f},        // Down Ramp 0
        Vector3{-265.5f, 0.0f, 38.0f},
    };
    patrols_.push_back(PatrolAssignment{1, RobotClass::Heavy,
                                        Vector3{-232.0f, 0.0f, 38.0f}, rifleLoop});
    patrols_.push_back(PatrolAssignment{1, RobotClass::Standard,
                                        Vector3{-232.0f, 0.0f, 120.0f},
                                        {Vector3{-260.0f, 0.0f, 106.0f},
                                         Vector3{-286.0f, 0.0f, 106.0f},  // Ground Room B
                                         Vector3{-260.0f, 0.0f, 106.0f},
                                         Vector3{-232.0f, 0.0f, 52.0f},
                                         Vector3{-286.0f, 0.0f, 52.0f},   // Ground Room A
                                         Vector3{-232.0f, 0.0f, 52.0f},
                                         Vector3{-232.0f, 0.0f, 120.0f}}});
    patrols_.push_back(PatrolAssignment{1, RobotClass::Heavy,
                                        Vector3{-265.5f, 0.0f, 38.0f},
                                        {rifleLoop[4], rifleLoop[5], rifleLoop[6], rifleLoop[7],
                                         rifleLoop[8], rifleLoop[9], rifleLoop[10], rifleLoop[11],
                                         rifleLoop[12], rifleLoop[13], rifleLoop[14], rifleLoop[0]}});

    // --- Building 2: Expanded Rocket Foundry (2 Small + 1 Medium) ---
    const std::vector<Vector3> rocketLoop = {
        Vector3{-332.0f, 0.0f, 18.0f},
        Vector3{-332.0f, 0.0f, -116.0f},
        Vector3{-371.5f, 0.0f, -116.0f},                // Ramp 0 foot
        Vector3{-371.5f, kFloorHeight, -44.0f},         // Past Ramp 0 top onto Floor 1
        Vector3{-394.0f, kFloorHeight, -30.0f},         // Inside Floor 1 extra room!
        Vector3{-364.0f, kFloorHeight, -30.0f},
        Vector3{-322.5f, kFloorHeight, -6.0f},          // Ramp 1 foot (Floor 1)
        Vector3{-322.5f, kFloorHeight * 2.0f, -72.0f},  // Past Ramp 1 top onto Floor 2
        Vector3{-366.0f, kFloorHeight * 2.0f, -72.0f},
        Vector3{-366.0f, kFloorHeight * 2.0f, 16.0f},
        Vector3{-322.5f, kFloorHeight * 2.0f, -72.0f},  // Down Ramp 1
        Vector3{-322.5f, kFloorHeight, -6.0f},
        Vector3{-371.5f, kFloorHeight, -44.0f},         // Down Ramp 0
        Vector3{-371.5f, 0.0f, -116.0f},
    };
    patrols_.push_back(PatrolAssignment{2, RobotClass::Standard,
                                        Vector3{-332.0f, 0.0f, 18.0f}, rocketLoop});
    patrols_.push_back(PatrolAssignment{2, RobotClass::Heavy,
                                        Vector3{-332.0f, 0.0f, -116.0f},
                                        {Vector3{-364.0f, 0.0f, -90.0f},
                                         Vector3{-394.0f, 0.0f, -90.0f},  // Ground Room A
                                         Vector3{-364.0f, 0.0f, -90.0f},
                                         Vector3{-332.0f, 0.0f, -8.0f},
                                         Vector3{-394.0f, 0.0f, -8.0f},   // Ground Room B
                                         Vector3{-332.0f, 0.0f, -8.0f},
                                         Vector3{-332.0f, 0.0f, -116.0f}}});
    patrols_.push_back(PatrolAssignment{2, RobotClass::Standard,
                                        Vector3{-371.5f, 0.0f, -116.0f},
                                        {rocketLoop[3], rocketLoop[4], rocketLoop[5], rocketLoop[6],
                                         rocketLoop[7], rocketLoop[8], rocketLoop[9], rocketLoop[10],
                                         rocketLoop[11], rocketLoop[12], rocketLoop[13], rocketLoop[0]}});
}

// --- Physics, Multi-Floor Ramp Height, Ceiling, and Raycast Queries ----------

bool WeaponsFactorySystem::inCompoundBoundsXZ(float x, float z, float margin) const {
    if (!spec_.enabled) return false;
    return x >= spec_.center.x - spec_.halfX - margin &&
           x <= spec_.center.x + spec_.halfX + margin &&
           z >= spec_.center.z - spec_.halfZ - margin &&
           z <= spec_.center.z + spec_.halfZ + margin;
}

BuildingPiece* WeaponsFactorySystem::collide(Vector3& pos, float radius,
                                             float bodyTop) const {
    if (!spec_.enabled || !inCompoundBoundsXZ(pos.x, pos.z, radius + 10.0f)) return nullptr;
    BuildingPiece* contacted = nullptr;

    for (const SolidZone& z : solidZones_) {
        if (pos.x + radius < z.bounds.min.x || pos.x - radius > z.bounds.max.x ||
            pos.z + radius < z.bounds.min.z || pos.z - radius > z.bounds.max.z) {
            continue;
        }
        for (size_t i = z.beginIdx; i < z.endIdx; ++i) {
            const SolidBox& b = solids_[i];
            if (!pieceAlive(b.pieceIndex)) continue;
            if (b.max.y <= pos.y + 0.12f) continue;
            if (b.min.y >= pos.y + bodyTop - 0.05f) continue;
            // Walkable floor slabs are stepped onto smoothly via groundHeight()
            // and must NEVER act as an invisible lip at the top of an interior ramp!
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
    return contacted;
}

bool WeaponsFactorySystem::isBlockedXZ(const Vector3& pos, float radius,
                                       float levelY, float bodyTop) const {
    if (!spec_.enabled || !inCompoundBoundsXZ(pos.x, pos.z, radius + 10.0f)) return false;

    for (const SolidZone& z : solidZones_) {
        if (pos.x + radius < z.bounds.min.x || pos.x - radius > z.bounds.max.x ||
            pos.z + radius < z.bounds.min.z || pos.z - radius > z.bounds.max.z) {
            continue;
        }
        for (size_t i = z.beginIdx; i < z.endIdx; ++i) {
            const SolidBox& b = solids_[i];
            if (!pieceAlive(b.pieceIndex)) continue;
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

float WeaponsFactorySystem::groundHeight(const Vector3& pos, float bodyY, float stepUp,
                                         bool* blockedOut) const {
    if (blockedOut != nullptr) *blockedOut = false;
    if (!spec_.enabled || !inCompoundBoundsXZ(pos.x, pos.z, 4.0f)) return 0.0f;

    float best = 0.0f;
    constexpr float kMargin = 0.35f;

    for (const SolidBox& b : solids_) {
        if (!b.walkableTop || !pieceAlive(b.pieceIndex)) continue;
        if (pos.x < b.min.x - kMargin || pos.x > b.max.x + kMargin ||
            pos.z < b.min.z - kMargin || pos.z > b.max.z + kMargin) {
            continue;
        }
        if (b.max.y <= bodyY + stepUp + 0.15f && b.max.y > best) {
            best = b.max.y;
        }
    }

    for (const RampSlab& r : ramps_) {
        const float zMin = std::min(r.zStart, r.zEnd);
        const float zMax = std::max(r.zStart, r.zEnd);
        if (pos.x < r.xMin - kMargin || pos.x > r.xMax + kMargin ||
            pos.z < zMin - kMargin || pos.z > zMax + kMargin) {
            continue;
        }
        const float ry = rampHeightAtZ(r, pos.z);
        if (ry <= bodyY + stepUp + 0.25f) {
            if (ry > best) best = ry;
        } else if (bodyY >= r.yStart - 0.5f && bodyY < ry - stepUp - 0.25f &&
                   ry - bodyY < 3.5f) {
            if (blockedOut != nullptr) *blockedOut = true;
        }
    }
    return best;
}

float WeaponsFactorySystem::ceilingAbove(const Vector3& pos, float fromY) const {
    if (!spec_.enabled || !inCompoundBoundsXZ(pos.x, pos.z, 4.0f)) return 1.0e30f;

    float best = 1.0e30f;
    for (const SolidBox& b : solids_) {
        if (!b.ceilingBlock || !pieceAlive(b.pieceIndex)) continue;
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

bool WeaponsFactorySystem::rayHit(const Ray& ray, float maxDistance,
                                  float& hitDistOut, Vector3* normalOut) const {
    if (!spec_.enabled || maxDistance <= 0.0f) return false;

    const BoundingBox compoundBox{
        Vector3{spec_.center.x - spec_.halfX - 10.0f, -1.0f,
                spec_.center.z - spec_.halfZ - 10.0f},
        Vector3{spec_.center.x + spec_.halfX + 10.0f, 65.0f,
                spec_.center.z + spec_.halfZ + 10.0f},
    };
    if (geom::rayAabb(ray.position, ray.direction, compoundBox, maxDistance) < 0.0f) {
        return false;
    }

    bool hit = false;
    float bestT = maxDistance;
    Vector3 bestNormal{0.0f, 1.0f, 0.0f};

    for (const SolidZone& z : solidZones_) {
        if (geom::rayAabb(ray.position, ray.direction, z.bounds, bestT) < 0.0f) continue;
        for (size_t i = z.beginIdx; i < z.endIdx; ++i) {
            if (!pieceAlive(solids_[i].pieceIndex)) continue;
            const BoundingBox box{solids_[i].min, solids_[i].max};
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
        }
    }

    for (const RampSlab& r : ramps_) {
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

// --- Rendering (Per-Zone Baked Static Mesh Caches with Live Destruction) -----

void WeaponsFactorySystem::bakeZoneCache(int zoneIdx) const {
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
        if (!pieceAlive(vb.parentPieceIndex)) continue;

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
        const int neededVerts = (vb.isPrism || vb.isHorizCyl) ? 64 : LightingSystem::kCubeVertexCount;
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
                    (0.76f + 0.24f * std::clamp(p.y / 3.8f, 0.0f, 1.0f)) *
                    (n.y < -0.5f ? 0.78f : 1.0f);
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

        if (vb.isHorizCyl) {
            const float tileSize = LightingSystem::tileSizeFor(vb.surface);
            const float hx = vb.size.x * 0.5f;
            const float ry = std::max(0.05f, vb.size.y * 0.5f);
            const float rz = std::max(0.05f, vb.size.z * 0.5f);
            const float cosY = std::cos(vb.yaw);
            const float sinY = std::sin(vb.yaw);
            const auto toW = [&](float lx, float ly, float lz) {
                return Vector3{vb.center.x + lx * cosY + lz * sinY,
                               vb.center.y + ly,
                               vb.center.z - lx * sinY + lz * cosY};
            };
            const auto rotN = [&](float nx, float ny, float nz) {
                return Vector3{nx * cosY + nz * sinY, ny, -nx * sinY + nz * cosY};
            };
            const auto pushV = [&](const Vector3& p, const Vector3& n, float u, float v) {
                const float aoMul = (n.y < -0.5f ? 0.78f : 1.0f);
                a.pos.push_back(p.x); a.pos.push_back(p.y); a.pos.push_back(p.z);
                a.nrm.push_back(n.x); a.nrm.push_back(n.y); a.nrm.push_back(n.z);
                a.uv.push_back(u);    a.uv.push_back(v);
                a.col.push_back(static_cast<unsigned char>(std::clamp(tint.r * aoMul, 0.0f, 255.0f)));
                a.col.push_back(static_cast<unsigned char>(std::clamp(tint.g * aoMul, 0.0f, 255.0f)));
                a.col.push_back(static_cast<unsigned char>(std::clamp(tint.b * aoMul, 0.0f, 255.0f)));
                a.col.push_back(tint.a);
                growBounds(p);
            };
            constexpr int kSides = 6;
            Vector3 lP[kSides], rP[kSides], rN[kSides];
            for (int k = 0; k < kSides; ++k) {
                const float ang = (2.0f * PI * static_cast<float>(k)) / static_cast<float>(kSides);
                const float sa = std::sin(ang), ca = std::cos(ang);
                lP[k] = toW(-hx, sa * ry, ca * rz);
                rP[k] = toW(+hx, sa * ry, ca * rz);
                const Vector3 ln = Vector3Normalize(Vector3{0.0f, sa / ry, ca / rz});
                rN[k] = rotN(0.0f, ln.y, ln.z);
            }
            const float uLen = vb.size.x / tileSize;
            for (int k = 0; k < kSides; ++k) {
                const int kn = (k + 1) % kSides;
                const unsigned short base = static_cast<unsigned short>(a.pos.size() / 3);
                pushV(lP[k],  rN[k],  0.0f, static_cast<float>(k) / static_cast<float>(kSides));
                pushV(rP[k],  rN[k],  uLen, static_cast<float>(k) / static_cast<float>(kSides));
                pushV(rP[kn], rN[kn], uLen, static_cast<float>(k + 1) / static_cast<float>(kSides));
                pushV(lP[kn], rN[kn], 0.0f, static_cast<float>(k + 1) / static_cast<float>(kSides));
                a.idx.push_back(base); a.idx.push_back(static_cast<unsigned short>(base + 1));
                a.idx.push_back(static_cast<unsigned short>(base + 2));
                a.idx.push_back(base); a.idx.push_back(static_cast<unsigned short>(base + 2));
                a.idx.push_back(static_cast<unsigned short>(base + 3));
            }
            continue;
        }

        Vector3 vPos[LightingSystem::kCubeVertexCount];
        Vector3 vNrm[LightingSystem::kCubeVertexCount];
        Vector2 vUv[LightingSystem::kCubeVertexCount];
        const bool groundSeated =
            vb.pitch == 0.0f && vb.roll == 0.0f && (vb.center.y - vb.size.y * 0.5f) <= 0.12f;
        const uint8_t mask = groundSeated ? LightingSystem::kFaceNoBottom
                                          : LightingSystem::kFaceAll;
        const int vCount = LightingSystem::writeCubeVerticesMasked(
            vb.center, vb.size, vb.yaw, vb.pitch, vb.roll,
            LightingSystem::tileSizeFor(vb.surface), vb.taper, mask, vPos, vNrm, vUv);

        const unsigned short base = static_cast<unsigned short>(a.pos.size() / 3);
        const float eBoost = vb.emissive ? std::max(1.0f, vb.emissiveScale) : 1.0f;
        const unsigned char outAlpha = vb.emissive ? 0 : tint.a;
        for (int i = 0; i < vCount; ++i) {
            const float aoMul = vb.emissive
                ? eBoost
                : ((0.78f + 0.22f * std::clamp(vPos[i].y / 3.8f, 0.0f, 1.0f)) *
                   (vNrm[i].y < -0.5f ? 0.78f : 1.0f));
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
        if (dp && dp->health > 0.0f && dp->ownerCacheDirty == zc.dirtyFlag.get()) {
            dp->bakedScorch = dp->scorch;
            ++aliveInZone;
        }
    }
    zc.lastAliveCount = aliveInZone;
    if (zc.dirtyFlag) *zc.dirtyFlag = false;
    zc.lastBakeTime = GetTime();
    zc.built = true;
}

void WeaponsFactorySystem::prewarmDrawCaches() const {
    if (!spec_.enabled) return;
    for (int z = 0; z < static_cast<int>(zoneCaches_.size()); ++z) {
        if (!zoneCaches_[static_cast<size_t>(z)].built) {
            bakeZoneCache(z);
        }
    }
}

void WeaponsFactorySystem::draw(const LightingSystem& lighting,
                                const geom::Frustum* frustum,
                                const Vector3& cameraPos, float /*timeSec*/) const {
    if (!spec_.enabled) return;

    const bool shadowPass = lighting.isShadowPass();
    const float cullMax = lighting.activeCullRange(20.0f);
    const float radius = std::hypot(spec_.halfX, spec_.halfZ) + 25.0f;
    if (Vector3Distance(cameraPos, spec_.center) > cullMax + radius) {
        return;
    }
    if (frustum != nullptr && !frustum->intersectsSphere(spec_.center, radius)) {
        return;
    }

    const double now = GetTime();
    const float fogSq = cullMax * cullMax;

    for (int z = 0; z < static_cast<int>(zoneCaches_.size()); ++z) {
        ZoneCache& zc = zoneCaches_[static_cast<size_t>(z)];
        if (!shadowPass && !zc.built) {
            bakeZoneCache(z);
        }
        if (zc.boundsRadius > 0.1f) {
            const Vector3 clamped{
                std::clamp(cameraPos.x, zc.boundsMin.x, zc.boundsMax.x),
                std::clamp(cameraPos.y, zc.boundsMin.y, zc.boundsMax.y),
                std::clamp(cameraPos.z, zc.boundsMin.z, zc.boundsMax.z),
            };
            if (Vector3DistanceSqr(cameraPos, clamped) > fogSq) continue;
            if (frustum != nullptr &&
                !frustum->intersectsSphere(zc.boundsCenter, zc.boundsRadius)) {
                continue;
            }
        }
        const bool dirty = (!shadowPass && zc.dirtyFlag != nullptr && *zc.dirtyFlag);
        if (dirty) {
            // Re-bake quickly (0.15s) when a piece actually died; throttle minor
            // scorch updates to 0.80s so patrolling bots never thrash VRAM!
            int aliveNow = 0;
            for (const auto& dp : destructiblePieces_) {
                if (dp && dp->health > 0.0f && dp->ownerCacheDirty == zc.dirtyFlag.get()) {
                    ++aliveNow;
                }
            }
            const bool structuralChange = (aliveNow != zc.lastAliveCount);
            const double cooldown = structuralChange ? 0.15 : 0.80;
            if (now - zc.lastBakeTime >= cooldown &&
                tryConsumeFrameMeshBakeBudget(/*criticalDestruction=*/structuralChange)) {
                bakeZoneCache(z);
            }
        }
        if (!zc.cache) continue;
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            if (zc.cache->meshes[s].vertexCount > 0) {
                lighting.queueStaticCubeMesh(zc.cache->meshes[s],
                                             static_cast<SurfaceKind>(s));
            }
        }
    }
}
