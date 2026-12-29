#include "world/CentralTowerSystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "math/Geom.hpp"

namespace {
constexpr Color kAlloyWall{86, 94, 108, 255};
constexpr Color kDarkArmor{46, 54, 66, 255};
constexpr Color kTrimSilver{128, 138, 152, 255};
constexpr Color kFloorConcrete{98, 104, 114, 255};
constexpr Color kRampDeck{112, 118, 128, 255};
constexpr Color kNeonCyan{56, 224, 250, 255};
constexpr Color kNeonGold{248, 178, 64, 255};
constexpr Color kNeonMint{62, 232, 178, 255};
constexpr Color kCeilingLight{220, 238, 255, 255};
constexpr Color kHazardYellow{218, 168, 42, 255};

float rampHeightAtX(const CentralTowerSystem::RampSlab& r, float x) {
    const float span = r.xEnd - r.xStart;
    if (std::fabs(span) < 1e-4f) return r.yStart;
    const float t = std::clamp((x - r.xStart) / span, 0.0f, 1.0f);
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

bool rayHitRampX(const CentralTowerSystem::RampSlab& r, const Ray& ray,
                 float maxDist, float& bestT, Vector3& bestNormal) {
    const float xMin = std::min(r.xStart, r.xEnd);
    const float xMax = std::max(r.xStart, r.xEnd);
    const float run = xMax - xMin;
    const float rise = r.yEnd - r.yStart;
    const float dx = r.xEnd - r.xStart;
    const float len = std::sqrt(run * run + rise * rise);
    // Rotation around Z: positive roll tilts +X upward (+Y).
    const float rollZ = std::atan2(rise, dx);
    const float thick = 0.7f;
    const Vector3 mid{(xMin + xMax) * 0.5f,
                      (r.yStart + r.yEnd) * 0.5f - thick * 0.5f,
                      (r.zMin + r.zMax) * 0.5f};

    const float cr = std::cos(-rollZ);
    const float sr = std::sin(-rollZ);
    const Vector3 relO = Vector3Subtract(ray.position, mid);
    const Ray localRay{
        Vector3{relO.x * cr - relO.y * sr, relO.x * sr + relO.y * cr, relO.z},
        Vector3{ray.direction.x * cr - ray.direction.y * sr,
                ray.direction.x * sr + ray.direction.y * cr,
                ray.direction.z},
    };
    const BoundingBox box{
        Vector3{-len * 0.5f, -thick * 0.5f, -(r.zMax - r.zMin) * 0.5f},
        Vector3{len * 0.5f, thick * 0.5f, (r.zMax - r.zMin) * 0.5f},
    };
    const float limit = std::min(maxDist, bestT);
    const float t = geom::rayAabb(localRay.position, localRay.direction, box, limit);
    if (t >= 0.0f && t < limit) {
        bestT = t;
        const Vector3 localPt = Vector3Add(localRay.position, Vector3Scale(localRay.direction, t));
        const Vector3 localN = boxFaceNormalAt(box, localPt);
        const float cri = std::cos(rollZ);
        const float sri = std::sin(rollZ);
        bestNormal = Vector3{
            localN.x * cri - localN.y * sri,
            localN.x * sri + localN.y * cri,
            localN.z,
        };
        return true;
    }
    return false;
}
}  // namespace

CentralTowerSystem::~CentralTowerSystem() {
    staticCache_.reset();
}

void CentralTowerSystem::shutdown(LightingSystem* lighting) {
    if (lighting != nullptr) {
        for (int id : lightIds_) {
            if (id >= 0) lighting->unregisterPointLight(id);
        }
    }
    lightIds_.clear();
    staticCache_.reset();
    solids_.clear();
    solidZones_.clear();
    ramps_.clear();
    staticVisuals_.clear();
    spec_.enabled = false;
}

void CentralTowerSystem::configure(const CentralTowerSpec& spec,
                                   LightingSystem* lighting) {
    shutdown(lighting);
    spec_ = spec;
    if (!spec_.enabled) return;
    buildGeometry(lighting);
}

void CentralTowerSystem::addSolidVisual(const Vector3& minPt, const Vector3& maxPt,
                                        Color color, SurfaceKind surface,
                                        bool blocksNav, bool walkableTop,
                                        bool ceilingBlock) {
    SolidBox sb;
    sb.min = minPt;
    sb.max = maxPt;
    sb.yaw = 0.0f;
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

void CentralTowerSystem::addOrientedSolidVisual(const Vector3& center, const Vector3& size,
                                                float yaw, Color color,
                                                SurfaceKind surface,
                                                bool blocksNav, bool walkableTop,
                                                bool ceilingBlock, float taper) {
    SolidBox sb;
    sb.min = Vector3{center.x - size.x * 0.5f, center.y - size.y * 0.5f, center.z - size.z * 0.5f};
    sb.max = Vector3{center.x + size.x * 0.5f, center.y + size.y * 0.5f, center.z + size.z * 0.5f};
    sb.yaw = yaw;
    sb.blocksNav = blocksNav;
    sb.walkableTop = walkableTop;
    sb.ceilingBlock = ceilingBlock;
    solids_.push_back(sb);

    VisualBox vb;
    vb.center = center;
    vb.size = size;
    vb.yaw = yaw;
    vb.color = color;
    vb.surface = surface;
    vb.taper = taper;
    staticVisuals_.push_back(vb);
}

void CentralTowerSystem::addDecorBox(const Vector3& center, const Vector3& size,
                                     Color color, SurfaceKind surface,
                                     bool emissive, float emissiveScale,
                                     float yaw, float pitch, float roll,
                                     float taper) {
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
    staticVisuals_.push_back(vb);
}

void CentralTowerSystem::addDecorPrism(const Vector3& center, const Vector3& size,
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

void CentralTowerSystem::buildGeometry(LightingSystem* lighting) {
    const float cx = spec_.center.x;
    const float cz = spec_.center.z;
    const float halfX = spec_.halfX;          // 30.0u (60u room width)
    const float roomD = spec_.roomDepth;      // 48.0u (48u room depth -> exact 60x48 original footprint!)
    const float roomHalfZ = roomD * 0.5f;     // 24.0u
    const float x0 = cx - halfX;              // -30
    const float x1 = cx + halfX;              // +30
    // 3 Ground-Floor Rooms (each 60u x 48u):
    //   Room 0-S (South Concourse):      z in [zS0, zC0] = [-72, -24]
    //   Room 0-C (Center Highway Hall):  z in [zC0, zC1] = [-24, +24]
    //   Room 0-N (North Tower Lobby):    z in [zC1, zN1] = [+24, +72]
    const float zS0 = cz - roomHalfZ - roomD; // -72
    const float zC0 = cz - roomHalfZ;         // -24
    const float zC1 = cz + roomHalfZ;         // +24
    const float zN1 = cz + roomHalfZ + roomD; // +72
    const float towerCz = cz + roomD;         // +48 (center of North Ramp Room & Upper Tower)

    const float wallT = 1.6f;
    const float inX0 = x0 + wallT;
    const float inX1 = x1 - wallT;
    const int floors = std::max(2, spec_.floors);  // 6 stories
    const float fh = spec_.floorHeight;            // 13.0u
    const float totalH = fh * static_cast<float>(floors);  // 78.0u
    const float hwyHalfZ = std::max(9.0f, spec_.highwayHalfWidth + 1.0f);  // 10.0u
    const float hwyDeckY = spec_.highwayDeckTop;  // 9.6u

    const auto beginZone = [&]() { return solids_.size(); };
    const auto endZone = [&](size_t startIdx) {
        const size_t endIdx = solids_.size();
        if (endIdx <= startIdx) return;
        const auto boxBounds = [](const SolidBox& sb) {
            if (std::fabs(sb.yaw) < 1e-4f) return BoundingBox{sb.min, sb.max};
            const Vector3 c{(sb.min.x + sb.max.x) * 0.5f, 0.0f, (sb.min.z + sb.max.z) * 0.5f};
            const float hx = (sb.max.x - sb.min.x) * 0.5f;
            const float hz = (sb.max.z - sb.min.z) * 0.5f;
            const float ac = std::fabs(std::cos(sb.yaw));
            const float as = std::fabs(std::sin(sb.yaw));
            const float rx = hx * ac + hz * as;
            const float rz = hx * as + hz * ac;
            return BoundingBox{Vector3{c.x - rx, sb.min.y, c.z - rz},
                               Vector3{c.x + rx, sb.max.y, c.z + rz}};
        };
        BoundingBox b = boxBounds(solids_[startIdx]);
        for (size_t i = startIdx + 1; i < endIdx; ++i) {
            const BoundingBox ib = boxBounds(solids_[i]);
            b.min.x = std::min(b.min.x, ib.min.x);
            b.min.y = std::min(b.min.y, ib.min.y);
            b.min.z = std::min(b.min.z, ib.min.z);
            b.max.x = std::max(b.max.x, ib.max.x);
            b.max.y = std::max(b.max.y, ib.max.y);
            b.max.z = std::max(b.max.z, ib.max.z);
        }
        solidZones_.push_back(SolidZone{b, startIdx, endIdx});
    };

    // Chamfer geometry for sleek angled 45-degree corners on the 60x48 rooms & tower.
    const float cham = 9.0f;
    const float chamX0 = x0 + cham;    // -21
    const float chamX1 = x1 - cham;    // +21
    const float diagLen = std::sqrt(2.0f) * cham;

    // Detailed recessed luminaire fixture (dark housing + endcaps + 3 diffuser cells).
    const auto addDetailedFixture = [&](const Vector3& center, float width, float yaw,
                                        Color glowCol) {
        addDecorBox(center, Vector3{width + 0.45f, 0.36f, 0.28f}, kDarkArmor,
                    SurfaceKind::Metal, false, 1.0f, yaw);
        const float cyw = std::cos(yaw), syw = std::sin(yaw);
        for (const float s : {-1.0f, 1.0f}) {
            const float lx = s * (width * 0.5f + 0.22f);
            addDecorBox(Vector3{center.x + lx * cyw, center.y, center.z - lx * syw},
                        Vector3{0.42f, 0.46f, 0.36f}, kTrimSilver,
                        SurfaceKind::FacadeTrim, false, 1.0f, yaw);
        }
        constexpr int kCells = 3;
        const float stepW = width / static_cast<float>(kCells);
        for (int c = 0; c < kCells; ++c) {
            const float lx = -width * 0.5f + (static_cast<float>(c) + 0.5f) * stepW;
            addDecorBox(Vector3{center.x + lx * cyw + 0.14f * syw,
                                center.y,
                                center.z - lx * syw + 0.14f * cyw},
                        Vector3{stepW * 0.66f, 0.16f, 0.10f}, glowCol,
                        SurfaceKind::Default, true, 1.55f, yaw);
        }
    };

    // Helper: build an exterior X-aligned wall (North or South end of a 60u-wide room)
    // with grand portal, terrace walkout, or open empty window frames.
    const auto addEndWallZ = [&](float wz0, float wz1, float outSign, float yBot, float yTop,
                                 bool navFloor, bool hasGrandPortal, bool hasBalconyGap,
                                 Color accent, bool withFixture) {
        const float wzMid = (wz0 + wz1) * 0.5f;
        const float faceZ = wzMid + outSign * (wallT * 0.5f + 0.25f);
        if (hasGrandPortal) {
            addSolidVisual(Vector3{chamX0, yBot, wz0}, Vector3{cx - 7.0f, yBot + 2.8f, wz1},
                           kAlloyWall, SurfaceKind::Metal, navFloor);
            addSolidVisual(Vector3{chamX0, yTop - 2.2f, wz0}, Vector3{cx - 7.0f, yTop, wz1},
                           kDarkArmor, SurfaceKind::Metal, false, false, true);
            addSolidVisual(Vector3{cx + 7.0f, yBot, wz0}, Vector3{chamX1, yBot + 2.8f, wz1},
                           kAlloyWall, SurfaceKind::Metal, navFloor);
            addSolidVisual(Vector3{cx + 7.0f, yTop - 2.2f, wz0}, Vector3{chamX1, yTop, wz1},
                           kDarkArmor, SurfaceKind::Metal, false, false, true);
            for (const float px : {chamX0, cx - 8.6f, cx + 7.0f, chamX1 - wallT}) {
                addSolidVisual(Vector3{px, yBot, wz0}, Vector3{px + wallT, yTop, wz1},
                               kDarkArmor, SurfaceKind::FacadeTrim, navFloor);
            }
            addSolidVisual(Vector3{cx - 7.0f, yTop - 1.8f, wz0},
                           Vector3{cx + 7.0f, yTop, wz1},
                           kDarkArmor, SurfaceKind::Metal, false, false, true);
            addDetailedFixture(Vector3{cx, yTop - 0.9f, faceZ + outSign * 0.12f},
                               10.0f, outSign > 0.0f ? 0.0f : PI, accent);
        } else {
            if (hasBalconyGap) {
                addSolidVisual(Vector3{chamX0, yBot, wz0}, Vector3{cx - 6.5f, yBot + 2.6f, wz1},
                               kAlloyWall, SurfaceKind::Metal, false);
                addSolidVisual(Vector3{cx + 6.5f, yBot, wz0}, Vector3{chamX1, yBot + 2.6f, wz1},
                               kAlloyWall, SurfaceKind::Metal, false);
            } else {
                addSolidVisual(Vector3{chamX0, yBot, wz0}, Vector3{chamX1, yBot + 2.6f, wz1},
                               kAlloyWall, SurfaceKind::Metal, navFloor);
            }
            addSolidVisual(Vector3{chamX0, yTop - 2.2f, wz0}, Vector3{chamX1, yTop, wz1},
                           kDarkArmor, SurfaceKind::Metal, false);
            for (const float px : {chamX0, cx - 7.4f, cx + 5.8f, chamX1 - wallT}) {
                addSolidVisual(Vector3{px, yBot, wz0}, Vector3{px + wallT, yTop, wz1},
                               kDarkArmor, SurfaceKind::FacadeTrim, navFloor);
                addDecorBox(Vector3{px + wallT * 0.5f, yBot + fh * 0.5f, faceZ},
                            Vector3{1.15f, fh - 0.8f, 0.85f}, kTrimSilver,
                            SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.0f, 0.62f);
            }
            addDecorBox(Vector3{cx, yBot + 2.65f, faceZ},
                        Vector3{(chamX1 - chamX0) - 0.6f, 0.34f, 0.72f}, kTrimSilver,
                        SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.0f, 0.65f);
            addDecorBox(Vector3{cx, yTop - 2.25f, faceZ + outSign * 0.15f},
                        Vector3{(chamX1 - chamX0) - 0.4f, 0.38f, 0.95f}, kDarkArmor,
                        SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.0f, 0.45f);
        }
        addDecorBox(Vector3{cx, yTop - 0.35f, faceZ},
                    Vector3{(chamX1 - chamX0) + 0.6f, 0.65f, 0.78f}, kTrimSilver,
                    SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.0f, 0.58f);
        if (withFixture) {
            addDetailedFixture(Vector3{cx, yTop - 0.35f, faceZ + outSign * 0.34f},
                               9.5f, outSign > 0.0f ? 0.0f : PI, accent);
        }
    };

    // Helper: build an exterior Z-aligned wall (East or West side of a 48u-deep room)
    // with either an open highway viaduct portal, a ground side entrance, or open window frames.
    const auto addSideWallX = [&](float wx0, float wx1, float outSign,
                                  float segZ0, float segZ1, float yBot, float yTop,
                                  bool navFloor, bool hasHwyPortal, bool hasSideDoor,
                                  bool hasBalconyGap, bool isTopOfHwyPortal) {
        const float wxMid = (wx0 + wx1) * 0.5f;
        const float faceX = wxMid + outSign * (wallT * 0.5f + 0.25f);
        const float segMidZ = (segZ0 + segZ1) * 0.5f;
        if (hasHwyPortal) {
            addSolidVisual(Vector3{wx0, yBot, segZ0}, Vector3{wx1, yTop, cz - hwyHalfZ},
                           kAlloyWall, SurfaceKind::Metal, navFloor);
            addSolidVisual(Vector3{wx0, yBot, cz + hwyHalfZ}, Vector3{wx1, yTop, segZ1},
                           kAlloyWall, SurfaceKind::Metal, navFloor);
            if (isTopOfHwyPortal) {
                addSolidVisual(Vector3{wx0, yTop - 2.2f, cz - hwyHalfZ},
                               Vector3{wx1, yTop, cz + hwyHalfZ},
                               kDarkArmor, SurfaceKind::Metal, false, false, true);
                addDetailedFixture(Vector3{faceX + outSign * 0.14f, yTop - 1.1f, cz},
                                   11.0f, outSign > 0.0f ? (PI * 0.5f) : (-PI * 0.5f),
                                   kNeonCyan);
            }
        } else if (hasSideDoor) {
            // Wide 12u ground doorway centered in the room's East/West wall + open framed windows
            addSolidVisual(Vector3{wx0, yBot, segZ0}, Vector3{wx1, yBot + 2.6f, segMidZ - 6.0f},
                           kAlloyWall, SurfaceKind::Metal, navFloor);
            addSolidVisual(Vector3{wx0, yTop - 2.2f, segZ0}, Vector3{wx1, yTop, segMidZ - 6.0f},
                           kDarkArmor, SurfaceKind::Metal, false);
            addSolidVisual(Vector3{wx0, yBot, segMidZ + 6.0f}, Vector3{wx1, yBot + 2.6f, segZ1},
                           kAlloyWall, SurfaceKind::Metal, navFloor);
            addSolidVisual(Vector3{wx0, yTop - 2.2f, segMidZ + 6.0f}, Vector3{wx1, yTop, segZ1},
                           kDarkArmor, SurfaceKind::Metal, false);
            for (const float pz : {segZ0, segMidZ - 7.6f, segMidZ + 6.0f, segZ1 - wallT}) {
                addSolidVisual(Vector3{wx0, yBot, pz}, Vector3{wx1, yTop, pz + wallT},
                               kDarkArmor, SurfaceKind::FacadeTrim, navFloor);
            }
            addSolidVisual(Vector3{wx0, yTop - 1.8f, segMidZ - 6.0f},
                           Vector3{wx1, yTop, segMidZ + 6.0f},
                           kDarkArmor, SurfaceKind::Metal, false, false, true);
        } else {
            if (hasBalconyGap) {
                addSolidVisual(Vector3{wx0, yBot, segZ0}, Vector3{wx1, yBot + 2.6f, segMidZ - 4.8f},
                               kAlloyWall, SurfaceKind::Metal, false);
                addSolidVisual(Vector3{wx0, yBot, segMidZ + 4.8f}, Vector3{wx1, yBot + 2.6f, segZ1},
                               kAlloyWall, SurfaceKind::Metal, false);
            } else {
                addSolidVisual(Vector3{wx0, yBot, segZ0}, Vector3{wx1, yBot + 2.6f, segZ1},
                               kAlloyWall, SurfaceKind::Metal, navFloor);
            }
            addSolidVisual(Vector3{wx0, yTop - 2.2f, segZ0}, Vector3{wx1, yTop, segZ1},
                           kDarkArmor, SurfaceKind::Metal, false);
            for (const float pz : {segZ0, segMidZ - 5.6f, segMidZ + 4.0f, segZ1 - wallT}) {
                addSolidVisual(Vector3{wx0, yBot, pz}, Vector3{wx1, yTop, pz + wallT},
                               kDarkArmor, SurfaceKind::FacadeTrim, navFloor);
                addDecorBox(Vector3{faceX, yBot + fh * 0.5f, pz + wallT * 0.5f},
                            Vector3{0.85f, fh - 0.8f, 1.15f}, kTrimSilver,
                            SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.0f, 0.62f);
            }
            addDecorBox(Vector3{faceX, yBot + 2.65f, segMidZ},
                        Vector3{0.72f, 0.34f, (segZ1 - segZ0) - 0.6f}, kTrimSilver,
                        SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.0f, 0.65f);
            addDecorBox(Vector3{faceX + outSign * 0.15f, yTop - 2.25f, segMidZ},
                        Vector3{0.95f, 0.38f, (segZ1 - segZ0) - 0.4f}, kDarkArmor,
                        SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.0f, 0.45f);
        }
        addDecorBox(Vector3{faceX, yTop - 0.35f, segMidZ},
                    Vector3{0.78f, 0.65f, (segZ1 - segZ0) + 0.6f}, kTrimSilver,
                    SurfaceKind::FacadeTrim, false, 1.0f, 0.0f, 0.0f, 0.0f, 0.58f);
    };

    // Helper: 45-degree angled chamfered corner wall with empty open window frame
    // (and optional cantilevered panoramic corner balcony!).
    const auto addChamferCorner = [&](float cornerX, float cornerZ, float sx, float sz,
                                      float yBot, float yTop, bool navFloor,
                                      bool withBalcony, Color accent) {
        const float ax = cornerX - sx * (cham * 0.5f);
        const float az = cornerZ - sz * (cham * 0.5f);
        const float diagYaw = std::atan2(sx, sz);
        const float outNX = sx * 0.70710678f;
        const float outNZ = sz * 0.70710678f;
        if (!withBalcony) {
            addOrientedSolidVisual(
                Vector3{ax, yBot + 1.3f, az},
                Vector3{diagLen + 0.6f, 2.6f, wallT},
                diagYaw, kAlloyWall, SurfaceKind::Metal, navFloor);
        }
        addOrientedSolidVisual(
            Vector3{ax, yTop - 1.1f, az},
            Vector3{diagLen + 0.6f, 2.2f, wallT},
            diagYaw, kDarkArmor, SurfaceKind::Metal, false);
        const float tx = std::cos(diagYaw);
        const float tz = -std::sin(diagYaw);
        for (const float sideS : {-1.0f, 1.0f}) {
            const float off = sideS * (diagLen * 0.5f - 0.85f);
            addOrientedSolidVisual(
                Vector3{ax + tx * off, yBot + fh * 0.5f, az + tz * off},
                Vector3{1.7f, fh, wallT},
                diagYaw, kDarkArmor, SurfaceKind::FacadeTrim, navFloor);
        }
        addDecorBox(Vector3{ax + outNX * 1.0f, yTop - 0.35f, az + outNZ * 1.0f},
                    Vector3{diagLen + 0.8f, 0.62f, 0.76f}, kTrimSilver,
                    SurfaceKind::FacadeTrim, false, 1.0f, diagYaw, 0.0f, 0.0f, 0.58f);
        if (withBalcony) {
            const float balcDepth = 5.8f;
            const float balcW = 10.6f;
            const Vector3 bCenter{ax + outNX * (balcDepth * 0.5f + 0.4f),
                                  yBot - 0.28f,
                                  az + outNZ * (balcDepth * 0.5f + 0.4f)};
            addOrientedSolidVisual(bCenter, Vector3{balcW, 0.56f, balcDepth},
                                   diagYaw, kDarkArmor, SurfaceKind::Metal,
                                   false, true, true);
            for (const float st : {-3.4f, 3.4f}) {
                addDecorBox(
                    Vector3{ax + tx * st + outNX * 2.2f, yBot - 1.6f,
                            az + tz * st + outNZ * 2.2f},
                    Vector3{0.65f, 2.4f, 3.8f}, kTrimSilver, SurfaceKind::Metal,
                    false, 1.0f, diagYaw, 0.32f, 0.0f, 0.45f);
            }
            const Vector3 rCenter{ax + outNX * (balcDepth + 0.25f),
                                  yBot + 0.55f,
                                  az + outNZ * (balcDepth + 0.25f)};
            addDecorBox(rCenter, Vector3{balcW, 0.22f, 0.24f}, kTrimSilver,
                        SurfaceKind::Metal, false, 1.0f, diagYaw);
            for (const float rp : {-4.8f, -1.6f, 1.6f, 4.8f}) {
                addDecorBox(Vector3{rCenter.x + tx * rp, yBot + 0.28f, rCenter.z + tz * rp},
                            Vector3{0.22f, 0.95f, 0.22f}, kDarkArmor,
                            SurfaceKind::Metal, false, 1.0f, diagYaw);
            }
            addDetailedFixture(Vector3{rCenter.x + outNX * 0.16f, yBot - 0.15f,
                                       rCenter.z + outNZ * 0.16f},
                               5.4f, diagYaw, accent);
        }
    };

    // Helper: interior dividing wall along Z = zWall separating two adjacent 60x48 rooms
    // with a wide 16u central portal so small & medium robots flow freely between rooms.
    const auto addRoomDividerZ = [&](float zWall, float yBot, float yTop, bool navFloor) {
        constexpr float pT = 1.4f;
        const float doorTop = yBot + 11.4f;
        addSolidVisual(Vector3{inX0, yBot, zWall - pT * 0.5f},
                       Vector3{cx - 8.0f, yTop, zWall + pT * 0.5f},
                       kAlloyWall, SurfaceKind::IndustrialWall, navFloor);
        addSolidVisual(Vector3{cx + 8.0f, yBot, zWall - pT * 0.5f},
                       Vector3{inX1, yTop, zWall + pT * 0.5f},
                       kAlloyWall, SurfaceKind::IndustrialWall, navFloor);
        addSolidVisual(Vector3{cx - 8.0f, doorTop, zWall - pT * 0.5f},
                       Vector3{cx + 8.0f, yTop, zWall + pT * 0.5f},
                       kDarkArmor, SurfaceKind::Metal, false, false, true);
        addDecorBox(Vector3{cx, doorTop + 0.35f, zWall},
                    Vector3{17.2f, 0.55f, pT + 0.30f}, kHazardYellow, SurfaceKind::Metal);
    };

    // Detailed industrial ground-floor pad spanning all 3 ground-floor rooms (60u x 144u).
    addDecorBox(Vector3{cx, 0.05f, cz},
                Vector3{(x1 - x0) + 1.6f, 0.10f, (zN1 - zS0) + 1.6f},
                kFloorConcrete, SurfaceKind::IndustrialFloor);

    const Color floorAccents[6] = {
        kNeonCyan, kNeonGold, kNeonMint, kNeonCyan, kNeonGold, kNeonMint
    };

    // =========================================================================
    // 1. FLOOR 0 (y = 0..13u): 3 FULL-SIZE 60u x 48u GROUND-FLOOR ROOMS
    //      Room 0-S (South Hall):         x in [-30, +30], z in [-72, -24]
    //      Room 0-C (Center Highway Hall): x in [-30, +30], z in [-24, +24]
    //      Room 0-N (North Tower Lobby):  x in [-30, +30], z in [+24, +72]
    // =========================================================================
    {
        const size_t zStart = beginZone();
        const float yBot = 0.0f;
        const float yTop = fh;

        // South end (z = -72) with grand portal & angled South corners
        addEndWallZ(zS0, zS0 + wallT, -1.0f, yBot, yTop, true, true, false, kNeonCyan, false);
        for (const float sx : {-1.0f, 1.0f}) {
            addChamferCorner(sx < 0.0f ? x0 : x1, zS0, sx, -1.0f, yBot, yTop, true, false, kNeonCyan);
        }
        // North end (z = +72) with grand portal & angled North corners
        addEndWallZ(zN1 - wallT, zN1, +1.0f, yBot, yTop, true, true, false, kNeonCyan, false);
        for (const float sx : {-1.0f, 1.0f}) {
            addChamferCorner(sx < 0.0f ? x0 : x1, zN1, sx, +1.0f, yBot, yTop, true, false, kNeonCyan);
        }

        // East (x = -30) & West (x = +30) perimeter walls across all 3 rooms:
        for (const float outSign : {-1.0f, 1.0f}) {
            const float wx0 = (outSign < 0.0f) ? x0 : (x1 - wallT);
            const float wx1 = (outSign < 0.0f) ? (x0 + wallT) : x1;
            // Room 0-S side wall (z: -63..-24) with wide side entrance
            addSideWallX(wx0, wx1, outSign, zS0 + cham, zC0, yBot, yTop, true, false, true, false, false);
            // Room 0-C side wall (z: -24..+24) with open E-W raised highway underpass portal!
            addSideWallX(wx0, wx1, outSign, zC0, zC1, yBot, yTop, true, true, false, false, false);
            // Room 0-N side wall (z: +24..+63) with wide side entrance
            addSideWallX(wx0, wx1, outSign, zC1, zN1 - cham, yBot, yTop, true, false, true, false, false);
        }

        // Interior dividing walls separating the 3 distinct 60x48 Ground Rooms!
        addRoomDividerZ(zC0, yBot, yTop, true);
        addRoomDividerZ(zC1, yBot, yTop, true);

        // Decorative safety aisle strips & ceiling lights inside all 3 ground rooms
        for (const float rz : {cz - roomD, cz, towerCz}) {
            addDecorBox(Vector3{cx - 10.0f, yTop - kSlabThickness - 0.18f, rz},
                        Vector3{14.0f, 0.24f, 1.0f}, kCeilingLight, SurfaceKind::Default, true, 1.4f);
            addDecorBox(Vector3{cx + 10.0f, yTop - kSlabThickness - 0.18f, rz},
                        Vector3{14.0f, 0.24f, 1.0f}, kCeilingLight, SurfaceKind::Default, true, 1.4f);
        }
        endZone(zStart);
    }

    // =========================================================================
    // 2. FLOOR 1 (y = 13..26u): 2 FULL-SIZE 60u x 48u SECOND-FLOOR ROOMS
    //      Room 1-C (Center Highway Room): x in [-30, +30], z in [-24, +24]
    //        -> E-W raised highway runs straight through this room!
    //      Room 1-N (North Ramp Room):     x in [-30, +30], z in [+24, +72]
    //        -> Houses the wide ramps connecting Floor 0 -> 1 -> 2 and supports
    //           the 4-story Upper Tower directly above it!
    //      Plus South Rooftop Terrace (y = 13.0u, z in [-72, -24]) atop Room 0-S!
    // =========================================================================
    {
        const size_t zStart = beginZone();
        const float yBot = fh;
        const float yTop = fh * 2.0f;

        // Walkable South Rooftop Terrace slab over Room 0-S (z in [-72, -24], y = 13.0u)
        addSolidVisual(Vector3{chamX0, yBot - kSlabThickness, zS0},
                       Vector3{chamX1, yBot, zC0},
                       kFloorConcrete, SurfaceKind::IndustrialFloor, false, true, true);
        addSolidVisual(Vector3{x0, yBot - kSlabThickness, zS0 + cham},
                       Vector3{chamX0, yBot, zC0},
                       kFloorConcrete, SurfaceKind::IndustrialFloor, false, true, true);
        addSolidVisual(Vector3{chamX1, yBot - kSlabThickness, zS0 + cham},
                       Vector3{x1, yBot, zC0},
                       kFloorConcrete, SurfaceKind::IndustrialFloor, false, true, true);
        // Perimeter parapet safety railing around the South Rooftop Terrace
        addDecorBox(Vector3{cx, yBot + 1.05f, zS0 + 0.5f}, Vector3{chamX1 - chamX0, 0.24f, 0.28f},
                    kTrimSilver, SurfaceKind::Metal);
        for (const float ex : {x0 + 0.5f, x1 - 0.5f}) {
            addDecorBox(Vector3{ex, yBot + 1.05f, (zS0 + cham + zC0) * 0.5f},
                        Vector3{0.28f, 0.24f, zC0 - (zS0 + cham)}, kTrimSilver, SurfaceKind::Metal);
        }

        // Room 1-C South exterior wall (z = -24) with open window frames & terrace walkout gap!
        addEndWallZ(zC0, zC0 + wallT, -1.0f, yBot, yTop, false, false, true, kNeonGold, true);
        // Room 1-N North exterior wall (z = +72) with open window frames & angled North corners!
        addEndWallZ(zN1 - wallT, zN1, +1.0f, yBot, yTop, false, false, false, kNeonGold, false);
        for (const float sx : {-1.0f, 1.0f}) {
            addChamferCorner(sx < 0.0f ? x0 : x1, zN1, sx, +1.0f, yBot, yTop, false, false, kNeonGold);
        }
        // Room 1-C South angled corner mullions meeting the South terrace smoothly
        for (const float sx : {-1.0f, 1.0f}) {
            addChamferCorner(sx < 0.0f ? x0 : x1, zC0, sx, -1.0f, yBot, yTop, false, false, kNeonGold);
        }

        // East & West walls of Room 1-C (open E-W Highway Viaduct Portal!) and Room 1-N (open windows)
        for (const float outSign : {-1.0f, 1.0f}) {
            const float wx0 = (outSign < 0.0f) ? x0 : (x1 - wallT);
            const float wx1 = (outSign < 0.0f) ? (x0 + wallT) : x1;
            addSideWallX(wx0, wx1, outSign, zC0 + cham, zC1, yBot, yTop, false, true, false, false, true);
            addSideWallX(wx0, wx1, outSign, zC1, zN1 - cham, yBot, yTop, false, false, false, false, false);
        }

        // Interior divider between Second-Floor Room 1-C (Highway Room) & Room 1-N (Ramp Room)
        addRoomDividerZ(zC1, yBot, yTop, false);
        endZone(zStart);
    }

    // =========================================================================
    // 3. UPPER TOWER (Floors 2..5, y = 26..78u) RISING ABOVE NORTH RAMP ROOM
    //    Footprint: x in [-30, +30], z in [+24, +72] (centered at z = +48, 60u x 48u)
    //    Sleek 8-sided chamfered tower with open empty window frames, cantilevered
    //    viewing platforms, and Mid-Tower Sky Terrace atop the Highway Room (y = 26u)!
    // =========================================================================
    const float tChamZ0 = zC1 + cham;  // +33
    const float tChamZ1 = zN1 - cham;  // +63

    // Walkable Mid-Tower Sky Terrace roof atop Second-Floor Highway Room (y = 26.0u, z in [-24, +24])
    {
        const size_t zStart = beginZone();
        const float yRoof1C = fh * 2.0f;
        addSolidVisual(Vector3{chamX0, yRoof1C - kSlabThickness, zC0},
                       Vector3{chamX1, yRoof1C, zC1},
                       kDarkArmor, SurfaceKind::Metal, false, true, true);
        addSolidVisual(Vector3{x0, yRoof1C - kSlabThickness, zC0 + cham},
                       Vector3{chamX0, yRoof1C, zC1},
                       kDarkArmor, SurfaceKind::Metal, false, true, true);
        addSolidVisual(Vector3{chamX1, yRoof1C - kSlabThickness, zC0 + cham},
                       Vector3{x1, yRoof1C, zC1},
                       kDarkArmor, SurfaceKind::Metal, false, true, true);
        // Perimeter observation rail around the Mid-Tower Sky Terrace
        addDecorBox(Vector3{cx, yRoof1C + 1.05f, zC0 + 0.5f},
                    Vector3{chamX1 - chamX0, 0.24f, 0.28f}, kTrimSilver, SurfaceKind::Metal);
        for (const float ex : {x0 + 0.5f, x1 - 0.5f}) {
            addDecorBox(Vector3{ex, yRoof1C + 1.05f, (zC0 + cham + zC1) * 0.5f},
                        Vector3{0.28f, 0.24f, zC1 - (zC0 + cham)}, kTrimSilver, SurfaceKind::Metal);
        }
        endZone(zStart);
    }

    for (int f = 2; f < floors; ++f) {
        const size_t zStart = beginZone();
        const float yBot = static_cast<float>(f) * fh;
        const float yTop = yBot + fh;
        const Color accent = floorAccents[static_cast<size_t>(f) % 6u];

        // North (z = +72) & South (z = +24) tower faces with open empty window frames
        // (Floor 2 South opens onto the huge Sky Terrace atop the Highway Room;
        //  Floors 2 & 4 North/South open onto cantilevered panoramic viewing platforms!)
        const bool hasSouthGap = (f == 2 || f == 4);
        const bool hasNorthGap = (f == 2 || f == 4);
        addEndWallZ(zC1, zC1 + wallT, -1.0f, yBot, yTop, false, false, hasSouthGap,
                    accent, (f == 2 || f == 5));
        addEndWallZ(zN1 - wallT, zN1, +1.0f, yBot, yTop, false, false, hasNorthGap,
                    accent, (f == 2 || f == 5));

        // East (x = -30) & West (x = +30) tower faces with open empty window frames
        for (const float outSign : {-1.0f, 1.0f}) {
            const float wx0 = (outSign < 0.0f) ? x0 : (x1 - wallT);
            const float wx1 = (outSign < 0.0f) ? (x0 + wallT) : x1;
            addSideWallX(wx0, wx1, outSign, tChamZ0, tChamZ1, yBot, yTop, false,
                         false, false, (f == 4), false);
        }

        // 4 Angled 45-Degree Chamfered Corner Walls around the North Tower (z in [+24, +72])
        // with Floor 3 cantilevered 45-degree corner panoramic viewing balconies!
        for (const float sx : {-1.0f, 1.0f}) {
            for (const float sz : {-1.0f, 1.0f}) {
                addChamferCorner(sx < 0.0f ? x0 : x1, sz < 0.0f ? zC1 : zN1,
                                 sx, sz, yBot, yTop, false, (f == 3), accent);
            }
        }

        // Cantilevered Viewing Platforms on Floors 2 & 4 (North) and Floor 4 (South, East, West)
        if (f == 2 || f == 4) {
            const float platW = (f == 2) ? 24.0f : 16.0f;
            const float platD = (f == 2) ? 7.2f : 5.4f;
            // North platform on Floors 2 & 4; South cantilever on Floor 4 (Floor 2 already has the Sky Terrace!)
            for (const float side : {-1.0f, 1.0f}) {
                if (f == 2 && side < 0.0f) continue;
                const float bz0 = (side < 0.0f) ? (zC1 - platD) : zN1;
                const float bz1 = (side < 0.0f) ? zC1 : (zN1 + platD);
                addSolidVisual(Vector3{cx - platW * 0.5f, yBot - 0.55f, bz0},
                               Vector3{cx + platW * 0.5f, yBot, bz1},
                               kDarkArmor, SurfaceKind::Metal, false, true, true);
                for (const float sx : {-platW * 0.36f, 0.0f, platW * 0.36f}) {
                    addDecorBox(Vector3{cx + sx, yBot - 1.75f,
                                        (side < 0.0f) ? (zC1 - platD * 0.38f) : (zN1 + platD * 0.38f)},
                                Vector3{0.75f, 2.6f, platD * 0.65f}, kTrimSilver,
                                SurfaceKind::Metal, false, 1.0f, 0.0f, side * 0.28f, 0.0f, 0.45f);
                }
                const float edgeZ = (side < 0.0f) ? (bz0 + 0.25f) : (bz1 - 0.25f);
                addDecorBox(Vector3{cx, yBot + 1.05f, edgeZ}, Vector3{platW, 0.22f, 0.26f},
                            kTrimSilver, SurfaceKind::Metal);
                addDecorBox(Vector3{cx, yBot + 0.48f, edgeZ}, Vector3{platW, 0.14f, 0.18f},
                            kDarkArmor, SurfaceKind::Metal);
                for (float px = -platW * 0.48f; px <= platW * 0.48f + 0.1f; px += 3.8f) {
                    addDecorBox(Vector3{cx + px, yBot + 0.55f, edgeZ},
                                Vector3{0.22f, 1.05f, 0.22f}, kDarkArmor, SurfaceKind::Metal);
                }
                addDetailedFixture(Vector3{cx, yBot - 0.22f, edgeZ + side * 0.24f},
                                   8.4f, side > 0.0f ? 0.0f : PI, accent);
            }
        }
        if (f == 4) {
            const float platD = 5.6f;
            const float platW = 15.0f;
            for (const float side : {-1.0f, 1.0f}) {
                const float bx0 = (side < 0.0f) ? (x0 - platD) : x1;
                const float bx1 = (side < 0.0f) ? x0 : (x1 + platD);
                addSolidVisual(Vector3{bx0, yBot - 0.55f, towerCz - platW * 0.5f},
                               Vector3{bx1, yBot, towerCz + platW * 0.5f},
                               kDarkArmor, SurfaceKind::Metal, false, true, true);
                const float edgeX = (side < 0.0f) ? (bx0 + 0.25f) : (bx1 - 0.25f);
                addDecorBox(Vector3{edgeX, yBot + 1.05f, towerCz}, Vector3{0.26f, 0.22f, platW},
                            kTrimSilver, SurfaceKind::Metal);
                for (float pz = -platW * 0.46f; pz <= platW * 0.46f + 0.1f; pz += 3.5f) {
                    addDecorBox(Vector3{edgeX, yBot + 0.55f, towerCz + pz},
                                Vector3{0.22f, 1.05f, 0.22f}, kDarkArmor, SurfaceKind::Metal);
                }
            }
        }
        endZone(zStart);
    }

    // =========================================================================
    // 4. INTERNAL SWITCHBACK RAMPS (all housed cleanly inside North Ramp Room /
    //    Tower: z in [+24, +72]) + HIGHWAY ACCESS RAMPS (inside Center Highway Room)
    // =========================================================================
    // 5 wide (8.8u) main switchback ramps along X (36u run for 13u rise -> 19.8 deg slope):
    //   Ramp 0 (0->1): North side of Room 0-N -> Room 1-N (z in [+58.0, +66.8]), x: +20 -> -16
    //   Ramp 1 (1->2): South side of Room 1-N -> Floor 2  (z in [+27.2, +36.0]), x: -16 -> +20
    //   Ramp 2 (2->3): North side of Tower Floor 2 -> 3   (z in [+58.0, +66.8]), x: +20 -> -16
    //   Ramp 3 (3->4): South side of Tower Floor 3 -> 4   (z in [+27.2, +36.0]), x: -16 -> +20
    //   Ramp 4 (4->5): North side of Tower Floor 4 -> 5   (z in [+58.0, +66.8]), x: +20 -> -16
    for (int f = 0; f < floors - 1; ++f) {
        const bool northSide = (f % 2 == 0);
        const float y0 = static_cast<float>(f) * fh;
        const float y1 = y0 + fh;
        if (northSide) {
            ramps_.push_back(RampSlab{cx + 20.0f, cx - 16.0f,
                                      towerCz + 10.0f, towerCz + 18.8f, y0, y1});
        } else {
            ramps_.push_back(RampSlab{cx - 16.0f, cx + 20.0f,
                                      towerCz - 20.8f, towerCz - 12.0f, y0, y1});
        }
    }
    // 2 wide Highway-to-Second-Floor connector ramps inside Room 1-C (Center Highway Room),
    // climbing smoothly from the 9.6u E-W highway deck onto the 13.0u North & South galleries!
    ramps_.push_back(RampSlab{cx - 12.0f, cx - 1.0f,
                              cz + 9.0f, cz + 13.2f, hwyDeckY, fh});
    ramps_.push_back(RampSlab{cx - 12.0f, cx - 1.0f,
                              cz - 13.2f, cz - 9.0f, hwyDeckY, fh});

    // Bake visual sloped deck meshes & glowing cyan guide rails for every ramp.
    for (const RampSlab& r : ramps_) {
        const float rxMin = std::min(r.xStart, r.xEnd);
        const float rxMax = std::max(r.xStart, r.xEnd);
        const float dx = r.xEnd - r.xStart;
        const float rise = r.yEnd - r.yStart;
        const float len = std::sqrt(dx * dx + rise * rise);
        const float rollZ = std::atan2(rise, dx);
        const float thick = 0.7f;
        const Vector3 mid{(rxMin + rxMax) * 0.5f,
                          (r.yStart + r.yEnd) * 0.5f - thick * 0.5f,
                          (r.zMin + r.zMax) * 0.5f};
        addDecorBox(mid, Vector3{len, thick, r.zMax - r.zMin}, kRampDeck,
                    SurfaceKind::IndustrialFloor, false, 1.0f, 0.0f, 0.0f, rollZ);
        for (const float ez : {r.zMin + 0.30f, r.zMax - 0.30f}) {
            addDecorBox(Vector3{mid.x, mid.y + thick * 0.52f, ez},
                        Vector3{len * 0.96f, 0.14f, 0.24f},
                        kNeonCyan, SurfaceKind::Default, true, 1.45f, 0.0f, 0.0f, rollZ);
        }
    }

    // =========================================================================
    // 5. UPPER FLOOR SLABS
    //      Level 1: Room 1-C Highway Galleries (z in [-24, +24], split around E-W highway)
    //             + Room 1-N Ramp Hall Floor   (z in [+24, +72], cutout around Ramp 0)
    //      Levels 2..5: Upper Tower Floors     (z in [+24, +72], cutout around incoming ramp)
    // =========================================================================
    const float inTowerZ0 = zC1 + wallT;
    const float inTowerZ1 = zN1 - wallT;

    for (int level = 1; level < floors; ++level) {
        const size_t zStart = beginZone();
        const float yTop = static_cast<float>(level) * fh;
        const float yBot = yTop - kSlabThickness;
        const RampSlab& incoming = ramps_[static_cast<size_t>(level - 1)];
        const float cutX0 = std::min(incoming.xStart, incoming.xEnd);
        const float cutX1 = std::max(incoming.xStart, incoming.xEnd);
        const float cutZ0 = incoming.zMin;
        const float cutZ1 = incoming.zMax;

        if (level == 1) {
            // A. Second-Floor Room 1-C (Center Highway Room, z in [-24, +24]):
            //    North & South 12.2u-wide mezzanine galleries flanking the open highway atrium!
            addSolidVisual(Vector3{inX0, yBot, cz + 10.2f},
                           Vector3{inX1, yTop, zC1},
                           kFloorConcrete, SurfaceKind::IndustrialFloor, false, true, true);
            addSolidVisual(Vector3{inX0, yBot, zC0 + wallT},
                           Vector3{inX1, yTop, cz - 10.2f},
                           kFloorConcrete, SurfaceKind::IndustrialFloor, false, true, true);
            // Gallery safety rails overlooking the highway deck (open at x in [-12, +1] for ramps)
            for (const float rSide : {-1.0f, 1.0f}) {
                const float rz = cz + rSide * 10.35f;
                addSolidVisual(Vector3{inX0, yTop, rz - 0.25f},
                               Vector3{cx - 12.2f, yTop + 1.5f, rz + 0.25f},
                               kHazardYellow, SurfaceKind::Metal, false, false, false);
                addSolidVisual(Vector3{cx + 1.0f, yTop, rz - 0.25f},
                               Vector3{inX1, yTop + 1.5f, rz + 0.25f},
                               kHazardYellow, SurfaceKind::Metal, false, false, false);
            }
            // Overhead ceiling light strips inside Room 1-C
            addDecorBox(Vector3{cx - 10.0f, fh * 2.0f - kSlabThickness - 0.18f, cz},
                        Vector3{14.0f, 0.24f, 1.0f}, kCeilingLight, SurfaceKind::Default, true, 1.4f);
            addDecorBox(Vector3{cx + 10.0f, fh * 2.0f - kSlabThickness - 0.18f, cz},
                        Vector3{14.0f, 0.24f, 1.0f}, kCeilingLight, SurfaceKind::Default, true, 1.4f);
        }

        // B. North Ramp Room (Level 1) & Upper Tower Floors (Levels 2..5), z in [+24, +72]:
        const float slabZ0 = (level == 1) ? zC1 : inTowerZ0;
        if (cutX0 > inX0 + 0.2f) {
            addSolidVisual(Vector3{inX0, yBot, slabZ0}, Vector3{cutX0, yTop, inTowerZ1},
                           kFloorConcrete, SurfaceKind::IndustrialFloor, false, true, true);
        }
        if (cutX1 < inX1 - 0.2f) {
            addSolidVisual(Vector3{cutX1, yBot, slabZ0}, Vector3{inX1, yTop, inTowerZ1},
                           kFloorConcrete, SurfaceKind::IndustrialFloor, false, true, true);
        }
        if (cutZ0 > slabZ0 + 0.2f) {
            addSolidVisual(Vector3{cutX0, yBot, slabZ0}, Vector3{cutX1, yTop, cutZ0},
                           kFloorConcrete, SurfaceKind::IndustrialFloor, false, true, true);
        }
        if (cutZ1 < inTowerZ1 - 0.2f) {
            addSolidVisual(Vector3{cutX0, yBot, cutZ1}, Vector3{cutX1, yTop, inTowerZ1},
                           kFloorConcrete, SurfaceKind::IndustrialFloor, false, true, true);
        }

        // Waist-high safety rail along stairwell cutout (stops 1.6u clear of top landing!)
        const float railZ = (cutZ0 > towerCz) ? (cutZ0 - 0.40f) : (cutZ1 + 0.40f);
        const float rX0 = cutX0 + (incoming.xEnd < incoming.xStart ? 1.6f : 0.2f);
        const float rX1 = cutX1 - (incoming.xEnd > incoming.xStart ? 1.6f : 0.2f);
        if (rX1 > rX0 + 1.0f) {
            addSolidVisual(Vector3{rX0, yTop, railZ - 0.22f},
                           Vector3{rX1, yTop + 1.5f, railZ + 0.22f},
                           kHazardYellow, SurfaceKind::Metal, false, false, false);
        }

        addDecorBox(Vector3{cx - 10.0f, yBot - 0.18f, towerCz}, Vector3{14.0f, 0.24f, 1.0f},
                    kCeilingLight, SurfaceKind::Default, true, 1.4f);
        addDecorBox(Vector3{cx + 10.0f, yBot - 0.18f, towerCz}, Vector3{14.0f, 0.24f, 1.0f},
                    kCeilingLight, SurfaceKind::Default, true, 1.4f);
        endZone(zStart);
    }

    // =========================================================================
    // 6. ARMORED TOWER ROOF DECK, OCTAGONAL COLUMNS & STEPPED SKY-CROWN
    //    (Atop the North Tower: x in [-30, +30], z in [+24, +72], y = 78u)
    // =========================================================================
    {
        const size_t zStart = beginZone();
        addSolidVisual(Vector3{chamX0, totalH - 1.2f, zC1}, Vector3{chamX1, totalH, zN1},
                       kDarkArmor, SurfaceKind::Metal, false, true, true);
        addSolidVisual(Vector3{x0, totalH - 1.2f, tChamZ0}, Vector3{chamX0, totalH, tChamZ1},
                       kDarkArmor, SurfaceKind::Metal, false, true, true);
        addSolidVisual(Vector3{chamX1, totalH - 1.2f, tChamZ0}, Vector3{x1, totalH, tChamZ1},
                       kDarkArmor, SurfaceKind::Metal, false, true, true);
        endZone(zStart);
    }

    // 8 full-height sleek tapered octagonal columns around the 6-story North Tower
    const Vector2 towerCorners[8] = {
        {chamX0, zC1}, {chamX1, zC1}, {x1, tChamZ0}, {x1, tChamZ1},
        {chamX1, zN1}, {chamX0, zN1}, {x0, tChamZ1}, {x0, tChamZ0},
    };
    for (int i = 0; i < 8; ++i) {
        const float sx = towerCorners[i].x;
        const float sz = towerCorners[i].y;
        addDecorPrism(Vector3{sx, totalH * 0.5f, sz}, Vector3{3.6f, totalH + 2.4f, 3.6f},
                      kDarkArmor, SurfaceKind::FacadeTrim, 0.92f);
        addDecorPrism(Vector3{sx, 2.2f, sz}, Vector3{4.6f, 4.4f, 4.6f},
                      kAlloyWall, SurfaceKind::Metal, 0.80f);
        addDecorPrism(Vector3{sx, totalH + 2.6f, sz}, Vector3{3.4f, 3.0f, 3.4f},
                      kTrimSilver, SurfaceKind::Metal, 0.44f);
    }
    // Podium corner drums framing the 2-story Center Highway Room & 1-story South Hall
    for (const float sx : {chamX0, chamX1}) {
        addDecorPrism(Vector3{sx, fh * 0.5f, zS0}, Vector3{3.2f, fh + 1.2f, 3.2f},
                      kDarkArmor, SurfaceKind::FacadeTrim, 0.94f);
        addDecorPrism(Vector3{sx, fh, zC0}, Vector3{3.4f, fh * 2.0f + 1.6f, 3.4f},
                      kDarkArmor, SurfaceKind::FacadeTrim, 0.94f);
    }
    for (const float sx : {x0, x1}) {
        addDecorPrism(Vector3{sx, fh * 0.5f, zS0 + cham}, Vector3{3.2f, fh + 1.2f, 3.2f},
                      kDarkArmor, SurfaceKind::FacadeTrim, 0.94f);
        addDecorPrism(Vector3{sx, fh, zC0 + cham}, Vector3{3.4f, fh * 2.0f + 1.6f, 3.4f},
                      kDarkArmor, SurfaceKind::FacadeTrim, 0.94f);
    }

    // Stepped octagonal futuristic sky-crown & twin-fin spire atop the North Tower!
    addDecorPrism(Vector3{cx, totalH + 4.2f, towerCz}, Vector3{34.0f, 8.4f, 28.0f},
                  kAlloyWall, SurfaceKind::FacadeTrim, 0.78f);
    addDecorPrism(Vector3{cx, totalH + 9.4f, towerCz}, Vector3{22.0f, 3.2f, 18.0f},
                  kDarkArmor, SurfaceKind::Metal, 0.72f);
    for (const float fx : {-9.5f, 9.5f}) {
        addDecorBox(Vector3{cx + fx, totalH + 13.8f, towerCz}, Vector3{2.2f, 15.0f, 15.0f},
                    kDarkArmor, SurfaceKind::Metal, false, 1.0f, 0.0f, 0.0f, 0.0f, 0.44f);
    }
    addDetailedFixture(Vector3{cx, totalH + 6.4f, towerCz + 12.2f}, 11.0f, 0.0f, kNeonCyan);
    addDetailedFixture(Vector3{cx, totalH + 6.4f, towerCz - 12.2f}, 11.0f, PI, kNeonGold);
    addDecorPrism(Vector3{cx, totalH + 16.5f, towerCz}, Vector3{3.6f, 21.0f, 3.6f},
                  kTrimSilver, SurfaceKind::Metal, 0.25f);
    addDecorBox(Vector3{cx, totalH + 27.6f, towerCz}, Vector3{1.5f, 1.5f, 1.5f},
                kNeonCyan, SurfaceKind::Default, true, 2.6f);

    if (lighting != nullptr) {
        // Interior lighting for South Ground Hall, Center Highway Hall (F0 & F1), and all 6 Tower floors
        const int lidSouth = lighting->registerPointLight(
            Vector3{cx, fh - 2.0f, cz - roomD}, Vector3{0.84f, 0.92f, 1.0f},
            2.4f, 48.0f, false, 0, true);
        if (lidSouth >= 0) lightIds_.push_back(lidSouth);
        for (int f = 0; f < 2; ++f) {
            const float ly = static_cast<float>(f) * fh + fh - 2.0f;
            const int lidC = lighting->registerPointLight(
                Vector3{cx, ly, cz}, Vector3{0.78f, 0.92f, 1.0f},
                2.6f, 50.0f, false, 0, true);
            if (lidC >= 0) lightIds_.push_back(lidC);
        }
        for (int f = 0; f < floors; ++f) {
            const float ly = static_cast<float>(f) * fh + fh - 2.0f;
            const int lidT = lighting->registerPointLight(
                Vector3{cx, ly, towerCz}, Vector3{0.78f, 0.90f, 1.0f},
                2.5f, 48.0f, false, 0, true);
            if (lidT >= 0) lightIds_.push_back(lidT);
        }
    }
}

bool CentralTowerSystem::inBoundsXZ(float x, float z, float margin) const {
    if (!spec_.enabled) return false;
    return x >= spec_.center.x - spec_.halfX - margin - 8.0f &&
           x <= spec_.center.x + spec_.halfX + margin + 8.0f &&
           z >= spec_.center.z - spec_.halfZ - margin - 8.0f &&
           z <= spec_.center.z + spec_.halfZ + margin + 8.0f;
}

void CentralTowerSystem::collide(Vector3& pos, float radius, float bodyTop) const {
    if (!spec_.enabled || !inBoundsXZ(pos.x, pos.z, radius + 6.0f)) return;
    if (pos.y < -0.5f) return;  // underground basement is below the tower

    for (const SolidZone& z : solidZones_) {
        if (pos.x + radius < z.bounds.min.x || pos.x - radius > z.bounds.max.x ||
            pos.z + radius < z.bounds.min.z || pos.z - radius > z.bounds.max.z) {
            continue;
        }
        for (size_t i = z.beginIdx; i < z.endIdx; ++i) {
            const SolidBox& b = solids_[i];
            if (b.max.y <= pos.y + 0.12f) continue;
            if (b.min.y >= pos.y + bodyTop - 0.05f) continue;
            const Vector3 center{(b.min.x + b.max.x) * 0.5f, 0.0f, (b.min.z + b.max.z) * 0.5f};
            const Vector3 half{(b.max.x - b.min.x) * 0.5f, 0.0f, (b.max.z - b.min.z) * 0.5f};
            if (b.walkableTop) {
                if (b.max.y <= pos.y + 2.2f) continue;
                if (geom::pointNearObbXz(pos, 0.15f, center, half, b.yaw)) continue;
            }
            geom::pushOutCircleObbXz(pos, radius, center, half, b.yaw);
        }
    }
}

bool CentralTowerSystem::isBlockedXZ(const Vector3& pos, float radius,
                                     float levelY, float bodyTop) const {
    if (!spec_.enabled || !inBoundsXZ(pos.x, pos.z, radius + 6.0f)) return false;
    if (levelY < -0.5f) return false;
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
            const Vector3 center{(b.min.x + b.max.x) * 0.5f, 0.0f, (b.min.z + b.max.z) * 0.5f};
            const Vector3 half{(b.max.x - b.min.x) * 0.5f, 0.0f, (b.max.z - b.min.z) * 0.5f};
            if (b.walkableTop) {
                if (b.max.y <= levelY + 2.2f) continue;
                if (geom::pointNearObbXz(pos, 0.15f, center, half, b.yaw)) continue;
            }
            if (geom::pointNearObbXz(pos, radius, center, half, b.yaw)) {
                return true;
            }
        }
    }
    return false;
}

float CentralTowerSystem::groundHeight(const Vector3& pos, float bodyY, float stepUp,
                                       bool* blockedOut) const {
    if (blockedOut != nullptr) *blockedOut = false;
    if (!spec_.enabled || bodyY < -0.45f || !inBoundsXZ(pos.x, pos.z, 5.0f)) return 0.0f;

    float best = 0.0f;
    constexpr float kMargin = 0.25f;

    for (const SolidBox& b : solids_) {
        if (!b.walkableTop) continue;
        const Vector3 center{(b.min.x + b.max.x) * 0.5f, 0.0f, (b.min.z + b.max.z) * 0.5f};
        const Vector3 half{(b.max.x - b.min.x) * 0.5f, 0.0f, (b.max.z - b.min.z) * 0.5f};
        if (!geom::pointNearObbXz(pos, kMargin, center, half, b.yaw)) continue;
        if (b.max.y <= bodyY + stepUp && b.max.y > best) {
            best = b.max.y;
        }
    }

    for (const RampSlab& r : ramps_) {
        const float xMin = std::min(r.xStart, r.xEnd);
        const float xMax = std::max(r.xStart, r.xEnd);
        if (pos.x < xMin - kMargin || pos.x > xMax + kMargin ||
            pos.z < r.zMin - kMargin || pos.z > r.zMax + kMargin) {
            continue;
        }
        const float ry = rampHeightAtX(r, pos.x);
        if (ry <= bodyY + stepUp + 0.15f) {
            if (ry > best) best = ry;
        } else if (bodyY >= r.yStart - 0.5f && bodyY < ry - stepUp - 0.15f &&
                   ry - bodyY < 3.5f) {
            if (blockedOut != nullptr) *blockedOut = true;
        }
    }
    return best;
}

float CentralTowerSystem::ceilingAbove(const Vector3& pos, float fromY) const {
    if (!spec_.enabled || fromY < -0.45f || !inBoundsXZ(pos.x, pos.z, 5.0f)) return 1.0e30f;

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

bool CentralTowerSystem::rayHit(const Ray& ray, float maxDistance,
                                float& hitDistOut, Vector3* normalOut) const {
    if (!spec_.enabled || maxDistance <= 0.0f) return false;

    const float totalH = spec_.floorHeight * static_cast<float>(spec_.floors) + 32.0f;
    const BoundingBox bounds{
        Vector3{spec_.center.x - spec_.halfX - 14.0f, -0.5f, spec_.center.z - spec_.halfZ - 14.0f},
        Vector3{spec_.center.x + spec_.halfX + 14.0f, totalH, spec_.center.z + spec_.halfZ + 14.0f},
    };
    if (geom::rayAabb(ray.position, ray.direction, bounds, maxDistance) < 0.0f) {
        return false;
    }

    bool hit = false;
    float bestT = maxDistance;
    Vector3 bestNormal{0.0f, 1.0f, 0.0f};

    for (const SolidZone& z : solidZones_) {
        if (geom::rayAabb(ray.position, ray.direction, z.bounds, bestT) < 0.0f) continue;
        for (size_t i = z.beginIdx; i < z.endIdx; ++i) {
            const SolidBox& sb = solids_[i];
            if (std::fabs(sb.yaw) < 1e-4f) {
                const BoundingBox box{sb.min, sb.max};
                const float t = geom::rayAabb(ray.position, ray.direction, box, bestT);
                if (t >= 0.0f && t < bestT) {
                    hit = true;
                    bestT = t;
                    if (normalOut != nullptr) {
                        const Vector3 pt = Vector3Add(ray.position, Vector3Scale(ray.direction, t));
                        bestNormal = boxFaceNormalAt(box, pt);
                    }
                }
            } else {
                const Vector3 c{(sb.min.x + sb.max.x) * 0.5f,
                                (sb.min.y + sb.max.y) * 0.5f,
                                (sb.min.z + sb.max.z) * 0.5f};
                const Vector3 h{(sb.max.x - sb.min.x) * 0.5f,
                                (sb.max.y - sb.min.y) * 0.5f,
                                (sb.max.z - sb.min.z) * 0.5f};
                const float cyw = std::cos(sb.yaw), syw = std::sin(sb.yaw);
                const Vector3 relO = Vector3Subtract(ray.position, c);
                const Vector3 locO{relO.x * cyw - relO.z * syw, relO.y,
                                   relO.x * syw + relO.z * cyw};
                const Vector3 locD{ray.direction.x * cyw - ray.direction.z * syw,
                                   ray.direction.y,
                                   ray.direction.x * syw + ray.direction.z * cyw};
                const BoundingBox lbox{Vector3{-h.x, -h.y, -h.z}, h};
                const float t = geom::rayAabb(locO, locD, lbox, bestT);
                if (t >= 0.0f && t < bestT) {
                    hit = true;
                    bestT = t;
                    if (normalOut != nullptr) {
                        const Vector3 lpt = Vector3Add(locO, Vector3Scale(locD, t));
                        const Vector3 ln = boxFaceNormalAt(lbox, lpt);
                        bestNormal = Vector3{ln.x * cyw + ln.z * syw, ln.y,
                                             -ln.x * syw + ln.z * cyw};
                    }
                }
            }
        }
    }

    for (const RampSlab& r : ramps_) {
        if (rayHitRampX(r, ray, maxDistance, bestT, bestNormal)) {
            hit = true;
        }
    }

    if (hit) {
        hitDistOut = bestT;
        if (normalOut != nullptr) *normalOut = bestNormal;
    }
    return hit;
}

void CentralTowerSystem::ensureStaticCache() const {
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

            const auto pushVert = [&](const Vector3& p, const Vector3& n, float u, float v) {
                const float aoMul =
                    (0.80f + 0.20f * std::clamp(p.y / 4.0f, 0.0f, 1.0f)) *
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
                bPts[k] = Vector3{vb.center.x + ca * rx0, y0, vb.center.z + sa * rz0};
                tPts[k] = Vector3{vb.center.x + ca * rx1, y1, vb.center.z + sa * rz1};
                sNrm[k] = Vector3Normalize(Vector3{ca, slopeY, sa});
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
            vb.pitch == 0.0f && vb.roll == 0.0f && (vb.center.y - vb.size.y * 0.5f) <= 0.12f;
        const uint8_t mask = groundSeated ? LightingSystem::kFaceNoBottom
                                          : LightingSystem::kFaceAll;
        const int vCount = LightingSystem::writeCubeVerticesMasked(
            vb.center, vb.size, vb.yaw, vb.pitch, vb.roll,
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

void CentralTowerSystem::draw(const LightingSystem& lighting,
                              const geom::Frustum* frustum,
                              const Vector3& cameraPos) const {
    if (!spec_.enabled) return;
    const float totalH = spec_.floorHeight * static_cast<float>(spec_.floors) + 28.0f;
    const Vector3 center{spec_.center.x, totalH * 0.5f, spec_.center.z};
    const float radius = std::sqrt(spec_.halfX * spec_.halfX +
                                   spec_.halfZ * spec_.halfZ +
                                   (totalH * 0.5f) * (totalH * 0.5f)) + 8.0f;
    if (Vector3Distance(cameraPos, center) > LightingSystem::kFogEnd + radius) return;
    if (frustum != nullptr && !frustum->intersectsSphere(center, radius)) return;

    ensureStaticCache();
    if (staticCache_) {
        for (int s = 0; s < kSurfaceKindCount; ++s) {
            if (staticCache_->meshes[s].vertexCount > 0) {
                lighting.queueStaticCubeMesh(staticCache_->meshes[s],
                                             static_cast<SurfaceKind>(s));
            }
        }
    }
}
