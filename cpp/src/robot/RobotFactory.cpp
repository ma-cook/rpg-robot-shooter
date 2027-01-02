#include "robot/RobotFactory.hpp"

#include <array>
#include <unordered_map>

#include "math/Geom.hpp"
#include "rlgl.h"
#include "world/LightingSystem.hpp"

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

    enum class UvRegion {
        Full = 0,         // [0..1] full texture (dedicated 512x512 weapon texture)
        ChassisMain = 1,  // [0..0.5] left half of 1024x512 robot atlas (brushed titanium main armor)
        ChassisDecor = 2, // [0.5..1] right half of 1024x512 robot atlas (carbon-weave & ribbed trim)
    };

    struct ColoredPart {
        const MeshBuilder* builder = nullptr;
        Color color = WHITE;
        Vector3 offset{0.0f, 0.0f, 0.0f};
        UvRegion uvRegion = UvRegion::Full;
    };

    /**
     * Merge 1..N MeshBuilders sharing the same bone transform into a SINGLE
     * vertex-colored Mesh (cutting robot draw calls by ~3x with zero visual
     * loss; lighting.fs mode useVertexColor=2 multiplies VertexColor*colDiffuse
     * so damage flash tinting still works seamlessly).
     */
    static Mesh uploadMerged(std::initializer_list<ColoredPart> parts) {
        size_t totalVerts = 0;
        size_t totalIndices = 0;
        for (const ColoredPart& p : parts) {
            if (p.builder == nullptr) continue;
            totalVerts += p.builder->vertices.size() / 3;
            totalIndices += p.builder->indices.size();
        }
        Mesh mesh{};
        if (totalVerts == 0 || totalIndices == 0) return mesh;
        mesh.vertexCount = static_cast<int>(totalVerts);
        mesh.triangleCount = static_cast<int>(totalIndices / 3);
        mesh.vertices = static_cast<float*>(RL_MALLOC(totalVerts * 3 * sizeof(float)));
        mesh.normals = static_cast<float*>(RL_MALLOC(totalVerts * 3 * sizeof(float)));
        mesh.texcoords = static_cast<float*>(RL_MALLOC(totalVerts * 2 * sizeof(float)));
        mesh.colors = static_cast<unsigned char*>(RL_MALLOC(totalVerts * 4 * sizeof(unsigned char)));
        mesh.indices = static_cast<unsigned short*>(RL_MALLOC(totalIndices * sizeof(unsigned short)));

        size_t vOff = 0;
        size_t iOff = 0;
        for (const ColoredPart& p : parts) {
            if (p.builder == nullptr || p.builder->vertices.empty()) continue;
            const MeshBuilder& b = *p.builder;
            const size_t vc = b.vertices.size() / 3;
            for (size_t v = 0; v < vc; ++v) {
                const size_t dst = vOff + v;
                mesh.vertices[dst * 3 + 0] = b.vertices[v * 3 + 0] + p.offset.x;
                mesh.vertices[dst * 3 + 1] = b.vertices[v * 3 + 1] + p.offset.y;
                mesh.vertices[dst * 3 + 2] = b.vertices[v * 3 + 2] + p.offset.z;
                mesh.normals[dst * 3 + 0] = b.normals[v * 3 + 0];
                mesh.normals[dst * 3 + 1] = b.normals[v * 3 + 1];
                mesh.normals[dst * 3 + 2] = b.normals[v * 3 + 2];
                const float rawU = b.uvs[v * 2 + 0];
                float mappedU = rawU;
                if (p.uvRegion == UvRegion::ChassisMain) {
                    mappedU = 0.006f + rawU * 0.488f;
                } else if (p.uvRegion == UvRegion::ChassisDecor) {
                    mappedU = 0.506f + rawU * 0.488f;
                }
                mesh.texcoords[dst * 2 + 0] = mappedU;
                mesh.texcoords[dst * 2 + 1] = b.uvs[v * 2 + 1];
                mesh.colors[dst * 4 + 0] = p.color.r;
                mesh.colors[dst * 4 + 1] = p.color.g;
                mesh.colors[dst * 4 + 2] = p.color.b;
                mesh.colors[dst * 4 + 3] = 255;
            }
            for (const unsigned short idx : b.indices) {
                mesh.indices[iOff++] = static_cast<unsigned short>(vOff + idx);
            }
            vOff += vc;
        }
        UploadMesh(&mesh, false);
        return mesh;
    }

    static Mesh makeShieldShellMesh() {
        MeshBuilder b;
        constexpr int kRings = 8;
        constexpr int kSlices = 14;
        for (int r = 0; r <= kRings; ++r) {
            const float phi = PI * static_cast<float>(r) / static_cast<float>(kRings);
            const float y = std::cos(phi);
            const float sinP = std::sin(phi);
            for (int s = 0; s <= kSlices; ++s) {
                const float theta = 2.0f * PI * static_cast<float>(s) / static_cast<float>(kSlices);
                const Vector3 p{sinP * std::cos(theta), y, sinP * std::sin(theta)};
                b.pushVertex(p, p, static_cast<float>(s) / static_cast<float>(kSlices),
                             static_cast<float>(r) / static_cast<float>(kRings));
            }
        }
        const int row = kSlices + 1;
        for (int r = 0; r < kRings; ++r) {
            for (int s = 0; s < kSlices; ++s) {
                const unsigned short i0 = static_cast<unsigned short>(r * row + s);
                const unsigned short i1 = static_cast<unsigned short>(i0 + 1);
                const unsigned short i2 = static_cast<unsigned short>(i0 + row);
                const unsigned short i3 = static_cast<unsigned short>(i2 + 1);
                b.indices.push_back(i0); b.indices.push_back(i2); b.indices.push_back(i1);
                b.indices.push_back(i1); b.indices.push_back(i2); b.indices.push_back(i3);
            }
        }
        return b.upload();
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
    Mesh thigh{};
    Mesh shin{};  // includes knee hinge drum at (0, +shinLen*0.5, 0)
    Mesh foot{};
    Mesh torsoBottom{};
    Mesh torsoTop{};
    Mesh head{}, visor{};
    Mesh upperArm{};  // includes shoulder hinge drum at (0, 0, -upperArmLen*0.5)
    Mesh lowerArm{};  // includes elbow drum (-lowerArmLen*0.5) & hand (+lowerArmLen*0.5)
    Mesh gun{};
    Mesh gatlingBarrels{};
    Mesh twoHandRifle{};
    Mesh shoulderCannon{};
    Mesh shoulderLaserRifle{};
    Mesh shoulderRocketEmpty{}, shoulderRocketLoaded{};
    Mesh shoulderMissileEmpty{}, shoulderMissileLoaded{};
    Mesh artillery{};
    Mesh turretBase{};
    Mesh turretHead{}, turretOptic{};
    Mesh shieldShell{};

    explicit SharedMeshes(const RobotBuild& b) {
        const bool isLarge = b.robotClass == RobotClass::Large ||
                             b.robotClass == RobotClass::Titan;
        const bool isScout = b.robotClass == RobotClass::ScoutSR1;
        const bool isSR2 = b.robotClass == RobotClass::Standard;
        const bool isSR3 = b.robotClass == RobotClass::SmallSR3;
        const bool isStandard = isSR2 || isSR3;
        const bool isSmall = isScout || isSR2 || isSR3;
        const Color cBody = ColorHex(b.colors.body);
        const Color cAccent = ColorHex(b.colors.accent);
        const Color cDetail = b.bird ? ColorHex(0x282018) : ColorHex(0x18202c);
        // Brushed steel-titanium mechanical trim (hydraulic piston rods, axle caps,
        // vent louvers, brackets, sensor bezels) & burnished copper conduits.
        const Color cTrim = b.bird ? ColorHex(0x8a7a64)
                                   : (isSR3 ? ColorHex(0x7c867c) : ColorHex(0x7c92ac));
        const Color cCopper = ColorHex(0x9c6e42);
        // Distinct gleaming metallic weapon alloy palette (bright brushed
        // chrome-titanium receivers, anodized copper-gold rails/mags, and
        // blued-cobalt precision barrels) so weapons stand out sharply from
        // the robot's darker metallic armor and never read like grey concrete.
        const Color cWeaponBody = ColorHex(0xa8bdd4);
        const Color cWeaponAccent = ColorHex(0xe2a23c);
        const Color cWeaponBarrel = ColorHex(0x465c78);
        const Color cWeaponWarhead = ColorHex(0xe85c30);

        // Build mechanical hinge joint builder first so shin, upperArm, and
        // lowerArm can embed their co-rotating joint drums in ONE single mesh.
        MeshBuilder joint, jointTrim;
        {
            const float r = b.thighWidth * 0.44f;
            joint.addHexDrum(Vector3{0.0f, 0.0f, 0.0f}, r * 0.86f, r * 0.86f,
                             r * 1.85f, 6, 0.0f, 0.0f, PI * 0.5f);
            joint.addHexDrum(Vector3{0.0f, 0.0f, 0.0f}, r * 0.52f, r * 0.52f,
                             r * 2.26f, 6, 0.0f, 0.0f, PI * 0.5f);
            joint.addBevelBox(Vector3{0.0f, 0.0f, 0.0f},
                              Vector3{r * 1.20f, r * 1.48f, r * 1.56f}, 0.12f);
            if (isSmall) {
                // Machined bright-steel axle end-caps & central bearing collar.
                jointTrim.addHexDrum(Vector3{0.0f, 0.0f, 0.0f}, r * 0.34f, r * 0.34f,
                                     r * 2.48f, 8, 0.0f, 0.0f, PI * 0.5f);
                for (const float s : {-1.0f, 1.0f}) {
                    jointTrim.addHexDrum(Vector3{s * r * 1.02f, 0.0f, 0.0f},
                                         r * 0.64f, r * 0.56f, r * 0.18f, 8,
                                         0.0f, 0.0f, PI * 0.5f);
                }
            }
        }

        // --- Hard-Surface Mech Thigh (faceted angular armor + hydraulic frame) ---
        {
            MeshBuilder body, accent, detail, trim, copper;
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
            // Small mech class-tailored thigh armor, hydraulic chrome rods & vents:
            if (isScout) {
                // SR1 Recon: split aero thigh cowling, swept lateral sprint strakes,
                // exposed chrome sprint-damper rods & copper hydraulic servo loop.
                accent.addArmorWedge(Vector3{0.0f, hl * 0.56f, r * 1.18f},
                                     r * 0.96f, r * 0.24f, r * 0.42f, r * 0.10f,
                                     b.thighLen * 0.30f, 0.0f, -r * 0.16f, -0.24f, 0.0f, 0.0f);
                trim.addBevelBox(Vector3{0.0f, -hl * 0.32f, r * 1.16f},
                                 Vector3{r * 0.86f, b.thighLen * 0.07f, r * 0.16f}, 0.06f);
                for (const float side : {-1.0f, 1.0f}) {
                    body.addArmorWedge(
                        Vector3{side * r * 1.18f, -hl * 0.08f, -r * 0.08f},
                        r * 0.14f, r * 0.88f, r * 0.06f, r * 0.36f,
                        b.thighLen * 0.58f, side * r * 0.14f, -r * 0.22f,
                        0.28f, 0.0f, -side * 0.24f);
                    // Exposed high-tensile chrome sprint-damper rod along rear flank.
                    trim.addHexDrum(Vector3{side * r * 0.56f, -hl * 0.04f, -r * 0.96f},
                                    r * 0.12f, r * 0.11f, b.thighLen * 0.86f, 6);
                    copper.addHexDrum(Vector3{side * r * 0.82f, hl * 0.26f, -r * 0.52f},
                                      r * 0.09f, r * 0.09f, b.thighLen * 0.46f, 6,
                                      0.12f, 0.0f, 0.0f);
                }
            } else if (isSR2) {
                // SR2 Tactical: layered composite knee-link shields, recessed flank
                // heat vents, machined bolt bars, and twin chrome damper pistons.
                body.addArmorWedge(Vector3{0.0f, hl * 0.54f, r * 1.20f},
                                   r * 1.12f, r * 0.30f, r * 0.52f, r * 0.12f,
                                   b.thighLen * 0.34f, 0.0f, -r * 0.16f, -0.26f, 0.0f, 0.0f);
                accent.addBevelBox(Vector3{0.0f, -hl * 0.34f, r * 1.16f},
                                   Vector3{r * 0.98f, b.thighLen * 0.09f, r * 0.22f}, 0.08f);
                for (int lv = 0; lv < 2; ++lv) {
                    trim.addBevelBox(
                        Vector3{0.0f, hl * (0.28f - lv * 0.22f), r * 1.24f},
                        Vector3{r * 0.72f, b.thighLen * 0.045f, r * 0.12f}, 0.05f);
                }
                for (const float side : {-1.0f, 1.0f}) {
                    detail.addArmorWedge(
                        Vector3{side * r * 1.18f, -hl * 0.18f, r * 0.24f},
                        r * 0.16f, r * 0.72f, r * 0.08f, r * 0.32f,
                        b.thighLen * 0.54f, side * r * 0.10f, -r * 0.14f,
                        0.18f, 0.0f, -side * 0.24f);
                    // Side mechanical hinge rail + upper/lower retaining pins.
                    trim.addBevelBox(Vector3{side * r * 1.14f, hl * 0.24f, -r * 0.12f},
                                     Vector3{r * 0.14f, b.thighLen * 0.44f, r * 0.24f}, 0.06f);
                    trim.addHexDrum(Vector3{side * r * 0.36f, -hl * 0.10f, -r * 0.98f},
                                    r * 0.12f, r * 0.11f, b.thighLen * 0.78f, 6);
                }
                copper.addHexDrum(Vector3{0.0f, hl * 0.08f, -r * 0.94f},
                                  r * 0.11f, r * 0.11f, b.thighLen * 0.58f, 6);
            } else if (isSR3) {
                // SR3 Heavy Siege: heavy bolted reactive thigh slabs, twin armored
                // steel bumper bars, thick knee-clevis yokes & dual heavy shock cylinders!
                body.addArmorWedge(Vector3{0.0f, hl * 0.44f, r * 1.24f},
                                   r * 1.38f, r * 0.42f, r * 1.02f, r * 0.24f,
                                   b.thighLen * 0.42f, 0.0f, -r * 0.12f, -0.18f, 0.0f, 0.0f);
                accent.addArmorWedge(Vector3{0.0f, -hl * 0.26f, r * 1.22f},
                                     r * 1.30f, r * 0.36f, r * 1.16f, r * 0.32f,
                                     b.thighLen * 0.30f, 0.0f, 0.0f, 0.10f, 0.0f, 0.0f);
                // Heavy steel bumper rails framing front reactive block.
                for (const float ry : {-hl * 0.06f, hl * 0.24f}) {
                    trim.addBevelBox(Vector3{0.0f, ry, r * 1.40f},
                                     Vector3{r * 1.18f, b.thighLen * 0.055f, r * 0.16f}, 0.05f);
                }
                for (const float side : {-1.0f, 1.0f}) {
                    // Thick bolted outer bunker thigh shield + dual steel tie bars.
                    accent.addArmorWedge(
                        Vector3{side * r * 1.22f, hl * 0.04f, r * 0.08f},
                        r * 0.28f, r * 1.22f, r * 0.22f, r * 0.96f,
                        b.thighLen * 0.64f, -side * r * 0.04f, 0.0f,
                        0.0f, 0.0f, side * 0.08f);
                    trim.addBevelBox(Vector3{side * r * 1.36f, hl * 0.20f, r * 0.06f},
                                     Vector3{r * 0.12f, b.thighLen * 0.08f, r * 0.92f}, 0.05f);
                    trim.addBevelBox(Vector3{side * r * 1.36f, -hl * 0.18f, r * 0.06f},
                                     Vector3{r * 0.12f, b.thighLen * 0.08f, r * 0.84f}, 0.05f);
                    // Oversized dual-stage chrome shock rods & copper pressure lines.
                    trim.addHexDrum(Vector3{side * r * 0.44f, 0.0f, -r * 1.06f},
                                    r * 0.16f, r * 0.15f, b.thighLen * 0.86f, 6);
                    copper.addHexDrum(Vector3{side * r * 0.78f, -hl * 0.05f, -r * 0.78f},
                                      r * 0.10f, r * 0.10f, b.thighLen * 0.68f, 6);
                }
            }
            // Exposed dual rear hexagonal hydraulic pistons.
            for (const float side : {-1.0f, 1.0f}) {
                detail.addHexDrum(Vector3{side * r * 0.36f, 0.0f, -r * 0.82f},
                                  r * 0.18f, r * 0.16f, b.thighLen * 0.82f, 6);
            }
            thigh = MeshBuilder::uploadMerged({
                {&body, cBody, {}, MeshBuilder::UvRegion::ChassisMain},
                {&accent, cAccent, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&detail, cDetail, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&trim, cTrim, {}, MeshBuilder::UvRegion::ChassisMain},
                {&copper, cCopper, {}, MeshBuilder::UvRegion::ChassisDecor},
            });
        }

        // --- Hard-Surface Mech Shin (flared armored greave + sharp knee blade) ---
        {
            MeshBuilder body, accent, detail, trim, copper;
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
            // Small mech class-tailored knee assemblies, greave vents & calf thrusters:
            if (isScout) {
                // SR1 Recon: razor swept knee crest, rear sprint vernier jet pod
                // with bright nozzle collar, sleek ankle aero winglets & Achilles rods.
                accent.addArmorWedge(Vector3{0.0f, hl * 1.02f, r * 1.26f},
                                     r * 0.72f, r * 0.24f, r * 0.26f, r * 0.10f,
                                     b.shinLen * 0.34f, 0.0f, r * 0.24f, -0.34f, 0.0f, 0.0f);
                // Rear sprint micro-thruster nozzle + machined collar beneath calf shroud.
                detail.addHexDrum(Vector3{0.0f, -hl * 0.14f, -r * 1.28f},
                                  r * 0.40f, r * 0.26f, b.shinLen * 0.28f, 6,
                                  0.38f, 0.0f, 0.0f);
                trim.addHexDrum(Vector3{0.0f, -hl * 0.24f, -r * 1.34f},
                                r * 0.44f, r * 0.40f, b.shinLen * 0.07f, 6,
                                0.38f, 0.0f, 0.0f);
                for (const float side : {-1.0f, 1.0f}) {
                    accent.addArmorWedge(
                        Vector3{side * r * 1.16f, -hl * 0.38f, -r * 0.12f},
                        r * 0.18f, r * 0.88f, r * 0.06f, r * 0.34f,
                        b.shinLen * 0.44f, side * r * 0.18f, -r * 0.26f,
                        0.32f, 0.0f, -side * 0.30f);
                    // Exposed Achilles chrome sprint-damper rods + knee side bolts.
                    trim.addHexDrum(Vector3{side * r * 0.46f, -hl * 0.48f, -r * 0.88f},
                                    r * 0.12f, r * 0.10f, b.shinLen * 0.48f, 6,
                                    -0.14f, 0.0f, 0.0f);
                    trim.addHexDrum(Vector3{side * r * 0.96f, hl * 0.82f, r * 0.62f},
                                    r * 0.20f, r * 0.18f, r * 0.16f, 6,
                                    0.0f, 0.0f, PI * 0.5f);
                }
            } else if (isSR2) {
                // SR2 Tactical: layered knee armor crest, recessed shin louver slats,
                // calf deflector blades, chrome Achilles dampers & armored ankle cuff.
                accent.addArmorWedge(Vector3{0.0f, hl * 0.96f, r * 1.24f},
                                     r * 0.96f, r * 0.24f, r * 0.56f, r * 0.12f,
                                     b.shinLen * 0.26f, 0.0f, r * 0.14f, -0.22f, 0.0f, 0.0f);
                for (int sl = 0; sl < 2; ++sl) {
                    trim.addBevelBox(
                        Vector3{0.0f, -hl * (0.28f + sl * 0.18f), r * 1.26f},
                        Vector3{r * 0.86f, b.shinLen * 0.045f, r * 0.12f}, 0.05f,
                        0.14f, 0.0f, 0.0f);
                }
                trim.addBevelBox(Vector3{0.0f, -hl * 0.82f, r * 0.72f},
                                 Vector3{r * 1.32f, b.shinLen * 0.10f, r * 0.36f}, 0.06f);
                for (const float side : {-1.0f, 1.0f}) {
                    body.addArmorWedge(
                        Vector3{side * r * 1.18f, -hl * 0.26f, -r * 0.08f},
                        r * 0.24f, r * 0.92f, r * 0.08f, r * 0.46f,
                        b.shinLen * 0.48f, side * r * 0.16f, -r * 0.20f,
                        0.26f, 0.0f, -side * 0.28f);
                    detail.addArmorWedge(
                        Vector3{side * r * 0.88f, hl * 0.64f, r * 0.72f},
                        r * 0.20f, r * 0.48f, r * 0.08f, r * 0.20f,
                        b.shinLen * 0.30f, side * r * 0.08f, r * 0.14f,
                        -0.28f, side * 0.16f, -side * 0.20f);
                    // Side knee pivot bolt cap + exposed lower rear chrome damper piston.
                    trim.addHexDrum(Vector3{side * r * 1.04f, hl * 0.74f, r * 0.56f},
                                    r * 0.22f, r * 0.20f, r * 0.16f, 6,
                                    0.0f, 0.0f, PI * 0.5f);
                    trim.addHexDrum(Vector3{side * r * 0.48f, -hl * 0.42f, -r * 0.86f},
                                    r * 0.13f, r * 0.11f, b.shinLen * 0.52f, 6,
                                    -0.12f, 0.0f, 0.0f);
                }
                copper.addBevelBox(Vector3{0.0f, hl * 0.14f, -r * 1.32f},
                                   Vector3{r * 0.62f, b.shinLen * 0.22f, r * 0.12f}, 0.06f);
            } else if (isSR3) {
                // SR3 Heavy Siege: bunker pile-driver greave, oversized bolted knee
                // ram shield, vertical steel bumper ribs, heavy calf vent pod & blast cuff!
                body.addArmorWedge(Vector3{0.0f, hl * 0.90f, r * 1.24f},
                                   r * 1.66f, r * 0.54f, r * 1.26f, r * 0.34f,
                                   b.shinLen * 0.44f, 0.0f, r * 0.16f, -0.14f, 0.0f, 0.0f);
                accent.addBevelBox(Vector3{0.0f, hl * 0.88f, r * 1.48f},
                                   Vector3{r * 1.08f, b.shinLen * 0.20f, r * 0.18f}, 0.08f,
                                   -0.14f, 0.0f, 0.0f);
                // Twin vertical steel shin bumper ribs + armored lower ankle blast collar.
                for (const float side : {-1.0f, 1.0f}) {
                    trim.addBevelBox(Vector3{side * r * 0.46f, -hl * 0.36f, r * 1.30f},
                                     Vector3{r * 0.16f, b.shinLen * 0.42f, r * 0.18f}, 0.05f,
                                     0.14f, 0.0f, 0.0f);
                    // Heavy outer bolted calf reactive shields + side steel bumper rails.
                    accent.addArmorWedge(
                        Vector3{side * r * 1.26f, -hl * 0.16f, 0.0f},
                        r * 0.32f, r * 1.28f, r * 0.24f, r * 1.02f,
                        b.shinLen * 0.62f, side * r * 0.06f, 0.0f,
                        0.0f, 0.0f, -side * 0.14f);
                    trim.addBevelBox(Vector3{side * r * 1.44f, -hl * 0.24f, 0.0f},
                                     Vector3{r * 0.12f, b.shinLen * 0.09f, r * 1.04f}, 0.05f);
                    trim.addHexDrum(Vector3{side * r * 1.12f, hl * 0.78f, r * 0.54f},
                                    r * 0.26f, r * 0.22f, r * 0.20f, 6,
                                    0.0f, 0.0f, PI * 0.5f);
                    // Massive dual rear hydraulic shock pistons + copper coolant manifold.
                    trim.addHexDrum(Vector3{side * r * 0.52f, -hl * 0.36f, -r * 0.96f},
                                    r * 0.16f, r * 0.14f, b.shinLen * 0.58f, 6,
                                    -0.10f, 0.0f, 0.0f);
                    copper.addHexDrum(Vector3{side * r * 0.84f, hl * 0.10f, -r * 0.82f},
                                      r * 0.10f, r * 0.10f, b.shinLen * 0.48f, 6);
                }
                // Heavy armored ankle collar + recessed rear calf vent grilles.
                detail.addBevelBox(Vector3{0.0f, -hl * 0.84f, r * 0.36f},
                                   Vector3{r * 2.08f, b.shinLen * 0.18f, r * 1.72f}, 0.08f);
                for (int lv = -1; lv <= 1; ++lv) {
                    trim.addBevelBox(
                        Vector3{0.0f, hl * (0.14f + lv * 0.14f), -r * 1.38f},
                        Vector3{r * 0.82f, b.shinLen * 0.045f, r * 0.14f}, 0.05f);
                }
            }
            // Exposed rear calf thruster / hydraulic shock housing.
            detail.addArmorWedge(Vector3{0.0f, hl * 0.12f, -r * 1.02f},
                                 r * 0.95f, r * 0.42f, r * 1.18f, r * 0.56f,
                                 b.shinLen * 0.56f, 0.0f, -r * 0.14f, 0.14f, 0.0f, 0.0f);
            for (const float side : {-1.0f, 1.0f}) {
                detail.addHexDrum(Vector3{side * r * 0.48f, hl * 0.32f, -r * 0.72f},
                                  r * 0.16f, r * 0.14f, b.shinLen * 0.62f, 6);
            }
            shin = MeshBuilder::uploadMerged({
                {&body, cBody, {}, MeshBuilder::UvRegion::ChassisMain},
                {&accent, cAccent, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&detail, cDetail, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&trim, cTrim, {}, MeshBuilder::UvRegion::ChassisMain},
                {&copper, cCopper, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&joint, cAccent, Vector3{0.0f, b.shinLen * 0.5f, 0.0f},
                 MeshBuilder::UvRegion::ChassisDecor},
                {&jointTrim, cTrim, Vector3{0.0f, b.shinLen * 0.5f, 0.0f},
                 MeshBuilder::UvRegion::ChassisMain},
            });
        }

        // --- Heavy Twin-Toe Clawed Mech Foot (two front claws + rear spur) ---
        {
            MeshBuilder body, accent, detail, trim;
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
                if (isSmall) {
                    // Articulated toe knuckle hinge bar + armored upper toe carapace plate.
                    body.addArmorWedge(
                        Vector3{side * hw * 0.54f, hh * 0.14f, hl * 0.18f},
                        hw * 0.62f, hl * 0.68f, hw * 0.42f, hl * 0.42f,
                        b.footHeight * 0.34f, side * hw * 0.04f, -hl * 0.12f);
                    trim.addHexDrum(
                        Vector3{side * hw * 0.54f, hh * 0.04f, hl * 0.52f},
                        hh * 0.24f, hh * 0.24f, hw * 0.70f, 6,
                        0.0f, 0.0f, PI * 0.5f);
                }
            }
            if (isSmall) {
                // Machined steel ankle axle end-caps + angled dorsal ankle brace strut.
                trim.addHexDrum(Vector3{0.0f, hh * 0.58f, -b.footForward},
                                hw * 0.22f, hw * 0.22f, b.footWidth * 1.12f, 8,
                                0.0f, 0.0f, PI * 0.5f);
                trim.addArmorWedge(Vector3{0.0f, hh * 0.46f, -b.footForward * 0.22f},
                                   hw * 0.66f, hl * 0.42f, hw * 0.42f, hl * 0.24f,
                                   b.footHeight * 0.38f, 0.0f, hl * 0.12f, 0.24f, 0.0f, 0.0f);
                // Rear heel hydraulic brake piston connecting ankle block to heel spur.
                trim.addHexDrum(Vector3{0.0f, hh * 0.16f, -hl * 0.64f},
                                hw * 0.14f, hw * 0.12f, hl * 0.54f, 6,
                                0.85f, 0.0f, 0.0f);
            }
            // Large Siege Titan & SR3 Heavy Siege: central armored toe ram + lateral ankle stabilizers.
            if (isLarge || isSR3) {
                detail.addArmorWedge(
                    Vector3{0.0f, -hh * 0.10f, hl * 0.42f},
                    hw * 0.44f, hl * 1.38f, hw * 0.30f, hl * 0.86f,
                    b.footHeight * 0.84f, 0.0f, -hl * 0.22f);
                if (isSR3) {
                    trim.addBevelBox(Vector3{0.0f, hh * 0.34f, hl * 0.36f},
                                     Vector3{hw * 0.34f, b.footHeight * 0.14f, hl * 0.62f}, 0.06f);
                }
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
            foot = MeshBuilder::uploadMerged({
                {&body, cBody, {}, MeshBuilder::UvRegion::ChassisMain},
                {&accent, cAccent, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&detail, cDetail, {}, MeshBuilder::UvRegion::ChassisMain},
                {&trim, cTrim, {}, MeshBuilder::UvRegion::ChassisMain},
            });
        }

        // --- Angular Mech Pelvis (armored waist + canted hip skirts + pistons) ---
        {
            MeshBuilder body, accent, detail, trim, copper;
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
                if (isSmall) {
                    // Bright chrome waist actuator inner rod + rear copper flex-conduit!
                    trim.addHexDrum(Vector3{side * hw * 0.56f, hh * 0.54f, hd * 0.56f},
                                    hw * 0.065f, hw * 0.065f, b.torsoBottomHeight * 0.72f, 6,
                                    0.0f, 0.0f, -side * 0.18f);
                    copper.addHexDrum(Vector3{side * hw * 0.48f, hh * 0.44f, -hd * 0.56f},
                                      hw * 0.08f, hw * 0.08f, b.torsoBottomHeight * 0.62f, 6,
                                      0.0f, 0.0f, side * 0.16f);
                }
                if (isScout) {
                    // SR1 Recon: sleek swept front-hip aero tassets + trim edge strip.
                    accent.addArmorWedge(
                        Vector3{side * hw * 0.84f, -hh * 0.34f, hd * 0.70f},
                        hw * 0.48f, hd * 0.18f, hw * 0.22f, hd * 0.08f,
                        b.torsoBottomHeight * 0.76f, side * hw * 0.12f, hd * 0.12f,
                        -0.30f, side * 0.28f, -side * 0.20f);
                } else if (isSR2) {
                    // SR2 Tactical: front-hip armored tasset blades + side utility canisters!
                    body.addArmorWedge(
                        Vector3{side * hw * 0.86f, -hh * 0.36f, hd * 0.72f},
                        hw * 0.56f, hd * 0.24f, hw * 0.30f, hd * 0.10f,
                        b.torsoBottomHeight * 0.82f, side * hw * 0.12f, hd * 0.14f,
                        -0.28f, side * 0.26f, -side * 0.18f);
                    // Side belt tactical utility pouch & chrome clasp.
                    detail.addBevelBox(Vector3{side * hw * 1.16f, -hh * 0.16f, -hd * 0.10f},
                                       Vector3{hw * 0.24f, b.torsoBottomHeight * 0.44f, hd * 0.76f}, 0.08f);
                    trim.addBevelBox(Vector3{side * hw * 1.28f, -hh * 0.10f, -hd * 0.10f},
                                     Vector3{hw * 0.08f, b.torsoBottomHeight * 0.10f, hd * 0.52f}, 0.05f);
                } else if (isSR3) {
                    // SR3 Heavy Siege: double-plated hip bunker skirts + cylindrical side
                    // missile/ammo canisters + heavy outer steel bumper strips!
                    body.addArmorWedge(
                        Vector3{side * hw * 0.88f, -hh * 0.32f, hd * 0.76f},
                        hw * 0.68f, hd * 0.34f, hw * 0.48f, hd * 0.22f,
                        b.torsoBottomHeight * 0.86f, side * hw * 0.08f, hd * 0.12f,
                        -0.18f, side * 0.18f, -side * 0.12f);
                    accent.addArmorWedge(
                        Vector3{side * hw * 1.18f, -hh * 0.20f, 0.0f},
                        hw * 0.24f, hd * 1.32f, hw * 0.18f, hd * 1.06f,
                        b.torsoBottomHeight * 0.74f, -side * hw * 0.08f, 0.0f,
                        0.0f, 0.0f, side * 0.18f);
                    // Heavy side belt cylindrical ammo/capacitor drum + bright clamp rings.
                    detail.addHexDrum(Vector3{side * hw * 1.26f, -hh * 0.14f, -hd * 0.18f},
                                      hd * 0.28f, hd * 0.28f, hd * 0.92f, 8,
                                      PI * 0.5f, 0.0f, 0.0f);
                    trim.addHexDrum(Vector3{side * hw * 1.26f, -hh * 0.14f, -hd * 0.18f},
                                    hd * 0.32f, hd * 0.32f, hd * 0.18f, 8,
                                    PI * 0.5f, 0.0f, 0.0f);
                }
            }
            if (isSmall) {
                // Stepped segmented abdominal waist armor plates + codpiece ridge trim.
                for (int ab = 0; ab < 2; ++ab) {
                    const float ay = hh * (0.28f + ab * 0.36f);
                    accent.addArmorWedge(Vector3{0.0f, ay, hd * 0.74f},
                                         hw * (0.72f - ab * 0.08f), hd * 0.20f,
                                         hw * (0.84f - ab * 0.08f), hd * 0.24f,
                                         b.torsoBottomHeight * 0.24f, 0.0f, hd * 0.04f);
                }
                trim.addBevelBox(Vector3{0.0f, -hh * 0.28f, hd * 1.08f},
                                 Vector3{hw * 0.22f, b.torsoBottomHeight * 0.56f, hd * 0.14f}, 0.06f);
                // Rear waist thruster/stabilizer tail deck + machined bar.
                detail.addArmorWedge(Vector3{0.0f, -hh * 0.18f, -hd * 1.08f},
                                     hw * (isSR3 ? 1.08f : 0.78f), hd * 0.36f,
                                     hw * (isSR3 ? 0.68f : 0.34f), hd * 0.16f,
                                     b.torsoBottomHeight * 0.78f, 0.0f, -hd * 0.26f,
                                     0.34f, 0.0f, 0.0f);
                trim.addBevelBox(Vector3{0.0f, -hh * 0.04f, -hd * 1.18f},
                                 Vector3{hw * 0.62f, b.torsoBottomHeight * 0.12f, hd * 0.16f}, 0.06f);
            }
            torsoBottom = MeshBuilder::uploadMerged({
                {&body, cBody, {}, MeshBuilder::UvRegion::ChassisMain},
                {&accent, cAccent, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&detail, cDetail, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&trim, cTrim, {}, MeshBuilder::UvRegion::ChassisMain},
                {&copper, cCopper, {}, MeshBuilder::UvRegion::ChassisDecor},
            });
        }

        // --- Angular Combat Mech Chassis (sloped glacis prow + shield pauldrons + collar) ---
        {
            MeshBuilder body, accent, detail, trim, copper;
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
                if (isSmall) {
                    trim.addBevelBox(
                        Vector3{0.0f, b.torsoTopHeight * (-0.02f + v * 0.08f), hd * 1.44f},
                        Vector3{hw * 0.56f, b.torsoTopHeight * 0.022f, hd * 0.06f}, 0.04f);
                }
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
            if (isScout) {
                // SR1 Recon: slim, low-drag swept-back aerodynamic shoulder shrouds
                // with layered winglet strakes, recessed micro-intake vents & bolt hubs.
                for (const float side : {-1.0f, 1.0f}) {
                    body.addArmorWedge(
                        Vector3{side * (b.shoulderX * 0.96f), padY + b.torsoTopHeight * 0.04f,
                                b.shoulderZ - hd * 0.06f},
                        b.shoulderX * 0.56f, b.shoulderX * 0.92f,
                        b.shoulderX * 0.30f, b.shoulderX * 0.52f,
                        b.torsoTopHeight * 0.22f, side * b.shoulderX * 0.08f, -hd * 0.14f,
                        -0.18f, 0.0f, -side * 0.36f);
                    accent.addArmorWedge(
                        Vector3{side * (b.shoulderX * 1.18f), padY + b.torsoTopHeight * 0.18f,
                                b.shoulderZ - hd * 0.24f},
                        b.shoulderX * 0.14f, b.shoulderX * 0.84f,
                        b.shoulderX * 0.05f, b.shoulderX * 0.34f,
                        b.torsoTopHeight * 0.38f, side * b.shoulderX * 0.18f, -hd * 0.24f,
                        -0.42f, -side * 0.12f, -side * 0.52f);
                    // Forward aero intake slit + machined pivot stud on shoulder cuff.
                    detail.addBevelBox(
                        Vector3{side * (b.shoulderX * 0.94f), padY + b.torsoTopHeight * 0.02f,
                                b.shoulderZ + b.shoulderX * 0.42f},
                        Vector3{b.shoulderX * 0.28f, b.torsoTopHeight * 0.12f, b.shoulderX * 0.14f}, 0.05f);
                    trim.addHexDrum(
                        Vector3{side * (b.shoulderX * 1.14f), padY - b.torsoTopHeight * 0.06f,
                                b.shoulderZ},
                        b.shoulderX * 0.14f, b.shoulderX * 0.12f, b.shoulderX * 0.18f, 6,
                        0.0f, 0.0f, PI * 0.5f);
                }
            } else {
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
                    // Front & rear shoulder vent intake housings + machined louver trim.
                    detail.addBevelBox(
                        Vector3{side * (b.shoulderX * 1.00f), padY - b.torsoTopHeight * 0.02f,
                                b.shoulderZ + b.shoulderX * 0.48f},
                        Vector3{b.shoulderX * 0.44f, b.torsoTopHeight * 0.16f, b.shoulderX * 0.12f},
                        0.06f);
                    if (isSmall) {
                        trim.addBevelBox(
                            Vector3{side * (b.shoulderX * 1.00f), padY - b.torsoTopHeight * 0.02f,
                                    b.shoulderZ + b.shoulderX * 0.54f},
                            Vector3{b.shoulderX * 0.38f, b.torsoTopHeight * 0.045f, b.shoulderX * 0.06f},
                            0.04f);
                        detail.addBevelBox(
                            Vector3{side * (b.shoulderX * 1.00f), padY - b.torsoTopHeight * 0.04f,
                                    b.shoulderZ - b.shoulderX * 0.46f},
                            Vector3{b.shoulderX * 0.40f, b.torsoTopHeight * 0.15f, b.shoulderX * 0.12f},
                            0.06f);
                        // Outer shoulder shield reinforcement ribs & pivot hinge bosses.
                        for (const float rz : {-0.24f, 0.24f}) {
                            trim.addBevelBox(
                                Vector3{side * (b.shoulderX * 1.50f), padY - b.torsoTopHeight * 0.22f,
                                        b.shoulderZ + b.shoulderX * rz},
                                Vector3{b.shoulderX * 0.07f, b.torsoTopHeight * 0.42f, b.shoulderX * 0.08f},
                                0.04f, 0.0f, 0.0f, side * 0.16f);
                        }
                    }
                    if (isSR3) {
                        // SR3 Heavy Siege fortress shoulder reactive slab + steel bumper bar
                        // + reinforced dorsal missile-pylon gusset cradle!
                        accent.addArmorWedge(
                            Vector3{side * (b.shoulderX * 1.54f), padY - b.torsoTopHeight * 0.18f,
                                    b.shoulderZ},
                            b.shoulderX * 0.14f, b.shoulderX * 0.76f,
                            b.shoulderX * 0.18f, b.shoulderX * 0.88f,
                            b.torsoTopHeight * 0.42f, -side * b.shoulderX * 0.05f, 0.0f,
                            0.0f, 0.0f, side * 0.16f);
                        trim.addBevelBox(
                            Vector3{side * (b.shoulderX * 1.62f), padY - b.torsoTopHeight * 0.16f,
                                    b.shoulderZ},
                            Vector3{b.shoulderX * 0.08f, b.torsoTopHeight * 0.08f, b.shoulderX * 0.84f},
                            0.05f, 0.0f, 0.0f, side * 0.16f);
                        // Heavy bolted top reactive armor plate on shoulder deck.
                        body.addBevelBox(
                            Vector3{side * (b.shoulderX * 1.06f), padY + b.torsoTopHeight * 0.18f,
                                    b.shoulderZ + b.shoulderX * 0.06f},
                            Vector3{b.shoulderX * 0.74f, b.torsoTopHeight * 0.14f, b.shoulderX * 0.82f},
                            0.08f, 0.0f, 0.0f, -side * 0.24f);
                    }
                }
            }

            // Heavy angular reactor backpack + twin faceted vernier thruster pods + stabilizer fins.
            const float packZ = -hd * 1.12f;
            body.addArmorWedge(Vector3{0.0f, b.torsoTopHeight * 0.04f, packZ},
                               hw * (isSR3 ? 1.38f : 1.18f), hd * (isSR3 ? 0.96f : 0.78f),
                               hw * (isSR3 ? 1.12f : 0.92f), hd * (isSR3 ? 0.74f : 0.58f),
                               b.torsoTopHeight * (isSR3 ? 0.94f : 0.84f), 0.0f, hd * 0.10f);
            for (const float side : {-1.0f, 1.0f}) {
                // Angled hexagonal jumpjet thruster nozzles (oversized vector pods on SR1).
                const float nozScale = isScout ? 1.32f : (isSR3 ? 1.18f : 1.0f);
                const float nozX = side * hw * (isSR3 ? 0.48f : 0.42f);
                const float nozY = -b.torsoTopHeight * 0.28f;
                const float nozZ = packZ - hd * (isSR3 ? 0.34f : 0.28f);
                const float nozPitch = isScout ? 0.42f : 0.30f;
                detail.addHexDrum(
                    Vector3{nozX, nozY, nozZ},
                    hw * 0.20f * nozScale, hw * 0.14f * nozScale,
                    b.torsoTopHeight * 0.36f * nozScale, 6,
                    nozPitch, 0.0f, 0.0f);
                if (isSmall) {
                    // Bright machined steel thruster bell collar + outer shroud flap!
                    trim.addHexDrum(
                        Vector3{nozX, nozY - b.torsoTopHeight * 0.13f * nozScale,
                                nozZ - hd * 0.10f * nozScale},
                        hw * 0.23f * nozScale, hw * 0.21f * nozScale,
                        b.torsoTopHeight * 0.07f * nozScale, 8,
                        nozPitch, 0.0f, 0.0f);
                }
                // Sharp swept angular dorsal stabilizer fins rising from the pack.
                accent.addArmorWedge(
                    Vector3{side * hw * (isScout ? 0.78f : (isSR3 ? 0.68f : 0.56f)),
                            b.torsoTopHeight * (isScout ? 0.56f : (isSR3 ? 0.38f : 0.46f)),
                            packZ - hd * (isScout ? 0.36f : 0.18f)},
                    hw * (isSR3 ? 0.18f : 0.12f), hd * (isScout ? 0.78f : 0.44f),
                    hw * (isSR3 ? 0.10f : 0.05f), hd * (isScout ? 0.32f : 0.22f),
                    b.torsoTopHeight * (isScout ? 0.98f : (isSR3 ? 0.42f : 0.52f)),
                    side * hw * (isScout ? 0.38f : 0.14f), -hd * (isScout ? 0.48f : 0.24f),
                    isScout ? -0.54f : -0.36f, 0.0f, -side * (isScout ? 0.44f : 0.22f));
            }
            if (isSmall) {
                // Detailed central rear fusion reactor heat-exhaust drum + radiator grille
                // (dramatically upgrades the rear third-person view on SR1, SR2, and SR3!).
                const float coreZ = packZ - hd * (isSR3 ? 0.48f : 0.38f);
                detail.addHexDrum(Vector3{0.0f, b.torsoTopHeight * 0.06f, coreZ},
                                  hw * 0.28f, hw * 0.24f, hd * 0.24f, 8,
                                  PI * 0.5f, 0.0f, 0.0f);
                trim.addHexDrum(Vector3{0.0f, b.torsoTopHeight * 0.06f, coreZ - hd * 0.08f},
                                hw * 0.32f, hw * 0.30f, hd * 0.08f, 8,
                                PI * 0.5f, 0.0f, 0.0f);
                copper.addHexDrum(Vector3{0.0f, b.torsoTopHeight * 0.06f, coreZ - hd * 0.11f},
                                  hw * 0.18f, hw * 0.16f, hd * 0.08f, 8,
                                  PI * 0.5f, 0.0f, 0.0f);
                for (int rl = 0; rl < 3; ++rl) {
                    trim.addBevelBox(
                        Vector3{0.0f, b.torsoTopHeight * (0.28f + rl * 0.085f), coreZ + hd * 0.02f},
                        Vector3{hw * 0.64f, b.torsoTopHeight * 0.036f, hd * 0.12f}, 0.05f);
                }
                // Upper chest tactical lifting shackles / headlight housing bezels flanking glacis.
                for (const float side : {-1.0f, 1.0f}) {
                    detail.addBevelBox(
                        Vector3{side * hw * 0.62f, b.torsoTopHeight * 0.22f, hd * 1.18f},
                        Vector3{hw * 0.26f, b.torsoTopHeight * 0.14f, hd * 0.18f}, 0.06f,
                        0.0f, side * 0.24f, 0.0f);
                    trim.addBevelBox(
                        Vector3{side * hw * 0.62f, b.torsoTopHeight * 0.22f, hd * 1.24f},
                        Vector3{hw * 0.18f, b.torsoTopHeight * 0.06f, hd * 0.08f}, 0.04f,
                        0.0f, side * 0.24f, 0.0f);
                    // Side rib hydraulic shock piston + copper coolant conduit connecting waist to chest.
                    trim.addHexDrum(
                        Vector3{side * hw * 0.78f, -b.torsoTopHeight * 0.26f, hd * 0.22f},
                        hw * 0.065f, hw * 0.06f, b.torsoTopHeight * 0.44f, 6,
                        0.0f, 0.0f, side * 0.24f);
                    copper.addHexDrum(
                        Vector3{side * hw * 0.72f, -b.torsoTopHeight * 0.22f, -hd * 0.36f},
                        hw * 0.07f, hw * 0.07f, b.torsoTopHeight * 0.48f, 6,
                        0.0f, 0.0f, -side * 0.18f);
                }
            }
            if (isScout) {
                // SR1 sleek pointed sternum aero keel + twin lower vernier wing-spurs + spine mast.
                accent.addArmorWedge(Vector3{0.0f, -b.torsoTopHeight * 0.20f, hd * 1.24f},
                                     hw * 0.48f, hd * 0.32f, hw * 0.14f, hd * 0.10f,
                                     b.torsoTopHeight * 0.54f, 0.0f, hd * 0.18f,
                                     -0.18f, 0.0f, 0.0f);
                trim.addBevelBox(Vector3{0.0f, -b.torsoTopHeight * 0.18f, hd * 1.38f},
                                 Vector3{hw * 0.12f, b.torsoTopHeight * 0.36f, hd * 0.10f}, 0.05f,
                                 -0.18f, 0.0f, 0.0f);
                for (const float side : {-1.0f, 1.0f}) {
                    body.addArmorWedge(
                        Vector3{side * hw * 0.82f, -b.torsoTopHeight * 0.14f, packZ - hd * 0.24f},
                        hw * 0.14f, hd * 0.62f, hw * 0.05f, hd * 0.26f,
                        b.torsoTopHeight * 0.58f, side * hw * 0.28f, -hd * 0.32f,
                        0.42f, -side * 0.18f, -side * 0.42f);
                    // Leading-edge steel trim strip along SR1's signature swept booster wings.
                    trim.addArmorWedge(
                        Vector3{side * hw * 0.82f, b.torsoTopHeight * 0.60f, packZ - hd * 0.26f},
                        hw * 0.06f, hd * 0.18f, hw * 0.04f, hd * 0.10f,
                        b.torsoTopHeight * 0.86f, side * hw * 0.34f, -hd * 0.40f,
                        -0.54f, 0.0f, -side * 0.44f);
                }
            }

            // SR2 & SR3 small mech tactical/siege hull detailing:
            if (isStandard) {
                for (const float side : {-1.0f, 1.0f}) {
                    // Slanted chevron chest armor wings sweeping off the glacis prow.
                    body.addArmorWedge(
                        Vector3{side * hw * 0.86f, b.torsoTopHeight * 0.10f, hd * 1.12f},
                        hw * 0.62f, hd * 0.34f, hw * 0.26f, hd * 0.12f,
                        b.torsoTopHeight * 0.46f, side * hw * 0.18f, -hd * 0.10f,
                        -0.24f, side * 0.36f, -side * 0.22f);
                    // Razor-sharp swept outer shoulder aero-blade extending past pauldron (SR2)
                    // or heavy armored shoulder siege block (SR3).
                    if (isSR2) {
                        accent.addArmorWedge(
                            Vector3{side * (b.shoulderX * 1.48f), padY + b.torsoTopHeight * 0.14f,
                                    b.shoulderZ - hd * 0.06f},
                            b.shoulderX * 0.24f, b.shoulderX * 0.96f,
                            b.shoulderX * 0.08f, b.shoulderX * 0.42f,
                            b.torsoTopHeight * 0.34f, side * b.shoulderX * 0.26f, -hd * 0.18f,
                            -0.22f, side * 0.14f, -side * 0.48f);
                        // Side backpack cylindrical power-cell canisters + steel end caps.
                        detail.addHexDrum(
                            Vector3{side * hw * 0.66f, b.torsoTopHeight * 0.04f, packZ - hd * 0.04f},
                            hw * 0.16f, hw * 0.16f, b.torsoTopHeight * 0.60f, 8);
                        trim.addHexDrum(
                            Vector3{side * hw * 0.66f, b.torsoTopHeight * 0.34f, packZ - hd * 0.04f},
                            hw * 0.18f, hw * 0.14f, b.torsoTopHeight * 0.10f, 8);
                    }
                    // Slanted oblique lower-rib armored intake strakes.
                    detail.addArmorWedge(
                        Vector3{side * hw * 0.96f, -b.torsoTopHeight * 0.24f, hd * 0.46f},
                        hw * 0.18f, hd * 0.72f, hw * 0.08f, hd * 0.40f,
                        b.torsoTopHeight * 0.42f, -side * hw * 0.10f, 0.0f,
                        0.16f, side * 0.24f, side * 0.22f);
                    // Swept angular thruster shroud blades flanking the reactor pack.
                    body.addArmorWedge(
                        Vector3{side * hw * 0.78f, -b.torsoTopHeight * 0.04f, packZ - hd * 0.14f},
                        hw * 0.18f, hd * 0.56f, hw * 0.08f, hd * 0.26f,
                        b.torsoTopHeight * 0.68f, side * hw * 0.16f, -hd * 0.22f,
                        -0.28f, -side * 0.18f, -side * 0.24f);
                }
                // Sharp lower sternum chin prow + machined steel reinforcement edge.
                detail.addArmorWedge(Vector3{0.0f, -b.torsoTopHeight * 0.32f, hd * 1.18f},
                                     hw * 0.66f, hd * 0.26f, hw * 0.28f, hd * 0.10f,
                                     b.torsoTopHeight * 0.26f, 0.0f, hd * 0.14f,
                                     0.24f, 0.0f, 0.0f);
                // SR3-exclusive Heavy Siege Dreadnought torso upgrades:
                // 4 bolted ERA chest reactive armor bricks, heavy sternum ram bumper,
                // twin upper exhaust heat stacks, quad outer rear thrusters, & ammo crates!
                if (isSR3) {
                    for (const float side : {-1.0f, 1.0f}) {
                        // Layered upper & lower reactive armor bricks on chest flanks.
                        body.addBevelBox(
                            Vector3{side * hw * 0.56f, b.torsoTopHeight * 0.02f, hd * 1.32f},
                            Vector3{hw * 0.44f, b.torsoTopHeight * 0.24f, hd * 0.24f}, 0.08f,
                            -0.14f, side * 0.18f, 0.0f);
                        trim.addBevelBox(
                            Vector3{side * hw * 0.56f, b.torsoTopHeight * 0.02f, hd * 1.44f},
                            Vector3{hw * 0.32f, b.torsoTopHeight * 0.045f, hd * 0.06f}, 0.04f,
                            -0.14f, side * 0.18f, 0.0f);
                        // Twin vertical armored reactor exhaust stacks rising behind shoulders.
                        detail.addHexDrum(
                            Vector3{side * hw * 0.36f, b.torsoTopHeight * 0.58f, packZ - hd * 0.08f},
                            hw * 0.16f, hw * 0.13f, b.torsoTopHeight * 0.46f, 6,
                            -0.22f, 0.0f, 0.0f);
                        trim.addHexDrum(
                            Vector3{side * hw * 0.36f, b.torsoTopHeight * 0.80f, packZ - hd * 0.14f},
                            hw * 0.18f, hw * 0.16f, b.torsoTopHeight * 0.08f, 6,
                            -0.22f, 0.0f, 0.0f);
                        // Outer secondary heavy stabilizer thrusters + armored ammo drums.
                        detail.addHexDrum(
                            Vector3{side * hw * 0.84f, -b.torsoTopHeight * 0.20f, packZ - hd * 0.24f},
                            hw * 0.17f, hw * 0.12f, b.torsoTopHeight * 0.30f, 6,
                            0.32f, 0.0f, side * 0.16f);
                        accent.addBevelBox(
                            Vector3{side * hw * 0.82f, b.torsoTopHeight * 0.16f, packZ - hd * 0.08f},
                            Vector3{hw * 0.34f, b.torsoTopHeight * 0.42f, hd * 0.52f}, 0.08f);
                        trim.addBevelBox(
                            Vector3{side * hw * 0.99f, b.torsoTopHeight * 0.16f, packZ - hd * 0.08f},
                            Vector3{hw * 0.06f, b.torsoTopHeight * 0.10f, hd * 0.42f}, 0.05f);
                    }
                    // Heavy steel front sternum ram bullbar.
                    trim.addBevelBox(Vector3{0.0f, -b.torsoTopHeight * 0.24f, hd * 1.38f},
                                     Vector3{hw * 1.04f, b.torsoTopHeight * 0.10f, hd * 0.18f}, 0.06f);
                }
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

            torsoTop = MeshBuilder::uploadMerged({
                {&body, cBody, {}, MeshBuilder::UvRegion::ChassisMain},
                {&accent, cAccent, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&detail, cDetail, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&trim, cTrim, {}, MeshBuilder::UvRegion::ChassisMain},
                {&copper, cCopper, {}, MeshBuilder::UvRegion::ChassisDecor},
            });
        }

        // --- Sleek High-Detail Armored Sensor Heads & Multi-Segment Visors ---
        {
            MeshBuilder body, accent, detail, trim, visorBuilder;
            const bool isTitan = (b.robotClass == RobotClass::Titan);
            const Color cTrim = b.bird ? ColorHex(0x887862) : ColorHex(0x7489a4);
            const float hw = b.headWidth * 0.5f;
            const float hh = b.headHeight * 0.5f;
            const float hd = b.headDepth * 0.5f;

            // Articulated armored neck core + collar ring + twin angled hydraulic actuators.
            const float nSpan = neckSpan(b) + b.headHeight * 0.40f;
            const float neckY = -hh - neckSpan(b) * 0.46f;
            detail.addHexDrum(Vector3{0.0f, neckY, -hd * 0.04f},
                              hw * 0.54f, hw * 0.46f, nSpan, 6);
            trim.addHexDrum(Vector3{0.0f, -hh * 0.88f, -hd * 0.04f},
                            hw * 0.62f, hw * 0.56f, b.headHeight * 0.16f, 8);
            for (const float side : {-1.0f, 1.0f}) {
                trim.addHexDrum(Vector3{side * hw * 0.44f, neckY + nSpan * 0.08f, hd * 0.18f},
                                hw * 0.10f, hw * 0.09f, nSpan * 0.84f, 6,
                                0.16f, 0.0f, -side * 0.18f);
                detail.addHexDrum(Vector3{side * hw * 0.34f, neckY, -hd * 0.34f},
                                  hw * 0.11f, hw * 0.10f, nSpan * 0.80f, 6,
                                  -0.14f, 0.0f, side * 0.10f);
            }

            if (isLarge) {
                // Large / Titan: compact, menacing low-profile armored command turret
                // with sloped glacis cranium, deeply recessed multi-pane battle visor,
                // ribbed chin intake grille, machined side sensor drums, and rear heat sinks.
                body.addChamferedHull({
                    {-hh * 0.92f, hw * 0.78f, hd * 0.82f, 0.0f, 0.0f, 0.22f},
                    {-hh * 0.18f, hw * 1.00f, hd * 0.94f, 0.0f, hd * 0.02f, 0.18f},
                    { hh * 0.52f, hw * 0.94f, hd * 0.90f, 0.0f, -hd * 0.04f, 0.20f},
                    { hh * 0.96f, hw * 0.64f, hd * 0.68f, 0.0f, -hd * 0.16f, 0.22f},
                });
                // Overhanging sloped brow cowl casting a crisp shadow over the visor bay.
                body.addArmorWedge(Vector3{0.0f, hh * 0.58f, hd * 0.52f},
                                   b.headWidth * 0.98f, hd * 0.88f,
                                   b.headWidth * 0.68f, hd * 0.56f,
                                   b.headHeight * 0.34f, 0.0f, -hd * 0.22f,
                                   0.10f, 0.0f, 0.0f);
                // Recessed dark optical bay housing behind the glowing visor panes.
                detail.addBevelBox(Vector3{0.0f, hh * 0.10f, hd * 0.92f},
                                   Vector3{b.headWidth * 0.86f, b.headHeight * 0.28f, hd * 0.22f},
                                   0.06f);
                // Armored lower faceplate & slatted ventilator chin grille.
                body.addArmorWedge(Vector3{0.0f, -hh * 0.52f, hd * 0.66f},
                                   b.headWidth * 0.62f, hd * 0.54f,
                                   b.headWidth * 0.84f, hd * 0.68f,
                                   b.headHeight * 0.38f, 0.0f, hd * 0.08f);
                for (int sl = -1; sl <= 1; ++sl) {
                    trim.addBevelBox(
                        Vector3{0.0f, -hh * (0.44f + sl * 0.13f), hd * 1.00f},
                        Vector3{b.headWidth * 0.42f, b.headHeight * 0.045f, hd * 0.10f},
                        0.05f);
                }
                // Sculpted cheek bulwarks + side laser-rangefinder drums + optical bezels.
                for (const float side : {-1.0f, 1.0f}) {
                    body.addArmorWedge(
                        Vector3{side * hw * 0.94f, -hh * 0.14f, hd * 0.34f},
                        hw * 0.22f, hd * 0.72f, hw * 0.16f, hd * 0.56f,
                        b.headHeight * 0.54f, -side * hw * 0.04f, 0.0f,
                        0.0f, side * 0.22f, 0.0f);
                    detail.addHexDrum(
                        Vector3{side * hw * 1.04f, hh * 0.08f, -hd * 0.06f},
                        hh * 0.34f, hh * 0.26f, hw * 0.28f, 6,
                        0.0f, 0.0f, PI * 0.5f);
                    trim.addHexDrum(
                        Vector3{side * hw * 1.14f, hh * 0.08f, -hd * 0.06f},
                        hh * 0.22f, hh * 0.20f, hw * 0.10f, 8,
                        0.0f, 0.0f, PI * 0.5f);
                }
                // Rear cranial radiator heat-sink fins (3 crisp vertical blades).
                for (int f = -1; f <= 1; ++f) {
                    detail.addBevelBox(
                        Vector3{f * hw * 0.34f, hh * 0.04f, -hd * 0.96f},
                        Vector3{hw * 0.10f, b.headHeight * 0.56f, hd * 0.24f}, 0.05f);
                }
                // Command-bridge armored dorsal cupola + swept twin comms blades.
                accent.addArmorWedge(Vector3{0.0f, hh * 0.94f, -hd * 0.12f},
                                     hw * 0.74f, b.headDepth * 0.68f,
                                     hw * 0.44f, b.headDepth * 0.46f,
                                     b.headHeight * 0.24f);
                for (const float side : {-1.0f, 1.0f}) {
                    accent.addArmorWedge(
                        Vector3{side * hw * 0.72f, hh * 1.24f, -hd * 0.34f},
                        hw * 0.11f, hd * 0.22f, hw * 0.04f, hd * 0.10f,
                        b.headHeight * (side > 0.0f ? 0.90f : 0.58f),
                        side * hw * 0.12f, -hd * 0.26f, -0.34f, 0.0f, -side * 0.16f);
                }
                // Titan-exclusive warlord dreadnought crest + armored temple wings + brow optics.
                if (isTitan) {
                    accent.addArmorWedge(Vector3{0.0f, hh * 1.12f, hd * 0.18f},
                                         hw * 0.22f, b.headDepth * 0.78f,
                                         hw * 0.08f, b.headDepth * 0.48f,
                                         b.headHeight * 0.34f, 0.0f, -hd * 0.16f,
                                         -0.16f, 0.0f, 0.0f);
                    for (const float side : {-1.0f, 1.0f}) {
                        body.addArmorWedge(
                            Vector3{side * hw * 0.88f, hh * 0.62f, hd * 0.10f},
                            hw * 0.16f, hd * 0.64f, hw * 0.08f, hd * 0.40f,
                            b.headHeight * 0.42f, side * hw * 0.14f, -hd * 0.14f,
                            -0.18f, 0.0f, -side * 0.34f);
                        trim.addHexDrum(
                            Vector3{side * hw * 0.34f, hh * 0.54f, hd * 0.92f},
                            hh * 0.13f, hh * 0.11f, hd * 0.14f, 6,
                            PI * 0.5f, 0.0f, 0.0f);
                        visorBuilder.addBevelBox(
                            Vector3{side * hw * 0.34f, hh * 0.54f, hd * 1.01f},
                            Vector3{hw * 0.14f, b.headHeight * 0.075f, hd * 0.08f}, 0.05f);
                    }
                }
                // Multi-pane armored command visor: central bridge pillar + twin outer mullions
                // dividing dual primary battle slits + angled peripheral wraparound side slits
                // + central upper fire-control optic jewel.
                detail.addBevelBox(Vector3{0.0f, hh * 0.10f, hd * 1.08f},
                                   Vector3{b.headWidth * 0.10f, b.headHeight * 0.24f, hd * 0.16f},
                                   0.05f);
                for (const float side : {-1.0f, 1.0f}) {
                    // Primary forward battle slit (angled slightly outward).
                    visorBuilder.addBevelBox(
                        Vector3{side * hw * 0.38f, hh * 0.10f, hd * 1.04f},
                        Vector3{b.headWidth * 0.30f, b.headHeight * 0.14f, hd * 0.14f},
                        0.05f, 0.0f, side * 0.14f, 0.0f);
                    // Vertical armor mullion separating primary and peripheral optic panes.
                    detail.addBevelBox(
                        Vector3{side * hw * 0.68f, hh * 0.10f, hd * 0.98f},
                        Vector3{b.headWidth * 0.06f, b.headHeight * 0.22f, hd * 0.14f},
                        0.05f, 0.0f, side * 0.28f, 0.0f);
                    // Peripheral wraparound sensor slit.
                    visorBuilder.addBevelBox(
                        Vector3{side * hw * 0.80f, hh * 0.10f, hd * 0.84f},
                        Vector3{b.headWidth * 0.16f, b.headHeight * 0.11f, hd * 0.14f},
                        0.05f, 0.0f, side * 0.56f, 0.0f);
                }
                // Central upper fire-control optical rangefinder prism + machined bezel.
                trim.addHexDrum(Vector3{0.0f, hh * 0.56f, hd * 0.90f},
                                hh * 0.14f, hh * 0.11f, hd * 0.14f, 6,
                                PI * 0.5f, 0.0f, 0.0f);
                visorBuilder.addBevelBox(
                    Vector3{0.0f, hh * 0.56f, hd * 1.00f},
                    Vector3{b.headWidth * 0.12f, b.headHeight * 0.09f, hd * 0.08f}, 0.05f);
            } else if (b.bird) {
                // Medium (Heavy) mech: sleek, low-drag aerodynamic raptor stealth-wedge
                // head with razor beak prow, sculpted cheek gill louvers, swept twin
                // radar crest blades, recessed predator twin optics + micro-brow slits.
                body.addChamferedHull({
                    {-hh * 0.88f, hw * 0.66f, hd * 0.80f, 0.0f, 0.0f, 0.24f},
                    {-hh * 0.12f, hw * 0.94f, hd * 0.90f, 0.0f, hd * 0.02f, 0.22f},
                    { hh * 0.48f, hw * 0.84f, hd * 0.86f, 0.0f, -hd * 0.06f, 0.24f},
                    { hh * 0.94f, hw * 0.46f, hd * 0.60f, 0.0f, -hd * 0.22f, 0.26f},
                });
                // Razor-sharp central aerodynamic beak prow (narrowed between the eyes
                // so the recessed twin predator visor slits sit cleanly proud on either flank).
                body.addArmorWedge(Vector3{0.0f, -hh * 0.24f, hd * 0.92f},
                                   b.headWidth * 0.36f, hd * 0.56f,
                                   b.headWidth * 0.18f, hd * 0.32f,
                                   b.headHeight * 0.40f, 0.0f, hd * 0.24f,
                                   0.16f, 0.0f, 0.0f);
                trim.addArmorWedge(Vector3{0.0f, hh * 0.30f, hd * 0.64f},
                                   hw * 0.16f, hd * 0.96f,
                                   hw * 0.07f, hd * 0.62f,
                                   b.headHeight * 0.20f, 0.0f, -hd * 0.18f,
                                   -0.14f, 0.0f, 0.0f);
                // Lower chin intake vent grille.
                detail.addArmorWedge(Vector3{0.0f, -hh * 0.54f, hd * 0.72f},
                                     b.headWidth * 0.38f, hd * 0.42f,
                                     b.headWidth * 0.50f, hd * 0.52f,
                                     b.headHeight * 0.24f, 0.0f, hd * 0.10f);
                // Side aerodynamic gill-vent shrouds + twin swept radar crest blades.
                for (const float side : {-1.0f, 1.0f}) {
                    detail.addArmorWedge(
                        Vector3{side * hw * 0.86f, -hh * 0.12f, hd * 0.04f},
                        hw * 0.16f, hd * 0.82f, hw * 0.08f, hd * 0.54f,
                        b.headHeight * 0.44f, -side * hw * 0.06f, -hd * 0.12f,
                        0.0f, side * 0.18f, side * 0.14f);
                    // Crisp machined gill louver ribs on each flank.
                    for (int g = 0; g < 2; ++g) {
                        trim.addBevelBox(
                            Vector3{side * hw * 0.94f, -hh * (0.04f + g * 0.18f),
                                    hd * (0.14f - g * 0.22f)},
                            Vector3{hw * 0.08f, b.headHeight * 0.055f, hd * 0.34f},
                            0.05f, 0.0f, side * 0.18f, 0.0f);
                    }
                    // Swept twin stealth radar blades.
                    accent.addArmorWedge(
                        Vector3{side * hw * 0.36f, hh * 0.96f, -hd * 0.22f},
                        hw * 0.12f, b.headDepth * 0.62f,
                        hw * 0.05f, b.headDepth * 0.30f,
                        b.headHeight * 0.62f, side * hw * 0.12f, -hd * 0.28f,
                        -0.46f, 0.0f, -side * 0.22f);
                    // Recessed dark optic socket + crisp proud predator twin visor slits
                    // + thin upper target-lock micro-brow slit.
                    detail.addBevelBox(
                        Vector3{side * hw * 0.44f, hh * 0.12f, hd * 0.94f},
                        Vector3{b.headWidth * 0.34f, b.headHeight * 0.24f, hd * 0.18f},
                        0.05f, 0.0f, side * 0.32f, -side * 0.12f);
                    visorBuilder.addBevelBox(
                        Vector3{side * hw * 0.45f, hh * 0.10f, hd * 1.04f},
                        Vector3{b.headWidth * 0.30f, b.headHeight * 0.12f, hd * 0.14f},
                        0.05f, 0.0f, side * 0.32f, -side * 0.14f);
                    visorBuilder.addBevelBox(
                        Vector3{side * hw * 0.40f, hh * 0.32f, hd * 0.98f},
                        Vector3{b.headWidth * 0.22f, b.headHeight * 0.06f, hd * 0.12f},
                        0.04f, 0.0f, side * 0.30f, -side * 0.18f);
                }
                // Rear aerodynamic tail exhaust shroud.
                detail.addArmorWedge(Vector3{0.0f, hh * 0.08f, -hd * 0.94f},
                                     hw * 0.62f, hd * 0.28f, hw * 0.34f, hd * 0.16f,
                                     b.headHeight * 0.48f, 0.0f, -hd * 0.12f);
                // Nose-tip precision laser rangefinder jewel.
                visorBuilder.addBevelBox(
                    Vector3{0.0f, -hh * 0.10f, hd * 1.24f},
                    Vector3{b.headWidth * 0.10f, b.headHeight * 0.08f, hd * 0.08f}, 0.05f);
            } else if (isScout) {
                // SR1 Recon Scout: ultra-sleek needle-nosed interceptor helmet,
                // deeply raked stealth canopy, recessed optical face mask, twin
                // swept-back V-tail recon fins, and multi-segment V-chevron +
                // vertical diamond recon visor!
                body.addChamferedHull({
                    {-hh * 0.90f, hw * 0.62f, hd * 0.78f, 0.0f, 0.0f, 0.26f},
                    {-hh * 0.10f, hw * 0.90f, hd * 0.92f, 0.0f, hd * 0.02f, 0.22f},
                    { hh * 0.50f, hw * 0.78f, hd * 0.86f, 0.0f, -hd * 0.08f, 0.24f},
                    { hh * 0.96f, hw * 0.42f, hd * 0.62f, 0.0f, -hd * 0.24f, 0.26f},
                });
                // Recessed dark optical faceplate inset behind the V-chevron visor.
                detail.addArmorWedge(Vector3{0.0f, hh * 0.08f, hd * 0.86f},
                                     b.headWidth * 0.66f, hd * 0.32f,
                                     b.headWidth * 0.78f, hd * 0.38f,
                                     b.headHeight * 0.56f, 0.0f, hd * 0.06f);
                // Sharp forward-swept aero chin beak + micro intake slot.
                body.addArmorWedge(Vector3{0.0f, -hh * 0.46f, hd * 0.74f},
                                   hw * 0.58f, hd * 0.46f, hw * 0.22f, hd * 0.22f,
                                   b.headHeight * 0.32f, 0.0f, hd * 0.22f,
                                   0.24f, 0.0f, 0.0f);
                trim.addBevelBox(Vector3{0.0f, -hh * 0.50f, hd * 0.98f},
                                 Vector3{hw * 0.28f, b.headHeight * 0.055f, hd * 0.10f},
                                 0.05f);
                // Central sleek dorsal spine + forehead brow blade.
                accent.addArmorWedge(Vector3{0.0f, hh * 0.94f, -hd * 0.12f},
                                     hw * 0.22f, b.headDepth * 0.86f,
                                     hw * 0.08f, b.headDepth * 0.52f,
                                     b.headHeight * 0.24f, 0.0f, -hd * 0.16f);
                trim.addArmorWedge(Vector3{0.0f, hh * 0.74f, hd * 0.50f},
                                   hw * 0.26f, hd * 0.42f, hw * 0.10f, hd * 0.22f,
                                   b.headHeight * 0.18f, 0.0f, hd * 0.12f,
                                   0.18f, 0.0f, 0.0f);
                for (const float side : {-1.0f, 1.0f}) {
                    // Twin swept-back V-tail recon sensor ear fins + machined pivot hubs.
                    accent.addArmorWedge(
                        Vector3{side * hw * 0.68f, hh * 1.08f, -hd * 0.30f},
                        hw * 0.10f, hd * 0.48f, hw * 0.04f, hd * 0.18f,
                        b.headHeight * 0.98f, side * hw * 0.32f, -hd * 0.42f,
                        -0.48f, 0.0f, -side * 0.36f);
                    trim.addHexDrum(
                        Vector3{side * hw * 0.92f, hh * 0.12f, -hd * 0.08f},
                        hh * 0.22f, hh * 0.18f, hw * 0.18f, 6,
                        0.0f, 0.0f, PI * 0.5f);
                    // Slim side aero-sensor ear pods & cheek canards.
                    detail.addArmorWedge(
                        Vector3{side * hw * 0.90f, -hh * 0.08f, -hd * 0.06f},
                        hw * 0.16f, hd * 0.76f, hw * 0.08f, hd * 0.46f,
                        b.headHeight * 0.34f, 0.0f, -hd * 0.12f,
                        0.0f, -side * 0.18f, -side * 0.16f);
                    // SR1 Signature V-chevron interceptor visor wings (proud & crisp!).
                    visorBuilder.addBevelBox(
                        Vector3{side * hw * 0.42f, hh * 0.20f, hd * 1.08f},
                        Vector3{b.headWidth * 0.46f, b.headHeight * 0.12f, hd * 0.16f},
                        0.05f, 0.0f, side * 0.34f, side * 0.30f);
                    // Secondary lower temple telemetry pip.
                    visorBuilder.addBevelBox(
                        Vector3{side * hw * 0.76f, hh * 0.02f, hd * 0.78f},
                        Vector3{b.headWidth * 0.12f, b.headHeight * 0.065f, hd * 0.12f},
                        0.04f, 0.0f, side * 0.62f, 0.0f);
                }
                // Rear twin micro-exhaust fins (visible in third-person view) + copper neck conduits.
                for (const float side : {-1.0f, 1.0f}) {
                    detail.addBevelBox(
                        Vector3{side * hw * 0.26f, hh * 0.06f, -hd * 0.96f},
                        Vector3{hw * 0.12f, b.headHeight * 0.46f, hd * 0.20f}, 0.05f);
                    // Side cheek micro-vent louver & lens bezel on recon ear pods.
                    trim.addBevelBox(
                        Vector3{side * hw * 0.96f, -hh * 0.16f, hd * 0.20f},
                        Vector3{hw * 0.08f, b.headHeight * 0.055f, hd * 0.28f},
                        0.04f, 0.0f, side * 0.22f, 0.0f);
                    trim.addHexDrum(
                        Vector3{side * hw * 0.98f, hh * 0.12f, -hd * 0.08f},
                        hh * 0.14f, hh * 0.12f, hw * 0.08f, 8,
                        0.0f, 0.0f, PI * 0.5f);
                }
                // Central armored nose bridge + glowing vertical diamond targeting optic
                // + recessed lower laser-rangefinder micro-slit.
                detail.addBevelBox(Vector3{0.0f, hh * 0.36f, hd * 1.12f},
                                   Vector3{b.headWidth * 0.12f, b.headHeight * 0.14f, hd * 0.12f},
                                   0.05f);
                visorBuilder.addBevelBox(
                    Vector3{0.0f, hh * 0.06f, hd * 1.16f},
                    Vector3{b.headWidth * 0.16f, b.headHeight * 0.30f, hd * 0.14f},
                    0.05f);
                visorBuilder.addBevelBox(
                    Vector3{0.0f, -hh * 0.22f, hd * 1.10f},
                    Vector3{b.headWidth * 0.26f, b.headHeight * 0.06f, hd * 0.10f},
                    0.04f);
            } else if (isSR3) {
                // SR3 Heavy Siege Juggernaut: wide, low-slung bunker command helmet with
                // heavy overhanging brow blast-shield, fortress split battle-visor with
                // armored shutters, triple fire-control brow optics, heavy jaw blast-grille,
                // reinforced dual radar ear drums, and low-profile armored dorsal fin!
                body.addChamferedHull({
                    {-hh * 0.92f, hw * 0.84f, hd * 0.84f, 0.0f, 0.0f, 0.18f},
                    {-hh * 0.14f, hw * 1.06f, hd * 0.96f, 0.0f, hd * 0.04f, 0.16f},
                    { hh * 0.48f, hw * 1.00f, hd * 0.92f, 0.0f, -hd * 0.04f, 0.18f},
                    { hh * 0.94f, hw * 0.70f, hd * 0.70f, 0.0f, -hd * 0.16f, 0.20f},
                });
                // Heavy overhanging bunker brow glacis hood + bolted top reactive strip.
                body.addArmorWedge(Vector3{0.0f, hh * 0.60f, hd * 0.54f},
                                   b.headWidth * 1.06f, hd * 0.92f,
                                   b.headWidth * 0.76f, hd * 0.58f,
                                   b.headHeight * 0.36f, 0.0f, -hd * 0.20f,
                                   0.12f, 0.0f, 0.0f);
                accent.addArmorWedge(Vector3{0.0f, hh * 0.96f, -hd * 0.08f},
                                     hw * 0.82f, b.headDepth * 0.74f,
                                     hw * 0.52f, b.headDepth * 0.48f,
                                     b.headHeight * 0.24f);
                // Recessed deep armored optical bay housing.
                detail.addBevelBox(Vector3{0.0f, hh * 0.08f, hd * 0.94f},
                                   Vector3{b.headWidth * 0.92f, b.headHeight * 0.30f, hd * 0.24f},
                                   0.06f);
                // Heavy bolted mandible blast-guard + 4 horizontal steel grill bars.
                body.addArmorWedge(Vector3{0.0f, -hh * 0.52f, hd * 0.68f},
                                   b.headWidth * 0.70f, hd * 0.58f,
                                   b.headWidth * 0.92f, hd * 0.72f,
                                   b.headHeight * 0.42f, 0.0f, hd * 0.08f);
                for (int sl = 0; sl < 4; ++sl) {
                    trim.addBevelBox(
                        Vector3{0.0f, -hh * (0.28f + sl * 0.12f), hd * 1.04f},
                        Vector3{b.headWidth * 0.48f, b.headHeight * 0.042f, hd * 0.10f},
                        0.04f);
                }
                // Fortified reactive cheek bulwarks + oversized radar ear drums + armored aerial.
                for (const float side : {-1.0f, 1.0f}) {
                    accent.addArmorWedge(
                        Vector3{side * hw * 0.98f, -hh * 0.18f, hd * 0.38f},
                        hw * 0.26f, hd * 0.78f, hw * 0.20f, hd * 0.62f,
                        b.headHeight * 0.58f, -side * hw * 0.04f, 0.0f,
                        0.0f, side * 0.22f, 0.0f);
                    detail.addHexDrum(
                        Vector3{side * hw * 1.08f, hh * 0.08f, -hd * 0.06f},
                        hh * 0.38f, hh * 0.30f, hw * 0.30f, 6,
                        0.0f, 0.0f, PI * 0.5f);
                    trim.addHexDrum(
                        Vector3{side * hw * 1.18f, hh * 0.08f, -hd * 0.06f},
                        hh * 0.24f, hh * 0.22f, hw * 0.10f, 8,
                        0.0f, 0.0f, PI * 0.5f);
                    // Primary recessed fortress battle slits + outer shutter mullions + side optics.
                    visorBuilder.addBevelBox(
                        Vector3{side * hw * 0.40f, hh * 0.08f, hd * 1.06f},
                        Vector3{b.headWidth * 0.32f, b.headHeight * 0.12f, hd * 0.14f},
                        0.05f, 0.0f, side * 0.16f, -side * 0.06f);
                    detail.addBevelBox(
                        Vector3{side * hw * 0.72f, hh * 0.08f, hd * 0.98f},
                        Vector3{b.headWidth * 0.07f, b.headHeight * 0.24f, hd * 0.16f},
                        0.05f, 0.0f, side * 0.28f, 0.0f);
                    visorBuilder.addBevelBox(
                        Vector3{side * hw * 0.84f, hh * 0.08f, hd * 0.84f},
                        Vector3{b.headWidth * 0.14f, b.headHeight * 0.09f, hd * 0.12f},
                        0.04f, 0.0f, side * 0.56f, 0.0f);
                    // Flanking brow missile-lock optical rangefinders.
                    trim.addHexDrum(
                        Vector3{side * hw * 0.34f, hh * 0.58f, hd * 0.94f},
                        hh * 0.11f, hh * 0.09f, hd * 0.12f, 6,
                        PI * 0.5f, 0.0f, 0.0f);
                    visorBuilder.addBevelBox(
                        Vector3{side * hw * 0.34f, hh * 0.58f, hd * 1.01f},
                        Vector3{b.headWidth * 0.09f, b.headHeight * 0.06f, hd * 0.06f}, 0.04f);
                }
                // Heavy central vertical nose-bridge blast bar + center forehead rangefinder optic.
                detail.addBevelBox(Vector3{0.0f, hh * 0.08f, hd * 1.10f},
                                   Vector3{b.headWidth * 0.14f, b.headHeight * 0.28f, hd * 0.18f},
                                   0.05f);
                trim.addBevelBox(Vector3{0.0f, hh * 0.58f, hd * 0.92f},
                                 Vector3{b.headWidth * 0.22f, b.headHeight * 0.13f, hd * 0.14f},
                                 0.05f);
                visorBuilder.addBevelBox(
                    Vector3{0.0f, hh * 0.58f, hd * 1.01f},
                    Vector3{b.headWidth * 0.12f, b.headHeight * 0.075f, hd * 0.08f}, 0.04f);
                // Heavy rear cranial radiator heat-sink bank (4 blades) + armored stub comms fin.
                for (int f = 0; f < 4; ++f) {
                    const float fx = (-0.42f + static_cast<float>(f) * 0.28f) * hw;
                    detail.addBevelBox(
                        Vector3{fx, hh * 0.06f, -hd * 0.98f},
                        Vector3{hw * 0.09f, b.headHeight * 0.58f, hd * 0.24f}, 0.05f);
                }
                accent.addArmorWedge(Vector3{hw * 0.68f, hh * 1.16f, -hd * 0.34f},
                                     hw * 0.14f, hd * 0.26f, hw * 0.06f, hd * 0.12f,
                                     b.headHeight * 0.56f, hw * 0.08f, -hd * 0.16f,
                                     -0.28f, 0.0f, -0.14f);
            } else {
                // SR2 (Standard) combat mech: sleek low-profile angular tactical helmet
                // with swept chamfered cranium, overhanging brow cowl, recessed optical bay,
                // chin vent louvers, machined side rangefinder pods, rear radiator fins,
                // and a multi-pane wraparound tactical visor!
                body.addChamferedHull({
                    {-hh * 0.90f, hw * 0.72f, hd * 0.80f, 0.0f, 0.0f, 0.22f},
                    {-hh * 0.12f, hw * 0.96f, hd * 0.92f, 0.0f, hd * 0.02f, 0.18f},
                    { hh * 0.50f, hw * 0.90f, hd * 0.88f, 0.0f, -hd * 0.04f, 0.20f},
                    { hh * 0.96f, hw * 0.58f, hd * 0.66f, 0.0f, -hd * 0.16f, 0.22f},
                });
                // Sleek overhanging angled armored brow shield above the optical bay.
                body.addArmorWedge(Vector3{0.0f, hh * 0.56f, hd * 0.46f},
                                   b.headWidth * 0.96f, hd * 0.84f,
                                   b.headWidth * 0.64f, hd * 0.52f,
                                   b.headHeight * 0.32f, 0.0f, -hd * 0.20f,
                                   0.10f, 0.0f, 0.0f);
                // Recessed dark optical bay housing framing the multi-pane visor.
                detail.addBevelBox(Vector3{0.0f, hh * 0.10f, hd * 0.90f},
                                   Vector3{b.headWidth * 0.84f, b.headHeight * 0.28f, hd * 0.20f},
                                   0.06f);
                // Sculpted chin guard + 3 crisp horizontal ventilator louvers.
                body.addArmorWedge(Vector3{0.0f, -hh * 0.50f, hd * 0.62f},
                                   b.headWidth * 0.56f, hd * 0.50f,
                                   b.headWidth * 0.78f, hd * 0.64f,
                                   b.headHeight * 0.38f, 0.0f, hd * 0.08f);
                for (int sl = -1; sl <= 1; ++sl) {
                    trim.addBevelBox(
                        Vector3{0.0f, -hh * (0.44f + sl * 0.12f), hd * 0.96f},
                        Vector3{b.headWidth * 0.38f, b.headHeight * 0.045f, hd * 0.10f},
                        0.05f);
                }
                // Sleek faceted cheek armor plates + mandible deflectors + ear sensor pods.
                for (const float side : {-1.0f, 1.0f}) {
                    body.addArmorWedge(
                        Vector3{side * hw * 0.88f, -hh * 0.10f, hd * 0.34f},
                        hw * 0.20f, hd * 0.68f, hw * 0.16f, hd * 0.54f,
                        b.headHeight * 0.52f, -side * hw * 0.04f, 0.0f,
                        0.0f, side * 0.20f, 0.0f);
                    accent.addArmorWedge(
                        Vector3{side * hw * 0.92f, -hh * 0.34f, hd * 0.56f},
                        hw * 0.14f, hd * 0.44f, hw * 0.05f, hd * 0.18f,
                        b.headHeight * 0.30f, side * hw * 0.06f, hd * 0.12f,
                        0.26f, side * 0.32f, -side * 0.18f);
                    // Side hexagonal laser-rangefinder ear drums + machined steel lens bezel.
                    detail.addHexDrum(
                        Vector3{side * hw * 0.96f, hh * 0.08f, -hd * 0.06f},
                        hh * 0.30f, hh * 0.24f, hw * 0.26f, 6,
                        0.0f, 0.0f, PI * 0.5f);
                    trim.addHexDrum(
                        Vector3{side * hw * 1.05f, hh * 0.08f, -hd * 0.06f},
                        hh * 0.19f, hh * 0.17f, hw * 0.09f, 8,
                        0.0f, 0.0f, PI * 0.5f);
                }
                // Rear cranial heat-sink fin array (detailed view from third-person camera) + clamp bar.
                for (int f = -1; f <= 1; ++f) {
                    detail.addBevelBox(
                        Vector3{f * hw * 0.30f, hh * 0.04f, -hd * 0.94f},
                        Vector3{hw * 0.09f, b.headHeight * 0.52f, hd * 0.22f}, 0.05f);
                }
                trim.addBevelBox(Vector3{0.0f, hh * 0.04f, -hd * 1.04f},
                                 Vector3{hw * 0.80f, b.headHeight * 0.08f, hd * 0.08f}, 0.04f);
                // Side temple micro-vent slats flanking the brow shield.
                for (const float side : {-1.0f, 1.0f}) {
                    trim.addBevelBox(
                        Vector3{side * hw * 0.86f, hh * 0.44f, hd * 0.40f},
                        Vector3{hw * 0.08f, b.headHeight * 0.05f, hd * 0.32f},
                        0.04f, 0.0f, side * 0.24f, 0.0f);
                }
                // Sleek dorsal sensor crest + razor-slanted forehead telemetry blade
                // + asymmetric swept tactical comms antennae.
                accent.addArmorWedge(Vector3{0.0f, hh * 0.92f, -hd * 0.10f},
                                     hw * 0.54f, b.headDepth * 0.64f,
                                     hw * 0.32f, b.headDepth * 0.44f,
                                     b.headHeight * 0.20f);
                accent.addArmorWedge(Vector3{0.0f, hh * 0.94f, hd * 0.46f},
                                     hw * 0.20f, hd * 0.50f, hw * 0.07f, hd * 0.20f,
                                     b.headHeight * 0.32f, 0.0f, -hd * 0.20f,
                                     -0.42f, 0.0f, 0.0f);
                accent.addArmorWedge(Vector3{hw * 0.64f, hh * 1.30f, -hd * 0.34f},
                                     hw * 0.09f, hd * 0.18f, hw * 0.04f, hd * 0.08f,
                                     b.headHeight * 0.88f, hw * 0.10f, -hd * 0.26f,
                                     -0.30f, 0.0f, -0.10f);
                accent.addArmorWedge(Vector3{-hw * 0.58f, hh * 1.08f, -hd * 0.28f},
                                     hw * 0.09f, hd * 0.16f, hw * 0.04f, hd * 0.08f,
                                     b.headHeight * 0.46f, -hw * 0.06f, -hd * 0.14f,
                                     -0.26f, 0.0f, 0.10f);
                // Multi-segment wraparound tactical visor: angled left & right optic panes
                // + crisp central targeting prism framed by dark nose-bridge mullions
                // + twin side-temple telemetry pips + forehead micro-sensor jewel.
                for (const float side : {-1.0f, 1.0f}) {
                    visorBuilder.addBevelBox(
                        Vector3{side * hw * 0.42f, hh * 0.10f, hd * 1.00f},
                        Vector3{b.headWidth * 0.34f, b.headHeight * 0.13f, hd * 0.14f},
                        0.05f, 0.0f, side * 0.22f, side * 0.06f);
                    // Armor brow-to-cheek mullion framing the center optical prism.
                    detail.addBevelBox(
                        Vector3{side * hw * 0.16f, hh * 0.10f, hd * 1.04f},
                        Vector3{b.headWidth * 0.055f, b.headHeight * 0.20f, hd * 0.14f},
                        0.04f);
                    // Side-temple micro telemetry indicator light.
                    visorBuilder.addBevelBox(
                        Vector3{side * hw * 0.78f, hh * 0.12f, hd * 0.78f},
                        Vector3{b.headWidth * 0.12f, b.headHeight * 0.07f, hd * 0.12f},
                        0.04f, 0.0f, side * 0.54f, 0.0f);
                }
                // Central precision optical prism + upper brow rangefinder pip.
                visorBuilder.addBevelBox(
                    Vector3{0.0f, hh * 0.08f, hd * 1.05f},
                    Vector3{b.headWidth * 0.16f, b.headHeight * 0.15f, hd * 0.14f},
                    0.05f);
                trim.addBevelBox(Vector3{0.0f, hh * 0.54f, hd * 0.86f},
                                 Vector3{b.headWidth * 0.20f, b.headHeight * 0.11f, hd * 0.12f},
                                 0.05f);
                visorBuilder.addBevelBox(
                    Vector3{0.0f, hh * 0.54f, hd * 0.94f},
                    Vector3{b.headWidth * 0.11f, b.headHeight * 0.065f, hd * 0.08f},
                    0.04f);
            }

            head = MeshBuilder::uploadMerged({
                {&body, cBody, {}, MeshBuilder::UvRegion::ChassisMain},
                {&accent, cAccent, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&detail, cDetail, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&trim, cTrim, {}, MeshBuilder::UvRegion::ChassisDecor},
            });
            visor = visorBuilder.upload();
        }

        // --- Hard-Surface Mech Upper Arm (aligned along local +Z) ---
        {
            MeshBuilder body, accent, detail, trim, copper;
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
            if (isSmall) {
                // Bright chrome hydraulic piston rod + copper servo flex-line + cuff ring.
                trim.addHexDrum(Vector3{0.0f, -r * 0.90f, 0.0f},
                                r * 0.10f, r * 0.09f, b.upperArmLen * 0.88f, 6,
                                PI * 0.5f, 0.0f, 0.0f);
                for (const float s : {-1.0f, 1.0f}) {
                    copper.addHexDrum(Vector3{s * r * 0.68f, -r * 0.44f, 0.0f},
                                      r * 0.09f, r * 0.09f, b.upperArmLen * 0.72f, 6,
                                      PI * 0.5f, 0.0f, 0.0f);
                }
                // Upper deltoid mounting collar + machined seam ribs on bicep armor.
                trim.addBevelBox(Vector3{0.0f, r * 1.12f, -hl * 0.24f},
                                 Vector3{r * 0.92f, r * 0.10f, b.upperArmLen * 0.12f}, 0.05f);
                trim.addBevelBox(Vector3{0.0f, r * 1.10f, hl * 0.22f},
                                 Vector3{r * 0.82f, r * 0.10f, b.upperArmLen * 0.12f}, 0.05f);
                if (isScout) {
                    // SR1 Recon: sleek outer aero fin strake along upper arm.
                    accent.addArmorWedge(Vector3{0.0f, r * 1.18f, 0.0f},
                                         r * 0.42f, r * 0.18f, r * 0.16f, r * 0.08f,
                                         b.upperArmLen * 0.68f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
                } else if (isSR3) {
                    // SR3 Heavy Siege: thick bolted bicep reactive slab + steel bumper rails!
                    accent.addArmorWedge(Vector3{0.0f, r * 1.20f, 0.0f},
                                         r * 1.38f, r * 0.34f, r * 1.18f, r * 0.28f,
                                         b.upperArmLen * 0.68f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
                    for (const float s : {-1.0f, 1.0f}) {
                        detail.addBevelBox(Vector3{s * r * 1.06f, 0.0f, 0.0f},
                                           Vector3{r * 0.24f, r * 1.14f, b.upperArmLen * 0.64f}, 0.08f);
                    }
                }
            }
            upperArm = MeshBuilder::uploadMerged({
                {&body, cBody, {}, MeshBuilder::UvRegion::ChassisMain},
                {&accent, cAccent, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&detail, cDetail, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&trim, cTrim, {}, MeshBuilder::UvRegion::ChassisMain},
                {&copper, cCopper, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&joint, cAccent, Vector3{0.0f, 0.0f, -b.upperArmLen * 0.5f},
                 MeshBuilder::UvRegion::ChassisDecor},
                {&jointTrim, cTrim, Vector3{0.0f, 0.0f, -b.upperArmLen * 0.5f},
                 MeshBuilder::UvRegion::ChassisMain},
            });
        }

        // --- Forearm + Mechanical Robot Hand + Handheld Weapons ---------------
        {
            MeshBuilder body, accent, detail, trim, handA, handD, handT;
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
            if (isScout) {
                // SR1 Recon: sleek low-drag gauntlet stabilizer blades, top target-link
                // rail, machined wrist shock collar & underside recoil piston!
                accent.addBevelBox(Vector3{0.0f, r * 1.24f, hl * 0.08f},
                                   Vector3{r * 0.36f, r * 0.14f, b.lowerArmLen * 0.64f}, 0.06f);
                for (const float side : {-1.0f, 1.0f}) {
                    accent.addArmorWedge(
                        Vector3{side * r * 1.02f, r * 0.14f, hl * 0.06f},
                        r * 0.14f, r * 0.60f, r * 0.05f, r * 0.24f,
                        b.lowerArmLen * 0.72f, side * r * 0.12f, -r * 0.10f,
                        PI * 0.5f, 0.0f, -side * 0.26f);
                }
            } else if (isSR2) {
                // SR2 Tactical: razor-slanted gauntlet blade shields, recessed flank vents,
                // armored rear elbow spur fin & top composite rail!
                for (const float side : {-1.0f, 1.0f}) {
                    body.addArmorWedge(
                        Vector3{side * r * 1.06f, r * 0.18f, hl * 0.14f},
                        r * 0.18f, r * 0.72f, r * 0.07f, r * 0.34f,
                        b.lowerArmLen * 0.78f, side * r * 0.12f, -r * 0.10f,
                        PI * 0.5f, 0.0f, -side * 0.24f);
                    detail.addBevelBox(
                        Vector3{side * r * 1.12f, r * 0.18f, -hl * 0.16f},
                        Vector3{r * 0.12f, r * 0.42f, b.lowerArmLen * 0.24f}, 0.05f);
                }
                accent.addArmorWedge(Vector3{0.0f, -r * 0.64f, -hl * 0.78f},
                                     r * 0.72f, r * 0.46f, r * 0.36f, r * 0.18f,
                                     b.lowerArmLen * 0.32f, 0.0f, -r * 0.16f,
                                     -0.36f, 0.0f, 0.0f);
            } else if (isSR3) {
                // SR3 Heavy Siege: broad fortified buckler shields on forearm flanks,
                // twin steel bumper bars, armored elbow ram-block & reinforced wrist guard!
                for (const float side : {-1.0f, 1.0f}) {
                    accent.addArmorWedge(
                        Vector3{side * r * 1.24f, r * 0.08f, hl * 0.06f},
                        r * 0.32f, r * 1.04f, r * 0.24f, r * 0.82f,
                        b.lowerArmLen * 0.84f, side * r * 0.06f, 0.0f,
                        PI * 0.5f, 0.0f, -side * 0.10f);
                    trim.addBevelBox(
                        Vector3{side * r * 1.40f, r * 0.08f, hl * 0.06f},
                        Vector3{r * 0.10f, r * 0.20f, b.lowerArmLen * 0.72f}, 0.05f);
                }
                body.addArmorWedge(Vector3{0.0f, -r * 0.72f, -hl * 0.82f},
                                   r * 1.04f, r * 0.64f, r * 0.68f, r * 0.34f,
                                   b.lowerArmLen * 0.36f, 0.0f, -r * 0.16f,
                                   -0.28f, 0.0f, 0.0f);
            }
            if (isSmall) {
                // Machined octagonal wrist blast-collar + underside recoil piston + top bolts.
                trim.addHexDrum(Vector3{0.0f, 0.0f, hl * 0.82f},
                                r * 0.94f, r * 0.88f, b.lowerArmLen * 0.12f, 8,
                                PI * 0.5f, 0.0f, 0.0f);
                trim.addHexDrum(Vector3{0.0f, -r * 0.96f, hl * 0.04f},
                                r * 0.12f, r * 0.11f, b.lowerArmLen * 0.74f, 6,
                                PI * 0.5f, 0.0f, 0.0f);
                trim.addBevelBox(Vector3{0.0f, r * 1.18f, hl * 0.10f},
                                 Vector3{r * 0.52f, r * 0.09f, b.lowerArmLen * 0.52f}, 0.05f);
            }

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
                if (isSmall) {
                    handT.addHexDrum(Vector3{0.0f, -r * 0.10f, fz},
                                     r * 0.09f, r * 0.09f, r * 1.06f, 6,
                                     0.0f, 0.0f, PI * 0.5f);
                }
            }
            if (isSmall) {
                handT.addBevelBox(Vector3{0.0f, r * 0.24f, r * 0.52f},
                                  Vector3{r * 0.76f, r * 0.12f, r * 0.34f}, 0.05f);
            }

            lowerArm = MeshBuilder::uploadMerged({
                {&body, cBody, {}, MeshBuilder::UvRegion::ChassisMain},
                {&accent, cAccent, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&detail, cDetail, {}, MeshBuilder::UvRegion::ChassisDecor},
                {&trim, cTrim, {}, MeshBuilder::UvRegion::ChassisMain},
                {&joint, cAccent, Vector3{0.0f, 0.0f, -b.lowerArmLen * 0.5f},
                 MeshBuilder::UvRegion::ChassisDecor},
                {&jointTrim, cTrim, Vector3{0.0f, 0.0f, -b.lowerArmLen * 0.5f},
                 MeshBuilder::UvRegion::ChassisMain},
                {&handA, cAccent, Vector3{0.0f, 0.0f, b.lowerArmLen * 0.5f},
                 MeshBuilder::UvRegion::ChassisDecor},
                {&handD, cDetail, Vector3{0.0f, 0.0f, b.lowerArmLen * 0.5f},
                 MeshBuilder::UvRegion::ChassisDecor},
                {&handT, cTrim, Vector3{0.0f, 0.0f, b.lowerArmLen * 0.5f},
                 MeshBuilder::UvRegion::ChassisMain},
            });
        }

        // --- Handheld Weapons per Loadout ------------------------------------
        if (b.weaponLoadout == WeaponLoadout::DualPistols ||
            b.weaponLoadout == WeaponLoadout::TwoHandedPistol) {
            // SR2 (DualPistols) & SR1 (TwoHandedPistol): sleek razor-slanted sci-fi
            // energy handgun with angled slide, canted shroud blades, cooling
            // serrations, underbarrel capacitor wedge, and flared compensator.
            // SR1's two-handed recon handgun features a slightly longer barrel shroud.
            MeshBuilder body, accent, detail;
            const float r = b.lowerArmWidth * (isScout ? 0.66f : 0.54f);
            const float muzzleZ = b.barrelLength * (isScout ? 2.75f : 2.25f);

            // Slanted ergonomic pistol grip + flared armored magwell heel.
            detail.addArmorWedge(Vector3{0.0f, -r * 0.44f, r * 0.40f},
                                 r * 0.46f, r * 0.54f, r * 0.52f, r * 0.62f,
                                 r * 1.12f, 0.0f, r * 0.14f, -0.24f, 0.0f, 0.0f);
            accent.addArmorWedge(Vector3{0.0f, -r * 0.96f, r * 0.26f},
                                 r * 0.62f, r * 0.72f, r * 0.48f, r * 0.56f,
                                 r * 0.22f, 0.0f, r * 0.06f, -0.24f, 0.0f, 0.0f);
            // Sharp slanted forward trigger-guard blade.
            detail.addArmorWedge(Vector3{0.0f, -r * 0.18f, r * 0.86f},
                                 r * 0.30f, r * 0.56f, r * 0.18f, r * 0.34f,
                                 r * 0.22f, 0.0f, r * 0.12f, 0.22f, 0.0f, 0.0f);
            // Forward-raked sharp faceted pistol receiver / slide hull.
            body.addChamferedHull({
                {-r * 0.12f, r * 0.48f, r * 0.44f, 0.0f, 0.0f, 0.12f},
                {muzzleZ * 0.64f, r * 0.46f, r * 0.42f, 0.0f, 0.0f, 0.12f},
                {muzzleZ * 0.88f, r * 0.30f, r * 0.28f, 0.0f, 0.0f, 0.14f},
            }, Vector3{0.0f, r * 0.46f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            // Slanted angular upper slide crest tapering cleanly toward the muzzle.
            body.addArmorWedge(Vector3{0.0f, r * 0.78f, muzzleZ * 0.42f},
                               r * 0.66f, r * 0.26f, r * 0.34f, r * 0.12f,
                               muzzleZ * 0.76f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
            // Swept rear hammer/charging spur + razor top optic rail.
            accent.addArmorWedge(Vector3{0.0f, r * 0.82f, -r * 0.08f},
                                 r * 0.38f, r * 0.42f, r * 0.18f, r * 0.18f,
                                 r * 0.36f, 0.0f, -r * 0.16f, -0.45f, 0.0f, 0.0f);
            accent.addArmorWedge(Vector3{0.0f, r * 0.88f, muzzleZ * 0.44f},
                                 r * 0.36f, r * 0.16f, r * 0.20f, r * 0.10f,
                                 muzzleZ * 0.64f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
            // Slanted lateral cooling serration fins flanking both sides of the slide.
            for (const float s : {-1.0f, 1.0f}) {
                detail.addArmorWedge(
                    Vector3{s * r * 0.48f, r * 0.48f, muzzleZ * 0.46f},
                    r * 0.12f, r * 0.42f, r * 0.05f, r * 0.22f,
                    muzzleZ * 0.56f, s * r * 0.06f, 0.0f, PI * 0.5f, 0.0f, -s * 0.24f);
                // Swept rear iron-sight blade fins.
                detail.addArmorWedge(
                    Vector3{s * r * 0.24f, r * 0.94f, r * 0.22f},
                    r * 0.08f, r * 0.26f, r * 0.04f, r * 0.12f,
                    r * 0.22f, 0.0f, -r * 0.08f, -0.32f, 0.0f, 0.0f);
            }
            // Slanted underslung laser-sight / energy capacitor prow wedge.
            detail.addArmorWedge(Vector3{0.0f, r * 0.06f, muzzleZ * 0.56f},
                                 r * 0.46f, r * 0.30f, r * 0.26f, r * 0.16f,
                                 muzzleZ * 0.50f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
            // Extended hexagonal energy barrel + razor-slanted twin-prong compensator.
            detail.addHexDrum(Vector3{0.0f, r * 0.46f, muzzleZ * 0.84f},
                              r * 0.20f, r * 0.16f, muzzleZ * 0.38f, 6,
                              PI * 0.5f, 0.0f, 0.0f);
            for (const float vSide : {-1.0f, 1.0f}) {
                accent.addArmorWedge(
                    Vector3{0.0f, r * 0.46f + vSide * r * 0.24f, muzzleZ * 0.92f},
                    r * 0.48f, r * 0.16f, r * 0.26f, r * 0.07f,
                    r * 0.46f, 0.0f, vSide * r * 0.08f, PI * 0.5f, 0.0f, 0.0f);
            }

            gun = MeshBuilder::uploadMerged({
                {&body, cWeaponBody, {}}, {&accent, cWeaponAccent, {}}, {&detail, cWeaponBarrel, {}},
            });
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

            gun = MeshBuilder::uploadMerged({
                {&body, cWeaponBody, {}}, {&accent, cWeaponAccent, {}}, {&detail, cWeaponBarrel, {}},
            });
            gatlingBarrels = MeshBuilder::uploadMerged({
                {&barrelsD, cWeaponBarrel, {}}, {&barrelsA, cWeaponAccent, {}},
            });
        } else if (b.weaponLoadout == WeaponLoadout::DualRifles) {
            // Large Siege Robot: sharp slanted heavy railgun rifle held in EACH hand.
            MeshBuilder body, accent, detail;
            const float r = b.lowerArmWidth * 0.54f;
            const float muzzleZ = b.barrelLength * 4.30f;

            // Slanted pistol grip seated inside the mechanical hand.
            detail.addArmorWedge(Vector3{0.0f, -r * 0.44f, r * 0.40f},
                                 r * 0.50f, r * 0.56f, r * 0.56f, r * 0.66f,
                                 r * 1.14f, 0.0f, r * 0.16f, -0.24f, 0.0f, 0.0f);
            // Swept sharp angular rear buttstock + cheek riser extending back along forearm.
            body.addArmorWedge(Vector3{0.0f, r * 0.36f, -r * 0.96f},
                               r * 0.52f, r * 1.82f, r * 0.62f, r * 1.44f,
                               r * 0.78f, 0.0f, -r * 0.12f, 0.0f, 0.0f, 0.0f);
            accent.addArmorWedge(Vector3{0.0f, r * 0.78f, -r * 0.86f},
                                 r * 0.44f, r * 1.12f, r * 0.24f, r * 0.64f,
                                 r * 0.26f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
            // Sharp multi-plane armored rifle receiver & tapered handguard shroud.
            body.addChamferedHull({
                {-r * 0.24f, r * 0.56f, r * 0.54f, 0.0f, 0.0f, 0.12f},
                {muzzleZ * 0.58f, r * 0.52f, r * 0.48f, 0.0f, 0.0f, 0.12f},
                {muzzleZ * 0.78f, r * 0.32f, r * 0.30f, 0.0f, 0.0f, 0.14f},
            }, Vector3{0.0f, r * 0.48f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            // Slanted side heat-vent armor blades flanking the handguard.
            for (const float s : {-1.0f, 1.0f}) {
                body.addArmorWedge(
                    Vector3{s * r * 0.60f, r * 0.48f, muzzleZ * 0.44f},
                    r * 0.16f, r * 0.56f, r * 0.07f, r * 0.28f,
                    muzzleZ * 0.48f, s * r * 0.08f, 0.0f, PI * 0.5f, 0.0f, -s * 0.24f);
            }
            // Forward-raked high-capacity energy magazine cell beneath receiver.
            accent.addArmorWedge(Vector3{0.0f, -r * 0.40f, muzzleZ * 0.30f},
                                 r * 0.42f, r * 0.64f, r * 0.48f, r * 0.72f,
                                 r * 1.10f, 0.0f, r * 0.22f, 0.22f, 0.0f, 0.0f);
            // Slanted dorsal Picatinny spine + hooded combat optic scope.
            accent.addArmorWedge(Vector3{0.0f, r * 0.88f, muzzleZ * 0.34f},
                                 r * 0.48f, r * 0.20f, r * 0.28f, r * 0.10f,
                                 muzzleZ * 0.64f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
            detail.addHexDrum(Vector3{0.0f, r * 1.14f, muzzleZ * 0.22f},
                              r * 0.28f, r * 0.34f, muzzleZ * 0.30f, 6,
                              PI * 0.5f, 0.0f, 0.0f);
            body.addArmorWedge(Vector3{0.0f, r * 1.38f, muzzleZ * 0.24f},
                               r * 0.42f, r * 0.14f, r * 0.22f, r * 0.08f,
                               muzzleZ * 0.28f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
            // Tapered razor-edged twin accelerator rail blades + central hex barrel + finned muzzle brake.
            for (const float vSide : {-1.0f, 1.0f}) {
                accent.addArmorWedge(
                    Vector3{0.0f, r * 0.48f + vSide * r * 0.30f, muzzleZ * 0.76f},
                    r * 0.46f, r * 0.20f, r * 0.22f, r * 0.08f,
                    muzzleZ * 0.50f, 0.0f, -vSide * r * 0.08f, PI * 0.5f, 0.0f, 0.0f);
            }
            detail.addHexDrum(Vector3{0.0f, r * 0.48f, muzzleZ * 0.78f},
                              r * 0.22f, r * 0.18f, muzzleZ * 0.46f, 6,
                              PI * 0.5f, 0.0f, 0.0f);
            detail.addArmorWedge(Vector3{0.0f, r * 0.48f, muzzleZ * 0.94f},
                                 r * 0.72f, r * 0.82f, r * 0.46f, r * 0.52f,
                                 muzzleZ * 0.12f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);

            gun = MeshBuilder::uploadMerged({
                {&body, cWeaponBody, {}}, {&accent, cWeaponAccent, {}}, {&detail, cWeaponBarrel, {}},
            });
        }
        if (b.weaponLoadout == WeaponLoadout::TwoHandedRifle ||
            b.robotClass == RobotClass::Standard ||
            b.robotClass == RobotClass::ScoutSR1) {
            // Two-handed razor-slanted precision railgun rifle (Medium Heavy AI +
            // equippable by Standard player mech): centered on rear pistol grip (z = 0).
            MeshBuilder body, accent, detail;
            const float r = b.lowerArmWidth * 0.54f;
            const float foregripZ = b.lowerArmLen * 1.02f;
            const float muzzleZ = b.lowerArmLen * 2.48f;

            // Slanted rear pistol grip + flared magwell base.
            detail.addArmorWedge(Vector3{0.0f, -r * 0.34f, 0.0f},
                                 r * 0.44f, r * 0.52f, r * 0.52f, r * 0.62f,
                                 r * 1.18f, 0.0f, r * 0.18f, -0.26f, 0.0f, 0.0f);
            // Swept angular shoulder buttstock + raised slanted cheek-rest & buttpad spur.
            body.addArmorWedge(Vector3{0.0f, r * 0.26f, -b.lowerArmLen * 0.58f},
                               r * 0.52f, b.lowerArmLen * 1.06f,
                               r * 0.64f, b.lowerArmLen * 0.86f,
                               r * 0.96f, 0.0f, -r * 0.12f, 0.0f, 0.0f, 0.0f);
            accent.addArmorWedge(Vector3{0.0f, r * 0.76f, -b.lowerArmLen * 0.56f},
                                 r * 0.46f, b.lowerArmLen * 0.66f,
                                 r * 0.24f, b.lowerArmLen * 0.38f,
                                 r * 0.26f);
            detail.addArmorWedge(Vector3{0.0f, r * 0.22f, -b.lowerArmLen * 1.08f},
                                 r * 0.64f, r * 0.28f, r * 0.46f, r * 0.18f,
                                 r * 1.14f, 0.0f, -r * 0.08f, -0.14f, 0.0f, 0.0f);
            // Main faceted sharp-tapered rifle receiver + forward handguard shroud.
            body.addChamferedHull({
                {-b.lowerArmLen * 0.18f, r * 0.58f, r * 0.60f, 0.0f, 0.0f, 0.12f},
                {muzzleZ * 0.54f, r * 0.54f, r * 0.52f, 0.0f, 0.0f, 0.12f},
                {muzzleZ * 0.76f, r * 0.34f, r * 0.32f, 0.0f, 0.0f, 0.14f},
            }, Vector3{0.0f, r * 0.46f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            // Slanted side heat-dissipation armor shrouds flanking the receiver.
            for (const float s : {-1.0f, 1.0f}) {
                body.addArmorWedge(
                    Vector3{s * r * 0.60f, r * 0.46f, muzzleZ * 0.42f},
                    r * 0.16f, r * 0.56f, r * 0.06f, r * 0.26f,
                    muzzleZ * 0.48f, s * r * 0.08f, 0.0f, PI * 0.5f, 0.0f, -s * 0.26f);
            }
            // Angled sharp tactical foregrip underneath handguard (left hand grips here).
            detail.addArmorWedge(Vector3{0.0f, -r * 0.26f, foregripZ},
                                 r * 0.40f, r * 0.46f, r * 0.48f, r * 0.56f,
                                 r * 0.96f, 0.0f, -r * 0.14f, 0.20f, 0.0f, 0.0f);
            // Forward-canted energy magazine ahead of trigger guard.
            accent.addArmorWedge(Vector3{0.0f, -r * 0.42f, foregripZ * 0.52f},
                                 r * 0.44f, r * 0.66f, r * 0.50f, r * 0.74f,
                                 r * 1.12f, 0.0f, r * 0.22f, 0.22f, 0.0f, 0.0f);
            // Slanted dorsal rail + hooded sniper optic scope + angled sunshade visor.
            accent.addArmorWedge(Vector3{0.0f, r * 0.88f, muzzleZ * 0.30f},
                                 r * 0.48f, r * 0.22f, r * 0.28f, r * 0.10f,
                                 muzzleZ * 0.58f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
            detail.addHexDrum(Vector3{0.0f, r * 1.18f, muzzleZ * 0.18f},
                              r * 0.32f, r * 0.38f, muzzleZ * 0.32f, 6,
                              PI * 0.5f, 0.0f, 0.0f);
            body.addArmorWedge(Vector3{0.0f, r * 1.44f, muzzleZ * 0.22f},
                               r * 0.46f, r * 0.14f, r * 0.22f, r * 0.08f,
                               muzzleZ * 0.28f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
            // Razor-tapered upper & lower electromagnetic accelerator rail blades +
            // central hex barrel + slanted wing muzzle brake.
            for (const float vSide : {-1.0f, 1.0f}) {
                accent.addArmorWedge(
                    Vector3{0.0f, r * 0.46f + vSide * r * 0.30f, muzzleZ * 0.74f},
                    r * 0.46f, r * 0.20f, r * 0.20f, r * 0.08f,
                    muzzleZ * 0.52f, 0.0f, -vSide * r * 0.08f, PI * 0.5f, 0.0f, 0.0f);
            }
            detail.addHexDrum(Vector3{0.0f, r * 0.46f, muzzleZ * 0.76f},
                              r * 0.24f, r * 0.18f, muzzleZ * 0.48f, 6,
                              PI * 0.5f, 0.0f, 0.0f);
            detail.addArmorWedge(Vector3{0.0f, r * 0.46f, muzzleZ * 0.95f},
                                 r * 0.74f, r * 0.84f, r * 0.44f, r * 0.50f,
                                 muzzleZ * 0.11f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);

            twoHandRifle = MeshBuilder::uploadMerged({
                {&body, cWeaponBody, {}}, {&accent, cWeaponAccent, {}}, {&detail, cWeaponBarrel, {}},
            });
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

            shoulderCannon = MeshBuilder::uploadMerged({
                {&body, cWeaponBody, {}}, {&accent, cWeaponAccent, {}}, {&detail, cWeaponBarrel, {}},
            });
        }

        // --- Left-Shoulder Mounted Laser Rifle (MR1 Scout & MR3 Heavy Medium) ---
        if (b.shoulderLaserLeft) {
            MeshBuilder body, accent, detail;
            const float r = b.lowerArmWidth * 0.40f;
            const float len = b.barrelLength * 3.85f;
            // Cantilevered shoulder mounting pylon & recoil saddle bolted to left pauldron.
            detail.addArmorWedge(Vector3{0.0f, -r * 1.02f, -len * 0.06f},
                                 r * 0.86f, len * 0.24f, r * 0.56f, len * 0.16f,
                                 r * 1.08f, 0.0f, len * 0.03f, -0.16f, 0.0f, 0.0f);
            detail.addBevelBox(Vector3{0.0f, -r * 1.48f, -len * 0.06f},
                               Vector3{r * 1.08f, r * 0.22f, len * 0.28f}, 0.08f);
            // Long sleek laser rifle receiver + rear energy capacitor block.
            body.addChamferedHull({
                {-len * 0.34f, r * 0.82f, r * 0.78f, 0.0f, 0.0f, 0.12f},
                { len * 0.26f, r * 0.90f, r * 0.84f, 0.0f, 0.0f, 0.12f},
                { len * 0.56f, r * 0.60f, r * 0.56f, 0.0f, 0.0f, 0.14f},
            }, Vector3{0.0f, 0.0f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            // Dorsal optical rail & target-acquisition scope hood.
            accent.addArmorWedge(Vector3{0.0f, r * 0.98f, len * 0.08f},
                                 r * 0.64f, r * 0.30f, r * 0.32f, r * 0.14f,
                                 len * 0.56f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
            // Parallel accelerator focus rails flanking the long fluted laser barrel.
            for (const float vSide : {-1.0f, 1.0f}) {
                accent.addBevelBox(
                    Vector3{0.0f, vSide * r * 0.40f, len * 0.62f},
                    Vector3{r * 0.42f, r * 0.22f, len * 0.78f}, 0.08f);
            }
            // Fluted precision hexagonal laser rifle barrel + sharp muzzle emitter shroud.
            detail.addHexDrum(Vector3{0.0f, 0.0f, len * 0.58f},
                              r * 0.36f, r * 0.30f, len * 0.96f, 6,
                              PI * 0.5f, 0.0f, 0.0f);
            detail.addBevelBox(Vector3{0.0f, 0.0f, len * 1.02f},
                               Vector3{r * 0.78f, r * 0.92f, len * 0.14f}, 0.08f);

            shoulderLaserRifle = MeshBuilder::uploadMerged({
                {&body, cWeaponBody, {}}, {&accent, cWeaponAccent, {}}, {&detail, cWeaponBarrel, {}},
            });
        }

        // --- Visible Shoulder-Mounted Rocket Launcher (Player, SR1, Medium & Large) ---
        {
            MeshBuilder body, accent, detail, warhead;
            const float r = b.lowerArmWidth * (isScout ? 0.54f : 0.42f);
            const float len = b.barrelLength * 3.10f;

            // Sturdy swept angled mounting pylon bolted down to the shoulder pauldron.
            detail.addArmorWedge(Vector3{0.0f, -r * 1.05f, -len * 0.04f},
                                 r * 0.88f, len * 0.28f, r * 0.54f, len * 0.16f,
                                 r * 1.14f, 0.0f, len * 0.04f, -0.18f, 0.0f, 0.0f);
            detail.addBevelBox(Vector3{0.0f, -r * 1.52f, -len * 0.04f},
                               Vector3{r * 1.12f, r * 0.24f, len * 0.32f}, 0.08f);

            // Razor-slanted stealth armored rocket pod casing.
            body.addChamferedHull({
                {-len * 0.38f, r * 0.92f, r * 0.88f, 0.0f, 0.0f, 0.14f},
                {len * 0.24f, r * 1.06f, r * 0.98f, 0.0f, 0.0f, 0.14f},
                {len * 0.68f, r * 0.78f, r * 0.74f, 0.0f, 0.0f, 0.16f},
            }, Vector3{0.0f, 0.0f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);

            // Swept dorsal stealth recoil-armor cowl + forward targeting wedge.
            body.addArmorWedge(Vector3{0.0f, r * 1.02f, len * 0.06f},
                               r * 1.62f, r * 0.36f, r * 0.88f, r * 0.18f,
                               len * 0.72f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);

            // Slanted side wing-guard blades & dorsal targeting lock-on fin.
            for (const float sSide : {-1.0f, 1.0f}) {
                accent.addArmorWedge(
                    Vector3{sSide * r * 1.06f, -r * 0.04f, len * 0.18f},
                    r * 0.24f, r * 0.86f, r * 0.08f, r * 0.42f,
                    len * 0.64f, sSide * r * 0.14f, 0.0f, PI * 0.5f, 0.0f, -sSide * 0.28f);
            }
            accent.addArmorWedge(Vector3{0.0f, r * 1.24f, len * 0.24f},
                                 r * 0.38f, r * 0.28f, r * 0.16f, r * 0.10f,
                                 len * 0.50f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);

            // Heavy hexagonal launch tube + slanted front nozzle-hood blades.
            detail.addHexDrum(Vector3{0.0f, 0.0f, len * 0.46f},
                              r * 0.62f, r * 0.56f, len * 0.84f, 6,
                              PI * 0.5f, 0.0f, 0.0f);
            for (const float vSide : {-1.0f, 1.0f}) {
                detail.addArmorWedge(
                    Vector3{0.0f, vSide * r * 0.68f, len * 0.84f},
                    r * 0.92f, r * 0.16f, r * 0.52f, r * 0.07f,
                    len * 0.24f, 0.0f, -vSide * r * 0.12f, PI * 0.5f, 0.0f, 0.0f);
            }
            // Flared angular front launch nozzle collar & rear blast-vent cone.
            detail.addHexDrum(Vector3{0.0f, 0.0f, len * 0.88f},
                              r * 0.62f, r * 0.78f, len * 0.12f, 6,
                              PI * 0.5f, 0.0f, 0.0f);
            detail.addHexDrum(Vector3{0.0f, 0.0f, -len * 0.44f},
                              r * 0.74f, r * 0.46f, len * 0.22f, 6,
                              PI * 0.5f, 0.0f, 0.0f);

            // Loaded razor-pointed finned missile warhead seated right inside the nozzle.
            warhead.addHexDrum(Vector3{0.0f, 0.0f, len * 0.90f},
                               r * 0.44f, r * 0.06f, len * 0.28f, 6,
                               PI * 0.5f, 0.0f, 0.0f);
            for (const float fSide : {-1.0f, 1.0f}) {
                warhead.addArmorWedge(
                    Vector3{fSide * r * 0.34f, 0.0f, len * 0.82f},
                    r * 0.08f, r * 0.34f, r * 0.04f, r * 0.14f,
                    len * 0.16f, fSide * r * 0.08f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
            }

            shoulderRocketEmpty = MeshBuilder::uploadMerged({
                {&body, cWeaponBody, {}}, {&accent, cWeaponAccent, {}}, {&detail, cWeaponBarrel, {}},
            });
            shoulderRocketLoaded = MeshBuilder::uploadMerged({
                {&body, cWeaponBody, {}}, {&accent, cWeaponAccent, {}}, {&detail, cWeaponBarrel, {}},
                {&warhead, cWeaponWarhead, {}},
            });
        }

        // --- Visible Forward-Pointing 3-Cell Shoulder-Mounted Homing Missile Pod ---
        {
            MeshBuilder body, accent, detail, warhead, sensor;
            const float r = b.lowerArmWidth * (isScout ? 0.56f : 0.45f);
            const float len = b.barrelLength * 3.05f;
            const Color cMissileTip = ColorHex(0xd82834);
            const Color cSeekerRed  = ColorHex(0xff3444);

            // Angled heavy mounting pylon bolted onto the shoulder pauldron.
            detail.addArmorWedge(Vector3{0.0f, -r * 1.12f, -len * 0.04f},
                                 r * 0.92f, len * 0.28f, r * 0.56f, len * 0.16f,
                                 r * 1.16f, 0.0f, len * 0.04f, -0.18f, 0.0f, 0.0f);
            detail.addBevelBox(Vector3{0.0f, -r * 1.56f, -len * 0.04f},
                               Vector3{r * 1.16f, r * 0.24f, len * 0.34f}, 0.08f);

            // Sleek chamfered trapezoidal 3-cell armored missile pod casing pointing +Z.
            body.addBevelBox(Vector3{0.0f, r * 0.04f, len * 0.12f},
                             Vector3{r * 2.15f, r * 1.88f, len * 0.96f}, 0.12f);
            // Sloped dorsal stealth armor cowl + recessed exhaust louver block at rear.
            body.addArmorWedge(Vector3{0.0f, r * 1.10f, len * 0.10f},
                               r * 1.86f, r * 0.34f, r * 1.10f, r * 0.16f,
                               len * 0.78f, 0.0f, 0.0f, PI * 0.5f, 0.0f, 0.0f);
            detail.addBevelBox(Vector3{0.0f, r * 0.04f, -len * 0.40f},
                               Vector3{r * 1.82f, r * 1.48f, len * 0.16f}, 0.08f);

            // Side laser-designator lock-on targeting pod + crimson optic lens.
            for (const float sSide : {-1.0f, 1.0f}) {
                accent.addArmorWedge(
                    Vector3{sSide * r * 1.18f, 0.0f, len * 0.18f},
                    r * 0.22f, r * 0.96f, r * 0.08f, r * 0.48f,
                    len * 0.66f, sSide * r * 0.10f, 0.0f, PI * 0.5f, 0.0f, -sSide * 0.22f);
            }
            detail.addBevelBox(Vector3{0.0f, r * 1.32f, len * 0.34f},
                               Vector3{r * 0.58f, r * 0.34f, len * 0.34f}, 0.08f);
            sensor.addBevelBox(Vector3{0.0f, r * 1.32f, len * 0.52f},
                               Vector3{r * 0.42f, r * 0.20f, len * 0.06f}, 0.04f);

            // 3 distinct forward-pointing triangular-cluster missile launch cells
            // (tube 0 = lower-left, tube 1 = top-center, tube 2 = lower-right).
            const Vector2 tubeOffs[3] = {
                {-r * 0.52f, -r * 0.38f},
                { 0.0f,       r * 0.46f},
                { r * 0.52f, -r * 0.38f},
            };
            for (const Vector2& to : tubeOffs) {
                // Dark cylindrical launch barrel lip extending cleanly out the front face.
                detail.addHexDrum(Vector3{to.x, to.y, len * 0.56f},
                                  r * 0.38f, r * 0.42f, len * 0.36f, 6,
                                  PI * 0.5f, 0.0f, 0.0f);
                // Loaded crimson-tipped homing missile warhead protruding forward.
                warhead.addHexDrum(Vector3{to.x, to.y, len * 0.78f},
                                   r * 0.26f, r * 0.04f, len * 0.26f, 6,
                                   PI * 0.5f, 0.0f, 0.0f);
            }

            shoulderMissileEmpty = MeshBuilder::uploadMerged({
                {&body, cWeaponBody, {}}, {&accent, cWeaponAccent, {}},
                {&detail, cWeaponBarrel, {}}, {&sensor, cSeekerRed, {}},
            });
            shoulderMissileLoaded = MeshBuilder::uploadMerged({
                {&body, cWeaponBody, {}}, {&accent, cWeaponAccent, {}},
                {&detail, cWeaponBarrel, {}}, {&sensor, cSeekerRed, {}},
                {&warhead, cMissileTip, {}},
            });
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

            artillery = MeshBuilder::uploadMerged({
                {&body, cWeaponBody, {}}, {&accent, cWeaponAccent, {}}, {&detail, cWeaponBarrel, {}},
            });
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

            turretBase = MeshBuilder::uploadMerged({{&baseD, cWeaponBarrel, {}}});
            turretHead = MeshBuilder::uploadMerged({
                {&body, cWeaponBody, {}}, {&accent, cWeaponAccent, {}}, {&detail, cWeaponBarrel, {}},
            });
            turretOptic = optic.upload();
        }

        shieldShell = MeshBuilder::makeShieldShellMesh();
    }

    ~SharedMeshes() {
        auto freeMesh = [](Mesh& m) {
            if (m.vertexCount > 0 || m.vaoId != 0 || m.vboId != nullptr) {
                deferUnloadMesh(m);
            }
        };
        freeMesh(thigh);
        freeMesh(shin);
        freeMesh(foot);
        freeMesh(torsoBottom);
        freeMesh(torsoTop);
        freeMesh(head);
        freeMesh(visor);
        freeMesh(upperArm);
        freeMesh(lowerArm);
        freeMesh(gun);
        freeMesh(gatlingBarrels);
        freeMesh(twoHandRifle);
        freeMesh(shoulderCannon);
        freeMesh(shoulderLaserRifle);
        freeMesh(shoulderRocketEmpty);
        freeMesh(shoulderRocketLoaded);
        freeMesh(shoulderMissileEmpty);
        freeMesh(shoulderMissileLoaded);
        freeMesh(artillery);
        freeMesh(turretBase);
        freeMesh(turretHead);
        freeMesh(turretOptic);
        freeMesh(shieldShell);
    }

    SharedMeshes(const SharedMeshes&) = delete;
    SharedMeshes& operator=(const SharedMeshes&) = delete;

    static std::unordered_map<uint64_t, std::shared_ptr<SharedMeshes>>& processCache() {
        static std::unordered_map<uint64_t, std::shared_ptr<SharedMeshes>> cache;
        return cache;
    }

    static std::shared_ptr<SharedMeshes> acquire(const RobotBuild& build) {
        auto& cache = processCache();
        const uint64_t key =
            (static_cast<uint64_t>(static_cast<int>(build.robotClass)) << 48) |
            (static_cast<uint64_t>(build.colors.body & 0xFFFFFFu) << 24) |
            static_cast<uint64_t>(build.colors.accent & 0xFFFFFFu);
        auto it = cache.find(key);
        if (it != cache.end() && it->second) {
            return it->second;
        }
        auto shared = std::make_shared<SharedMeshes>(build);
        cache[key] = shared;
        return shared;
    }

    static void releaseAll() {
        processCache().clear();
    }
};

RobotBuild standardBuild() {
    RobotBuild build{};
    build.robotClass = RobotClass::Standard;
    build.weaponLoadout = WeaponLoadout::DualPistols;
    build.partNames = chassisPartNamesFor(RobotClass::Standard);
    build.dashPart = dashPartSpecSR2();
    build.weaponRange = 200.0f;
    build.weaponDamage = 5.0f;
    scaleSkeleton(build, 2.13f);  // top of head ~ level-3 floor (6.84u)
    return build;
}

RobotBuild scoutSR1Build() {
    RobotBuild build{};
    build.robotClass = RobotClass::ScoutSR1;
    build.weaponLoadout = WeaponLoadout::TwoHandedPistol;
    build.partNames = chassisPartNamesFor(RobotClass::ScoutSR1);
    build.dashPart = dashPartSpecSR1();
    build.colors.body = 0x1b222c;    // deep stealth obsidian-titanium
    build.colors.accent = 0xf0a830;  // recon amber-gold trim

    // SR1 Stats: -30% health & shields, +30% speed / dash energy / jumpjet fuel,
    // same main energy level (shared MK-I FUSION CORE reactor with SR2).
    build.torsoHealth = kRobotTorsoHealth * 0.70f;
    build.headHealth = robotVitals::kHeadHealth * 0.70f;
    build.armHealth = robotVitals::kArmHealth * 0.70f;
    build.legHealth = robotVitals::kLegHealth * 0.70f;
    build.shield = kRobotShield * 0.70f;
    build.speed = kRobotBaseSpeed * 1.30f;
    build.maxDashFuel = robotMove::kDashFuelMax * 1.30f;
    build.maxJumpjetFuel = robotMove::kJumpjetFuelMax * 1.30f;
    build.maxEnergy = kLaserEnergyMax;
    build.energyRegen = kLaserEnergyRegen;
    build.weaponRange = 200.0f;
    build.weaponDamage = 5.0f;
    build.shoulderRocketLeft = true;  // Left-shoulder mounted rocket launcher!

    // Thinner, narrower recon proportions at the same small-robot height class.
    build.legOffsetX = 0.29f;
    build.thighWidth = 0.27f;
    build.shinWidth = 0.22f;
    build.footWidth = 0.26f;
    build.footLength = 0.74f;
    build.torsoWidth = 0.66f;
    build.torsoDepth = 0.42f;
    build.torsoTopWidth = 0.74f;
    build.torsoTopDepth = 0.46f;
    build.shoulderX = 0.48f;
    build.upperArmWidth = 0.20f;
    build.lowerArmWidth = 0.18f;
    build.headWidth = 0.31f;
    build.headHeight = 0.38f;
    build.headDepth = 0.56f;
    build.radius = kRobotRadius * 0.84f;

    scaleSkeleton(build, 2.13f);
    return build;
}

RobotBuild smallSR3Build() {
    RobotBuild build{};
    build.robotClass = RobotClass::SmallSR3;
    build.weaponLoadout = WeaponLoadout::DualPistols;
    build.partNames = chassisPartNamesFor(RobotClass::Standard);
    build.partNames.designation = "SR3";
    build.dashPart = dashPartSpecSR3();
    build.colors.body = 0x262c22;    // heavy dark olive-titanium plating
    build.colors.accent = 0xe8642cu; // siege amber-crimson trim

    // SR3 Heavy Small stats vs SR2: +30% HP & shields, -30% speed, dash energy & dash distance.
    build.torsoHealth = kRobotTorsoHealth * 1.30f;
    build.headHealth = robotVitals::kHeadHealth * 1.30f;
    build.armHealth = robotVitals::kArmHealth * 1.30f;
    build.legHealth = robotVitals::kLegHealth * 1.30f;
    build.shield = kRobotShield * 1.30f;
    build.speed = kRobotBaseSpeed * 0.70f;
    build.maxDashFuel = robotMove::kDashFuelMax * 0.70f;
    build.maxJumpjetFuel = robotMove::kJumpjetFuelMax;
    build.weaponRange = 200.0f;
    build.weaponDamage = 5.0f;
    // Dual forward-pointing shoulder-mounted homing missile launchers on BOTH shoulders!
    build.shoulderRocketRight = false;
    build.shoulderRocketLeft = false;
    build.shoulderMissileRight = true;
    build.shoulderMissileLeft = true;

    // Heavier, wider armored silhouette at the small-robot height class.
    build.legOffsetX = 0.44f;
    build.thighWidth = 0.45f;
    build.shinWidth = 0.36f;
    build.footWidth = 0.40f;
    build.torsoWidth = 1.06f;
    build.torsoDepth = 0.64f;
    build.torsoTopWidth = 1.20f;
    build.torsoTopDepth = 0.68f;
    build.shoulderX = 0.74f;
    build.upperArmWidth = 0.34f;
    build.lowerArmWidth = 0.30f;
    build.headWidth = 0.42f;
    build.headDepth = 0.56f;
    build.radius = kRobotRadius * 1.12f;

    scaleSkeleton(build, 2.13f);
    return build;
}

RobotBuild heavyBuild() {
    RobotBuild build;
    build.robotClass = RobotClass::Heavy;
    build.weaponLoadout = WeaponLoadout::TwoHandedRifle;
    build.dashPart = dashPartSpecSR2();  // Medium uses the SR2 Dash Drive
    build.weaponRange = 350.0f;
    build.weaponDamage = 8.0f;
    build.shoulderRocketRight = true;  // Right-shoulder mounted rocket pod!
    build.colors.body = 0x362a1d;    // dark burnished bronze steel
    build.colors.accent = 0xff7a2f;  // ember orange

    // 30% more health/shield, 30% less speed.
    build.speed = kRobotBaseSpeed * 0.7f;
    build.torsoHealth = kRobotTorsoHealth * 1.3f;
    build.headHealth = robotVitals::kHeadHealth * 1.3f;
    build.armHealth = robotVitals::kArmHealth * 1.3f;
    build.legHealth = robotVitals::kLegHealth * 1.3f;
    build.shield = kRobotShield * 1.3f;

    // Tall, sleek, athletic Medium assault-mech proportions (less squat:
    // longer striding legs, trimmer V-tapered waist-to-shoulder carapace,
    // agile silhouette ~10.55u tall so it clears all 12.2u interior ceilings).
    build.legHeight = 1.54f;
    build.legOffsetX = 0.44f;
    build.thighLen = 0.70f;
    build.thighWidth = 0.42f;
    build.shinLen = 0.62f;
    build.shinWidth = 0.35f;
    build.footWidth = 0.40f;
    build.footHeight = 0.22f;
    build.footLength = 0.86f;
    build.footForward = 0.16f;
    build.torsoBottomHeight = 0.52f;
    build.torsoTopHeight = 0.90f;
    build.torsoWidth = 1.12f;
    build.torsoDepth = 0.72f;
    build.torsoTopWidth = 1.28f;
    build.torsoTopDepth = 0.76f;
    build.shoulderX = 0.74f;
    build.shoulderY = 2.66f;
    build.shoulderZ = 0.14f;
    build.upperArmLen = 0.78f;
    build.upperArmWidth = 0.30f;
    build.lowerArmLen = 0.72f;
    build.lowerArmWidth = 0.27f;
    build.barrelLength = 0.26f;
    build.headWidth = 0.46f;
    build.headHeight = 0.37f;
    build.headDepth = 0.62f;
    build.bird = true;

    build.radius = kRobotRadius * 1.22f;
    build.torsoBottomY = build.legHeight + build.torsoBottomHeight * 0.5f;
    build.torsoTopY = build.legHeight + build.torsoBottomHeight +
                      build.torsoTopHeight * 0.5f;
    build.headY = build.legHeight + build.torsoBottomHeight + build.torsoTopHeight +
                  0.06f + build.headHeight * 0.5f;
    build.eyeHeight = build.headY;
    const float unscaledTop = build.headY + build.headHeight * 0.5f + 0.30f;
    scaleSkeleton(build, 10.55f / unscaledTop);
    return build;
}

RobotBuild mediumMR1Build() {
    // MR1 Medium Scout: +30% speed, dash energy & dash distance, -30% HP & shield vs MR2,
    // equipped with a laser rifle + left-shoulder mounted laser rifle!
    RobotBuild build = heavyBuild();
    const RobotBuild mr2 = heavyBuild();
    build.robotClass = RobotClass::MediumMR1;
    build.weaponLoadout = WeaponLoadout::TwoHandedRifle;
    build.dashPart = dashPartSpecMR1();
    build.colors.body = 0x1a2a36;    // sleek dark slate-teal recon alloy
    build.colors.accent = 0x42e2ffu; // crisp cyan recon trim

    build.speed = mr2.speed * 1.30f;
    build.maxDashFuel = mr2.maxDashFuel * 1.30f;
    build.torsoHealth = mr2.torsoHealth * 0.70f;
    build.headHealth = mr2.headHealth * 0.70f;
    build.armHealth = mr2.armHealth * 0.70f;
    build.legHealth = mr2.legHealth * 0.70f;
    build.shield = mr2.shield * 0.70f;
    build.shoulderRocketRight = false;
    build.shoulderRocketLeft = false;
    build.shoulderLaserLeft = true;

    // Leaner, sleeker recon medium frame at the same medium height class.
    build.torsoWidth *= 0.84f;
    build.torsoDepth *= 0.86f;
    build.torsoTopWidth *= 0.86f;
    build.torsoTopDepth *= 0.86f;
    build.shoulderX *= 0.88f;
    build.thighWidth *= 0.84f;
    build.shinWidth *= 0.84f;
    build.upperArmWidth *= 0.86f;
    build.lowerArmWidth *= 0.86f;
    build.radius *= 0.90f;
    return build;
}

RobotBuild mediumMR3Build() {
    // MR3 Medium Heavy: -30% speed, dash energy & dash distance, +30% HP & shield vs MR2,
    // equipped with a laser rifle + left-shoulder mounted laser rifle + right-shoulder rocket!
    RobotBuild build = heavyBuild();
    const RobotBuild mr2 = heavyBuild();
    build.robotClass = RobotClass::MediumMR3;
    build.weaponLoadout = WeaponLoadout::TwoHandedRifle;
    build.dashPart = dashPartSpecMR3();
    build.colors.body = 0x2c2220;    // heavy dark gunmetal-iron siege armor
    build.colors.accent = 0xf24e2cu; // crimson-amber heavy assault trim

    build.speed = mr2.speed * 0.70f;
    build.maxDashFuel = mr2.maxDashFuel * 0.70f;
    build.torsoHealth = mr2.torsoHealth * 1.30f;
    build.headHealth = mr2.headHealth * 1.30f;
    build.armHealth = mr2.armHealth * 1.30f;
    build.legHealth = mr2.legHealth * 1.30f;
    build.shield = mr2.shield * 1.30f;
    build.shoulderRocketRight = true;
    build.shoulderRocketLeft = false;
    build.shoulderLaserLeft = true;

    // Broader, heavier armored medium assault silhouette.
    build.torsoWidth *= 1.16f;
    build.torsoDepth *= 1.14f;
    build.torsoTopWidth *= 1.16f;
    build.torsoTopDepth *= 1.14f;
    build.shoulderX *= 1.12f;
    build.thighWidth *= 1.16f;
    build.shinWidth *= 1.14f;
    build.upperArmWidth *= 1.14f;
    build.lowerArmWidth *= 1.12f;
    build.radius *= 1.10f;
    return build;
}

RobotBuild largeBuild() {
    RobotBuild build{};
    build.robotClass = RobotClass::Large;
    build.weaponLoadout = WeaponLoadout::DualRifles;
    build.dashPart = dashPartSpecSR2();  // Large uses the SR2 Dash Drive
    build.weaponRange = 350.0f;
    build.weaponDamage = 8.0f;
    build.colors.body = 0x181d25;    // deep armored dark charcoal titanium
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
    build.thighLen = 0.65f;
    build.thighWidth = 0.48f;
    build.shinLen = 0.55f;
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
    build.headWidth = 0.48f;
    build.headHeight = 0.38f;
    build.headDepth = 0.60f;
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
    build.dashPart = dashPartSpecNone();  // Titan class cannot dash
    build.maxDashFuel = 0.0f;
    build.weaponRange = 300.0f;      // 300u dual rotary laser gatling guns
    build.weaponDamage = 1.25f;      // 100 shots/sec combined rapid laser stream
    build.colors.body = 0x12151d;    // deep obsidian-black warlord steel
    build.colors.accent = 0xe23224;  // crimson-vermilion siege trim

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
    weaponMaterial_ = LoadMaterialDefault();
    accentMaterial_ = LoadMaterialDefault();

    // Visor/eyes: separate material so AI rigs can glow red while the accent
    // stays their team paint. Defaults to the accent color (player rigs).
    visorColor_ = baseAccent_;
    visorMaterial_ = LoadMaterialDefault();
    visorMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = visorColor_;

    // Cached polished blued-gunmetal / machined-steel detail material so gun
    // barrels, receivers, pistons, and actuators gleam cleanly under shiny PBR.
    detailMaterial_ = LoadMaterialDefault();
    detailMaterial_.maps[MATERIAL_MAP_DIFFUSE].color =
        build_.bird ? ColorHex(0x6c5842) : ColorHex(0x4e5d74);

    // Cached translucent shield hit overlay material.
    shieldMaterial_ = LoadMaterialDefault();
    shieldMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = Color{0, 255, 100, 180};
    shieldMaterialLoaded_ = true;

    // Defer SharedMeshes::acquire() until prewarmMeshes() or first draw so
    // callers that set team/AI palette colors via setColors() right after
    // construction never build and upload throwaway default-color GPU meshes!
}

void RobotRig::ensureMeshes() const {
    if (!meshes_) {
        meshes_ = SharedMeshes::acquire(build_);
    }
}

void RobotRig::prewarmMeshes() const {
    ensureMeshes();
}

void RobotRig::releaseProcessCache() {
    SharedMeshes::releaseAll();
}

RobotRig::~RobotRig() { unload(); }

void RobotRig::setShader(const Shader& shader) {
    bodyMaterial_.shader = shader;
    weaponMaterial_.shader = shader;
    accentMaterial_.shader = shader;
    detailMaterial_.shader = shader;
    shieldMaterial_.shader = shader;
    visorMaterial_.shader = shader;
    useVertexColorLoc_ = GetShaderLocation(shader, "useVertexColor");
    matModelLoc_ = shader.locs != nullptr ? shader.locs[SHADER_LOC_MATRIX_MODEL] : -1;
    matViewLoc_ = shader.locs != nullptr ? shader.locs[SHADER_LOC_MATRIX_VIEW] : -1;
    matProjLoc_ = shader.locs != nullptr ? shader.locs[SHADER_LOC_MATRIX_PROJECTION] : -1;
    colDiffuseLoc_ = shader.locs != nullptr ? shader.locs[SHADER_LOC_COLOR_DIFFUSE] : -1;
    mapDiffuseLoc_ = shader.locs != nullptr ? shader.locs[SHADER_LOC_MAP_DIFFUSE] : -1;
}

void RobotRig::setMetalTexture(const Texture2D& texture, const Texture2D* normalTexture) {
    if (texture.id != 0) {
        bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = texture;
        accentMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = texture;
        detailMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = texture;
    }
    if (normalTexture != nullptr && normalTexture->id != 0) {
        robotNormalTexId_ = normalTexture->id;
    }
}

void RobotRig::setWeaponTexture(const Texture2D& texture, const Texture2D* normalTexture) {
    if (texture.id != 0) {
        weaponMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = texture;
    }
    if (normalTexture != nullptr && normalTexture->id != 0) {
        weaponNormalTexId_ = normalTexture->id;
    }
}

void RobotRig::setColors(unsigned int body, unsigned int accent) {
    const bool changed = (build_.colors.body != body || build_.colors.accent != accent);
    build_.colors.body = body;
    build_.colors.accent = accent;
    baseBody_ = ColorHex(body);
    baseAccent_ = ColorHex(accent);
    if (changed) {
        meshes_.reset();  // lazily acquired from strong process cache on prewarm/draw
    }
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
    weaponMaterial_.shader = defaultShader_;
    accentMaterial_.shader = defaultShader_;
    detailMaterial_.shader = defaultShader_;
    visorMaterial_.shader = defaultShader_;
    bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id = defaultTextureId;
    weaponMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id = defaultTextureId;
    accentMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id = defaultTextureId;
    detailMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id = defaultTextureId;
    UnloadMaterial(bodyMaterial_);
    UnloadMaterial(weaponMaterial_);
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
    const float yOff = rig.effectiveVisualYOffset();
    const Vector3 base = Vector3{rig.position.x, rig.position.y + yOff,
                                 rig.position.z};
    Matrix m = MatrixRotateX(rig.stumblePitch);
    m = MatrixMultiply(m, MatrixRotateZ(rig.swaggerRoll + rig.stumbleRoll));
    m = MatrixMultiply(m, MatrixTranslate(rig.swaggerSway, rig.swaggerBob, 0.0f));
    m = MatrixMultiply(m, MatrixRotateY(rig.yaw));
    m = MatrixMultiply(m, MatrixTranslate(base.x, base.y, base.z));
    return m;
}

/** Pelvis group transform: same, but rotating by pelvisYaw (lower torso + legs). */
Matrix pelvisMatrix(const RobotRig& rig) {
    const float yOff = rig.effectiveVisualYOffset();
    return MatrixMultiply(
        MatrixRotateY(rig.pelvisYaw),
        MatrixTranslate(rig.position.x, rig.position.y + yOff, rig.position.z));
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
    (void)rig;
    DrawMesh(mesh, material, MatrixMultiply(local, group));
}

/**
 * Direct-VAO batcher for articulated robot limbs using the main lighting shader.
 * Binds the shader, camera view/proj matrices, and vertex-color mode ONCE per
 * robot instead of repeating raylib's DrawMesh state churn & 12-slot texture
 * loop across all 15-22 limbs of every mech on screen.
 */
struct FastLimbDrawer {
    unsigned int shaderId = 0;
    int matModelLoc = -1;
    int matViewLoc = -1;
    int matProjLoc = -1;
    int colDiffuseLoc = -1;
    int mapDiffuseLoc = -1;
    int useVColLoc = -1;
    int currentVColMode = -1;
    bool active = false;
    bool restoreVCol = false;
    unsigned int boundTex = 0;
    unsigned int boundVao = 0;
    bool colorBound = false;
    Color boundColor{0, 0, 0, 0};

    FastLimbDrawer() = default;

    FastLimbDrawer(unsigned int shId, int modelLoc, int viewLoc, int projLoc,
                   int colLoc, int mapLoc, int vcolLoc, int vcolMode) {
        begin(shId, modelLoc, viewLoc, projLoc, colLoc, mapLoc, vcolLoc, vcolMode);
    }

    ~FastLimbDrawer() { end(); }

    void begin(unsigned int shId, int modelLoc, int viewLoc, int projLoc,
               int colLoc, int mapLoc, int vcolLoc, int vcolMode) {
        if (active) end();
        shaderId = shId;
        matModelLoc = modelLoc;
        matViewLoc = viewLoc;
        matProjLoc = projLoc;
        colDiffuseLoc = colLoc;
        mapDiffuseLoc = mapLoc;
        useVColLoc = vcolLoc;
        currentVColMode = -1;
        restoreVCol = false;
        boundTex = 0;
        boundVao = 0;
        colorBound = false;
        if (shId == 0 || modelLoc == -1 || viewLoc == -1 || projLoc == -1) return;
        rlDrawRenderBatchActive();
        rlEnableShader(shId);
        rlSetUniformMatrix(viewLoc, rlGetMatrixModelview());
        rlSetUniformMatrix(projLoc, rlGetMatrixProjection());
        if (mapLoc != -1) {
            const int slot = 0;
            rlSetUniform(mapLoc, &slot, SHADER_UNIFORM_INT, 1);
        }
        if (vcolLoc != -1 && vcolMode >= 0) {
            rlSetUniform(vcolLoc, &vcolMode, SHADER_UNIFORM_INT, 1);
            currentVColMode = vcolMode;
            restoreVCol = true;
        }
        active = true;
    }

    void setVColMode(int mode) {
        if (!active || useVColLoc == -1 || mode < 0 || mode == currentVColMode) return;
        rlSetUniform(useVColLoc, &mode, SHADER_UNIFORM_INT, 1);
        currentVColMode = mode;
        restoreVCol = true;
    }

    void rebindAfterStateChange(int vcolMode) {
        if (!active) return;
        rlEnableShader(shaderId);
        if (mapDiffuseLoc != -1) {
            const int slot = 0;
            rlSetUniform(mapDiffuseLoc, &slot, SHADER_UNIFORM_INT, 1);
        }
        boundVao = 0;
        boundTex = 0;
        colorBound = false;
        currentVColMode = -1;
        if (useVColLoc != -1 && vcolMode >= 0) {
            rlSetUniform(useVColLoc, &vcolMode, SHADER_UNIFORM_INT, 1);
            currentVColMode = vcolMode;
            restoreVCol = true;
        }
    }

    void end() {
        if (!active) return;
        if (boundVao != 0) rlDisableVertexArray();
        if (restoreVCol && useVColLoc != -1) {
            const int off = 0;
            rlSetUniform(useVColLoc, &off, SHADER_UNIFORM_INT, 1);
        }
        rlActiveTextureSlot(0);
        rlEnableTexture(rlGetTextureIdDefault());
        rlDisableShader();
        active = false;
        shaderId = 0;
        boundVao = 0;
        boundTex = 0;
        colorBound = false;
        currentVColMode = -1;
        restoreVCol = false;
    }

    void draw(const Mesh& mesh, const Material& mat,
              const Matrix& local, const Matrix& group) {
        if (mesh.vertexCount == 0) return;
        if (!active || mesh.vaoId == 0) {
            DrawMesh(mesh, mat, MatrixMultiply(local, group));
            return;
        }
        unsigned int tex = mat.maps[MATERIAL_MAP_DIFFUSE].texture.id;
        if (tex == 0) tex = rlGetTextureIdDefault();
        if (tex != boundTex) {
            rlActiveTextureSlot(0);
            rlEnableTexture(tex);
            boundTex = tex;
        }
        if (colDiffuseLoc != -1) {
            const Color c = mat.maps[MATERIAL_MAP_DIFFUSE].color;
            if (!colorBound || c.r != boundColor.r || c.g != boundColor.g ||
                c.b != boundColor.b || c.a != boundColor.a) {
                const float rgba[4] = {
                    static_cast<float>(c.r) / 255.0f,
                    static_cast<float>(c.g) / 255.0f,
                    static_cast<float>(c.b) / 255.0f,
                    static_cast<float>(c.a) / 255.0f,
                };
                rlSetUniform(colDiffuseLoc, rgba, SHADER_UNIFORM_VEC4, 1);
                boundColor = c;
                colorBound = true;
            }
        }
        rlSetUniformMatrix(matModelLoc, MatrixMultiply(local, group));
        if (mesh.vaoId != boundVao) {
            rlEnableVertexArray(mesh.vaoId);
            boundVao = mesh.vaoId;
        }
        if (mesh.indices != nullptr) {
            rlDrawVertexArrayElements(0, mesh.triangleCount * 3, nullptr);
        } else {
            rlDrawVertexArray(0, mesh.vertexCount);
        }
    }
};

FastLimbDrawer gSharedRobotBatch;
unsigned int gCachedBatchShaderId = 0;
int gCachedBatchVColLoc = -1;
}  // namespace

void RobotRig::beginFastBatch(const Shader& shader) {
    if (shader.id == 0 || shader.locs == nullptr) return;
    if (gCachedBatchShaderId != shader.id) {
        gCachedBatchShaderId = shader.id;
        gCachedBatchVColLoc = GetShaderLocation(shader, "useVertexColor");
    }
    gSharedRobotBatch.begin(shader.id,
                            shader.locs[SHADER_LOC_MATRIX_MODEL],
                            shader.locs[SHADER_LOC_MATRIX_VIEW],
                            shader.locs[SHADER_LOC_MATRIX_PROJECTION],
                            shader.locs[SHADER_LOC_COLOR_DIFFUSE],
                            shader.locs[SHADER_LOC_MAP_DIFFUSE],
                            gCachedBatchVColLoc, 2);
}

void RobotRig::endFastBatch() {
    gSharedRobotBatch.end();
}

void RobotRig::applyMaterialColors() const {
    // Merged per-segment meshes carry exact body/accent/detail vertex colors;
    // colDiffuse multiplies them (WHITE normally, bright red during hit flash).
    const Color flashTint = flashTimer > 0.0f ? Color{255, 96, 96, 255} : WHITE;
    bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = flashTint;
    weaponMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = flashTint;
    accentMaterial_.maps[MATERIAL_MAP_DIFFUSE].color =
        flashTimer > 0.0f ? ColorLerp(baseAccent_, WHITE, 0.5f) : baseAccent_;
}

Vector3 RobotRig::localToWorld(const Vector3& local) const {
    // Upper-body space: pitch about local X (stumble), roll about local Z (swagger + stumble),
    // then swagger sway/bob offset, then yaw rotation — mirrors swaggerBodyMatrix so
    // muzzles, burst points and hit-box centers track the drawn swagger & stumble.
    const float yOff = effectiveVisualYOffset();
    const Vector3 pitched = (std::fabs(stumblePitch) > 1e-5f)
        ? Vector3RotateByAxisAngle(local, Vector3{1.0f, 0.0f, 0.0f}, stumblePitch)
        : local;
    const Vector3 rolled = Vector3RotateByAxisAngle(pitched, Vector3{0.0f, 0.0f, 1.0f},
                                                    swaggerRoll + stumbleRoll);
    const Vector3 swayed = Vector3Add(rolled, Vector3{swaggerSway, swaggerBob, 0.0f});
    return Vector3Add(Vector3{position.x, position.y + yOff, position.z},
                      Vector3RotateByAxisAngle(swayed, Vector3{0.0f, 1.0f, 0.0f}, yaw));
}

Vector3 RobotRig::worldToLocal(const Vector3& world) const {
    const float yOff = effectiveVisualYOffset();
    const Vector3 rel = Vector3Subtract(
        world, Vector3{position.x, position.y + yOff, position.z});
    const Vector3 unYawed =
        Vector3RotateByAxisAngle(rel, Vector3{0.0f, 1.0f, 0.0f}, -yaw);
    const Vector3 unSwayed =
        Vector3Subtract(unYawed, Vector3{swaggerSway, swaggerBob, 0.0f});
    const Vector3 unRolled =
        Vector3RotateByAxisAngle(unSwayed, Vector3{0.0f, 0.0f, 1.0f}, -(swaggerRoll + stumbleRoll));
    return (std::fabs(stumblePitch) > 1e-5f)
        ? Vector3RotateByAxisAngle(unRolled, Vector3{1.0f, 0.0f, 0.0f}, -stumblePitch)
        : unRolled;
}

Vector3 RobotRig::localToWorldPelvis(const Vector3& local) const {
    const float yOff = effectiveVisualYOffset();
    return Vector3Add(Vector3{position.x, position.y + yOff, position.z},
                      Vector3RotateByAxisAngle(local, Vector3{0.0f, 1.0f, 0.0f}, pelvisYaw));
}

float RobotRig::minIntactFootBottomLocalY() const {
    float minY = 1.0e9f;
    bool any = false;
    for (int i = 0; i < 2; ++i) {
        if (legDestroyed[i]) continue;
        any = true;
        const LegPose leg = legPose(i == 0);
        const float halfH = build_.footHeight * 0.5f;
        const float pitchDrop = std::fabs(std::sin(leg.footPitch)) * (build_.footLength * 0.5f);
        const float rollDrop = std::fabs(std::sin(leg.abduct)) * (build_.footWidth * 0.5f);
        const float soleY = leg.footCenter.y - halfH - pitchDrop - rollDrop;
        if (soleY < minY) minY = soleY;
    }
    return any ? minY : 0.0f;
}

float RobotRig::effectiveVisualYOffset() const {
    if (jumpAirborne > 0.05f) return visualYOffset;
    const float minFoot = minIntactFootBottomLocalY();
    const float groundLift = std::max(0.0f, -(minFoot + visualYOffset));
    return visualYOffset + groundLift;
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

    // Independent 3D target tracking for two-handed rifles: pivot the grip
    // naturally across the chest/shoulder and point the barrel straight at
    // aimTargetLocal_ within realistic two-handed horizontal/vertical ROM.
    if (hasIndependentAim_) {
        const float swingYaw = std::clamp(twoHandAimYaw_, -kTwoHandRifleMaxYaw, kTwoHandRifleMaxYaw);
        const Vector3 chestPivot{0.0f, pose.grip.y, build_.torsoDepth * 0.22f};
        const Vector3 gripRel = Vector3Subtract(pose.grip, chestPivot);
        pose.grip = Vector3Add(
            chestPivot,
            Vector3RotateByAxisAngle(gripRel, Vector3{0.0f, 1.0f, 0.0f}, swingYaw * 0.55f));
        const Vector3 delta = Vector3Subtract(aimTargetLocal_, pose.grip);
        const float horiz = std::hypot(delta.x, delta.z);
        const float targetYaw =
            horiz > 0.05f ? std::clamp(std::atan2(delta.x, delta.z),
                                       -kTwoHandRifleMaxYaw, kTwoHandRifleMaxYaw)
                          : swingYaw;
        const float targetElev =
            horiz > 0.05f ? std::clamp(std::atan2(delta.y, horiz),
                                       -kMaxArmDownPitch * 0.88f, kMaxArmPitch * 0.94f)
                          : twoHandAimPitch_;
        pose.yaw = targetYaw;
        pose.pitch = -targetElev;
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

RobotRig::RiflePose RobotRig::pistolTwoHandPose() const {
    // SR1 single handgun held with BOTH hands in a centered tactical weaver/
    // isosceles stance: low-ready in front of chest while moving -> raised to
    // upper chest/eye line when aiming!
    const float aim = std::clamp(armRaise, 0.0f, 1.0f);
    RiflePose pose;

    const Vector3 hipGrip{
        -build_.shoulderX * 0.08f,
        build_.torsoBottomY + build_.torsoBottomHeight * 0.64f,
        build_.torsoDepth * 1.24f,
    };
    const float hipPitch = 0.04f;
    const float hipYaw = 0.0f;

    const Vector3 aimGrip{
        0.0f,
        build_.shoulderY - build_.torsoTopHeight * 0.08f,
        build_.shoulderZ + build_.upperArmLen * 0.96f,
    };
    const float aimPitch = -armAimPitch;
    const float aimYaw = 0.0f;

    pose.grip = Vector3Lerp(hipGrip, aimGrip, aim);
    pose.pitch = hipPitch + (aimPitch - hipPitch) * aim;
    pose.yaw = hipYaw + (aimYaw - hipYaw) * aim;
    pose.roll = 0.0f;

    // Independent 3D target tracking for SR1's two-handed handgun: pivot the
    // grip cleanly in front of the chest and aim dead-on at aimTargetLocal_.
    if (hasIndependentAim_) {
        const float swingYaw =
            std::clamp(twoHandAimYaw_, -kTwoHandPistolMaxYaw, kTwoHandPistolMaxYaw);
        const Vector3 chestPivot{0.0f, pose.grip.y, build_.torsoDepth * 0.30f};
        const Vector3 gripRel = Vector3Subtract(pose.grip, chestPivot);
        pose.grip = Vector3Add(
            chestPivot,
            Vector3RotateByAxisAngle(gripRel, Vector3{0.0f, 1.0f, 0.0f}, swingYaw * 0.70f));
        const Vector3 delta = Vector3Subtract(aimTargetLocal_, pose.grip);
        const float horiz = std::hypot(delta.x, delta.z);
        const float targetYaw =
            horiz > 0.05f ? std::clamp(std::atan2(delta.x, delta.z),
                                       -kTwoHandPistolMaxYaw, kTwoHandPistolMaxYaw)
                          : swingYaw;
        const float targetElev =
            horiz > 0.05f ? std::clamp(std::atan2(delta.y, horiz),
                                       -kMaxArmDownPitch, kMaxArmPitch)
                          : twoHandAimPitch_;
        pose.yaw = targetYaw;
        pose.pitch = -targetElev;
    }

    const auto rot = [&](const Vector3& v) {
        Vector3 p = Vector3RotateByAxisAngle(v, Vector3{1.0f, 0.0f, 0.0f}, pose.pitch);
        return Vector3RotateByAxisAngle(p, Vector3{0.0f, 1.0f, 0.0f}, pose.yaw);
    };
    const Vector3 fwd = rot(Vector3{0.0f, 0.0f, 1.0f});
    const Vector3 up = rot(Vector3{0.0f, 1.0f, 0.0f});
    const Vector3 right = rot(Vector3{1.0f, 0.0f, 0.0f});
    const float r = build_.lowerArmWidth * 0.66f;
    // Support hand cups the forward/lower side of the same pistol grip.
    pose.foregrip = Vector3Add(
        pose.grip,
        Vector3Add(Vector3Scale(fwd, r * 0.36f),
                   Vector3Add(Vector3Scale(up, -r * 0.24f),
                              Vector3Scale(right, r * 0.24f))));
    pose.muzzle = Vector3Add(
        pose.grip,
        Vector3Add(Vector3Scale(fwd, build_.barrelLength * 2.75f),
                   Vector3Scale(up, r * 0.46f)));
    return pose;
}

RobotRig::ArmPose RobotRig::armPose(bool left) const {
    ArmPose pose;
    const float side = left ? -1.0f : 1.0f;
    pose.shoulder = Vector3{side * build_.shoulderX, build_.shoulderY, build_.shoulderZ};

    // Two-handed weapon IK (TwoHandedRifle for Medium/SR2-rifle, TwoHandedPistol for SR1):
    // connects BOTH arms and mechanical hands onto the weapon's primary and support grips!
    if (build_.weaponLoadout == WeaponLoadout::TwoHandedRifle ||
        build_.weaponLoadout == WeaponLoadout::TwoHandedPistol) {
        const bool isTwoHandPistol = build_.weaponLoadout == WeaponLoadout::TwoHandedPistol;
        const RiflePose weapon = isTwoHandPistol ? pistolTwoHandPose() : riflePose();
        // On non-bird robots (SR1/SR2), right arm (-X, left==true) grips primary trigger
        // and left arm (+X, left==false) cups the support grip/foregrip.
        const Vector3 target =
            build_.bird ? (left ? weapon.foregrip : weapon.grip)
                        : (left ? weapon.grip : weapon.foregrip);
        const Vector3 delta = Vector3Subtract(target, pose.shoulder);
        const float L1 = build_.upperArmLen;
        const float L2 = build_.lowerArmLen;
        const float rawDist = Vector3Length(delta);
        const float dist = std::clamp(rawDist, std::fabs(L1 - L2) + 0.02f,
                                      (L1 + L2) * 0.992f);
        const Vector3 dir = rawDist > 1e-5f ? Vector3Scale(delta, 1.0f / rawDist)
                                            : Vector3{0.0f, 0.0f, 1.0f};
        // Outward + downward elbow bend hint so elbows drop naturally below the weapon.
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
        pose.muzzle = weapon.muzzle;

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

    const int idx = left ? 0 : 1;
    const float r = build_.lowerArmWidth * 0.54f;
    const float barrelReach =
        build_.weaponLoadout == WeaponLoadout::DualGatlings
            ? build_.barrelLength * 4.55f
            : (build_.weaponLoadout == WeaponLoadout::DualRifles
                   ? build_.barrelLength * 4.30f
                   : build_.barrelLength * 2.25f);

    if (hasIndependentAim_) {
        // Independent per-arm 3D tracking: shoulder swivels within realistic
        // biomechanical/mech ROM (-75..+28 deg for -X arm, -28..+75 deg for +X
        // arm) and the forearm/weapon aligns from elbow directly onto the 3D
        // target point so barrels point dead-on even when hip-firing or turning.
        const float upperYaw = armAimYaw_[idx];
        const float armPitch = armAimPitchPerArm_[idx];
        const float shoulderElev = std::clamp(
            armPitch - kHipDroop * (1.0f - armRaise),
            -kMaxShoulderElev, kMaxShoulderElev);
        const float uSin = std::sin(upperYaw);
        const float uCos = std::cos(upperYaw);
        const Vector3 upperDir{uSin * std::cos(shoulderElev), std::sin(shoulderElev),
                               uCos * std::cos(shoulderElev)};
        pose.elbow = Vector3Add(pose.shoulder, Vector3Scale(upperDir, build_.upperArmLen));

        const Vector3 eDelta = Vector3Subtract(aimTargetLocal_, pose.elbow);
        const float eHoriz = std::hypot(eDelta.x, eDelta.z);
        const float minYaw = left ? -kArmMaxOutwardYaw : -kArmMaxInwardYaw;
        const float maxYaw = left ?  kArmMaxInwardYaw  :  kArmMaxOutwardYaw;
        float rawLowerYaw = (eHoriz > 0.08f) ? std::atan2(eDelta.x, eDelta.z) : upperYaw;
        float yawDelta = std::atan2(std::sin(rawLowerYaw - upperYaw),
                                    std::cos(rawLowerYaw - upperYaw));
        yawDelta = std::clamp(yawDelta, -0.42f, 0.42f);
        const float lowerYaw = std::clamp(upperYaw + yawDelta, minYaw, maxYaw);
        const float rawLowerElev =
            (eHoriz > 0.08f) ? std::atan2(eDelta.y, eHoriz)
                             : (eDelta.y >= 0.0f ? kMaxArmPitch : -kMaxArmDownPitch);
        const float lowerElev = std::clamp(rawLowerElev, -kMaxArmDownPitch, kMaxArmPitch);

        const float lSin = std::sin(lowerYaw);
        const float lCos = std::cos(lowerYaw);
        const Vector3 lowerDir{lSin * std::cos(lowerElev), std::sin(lowerElev),
                               lCos * std::cos(lowerElev)};
        const Vector3 lowerUp{-lSin * std::sin(lowerElev), std::cos(lowerElev),
                              -lCos * std::sin(lowerElev)};

        pose.wrist = Vector3Add(pose.elbow, Vector3Scale(lowerDir, build_.lowerArmLen));
        pose.muzzle = Vector3Add(
            pose.wrist,
            Vector3Add(Vector3Scale(lowerDir, barrelReach), Vector3Scale(lowerUp, r * 0.46f)));
        pose.upperPitch = -shoulderElev;
        pose.lowerPitch = -lowerElev;
        pose.upperYaw = upperYaw;
        pose.lowerYaw = lowerYaw;
        return pose;
    }

    const float shoulderElev = shoulderElevation();

    // Legacy torso-aligned fallback (used by explicit aimArms(pitch, raise) calls).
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
    pose.muzzle = Vector3Add(
        pose.wrist,
        Vector3Add(Vector3Scale(lowerDir, barrelReach), Vector3Scale(lowerUp, r * 0.46f)));
    pose.upperPitch = -shoulderElev;
    pose.lowerPitch = -armAimPitch;
    pose.upperYaw = splayYaw;
    pose.lowerYaw = splayYaw;
    return pose;
}

float RobotRig::walkStrideScale(float actualSpeed, float refStanceSpeed) {
    const float ref = std::max(0.5f, refStanceSpeed);
    const float ratio = std::max(0.0f, actualSpeed / ref);
    if (ratio <= 1.0f) {
        return std::clamp(0.45f + 0.55f * ratio, 0.35f, 1.0f);
    }
    return std::min(1.18f, 1.0f + (ratio - 1.0f) * 0.25f);
}

float RobotRig::walkPhaseDelta(float distXZ, float aimBlend,
                               float forwardWeight, float strafeWeight,
                               float strideScale) const {
    if (distXZ <= 0.0f) return 0.0f;
    const float crouch = crouchPoseAmount();
    const float sScale = std::clamp(strideScale, 0.25f, 1.35f);
    const float swingScale = (1.0f - kCrouchWalkAmplitudeScale * crouch) * sScale;
    aimBlend = std::clamp(aimBlend, 0.0f, 1.0f);

    const float fwdMag = std::fabs(std::clamp(forwardWeight, -1.0f, 1.0f));
    const float strafeMag = std::min(1.0f, std::fabs(strafeWeight));
    const float aimStrideScale = 1.0f - 0.22f * aimBlend;

    // Exact horizontal reach from hip to ankle under crouch knee bend:
    // z(-A) - z(+A) = 2 * (thighLen + shinLen) * cos(crouchAngle) * sin(A).
    const float legReach =
        (build_.thighLen + build_.shinLen) * std::cos(kJumpCrouchBend * crouch);

    // Forward/backward full 2*PI cycle distance = 2 stance sweeps of 2*L*sin(A).
    const float hipAmp =
        std::min(1.25f, kWalkHipAmplitude * swingScale * fwdMag * aimStrideScale);
    const float distFwd = 4.0f * legReach * std::sin(hipAmp);

    // Lateral side-step full 2*PI cycle distance = 2 alternating planted sweeps
    // of L * sin(latAmp).
    const float latAmp = std::min(1.1f, kSideStepAbduction * swingScale * strafeMag);
    const float distLat = 2.0f * legReach * std::sin(latAmp);

    const float cycleDistance =
        std::max(0.35f, std::sqrt(distFwd * distFwd + distLat * distLat));
    return ((2.0f * PI * distXZ) / cycleDistance) * kWalkCadenceScale;
}

void RobotRig::poseWalk(float phase, float dt, float aimBlend,
                        float forwardWeight, float strafeWeight,
                        float strideScale) {
    const float crouch = crouchPoseAmount();
    const float sScale = std::clamp(strideScale, 0.25f, 1.35f);
    const float swingScale = (1.0f - kCrouchWalkAmplitudeScale * crouch) * sScale;
    aimBlend = std::max(0.0f, std::min(1.0f, aimBlend));
    const float hipBlend = 1.0f - aimBlend;  // swagger weight (suppressed while aiming)

    // Pelvis-relative movement weights: walking forward/back uses a normal
    // stride (slightly tighter while aiming); lateral strafing triggers the
    // side-step shuffle.
    const float fwd = std::clamp(forwardWeight, -1.0f, 1.0f);
    const float fwdMag = std::fabs(fwd);
    const float strafe = std::clamp(strafeWeight, -1.0f, 1.0f);
    const float strafeMag = std::fabs(strafe);
    const float stridePhase = fwd >= 0.0f ? phase : -phase;
    const float aimStrideScale = 1.0f - 0.22f * aimBlend;

    // Forward/backward stride gait.
    const float hipAmp =
        std::min(1.25f, kWalkHipAmplitude * swingScale * fwdMag * aimStrideScale);
    const float swing = std::sin(stridePhase) * hipAmp;

    // Knees bend during the forward swing (opposite legs, half a cycle apart).
    const float kneeAmp =
        std::min(1.35f, kWalkKneeAmplitude * swingScale * fwdMag * aimStrideScale);
    const float kneeLeftF = std::max(0.0f, -std::cos(stridePhase)) * kneeAmp;
    const float kneeRightF = std::max(0.0f, std::cos(stridePhase)) * kneeAmp;

    // Side-step shuffle (only when moving laterally relative to the pelvis):
    // legs alternate between planting/pushing in the direction of motion and
    // lifting to step/recover without ever crossing past vertical.
    const float latPhase = strafe >= 0.0f ? phase : -phase;
    const float latAmp = std::min(1.1f, kSideStepAbduction * swingScale * strafeMag);
    const float straddle = 0.5f * (1.0f + std::sin(latPhase));
    const float stepLeft = straddle * latAmp;
    const float stepRight = straddle * latAmp;
    const float liftAmp = kSideStepKneeLift * swingScale * strafeMag;
    const float liftLeft = std::max(0.0f, std::cos(latPhase)) * liftAmp;
    const float liftRight = std::max(0.0f, -std::cos(latPhase)) * liftAmp;

    // Walk swagger (upper body + aim sway): strongest at a normal walk,
    // reduced by crouch and slow creeping, suppressed to zero by aiming.
    // Small robots (SR1/SR2) damp body roll/sway/bob so the camera stays steady
    // while keeping arm & reticle aim sway (swaggerAimYaw/Pitch) untouched.
    // Linear sway/bob scale with leg height so Large/Titan mechs carry
    // proportional weight on each heavy step.
    const float swaggerScale = hipBlend * swingScale;
    const float heightScale = build_.legHeight / 2.982f;
    const bool isSmallRobot = (build_.robotClass == RobotClass::ScoutSR1 ||
                               build_.robotClass == RobotClass::Standard ||
                               build_.robotClass == RobotClass::SmallSR3);
    const float bodySwayScale = isSmallRobot ? kSmallRobotBodySwaggerScale : 1.0f;
    swaggerRoll = std::sin(phase) * kSwaggerRoll * swaggerScale * bodySwayScale;
    swaggerSway = std::sin(phase) * kSwaggerSway * swaggerScale * heightScale * bodySwayScale;
    swaggerBob = -std::abs(std::cos(phase)) * kSwaggerBob * swaggerScale * heightScale * bodySwayScale;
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
    const float legReach = build_.thighLen + build_.shinLen;
    visualYOffset = -legReach * (1.0f - std::cos(kJumpCrouchBend));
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
    const float legReach = build_.thighLen + build_.shinLen;
    visualYOffset = -legReach * (1.0f - std::cos(kJumpCrouchBend));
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
    // produces a crouch pose. Bending the knees shortens the femur+tibia reach
    // (thighLen + shinLen) by (1 - cos(angle)); lowering the rig by the same
    // amount keeps the feet planted flush on the ground while the torso drops.
    const float crouchAngle = kJumpCrouchBend * crouchPoseAmount();
    const float dashAngle = kDashCrouchBend * dashBlend * (1.0f - jumpAirborne);
    const float legReach = build_.thighLen + build_.shinLen;
    visualYOffset = -legReach * (1.0f - std::cos(crouchAngle)) -
                    legReach * (1.0f - std::cos(dashAngle));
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
    armAimPitch = std::max(-kMaxArmDownPitch, std::min(kMaxArmPitch, aimPitch));
    armRaise = std::max(0.0f, std::min(1.0f, raiseBlend));
    hasIndependentAim_ = false;
    armAimYaw_[0] = 0.0f;
    armAimYaw_[1] = 0.0f;
    armAimPitchPerArm_[0] = armAimPitch;
    armAimPitchPerArm_[1] = armAimPitch;
    twoHandAimYaw_ = 0.0f;
    twoHandAimPitch_ = armAimPitch;
}

void RobotRig::aimArmsAt(const Vector3& targetWorld, float raiseBlend) {
    armRaise = std::max(0.0f, std::min(1.0f, raiseBlend));
    aimTargetLocal_ = worldToLocal(targetWorld);
    hasIndependentAim_ = true;

    // Solve center-chest reference pitch & yaw (drives shoulder rockets, dorsal
    // cannons, and two-handed weapon sweep).
    const Vector3 chestRef{0.0f, build_.shoulderY, build_.shoulderZ};
    const Vector3 cDelta = Vector3Subtract(aimTargetLocal_, chestRef);
    const float cHoriz = std::hypot(cDelta.x, cDelta.z);
    const float cPitch =
        (cHoriz > 0.05f) ? std::atan2(cDelta.y, cHoriz)
                         : (cDelta.y >= 0.0f ? kMaxArmPitch : -kMaxArmDownPitch);
    armAimPitch = std::clamp(cPitch, -kMaxArmDownPitch, kMaxArmPitch);
    const float cRawYaw = (cHoriz > 0.05f) ? std::atan2(cDelta.x, cDelta.z) : 0.0f;
    const float maxTwoHandYaw =
        (build_.weaponLoadout == WeaponLoadout::TwoHandedPistol)
            ? kTwoHandPistolMaxYaw
            : kTwoHandRifleMaxYaw;
    twoHandAimYaw_ = std::clamp(cRawYaw, -maxTwoHandYaw, maxTwoHandYaw);
    twoHandAimPitch_ = armAimPitch;

    // Solve each shoulder independently with realistic biomechanical ROM:
    //   - Left (-X, idx 0): outward [-75 deg], inward across chest [+28 deg]
    //   - Right (+X, idx 1): inward across chest [-28 deg], outward [+75 deg]
    for (int idx = 0; idx < 2; ++idx) {
        const bool left = (idx == 0);
        const float side = left ? -1.0f : 1.0f;
        const Vector3 shoulder{side * build_.shoulderX, build_.shoulderY, build_.shoulderZ};
        const Vector3 sDelta = Vector3Subtract(aimTargetLocal_, shoulder);
        const float sHoriz = std::hypot(sDelta.x, sDelta.z);
        const float rawYaw = (sHoriz > 0.05f) ? std::atan2(sDelta.x, sDelta.z) : 0.0f;
        const float minYaw = left ? -kArmMaxOutwardYaw : -kArmMaxInwardYaw;
        const float maxYaw = left ?  kArmMaxInwardYaw  :  kArmMaxOutwardYaw;
        armAimYaw_[idx] = std::clamp(rawYaw, minYaw, maxYaw);

        const float rawPitch =
            (sHoriz > 0.05f) ? std::atan2(sDelta.y, sHoriz)
                             : (sDelta.y >= 0.0f ? kMaxArmPitch : -kMaxArmDownPitch);
        armAimPitchPerArm_[idx] = std::clamp(rawPitch, -kMaxArmDownPitch, kMaxArmPitch);
    }
}

Vector3 RobotRig::armForwardWorld(bool left) const {
    if (build_.weaponLoadout == WeaponLoadout::TwoHandedRifle ||
        build_.weaponLoadout == WeaponLoadout::TwoHandedPistol) {
        const RiflePose weapon =
            build_.weaponLoadout == WeaponLoadout::TwoHandedPistol
                ? pistolTwoHandPose()
                : riflePose();
        const Vector3 a = localToWorld(weapon.grip);
        const Vector3 b = localToWorld(weapon.muzzle);
        const Vector3 d = Vector3Subtract(b, a);
        const float len = Vector3Length(d);
        return len > 1e-5f ? Vector3Scale(d, 1.0f / len) : Vector3{0.0f, 0.0f, 1.0f};
    }
    const ArmPose arm = armPose(left);
    const Vector3 a = localToWorld(arm.elbow);
    const Vector3 b = localToWorld(arm.wrist);
    const Vector3 d = Vector3Subtract(b, a);
    const float len = Vector3Length(d);
    return len > 1e-5f ? Vector3Scale(d, 1.0f / len) : Vector3{0.0f, 0.0f, 1.0f};
}

void RobotRig::drawParts(const Matrix& body, const Matrix& pelvis,
                         const Material* overrideMaterial, float scale, RigLod lod,
                         bool omitHead) const {
    ensureMeshes();
    if (!meshes_) return;
    const SharedMeshes& m = *meshes_;
    const Material& mat = overrideMaterial != nullptr ? *overrideMaterial : bodyMaterial_;
    const Material& weaponMat =
        overrideMaterial != nullptr ? *overrideMaterial : weaponMaterial_;
    const Material& visorMat = overrideMaterial != nullptr ? *overrideMaterial : visorMaterial_;
    const Matrix partScale = MatrixScale(scale, scale, scale);
    const bool detail = lod == RigLod::Full;

    const bool useSharedBatch =
        (overrideMaterial == nullptr && gSharedRobotBatch.active &&
         bodyMaterial_.shader.id != 0 &&
         bodyMaterial_.shader.id == gSharedRobotBatch.shaderId);
    const bool useLocalFastBatch =
        (!useSharedBatch && overrideMaterial == nullptr && matModelLoc_ != -1 &&
         matViewLoc_ != -1 && matProjLoc_ != -1 && bodyMaterial_.shader.id != 0);
    const bool switchVCol =
        (!useSharedBatch && !useLocalFastBatch && overrideMaterial == nullptr &&
         useVertexColorLoc_ != -1);
    if (useSharedBatch) {
        gSharedRobotBatch.setVColMode(2);
    } else if (switchVCol) {
        const int mode = 2;  // VertexColor * colDiffuse (no world macro drift)
        SetShaderValue(mat.shader, useVertexColorLoc_, &mode, SHADER_UNIFORM_INT);
    }
    FastLimbDrawer localBatch(useLocalFastBatch ? bodyMaterial_.shader.id : 0u,
                              matModelLoc_, matViewLoc_, matProjLoc_,
                              colDiffuseLoc_, mapDiffuseLoc_,
                              useVertexColorLoc_, 2);
    FastLimbDrawer* activeBatch =
        useSharedBatch ? &gSharedRobotBatch : (localBatch.active ? &localBatch : nullptr);
    auto emitPart = [&](const Mesh& mesh, const Material& material,
                        const Matrix& local, const Matrix& group) {
        if (activeBatch != nullptr) {
            activeBatch->draw(mesh, material, local, group);
        } else {
            drawPart(*this, mesh, material, local, group);
        }
    };

    auto part = [&](const Vector3& center, float rotationX, float rotationZ = 0.0f,
                    float rotationY = 0.0f) {
        return MatrixMultiply(partScale,
                              partTransform(center, rotationX, rotationZ, rotationY));
    };
    auto placed = [&](const Vector3& center) {
        return MatrixMultiply(partScale, MatrixTranslate(center.x, center.y, center.z));
    };

    // =========================================================================
    // PHASE 1: ROBOT CHASSIS (1024x512 dual-region brushed titanium main armor
    //          + carbon-weave/ribbed decorative trim + chassis normal map)
    // =========================================================================

    // --- Legs (pelvis space): 1 DrawMesh per thigh, shin+knee, and foot ------
    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        const int idx = left ? 0 : 1;
        const int legPartIdx = static_cast<int>(left ? RobotPart::LegL : RobotPart::LegR);
        if (partHidden[legPartIdx]) continue;
        const LegPose leg = legPose(left);
        lastLegPoses_[idx] = leg;

        const Vector3 thighCenter = Vector3Scale(Vector3Add(leg.hip, leg.knee), 0.5f);
        emitPart(m.thigh, mat, part(thighCenter, leg.thighPitch, leg.abduct), pelvis);

        const Vector3 shinCenter = Vector3Scale(Vector3Add(leg.knee, leg.ankle), 0.5f);
        emitPart(m.shin, mat, part(shinCenter, leg.shinPitch, leg.abduct), pelvis);

        emitPart(m.foot, mat, part(leg.footCenter, leg.footPitch, leg.abduct), pelvis);
    }

    // --- Lower torso / pelvis & Upper torso (1 DrawMesh each) ----------------
    if (!partHidden[static_cast<int>(RobotPart::Torso)]) {
        emitPart(m.torsoBottom, mat, placed(Vector3{0.0f, build_.torsoBottomY, 0.0f}), pelvis);
        emitPart(m.torsoTop, mat, placed(Vector3{0.0f, build_.torsoTopY, 0.0f}), body);
    }

    // --- Head / neck / visor (2 DrawMesh calls total) ------------------------
    if (!hideFace && !omitHead && !partHidden[static_cast<int>(RobotPart::Head)]) {
        const Matrix headXf = placed(Vector3{0.0f, build_.headY, 0.0f});
        emitPart(m.head, mat, headXf, body);
        emitPart(m.visor, visorMat, headXf, body);
    }

    // --- Arms + Mechanical Hands (cache poses for handheld weapons below) ----
    ArmPose cachedArms[2]{};
    bool armAlive[2] = {false, false};
    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        const int idx = left ? 0 : 1;
        if (armDestroyed[idx] ||
            partHidden[static_cast<int>(left ? RobotPart::ArmL : RobotPart::ArmR)]) continue;
        armAlive[idx] = true;
        cachedArms[idx] = armPose(left);
        lastArmPoses_[idx] = cachedArms[idx];
        const ArmPose& arm = cachedArms[idx];

        const Vector3 upperCenter = Vector3Scale(Vector3Add(arm.shoulder, arm.elbow), 0.5f);
        emitPart(m.upperArm, mat,
                 part(upperCenter, arm.upperPitch, 0.0f, arm.upperYaw), body);

        const Vector3 lowerCenter = Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f);
        emitPart(m.lowerArm, mat,
                 part(lowerCenter, arm.lowerPitch, 0.0f, arm.lowerYaw), body);
    }

    // =========================================================================
    // PHASE 2: WEAPONS (512x512 dedicated CNC-milled, diamond-knurled & fluted
    //          gunmetal alloy texture + weapon normal map)
    // =========================================================================
    const bool swapWeaponNormal = (overrideMaterial == nullptr && weaponNormalTexId_ != 0);
    if (swapWeaponNormal) {
        rlActiveTextureSlot(1);
        rlEnableTexture(weaponNormalTexId_);
        rlActiveTextureSlot(0);
    }

    // --- Articulated dorsal shoulder laser cannons (Large 4-laser Titan) -----
    if (build_.shoulderLasers && m.shoulderCannon.vertexCount > 0) {
        const float mountY = build_.torsoTopY + build_.torsoTopHeight * 0.72f;
        const float mountZ = build_.shoulderZ - build_.torsoTopDepth * 0.08f;
        for (const int side : {-1, 1}) {
            const Vector3 pivot{static_cast<float>(side) * (build_.shoulderX * 0.56f),
                                mountY, mountZ};
            emitPart(m.shoulderCannon, weaponMat, part(pivot, -armAimPitch), body);
        }
    }

    // --- Left-shoulder mounted laser rifle (MR1 Scout & MR3 Heavy Medium) ----
    if (build_.shoulderLaserLeft && m.shoulderLaserRifle.vertexCount > 0) {
        const Vector3 pivot = shoulderRocketPivot(/*rightSide=*/false);
        emitPart(m.shoulderLaserRifle, weaponMat, part(pivot, -armAimPitch), body);
    }

    // --- Visible shoulder-mounted rocket launcher(s) (1 DrawMesh each) -------
    if (build_.shoulderRocketRight || build_.shoulderRocketLeft) {
        const Mesh& rMesh = shoulderRocketLoaded ? m.shoulderRocketLoaded : m.shoulderRocketEmpty;
        if (rMesh.vertexCount > 0) {
            const bool mounts[2] = {build_.shoulderRocketRight, build_.shoulderRocketLeft};
            for (int idx = 0; idx < 2; ++idx) {
                if (!mounts[idx]) continue;
                const Vector3 pivot = shoulderRocketPivot(idx == 0);
                emitPart(rMesh, weaponMat, part(pivot, -armAimPitch), body);
            }
        }
    }

    // --- Visible forward-pointing 3-cell homing missile pod(s) ---------------
    if (build_.shoulderMissileRight || build_.shoulderMissileLeft) {
        const Mesh& mMesh =
            shoulderMissileLoaded ? m.shoulderMissileLoaded : m.shoulderMissileEmpty;
        if (mMesh.vertexCount > 0) {
            const bool mounts[2] = {build_.shoulderMissileRight, build_.shoulderMissileLeft};
            for (int idx = 0; idx < 2; ++idx) {
                if (!mounts[idx]) continue;
                const bool rightSide = (idx == 0);
                Vector3 pivot = shoulderRocketPivot(rightSide);
                // If a rocket pod also sits on this same shoulder (e.g. Skirmish Large),
                // elevate the missile pod cleanly above/inboard of the rocket pod.
                if (hasShoulderRocket(rightSide)) {
                    pivot.y += build_.torsoTopHeight * 0.42f;
                    pivot.x *= 0.84f;
                }
                emitPart(mMesh, weaponMat, part(pivot, -armAimPitch), body);
            }
        }
    }

    // --- Titan Right-Shoulder Large Artillery Cannon (1 DrawMesh) ------------
    if (build_.shoulderArtillery && m.artillery.vertexCount > 0) {
        emitPart(m.artillery, weaponMat, part(shoulderArtilleryPivot(), -artilleryPitch), body);
    }

    // --- Titan Left-Shoulder Independent Dual-Rifle Tracking Turret ----------
    if (build_.shoulderTurret && m.turretHead.vertexCount > 0) {
        const Vector3 pivot = shoulderTurretPivotLocal();
        if (detail && m.turretBase.vertexCount > 0) {
            emitPart(m.turretBase, weaponMat, placed(pivot), body);
        }
        const Matrix turretXf = part(pivot, -shoulderTurretPitch, 0.0f, shoulderTurretYaw);
        emitPart(m.turretHead, weaponMat, turretXf, body);
        if (m.turretOptic.vertexCount > 0) {
            emitPart(m.turretOptic, visorMat, turretXf, body);
        }
    }

    // --- Single-Handed / Dual Handheld Weapons (Pistols, Rifles, Gatlings) ---
    if (build_.weaponLoadout != WeaponLoadout::TwoHandedRifle &&
        build_.weaponLoadout != WeaponLoadout::TwoHandedPistol &&
        m.gun.vertexCount > 0) {
        for (int idx = 0; idx < 2; ++idx) {
            if (!armAlive[idx] || !handWeaponVisible[idx]) continue;
            const bool left = (idx == 0);
            const ArmPose& arm = cachedArms[idx];
            const Matrix wristXf = part(arm.wrist, arm.lowerPitch, 0.0f, arm.lowerYaw);
            emitPart(m.gun, weaponMat, wristXf, body);
            if (build_.weaponLoadout == WeaponLoadout::DualGatlings &&
                m.gatlingBarrels.vertexCount > 0) {
                const float r = build_.lowerArmWidth * 0.56f;
                Matrix spinXf = MatrixRotateZ(left ? gatlingSpinAngle : -gatlingSpinAngle);
                spinXf = MatrixMultiply(spinXf, MatrixTranslate(0.0f, r * 0.44f, 0.0f));
                spinXf = MatrixMultiply(spinXf, wristXf);
                emitPart(m.gatlingBarrels, weaponMat, spinXf, body);
            }
        }
    }

    // Two-handed rifle (1 DrawMesh)
    const bool rifleArmAlive = build_.bird ? !armDestroyed[1]
                                           : (!armDestroyed[0] || !armDestroyed[1]);
    if (build_.weaponLoadout == WeaponLoadout::TwoHandedRifle &&
        rifleArmAlive && m.twoHandRifle.vertexCount > 0) {
        const RiflePose rifle = riflePose();
        emitPart(m.twoHandRifle, weaponMat,
                 part(rifle.grip, rifle.pitch, rifle.roll, rifle.yaw), body);
    }

    // SR1 single handgun gripped with BOTH hands (1 DrawMesh)
    if (build_.weaponLoadout == WeaponLoadout::TwoHandedPistol &&
        (!armDestroyed[0] || !armDestroyed[1]) && m.gun.vertexCount > 0) {
        const RiflePose pistol = pistolTwoHandPose();
        emitPart(m.gun, weaponMat,
                 part(pistol.grip, pistol.pitch, pistol.roll, pistol.yaw), body);
    }

    if (swapWeaponNormal) {
        rlActiveTextureSlot(1);
        if (robotNormalTexId_ != 0) {
            rlEnableTexture(robotNormalTexId_);
        } else {
            rlDisableTexture();
        }
        rlActiveTextureSlot(0);
    }

    if (switchVCol) {
        const int off = 0;
        SetShaderValue(mat.shader, useVertexColorLoc_, &off, SHADER_UNIFORM_INT);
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

    lastPoseCached_ = true;
    drawRobotPieces(body, pelvis, lod);

    // Body-conforming translucent energy shield overlay (reuses cached IK
    // poses from drawParts and skips minor foot/shin/forearm shells at Core LOD).
    if (shieldFlashTimer > 0.0f) {
        drawShieldOverlay(body, pelvis, lod);
    }
    lastPoseCached_ = false;
}

void RobotRig::drawFallenBody(const Vector3& pos, float bodyYaw, float fallPitch,
                              bool omitHead) const {
    ensureMeshes();
    if (!meshes_) return;
    applyMaterialColors();
    const float lift = build_.torsoTopDepth * 0.56f * std::fabs(std::sin(fallPitch));
    Matrix xf = MatrixRotateX(fallPitch);
    xf = MatrixMultiply(xf, MatrixRotateY(bodyYaw));
    xf = MatrixMultiply(xf, MatrixTranslate(pos.x, pos.y + lift, pos.z));
    drawParts(xf, xf, nullptr, 1.0f, RigLod::Core, omitHead);
}

void RobotRig::drawDetachedLegs(const Vector3& pos, float bodyYaw, float fallPitch) const {
    ensureMeshes();
    if (!meshes_) return;
    applyMaterialColors();
    const SharedMeshes& m = *meshes_;
    const bool useSharedBatch =
        (gSharedRobotBatch.active && bodyMaterial_.shader.id != 0 &&
         bodyMaterial_.shader.id == gSharedRobotBatch.shaderId);
    const bool useLocalFast =
        (!useSharedBatch && matModelLoc_ != -1 && matViewLoc_ != -1 &&
         matProjLoc_ != -1 && bodyMaterial_.shader.id != 0);
    const bool switchVCol = (!useSharedBatch && !useLocalFast && useVertexColorLoc_ != -1);
    if (useSharedBatch) {
        gSharedRobotBatch.setVColMode(2);
    } else if (switchVCol) {
        const int mode = 2;
        SetShaderValue(bodyMaterial_.shader, useVertexColorLoc_, &mode, SHADER_UNIFORM_INT);
    }
    FastLimbDrawer localBatch(useLocalFast ? bodyMaterial_.shader.id : 0u,
                              matModelLoc_, matViewLoc_, matProjLoc_,
                              colDiffuseLoc_, mapDiffuseLoc_,
                              useVertexColorLoc_, 2);
    FastLimbDrawer* activeBatch =
        useSharedBatch ? &gSharedRobotBatch : (localBatch.active ? &localBatch : nullptr);
    auto emit = [&](const Mesh& mesh, const Matrix& local, const Matrix& group) {
        if (activeBatch != nullptr) {
            activeBatch->draw(mesh, bodyMaterial_, local, group);
        } else {
            drawPart(*this, mesh, bodyMaterial_, local, group);
        }
    };

    const float lift = build_.thighWidth * 0.65f * std::fabs(std::sin(fallPitch));
    Matrix pelvis = MatrixRotateX(fallPitch);
    pelvis = MatrixMultiply(pelvis, MatrixRotateY(bodyYaw));
    pelvis = MatrixMultiply(pelvis, MatrixTranslate(pos.x, pos.y + lift, pos.z));

    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        const LegPose leg = legPose(left);
        const Vector3 thighCenter = Vector3Scale(Vector3Add(leg.hip, leg.knee), 0.5f);
        emit(m.thigh, partTransform(thighCenter, leg.thighPitch, leg.abduct), pelvis);

        const Vector3 shinCenter = Vector3Scale(Vector3Add(leg.knee, leg.ankle), 0.5f);
        emit(m.shin, partTransform(shinCenter, leg.shinPitch, leg.abduct), pelvis);

        emit(m.foot, partTransform(leg.footCenter, leg.footPitch, leg.abduct), pelvis);
    }

    emit(m.torsoBottom, MatrixTranslate(0.0f, build_.torsoBottomY, 0.0f), pelvis);

    if (switchVCol) {
        const int off = 0;
        SetShaderValue(bodyMaterial_.shader, useVertexColorLoc_, &off, SHADER_UNIFORM_INT);
    }
}

void RobotRig::drawDetachedArm(const Vector3& pos, const Vector3& rotEuler, bool left) const {
    ensureMeshes();
    if (!meshes_) return;
    (void)left;
    applyMaterialColors();
    const SharedMeshes& m = *meshes_;
    const bool useSharedBatch =
        (gSharedRobotBatch.active && bodyMaterial_.shader.id != 0 &&
         bodyMaterial_.shader.id == gSharedRobotBatch.shaderId);
    const bool useLocalFast =
        (!useSharedBatch && matModelLoc_ != -1 && matViewLoc_ != -1 &&
         matProjLoc_ != -1 && bodyMaterial_.shader.id != 0);
    const bool switchVCol = (!useSharedBatch && !useLocalFast && useVertexColorLoc_ != -1);
    if (useSharedBatch) {
        gSharedRobotBatch.setVColMode(2);
    } else if (switchVCol) {
        const int mode = 2;
        SetShaderValue(bodyMaterial_.shader, useVertexColorLoc_, &mode, SHADER_UNIFORM_INT);
    }
    FastLimbDrawer localBatch(useLocalFast ? bodyMaterial_.shader.id : 0u,
                              matModelLoc_, matViewLoc_, matProjLoc_,
                              colDiffuseLoc_, mapDiffuseLoc_,
                              useVertexColorLoc_, 2);
    FastLimbDrawer* activeBatch =
        useSharedBatch ? &gSharedRobotBatch : (localBatch.active ? &localBatch : nullptr);
    auto emit = [&](const Mesh& mesh, const Matrix& local, const Matrix& group) {
        if (activeBatch != nullptr) {
            activeBatch->draw(mesh, bodyMaterial_, local, group);
        } else {
            drawPart(*this, mesh, bodyMaterial_, local, group);
        }
    };

    Matrix parent = MatrixRotateXYZ(rotEuler);
    parent = MatrixMultiply(parent, MatrixTranslate(pos.x, pos.y, pos.z));

    const float uLen = build_.upperArmLen;
    const float lLen = build_.lowerArmLen;
    emit(m.upperArm, MatrixTranslate(0.0f, 0.0f, -uLen * 0.5f), parent);
    emit(m.lowerArm, MatrixTranslate(0.0f, 0.0f, lLen * 0.5f), parent);

    if (switchVCol) {
        const int off = 0;
        SetShaderValue(bodyMaterial_.shader, useVertexColorLoc_, &off, SHADER_UNIFORM_INT);
    }
}

void RobotRig::drawShieldOverlay(const Matrix& body, const Matrix& pelvis,
                                 RigLod lod) const {
    ensureMeshes();
    if (!meshes_) return;
    const SharedMeshes& m = *meshes_;
    const float intensity = std::max(
        0.0f, std::min(1.0f, shieldFlashTimer / kShieldFlashDuration));
    if (intensity <= 0.001f) return;

    // Translucent body-conforming energy shield overlay: wraps every articulated
    // armor piece slightly outward with a Fresnel edge glow instead of an oval
    // bubble, staying nicely transparent so the mech silhouette shows clearly.
    shieldMaterial_.maps[MATERIAL_MAP_DIFFUSE].color =
        Color{65, 248, 175, static_cast<unsigned char>(122.0f * intensity)};

    const bool useSharedBatch =
        (gSharedRobotBatch.active && shieldMaterial_.shader.id != 0 &&
         shieldMaterial_.shader.id == gSharedRobotBatch.shaderId);
    const bool useLocalFast =
        (!useSharedBatch && matModelLoc_ != -1 && matViewLoc_ != -1 &&
         matProjLoc_ != -1 && shieldMaterial_.shader.id != 0);
    const bool switchShieldMode =
        (!useSharedBatch && !useLocalFast && useVertexColorLoc_ != -1);
    if (switchShieldMode) {
        const int mode = 3;  // Fresnel translucent energy shield shader branch
        SetShaderValue(shieldMaterial_.shader, useVertexColorLoc_, &mode, SHADER_UNIFORM_INT);
    }

    const bool fullDetail = (lod == RigLod::Full);
    const Matrix torsoScale = MatrixScale(1.065f, 1.065f, 1.065f);
    const Matrix limbScale = MatrixScale(1.085f, 1.045f, 1.085f);
    const Matrix armScale = MatrixScale(1.085f, 1.085f, 1.045f);
    const auto placed = [&](const Vector3& center, const Matrix& sc) {
        return MatrixMultiply(sc, MatrixTranslate(center.x, center.y, center.z));
    };
    const auto posed = [&](const Vector3& center, const Matrix& sc,
                           float rotX, float rotZ = 0.0f, float rotY = 0.0f) {
        return MatrixMultiply(sc, partTransform(center, rotX, rotZ, rotY));
    };

    BeginBlendMode(BLEND_ALPHA);
    rlDisableDepthMask();
    {
        if (useSharedBatch) {
            gSharedRobotBatch.rebindAfterStateChange(3);
        }
        FastLimbDrawer shieldBatch(useLocalFast ? shieldMaterial_.shader.id : 0u,
                                   matModelLoc_, matViewLoc_, matProjLoc_,
                                   colDiffuseLoc_, mapDiffuseLoc_,
                                   useVertexColorLoc_, 3);
        FastLimbDrawer* activeBatch =
            useSharedBatch ? &gSharedRobotBatch : (shieldBatch.active ? &shieldBatch : nullptr);
        auto emitShield = [&](const Mesh& mesh, const Matrix& local, const Matrix& group) {
            if (activeBatch != nullptr) {
                activeBatch->draw(mesh, shieldMaterial_, local, group);
            } else {
                drawPart(*this, mesh, shieldMaterial_, local, group);
            }
        };

        // Legs (pelvis space; Core LOD skips tiny shin/foot overlay shells)
        for (const int side : {-1, 1}) {
            const bool left = side < 0;
            const int idx = left ? 0 : 1;
            const LegPose leg = lastPoseCached_ ? lastLegPoses_[idx] : legPose(left);
            const Vector3 thighCenter = Vector3Scale(Vector3Add(leg.hip, leg.knee), 0.5f);
            emitShield(m.thigh, posed(thighCenter, limbScale, leg.thighPitch, leg.abduct), pelvis);
            if (fullDetail) {
                const Vector3 shinCenter = Vector3Scale(Vector3Add(leg.knee, leg.ankle), 0.5f);
                emitShield(m.shin, posed(shinCenter, limbScale, leg.shinPitch, leg.abduct), pelvis);
                emitShield(m.foot, posed(leg.footCenter, torsoScale, leg.footPitch, leg.abduct), pelvis);
            }
        }

        // Pelvis & Torso
        emitShield(m.torsoBottom, placed(Vector3{0.0f, build_.torsoBottomY, 0.0f}, torsoScale), pelvis);
        emitShield(m.torsoTop, placed(Vector3{0.0f, build_.torsoTopY, 0.0f}, torsoScale), body);

        // Head (omitted in first-person when hideFace is active)
        if (!hideFace) {
            emitShield(m.head, placed(Vector3{0.0f, build_.headY, 0.0f}, torsoScale), body);
        }

        // Intact Arms (reuses cached arm IK poses; Core LOD skips forearm overlay)
        for (const int side : {-1, 1}) {
            const bool left = side < 0;
            const int idx = left ? 0 : 1;
            if (armDestroyed[idx] ||
                partHidden[static_cast<int>(left ? RobotPart::ArmL : RobotPart::ArmR)]) continue;
            const ArmPose arm = lastPoseCached_ ? lastArmPoses_[idx] : armPose(left);
            const Vector3 upperCenter = Vector3Scale(Vector3Add(arm.shoulder, arm.elbow), 0.5f);
            emitShield(m.upperArm, posed(upperCenter, armScale, arm.upperPitch, 0.0f, arm.upperYaw), body);
            if (fullDetail) {
                const Vector3 lowerCenter = Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f);
                emitShield(m.lowerArm, posed(lowerCenter, armScale, arm.lowerPitch, 0.0f, arm.lowerYaw), body);
            }
        }
    }
    rlEnableDepthMask();
    EndBlendMode();

    if (useSharedBatch) {
        gSharedRobotBatch.rebindAfterStateChange(2);
    } else if (switchShieldMode) {
        const int off = 0;
        SetShaderValue(shieldMaterial_.shader, useVertexColorLoc_, &off, SHADER_UNIFORM_INT);
    }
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

Vector3 RobotRig::shoulderLaserLeftMuzzleWorld() const {
    const Vector3 pivot = shoulderRocketPivot(/*rightSide=*/false);
    const float len = build_.barrelLength * 3.85f * 1.06f;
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
    if (build_.robotClass == RobotClass::ScoutSR1) {
        // Seated cleanly proud above the SR1's slim swept shoulder fin.
        return Vector3{side * (build_.shoulderX * 1.12f),
                       build_.torsoTopY + build_.torsoTopHeight * 0.72f,
                       build_.shoulderZ + build_.torsoTopDepth * 0.12f};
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

Vector3 RobotRig::partAimWorld(RobotPart part) const {
    switch (part) {
        case RobotPart::Head:
            return localToWorld(Vector3{0.0f, build_.headY, 0.0f});
        case RobotPart::Torso:
            return localToWorld(Vector3{0.0f, build_.torsoTopY, 0.0f});
        case RobotPart::ArmL:
            return localToWorld(Vector3{build_.shoulderX,
                                        build_.shoulderY - build_.upperArmLen * 0.45f,
                                        0.0f});
        case RobotPart::ArmR:
            return localToWorld(Vector3{-build_.shoulderX,
                                        build_.shoulderY - build_.upperArmLen * 0.45f,
                                        0.0f});
        case RobotPart::LegL:
            return localToWorldPelvis(Vector3{build_.legOffsetX,
                                              build_.legHeight * 0.55f,
                                              0.0f});
        case RobotPart::LegR:
            return localToWorldPelvis(Vector3{-build_.legOffsetX,
                                              build_.legHeight * 0.55f,
                                              0.0f});
        default:
            return localToWorld(Vector3{0.0f, build_.torsoTopY, 0.0f});
    }
}
Vector3 RobotRig::headCenterWorld() const {
    return localToWorld(Vector3{0.0f, build_.headY, 0.0f});
}

Vector3 RobotRig::headFaceWorld() const {
    if (build_.bird) {
        return localToWorld(Vector3{0.0f, build_.headY + build_.headHeight * 0.04f,
                                    build_.headDepth * 0.56f});
    }
    return localToWorld(Vector3{0.0f, build_.headY + build_.headHeight * 0.05f,
                                build_.headDepth * 0.54f + 0.04f});
}

Vector3 RobotRig::rocketMuzzleWorld(bool rightSide) const {
    // Exact world-space front nozzle tip of the visible shoulder-mounted rocket
    // launcher, tracking body yaw, aim pitch, and walk swagger identically to
    // the drawn pod geometry.
    const Vector3 pivot = shoulderRocketPivot(rightSide);
    const Vector3 aimDir{0.0f, std::sin(armAimPitch), std::cos(armAimPitch)};
    return localToWorld(Vector3Add(pivot, Vector3Scale(aimDir, shoulderRocketNozzleZ())));
}

Vector3 RobotRig::missileMuzzleWorld(bool rightSide, int tubeIndex) const {
    Vector3 pivot = shoulderRocketPivot(rightSide);
    if (hasShoulderRocket(rightSide)) {
        pivot.y += build_.torsoTopHeight * 0.42f;
        pivot.x *= 0.84f;
    }
    const bool isScout = (build_.robotClass == RobotClass::ScoutSR1);
    const float r = build_.lowerArmWidth * (isScout ? 0.56f : 0.45f);
    const float len = build_.barrelLength * 3.05f;
    const Vector2 tubeOffs[3] = {
        {-r * 0.52f, -r * 0.38f},
        { 0.0f,       r * 0.46f},
        { r * 0.52f, -r * 0.38f},
    };
    const int idx = std::clamp(tubeIndex, 0, 2);
    const Vector3 aimDir{0.0f, std::sin(armAimPitch), std::cos(armAimPitch)};
    const Vector3 upDir{0.0f, std::cos(armAimPitch), -std::sin(armAimPitch)};
    const Vector3 localTip = Vector3Add(
        pivot,
        Vector3Add(
            Vector3Add(Vector3Scale(aimDir, len * 0.86f), Vector3Scale(upDir, tubeOffs[idx].y)),
            Vector3{tubeOffs[idx].x, 0.0f, 0.0f}));
    return localToWorld(localTip);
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

Vector3 RobotRig::backThrusterWorld(bool left) const {
    const float side = left ? 1.0f : -1.0f;
    const float hw = build_.torsoTopWidth * 0.5f;
    const float hd = build_.torsoTopDepth * 0.5f;
    return localToWorld(Vector3{
        side * hw * 0.42f,
        build_.torsoTopY - build_.torsoTopHeight * 0.40f,
        -hd * 1.44f,
    });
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
                       RobotPart part, bool pelvisSpace, float roll = 0.0f,
                       float yawOffset = 0.0f) {
        const Vector3 centerWorld =
            pelvisSpace ? localToWorldPelvis(centerLocal) : localToWorld(centerLocal);
        const float spaceYaw = (pelvisSpace ? pelvisYaw : yaw) + yawOffset;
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
    // Sleek compact head hitbox: hugs the tapered helmet profile tightly so
    // off-center weapon fire skims past the angled brow/cheeks instead of clipping corners.
    testObb(Vector3{0.0f, build_.headY, 0.0f},
            Vector3{build_.headWidth * 0.46f, build_.headHeight * 0.45f, build_.headDepth * 0.47f},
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

    // Left-shoulder mounted laser rifle on MR1 & MR3 (routed to Torso).
    if (build_.shoulderLaserLeft) {
        const float len = build_.barrelLength * 3.85f;
        const Vector3 aimDir{0.0f, std::sin(armAimPitch), std::cos(armAimPitch)};
        const Vector3 pivot = shoulderRocketPivot(/*rightSide=*/false);
        const Vector3 center = Vector3Add(pivot, Vector3Scale(aimDir, len * 0.35f));
        testObb(center,
                Vector3{build_.lowerArmWidth * 0.44f, build_.lowerArmWidth * 0.44f,
                        len * 0.62f},
                -armAimPitch, RobotPart::Torso, false, swaggerRoll);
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

    // Shoulder-mounted 3-cell homing missile pods.
    if (build_.shoulderMissileRight || build_.shoulderMissileLeft) {
        const float len = build_.barrelLength * 3.05f;
        const Vector3 aimDir{0.0f, std::sin(armAimPitch), std::cos(armAimPitch)};
        const bool mounts[2] = {build_.shoulderMissileRight, build_.shoulderMissileLeft};
        for (int idx = 0; idx < 2; ++idx) {
            if (!mounts[idx]) continue;
            const bool rightSide = (idx == 0);
            Vector3 pivot = shoulderRocketPivot(rightSide);
            if (hasShoulderRocket(rightSide)) {
                pivot.y += build_.torsoTopHeight * 0.42f;
                pivot.x *= 0.84f;
            }
            const Vector3 center = Vector3Add(pivot, Vector3Scale(aimDir, len * 0.20f));
            testObb(center,
                    Vector3{build_.lowerArmWidth * 0.52f, build_.lowerArmWidth * 0.48f,
                            len * 0.54f},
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
                arm.upperPitch, armPart, false, swaggerRoll, arm.upperYaw);
        testObb(lowerCenter,
                Vector3{build_.lowerArmWidth * 0.5f, build_.lowerArmWidth * 0.5f, build_.lowerArmLen * 0.5f},
                arm.lowerPitch, armPart, false, swaggerRoll, arm.lowerYaw);
        testObb(arm.wrist,
                Vector3{build_.lowerArmWidth * 0.5714f, build_.lowerArmWidth * 0.4643f,
                        build_.lowerArmWidth * 0.4643f},
                arm.lowerPitch, armPart, false, swaggerRoll, arm.lowerYaw);
    }

    if (hit && partOut != nullptr) *partOut = hitPart;
    return hit ? best : -1.0f;
}
