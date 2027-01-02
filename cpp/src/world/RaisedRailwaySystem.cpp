#include "world/RaisedRailwaySystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "math/Geom.hpp"

namespace {
constexpr Color kViaductSteel{58, 64, 74, 255};
constexpr Color kTrussDark{44, 50, 58, 255};
constexpr Color kBallastConcrete{106, 108, 112, 255};
constexpr Color kSleeperWood{82, 76, 68, 255};
constexpr Color kRailSteel{182, 192, 206, 255};
constexpr Color kPierConcrete{116, 120, 126, 255};
constexpr Color kPierPlinth{90, 94, 100, 255};
constexpr Color kCatwalkSteel{74, 82, 92, 255};
constexpr Color kHazardYellow{218, 172, 42, 255};
constexpr Color kSignalGreen{68, 245, 138, 255};
constexpr Color kSignalAmber{255, 178, 56, 255};
constexpr Color kTrainBody{52, 62, 78, 255};
constexpr Color kTrainAccent{208, 92, 42, 255};
constexpr Color kTrainHeadlight{160, 238, 255, 255};
constexpr Color kTrainTail{255, 56, 48, 255};
constexpr Color kReactorCyan{74, 224, 255, 255};

Vector3 aabbNormalAt(const BoundingBox& box, const Vector3& pt) {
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
}  // namespace

RaisedRailwaySystem::~RaisedRailwaySystem() { sections_.clear(); }

void RaisedRailwaySystem::shutdown(LightingSystem* /*lighting*/) {
    sections_.clear();
    cacheBuilt_ = false;
    solids_.clear();
    staticVisuals_.clear();
    signalPositions_.clear();
    spec_.enabled = false;
}

void RaisedRailwaySystem::configure(const RaisedRailwaySpec& spec,
                                    LightingSystem* lighting) {
    shutdown(lighting);
    spec_ = spec;
    if (!spec_.enabled) return;
    buildGeometry();
}

void RaisedRailwaySystem::buildGeometry() {
    const float xMin = spec_.xMin;
    const float xMax = spec_.xMax;
    const float spanLen = xMax - xMin;
    const float midX = (xMin + xMax) * 0.5f;
    const float rz = spec_.z;
    const float halfW = spec_.width * 0.5f;  // 7.0u
    const float yBot = spec_.deckBottom;     // 20.4u
    const float yTop = spec_.deckTop;        // 22.8u
    compoundBounds_ = BoundingBox{
        Vector3{xMin - 4.0f, -0.5f, rz - halfW - 4.0f},
        Vector3{xMax + 4.0f, yTop + 11.0f, rz + halfW + 4.0f}};

    const auto addVis = [&](const Vector3& center, const Vector3& size, Color col,
                            SurfaceKind surf, float yaw = 0.0f, float pitch = 0.0f,
                            float roll = 0.0f, float taper = 1.0f,
                            bool emissive = false) {
        staticVisuals_.push_back(
            VisualBox{center, size, col, surf, yaw, pitch, roll, taper, emissive});
    };

    // 1. Walkable elevated deck solid box (walkableTop + ceilingBlock, never blocks ground nav).
    solids_.push_back(SolidBox{
        Vector3{xMin, yBot, rz - halfW},
        Vector3{xMax, yTop, rz + halfW},
        /*blocksNav=*/false, /*walkableTop=*/true, /*ceilingBlock=*/true});

    // Concrete railbed deck slab (split into 60u chunks for clean texture UVs).
    constexpr float kDeckChunk = 60.0f;
    for (float x0 = xMin; x0 < xMax - 0.5f; x0 += kDeckChunk) {
        const float x1 = std::min(xMax, x0 + kDeckChunk);
        const float cx = (x0 + x1) * 0.5f;
        const float len = x1 - x0;
        // Concrete ballast bed (y = 22.0 .. 22.8).
        addVis(Vector3{cx, yTop - 0.40f, rz}, Vector3{len, 0.80f, spec_.width - 1.2f},
               kBallastConcrete, SurfaceKind::Concrete);
        // Steel lower girder chords & central box spine (y = 20.4 .. 22.0).
        addVis(Vector3{cx, yBot + 0.50f, rz}, Vector3{len, 1.00f, 3.8f},
               kTrussDark, SurfaceKind::Metal);
        for (const float side : {-1.0f, 1.0f}) {
            // Lower & upper longitudinal truss chords along north/south viaduct edges.
            addVis(Vector3{cx, yBot + 0.28f, rz + side * (halfW - 0.55f)},
                   Vector3{len, 0.56f, 0.90f}, kViaductSteel, SurfaceKind::Metal);
            addVis(Vector3{cx, yTop - 0.25f, rz + side * (halfW - 0.45f)},
                   Vector3{len, 0.50f, 0.95f}, kViaductSteel, SurfaceKind::Metal);
            // Outer maintenance safety handrail + parapet toe-board.
            addVis(Vector3{cx, yTop + 0.55f, rz + side * (halfW - 0.18f)},
                   Vector3{len, 0.30f, 0.28f}, kCatwalkSteel, SurfaceKind::Metal);
            addVis(Vector3{cx, yTop + 1.15f, rz + side * (halfW - 0.18f)},
                   Vector3{len, 0.16f, 0.18f}, kHazardYellow, SurfaceKind::Metal);
        }

        // Four continuous polished steel rails (2 parallel tracks at z = +/-3.0u).
        for (const float trackOff : {-3.0f, 3.0f}) {
            for (const float railOff : {-0.95f, 0.95f}) {
                addVis(Vector3{cx, yTop + 0.18f, rz + trackOff + railOff},
                       Vector3{len, 0.24f, 0.18f}, kRailSteel, SurfaceKind::Metal);
            }
        }
        // Center electrified third-rail power bus.
        addVis(Vector3{cx, yTop + 0.20f, rz}, Vector3{len, 0.22f, 0.32f},
               kHazardYellow, SurfaceKind::Metal);
    }

    // 2. Steel Warren-truss web struts & transverse floor crossbeams every 10u.
    constexpr float kTrussStep = 10.0f;
    for (float x = xMin + 5.0f; x <= xMax - 5.0f; x += kTrussStep) {
        addVis(Vector3{x, yBot + 0.85f, rz},
               Vector3{0.65f, 1.35f, spec_.width - 0.8f}, kTrussDark, SurfaceKind::Metal);
        for (const float side : {-1.0f, 1.0f}) {
            // Vertical truss web post + handrail stanchion.
            addVis(Vector3{x, yBot + 1.20f, rz + side * (halfW - 0.52f)},
                   Vector3{0.46f, 2.20f, 0.46f}, kViaductSteel, SurfaceKind::Metal);
            addVis(Vector3{x, yTop + 0.62f, rz + side * (halfW - 0.18f)},
                   Vector3{0.20f, 1.24f, 0.20f}, kCatwalkSteel, SurfaceKind::Metal);
            // Angled steel truss diagonal brace along viaduct face.
            addVis(Vector3{x + kTrussStep * 0.5f, yBot + 1.15f, rz + side * (halfW - 0.52f)},
                   Vector3{kTrussStep * 0.72f, 0.32f, 0.30f}, kTrussDark,
                   SurfaceKind::Metal, 0.0f, 0.0f,
                   ((static_cast<int>(std::lround(x / kTrussStep)) & 1) == 0) ? 0.24f : -0.24f);
        }
    }

    // 3. Weathered concrete railroad sleepers/ties under both tracks (every 3.4u).
    for (float x = xMin + 2.0f; x <= xMax - 2.0f; x += 3.4f) {
        for (const float trackOff : {-3.0f, 3.0f}) {
            addVis(Vector3{x, yTop + 0.06f, rz + trackOff},
                   Vector3{0.46f, 0.12f, 2.85f}, kSleeperWood, SurfaceKind::Concrete);
        }
    }

    // 4. Overhead electrified catenary portal gantries & power wire spans every 56u.
    constexpr float kGantryStep = 56.0f;
    const float portalH = 8.4f;
    const float wireY = yTop + portalH - 0.9f;
    for (float x = xMin + 28.0f; x <= xMax - 28.0f; x += kGantryStep) {
        for (const float side : {-1.0f, 1.0f}) {
            addVis(Vector3{x, yTop + portalH * 0.5f, rz + side * (halfW - 0.45f)},
                   Vector3{0.62f, portalH, 0.62f}, kViaductSteel, SurfaceKind::Metal);
        }
        // Overhead cross-beam spanning both tracks.
        addVis(Vector3{x, yTop + portalH, rz},
               Vector3{0.68f, 0.68f, spec_.width + 0.4f}, kViaductSteel,
               SurfaceKind::Metal);
        // Track signal light mast & glowing green/amber signal lenses.
        const bool alt = (static_cast<int>(std::lround((x - xMin) / kGantryStep)) & 1) != 0;
        const Color sigCol = alt ? kSignalAmber : kSignalGreen;
        addVis(Vector3{x, yTop + portalH - 1.35f, rz - 3.0f},
               Vector3{0.70f, 0.90f, 0.55f}, kTrussDark, SurfaceKind::Metal);
        addVis(Vector3{x + 0.40f, yTop + portalH - 1.35f, rz - 3.0f},
               Vector3{0.16f, 0.42f, 0.42f}, sigCol, SurfaceKind::Default,
               0.0f, 0.0f, 0.0f, 1.0f, /*emissive=*/true);
        addVis(Vector3{x - 0.40f, yTop + portalH - 1.35f, rz + 3.0f},
               Vector3{0.16f, 0.42f, 0.42f}, kSignalGreen, SurfaceKind::Default,
               0.0f, 0.0f, 0.0f, 1.0f, /*emissive=*/true);
        signalPositions_.push_back(Vector3{x, yTop + portalH - 1.35f, rz});
    }
    // Overhead catenary power wires above both parallel tracks.
    for (float x0 = xMin; x0 < xMax - 0.5f; x0 += kDeckChunk) {
        const float x1 = std::min(xMax, x0 + kDeckChunk);
        const float cx = (x0 + x1) * 0.5f;
        const float len = x1 - x0;
        for (const float trackOff : {-3.0f, 3.0f}) {
            addVis(Vector3{cx, wireY, rz + trackOff}, Vector3{len, 0.10f, 0.10f},
                   kRailSteel, SurfaceKind::Metal);
        }
    }

    // 5. Heavy Twin-Column Concrete/Steel Trestle Support Piers at validated X coords.
    const float capH = 1.9f;
    const float colTop = yBot - capH;
    for (float px : spec_.pierXs) {
        // Hammerhead concrete pier cap spanning under the steel girders.
        addVis(Vector3{px, yBot - capH * 0.5f, rz},
               Vector3{2.8f, capH, spec_.width - 0.6f}, kPierConcrete,
               SurfaceKind::Concrete, 0.0f, 0.0f, 0.0f, 0.90f);
        // Mid-height steel cross-tie brace joining the twin columns.
        addVis(Vector3{px, colTop * 0.52f, rz},
               Vector3{1.1f, 1.3f, 8.2f}, kTrussDark, SurfaceKind::Metal);

        for (const float side : {-1.0f, 1.0f}) {
            const float pz = rz + side * 4.3f;
            // Flared concrete base plinth (ground-level obstacle).
            addVis(Vector3{px, 0.85f, pz}, Vector3{3.1f, 1.70f, 3.1f},
                   kPierPlinth, SurfaceKind::Concrete, 0.0f, 0.0f, 0.0f, 0.80f);
            // Main reinforced column shaft.
            addVis(Vector3{px, 1.70f + (colTop - 1.70f) * 0.5f, pz},
                   Vector3{2.1f, colTop - 1.70f, 2.1f}, kPierConcrete,
                   SurfaceKind::Concrete);
            // Hazard warning band near street level.
            addVis(Vector3{px, 2.4f, pz}, Vector3{2.18f, 0.42f, 2.18f},
                   kHazardYellow, SurfaceKind::Default);

            // Solid collision box for the pier column & base plinth.
            solids_.push_back(SolidBox{
                Vector3{px - 1.45f, 0.0f, pz - 1.45f},
                Vector3{px + 1.45f, yBot, pz + 1.45f},
                /*blocksNav=*/true, /*walkableTop=*/false, /*ceilingBlock=*/false});
        }
    }

    // 6. Reinforced end-portal viaduct abutments anchoring into East & West walls.
    for (const float endX : {xMin + 2.5f, xMax - 2.5f}) {
        addVis(Vector3{endX, yTop * 0.5f, rz}, Vector3{5.0f, yTop, spec_.width + 2.0f},
               kPierPlinth, SurfaceKind::Concrete);
        addVis(Vector3{endX, yTop + 4.8f, rz}, Vector3{4.6f, 9.6f, spec_.width + 2.4f},
               kTrussDark, SurfaceKind::Metal);
        solids_.push_back(SolidBox{
            Vector3{endX - 2.5f, 0.0f, rz - halfW - 1.0f},
            Vector3{endX + 2.5f, yTop + 9.6f, rz + halfW + 1.0f},
            /*blocksNav=*/true, /*walkableTop=*/false, /*ceilingBlock=*/false});
    }
    (void)spanLen;
    (void)midX;
}

void RaisedRailwaySystem::ensureStaticCache() const {
    if (cacheBuilt_ || staticVisuals_.empty()) return;
    cacheBuilt_ = true;

    struct MeshAccum {
        std::vector<float> pos;
        std::vector<float> nrm;
        std::vector<float> uv;
        std::vector<unsigned char> col;
        std::vector<unsigned short> idx;
    };
    struct SectionAccum {
        MeshAccum acc[kSurfaceKindCount];
        Vector3 bMin{1e30f, 1e30f, 1e30f};
        Vector3 bMax{-1e30f, -1e30f, -1e30f};
        bool any = false;
    };
    std::vector<SectionAccum> secAcc(kSectionCount);
    const float spanX = std::max(1.0f, spec_.xMax - spec_.xMin);

    Vector3 p[LightingSystem::kCubeVertexCount];
    Vector3 n[LightingSystem::kCubeVertexCount];
    Vector2 t[LightingSystem::kCubeVertexCount];

    for (const VisualBox& vb : staticVisuals_) {
        const float u = (vb.center.x - spec_.xMin) / spanX;
        const int secIdx = std::clamp(static_cast<int>(std::floor(u * kSectionCount)),
                                      0, kSectionCount - 1);
        SectionAccum& sa = secAcc[static_cast<size_t>(secIdx)];
        const int si = static_cast<int>(vb.surface);
        MeshAccum& a = sa.acc[si];
        if (a.pos.size() / 3 + LightingSystem::kCubeVertexCount >= 65500) continue;

        const bool groundSeated =
            vb.pitch == 0.0f && vb.roll == 0.0f &&
            (vb.center.y - vb.size.y * 0.5f) <= 0.12f;
        const uint8_t mask = groundSeated ? LightingSystem::kFaceNoBottom
                                          : LightingSystem::kFaceAll;
        const float tile = LightingSystem::tileSizeFor(vb.surface);
        const int vCount = LightingSystem::writeCubeVerticesMasked(
            vb.center, vb.size, vb.yaw, vb.pitch, vb.roll, tile, vb.taper,
            mask, p, n, t);
        if (vCount <= 0) continue;

        const unsigned short base = static_cast<unsigned short>(a.pos.size() / 3);
        const unsigned char alpha = vb.emissive ? 0 : vb.color.a;
        for (int i = 0; i < vCount; ++i) {
            a.pos.push_back(p[i].x);
            a.pos.push_back(p[i].y);
            a.pos.push_back(p[i].z);
            a.nrm.push_back(n[i].x);
            a.nrm.push_back(n[i].y);
            a.nrm.push_back(n[i].z);
            a.uv.push_back(t[i].x);
            a.uv.push_back(t[i].y);
            a.col.push_back(vb.color.r);
            a.col.push_back(vb.color.g);
            a.col.push_back(vb.color.b);
            a.col.push_back(alpha);
            sa.bMin.x = std::min(sa.bMin.x, p[i].x);
            sa.bMin.y = std::min(sa.bMin.y, p[i].y);
            sa.bMin.z = std::min(sa.bMin.z, p[i].z);
            sa.bMax.x = std::max(sa.bMax.x, p[i].x);
            sa.bMax.y = std::max(sa.bMax.y, p[i].y);
            sa.bMax.z = std::max(sa.bMax.z, p[i].z);
            sa.any = true;
        }
        const int faces = vCount / 4;
        for (int f = 0; f < faces; ++f) {
            const unsigned short fb = static_cast<unsigned short>(base + f * 4);
            a.idx.push_back(fb);
            a.idx.push_back(static_cast<unsigned short>(fb + 1));
            a.idx.push_back(static_cast<unsigned short>(fb + 2));
            a.idx.push_back(fb);
            a.idx.push_back(static_cast<unsigned short>(fb + 2));
            a.idx.push_back(static_cast<unsigned short>(fb + 3));
        }
    }

    sections_.clear();
    sections_.reserve(kSectionCount);
    for (SectionAccum& sa : secAcc) {
        if (!sa.any) continue;
        StaticSection sec;
        sec.boundsMin = sa.bMin;
        sec.boundsMax = sa.bMax;
        sec.boundsCenter = Vector3Scale(Vector3Add(sa.bMin, sa.bMax), 0.5f);
        sec.boundsRadius =
            Vector3Length(Vector3Scale(Vector3Subtract(sa.bMax, sa.bMin), 0.5f));
        auto cache = std::make_unique<StaticCubeMeshCache>();
        for (int si = 0; si < kSurfaceKindCount; ++si) {
            const MeshAccum& a = sa.acc[si];
            const int vertices = static_cast<int>(a.pos.size() / 3);
            const int triangles = static_cast<int>(a.idx.size() / 3);
            if (vertices == 0 || triangles == 0) continue;
            Mesh mesh{};
            mesh.vertexCount = vertices;
            mesh.triangleCount = triangles;
            mesh.vertices = static_cast<float*>(
                RL_MALLOC(static_cast<size_t>(vertices) * 3 * sizeof(float)));
            mesh.normals = static_cast<float*>(
                RL_MALLOC(static_cast<size_t>(vertices) * 3 * sizeof(float)));
            mesh.texcoords = static_cast<float*>(
                RL_MALLOC(static_cast<size_t>(vertices) * 2 * sizeof(float)));
            mesh.colors = static_cast<unsigned char*>(
                RL_MALLOC(static_cast<size_t>(vertices) * 4 * sizeof(unsigned char)));
            mesh.indices = static_cast<unsigned short*>(
                RL_MALLOC(static_cast<size_t>(triangles) * 3 * sizeof(unsigned short)));
            std::memcpy(mesh.vertices, a.pos.data(),
                        static_cast<size_t>(vertices) * 3 * sizeof(float));
            std::memcpy(mesh.normals, a.nrm.data(),
                        static_cast<size_t>(vertices) * 3 * sizeof(float));
            std::memcpy(mesh.texcoords, a.uv.data(),
                        static_cast<size_t>(vertices) * 2 * sizeof(float));
            std::memcpy(mesh.colors, a.col.data(),
                        static_cast<size_t>(vertices) * 4 * sizeof(unsigned char));
            std::memcpy(mesh.indices, a.idx.data(),
                        static_cast<size_t>(triangles) * 3 * sizeof(unsigned short));
            UploadMesh(&mesh, false);
            RL_FREE(mesh.vertices);  mesh.vertices = nullptr;
            RL_FREE(mesh.normals);   mesh.normals = nullptr;
            RL_FREE(mesh.texcoords); mesh.texcoords = nullptr;
            RL_FREE(mesh.colors);    mesh.colors = nullptr;
            cache->meshes[si] = mesh;
        }
        sec.cache = std::move(cache);
        sections_.push_back(std::move(sec));
    }
}

void RaisedRailwaySystem::collide(Vector3& pos, float radius, float bodyTop) const {
    if (!spec_.enabled) return;
    if (std::fabs(pos.z - spec_.z) > spec_.width * 0.5f + radius + 3.0f) return;
    for (const SolidBox& sb : solids_) {
        if (pos.y >= sb.max.y - 0.05f || pos.y + bodyTop <= sb.min.y + 0.05f) continue;
        const Vector3 center{(sb.min.x + sb.max.x) * 0.5f, 0.0f,
                             (sb.min.z + sb.max.z) * 0.5f};
        const Vector3 half{(sb.max.x - sb.min.x) * 0.5f, 0.0f,
                           (sb.max.z - sb.min.z) * 0.5f};
        if (sb.walkableTop &&
            geom::pointNearObbXz(pos, 0.0f, center, half, 0.0f)) {
            continue;
        }
        geom::pushOutCircleObbXz(pos, radius, center, half, 0.0f);
    }
}

bool RaisedRailwaySystem::isBlockedXZ(const Vector3& pos, float radius,
                                      float levelY, float bodyTop) const {
    if (!spec_.enabled) return false;
    if (std::fabs(pos.z - spec_.z) > spec_.width * 0.5f + radius + 3.0f) return false;
    for (const SolidBox& sb : solids_) {
        if (!sb.blocksNav) continue;
        if (levelY >= sb.max.y - 0.05f || levelY + bodyTop <= sb.min.y + 0.05f) continue;
        const Vector3 center{(sb.min.x + sb.max.x) * 0.5f, 0.0f,
                             (sb.min.z + sb.max.z) * 0.5f};
        const Vector3 half{(sb.max.x - sb.min.x) * 0.5f, 0.0f,
                           (sb.max.z - sb.min.z) * 0.5f};
        if (geom::pointNearObbXz(pos, radius, center, half, 0.0f)) return true;
    }
    return false;
}

float RaisedRailwaySystem::groundHeight(const Vector3& pos, float bodyY,
                                        float stepUp) const {
    if (!spec_.enabled) return 0.0f;
    if (pos.x < spec_.xMin - 0.25f || pos.x > spec_.xMax + 0.25f) return 0.0f;
    if (std::fabs(pos.z - spec_.z) > spec_.width * 0.5f + 0.25f) return 0.0f;
    if (spec_.deckTop <= bodyY + stepUp + 1e-4f) return spec_.deckTop;
    return 0.0f;
}

float RaisedRailwaySystem::ceilingAbove(const Vector3& pos, float fromY) const {
    if (!spec_.enabled) return 1e30f;
    if (fromY >= spec_.deckBottom) return 1e30f;
    if (pos.x < spec_.xMin - 0.25f || pos.x > spec_.xMax + 0.25f) return 1e30f;
    if (std::fabs(pos.z - spec_.z) > spec_.width * 0.5f + 0.25f) return 1e30f;
    return spec_.deckBottom;
}

bool RaisedRailwaySystem::rayHit(const Ray& ray, float maxDistance,
                                 float& hitDistOut, Vector3* normalOut) const {
    if (!spec_.enabled || maxDistance <= 0.0f) return false;
    if (geom::rayAabb(ray.position, ray.direction, compoundBounds_, maxDistance) < 0.0f) {
        return false;
    }
    bool hit = false;
    float bestT = maxDistance;
    Vector3 bestN{0.0f, 1.0f, 0.0f};
    for (const SolidBox& sb : solids_) {
        const BoundingBox box{sb.min, sb.max};
        const float t = geom::rayAabb(ray.position, ray.direction, box, bestT);
        if (t >= 0.0f && t < bestT) {
            hit = true;
            bestT = t;
            if (normalOut != nullptr) {
                const Vector3 pt = Vector3Add(ray.position, Vector3Scale(ray.direction, t));
                bestN = aabbNormalAt(box, pt);
            }
        }
    }
    if (hit) {
        hitDistOut = bestT;
        if (normalOut != nullptr) *normalOut = bestN;
    }
    return hit;
}

void RaisedRailwaySystem::draw(const LightingSystem& lighting,
                               const geom::Frustum* frustum,
                               const Vector3& cameraPos,
                               float timeSec) const {
    if (!spec_.enabled) return;
    // Fast global Z-band range reject: skips the entire south viaduct when far away.
    const float maxFog = lighting.activeCullRange(20.0f);
    if (std::fabs(cameraPos.z - spec_.z) > maxFog + spec_.width * 0.5f) return;

    if (!lighting.isShadowPass()) ensureStaticCache();
    const float fogSq = maxFog * maxFog;
    for (const StaticSection& sec : sections_) {
        if (!sec.cache) continue;
        const Vector3 clamped{
            std::clamp(cameraPos.x, sec.boundsMin.x, sec.boundsMax.x),
            std::clamp(cameraPos.y, sec.boundsMin.y, sec.boundsMax.y),
            std::clamp(cameraPos.z, sec.boundsMin.z, sec.boundsMax.z),
        };
        if (Vector3DistanceSqr(cameraPos, clamped) > fogSq) continue;
        if (frustum != nullptr &&
            !frustum->intersectsSphere(sec.boundsCenter, sec.boundsRadius)) {
            continue;
        }
        for (int si = 0; si < kSurfaceKindCount; ++si) {
            if (sec.cache->meshes[si].vertexCount > 0) {
                lighting.queueStaticCubeMesh(sec.cache->meshes[si],
                                             static_cast<SurfaceKind>(si));
            }
        }
    }

    // Animated futuristic armored freight train gliding smoothly E -> W along
    // the south viaduct track (wraps cleanly past East/West end portals).
    const float span = std::max(100.0f, spec_.xMax - spec_.xMin);
    const float travel = std::fmod(timeSec * 36.0f + span * 0.35f, span + 180.0f);
    const float leadX = spec_.xMin - 90.0f + travel;
    const float trackZ = spec_.z - 3.0f;
    const float baseY = spec_.deckTop + 0.35f;

    constexpr int kCars = 4;
    constexpr float kCarLen = 19.0f;
    constexpr float kCarGap = 2.0f;
    for (int c = 0; c < kCars; ++c) {
        const float cx = leadX - static_cast<float>(c) * (kCarLen + kCarGap);
        if (cx < spec_.xMin + 8.0f || cx > spec_.xMax - 8.0f) continue;
        const Vector3 carPos{cx, baseY + 2.1f, trackZ};
        if (Vector3DistanceSqr(cameraPos, carPos) >
            LightingSystem::kFogEnd * LightingSystem::kFogEnd) {
            continue;
        }
        if (frustum != nullptr && !frustum->intersectsSphere(carPos, 14.0f)) continue;

        // Armored carriage hull + slanted roof cap.
        lighting.drawCube(carPos, Vector3{kCarLen, 3.6f, 3.6f}, kTrainBody, 0.0f,
                          false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal, 0.88f);
        lighting.drawCube(Vector3{cx, baseY + 4.15f, trackZ},
                          Vector3{kCarLen - 1.4f, 0.65f, 2.7f}, kTrussDark, 0.0f,
                          false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal, 0.78f);
        // Side hazard accent trim stripe.
        lighting.drawCube(Vector3{cx, baseY + 1.55f, trackZ},
                          Vector3{kCarLen + 0.08f, 0.45f, 3.72f}, kTrainAccent, 0.0f,
                          false, 1.0f, 0.0f, 0.0f, SurfaceKind::Metal);
        // Glowing cyan reactor cargo core strip along both sides.
        lighting.drawCube(Vector3{cx, baseY + 2.65f, trackZ},
                          Vector3{kCarLen * 0.62f, 0.55f, 3.74f}, kReactorCyan, 0.0f,
                          true, 1.4f);

        if (c == 0) {
            // Slanted armored locomotive nose + twin glowing cyan headlights.
            lighting.drawCube(Vector3{cx + kCarLen * 0.5f + 1.5f, baseY + 1.85f, trackZ},
                              Vector3{3.2f, 3.1f, 3.4f}, kTrainAccent, 0.0f, false,
                              1.0f, 0.0f, 0.0f, SurfaceKind::Metal, 0.65f);
            lighting.drawCube(Vector3{cx + kCarLen * 0.5f + 3.15f, baseY + 1.9f, trackZ},
                              Vector3{0.25f, 0.75f, 2.4f}, kTrainHeadlight, 0.0f, true,
                              1.8f);
        } else if (c == kCars - 1) {
            // Red rear marker beacon.
            lighting.drawCube(Vector3{cx - kCarLen * 0.5f - 0.12f, baseY + 2.1f, trackZ},
                              Vector3{0.22f, 0.60f, 2.2f}, kTrainTail, 0.0f, true, 1.6f);
        }
    }
}
