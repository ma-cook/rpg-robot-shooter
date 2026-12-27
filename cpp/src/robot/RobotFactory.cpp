#include "robot/RobotFactory.hpp"

#include <array>

#include "math/Geom.hpp"

namespace {

/**
 * Height of the neck band between the upper torso top face and the head base.
 */
float neckSpan(const RobotBuild& build) {
    const float torsoTopFaceY =
        build.legHeight + build.torsoBottomHeight + build.torsoTopHeight;
    return std::max(0.05f, build.headY - build.headHeight * 0.5f - torsoTopFaceY);
}

/**
 * Lightweight procedural mesh accumulator: combines multiple sleek beveled,
 * lofted, cylindrical, and spherical armor primitives into a single uploaded
 * raylib Mesh so each articulated bone renders in 1-2 draw calls with zero
 * floating seams.
 */
struct MeshBuilder {
    std::vector<float> vertices;
    std::vector<float> normals;
    std::vector<float> uvs;
    std::vector<unsigned short> indices;

    static Vector3 rotateVec(const Vector3& v, float rx, float ry, float rz) {
        Vector3 p = v;
        if (rx != 0.0f) {
            const float c = std::cos(rx), s = std::sin(rx);
            const float y = p.y * c - p.z * s;
            const float z = p.y * s + p.z * c;
            p.y = y;
            p.z = z;
        }
        if (rz != 0.0f) {
            const float c = std::cos(rz), s = std::sin(rz);
            const float x = p.x * c - p.y * s;
            const float y = p.x * s + p.y * c;
            p.x = x;
            p.y = y;
        }
        if (ry != 0.0f) {
            const float c = std::cos(ry), s = std::sin(ry);
            const float x = p.x * c + p.z * s;
            const float z = -p.x * s + p.z * c;
            p.x = x;
            p.z = z;
        }
        return p;
    }

    unsigned short pushVertex(const Vector3& p, const Vector3& n, float u, float v) {
        const unsigned short idx = static_cast<unsigned short>(vertices.size() / 3);
        vertices.push_back(p.x);
        vertices.push_back(p.y);
        vertices.push_back(p.z);
        normals.push_back(n.x);
        normals.push_back(n.y);
        normals.push_back(n.z);
        uvs.push_back(u);
        uvs.push_back(v);
        return idx;
    }

    void addTri(const Vector3& a, const Vector3& b, const Vector3& c,
                const Vector3& na, const Vector3& nb, const Vector3& nc,
                Vector2 ua = {0.0f, 0.0f}, Vector2 ub = {1.0f, 0.0f},
                Vector2 uc = {1.0f, 1.0f}) {
        const unsigned short ia = pushVertex(a, na, ua.x, ua.y);
        const unsigned short ib = pushVertex(b, nb, ub.x, ub.y);
        const unsigned short ic = pushVertex(c, nc, uc.x, uc.y);
        indices.push_back(ia);
        indices.push_back(ib);
        indices.push_back(ic);
    }

    void addFlatQuad(const Vector3& a, const Vector3& b, const Vector3& c,
                     const Vector3& d) {
        Vector3 n = Vector3CrossProduct(Vector3Subtract(b, a), Vector3Subtract(c, a));
        const float len = Vector3Length(n);
        if (len > 1e-6f) n = Vector3Scale(n, 1.0f / len);
        else n = Vector3{0.0f, 1.0f, 0.0f};
        const unsigned short ia = pushVertex(a, n, 0.0f, 0.0f);
        const unsigned short ib = pushVertex(b, n, 1.0f, 0.0f);
        const unsigned short ic = pushVertex(c, n, 1.0f, 1.0f);
        const unsigned short id = pushVertex(d, n, 0.0f, 1.0f);
        indices.push_back(ia);
        indices.push_back(ib);
        indices.push_back(ic);
        indices.push_back(ia);
        indices.push_back(ic);
        indices.push_back(id);
    }

    struct LoftRing {
        float y = 0.0f;
        float rx = 0.5f;
        float rz = 0.5f;
        float offsetX = 0.0f;
        float offsetZ = 0.0f;
        /** Corner chamfer fraction (0.04 = razor-sharp box, 0.25 = armored octagon). */
        float chamfer = 0.16f;
    };

    /**
     * Add a crisp hard-surface chamfered-rectangle armor hull along local Y
     * (8-vertex octagonal cross-section with flat armor planes and sharp 45-deg
     * beveled corners — zero soft organic curves).
     */
    void addChamferedHull(const std::vector<LoftRing>& rings,
                          const Vector3& offset = {0.0f, 0.0f, 0.0f},
                          float rx = 0.0f, float ry = 0.0f, float rz = 0.0f) {
        if (rings.size() < 2) return;
        constexpr int kVerts = 8;
        const size_t ringCount = rings.size();
        std::vector<std::array<Vector3, kVerts>> pts(ringCount);

        for (size_t r = 0; r < ringCount; ++r) {
            const LoftRing& ring = rings[r];
            const float c = std::clamp(ring.chamfer, 0.02f, 0.45f);
            const float ex = ring.rx;
            const float ez = ring.rz;
            const float ix = ex * (1.0f - c);
            const float iz = ez * (1.0f - c);
            // Clockwise in XZ (+X toward +Z) so side quads wind CCW outward.
            const float vx[kVerts] = {ex, ix, -ix, -ex, -ex, -ix, ix, ex};
            const float vz[kVerts] = {iz, ez, ez, iz, -iz, -ez, -ez, -iz};
            for (int s = 0; s < kVerts; ++s) {
                const Vector3 local{ring.offsetX + vx[s], ring.y, ring.offsetZ + vz[s]};
                pts[r][static_cast<size_t>(s)] =
                    Vector3Add(offset, rotateVec(local, rx, ry, rz));
            }
        }

        for (size_t r = 0; r + 1 < ringCount; ++r) {
            for (int s = 0; s < kVerts; ++s) {
                const int sn = (s + 1) % kVerts;
                addFlatQuad(pts[r][static_cast<size_t>(sn)],
                            pts[r][static_cast<size_t>(s)],
                            pts[r + 1][static_cast<size_t>(s)],
                            pts[r + 1][static_cast<size_t>(sn)]);
            }
        }

        // Bottom cap (-Y) and Top cap (+Y).
        {
            const LoftRing& bot = rings.front();
            const Vector3 center = Vector3Add(
                offset, rotateVec(Vector3{bot.offsetX, bot.y, bot.offsetZ}, rx, ry, rz));
            const Vector3 n = rotateVec(Vector3{0.0f, -1.0f, 0.0f}, rx, ry, rz);
            for (int s = 0; s < kVerts; ++s) {
                const int sn = (s + 1) % kVerts;
                addTri(center, pts[0][static_cast<size_t>(s)],
                       pts[0][static_cast<size_t>(sn)], n, n, n);
            }
        }
        {
            const LoftRing& top = rings.back();
            const Vector3 center = Vector3Add(
                offset, rotateVec(Vector3{top.offsetX, top.y, top.offsetZ}, rx, ry, rz));
            const Vector3 n = rotateVec(Vector3{0.0f, 1.0f, 0.0f}, rx, ry, rz);
            for (int s = 0; s < kVerts; ++s) {
                const int sn = (s + 1) % kVerts;
                addTri(center, pts.back()[static_cast<size_t>(sn)],
                       pts.back()[static_cast<size_t>(s)], n, n, n);
            }
        }
    }

    /**
     * Add a razor-sharp 4-sided tapered trapezoidal armor plate / wedge
     * (8 vertices, 6 crisp flat-shaded quad faces) for sloped glacis armor,
     * shoulder shields, knee blades, and mech claws.
     */
    void addArmorWedge(const Vector3& center, float botW, float botD,
                       float topW, float topD, float height,
                       float topOffX = 0.0f, float topOffZ = 0.0f,
                       float rx = 0.0f, float ry = 0.0f, float rz = 0.0f) {
        const float hy = height * 0.5f;
        const float bx = botW * 0.5f;
        const float bz = botD * 0.5f;
        const float tx = topW * 0.5f;
        const float tz = topD * 0.5f;
        const auto xform = [&](float x, float y, float z) {
            return Vector3Add(center, rotateVec(Vector3{x, y, z}, rx, ry, rz));
        };
        const Vector3 b0 = xform(bx, -hy, bz);
        const Vector3 b1 = xform(-bx, -hy, bz);
        const Vector3 b2 = xform(-bx, -hy, -bz);
        const Vector3 b3 = xform(bx, -hy, -bz);
        const Vector3 t0 = xform(topOffX + tx, hy, topOffZ + tz);
        const Vector3 t1 = xform(topOffX - tx, hy, topOffZ + tz);
        const Vector3 t2 = xform(topOffX - tx, hy, topOffZ - tz);
        const Vector3 t3 = xform(topOffX + tx, hy, topOffZ - tz);
        // Outward-facing CCW quads.
        addFlatQuad(b1, b0, t0, t1);  // +Z front
        addFlatQuad(b2, b1, t1, t2);  // -X left
        addFlatQuad(b3, b2, t2, t3);  // -Z back
        addFlatQuad(b0, b3, t3, t0);  // +X right
        addFlatQuad(t0, t3, t2, t1);  // +Y top
        addFlatQuad(b0, b1, b2, b3);  // -Y bottom
    }

    /** Add a sharp-edged beveled armor block at `center`. */
    void addBevelBox(const Vector3& center, const Vector3& size, float bevelFrac = 0.10f,
                     float rx = 0.0f, float ry = 0.0f, float rz = 0.0f) {
        const float hx = size.x * 0.5f;
        const float hy = size.y * 0.5f;
        const float hz = size.z * 0.5f;
        const float b = std::clamp(bevelFrac, 0.03f, 0.25f);
        const float yIn = hy * (1.0f - b);
        addChamferedHull({
            {-hy, hx * (1.0f - b * 0.6f), hz * (1.0f - b * 0.6f), 0.0f, 0.0f, b},
            {-yIn, hx, hz, 0.0f, 0.0f, b},
            {yIn, hx, hz, 0.0f, 0.0f, b},
            {hy, hx * (1.0f - b * 0.6f), hz * (1.0f - b * 0.6f), 0.0f, 0.0f, b},
        }, center, rx, ry, rz);
    }

    /** Add a flat-shaded faceted mechanical drum / piston (hexagonal or octagonal). */
    void addHexDrum(const Vector3& center, float rBottom, float rTop, float height,
                    int slices = 6, float rx = 0.0f, float ry = 0.0f,
                    float rz = 0.0f) {
        if (slices < 3) return;
        const float hy = height * 0.5f;
        std::vector<Vector3> bot(static_cast<size_t>(slices));
        std::vector<Vector3> top(static_cast<size_t>(slices));
        for (int s = 0; s < slices; ++s) {
            const float angle = (2.0f * PI * (static_cast<float>(s) + 0.5f)) /
                                static_cast<float>(slices);
            const float ca = std::cos(angle);
            const float sa = std::sin(angle);
            bot[static_cast<size_t>(s)] =
                Vector3Add(center, rotateVec(Vector3{ca * rBottom, -hy, sa * rBottom}, rx, ry, rz));
            top[static_cast<size_t>(s)] =
                Vector3Add(center, rotateVec(Vector3{ca * rTop, hy, sa * rTop}, rx, ry, rz));
        }
        for (int s = 0; s < slices; ++s) {
            const int sn = (s + 1) % slices;
            addFlatQuad(bot[static_cast<size_t>(sn)], bot[static_cast<size_t>(s)],
                        top[static_cast<size_t>(s)], top[static_cast<size_t>(sn)]);
        }
        const Vector3 cBot = Vector3Add(center, rotateVec(Vector3{0.0f, -hy, 0.0f}, rx, ry, rz));
        const Vector3 nBot = rotateVec(Vector3{0.0f, -1.0f, 0.0f}, rx, ry, rz);
        const Vector3 cTop = Vector3Add(center, rotateVec(Vector3{0.0f, hy, 0.0f}, rx, ry, rz));
        const Vector3 nTop = rotateVec(Vector3{0.0f, 1.0f, 0.0f}, rx, ry, rz);
        for (int s = 0; s < slices; ++s) {
            const int sn = (s + 1) % slices;
            addTri(cBot, bot[static_cast<size_t>(s)], bot[static_cast<size_t>(sn)],
                   nBot, nBot, nBot);
            addTri(cTop, top[static_cast<size_t>(sn)], top[static_cast<size_t>(s)],
                   nTop, nTop, nTop);
        }
    }

    Mesh upload() const {
        Mesh mesh{};
        const int vCount = static_cast<int>(vertices.size() / 3);
        const int tCount = static_cast<int>(indices.size() / 3);
        if (vCount == 0 || tCount == 0) return mesh;
        mesh.vertexCount = vCount;
        mesh.triangleCount = tCount;
        mesh.vertices = static_cast<float*>(
            RL_MALLOC(static_cast<size_t>(vCount) * 3 * sizeof(float)));
        mesh.normals = static_cast<float*>(
            RL_MALLOC(static_cast<size_t>(vCount) * 3 * sizeof(float)));
        mesh.texcoords = static_cast<float*>(
            RL_MALLOC(static_cast<size_t>(vCount) * 2 * sizeof(float)));
        mesh.colors = static_cast<unsigned char*>(
            RL_MALLOC(static_cast<size_t>(vCount) * 4 * sizeof(unsigned char)));
        mesh.indices = static_cast<unsigned short*>(
            RL_MALLOC(static_cast<size_t>(tCount) * 3 * sizeof(unsigned short)));
        std::memcpy(mesh.vertices, vertices.data(),
                    static_cast<size_t>(vCount) * 3 * sizeof(float));
        std::memcpy(mesh.normals, normals.data(),
                    static_cast<size_t>(vCount) * 3 * sizeof(float));
        std::memcpy(mesh.texcoords, uvs.data(),
                    static_cast<size_t>(vCount) * 2 * sizeof(float));
        std::memset(mesh.colors, 255, static_cast<size_t>(vCount) * 4);
        std::memcpy(mesh.indices, indices.data(),
                    static_cast<size_t>(tCount) * 3 * sizeof(unsigned short));
        UploadMesh(&mesh, false);
        return mesh;
    }
};

/**
 * Scale every skeleton dimension of `build` by `k`, recomputing the derived
 * frame with the formulas both build profiles share. Giants: the standard
 * robot stands at the level-3 walking floor (~6.85u), the heavy at level 4
 * (~9.85u — the highway deck height).
 */
void scaleSkeleton(RobotBuild& build, float k) {
    build.legHeight *= k;
    build.legOffsetX *= k;
    build.thighLen *= k;
    build.thighWidth *= k;
    build.shinLen *= k;
    build.shinWidth *= k;
    build.footWidth *= k;
    build.footHeight *= k;
    build.footLength *= k;
    build.footForward *= k;
    build.torsoBottomHeight *= k;
    build.torsoTopHeight *= k;
    build.torsoWidth *= k;
    build.torsoDepth *= k;
    build.torsoTopWidth *= k;
    build.torsoTopDepth *= k;
    build.shoulderX *= k;
    build.shoulderY *= k;
    build.shoulderZ *= k;
    build.upperArmLen *= k;
    build.upperArmWidth *= k;
    build.lowerArmLen *= k;
    build.lowerArmWidth *= k;
    build.barrelLength *= k;
    build.headWidth *= k;
    build.headHeight *= k;
    build.headDepth *= k;
    build.radius *= k;
    build.torsoBottomY = build.legHeight + build.torsoBottomHeight * 0.5f;
    build.torsoTopY = build.legHeight + build.torsoBottomHeight +
                      build.torsoTopHeight * 0.5f;
    build.headY = build.legHeight + build.torsoBottomHeight + build.torsoTopHeight +
                  0.06f * k + build.headHeight * 0.5f;
    build.eyeHeight = build.headY;
    build.topHeight = build.headY + build.headHeight * 0.5f + 0.30f * k;
}

}  // namespace

struct RobotRig::SharedMeshes {
    Mesh thighBody{}, thighDetail{};
    Mesh shinBody{}, shinDetail{};
    Mesh footAccent{}, footDetail{};
    Mesh jointAccent{};
    Mesh torsoBottomBody{}, torsoBottomDetail{};
    Mesh torsoTopBody{}, torsoTopAccent{}, torsoTopDetail{};
    Mesh headBody{}, headAccent{}, headDetail{}, visor{};
    Mesh upperArmBody{}, upperArmDetail{};
    Mesh lowerArmBody{}, handAccent{}, handDetail{};
    Mesh gunBody{}, gunAccent{}, gunDetail{};
    Mesh gatlingBarrelsDetail{}, gatlingBarrelsAccent{};
    Mesh twoHandRifleBody{}, twoHandRifleAccent{}, twoHandRifleDetail{};
    Mesh shoulderCannonBody{}, shoulderCannonAccent{}, shoulderCannonDetail{};
    Mesh shoulderRocketBody{}, shoulderRocketAccent{}, shoulderRocketDetail{};
    Mesh shoulderRocketWarhead{};
    Mesh artilleryBody{}, artilleryAccent{}, artilleryDetail{};
    Mesh turretBaseDetail{};
    Mesh turretHeadBody{}, turretHeadAccent{}, turretHeadDetail{}, turretOptic{};

    explicit SharedMeshes(const RobotBuild& b) {
        const bool isLarge = b.robotClass == RobotClass::Large ||
                             b.robotClass == RobotClass::Titan;
        // --- Hard-Surface Mech Thigh (faceted angular armor + hydraulic frame) ---
        {
            MeshBuilder body, detail;
            const float hl = b.thighLen * 0.5f;
            const float r = b.thighWidth * 0.52f;
            // Core faceted octagonal mech leg block tapering sharply toward knee.
            body.addChamferedHull({
                {-hl, r * 0.68f, r * 0.78f, 0.0f, 0.0f, 0.18f},
                {-hl * 0.25f, r * 0.94f, r * 1.06f, 0.0f, r * 0.08f, 0.16f},
                {hl * 0.60f, r * 1.08f, r * 1.18f, 0.0f, r * 0.14f, 0.14f},
                {hl, r * 0.80f, r * 0.88f, 0.0f, 0.0f, 0.16f},
            });
            // Canted angular front thigh glacis armor plate.
            body.addArmorWedge(Vector3{0.0f, hl * 0.14f, r * 0.98f},
                               r * 1.25f, r * 0.36f, r * 1.48f, r * 0.44f,
                               b.thighLen * 0.68f, 0.0f, r * 0.10f, -0.08f, 0.0f, 0.0f);
            // Sharp outer armor flange plates.
            for (const float side : {-1.0f, 1.0f}) {
                body.addArmorWedge(Vector3{side * r * 1.02f, hl * 0.12f, 0.0f},
                                   r * 0.22f, r * 1.05f, r * 0.28f, r * 1.32f,
                                   b.thighLen * 0.62f, 0.0f, 0.0f, 0.0f, 0.0f, side * 0.08f);
            }
            // Exposed dual rear hexagonal hydraulic pistons.
            for (const float side : {-1.0f, 1.0f}) {
                detail.addHexDrum(Vector3{side * r * 0.36f, 0.0f, -r * 0.82f},
                                  r * 0.18f, r * 0.16f, b.thighLen * 0.82f, 6);
            }
            thighBody = body.upload();
            thighDetail = detail.upload();
        }

        // --- Hard-Surface Mech Shin (flared armored greave + sharp knee blade) ---
        {
            MeshBuilder body, detail;
            const float hl = b.shinLen * 0.5f;
            const float r = b.shinWidth * 0.54f;
            // Heavy armored lower greave flaring outward above the ankle.
            body.addChamferedHull({
                {-hl, r * 0.64f, r * 0.72f, 0.0f, 0.0f, 0.18f},
                {-hl * 0.45f, r * 1.12f, r * 1.26f, 0.0f, r * 0.14f, 0.15f},
                {hl * 0.55f, r * 1.04f, r * 1.16f, 0.0f, r * 0.12f, 0.15f},
                {hl, r * 0.80f, r * 0.88f, 0.0f, 0.0f, 0.18f},
            });
            // Razor-sharp projecting angular knee blade / prow shield.
            body.addArmorWedge(Vector3{0.0f, hl * 0.92f, r * 1.04f},
                               r * 1.42f, r * 0.58f, r * 0.88f, r * 0.26f,
                               b.shinLen * 0.42f, 0.0f, r * 0.24f, -0.22f, 0.0f, 0.0f);
            // Angled lower shin guard blade sweeping over the ankle.
            body.addArmorWedge(Vector3{0.0f, -hl * 0.42f, r * 1.02f},
                               r * 1.48f, r * 0.48f, r * 1.18f, r * 0.34f,
                               b.shinLen * 0.44f, 0.0f, -r * 0.10f, 0.14f, 0.0f, 0.0f);
            // Exposed rear calf thruster / hydraulic shock housing.
            detail.addArmorWedge(Vector3{0.0f, hl * 0.12f, -r * 1.02f},
                                 r * 0.95f, r * 0.42f, r * 1.18f, r * 0.56f,
                                 b.shinLen * 0.56f, 0.0f, -r * 0.14f, 0.14f, 0.0f, 0.0f);
            for (const float side : {-1.0f, 1.0f}) {
                detail.addHexDrum(Vector3{side * r * 0.48f, hl * 0.32f, -r * 0.72f},
                                  r * 0.16f, r * 0.14f, b.shinLen * 0.62f, 6);
            }
            shinBody = body.upload();
            shinDetail = detail.upload();
        }

        // --- Heavy Twin-Toe Clawed Mech Foot (two front claws + rear spur) ---
        {
            MeshBuilder accent, detail;
            const float hw = b.footWidth * 0.52f;
            const float hh = b.footHeight * 0.5f;
            const float hl = b.footLength * 0.5f;
            // Central armored ankle block.
            detail.addArmorWedge(Vector3{0.0f, hh * 0.12f, -b.footForward * 0.55f},
                                 b.footWidth * 0.78f, b.footLength * 0.48f,
                                 b.footWidth * 0.58f, b.footLength * 0.36f,
                                 b.footHeight * 0.92f);
            // Twin articulated heavy armored front mech toes/claws.
            for (const float side : {-1.0f, 1.0f}) {
                accent.addArmorWedge(
                    Vector3{side * hw * 0.54f, -hh * 0.18f, hl * 0.34f},
                    hw * 0.76f, hl * 1.28f, hw * 0.48f, hl * 0.74f,
                    b.footHeight * 0.78f, side * hw * 0.06f, -hl * 0.24f);
            }
            // Large Siege Titan: central armored toe ram + reinforced lateral ankle stabilizers.
            if (isLarge) {
                detail.addArmorWedge(
                    Vector3{0.0f, -hh * 0.16f, hl * 0.42f},
                    hw * 0.44f, hl * 1.38f, hw * 0.30f, hl * 0.86f,
                    b.footHeight * 0.86f, 0.0f, -hl * 0.22f);
                for (const float side : {-1.0f, 1.0f}) {
                    accent.addArmorWedge(
                        Vector3{side * hw * 0.96f, hh * 0.10f, -b.footForward * 0.45f},
                        hw * 0.28f, hl * 0.72f, hw * 0.16f, hl * 0.48f,
                        b.footHeight * 0.78f, -side * hw * 0.08f, 0.0f,
                        0.0f, 0.0f, side * 0.22f);
                }
            }
            // Sharp rear heel stabilizer claw spur.
            accent.addArmorWedge(Vector3{0.0f, -hh * 0.26f, -hl * 0.84f},
                                 hw * 0.72f, hl * 0.52f, hw * 0.42f, hl * 0.26f,
                                 b.footHeight * 0.64f, 0.0f, hl * 0.14f);
            // Exposed hexagonal ankle axle pin.
            detail.addHexDrum(Vector3{0.0f, hh * 0.58f, -b.footForward},
                              hw * 0.34f, hw * 0.34f, b.footWidth * 0.96f, 6,
                              0.0f, 0.0f, PI * 0.5f);
            footAccent = accent.upload();
            footDetail = detail.upload();
        }

        // --- Hard-Surface Mechanical Hinge Drum Joint (flat-shaded hex axle) ---
        {
            MeshBuilder joint;
            const float r = b.thighWidth * 0.44f;
            // Primary hexagonal mechanical drum along the hinge axis.
            joint.addHexDrum(Vector3{0.0f, 0.0f, 0.0f}, r * 0.86f, r * 0.86f,
                             r * 1.85f, 6, 0.0f, 0.0f, PI * 0.5f);
            // Protruding bolt hub caps on both sides.
            joint.addHexDrum(Vector3{0.0f, 0.0f, 0.0f}, r * 0.52f, r * 0.52f,
                             r * 2.26f, 6, 0.0f, 0.0f, PI * 0.5f);
            // Angular clevis yoke collar wrapping the drum.
            joint.addBevelBox(Vector3{0.0f, 0.0f, 0.0f},
                              Vector3{r * 1.20f, r * 1.48f, r * 1.56f}, 0.12f);
            jointAccent = joint.upload();
        }

        // --- Angular Mech Pelvis (armored waist + canted hip skirts + pistons) ---
        {
            MeshBuilder body, detail;
            const float hh = b.torsoBottomHeight * 0.5f;
            const float hw = b.torsoWidth * 0.5f;
            const float hd = b.torsoDepth * 0.5f;
            // Mechanical recessed waist core.
            detail.addChamferedHull({
                {-hh, hw * 0.56f, hd * 0.68f, 0.0f, 0.0f, 0.16f},
                {hh, hw * 0.68f, hd * 0.74f, 0.0f, 0.0f, 0.16f},
            });
            // Angular trapezoidal pelvis armor block.
            body.addArmorWedge(Vector3{0.0f, -hh * 0.28f, 0.0f},
                               b.torsoWidth * 0.72f, b.torsoDepth * 0.86f,
                               b.torsoWidth * 1.02f, b.torsoDepth * 1.04f,
                               b.torsoBottomHeight * 0.62f);
            // Heavy angular front codpiece prow.
            body.addArmorWedge(Vector3{0.0f, -hh * 0.24f, hd * 0.82f},
                               hw * 0.46f, hd * 0.34f, hw * 0.76f, hd * 0.56f,
                               b.torsoBottomHeight * 0.86f, 0.0f, hd * 0.08f, -0.14f, 0.0f, 0.0f);
            // Canted angular side hip armor skirts flanking the leg mounts.
            for (const float side : {-1.0f, 1.0f}) {
                body.addArmorWedge(Vector3{side * hw * 1.04f, -hh * 0.22f, 0.0f},
                                   hw * 0.22f, hd * 1.24f, hw * 0.16f, hd * 0.96f,
                                   b.torsoBottomHeight * 0.76f, -side * hw * 0.14f, 0.0f,
                                   0.0f, 0.0f, side * 0.22f);
                // Exposed hip hinge axle + oblique waist piston.
                detail.addHexDrum(Vector3{side * b.legOffsetX * 0.86f, -hh * 0.62f, 0.0f},
                                  hw * 0.26f, hw * 0.26f, hw * 0.48f, 6,
                                  0.0f, 0.0f, PI * 0.5f);
                detail.addHexDrum(Vector3{side * hw * 0.56f, hh * 0.48f, hd * 0.54f},
                                  hw * 0.12f, hw * 0.10f, b.torsoBottomHeight * 0.58f, 6,
                                  0.0f, 0.0f, -side * 0.18f);
            }
            torsoBottomBody = body.upload();
            torsoBottomDetail = detail.upload();
        }

        // --- Angular Combat Mech Chassis (sloped glacis prow + shield pauldrons + collar) ---
        {
            MeshBuilder body, accent, detail;
            const float hh = b.torsoTopHeight * 0.5f;
            const float hw = b.torsoTopWidth * 0.5f;
            const float hd = b.torsoTopDepth * 0.5f;

            // Main sharp-faceted armored mech chassis hull (narrow waist -> wide aggressive chest).
            body.addChamferedHull({
                {-hh, b.torsoWidth * 0.38f, b.torsoDepth * 0.42f, 0.0f, 0.0f, 0.14f},
                {-hh * 0.22f, hw * 0.98f, hd * 1.06f, 0.0f, hd * 0.12f, 0.14f},
                {hh * 0.56f, hw * 1.12f, hd * 1.08f, 0.0f, hd * 0.14f, 0.12f},
                {hh, hw * 0.86f, hd * 0.82f, 0.0f, -hd * 0.04f, 0.14f},
            });

            // Heavy sloped tank-like armored cockpit glacis prow on the front chest.
            accent.addArmorWedge(Vector3{0.0f, -b.torsoTopHeight * 0.04f, hd * 1.02f},
                                 hw * 1.08f, hd * 0.42f, hw * 1.44f, hd * 0.68f,
                                 b.torsoTopHeight * 0.48f, 0.0f, hd * 0.16f);
            accent.addArmorWedge(Vector3{0.0f, b.torsoTopHeight * 0.32f, hd * 0.92f},
                                 hw * 1.44f, hd * 0.68f, hw * 1.02f, hd * 0.28f,
                                 b.torsoTopHeight * 0.28f, 0.0f, -hd * 0.22f);
            // Recessed industrial front chest intake vents (3 crisp louver bars).
            for (int v = -1; v <= 1; ++v) {
                detail.addBevelBox(
                    Vector3{0.0f, b.torsoTopHeight * (-0.02f + v * 0.08f), hd * 1.38f},
                    Vector3{hw * 0.62f, b.torsoTopHeight * 0.045f, hd * 0.14f}, 0.06f);
            }

            // Angular gorget collar armor tucked below eye level so it frames
            // the mech head in third-person without intruding into first-person.
            for (const float side : {-1.0f, 1.0f}) {
                body.addArmorWedge(
                    Vector3{side * hw * 0.62f, hh * 0.96f, -hd * 0.16f},
                    hw * 0.24f, hd * 0.96f, hw * 0.16f, hd * 0.72f,
                    b.torsoTopHeight * 0.22f, side * hw * 0.06f, -hd * 0.12f,
                    0.0f, 0.0f, -side * 0.18f);
            }
            // Rear armored cowl behind the head turret.
            body.addArmorWedge(Vector3{0.0f, hh * 1.04f, -hd * 0.62f},
                               hw * 1.02f, hd * 0.42f, hw * 0.80f, hd * 0.22f,
                               b.torsoTopHeight * 0.30f, 0.0f, -hd * 0.12f);

            // Sharp multi-plane angular shoulder shield pauldrons + dorsal pods.
            const float padY = (b.shoulderY - b.torsoTopY) + b.torsoTopHeight * 0.14f;
            for (const float side : {-1.0f, 1.0f}) {
                // Heavy cantilevered angular top shoulder shield block.
                body.addArmorWedge(
                    Vector3{side * (b.shoulderX * 1.04f), padY, b.shoulderZ},
                    b.shoulderX * 0.94f, b.shoulderX * 0.96f,
                    b.shoulderX * 0.70f, b.shoulderX * 0.76f,
                    b.torsoTopHeight * 0.30f, -side * b.shoulderX * 0.10f, 0.0f,
                    0.0f, 0.0f, -side * 0.28f);
                // Crisp folded outer vertical armor shield flap hanging past the upper arm.
                body.addArmorWedge(
                    Vector3{side * (b.shoulderX * 1.40f), padY - b.torsoTopHeight * 0.22f,
                            b.shoulderZ},
                    b.shoulderX * 0.16f, b.shoulderX * 0.82f,
                    b.shoulderX * 0.22f, b.shoulderX * 0.98f,
                    b.torsoTopHeight * 0.52f, -side * b.shoulderX * 0.08f, 0.0f,
                    0.0f, 0.0f, side * 0.16f);
                // Sharp angular dorsal shoulder sensor/missile pod crest.
                accent.addArmorWedge(
                    Vector3{side * (b.shoulderX * 0.92f), padY + b.torsoTopHeight * 0.18f,
                            b.shoulderZ - hd * 0.18f},
                    b.shoulderX * 0.42f, b.shoulderX * 0.52f,
                    b.shoulderX * 0.32f, b.shoulderX * 0.38f,
                    b.torsoTopHeight * 0.18f, 0.0f, 0.0f, 0.0f, 0.0f, -side * 0.16f);
                // Front shoulder vent intake detail.
                detail.addBevelBox(
                    Vector3{side * (b.shoulderX * 1.00f), padY - b.torsoTopHeight * 0.02f,
                            b.shoulderZ + b.shoulderX * 0.48f},
                    Vector3{b.shoulderX * 0.44f, b.torsoTopHeight * 0.16f, b.shoulderX * 0.12f},
                    0.06f);
            }

            // Heavy angular reactor backpack + twin faceted vernier thruster pods + stabilizer fins.
            const float packZ = -hd * 1.12f;
            body.addArmorWedge(Vector3{0.0f, b.torsoTopHeight * 0.04f, packZ},
                               hw * 1.18f, hd * 0.78f, hw * 0.92f, hd * 0.58f,
                               b.torsoTopHeight * 0.84f, 0.0f, hd * 0.10f);
            for (const float side : {-1.0f, 1.0f}) {
                // Angled hexagonal jumpjet thruster nozzles.
                detail.addHexDrum(
                    Vector3{side * hw * 0.38f, -b.torsoTopHeight * 0.26f,
                            packZ - hd * 0.24f},
                    hw * 0.20f, hw * 0.14f, b.torsoTopHeight * 0.34f, 6,
                    0.30f, 0.0f, 0.0f);
                // Sharp swept angular dorsal stabilizer fins rising from the pack.
                accent.addArmorWedge(
                    Vector3{side * hw * 0.56f, b.torsoTopHeight * 0.46f,
                            packZ - hd * 0.18f},
                    hw * 0.12f, hd * 0.44f, hw * 0.06f, hd * 0.22f,
                    b.torsoTopHeight * 0.52f, side * hw * 0.14f, -hd * 0.24f,
                    -0.36f, 0.0f, -side * 0.22f);
            }

            // Extra Siege Titan Dreadnought superstructure: heavy layered reactive
            // side armor, dual upper reactor stacks, quad thruster array, and
            // reinforced dorsal shoulder cannon turret sponsons.
            if (isLarge) {
                for (const float side : {-1.0f, 1.0f}) {
                    // Reinforced lateral reactive armor blocks along the chest flanks.
                    detail.addArmorWedge(
                        Vector3{side * hw * 1.08f, -b.torsoTopHeight * 0.04f, hd * 0.46f},
                        hw * 0.22f, hd * 0.96f, hw * 0.16f, hd * 0.78f,
                        b.torsoTopHeight * 0.64f, 0.0f, 0.0f, 0.0f, side * 0.16f, 0.0f);
                    // Dorsal weapon-turret mounting pedestal atop each shoulder sponson.
                    detail.addBevelBox(
                        Vector3{side * (b.shoulderX * 0.88f),
                                b.torsoTopHeight * 0.50f, b.shoulderZ - hd * 0.08f},
                        Vector3{b.shoulderX * 0.42f, b.torsoTopHeight * 0.22f,
                                b.shoulderX * 0.56f},
                        0.08f);
                    // Secondary lower quad-thruster outer nozzles + twin vertical reactor exhaust stacks.
                    detail.addHexDrum(
                        Vector3{side * hw * 0.66f, -b.torsoTopHeight * 0.18f,
                                packZ - hd * 0.18f},
                        hw * 0.17f, hw * 0.12f, b.torsoTopHeight * 0.30f, 6,
                        0.32f, 0.0f, side * 0.14f);
                    detail.addHexDrum(
                        Vector3{side * hw * 0.32f, b.torsoTopHeight * 0.64f,
                                packZ - hd * 0.12f},
                        hw * 0.14f, hw * 0.11f, b.torsoTopHeight * 0.44f, 6,
                        -0.22f, 0.0f, 0.0f);
                }
                // Heavy armored lower sternum ram prow.
                body.addArmorWedge(Vector3{0.0f, -b.torsoTopHeight * 0.34f, hd * 1.14f},
                                   hw * 0.72f, hd * 0.34f, hw * 1.08f, hd * 0.56f,
                                   b.torsoTopHeight * 0.28f, 0.0f, hd * 0.08f);
            }

            torsoTopBody = body.upload();
            torsoTopAccent = accent.upload();
            torsoTopDetail = detail.upload();
        }

        // --- Angular Mech Sensor Turret Head (non-humanoid faceted armored unit) ---
        {
            MeshBuilder body, accent, detail, visorBuilder;
            const float hw = b.headWidth * 0.5f;
            const float hh = b.headHeight * 0.5f;
            const float hd = b.headDepth * 0.5f;

            // Armored hexagonal turret base ring.
            const float nSpan = neckSpan(b) + b.headHeight * 0.42f;
            detail.addHexDrum(Vector3{0.0f, -hh - neckSpan(b) * 0.45f, 0.0f},
                              hw * 0.64f, hw * 0.54f, nSpan, 6);

            if (isLarge) {
                // Siege Titan: wide hunched Command-Bridge armored turret head
                // with heavy overhanging brow hood, dual battle slits, side
                // armored radar/rangefinder pods, and heavy twin comms blades.
                body.addArmorWedge(Vector3{0.0f, -hh * 0.32f, hd * 0.12f},
                                   b.headWidth * 1.02f, b.headDepth * 1.14f,
                                   b.headWidth * 1.24f, b.headDepth * 1.28f,
                                   b.headHeight * 0.48f);
                body.addArmorWedge(Vector3{0.0f, hh * 0.42f, hd * 0.08f},
                                   b.headWidth * 1.28f, b.headDepth * 1.32f,
                                   b.headWidth * 0.86f, b.headDepth * 0.94f,
                                   b.headHeight * 0.58f, 0.0f, -hd * 0.20f);
                // Heavy angled jaw/cheek armor bulwarks.
                for (const float side : {-1.0f, 1.0f}) {
                    body.addArmorWedge(
                        Vector3{side * hw * 1.04f, -hh * 0.04f, hd * 0.48f},
                        hw * 0.34f, hd * 0.88f, hw * 0.26f, hd * 0.74f,
                        b.headHeight * 0.58f, 0.0f, 0.0f, 0.0f, side * 0.20f, 0.0f);
                    // Heavy side radar / laser-designator hexagonal drums.
                    detail.addHexDrum(
                        Vector3{side * hw * 1.22f, hh * 0.08f, -hd * 0.06f},
                        hh * 0.38f, hh * 0.30f, hw * 0.36f, 6,
                        0.0f, 0.0f, PI * 0.5f);
                }
                // Command-bridge armored dorsal cupola + heavy twin swept command antennae.
                accent.addArmorWedge(Vector3{0.0f, hh * 0.92f, -hd * 0.14f},
                                     hw * 0.84f, b.headDepth * 0.78f,
                                     hw * 0.54f, b.headDepth * 0.52f,
                                     b.headHeight * 0.28f);
                for (const float side : {-1.0f, 1.0f}) {
                    accent.addArmorWedge(
                        Vector3{side * hw * 0.78f, hh * 1.32f, -hd * 0.38f},
                        hw * 0.14f, hd * 0.26f, hw * 0.06f, hd * 0.12f,
                        b.headHeight * (side > 0.0f ? 0.96f : 0.62f),
                        side * hw * 0.14f, -hd * 0.28f, -0.32f, 0.0f, -side * 0.14f);
                }
                // Armored center bridge pillar splitting dual wide glowing command slits.
                detail.addBevelBox(Vector3{0.0f, b.headHeight * 0.06f, hd * 1.12f},
                                   Vector3{b.headWidth * 0.14f, b.headHeight * 0.22f,
                                           hd * 0.22f},
                                   0.06f);
                visorBuilder.addBevelBox(
                    Vector3{0.0f, b.headHeight * 0.06f, hd * 1.06f},
                    Vector3{b.headWidth * 0.94f, b.headHeight * 0.16f, hd * 0.32f},
                    0.06f);
            } else if (b.bird) {
                // Heavy mech: razor-sharp stealth wedge turret carapace +
                // sweeping twin radar blades + recessed angled optical slits.
                body.addArmorWedge(Vector3{0.0f, -hh * 0.10f, hd * 0.10f},
                                   b.headWidth * 0.86f, b.headDepth * 1.18f,
                                   b.headWidth * 1.12f, b.headDepth * 1.30f,
                                   b.headHeight * 0.52f, 0.0f, hd * 0.12f);
                body.addArmorWedge(Vector3{0.0f, hh * 0.46f, -hd * 0.04f},
                                   b.headWidth * 1.12f, b.headDepth * 1.24f,
                                   b.headWidth * 0.64f, b.headDepth * 0.78f,
                                   b.headHeight * 0.56f, 0.0f, -hd * 0.24f);
                // Swept sharp radar/crest blades.
                for (const float side : {-1.0f, 1.0f}) {
                    accent.addArmorWedge(
                        Vector3{side * hw * 0.42f, hh * 1.05f, -hd * 0.26f},
                        hw * 0.16f, b.headDepth * 0.68f,
                        hw * 0.08f, b.headDepth * 0.34f,
                        b.headHeight * 0.64f, side * hw * 0.12f, -hd * 0.26f,
                        -0.44f, 0.0f, -side * 0.20f);
                }
                // Recessed angular glowing twin sensor slits.
                for (const float side : {-1.0f, 1.0f}) {
                    visorBuilder.addBevelBox(
                        Vector3{side * hw * 0.48f, hh * 0.16f, hd * 1.18f},
                        Vector3{b.headWidth * 0.26f, b.headHeight * 0.14f,
                                b.headDepth * 0.22f},
                        0.06f, 0.0f, side * 0.28f, -side * 0.10f);
                }
            } else {
                // Standard combat mech: low-profile wide angular sensor turret
                // (sloped armored brow + sharp cheek plates + recessed tactical slit + twin antennae).
                // Lower jaw / optical housing block.
                body.addArmorWedge(Vector3{0.0f, -hh * 0.34f, hd * 0.06f},
                                   b.headWidth * 0.82f, b.headDepth * 0.96f,
                                   b.headWidth * 1.08f, b.headDepth * 1.08f,
                                   b.headHeight * 0.48f);
                // Upper sloped armored brow overhanging the recessed sensor slit.
                body.addArmorWedge(Vector3{0.0f, hh * 0.46f, hd * 0.04f},
                                   b.headWidth * 1.14f, b.headDepth * 1.18f,
                                   b.headWidth * 0.74f, b.headDepth * 0.84f,
                                   b.headHeight * 0.56f, 0.0f, -hd * 0.18f);
                // Sharp forward-projecting cheek armor guards flanking the optic slit.
                for (const float side : {-1.0f, 1.0f}) {
                    body.addArmorWedge(
                        Vector3{side * hw * 0.92f, -hh * 0.02f, hd * 0.44f},
                        hw * 0.26f, hd * 0.74f, hw * 0.22f, hd * 0.64f,
                        b.headHeight * 0.54f, 0.0f, 0.0f, 0.0f, side * 0.18f, 0.0f);
                }
                // Flat-topped armored sensor crest + asymmetric twin blade comms antennae.
                accent.addArmorWedge(Vector3{0.0f, hh * 0.90f, -hd * 0.12f},
                                     hw * 0.62f, b.headDepth * 0.66f,
                                     hw * 0.38f, b.headDepth * 0.46f,
                                     b.headHeight * 0.22f);
                accent.addArmorWedge(Vector3{hw * 0.68f, hh * 1.38f, -hd * 0.38f},
                                     hw * 0.10f, hd * 0.20f, hw * 0.04f, hd * 0.08f,
                                     b.headHeight * 0.92f, hw * 0.12f, -hd * 0.28f,
                                     -0.28f, 0.0f, -0.10f);
                accent.addArmorWedge(Vector3{-hw * 0.62f, hh * 1.12f, -hd * 0.32f},
                                     hw * 0.10f, hd * 0.18f, hw * 0.05f, hd * 0.10f,
                                     b.headHeight * 0.48f, -hw * 0.06f, -hd * 0.16f,
                                     -0.24f, 0.0f, 0.10f);
                // Side hexagonal laser-rangefinder turret drum pods.
                for (const float side : {-1.0f, 1.0f}) {
                    detail.addHexDrum(Vector3{side * hw * 1.04f, hh * 0.06f, -hd * 0.06f},
                                      hh * 0.32f, hh * 0.26f, hw * 0.30f, 6,
                                      0.0f, 0.0f, PI * 0.5f);
                }
                // Crisp wide flat tactical sensor slit nested under the armored brow.
                visorBuilder.addBevelBox(
                    Vector3{0.0f, b.headHeight * 0.06f, hd * 0.94f},
                    Vector3{b.headWidth * 0.84f, b.headHeight * 0.16f, hd * 0.32f},
                    0.06f);
            }

            headBody = body.upload();
            headAccent = accent.upload();
            headDetail = detail.upload();
            visor = visorBuilder.upload();
        }

        // --- Hard-Surface Mech Upper Arm (aligned along local +Z) ---
        {
            MeshBuilder body, detail;
            const float hl = b.upperArmLen * 0.5f;
            const float r = b.upperArmWidth * 0.54f;
            body.addChamferedHull({
                {-hl, r * 0.82f, r * 0.86f, 0.0f, 0.0f, 0.14f},
                {-hl * 0.15f, r * 1.10f, r * 1.14f, 0.0f, 0.0f, 0.14f},
                {hl * 0.60f, r * 0.98f, r * 1.04f, 0.0f, 0.0f, 0.14f},
                {hl, r * 0.74f, r * 0.78f, 0.0f, 0.0f, 0.16f},
            }, Vector3{0.0f, 0.0f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            // Outer angular bicep armor shield plate.
            body.addArmorWedge(Vector3{0.0f, r * 0.98f, 0.0f},
                               r * 1.24f, r * 0.28f, r * 0.96f, r * 0.22f,
                               b.upperArmLen * 0.72f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
            // Exposed underside hexagonal hydraulic actuator rod.
            detail.addHexDrum(Vector3{0.0f, -r * 0.76f, 0.0f},
                              r * 0.18f, r * 0.16f, b.upperArmLen * 0.84f, 6,
                              PI * 0.5f, 0.0f, 0.0f);
            upperArmBody = body.upload();
            upperArmDetail = detail.upload();
        }

        // --- Forearm + Mechanical Robot Hand + Handheld Weapons ---------------
        {
            MeshBuilder body, handA, handD;
            const float hl = b.lowerArmLen * 0.5f;
            const float r = b.lowerArmWidth * 0.54f;
            // Heavy faceted armored forearm housing (no wrist muzzle — terminates in a wrist cuff).
            body.addChamferedHull({
                {-hl, r * 0.84f, r * 0.90f, 0.0f, 0.0f, 0.14f},
                {0.0f, r * 1.10f, r * 1.16f, 0.0f, 0.0f, 0.12f},
                {hl, r * 0.80f, r * 0.86f, 0.0f, 0.0f, 0.14f},
            }, Vector3{0.0f, 0.0f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            // Sharp armored wrist cowling fin on top of forearm.
            body.addArmorWedge(Vector3{0.0f, r * 1.02f, hl * 0.08f},
                               r * 1.06f, r * 0.30f, r * 0.74f, r * 0.22f,
                               b.lowerArmLen * 0.76f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);

            // Articulated mechanical robot hand centered at the wrist (z = 0):
            // hexagonal wrist swivel, armored back-of-hand guard, thumb clamp,
            // and 3 curled angular finger knuckles gripping the weapon handle.
            handD.addHexDrum(Vector3{0.0f, 0.0f, 0.0f}, r * 0.52f, r * 0.48f,
                             r * 0.54f, 6, PI * 0.5f, 0.0f, 0.0f);
            // Armored palm / dorsal hand carapace.
            handA.addArmorWedge(Vector3{0.0f, r * 0.08f, r * 0.48f},
                                r * 1.12f, r * 0.42f, r * 0.92f, r * 0.34f,
                                r * 0.78f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
            // Mechanical thumb guard clamped over the upper grip.
            handD.addBevelBox(Vector3{0.0f, r * 0.26f, r * 0.46f},
                              Vector3{r * 1.18f, r * 0.24f, r * 0.46f}, 0.08f);
            // Three curled angular mechanical finger blocks wrapping around grip.
            for (int f = 0; f < 3; ++f) {
                const float fz = r * (0.28f + static_cast<float>(f) * 0.24f);
                handD.addBevelBox(Vector3{0.0f, -r * 0.28f, fz},
                                  Vector3{r * 0.98f, r * 0.50f, r * 0.19f}, 0.08f,
                                  0.18f, 0.0f, 0.0f);
                handA.addBevelBox(Vector3{0.0f, -r * 0.44f, fz + r * 0.06f},
                                  Vector3{r * 0.86f, r * 0.22f, r * 0.16f}, 0.08f);
            }

            lowerArmBody = body.upload();
            handAccent = handA.upload();
            handDetail = handD.upload();
        }

        // --- Handheld Weapons per Loadout ------------------------------------
        if (b.weaponLoadout == WeaponLoadout::DualPistols) {
            // Small robot (Player & AI): angular sci-fi energy pistol held in each hand.
            MeshBuilder body, accent, detail;
            const float r = b.lowerArmWidth * 0.54f;
            const float muzzleZ = b.barrelLength * 2.25f;

            // Angled pistol grip seated squarely inside the robot's curled fingers.
            detail.addArmorWedge(Vector3{0.0f, -r * 0.42f, r * 0.40f},
                                 r * 0.48f, r * 0.56f, r * 0.52f, r * 0.62f,
                                 r * 1.10f, 0.0f, r * 0.12f, -0.20f, 0.0f, 0.0f);
            // Trigger guard beneath forward receiver.
            detail.addBevelBox(Vector3{0.0f, -r * 0.18f, r * 0.82f},
                               Vector3{r * 0.34f, r * 0.14f, r * 0.54f}, 0.06f);
            // Heavy chamfered upper pistol slide / energy receiver.
            body.addChamferedHull({
                {r * 0.06f, r * 0.46f, r * 0.42f, 0.0f, 0.0f, 0.12f},
                {muzzleZ * 0.72f, r * 0.44f, r * 0.40f, 0.0f, 0.0f, 0.12f},
                {muzzleZ * 0.88f, r * 0.34f, r * 0.32f, 0.0f, 0.0f, 0.14f},
            }, Vector3{0.0f, r * 0.46f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            // Accent top rail & side slide bevels.
            accent.addBevelBox(Vector3{0.0f, r * 0.74f, muzzleZ * 0.46f},
                               Vector3{r * 0.42f, r * 0.18f, muzzleZ * 0.76f}, 0.08f);
            // Rear iron-sight fins.
            for (const float s : {-1.0f, 1.0f}) {
                detail.addBevelBox(Vector3{s * r * 0.24f, r * 0.86f, r * 0.24f},
                                   Vector3{r * 0.10f, r * 0.16f, r * 0.24f}, 0.06f);
            }
            // Under-barrel laser sight / power capacitor block.
            detail.addBevelBox(Vector3{0.0f, r * 0.10f, muzzleZ * 0.58f},
                               Vector3{r * 0.42f, r * 0.28f, muzzleZ * 0.44f}, 0.08f);
            // Extended hexagonal energy barrel + angular muzzle compensator.
            detail.addHexDrum(Vector3{0.0f, r * 0.46f, muzzleZ * 0.84f},
                              r * 0.20f, r * 0.18f, muzzleZ * 0.36f, 6,
                              PI * 0.5f, 0.0f, 0.0f);
            accent.addBevelBox(Vector3{0.0f, r * 0.46f, muzzleZ * 0.94f},
                               Vector3{r * 0.50f, r * 0.56f, r * 0.34f}, 0.08f);

            gunBody = body.upload();
            gunAccent = accent.upload();
            gunDetail = detail.upload();
        } else if (b.weaponLoadout == WeaponLoadout::DualGatlings) {
            // Titan Class: massive 6-barrel rotary laser gatling gun held in EACH hand.
            MeshBuilder body, accent, detail;
            MeshBuilder barrelsD, barrelsA;
            const float r = b.lowerArmWidth * 0.56f;
            const float muzzleZ = b.barrelLength * 4.55f;

            // Heavy mechanical pistol grip + wrist stabilizer cradle.
            detail.addArmorWedge(Vector3{0.0f, -r * 0.44f, r * 0.35f},
                                 r * 0.56f, r * 0.62f, r * 0.62f, r * 0.72f,
                                 r * 1.15f, 0.0f, r * 0.14f, -0.20f, 0.0f, 0.0f);
            // Underslung armored power-cell drum magazine feeding the gatling.
            accent.addHexDrum(Vector3{0.0f, -r * 0.25f, muzzleZ * 0.24f},
                              r * 0.68f, r * 0.64f, muzzleZ * 0.34f, 8,
                              PI * 0.5f, 0.0f, 0.0f);
            // Heavy faceted drum housing / rotary motor breech.
            body.addChamferedHull({
                {-r * 0.55f, r * 0.86f, r * 0.86f, 0.0f, 0.0f, 0.16f},
                {muzzleZ * 0.34f, r * 0.90f, r * 0.90f, 0.0f, 0.0f, 0.16f},
                {muzzleZ * 0.44f, r * 0.72f, r * 0.72f, 0.0f, 0.0f, 0.16f},
            }, Vector3{0.0f, r * 0.44f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            // Top carry handle / recoil rail spanning over the housing.
            detail.addBevelBox(Vector3{0.0f, r * 1.24f, muzzleZ * 0.16f},
                               Vector3{r * 0.54f, r * 0.22f, muzzleZ * 0.44f}, 0.08f);
            // Side cooling heat-sink plates on housing.
            for (const float s : {-1.0f, 1.0f}) {
                accent.addBevelBox(Vector3{s * r * 0.92f, r * 0.44f, muzzleZ * 0.18f},
                                   Vector3{r * 0.22f, r * 0.68f, muzzleZ * 0.36f}, 0.08f);
            }

            // Rotating 6-barrel cluster (built centered on local (0, 0, z) so
            // drawParts rotates it cleanly around the barrel axis by gatlingSpinAngle!).
            const float ringR = r * 0.44f;
            const float bLen = muzzleZ * 0.62f;
            const float bMidZ = muzzleZ * 0.66f;
            for (int k = 0; k < 6; ++k) {
                const float a = (2.0f * PI * static_cast<float>(k)) / 6.0f;
                barrelsD.addHexDrum(
                    Vector3{std::cos(a) * ringR, std::sin(a) * ringR, bMidZ},
                    r * 0.14f, r * 0.13f, bLen, 6, PI * 0.5f, 0.0f, 0.0f);
            }
            // Central drive spindle + two circular rotary clamp rings + muzzle collar.
            barrelsD.addHexDrum(Vector3{0.0f, 0.0f, bMidZ},
                                r * 0.20f, r * 0.18f, bLen * 0.96f, 6,
                                PI * 0.5f, 0.0f, 0.0f);
            for (const float cz : {muzzleZ * 0.56f, muzzleZ * 0.80f, muzzleZ * 0.95f}) {
                barrelsA.addHexDrum(Vector3{0.0f, 0.0f, cz},
                                    r * 0.64f, r * 0.64f, r * 0.22f, 8,
                                    PI * 0.5f, 0.0f, 0.0f);
            }

            gunBody = body.upload();
            gunAccent = accent.upload();
            gunDetail = detail.upload();
            gatlingBarrelsDetail = barrelsD.upload();
            gatlingBarrelsAccent = barrelsA.upload();
        } else if (b.weaponLoadout == WeaponLoadout::DualRifles) {
            // Large Siege Titan: heavy angular sci-fi rifle held in EACH hand.
            MeshBuilder body, accent, detail;
            const float r = b.lowerArmWidth * 0.54f;
            const float muzzleZ = b.barrelLength * 4.30f;

            // Pistol grip seated inside the Titan's mechanical hand.
            detail.addArmorWedge(Vector3{0.0f, -r * 0.44f, r * 0.40f},
                                 r * 0.52f, r * 0.58f, r * 0.56f, r * 0.66f,
                                 r * 1.12f, 0.0f, r * 0.14f, -0.20f, 0.0f, 0.0f);
            // Heavy angular rear buttstock extending back along the forearm.
            body.addArmorWedge(Vector3{0.0f, r * 0.36f, -r * 0.92f},
                               r * 0.54f, r * 1.72f, r * 0.62f, r * 1.56f,
                               r * 0.72f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
            // Long armored rifle receiver & handguard shroud.
            body.addChamferedHull({
                {-r * 0.22f, r * 0.54f, r * 0.52f, 0.0f, 0.0f, 0.12f},
                {muzzleZ * 0.62f, r * 0.52f, r * 0.48f, 0.0f, 0.0f, 0.12f},
                {muzzleZ * 0.78f, r * 0.38f, r * 0.36f, 0.0f, 0.0f, 0.14f},
            }, Vector3{0.0f, r * 0.48f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            // Forward angled energy magazine cell beneath receiver.
            accent.addArmorWedge(Vector3{0.0f, -r * 0.36f, muzzleZ * 0.32f},
                                 r * 0.44f, r * 0.66f, r * 0.48f, r * 0.72f,
                                 r * 1.04f, 0.0f, r * 0.16f, 0.14f, 0.0f, 0.0f);
            // Dorsal rail + armored combat optic scope atop receiver.
            accent.addBevelBox(Vector3{0.0f, r * 0.86f, muzzleZ * 0.34f},
                               Vector3{r * 0.46f, r * 0.20f, muzzleZ * 0.66f}, 0.08f);
            detail.addHexDrum(Vector3{0.0f, r * 1.12f, muzzleZ * 0.22f},
                              r * 0.28f, r * 0.32f, muzzleZ * 0.28f, 6,
                              PI * 0.5f, 0.0f, 0.0f);
            // Parallel twin accelerator rails + central hex barrel + heavy muzzle brake.
            for (const float vSide : {-1.0f, 1.0f}) {
                accent.addBevelBox(
                    Vector3{0.0f, r * 0.48f + vSide * r * 0.28f, muzzleZ * 0.76f},
                    Vector3{r * 0.42f, r * 0.18f, muzzleZ * 0.48f}, 0.08f);
            }
            detail.addHexDrum(Vector3{0.0f, r * 0.48f, muzzleZ * 0.78f},
                              r * 0.22f, r * 0.20f, muzzleZ * 0.46f, 6,
                              PI * 0.5f, 0.0f, 0.0f);
            detail.addBevelBox(Vector3{0.0f, r * 0.48f, muzzleZ * 0.95f},
                               Vector3{r * 0.64f, r * 0.74f, muzzleZ * 0.10f}, 0.08f);

            gunBody = body.upload();
            gunAccent = accent.upload();
            gunDetail = detail.upload();
        } else if (b.weaponLoadout == WeaponLoadout::DualGatlings) {
            // Titan Class: massive 6-barrel rotary laser gatling gun held in EACH hand.
            MeshBuilder body, accent, detail;
            MeshBuilder barrelsD, barrelsA;
            const float r = b.lowerArmWidth * 0.56f;
            const float muzzleZ = b.barrelLength * 4.55f;

            // Heavy mechanical pistol grip + wrist stabilizer cradle.
            detail.addArmorWedge(Vector3{0.0f, -r * 0.44f, r * 0.35f},
                                 r * 0.56f, r * 0.62f, r * 0.62f, r * 0.72f,
                                 r * 1.15f, 0.0f, r * 0.14f, -0.20f, 0.0f, 0.0f);
            // Underslung armored power-cell drum magazine feeding the gatling.
            accent.addHexDrum(Vector3{0.0f, -r * 0.25f, muzzleZ * 0.24f},
                              r * 0.68f, r * 0.64f, muzzleZ * 0.34f, 8,
                              PI * 0.5f, 0.0f, 0.0f);
            // Heavy faceted drum housing / rotary motor breech.
            body.addChamferedHull({
                {-r * 0.55f, r * 0.86f, r * 0.86f, 0.0f, 0.0f, 0.16f},
                {muzzleZ * 0.34f, r * 0.90f, r * 0.90f, 0.0f, 0.0f, 0.16f},
                {muzzleZ * 0.44f, r * 0.72f, r * 0.72f, 0.0f, 0.0f, 0.16f},
            }, Vector3{0.0f, r * 0.44f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            // Top carry handle / recoil rail spanning over the housing.
            detail.addBevelBox(Vector3{0.0f, r * 1.24f, muzzleZ * 0.16f},
                               Vector3{r * 0.54f, r * 0.22f, muzzleZ * 0.44f}, 0.08f);
            // Side cooling heat-sink plates on housing.
            for (const float s : {-1.0f, 1.0f}) {
                accent.addBevelBox(Vector3{s * r * 0.92f, r * 0.44f, muzzleZ * 0.18f},
                                   Vector3{r * 0.22f, r * 0.68f, muzzleZ * 0.36f}, 0.08f);
            }

            // Rotating 6-barrel cluster (built centered on local (0, 0, z) so
            // drawParts rotates it cleanly around the barrel axis by gatlingSpinAngle!).
            const float ringR = r * 0.44f;
            const float bLen = muzzleZ * 0.62f;
            const float bMidZ = muzzleZ * 0.66f;
            for (int k = 0; k < 6; ++k) {
                const float a = (2.0f * PI * static_cast<float>(k)) / 6.0f;
                barrelsD.addHexDrum(
                    Vector3{std::cos(a) * ringR, std::sin(a) * ringR, bMidZ},
                    r * 0.14f, r * 0.13f, bLen, 6, PI * 0.5f, 0.0f, 0.0f);
            }
            // Central drive spindle + two circular rotary clamp rings + muzzle collar.
            barrelsD.addHexDrum(Vector3{0.0f, 0.0f, bMidZ},
                                r * 0.20f, r * 0.18f, bLen * 0.96f, 6,
                                PI * 0.5f, 0.0f, 0.0f);
            for (const float cz : {muzzleZ * 0.56f, muzzleZ * 0.80f, muzzleZ * 0.95f}) {
                barrelsA.addHexDrum(Vector3{0.0f, 0.0f, cz},
                                    r * 0.64f, r * 0.64f, r * 0.22f, 8,
                                    PI * 0.5f, 0.0f, 0.0f);
            }

            gunBody = body.upload();
            gunAccent = accent.upload();
            gunDetail = detail.upload();
            gatlingBarrelsDetail = barrelsD.upload();
            gatlingBarrelsAccent = barrelsA.upload();
        }
        if (b.weaponLoadout == WeaponLoadout::TwoHandedRifle ||
            b.robotClass == RobotClass::Standard) {
            // Two-handed precision railgun rifle (Medium Heavy AI + equippable
            // by Standard player mech): centered on rear pistol grip (z = 0),
            // with buttstock behind (-Z) to brace into shoulder and foregrip ahead (+Z).
            MeshBuilder body, accent, detail;
            const float r = b.lowerArmWidth * 0.54f;
            const float foregripZ = b.lowerArmLen * 1.02f;
            const float muzzleZ = b.lowerArmLen * 2.48f;

            // Rear pistol grip (right hand grips at z = 0).
            detail.addArmorWedge(Vector3{0.0f, -r * 0.32f, 0.0f},
                                 r * 0.46f, r * 0.54f, r * 0.52f, r * 0.62f,
                                 r * 1.15f, 0.0f, r * 0.14f, -0.22f, 0.0f, 0.0f);
            // Heavy angular shoulder buttstock extending rearward to brace at shoulder.
            body.addArmorWedge(Vector3{0.0f, r * 0.26f, -b.lowerArmLen * 0.58f},
                               r * 0.56f, b.lowerArmLen * 1.02f,
                               r * 0.66f, b.lowerArmLen * 0.92f,
                               r * 0.92f);
            detail.addBevelBox(Vector3{0.0f, r * 0.24f, -b.lowerArmLen * 1.06f},
                               Vector3{r * 0.64f, r * 1.06f, r * 0.26f}, 0.08f);
            // Main faceted rifle receiver + forward handguard shroud.
            body.addChamferedHull({
                {-b.lowerArmLen * 0.16f, r * 0.56f, r * 0.58f, 0.0f, 0.0f, 0.12f},
                {muzzleZ * 0.58f, r * 0.54f, r * 0.52f, 0.0f, 0.0f, 0.12f},
                {muzzleZ * 0.74f, r * 0.40f, r * 0.38f, 0.0f, 0.0f, 0.14f},
            }, Vector3{0.0f, r * 0.46f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            // Angled vertical foregrip underneath handguard (left hand grips here).
            detail.addArmorWedge(Vector3{0.0f, -r * 0.24f, foregripZ},
                                 r * 0.42f, r * 0.48f, r * 0.48f, r * 0.56f,
                                 r * 0.92f, 0.0f, -r * 0.10f, 0.14f, 0.0f, 0.0f);
            // Boxed energy magazine ahead of rear trigger guard.
            accent.addArmorWedge(Vector3{0.0f, -r * 0.38f, foregripZ * 0.52f},
                                 r * 0.46f, r * 0.68f, r * 0.50f, r * 0.74f,
                                 r * 1.08f, 0.0f, r * 0.16f, 0.16f, 0.0f, 0.0f);
            // Dorsal Picatinny rail + heavy combat sniper/rifle optic scope.
            accent.addBevelBox(Vector3{0.0f, r * 0.88f, muzzleZ * 0.30f},
                               Vector3{r * 0.48f, r * 0.20f, muzzleZ * 0.58f}, 0.08f);
            detail.addHexDrum(Vector3{0.0f, r * 1.18f, muzzleZ * 0.18f},
                              r * 0.32f, r * 0.38f, muzzleZ * 0.30f, 6,
                              PI * 0.5f, 0.0f, 0.0f);
            // Long twin magnetic accelerator rails + central hex barrel + muzzle brake.
            for (const float vSide : {-1.0f, 1.0f}) {
                accent.addBevelBox(
                    Vector3{0.0f, r * 0.46f + vSide * r * 0.28f, muzzleZ * 0.74f},
                    Vector3{r * 0.42f, r * 0.18f, muzzleZ * 0.50f}, 0.08f);
            }
            detail.addHexDrum(Vector3{0.0f, r * 0.46f, muzzleZ * 0.76f},
                              r * 0.24f, r * 0.20f, muzzleZ * 0.48f, 6,
                              PI * 0.5f, 0.0f, 0.0f);
            detail.addBevelBox(Vector3{0.0f, r * 0.46f, muzzleZ * 0.96f},
                               Vector3{r * 0.66f, r * 0.78f, muzzleZ * 0.09f}, 0.08f);

            twoHandRifleBody = body.upload();
            twoHandRifleAccent = accent.upload();
            twoHandRifleDetail = detail.upload();
        }

        // --- Articulated Dorsal Shoulder Laser Cannons (Large 4-laser Titan) ---
        if (b.shoulderLasers) {
            MeshBuilder body, accent, detail;
            const float r = b.lowerArmWidth * 0.44f;
            const float len = b.barrelLength * 3.15f;
            // Heavy faceted armored turret breech box centered over the shoulder mount.
            body.addChamferedHull({
                {-len * 0.28f, r * 1.16f, r * 1.12f, 0.0f, 0.0f, 0.12f},
                {len * 0.22f, r * 1.12f, r * 1.06f, 0.0f, 0.0f, 0.12f},
                {len * 0.44f, r * 0.78f, r * 0.74f, 0.0f, 0.0f, 0.14f},
            }, Vector3{0.0f, 0.0f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            // Sloped dorsal recoil-shield armor cowling atop the breech.
            body.addArmorWedge(Vector3{0.0f, r * 1.16f, -len * 0.04f},
                               r * 1.75f, r * 0.36f, r * 1.18f, r * 0.24f,
                               len * 0.52f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
            // Upper & lower flat-faceted parallel accelerator rails running to muzzle.
            for (const float vSide : {-1.0f, 1.0f}) {
                accent.addBevelBox(
                    Vector3{0.0f, vSide * r * 0.48f, len * 0.54f},
                    Vector3{r * 0.62f, r * 0.34f, len * 0.94f}, 0.08f);
            }
            // Side cooling radiator fins along the barrel shroud.
            for (const float sSide : {-1.0f, 1.0f}) {
                detail.addBevelBox(
                    Vector3{sSide * r * 0.96f, 0.0f, len * 0.18f},
                    Vector3{r * 0.26f, r * 0.96f, len * 0.48f}, 0.08f);
            }
            // Central hexagonal laser core barrel + oversized angular muzzle brake.
            detail.addHexDrum(Vector3{0.0f, 0.0f, len * 0.52f},
                              r * 0.46f, r * 0.40f, len * 1.02f, 6,
                              PI * 0.5f, 0.0f, 0.0f);
            detail.addBevelBox(Vector3{0.0f, 0.0f, len * 0.94f},
                               Vector3{r * 0.98f, r * 1.24f, len * 0.18f}, 0.08f);

            shoulderCannonBody = body.upload();
            shoulderCannonAccent = accent.upload();
            shoulderCannonDetail = detail.upload();
        }

        // --- Visible Shoulder-Mounted Rocket Launcher (shared by Player & Large) ---
        {
            MeshBuilder body, accent, detail, warhead;
            const float r = b.lowerArmWidth * 0.42f;
            const float len = b.barrelLength * 3.10f;

            // Sturdy angled mounting pylon bolted down to the shoulder pauldron.
            detail.addArmorWedge(Vector3{0.0f, -r * 1.05f, -len * 0.04f},
                                 r * 0.85f, len * 0.24f, r * 0.56f, len * 0.18f,
                                 r * 1.10f, 0.0f, 0.0f);
            detail.addBevelBox(Vector3{0.0f, -r * 1.52f, -len * 0.04f},
                               Vector3{r * 1.08f, r * 0.24f, len * 0.30f}, 0.08f);

            // Faceted armored rocket pod casing (angular chamfered launcher body).
            body.addChamferedHull({
                {-len * 0.34f, r * 0.96f, r * 0.92f, 0.0f, 0.0f, 0.14f},
                {len * 0.28f, r * 1.02f, r * 0.96f, 0.0f, 0.0f, 0.14f},
                {len * 0.62f, r * 0.86f, r * 0.82f, 0.0f, 0.0f, 0.16f},
            }, Vector3{0.0f, 0.0f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);

            // Sloped dorsal recoil-armor shroud atop the pod.
            body.addArmorWedge(Vector3{0.0f, r * 0.96f, len * 0.06f},
                               r * 1.56f, r * 0.32f, r * 1.04f, r * 0.22f,
                               len * 0.64f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);

            // Accent side guard plates & dorsal targeting lock-on rail.
            for (const float sSide : {-1.0f, 1.0f}) {
                accent.addBevelBox(
                    Vector3{sSide * r * 0.96f, 0.0f, len * 0.16f},
                    Vector3{r * 0.22f, r * 0.72f, len * 0.58f}, 0.08f);
            }
            accent.addBevelBox(Vector3{0.0f, r * 1.14f, len * 0.26f},
                               Vector3{r * 0.34f, r * 0.22f, len * 0.44f}, 0.08f);

            // Heavy octagonal launch tube extending forward into the nozzle collar.
            detail.addHexDrum(Vector3{0.0f, 0.0f, len * 0.46f},
                              r * 0.62f, r * 0.58f, len * 0.84f, 8,
                              PI * 0.5f, 0.0f, 0.0f);
            // Flared reinforced front launch nozzle lip at the muzzle tip.
            detail.addHexDrum(Vector3{0.0f, 0.0f, len * 0.88f},
                              r * 0.62f, r * 0.76f, len * 0.12f, 8,
                              PI * 0.5f, 0.0f, 0.0f);
            // Rear exhaust blast-vent cone behind the breech.
            detail.addHexDrum(Vector3{0.0f, 0.0f, -len * 0.42f},
                              r * 0.70f, r * 0.48f, len * 0.20f, 8,
                              PI * 0.5f, 0.0f, 0.0f);

            // Loaded rocket warhead cone seated visibly right inside the front nozzle.
            warhead.addHexDrum(Vector3{0.0f, 0.0f, len * 0.88f},
                               r * 0.44f, r * 0.10f, len * 0.22f, 8,
                               PI * 0.5f, 0.0f, 0.0f);

            shoulderRocketBody = body.upload();
            shoulderRocketAccent = accent.upload();
            shoulderRocketDetail = detail.upload();
            shoulderRocketWarhead = warhead.upload();
        }

        // --- Titan Right-Shoulder Large Artillery Cannon (500u arcing shells) ---
        if (b.shoulderArtillery) {
            MeshBuilder body, accent, detail;
            const float r = b.lowerArmWidth * 0.62f;
            const float len = b.barrelLength * 5.20f;

            // Massive armored shoulder stanchion bolted into right pauldron.
            detail.addArmorWedge(Vector3{0.0f, -r * 1.15f, -len * 0.05f},
                                 r * 1.25f, len * 0.26f, r * 0.88f, len * 0.20f,
                                 r * 1.35f, 0.0f, 0.0f);
            // Colossal armored artillery breech & ammunition drum casing.
            body.addChamferedHull({
                {-len * 0.36f, r * 1.32f, r * 1.22f, 0.0f, 0.0f, 0.16f},
                {len * 0.18f,  r * 1.28f, r * 1.18f, 0.0f, 0.0f, 0.16f},
                {len * 0.36f,  r * 0.96f, r * 0.90f, 0.0f, 0.0f, 0.16f},
            }, Vector3{0.0f, 0.0f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            // Sloped armored gun shield & twin hydraulic recoil recuperators.
            body.addArmorWedge(Vector3{0.0f, r * 1.18f, len * 0.04f},
                               r * 2.15f, r * 0.38f, r * 1.48f, r * 0.26f,
                               len * 0.44f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
            for (const float s : {-1.0f, 1.0f}) {
                accent.addHexDrum(Vector3{s * r * 0.82f, -r * 0.45f, len * 0.32f},
                                  r * 0.30f, r * 0.28f, len * 0.48f, 8,
                                  PI * 0.5f, 0.0f, 0.0f);
                accent.addBevelBox(Vector3{s * r * 1.22f, r * 0.15f, -len * 0.04f},
                                   Vector3{r * 0.28f, r * 0.92f, len * 0.42f}, 0.08f);
            }
            // Long tapered siege artillery barrel + thermal sleeve + heavy slotted muzzle brake.
            detail.addHexDrum(Vector3{0.0f, r * 0.10f, len * 0.54f},
                              r * 0.62f, r * 0.48f, len * 0.86f, 8,
                              PI * 0.5f, 0.0f, 0.0f);
            accent.addHexDrum(Vector3{0.0f, r * 0.10f, len * 0.52f},
                              r * 0.72f, r * 0.68f, len * 0.16f, 8,
                              PI * 0.5f, 0.0f, 0.0f);
            detail.addBevelBox(Vector3{0.0f, r * 0.10f, len * 0.94f},
                               Vector3{r * 1.38f, r * 1.12f, len * 0.15f}, 0.10f);

            artilleryBody = body.upload();
            artilleryAccent = accent.upload();
            artilleryDetail = detail.upload();
        }

        // --- Titan Left-Shoulder Independent Dual-Rifle Tracking Turret ---
        if (b.shoulderTurret) {
            MeshBuilder baseD, body, accent, detail, optic;
            const float r = b.lowerArmWidth * 0.52f;
            const float len = b.barrelLength * 3.85f;

            // Armored cylindrical turntable ring & elevated riser pedestal (clears shoulder!).
            baseD.addHexDrum(Vector3{0.0f, -r * 1.10f, 0.0f},
                             r * 1.42f, r * 1.18f, r * 1.65f, 8);
            baseD.addHexDrum(Vector3{0.0f, -r * 0.28f, 0.0f},
                             r * 1.05f, r * 1.05f, r * 0.55f, 8);

            // Rotating gimbal turret head housing.
            body.addChamferedHull({
                {-len * 0.24f, r * 1.28f, r * 0.86f, 0.0f, 0.0f, 0.14f},
                {len * 0.18f,  r * 1.24f, r * 0.84f, 0.0f, 0.0f, 0.14f},
                {len * 0.30f,  r * 0.92f, r * 0.64f, 0.0f, 0.0f, 0.14f},
            }, Vector3{0.0f, 0.0f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            // Armored side ammo pods + dorsal sensor hood.
            for (const float s : {-1.0f, 1.0f}) {
                accent.addBevelBox(Vector3{s * r * 1.26f, -r * 0.04f, -len * 0.04f},
                                   Vector3{r * 0.36f, r * 0.78f, len * 0.38f}, 0.08f);
            }
            // Central targeting optic visor (renders with glowing red visorMat!).
            optic.addBevelBox(Vector3{0.0f, r * 0.46f, len * 0.26f},
                              Vector3{r * 0.82f, r * 0.32f, r * 0.28f}, 0.06f);
            // Twin parallel long rifle barrels flanking the turret head!
            for (const float s : {-1.0f, 1.0f}) {
                const float bx = s * r * 0.72f;
                detail.addHexDrum(Vector3{bx, 0.0f, len * 0.58f},
                                  r * 0.24f, r * 0.20f, len * 0.84f, 6,
                                  PI * 0.5f, 0.0f, 0.0f);
                accent.addBevelBox(Vector3{bx, r * 0.22f, len * 0.56f},
                                   Vector3{r * 0.28f, r * 0.14f, len * 0.66f}, 0.06f);
                detail.addBevelBox(Vector3{bx, 0.0f, len * 0.96f},
                                   Vector3{r * 0.44f, r * 0.50f, len * 0.09f}, 0.06f);
            }

            turretBaseDetail = baseD.upload();
            turretHeadBody = body.upload();
            turretHeadAccent = accent.upload();
            turretHeadDetail = detail.upload();
            turretOptic = optic.upload();
        }
    }

    ~SharedMeshes() {
        auto freeMesh = [](Mesh& m) {
            if (m.vertexCount > 0) UnloadMesh(m);
        };
        freeMesh(thighBody);
        freeMesh(thighDetail);
        freeMesh(shinBody);
        freeMesh(shinDetail);
        freeMesh(footAccent);
        freeMesh(footDetail);
        freeMesh(jointAccent);
        freeMesh(torsoBottomBody);
        freeMesh(torsoBottomDetail);
        freeMesh(torsoTopBody);
        freeMesh(torsoTopAccent);
        freeMesh(torsoTopDetail);
        freeMesh(headBody);
        freeMesh(headAccent);
        freeMesh(headDetail);
        freeMesh(visor);
        freeMesh(upperArmBody);
        freeMesh(upperArmDetail);
        freeMesh(lowerArmBody);
        freeMesh(handAccent);
        freeMesh(handDetail);
        freeMesh(gunBody);
        freeMesh(gunAccent);
        freeMesh(gunDetail);
        freeMesh(gatlingBarrelsDetail);
        freeMesh(gatlingBarrelsAccent);
        freeMesh(twoHandRifleBody);
        freeMesh(twoHandRifleAccent);
        freeMesh(twoHandRifleDetail);
        freeMesh(shoulderCannonBody);
        freeMesh(shoulderCannonAccent);
        freeMesh(shoulderCannonDetail);
        freeMesh(shoulderRocketBody);
        freeMesh(shoulderRocketAccent);
        freeMesh(shoulderRocketDetail);
        freeMesh(shoulderRocketWarhead);
        freeMesh(artilleryBody);
        freeMesh(artilleryAccent);
        freeMesh(artilleryDetail);
        freeMesh(turretBaseDetail);
        freeMesh(turretHeadBody);
        freeMesh(turretHeadAccent);
        freeMesh(turretHeadDetail);
        freeMesh(turretOptic);
    }

    SharedMeshes(const SharedMeshes&) = delete;
    SharedMeshes& operator=(const SharedMeshes&) = delete;

    static std::shared_ptr<SharedMeshes> acquire(const RobotBuild& build) {
        static std::weak_ptr<SharedMeshes> cache[4];
        const int slot = std::clamp(static_cast<int>(build.robotClass), 0, 3);
        auto shared = cache[slot].lock();
        if (!shared) {
            shared = std::make_shared<SharedMeshes>(build);
            cache[slot] = shared;
        }
        return shared;
    }
};

RobotBuild standardBuild() {
    RobotBuild build{};
    build.robotClass = RobotClass::Standard;
    build.weaponLoadout = WeaponLoadout::DualPistols;
    build.weaponRange = 200.0f;
    build.weaponDamage = 5.0f;
    scaleSkeleton(build, 2.13f);  // top of head ~ level-3 floor (6.84u)
    return build;
}

RobotBuild heavyBuild() {
    RobotBuild build;
    build.robotClass = RobotClass::Heavy;
    build.weaponLoadout = WeaponLoadout::TwoHandedRifle;
    build.weaponRange = 350.0f;
    build.weaponDamage = 8.0f;
    build.colors.body = 0x6e5a3f;    // dusty bronze
    build.colors.accent = 0xff7a2f;  // ember orange

    // 30% more health/shield, 30% less speed.
    build.speed = kRobotBaseSpeed * 0.7f;
    build.torsoHealth = kRobotTorsoHealth * 1.3f;
    build.headHealth = robotVitals::kHeadHealth * 1.3f;
    build.armHealth = robotVitals::kArmHealth * 1.3f;
    build.legHealth = robotVitals::kLegHealth * 1.3f;
    build.shield = kRobotShield * 1.3f;

    // Sleek armored heavy bird skeleton: 1.3x bulk (radius ~0.91), athletic
    // stout legs, broad V-tapered carapace torso, aerodynamic crested cowl,
    // proportioned arms to hold a two-handed rifle at hip and shoulder.
    build.legHeight = 1.05f;
    build.legOffsetX = 0.52f;
    build.thighLen = 0.55f;
    build.thighWidth = 0.54f;
    build.shinLen = 0.50f;
    build.shinWidth = 0.44f;
    build.footWidth = 0.48f;
    build.footHeight = 0.24f;
    build.footLength = 0.94f;
    build.footForward = 0.16f;
    build.torsoBottomHeight = 0.5f;
    build.torsoTopHeight = 0.85f;
    build.torsoWidth = 1.48f;
    build.torsoDepth = 0.92f;
    build.torsoTopWidth = 1.56f;
    build.torsoTopDepth = 0.90f;
    build.shoulderX = 0.80f;
    build.shoulderY = 2.05f;
    build.shoulderZ = 0.16f;
    build.upperArmLen = 0.82f;
    build.upperArmWidth = 0.34f;
    build.lowerArmLen = 0.74f;
    build.lowerArmWidth = 0.30f;
    build.barrelLength = 0.26f;
    build.headWidth = 0.68f;
    build.headHeight = 0.52f;
    build.headDepth = 0.80f;
    build.bird = true;

    build.radius = kRobotRadius * 1.3f;
    build.torsoBottomY = build.legHeight + build.torsoBottomHeight * 0.5f;
    build.torsoTopY = build.legHeight + build.torsoBottomHeight +
                      build.torsoTopHeight * 0.5f;
    build.headY = build.legHeight + build.torsoBottomHeight + build.torsoTopHeight +
                  0.06f + build.headHeight * 0.5f;
    build.eyeHeight = build.headY;
    build.topHeight = build.headY + build.headHeight * 0.5f + 0.30f;  // crest
    scaleSkeleton(build, 2.98f);
    return build;
}

RobotBuild largeBuild() {
    RobotBuild build{};
    build.robotClass = RobotClass::Large;
    build.weaponLoadout = WeaponLoadout::DualRifles;
    build.weaponRange = 350.0f;
    build.weaponDamage = 8.0f;
    build.colors.body = 0x3b424c;    // dark armored gunmetal
    build.colors.accent = 0xe85a2a;  // siege crimson-orange

    // Exact Titan stats: half the speed of the small robot, 2x health/shield/energy,
    // and 4 lasers (2 heavy arm railguns + 2 articulated dorsal shoulder cannons).
    build.speed = kRobotBaseSpeed * 0.5f;
    build.torsoHealth = kRobotTorsoHealth * 2.0f;
    build.headHealth = robotVitals::kHeadHealth * 2.0f;
    build.armHealth = robotVitals::kArmHealth * 2.0f;
    build.legHealth = robotVitals::kLegHealth * 2.0f;
    build.shield = kRobotShield * 2.0f;
    build.maxEnergy = kLaserEnergyMax * 2.0f;
    build.energyRegen = kLaserEnergyRegen * 2.0f;
    build.shoulderLasers = true;
    build.shoulderRocketRight = true;
    build.shoulderRocketLeft = true;

    // Broad, imposing Dreadnought / Siege Titan skeleton proportions before
    // scaling to exactly 2.0x the height of the small (Standard) robot.
    build.legHeight = 1.44f;
    build.legOffsetX = 0.48f;
    build.thighLen = 0.78f;
    build.thighWidth = 0.48f;
    build.shinLen = 0.66f;
    build.shinWidth = 0.40f;
    build.footWidth = 0.46f;
    build.footHeight = 0.24f;
    build.footLength = 0.88f;
    build.footForward = 0.16f;
    build.torsoBottomHeight = 0.52f;
    build.torsoTopHeight = 0.84f;
    build.torsoWidth = 1.24f;
    build.torsoDepth = 0.74f;
    build.torsoTopWidth = 1.40f;
    build.torsoTopDepth = 0.78f;
    build.shoulderX = 0.86f;
    build.shoulderY = 2.52f;
    build.shoulderZ = 0.14f;
    build.upperArmLen = 0.66f;
    build.upperArmWidth = 0.34f;
    build.lowerArmLen = 0.58f;
    build.lowerArmWidth = 0.30f;
    build.barrelLength = 0.28f;
    build.headWidth = 0.60f;
    build.headHeight = 0.48f;
    build.headDepth = 0.68f;
    build.bird = false;
    build.radius = 0.64f;

    build.torsoBottomY = build.legHeight + build.torsoBottomHeight * 0.5f;
    build.torsoTopY = build.legHeight + build.torsoBottomHeight +
                      build.torsoTopHeight * 0.5f;
    build.headY = build.legHeight + build.torsoBottomHeight + build.torsoTopHeight +
                  0.06f + build.headHeight * 0.5f;
    build.eyeHeight = build.headY;
    const float unscaledTop = build.headY + build.headHeight * 0.5f + 0.30f;
    const float targetTop = standardBuild().topHeight * 2.0f;
    scaleSkeleton(build, targetTop / unscaledTop);
    return build;
}

RobotBuild titanBuild() {
    const RobotBuild large = largeBuild();
    RobotBuild build = large;
    build.robotClass = RobotClass::Titan;
    build.weaponLoadout = WeaponLoadout::DualGatlings;
    build.weaponRange = 300.0f;      // 300u dual rotary laser gatling guns
    build.weaponDamage = 1.25f;      // 100 shots/sec combined rapid laser stream
    build.colors.body = 0x2a2f3a;    // dark obsidian warlord steel
    build.colors.accent = 0xd93829;  // crimson-vermilion siege trim

    // Exact Titan Class specs:
    // - 1.5x bigger than the Large robot (~22.2u tall)
    // - 2x health, shield, and energy of the Large robot
    // - 30% less speed than the Large robot (0.70x Large speed)
    // - Dual hand-held rotary laser gatling guns
    // - Right-shoulder 500u arching artillery cannon
    // - Left-shoulder independent tracking dual-rifle turret
    build.speed = large.speed * 0.70f;
    build.torsoHealth = large.torsoHealth * 2.0f;
    build.headHealth = large.headHealth * 2.0f;
    build.armHealth = large.armHealth * 2.0f;
    build.legHealth = large.legHealth * 2.0f;
    build.shield = large.shield * 2.0f;
    build.maxEnergy = large.maxEnergy * 2.0f;
    build.energyRegen = large.energyRegen * 2.0f;
    build.shoulderLasers = false;
    build.shoulderRocketRight = false;
    build.shoulderRocketLeft = false;
    build.shoulderArtillery = true;
    build.shoulderTurret = true;

    scaleSkeleton(build, 1.5f);
    // Preserve exact 1.5x scaling of Large's already-scaled neck gap and total height.
    build.headY = large.headY * 1.5f;
    build.eyeHeight = large.eyeHeight * 1.5f;
    build.topHeight = large.topHeight * 1.5f;
    return build;
}

RobotRig::RobotRig(const RobotBuild& build) : build_(build) {
    baseBody_ = ColorHex(build_.colors.body);
    baseAccent_ = ColorHex(build_.colors.accent);
    bodyMaterial_ = LoadMaterialDefault();
    defaultShader_ = bodyMaterial_.shader;
    accentMaterial_ = LoadMaterialDefault();

    // Visor/eyes: separate material so AI rigs can glow red while the accent
    // stays their team paint. Defaults to the accent color (player rigs).
    visorColor_ = baseAccent_;
    visorMaterial_ = LoadMaterialDefault();
    visorMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = visorColor_;

    // Cached dark metallic mechanical detail material (avoids per-frame copies).
    detailMaterial_ = LoadMaterialDefault();
    detailMaterial_.maps[MATERIAL_MAP_DIFFUSE].color =
        build_.bird ? ColorHex(0x4a3a2a) : ColorHex(0x303a4e);

    // Cached translucent shield hit overlay material.
    shieldMaterial_ = LoadMaterialDefault();
    shieldMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = Color{0, 255, 100, 180};
    shieldMaterialLoaded_ = true;

    // Acquire shared composite meshes for this robot class.
    meshes_ = SharedMeshes::acquire(build_);
}

RobotRig::~RobotRig() { unload(); }

void RobotRig::setShader(const Shader& shader) {
    bodyMaterial_.shader = shader;
    accentMaterial_.shader = shader;
    detailMaterial_.shader = shader;
    shieldMaterial_.shader = shader;
    visorMaterial_.shader = shader;
}

void RobotRig::setMetalTexture(const Texture2D& texture) {
    if (texture.id == 0) return;
    bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = texture;
    accentMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = texture;
    detailMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = texture;
}

void RobotRig::setColors(unsigned int body, unsigned int accent) {
    build_.colors.body = body;
    build_.colors.accent = accent;
    baseBody_ = ColorHex(body);
    baseAccent_ = ColorHex(accent);
    applyMaterialColors();
}

void RobotRig::setVisorColor(Color color) {
    visorColor_ = color;
    visorMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = color;
}

void RobotRig::unload() {
    // Release shared mesh reference (GPU buffers unload automatically when
    // the last rig of this class is destroyed).
    meshes_.reset();

    // Restore default shader & texture before unloading materials so shared
    // resources owned by LightingSystem are never freed here.
    const unsigned int defaultTextureId = rlGetTextureIdDefault();
    bodyMaterial_.shader = defaultShader_;
    accentMaterial_.shader = defaultShader_;
    detailMaterial_.shader = defaultShader_;
    visorMaterial_.shader = defaultShader_;
    bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id = defaultTextureId;
    accentMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id = defaultTextureId;
    detailMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id = defaultTextureId;
    UnloadMaterial(bodyMaterial_);
    UnloadMaterial(accentMaterial_);
    UnloadMaterial(detailMaterial_);
    UnloadMaterial(visorMaterial_);
    if (shieldMaterialLoaded_) {
        shieldMaterial_.shader = defaultShader_;
        UnloadMaterial(shieldMaterial_);
        shieldMaterialLoaded_ = false;
    }
}

namespace {
/**
 * Upper-body group transform: translate to the feet, rotate yaw around Y,
 * then apply the walk swagger — a lateral sway + vertical bob offset in the
 * yawed body frame and a roll about the body's forward axis. Only the upper
 * torso/head/arms use this; the pelvis/legs stay planted so the swagger reads
 * as torso motion. Composition (column vectors): T · Ry · Tsway · Rz.
 */
Matrix swaggerBodyMatrix(const RobotRig& rig) {
    const Vector3 base = Vector3{rig.position.x, rig.position.y + rig.visualYOffset,
                                 rig.position.z};
    Matrix m = MatrixRotateZ(rig.swaggerRoll);
    m = MatrixMultiply(m, MatrixTranslate(rig.swaggerSway, rig.swaggerBob, 0.0f));
    m = MatrixMultiply(m, MatrixRotateY(rig.yaw));
    m = MatrixMultiply(m, MatrixTranslate(base.x, base.y, base.z));
    return m;
}

/** Pelvis group transform: same, but rotating by pelvisYaw (lower torso + legs). */
Matrix pelvisMatrix(const RobotRig& rig) {
    return MatrixMultiply(
        MatrixRotateY(rig.pelvisYaw),
        MatrixTranslate(rig.position.x, rig.position.y + rig.visualYOffset, rig.position.z));
}

/**
 * Part transform: rotate the part about its own origin, then place its center
 * at `center` in group space (raymath's multiply is reversed: T * R).
 * `rotationZ` (default 0) splays the part laterally after the X pitch —
 * matches legPose's abduction composition (Rz applied outside Rx).
 * `rotationY` (default 0) yaws the part after the X pitch — same order as the
 * first-person viewmodel's rotLocal (Rx then Ry), so splayed arm meshes match
 * the splayed arm chains.
 */
Matrix partTransform(const Vector3& center, float rotationX, float rotationZ = 0.0f,
                     float rotationY = 0.0f) {
    Matrix m = MatrixRotateX(rotationX);
    if (rotationY != 0.0f) {
        m = MatrixMultiply(m, MatrixRotateY(rotationY));
    }
    if (rotationZ != 0.0f) {
        m = MatrixMultiply(m, MatrixRotateZ(rotationZ));
    }
    return MatrixMultiply(m, MatrixTranslate(center.x, center.y, center.z));
}

/** part: local matrix relative to the group origin, drawn with a material. */
void drawPart(const RobotRig& rig, const Mesh& mesh, const Material& material,
              const Matrix& local, const Matrix& group) {
    DrawMesh(mesh, material, MatrixMultiply(local, group));
}
}  // namespace

void RobotRig::applyMaterialColors() const {
    // Damage flash overrides the base colors.
    const Color body = flashTimer > 0.0f ? ColorHex(0xff4d4d) : baseBody_;
    const Color accent =
        flashTimer > 0.0f ? ColorLerp(baseAccent_, WHITE, 0.5f) : baseAccent_;
    bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = body;
    accentMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = accent;
}

Vector3 RobotRig::localToWorld(const Vector3& local) const {
    // Upper-body space: roll about local Z, then the swagger sway/bob offset
    // (both body-local), then the yaw rotation — mirrors swaggerBodyMatrix so
    // muzzles, burst points and hit-box centers track the drawn swagger.
    const Vector3 rolled = Vector3RotateByAxisAngle(local, Vector3{0.0f, 0.0f, 1.0f},
                                                    swaggerRoll);
    const Vector3 swayed = Vector3Add(rolled, Vector3{swaggerSway, swaggerBob, 0.0f});
    return Vector3Add(Vector3{position.x, position.y + visualYOffset, position.z},
                      Vector3RotateByAxisAngle(swayed, Vector3{0.0f, 1.0f, 0.0f}, yaw));
}

Vector3 RobotRig::localToWorldPelvis(const Vector3& local) const {
    return Vector3Add(Vector3{position.x, position.y + visualYOffset, position.z},
                      Vector3RotateByAxisAngle(local, Vector3{0.0f, 1.0f, 0.0f}, pelvisYaw));
}

float RobotRig::shoulderElevation() const {
    const float elevation = armAimPitch - kHipDroop * (1.0f - armRaise);
    return std::max(-kMaxShoulderElev, std::min(kMaxShoulderElev, elevation));
}

float RobotRig::crouchPoseAmount() const {
    return std::max(jumpCrouch, crouchBlend) * (1.0f - jumpAirborne);
}

RobotRig::LegPose RobotRig::legPose(bool left) const {
    LegPose pose;
    const float side = left ? -1.0f : 1.0f;
    const Vector3 xAxis{1.0f, 0.0f, 0.0f};
    const Vector3 zAxis{0.0f, 0.0f, 1.0f};
    const Vector3 down{0.0f, -1.0f, 0.0f};

    const float walkThigh = left ? legLeftX : legRightX;
    const float walkKnee = left ? kneeLeftX : kneeRightX;
    float thighPitch = walkThigh + poseThighOffset_;
    float kneeFlex = std::max(0.0f, walkKnee + poseKneeOffset_);

    // Dash lunge (blends over the walk pose): the front leg reaches forward
    // with a slightly bent knee while the back leg trails almost straight,
    // its toe angled down against the ground. Destroyed legs keep their
    // frozen neutral pose.
    const int legIndex = left ? 0 : 1;
    if (dashBlend > 0.001f && !legDestroyed[legIndex]) {
        const float dashThigh = left ? kDashFrontThigh : kDashBackThigh;
        const float dashKnee = left ? kDashFrontKnee : kDashBackKnee;
        thighPitch += (dashThigh - thighPitch) * dashBlend;
        kneeFlex += (dashKnee - kneeFlex) * dashBlend;
    }
    pose.thighPitch = thighPitch;
    pose.shinPitch = thighPitch + kneeFlex;

    // Lateral (Z) abduction for the aiming side-step shuffle, applied in the
    // pelvis frame after the X pitch (outermost): the pitched leg splays out
    // sideways, and the knee flex lifts the stepping foot.
    pose.abduct = left ? legLeftZ : legRightZ;

    pose.hip = Vector3{side * build_.legOffsetX, build_.legHeight, 0.0f};
    const Vector3 thighDir = Vector3RotateByAxisAngle(
        Vector3RotateByAxisAngle(down, xAxis, pose.thighPitch), zAxis, pose.abduct);
    const Vector3 shinDir = Vector3RotateByAxisAngle(
        Vector3RotateByAxisAngle(down, xAxis, pose.shinPitch), zAxis, pose.abduct);
    pose.knee = Vector3Add(pose.hip, Vector3Scale(thighDir, build_.thighLen));
    pose.ankle = Vector3Add(pose.knee, Vector3Scale(shinDir, build_.shinLen));

    // The foot stays level (parallel to the ground) regardless of leg bend,
    // but the dash trails the back foot with the toe angled to the ground.
    pose.footPitch = 0.0f;
    if (dashBlend > 0.001f && !legDestroyed[legIndex] && !left) {
        pose.footPitch = kDashBackFootPitch * dashBlend;
    }
    pose.footCenter = Vector3Add(
        pose.ankle, Vector3RotateByAxisAngle(Vector3{0.0f, -build_.footHeight * 0.5f, build_.footForward},
                                             zAxis, pose.abduct));
    return pose;
}

RobotRig::RiflePose RobotRig::riflePose() const {
    RiflePose pose;
    const float aim = std::clamp(armRaise, 0.0f, 1.0f);

    if (!build_.bird) {
        // Player / Standard humanoid robot carrying a two-handed rifle:
        // - Hip stance (armRaise = 0): held in both hands pointing forward at
        //   hip level. Right hand (-X) holds rear grip; left hand (+X) holds foregrip.
        // - Aim stance (armRaise = 1): raised and braced firmly against the
        //   right shoulder (-X) directly underneath the shoulder-mounted rocket pod.
        const Vector3 hipGrip{
            -build_.shoulderX * 0.24f,
            build_.torsoBottomY + build_.torsoBottomHeight * 0.44f,
            build_.torsoDepth * 0.72f,
        };
        const float hipPitch = 0.02f;
        const float hipYaw = 0.14f;

        const Vector3 aimGrip{
            -build_.shoulderX * 0.44f,
            build_.shoulderY - build_.torsoTopHeight * 0.14f,
            build_.shoulderZ + build_.upperArmLen * 0.72f,
        };
        const float aimPitch = -armAimPitch;
        const float aimYaw = 0.24f;

        pose.grip = Vector3Lerp(hipGrip, aimGrip, aim);
        pose.pitch = hipPitch + (aimPitch - hipPitch) * aim;
        pose.yaw = hipYaw + (aimYaw - hipYaw) * aim;
        pose.roll = 0.0f;
    } else {
        // Medium robot (Heavy): hip-carry across chest -> shoulder-braced aim.
        const Vector3 hipGrip{
            build_.shoulderX * 0.48f,
            build_.torsoBottomY + build_.torsoBottomHeight * 0.44f,
            build_.torsoDepth * 0.72f,
        };
        const float hipPitch = 0.08f;
        const float hipYaw = -0.68f;

        const Vector3 aimGrip{
            build_.shoulderX * 0.46f,
            build_.shoulderY - build_.torsoTopHeight * 0.08f,
            build_.shoulderZ + build_.upperArmLen * 0.76f,
        };
        const float aimPitch = -armAimPitch;
        const float aimYaw = -0.22f;

        pose.grip = Vector3Lerp(hipGrip, aimGrip, aim);
        pose.pitch = hipPitch + (aimPitch - hipPitch) * aim;
        pose.yaw = hipYaw + (aimYaw - hipYaw) * aim;
        pose.roll = 0.0f;
    }

    // Match partTransform rotation order: Rx(pitch) then Ry(yaw).
    const auto rot = [&](const Vector3& v) {
        Vector3 p = Vector3RotateByAxisAngle(v, Vector3{1.0f, 0.0f, 0.0f}, pose.pitch);
        return Vector3RotateByAxisAngle(p, Vector3{0.0f, 1.0f, 0.0f}, pose.yaw);
    };
    const Vector3 fwd = rot(Vector3{0.0f, 0.0f, 1.0f});
    const Vector3 up = rot(Vector3{0.0f, 1.0f, 0.0f});
    const float r = build_.lowerArmWidth * 0.54f;
    pose.foregrip = Vector3Add(
        pose.grip,
        Vector3Add(Vector3Scale(fwd, build_.lowerArmLen * 1.02f),
                   Vector3Scale(up, -r * 0.24f)));
    pose.muzzle = Vector3Add(
        pose.grip,
        Vector3Add(Vector3Scale(fwd, build_.lowerArmLen * 2.48f),
                   Vector3Scale(up, r * 0.46f)));
    return pose;
}

RobotRig::ArmPose RobotRig::armPose(bool left) const {
    ArmPose pose;
    const float side = left ? -1.0f : 1.0f;
    pose.shoulder = Vector3{side * build_.shoulderX, build_.shoulderY, build_.shoulderZ};

    // Two-handed rifle IK: connects BOTH arms and mechanical hands onto the
    // rifle's rear grip and forward foregrip in both hip-carry and shoulder-aim stances.
    if (build_.weaponLoadout == WeaponLoadout::TwoHandedRifle) {
        const RiflePose rifle = riflePose();
        // On Standard (!bird), right arm (-X, left==true) grips rear trigger
        // below right shoulder rocket; left arm (+X, left==false) grips foregrip.
        const Vector3 target =
            build_.bird ? (left ? rifle.foregrip : rifle.grip)
                        : (left ? rifle.grip : rifle.foregrip);
        const Vector3 delta = Vector3Subtract(target, pose.shoulder);
        const float L1 = build_.upperArmLen;
        const float L2 = build_.lowerArmLen;
        const float rawDist = Vector3Length(delta);
        const float dist = std::clamp(rawDist, std::fabs(L1 - L2) + 0.02f,
                                      (L1 + L2) * 0.992f);
        const Vector3 dir = rawDist > 1e-5f ? Vector3Scale(delta, 1.0f / rawDist)
                                            : Vector3{0.0f, 0.0f, 1.0f};
        // Outward + downward elbow bend hint so elbows drop naturally below the rifle.
        const Vector3 poleHint = Vector3Normalize(
            Vector3{side * 0.72f, -0.78f, -0.22f});
        Vector3 bendAxis = Vector3Subtract(
            poleHint, Vector3Scale(dir, Vector3DotProduct(poleHint, dir)));
        if (Vector3LengthSqr(bendAxis) < 1e-5f) {
            bendAxis = Vector3{side, -1.0f, 0.0f};
        }
        bendAxis = Vector3Normalize(bendAxis);

        const float cosA = std::clamp(
            (L1 * L1 + dist * dist - L2 * L2) / (2.0f * L1 * dist), -1.0f, 1.0f);
        const float sinA = std::sqrt(std::max(0.0f, 1.0f - cosA * cosA));
        pose.elbow = Vector3Add(
            pose.shoulder,
            Vector3Add(Vector3Scale(dir, L1 * cosA), Vector3Scale(bendAxis, L1 * sinA)));
        pose.wrist = Vector3Add(pose.shoulder, Vector3Scale(dir, dist));
        pose.muzzle = rifle.muzzle;

        const auto segAngles = [](const Vector3& from, const Vector3& to,
                                  float& outPitch, float& outYaw) {
            const Vector3 v = Vector3Subtract(to, from);
            const float h = std::sqrt(v.x * v.x + v.z * v.z);
            outYaw = h > 1e-5f ? std::atan2(v.x, v.z) : 0.0f;
            outPitch = -std::atan2(v.y, std::max(h, 1e-5f));
        };
        segAngles(pose.shoulder, pose.elbow, pose.upperPitch, pose.upperYaw);
        segAngles(pose.elbow, pose.wrist, pose.lowerPitch, pose.lowerYaw);
        return pose;
    }

    const float shoulderElev = shoulderElevation();

    // Outward slope shared with the first-person viewmodel: the whole arm
    // chain yaws away from the body center by kArmSplay so scene robots
    // splay out exactly like the drawn viewmodel arms.
    const float splayYaw = side * kArmSplay;
    const float splaySin = std::sin(splayYaw);
    const float splayCos = std::cos(splayYaw);

    const Vector3 upperDir{splaySin * std::cos(shoulderElev), std::sin(shoulderElev),
                           splayCos * std::cos(shoulderElev)};
    const Vector3 lowerDir{splaySin * std::cos(armAimPitch), std::sin(armAimPitch),
                           splayCos * std::cos(armAimPitch)};
    const Vector3 lowerUp{-splaySin * std::sin(armAimPitch), std::cos(armAimPitch),
                          -splayCos * std::sin(armAimPitch)};

    pose.elbow = Vector3Add(pose.shoulder, Vector3Scale(upperDir, build_.upperArmLen));
    pose.wrist = Vector3Add(pose.elbow, Vector3Scale(lowerDir, build_.lowerArmLen));
    const float r = build_.lowerArmWidth * 0.54f;
    const float barrelReach =
        build_.weaponLoadout == WeaponLoadout::DualGatlings
            ? build_.barrelLength * 4.55f
            : (build_.weaponLoadout == WeaponLoadout::DualRifles
                   ? build_.barrelLength * 4.30f
                   : build_.barrelLength * 2.25f);
    pose.muzzle = Vector3Add(
        pose.wrist,
        Vector3Add(Vector3Scale(lowerDir, barrelReach), Vector3Scale(lowerUp, r * 0.46f)));
    pose.upperPitch = -shoulderElev;
    pose.lowerPitch = -armAimPitch;
    pose.upperYaw = splayYaw;
    pose.lowerYaw = splayYaw;
    return pose;
}

void RobotRig::poseWalk(float phase, float dt, float aimBlend,
                        float forwardWeight, float strafeWeight) {
    const float crouch = crouchPoseAmount();
    const float swingScale = 1.0f - kCrouchWalkAmplitudeScale * crouch;
    aimBlend = std::max(0.0f, std::min(1.0f, aimBlend));
    const float hipBlend = 1.0f - aimBlend;  // swagger weight (suppressed while aiming)

    // Pelvis-relative movement weights: walking forward/back uses a normal
    // stride (slightly tighter while aiming); lateral strafing triggers the
    // side-step shuffle.
    const float fwd = std::clamp(forwardWeight, -1.0f, 1.0f);
    const float fwdMag = std::fabs(fwd);
    const float strafeMag = std::min(1.0f, std::fabs(strafeWeight));
    const float stridePhase = fwd >= 0.0f ? phase : -phase;
    const float aimStrideScale = 1.0f - 0.22f * aimBlend;

    // Forward/backward stride gait.
    const float swing = std::sin(stridePhase) * kWalkHipAmplitude * swingScale *
                        fwdMag * aimStrideScale;

    // Knees bend during the forward swing (opposite legs, half a cycle apart).
    const float kneeLeftF =
        std::max(0.0f, -std::cos(stridePhase)) * kWalkKneeAmplitude * swingScale *
        fwdMag * aimStrideScale;
    const float kneeRightF =
        std::max(0.0f, std::cos(stridePhase)) * kWalkKneeAmplitude * swingScale *
        fwdMag * aimStrideScale;

    // Side-step shuffle (only when moving laterally relative to the pelvis):
    // the stepping leg splays out laterally and lifts slightly.
    const float stepAmp = kSideStepAbduction * swingScale;
    const float stepLeft = std::max(0.0f, std::sin(phase)) * stepAmp * strafeMag;
    const float stepRight = std::max(0.0f, -std::sin(phase)) * stepAmp * strafeMag;
    const float liftLeft = std::max(0.0f, std::sin(phase)) * kSideStepKneeLift *
                           swingScale * strafeMag;
    const float liftRight = std::max(0.0f, -std::sin(phase)) * kSideStepKneeLift *
                            swingScale * strafeMag;

    // Walk swagger (upper body + aim sway): strongest at a normal walk,
    // reduced by crouch, suppressed to zero by aiming.
    const float swaggerScale = hipBlend * swingScale;
    swaggerRoll = std::sin(phase) * kSwaggerRoll * swaggerScale;
    swaggerSway = std::sin(phase) * kSwaggerSway * swaggerScale;
    swaggerBob = -std::abs(std::cos(phase)) * kSwaggerBob * swaggerScale;
    swaggerAimYaw = std::sin(phase) * kSwaggerAimYaw * swaggerScale;
    swaggerAimPitch = std::sin(phase * 2.0f) * kSwaggerAimPitch * swaggerScale;

    // Destroyed legs never swing: they ease back to the neutral vertical pose
    // (same settle curve as settleWalk) and stay there.
    const float settle = 1.0f - std::exp(-kWalkSettleRate * dt);
    if (legDestroyed[0]) {
        legLeftX += -legLeftX * settle;
        kneeLeftX += -kneeLeftX * settle;
        legLeftZ += -legLeftZ * settle;
    } else {
        legLeftX = swing;
        kneeLeftX = kneeLeftF + liftLeft;
        legLeftZ = -stepLeft;
    }
    if (legDestroyed[1]) {
        legRightX += -legRightX * settle;
        kneeRightX += -kneeRightX * settle;
        legRightZ += -legRightZ * settle;
    } else {
        legRightX = -swing;
        kneeRightX = kneeRightF + liftRight;
        legRightZ = stepRight;
    }
}

void RobotRig::settleWalk(float dt) {
    const float settle = 1.0f - std::exp(-kWalkSettleRate * dt);
    legLeftX += -legLeftX * settle;
    legRightX += -legRightX * settle;
    kneeLeftX += -kneeLeftX * settle;
    kneeRightX += -kneeRightX * settle;
    legLeftZ += -legLeftZ * settle;
    legRightZ += -legRightZ * settle;
    swaggerRoll += -swaggerRoll * settle;
    swaggerSway += -swaggerSway * settle;
    swaggerBob += -swaggerBob * settle;
    swaggerAimYaw += -swaggerAimYaw * settle;
    swaggerAimPitch += -swaggerAimPitch * settle;
}

void RobotRig::startJumpCrouch() {
    jumpCrouch = 1.0f;
    visualYOffset = -build_.legHeight * (1.0f - std::cos(kJumpCrouchBend));
}

void RobotRig::setJumpAirborne(bool airborne) { airborneTarget_ = airborne; }

void RobotRig::setJumpjetActive(bool active) { jumpjetTarget_ = active; }

void RobotRig::setCrouched(bool crouched) { crouchTarget_ = crouched; }

void RobotRig::setDashing(bool dashing) { dashTarget_ = dashing; }

void RobotRig::triggerLanding() {
    jumpCrouch = 1.0f;
    jumpAirborne = 0.0f;
    jumpjetBlend = 0.0f;
    airborneTarget_ = false;
    jumpjetTarget_ = false;
    visualYOffset = -build_.legHeight * (1.0f - std::cos(kJumpCrouchBend));
}

void RobotRig::updateJumpAnimation(float dt) {
    const float airTarget = airborneTarget_ ? 1.0f : 0.0f;
    const float jetTarget = jumpjetTarget_ ? 1.0f : 0.0f;
    const float stanceTarget = crouchTarget_ ? 1.0f : 0.0f;
    const float dashTarget = dashTarget_ ? 1.0f : 0.0f;
    jumpAirborne +=
        (airTarget - jumpAirborne) * (1.0f - std::exp(-kJumpAirBlendRate * dt));
    jumpjetBlend +=
        (jetTarget - jumpjetBlend) * (1.0f - std::exp(-kJumpjetBlendRate * dt));
    crouchBlend +=
        (stanceTarget - crouchBlend) * (1.0f - std::exp(-kCrouchBlendRate * dt));
    // The dash stance snaps in fast and eases back out when it ends.
    dashBlend += (dashTarget - dashBlend) *
                 (1.0f - std::exp(-(dashTarget_ ? kDashBlendInRate : kDashBlendOutRate) * dt));
    jumpCrouch = std::max(0.0f, jumpCrouch - kJumpCrouchDecay * dt);
    // Grounded crouch only: both the Space launch crouch and the held C stance
    // fade out as the robot leaves the ground, so mid-air jet input never
    // produces a crouch pose. Bending the knees shortens both legs by
    // build_.legHeight * (1 - cos(angle)); lowering the rig by the same amount
    // keeps the feet planted while the torso and camera drop. The dash lunge
    // adds the same style of small dip, grounded only (an airborne dash keeps
    // the lunge in the legs without lowering the rig).
    const float crouchAngle = kJumpCrouchBend * crouchPoseAmount();
    const float dashAngle = kDashCrouchBend * dashBlend * (1.0f - jumpAirborne);
    visualYOffset = -build_.legHeight * (1.0f - std::cos(crouchAngle)) -
                    build_.legHeight * (1.0f - std::cos(dashAngle));
}

void RobotRig::poseJump() {
    const float crouchAngle = kJumpCrouchBend * crouchPoseAmount();
    poseThighOffset_ = -crouchAngle;
    poseKneeOffset_ = crouchAngle * 2.0f;

    const float air = jumpAirborne * (1.0f - 0.55f * jumpjetBlend);
    poseThighOffset_ -= kJumpAirTuck * air;
    poseKneeOffset_ += kJumpAirKnee * air;

    const float jet = jumpjetBlend;
    poseThighOffset_ += 0.12f * jet;
    poseKneeOffset_ = std::max(0.0f, poseKneeOffset_ - 0.24f * jet);
}

void RobotRig::aimArms(float aimPitch, float raiseBlend) {
    armAimPitch = std::max(-kMaxArmPitch, std::min(kMaxArmPitch, aimPitch));
    armRaise = std::max(0.0f, std::min(1.0f, raiseBlend));
}

void RobotRig::drawParts(const Matrix& body, const Matrix& pelvis,
                         const Material* overrideMaterial, float scale, RigLod lod,
                         bool omitHead) const {
    if (!meshes_) return;
    const SharedMeshes& m = *meshes_;
    const Material& bodyMat = overrideMaterial != nullptr ? *overrideMaterial : bodyMaterial_;
    const Material& accentMat =
        overrideMaterial != nullptr ? *overrideMaterial : accentMaterial_;
    const Material& detailMat =
        overrideMaterial != nullptr ? *overrideMaterial : detailMaterial_;
    const Material& visorMat =
        overrideMaterial != nullptr ? *overrideMaterial : visorMaterial_;
    const Matrix partScale = MatrixScale(scale, scale, scale);
    const bool detail = lod == RigLod::Full;

    auto part = [&](const Vector3& center, float rotationX, float rotationZ = 0.0f,
                    float rotationY = 0.0f) {
        return MatrixMultiply(partScale,
                              partTransform(center, rotationX, rotationZ, rotationY));
    };
    auto placed = [&](const Vector3& center) {
        return MatrixMultiply(partScale, MatrixTranslate(center.x, center.y, center.z));
    };

    // --- Legs (pelvis space): sculpted greaves + rounded joints + wedge feet ---
    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        const LegPose leg = legPose(left);

        const Vector3 thighCenter = Vector3Scale(Vector3Add(leg.hip, leg.knee), 0.5f);
        const Matrix thighXf = part(thighCenter, leg.thighPitch, leg.abduct);
        drawPart(*this, m.thighBody, bodyMat, thighXf, pelvis);
        if (detail) drawPart(*this, m.thighDetail, detailMat, thighXf, pelvis);

        const Vector3 shinCenter = Vector3Scale(Vector3Add(leg.knee, leg.ankle), 0.5f);
        const Matrix shinXf = part(shinCenter, leg.shinPitch, leg.abduct);
        drawPart(*this, m.shinBody, bodyMat, shinXf, pelvis);
        if (detail) drawPart(*this, m.shinDetail, detailMat, shinXf, pelvis);

        drawPart(*this, m.jointAccent, accentMat, part(leg.knee, leg.shinPitch, leg.abduct), pelvis);

        const Matrix footXf = part(leg.footCenter, leg.footPitch, leg.abduct);
        drawPart(*this, m.footAccent, accentMat, footXf, pelvis);
        if (detail) drawPart(*this, m.footDetail, detailMat, footXf, pelvis);
    }

    // --- Lower torso / pelvis (pelvis space) ----------------------------------
    {
        const Matrix lowerXf = placed(Vector3{0.0f, build_.torsoBottomY, 0.0f});
        drawPart(*this, m.torsoBottomBody, bodyMat, lowerXf, pelvis);
        if (detail) drawPart(*this, m.torsoBottomDetail, detailMat, lowerXf, pelvis);
    }

    // --- Upper torso / chest / swept pauldrons / thruster pack (body space) ---
    {
        const Matrix upperXf = placed(Vector3{0.0f, build_.torsoTopY, 0.0f});
        drawPart(*this, m.torsoTopBody, bodyMat, upperXf, body);
        drawPart(*this, m.torsoTopAccent, accentMat, upperXf, body);
        if (detail) drawPart(*this, m.torsoTopDetail, detailMat, upperXf, body);
    }

    // --- Articulated dorsal shoulder laser cannons (Large 4-laser Titan) ------
    if (build_.shoulderLasers && m.shoulderCannonBody.vertexCount > 0) {
        const float mountY = build_.torsoTopY + build_.torsoTopHeight * 0.72f;
        const float mountZ = build_.shoulderZ - build_.torsoTopDepth * 0.08f;
        for (const int side : {-1, 1}) {
            const Vector3 pivot{static_cast<float>(side) * (build_.shoulderX * 0.56f),
                                mountY, mountZ};
            const Matrix cannonXf = part(pivot, -armAimPitch, 0.0f, 0.0f);
            drawPart(*this, m.shoulderCannonBody, bodyMat, cannonXf, body);
            drawPart(*this, m.shoulderCannonAccent, accentMat, cannonXf, body);
            if (detail) drawPart(*this, m.shoulderCannonDetail, detailMat, cannonXf, body);
        }
    }

    // --- Visible shoulder-mounted rocket launcher(s) (Player: right; Large: both) -
    if (m.shoulderRocketBody.vertexCount > 0 &&
        (build_.shoulderRocketRight || build_.shoulderRocketLeft)) {
        const bool mounts[2] = {build_.shoulderRocketRight, build_.shoulderRocketLeft};
        for (int idx = 0; idx < 2; ++idx) {
            if (!mounts[idx]) continue;
            const bool rightSide = (idx == 0);
            const Vector3 pivot = shoulderRocketPivot(rightSide);
            const Matrix rocketXf = part(pivot, -armAimPitch, 0.0f, 0.0f);
            drawPart(*this, m.shoulderRocketBody, bodyMat, rocketXf, body);
            drawPart(*this, m.shoulderRocketAccent, accentMat, rocketXf, body);
            if (detail) drawPart(*this, m.shoulderRocketDetail, detailMat, rocketXf, body);
            if (shoulderRocketLoaded && m.shoulderRocketWarhead.vertexCount > 0) {
                drawPart(*this, m.shoulderRocketWarhead, accentMat, rocketXf, body);
            }
        }
    }

    // --- Titan Right-Shoulder Large Artillery Cannon -------------------------
    if (build_.shoulderArtillery && m.artilleryBody.vertexCount > 0) {
        const Vector3 pivot = shoulderArtilleryPivot();
        const Matrix artXf = part(pivot, -artilleryPitch, 0.0f, 0.0f);
        drawPart(*this, m.artilleryBody, bodyMat, artXf, body);
        drawPart(*this, m.artilleryAccent, accentMat, artXf, body);
        if (detail) drawPart(*this, m.artilleryDetail, detailMat, artXf, body);
    }

    // --- Titan Left-Shoulder Independent Dual-Rifle Tracking Turret ----------
    if (build_.shoulderTurret && m.turretHeadBody.vertexCount > 0) {
        const Vector3 pivot = shoulderTurretPivotLocal();
        if (detail && m.turretBaseDetail.vertexCount > 0) {
            drawPart(*this, m.turretBaseDetail, detailMat, placed(pivot), body);
        }
        const Matrix turretXf = part(pivot, -shoulderTurretPitch, 0.0f, shoulderTurretYaw);
        drawPart(*this, m.turretHeadBody, bodyMat, turretXf, body);
        drawPart(*this, m.turretHeadAccent, accentMat, turretXf, body);
        if (detail) drawPart(*this, m.turretHeadDetail, detailMat, turretXf, body);
        if (m.turretOptic.vertexCount > 0) {
            drawPart(*this, m.turretOptic, visorMat, turretXf, body);
        }
    }

    // --- Head / neck / visor (body space; skipped in first person or head kill) -
    if (!hideFace && !omitHead) {
        const Matrix headXf = placed(Vector3{0.0f, build_.headY, 0.0f});
        drawPart(*this, m.headBody, bodyMat, headXf, body);
        drawPart(*this, m.visor, visorMat, headXf, body);
        if (detail) {
            drawPart(*this, m.headAccent, accentMat, headXf, body);
            drawPart(*this, m.headDetail, detailMat, headXf, body);
        }
    }

    // --- Arms + Mechanical Hands + Handheld Weapons (body space) -------------
    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        if (armDestroyed[left ? 0 : 1]) continue;
        const ArmPose arm = armPose(left);

        drawPart(*this, m.jointAccent, accentMat, part(arm.shoulder, 0.0f), body);

        const Vector3 upperCenter = Vector3Scale(Vector3Add(arm.shoulder, arm.elbow), 0.5f);
        const Matrix upperArmXf = part(upperCenter, arm.upperPitch, 0.0f, arm.upperYaw);
        drawPart(*this, m.upperArmBody, bodyMat, upperArmXf, body);
        if (detail) drawPart(*this, m.upperArmDetail, detailMat, upperArmXf, body);

        drawPart(*this, m.jointAccent, accentMat,
                 part(arm.elbow, arm.lowerPitch, 0.0f, arm.lowerYaw), body);

        const Vector3 lowerCenter = Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f);
        drawPart(*this, m.lowerArmBody, bodyMat,
                 part(lowerCenter, arm.lowerPitch, 0.0f, arm.lowerYaw), body);

        const Matrix wristXf = part(arm.wrist, arm.lowerPitch, 0.0f, arm.lowerYaw);
        drawPart(*this, m.handAccent, accentMat, wristXf, body);
        if (detail) drawPart(*this, m.handDetail, detailMat, wristXf, body);

        // DualPistols (Small), DualRifles (Large), and DualGatlings (Titan):
        // draw weapon held in each equipped hand.
        if (build_.weaponLoadout != WeaponLoadout::TwoHandedRifle &&
            handWeaponVisible[left ? 0 : 1] &&
            m.gunBody.vertexCount > 0) {
            drawPart(*this, m.gunBody, bodyMat, wristXf, body);
            drawPart(*this, m.gunAccent, accentMat, wristXf, body);
            if (detail) drawPart(*this, m.gunDetail, detailMat, wristXf, body);
            if (build_.weaponLoadout == WeaponLoadout::DualGatlings &&
                m.gatlingBarrelsDetail.vertexCount > 0) {
                const float r = build_.lowerArmWidth * 0.56f;
                Matrix spinXf = MatrixRotateZ(left ? gatlingSpinAngle : -gatlingSpinAngle);
                spinXf = MatrixMultiply(spinXf, MatrixTranslate(0.0f, r * 0.44f, 0.0f));
                spinXf = MatrixMultiply(spinXf, wristXf);
                drawPart(*this, m.gatlingBarrelsDetail, detailMat, spinXf, body);
                if (detail) drawPart(*this, m.gatlingBarrelsAccent, accentMat, spinXf, body);
            }
        }
    }

    // Two-handed rifle: held at the hip (walk/idle) or braced into the right shoulder (aiming).
    const bool rifleArmAlive = build_.bird ? !armDestroyed[1]
                                           : (!armDestroyed[0] || !armDestroyed[1]);
    if (build_.weaponLoadout == WeaponLoadout::TwoHandedRifle &&
        rifleArmAlive && m.twoHandRifleBody.vertexCount > 0) {
        const RiflePose rifle = riflePose();
        const Matrix rifleXf = part(rifle.grip, rifle.pitch, rifle.roll, rifle.yaw);
        drawPart(*this, m.twoHandRifleBody, bodyMat, rifleXf, body);
        drawPart(*this, m.twoHandRifleAccent, accentMat, rifleXf, body);
        if (detail) drawPart(*this, m.twoHandRifleDetail, detailMat, rifleXf, body);
    }
}

void RobotRig::drawRobotPieces(const Matrix& body, const Matrix& pelvis, RigLod lod) const {
    drawParts(body, pelvis, nullptr, 1.0f, lod);
}

void RobotRig::draw(RigLod lod) const {
    if (lod == RigLod::Box) return;  // caller renders the batched stand-in cube
    applyMaterialColors();
    if (!visible) return;

    const Matrix body = swaggerBodyMatrix(*this);
    const Matrix pelvis = pelvisMatrix(*this);

    drawRobotPieces(body, pelvis, lod);

    // The shield overlay re-draws every part with an inflated shell — far too
    // expensive beyond full detail, so only the near tier flashes.
    if (shieldFlashTimer > 0.0f && lod == RigLod::Full) {
        drawShieldOverlay(body, pelvis);
    }
}

void RobotRig::drawFallenBody(const Vector3& pos, float bodyYaw, float fallPitch,
                              bool omitHead) const {
    if (!meshes_) return;
    applyMaterialColors();
    // Lift slightly as the body lies horizontal so its chest/back rests on
    // top of the ground instead of clipping halfway beneath the asphalt.
    const float lift = build_.torsoTopDepth * 0.56f * std::fabs(std::sin(fallPitch));
    Matrix xf = MatrixRotateX(fallPitch);
    xf = MatrixMultiply(xf, MatrixRotateY(bodyYaw));
    xf = MatrixMultiply(xf, MatrixTranslate(pos.x, pos.y + lift, pos.z));
    drawParts(xf, xf, nullptr, 1.0f, RigLod::Full, omitHead);
}

void RobotRig::drawDetachedLegs(const Vector3& pos, float bodyYaw, float fallPitch) const {
    if (!meshes_) return;
    applyMaterialColors();
    const SharedMeshes& m = *meshes_;
    const float lift = build_.thighWidth * 0.65f * std::fabs(std::sin(fallPitch));
    Matrix pelvis = MatrixRotateX(fallPitch);
    pelvis = MatrixMultiply(pelvis, MatrixRotateY(bodyYaw));
    pelvis = MatrixMultiply(pelvis, MatrixTranslate(pos.x, pos.y + lift, pos.z));

    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        const LegPose leg = legPose(left);
        const Vector3 thighCenter = Vector3Scale(Vector3Add(leg.hip, leg.knee), 0.5f);
        const Matrix thighXf = partTransform(thighCenter, leg.thighPitch, leg.abduct);
        drawPart(*this, m.thighBody, bodyMaterial_, thighXf, pelvis);
        drawPart(*this, m.thighDetail, detailMaterial_, thighXf, pelvis);

        const Vector3 shinCenter = Vector3Scale(Vector3Add(leg.knee, leg.ankle), 0.5f);
        const Matrix shinXf = partTransform(shinCenter, leg.shinPitch, leg.abduct);
        drawPart(*this, m.shinBody, bodyMaterial_, shinXf, pelvis);
        drawPart(*this, m.shinDetail, detailMaterial_, shinXf, pelvis);

        drawPart(*this, m.jointAccent, accentMaterial_,
                 partTransform(leg.knee, leg.shinPitch, leg.abduct), pelvis);

        const Matrix footXf = partTransform(leg.footCenter, leg.footPitch, leg.abduct);
        drawPart(*this, m.footAccent, accentMaterial_, footXf, pelvis);
        drawPart(*this, m.footDetail, detailMaterial_, footXf, pelvis);
    }

    const Matrix lowerXf = MatrixTranslate(0.0f, build_.torsoBottomY, 0.0f);
    drawPart(*this, m.torsoBottomBody, bodyMaterial_, lowerXf, pelvis);
    drawPart(*this, m.torsoBottomDetail, detailMaterial_, lowerXf, pelvis);
}

void RobotRig::drawDetachedArm(const Vector3& pos, const Vector3& rotEuler, bool left) const {
    if (!meshes_) return;
    (void)left;
    applyMaterialColors();
    const SharedMeshes& m = *meshes_;

    // Assemble the arm along local +Z centered at the elbow (z = 0) so
    // airborne tumbling rotates smoothly around its center of mass.
    Matrix parent = MatrixRotateXYZ(rotEuler);
    parent = MatrixMultiply(parent, MatrixTranslate(pos.x, pos.y, pos.z));

    const float uLen = build_.upperArmLen;
    const float lLen = build_.lowerArmLen;
    const Matrix shoulderXf = MatrixTranslate(0.0f, 0.0f, -uLen);
    const Matrix upperXf = MatrixTranslate(0.0f, 0.0f, -uLen * 0.5f);
    const Matrix elbowXf = MatrixIdentity();
    const Matrix lowerXf = MatrixTranslate(0.0f, 0.0f, lLen * 0.5f);
    const Matrix handXf = MatrixTranslate(0.0f, 0.0f, lLen);

    drawPart(*this, m.jointAccent, accentMaterial_, shoulderXf, parent);
    drawPart(*this, m.upperArmBody, bodyMaterial_, upperXf, parent);
    drawPart(*this, m.upperArmDetail, detailMaterial_, upperXf, parent);
    drawPart(*this, m.jointAccent, accentMaterial_, elbowXf, parent);
    drawPart(*this, m.lowerArmBody, bodyMaterial_, lowerXf, parent);
    drawPart(*this, m.handAccent, accentMaterial_, handXf, parent);
    drawPart(*this, m.handDetail, detailMaterial_, handXf, parent);
}

void RobotRig::drawShieldOverlay(const Matrix& body, const Matrix& pelvis) const {
    const float intensity = std::max(
        0.0f, std::min(1.0f, shieldFlashTimer / kShieldFlashDuration));
    shieldMaterial_.maps[MATERIAL_MAP_DIFFUSE].color =
        Color{70, 255, 130, static_cast<unsigned char>(180.0f * intensity)};

    drawParts(body, pelvis, &shieldMaterial_, kShieldOverlayScale);
}

Vector3 RobotRig::muzzleWorld(bool left) const {
    return localToWorld(armPose(left).muzzle);
}

Vector3 RobotRig::muzzleShoulderWorld(bool left) const {
    const float side = left ? -1.0f : 1.0f;
    const Vector3 pivot{side * (build_.shoulderX * 0.56f),
                        build_.torsoTopY + build_.torsoTopHeight * 0.72f,
                        build_.shoulderZ - build_.torsoTopDepth * 0.08f};
    const float len = build_.barrelLength * 3.15f;
    const Vector3 aimDir{0.0f, std::sin(armAimPitch), std::cos(armAimPitch)};
    return localToWorld(Vector3Add(pivot, Vector3Scale(aimDir, len)));
}

Vector3 RobotRig::shoulderRocketPivot(bool rightSide) const {
    // Right-handed +Z forward: -X is the robot's right side (right edge of FP
    // view and right shoulder in TP view); +X is the left shoulder.
    const float side = rightSide ? -1.0f : 1.0f;
    if (build_.robotClass == RobotClass::Large) {
        return Vector3{side * (build_.shoulderX * 1.08f),
                       build_.torsoTopY + build_.torsoTopHeight * 0.58f,
                       build_.shoulderZ + build_.torsoTopDepth * 0.10f};
    }
    return Vector3{side * (build_.shoulderX * 0.96f),
                   build_.torsoTopY + build_.torsoTopHeight * 0.56f,
                   build_.shoulderZ + build_.torsoTopDepth * 0.14f};
}

float RobotRig::shoulderRocketNozzleZ() const {
    // Matches the front lip of the flared octagonal launch nozzle (len * 0.94).
    return build_.barrelLength * 3.10f * 0.94f;
}

Vector3 RobotRig::eyeWorld() const {
    return localToWorld(Vector3{0.0f, build_.eyeHeight, 0.0f});
}
Vector3 RobotRig::headCenterWorld() const {
    return localToWorld(Vector3{0.0f, build_.headY, 0.0f});
}

Vector3 RobotRig::headFaceWorld() const {
    if (build_.bird) {
        return localToWorld(Vector3{0.0f, build_.headY + build_.headHeight * 0.08f,
                                    build_.headDepth * 0.64f});
    }
    return localToWorld(Vector3{0.0f, build_.headY + build_.headHeight * 0.06f,
                                build_.headDepth * 0.58f + 0.05f});
}

Vector3 RobotRig::rocketMuzzleWorld(bool rightSide) const {
    // Exact world-space front nozzle tip of the visible shoulder-mounted rocket
    // launcher, tracking body yaw, aim pitch, and walk swagger identically to
    // the drawn pod geometry.
    const Vector3 pivot = shoulderRocketPivot(rightSide);
    const Vector3 aimDir{0.0f, std::sin(armAimPitch), std::cos(armAimPitch)};
    return localToWorld(Vector3Add(pivot, Vector3Scale(aimDir, shoulderRocketNozzleZ())));
}

Vector3 RobotRig::shoulderArtilleryPivot() const {
    // Right shoulder (-X in right-handed +Z forward rig space).
    return Vector3{-build_.shoulderX * 1.06f,
                   build_.torsoTopY + build_.torsoTopHeight * 0.72f,
                   build_.shoulderZ + build_.torsoTopDepth * 0.04f};
}

Vector3 RobotRig::shoulderTurretPivotLocal() const {
    // Left shoulder (+X in right-handed +Z forward rig space), mounted high
    // on its armored riser pedestal for clean clearance over the pauldron.
    return Vector3{build_.shoulderX * 1.06f,
                   build_.torsoTopY + build_.torsoTopHeight * 0.86f,
                   build_.shoulderZ + build_.torsoTopDepth * 0.06f};
}

Vector3 RobotRig::artilleryMuzzleWorld() const {
    const Vector3 pivot = shoulderArtilleryPivot();
    const float r = build_.lowerArmWidth * 0.62f;
    const float len = build_.barrelLength * 5.20f;
    const Vector3 aimDir{0.0f, std::sin(artilleryPitch), std::cos(artilleryPitch)};
    const Vector3 upDir{0.0f, std::cos(artilleryPitch), -std::sin(artilleryPitch)};
    const Vector3 localTip = Vector3Add(
        pivot, Vector3Add(Vector3Scale(aimDir, len * 1.02f), Vector3Scale(upDir, r * 0.10f)));
    return localToWorld(localTip);
}

Vector3 RobotRig::shoulderTurretPivotWorld() const {
    return localToWorld(shoulderTurretPivotLocal());
}

Vector3 RobotRig::shoulderTurretMuzzleWorld(bool rightBarrel) const {
    const Vector3 pivot = shoulderTurretPivotLocal();
    const float r = build_.lowerArmWidth * 0.52f;
    const float len = build_.barrelLength * 3.85f;
    const float bx = (rightBarrel ? -1.0f : 1.0f) * r * 0.72f;
    Vector3 tip{bx, 0.0f, len * 1.02f};
    tip = Vector3RotateByAxisAngle(tip, Vector3{1.0f, 0.0f, 0.0f}, -shoulderTurretPitch);
    tip = Vector3RotateByAxisAngle(tip, Vector3{0.0f, 1.0f, 0.0f}, shoulderTurretYaw);
    return localToWorld(Vector3Add(pivot, tip));
}

bool RobotRig::canShoulderTurretFireAt(const Vector3& targetWorld) const {
    if (!build_.shoulderTurret) return false;
    const Vector3 pivotW = shoulderTurretPivotWorld();
    const Vector3 toTarget = Vector3Subtract(targetWorld, pivotW);
    const float dist = Vector3Length(toTarget);
    if (dist < 1.0f) return false;
    const Vector3 worldDir = Vector3Scale(toTarget, 1.0f / dist);

    // 1. Body-local angular safe-arc guard: Left shoulder sits at +X; the
    //    Titan's head, upper torso, and right-shoulder Artillery Cannon occupy
    //    the -X side below high elevation. Block firing across -X into the body!
    const float cosY = std::cos(-yaw);
    const float sinY = std::sin(-yaw);
    const Vector3 localDir{
        worldDir.x * cosY + worldDir.z * sinY,
        worldDir.y,
        -worldDir.x * sinY + worldDir.z * cosY};
    if (localDir.x < -0.22f && localDir.y < 0.34f) {
        return false;
    }

    // 2. Authoritative self-occlusion check: cast from BOTH turret barrel
    //    muzzles toward the target against the Titan's own hitboxes AND the
    //    right-shoulder artillery cannon volume so shots NEVER pass through the Titan!
    const Vector3 artPivotW = localToWorld(shoulderArtilleryPivot());
    const float artRadius = build_.lowerArmWidth * 1.45f;
    for (const bool rb : {true, false}) {
        const Vector3 muzzle = shoulderTurretMuzzleWorld(rb);
        const Vector3 seg = Vector3Subtract(targetWorld, muzzle);
        const float segDist = Vector3Length(seg);
        if (segDist < 1.0f) return false;
        const Vector3 dir = Vector3Scale(seg, 1.0f / segDist);
        if (rayHit(Ray{muzzle, dir}, segDist) >= 0.0f) {
            return false;
        }
        // Check right-shoulder artillery breech/cannon sphere
        const Vector3 toArt = Vector3Subtract(artPivotW, muzzle);
        const float proj = Vector3DotProduct(toArt, dir);
        if (proj > 0.0f && proj < segDist) {
            const float perpSq = Vector3LengthSqr(toArt) - proj * proj;
            if (perpSq < artRadius * artRadius) return false;
        }
    }
    return true;
}

Vector3 RobotRig::rifleGripWorld() const {
    return localToWorld(riflePose().grip);
}

Vector3 RobotRig::rifleButtstockWorld() const {
    const RiflePose rifle = riflePose();
    Vector3 back{0.0f, build_.lowerArmWidth * 0.54f * 0.24f, -build_.lowerArmLen * 1.06f};
    back = Vector3RotateByAxisAngle(back, Vector3{1.0f, 0.0f, 0.0f}, rifle.pitch);
    back = Vector3RotateByAxisAngle(back, Vector3{0.0f, 1.0f, 0.0f}, rifle.yaw);
    return localToWorld(Vector3Add(rifle.grip, back));
}

Vector3 RobotRig::footWorld(bool left) const {
    const LegPose leg = legPose(left);
    return localToWorldPelvis(
        Vector3{leg.footCenter.x, leg.footCenter.y + build_.footHeight * 0.5f, leg.footCenter.z});
}

Vector3 RobotRig::armBurstPoint(bool left) const {
    const ArmPose arm = armPose(left);
    return localToWorld(Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f));
}

Vector3 RobotRig::thighGlowWorld(bool left) const {
    // Front-face strip on the thigh: the segment center pushed out along the
    // thigh's rotated front normal (walk swing + side-step splay tracked).
    const LegPose leg = legPose(left);
    const Vector3 center = Vector3Scale(Vector3Add(leg.hip, leg.knee), 0.5f);
    Vector3 front = Vector3RotateByAxisAngle(
        Vector3{0.0f, 0.0f, build_.thighWidth * 0.62f}, Vector3{1.0f, 0.0f, 0.0f},
        leg.thighPitch);
    front = Vector3RotateByAxisAngle(front, Vector3{0.0f, 0.0f, 1.0f}, leg.abduct);
    return localToWorldPelvis(Vector3Add(center, front));
}

Vector3 RobotRig::legGlowLightWorld() const {
    return localToWorldPelvis(Vector3{0.0f, build_.torsoBottomY,
                                      build_.torsoDepth * 0.5f + 0.35f});
}
Vector3 RobotRig::backGlowWorld() const {
    // Back bar on the backpack unit's outer face.
    const float backpackZ = -(build_.torsoTopDepth * 0.5f + build_.torsoDepth * 0.2f) -
                            build_.torsoDepth * 0.165f - 0.03f;
    return localToWorld(Vector3{0.0f, build_.torsoTopY + build_.torsoTopHeight * 0.18f,
                                backpackZ});
}

Vector3 RobotRig::chestGlowWorld(bool left) const {
    // Small cube just proud of the chest plate, flanking it left/right.
    const float side = left ? -1.0f : 1.0f;
    return localToWorld(Vector3{side * build_.torsoWidth * 0.30f,
                                build_.torsoTopY - build_.torsoTopHeight * 0.02f,
                                build_.torsoTopDepth * 0.5f + 0.20f});
}

Vector3 RobotRig::backGlowNormal() const {
    return Vector3RotateByAxisAngle(Vector3{0.0f, 0.0f, -1.0f}, Vector3{0.0f, 1.0f, 0.0f},
                                    yaw);
}

Vector3 RobotRig::chestGlowNormal() const {
    return Vector3RotateByAxisAngle(Vector3{0.0f, 0.0f, 1.0f}, Vector3{0.0f, 1.0f, 0.0f},
                                    yaw);
}

Vector3 RobotRig::armGlowNormal(bool left) const {
    const float side = left ? -1.0f : 1.0f;
    return Vector3RotateByAxisAngle(Vector3{side, 0.0f, 0.0f}, Vector3{0.0f, 1.0f, 0.0f},
                                    yaw);
}
Vector3 RobotRig::armGlowWorld(bool left, bool upper) const {
    // Outer-side glow on the upper or lower arm segment.
    const ArmPose arm = armPose(left);
    const float side = left ? -1.0f : 1.0f;
    const Vector3 center =
        upper ? Vector3Scale(Vector3Add(arm.shoulder, arm.elbow), 0.5f)
              : Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f);
    const float width =
        (upper ? build_.upperArmWidth : build_.lowerArmWidth) * 0.5f + 0.04f;
    return localToWorld(Vector3{center.x + side * width, center.y, center.z});
}

float RobotRig::rayHit(const Ray& ray, float maxDist, RobotPart* partOut) const {
    float best = maxDist;
    bool hit = false;
    RobotPart hitPart = RobotPart::None;

    auto testObb = [&](const Vector3& centerLocal, const Vector3& half, float pitch,
                       RobotPart part, bool pelvisSpace, float roll = 0.0f) {
        const Vector3 centerWorld =
            pelvisSpace ? localToWorldPelvis(centerLocal) : localToWorld(centerLocal);
        const float spaceYaw = pelvisSpace ? pelvisYaw : yaw;
        const float t = geom::rayObb(ray.position, ray.direction, centerWorld, half, spaceYaw,
                                     pitch, best, roll);
        if (t >= 0.0f && t < best) {
            best = t;
            hit = true;
            hitPart = part;
        }
    };

    // Torso halves (one shared Torso section) and head. The lower half is in
    // pelvis space so it tracks the pelvis twist; the upper half carries the
    // walk-swagger roll (its center comes from localToWorld, which also bakes
    // in the sway/bob offset).
    testObb(Vector3{0.0f, build_.torsoTopY, 0.0f},
            Vector3{build_.torsoTopWidth * 0.5f, build_.torsoTopHeight * 0.5f, build_.torsoTopDepth * 0.5f}, 0.0f,
            RobotPart::Torso, false, swaggerRoll);
    testObb(Vector3{0.0f, build_.torsoBottomY, 0.0f},
            Vector3{build_.torsoWidth * 0.5f, build_.torsoBottomHeight * 0.5f, build_.torsoDepth * 0.5f}, 0.0f,
            RobotPart::Torso, true);
    testObb(Vector3{0.0f, build_.headY, 0.0f},
            Vector3{build_.headWidth * 0.5f, build_.headHeight * 0.5f, build_.headDepth * 0.5f},
            0.0f, RobotPart::Head, false, swaggerRoll);

    // Dorsal shoulder laser cannon pods on Large 4-laser Titans (routed to Torso).
    if (build_.shoulderLasers) {
        const float mountY = build_.torsoTopY + build_.torsoTopHeight * 0.72f;
        const float mountZ = build_.shoulderZ - build_.torsoTopDepth * 0.08f;
        const float len = build_.barrelLength * 3.15f;
        const Vector3 aimDir{0.0f, std::sin(armAimPitch), std::cos(armAimPitch)};
        for (const int side : {-1, 1}) {
            const Vector3 pivot{static_cast<float>(side) * (build_.shoulderX * 0.56f),
                                mountY, mountZ};
            const Vector3 center = Vector3Add(pivot, Vector3Scale(aimDir, len * 0.35f));
            testObb(center,
                    Vector3{build_.lowerArmWidth * 0.52f, build_.lowerArmWidth * 0.52f,
                            len * 0.62f},
                    -armAimPitch, RobotPart::Torso, false, swaggerRoll);
        }
    }

    // Shoulder-mounted rocket launcher pods (Player right shoulder, Large both shoulders).
    if (build_.shoulderRocketRight || build_.shoulderRocketLeft) {
        const float len = build_.barrelLength * 3.10f;
        const Vector3 aimDir{0.0f, std::sin(armAimPitch), std::cos(armAimPitch)};
        const bool mounts[2] = {build_.shoulderRocketRight, build_.shoulderRocketLeft};
        for (int idx = 0; idx < 2; ++idx) {
            if (!mounts[idx]) continue;
            const Vector3 pivot = shoulderRocketPivot(idx == 0);
            const Vector3 center = Vector3Add(pivot, Vector3Scale(aimDir, len * 0.25f));
            testObb(center,
                    Vector3{build_.lowerArmWidth * 0.48f, build_.lowerArmWidth * 0.48f,
                            len * 0.56f},
                    -armAimPitch, RobotPart::Torso, false, swaggerRoll);
        }
    }

    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        const RobotPart legPart = left ? RobotPart::LegL : RobotPart::LegR;

        // Thigh / shin / foot (pelvis space). The abduct term keeps the boxes
        // aligned with the side-step splay.
        const LegPose leg = legPose(left);
        const Vector3 thighCenter = Vector3Scale(Vector3Add(leg.hip, leg.knee), 0.5f);
        const Vector3 shinCenter = Vector3Scale(Vector3Add(leg.knee, leg.ankle), 0.5f);
        testObb(thighCenter,
                Vector3{build_.thighWidth * 0.5f, build_.thighLen * 0.5f, build_.thighWidth * 0.5f},
                leg.thighPitch, legPart, true, leg.abduct);
        testObb(shinCenter,
                Vector3{build_.shinWidth * 0.5f, build_.shinLen * 0.5f, build_.shinWidth * 0.5f},
                leg.shinPitch, legPart, true, leg.abduct);
        testObb(leg.footCenter,
                Vector3{build_.footWidth * 0.5f, build_.footHeight * 0.5f, build_.footLength * 0.5f},
                leg.footPitch, legPart, true, leg.abduct);

        // Upper arm / lower arm / weapon mount (body space). Destroyed arms
        // shattered away: they no longer block beams. They share the body
        // swagger roll.
        if (armDestroyed[left ? 0 : 1]) continue;
        const RobotPart armPart = left ? RobotPart::ArmL : RobotPart::ArmR;
        const ArmPose arm = armPose(left);
        const Vector3 upperCenter = Vector3Scale(Vector3Add(arm.shoulder, arm.elbow), 0.5f);
        const Vector3 lowerCenter = Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f);
        testObb(upperCenter,
                Vector3{build_.upperArmWidth * 0.5f, build_.upperArmWidth * 0.5f, build_.upperArmLen * 0.5f},
                arm.upperPitch, armPart, false, swaggerRoll);
        testObb(lowerCenter,
                Vector3{build_.lowerArmWidth * 0.5f, build_.lowerArmWidth * 0.5f, build_.lowerArmLen * 0.5f},
                arm.lowerPitch, armPart, false, swaggerRoll);
        testObb(arm.wrist,
                Vector3{build_.lowerArmWidth * 0.5714f, build_.lowerArmWidth * 0.4643f,
                        build_.lowerArmWidth * 0.4643f},
                arm.lowerPitch, armPart, false, swaggerRoll);
    }

    if (hit && partOut != nullptr) *partOut = hitPart;
    return hit ? best : -1.0f;
}
