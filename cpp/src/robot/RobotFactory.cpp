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
        /** Corner chamfer shape: 0 = diamond, ~0.35 = beveled armor hex/oct, 1 = rounded ellipse. */
        float roundness = 0.55f;
    };

    /**
     * Add a sleek multi-ring lofted armor hull along local Y (then optionally
     * rotated/translated). Uses an N-sided chamfered/elliptical cross-section
     * with outward-facing bevels and caps — eliminates boxy 90-degree crates.
     */
    void addLoftedHull(const std::vector<LoftRing>& rings, int slices = 8,
                       const Vector3& offset = {0.0f, 0.0f, 0.0f},
                       float rx = 0.0f, float ry = 0.0f, float rz = 0.0f,
                       bool smoothSideNormals = false) {
        if (rings.size() < 2 || slices < 3) return;
        const size_t ringCount = rings.size();
        std::vector<std::vector<Vector3>> pts(ringCount, std::vector<Vector3>(slices));
        std::vector<std::vector<Vector3>> radNrm(ringCount, std::vector<Vector3>(slices));

        for (size_t r = 0; r < ringCount; ++r) {
            const LoftRing& ring = rings[r];
            for (int s = 0; s < slices; ++s) {
                // Shift by half-slice so flat front/back/side armor facets align cleanly.
                const float angle = (2.0f * PI * (static_cast<float>(s) + 0.5f)) /
                                    static_cast<float>(slices);
                const float ca = std::cos(angle);
                const float sa = std::sin(angle);
                // Blend between rounded ellipse and crisp chamfered superellipse.
                const float expPow = 1.0f - 0.35f * std::clamp(ring.roundness, 0.0f, 1.0f);
                const float sx = std::copysign(std::pow(std::fabs(ca), expPow), ca);
                const float sz = std::copysign(std::pow(std::fabs(sa), expPow), sa);
                Vector3 local{ring.offsetX + sx * ring.rx, ring.y,
                              ring.offsetZ + sz * ring.rz};
                pts[r][static_cast<size_t>(s)] =
                    Vector3Add(offset, rotateVec(local, rx, ry, rz));
                Vector3 rn{ca / std::max(ring.rx, 1e-4f), 0.0f,
                           sa / std::max(ring.rz, 1e-4f)};
                const float rlen = Vector3Length(rn);
                if (rlen > 1e-5f) rn = Vector3Scale(rn, 1.0f / rlen);
                radNrm[r][static_cast<size_t>(s)] = rotateVec(rn, rx, ry, rz);
            }
        }

        // Side bands (CCW outward winding: looking from outside, s -> s+1 goes right?
        // In XZ with angle from +X toward +Z: +X -> +Z is clockwise from +Y, so
        // s+1 -> s on bottom to top winds CCW outward).
        for (size_t r = 0; r + 1 < ringCount; ++r) {
            for (int s = 0; s < slices; ++s) {
                const int sn = (s + 1) % slices;
                const Vector3& p00 = pts[r][static_cast<size_t>(sn)];
                const Vector3& p10 = pts[r][static_cast<size_t>(s)];
                const Vector3& p11 = pts[r + 1][static_cast<size_t>(s)];
                const Vector3& p01 = pts[r + 1][static_cast<size_t>(sn)];
                if (smoothSideNormals) {
                    const Vector3& n00 = radNrm[r][static_cast<size_t>(sn)];
                    const Vector3& n10 = radNrm[r][static_cast<size_t>(s)];
                    const Vector3& n11 = radNrm[r + 1][static_cast<size_t>(s)];
                    const Vector3& n01 = radNrm[r + 1][static_cast<size_t>(sn)];
                    addTri(p00, p10, p11, n00, n10, n11);
                    addTri(p00, p11, p01, n00, n11, n01);
                } else {
                    addFlatQuad(p00, p10, p11, p01);
                }
            }
        }

        // Bottom cap (facing -Y).
        {
            const LoftRing& bot = rings.front();
            const Vector3 center = Vector3Add(
                offset, rotateVec(Vector3{bot.offsetX, bot.y, bot.offsetZ}, rx, ry, rz));
            const Vector3 n = rotateVec(Vector3{0.0f, -1.0f, 0.0f}, rx, ry, rz);
            for (int s = 0; s < slices; ++s) {
                const int sn = (s + 1) % slices;
                addTri(center, pts[0][static_cast<size_t>(s)],
                       pts[0][static_cast<size_t>(sn)], n, n, n);
            }
        }
        // Top cap (facing +Y).
        {
            const LoftRing& top = rings.back();
            const Vector3 center = Vector3Add(
                offset, rotateVec(Vector3{top.offsetX, top.y, top.offsetZ}, rx, ry, rz));
            const Vector3 n = rotateVec(Vector3{0.0f, 1.0f, 0.0f}, rx, ry, rz);
            for (int s = 0; s < slices; ++s) {
                const int sn = (s + 1) % slices;
                addTri(center, pts.back()[static_cast<size_t>(sn)],
                       pts.back()[static_cast<size_t>(s)], n, n, n);
            }
        }
    }

    /** Add a sleek beveled box (octagonal chamfered hull) at `center`. */
    void addBevelBox(const Vector3& center, const Vector3& size, float bevelFrac = 0.16f,
                     float rx = 0.0f, float ry = 0.0f, float rz = 0.0f) {
        const float hx = size.x * 0.5f;
        const float hy = size.y * 0.5f;
        const float hz = size.z * 0.5f;
        const float b = std::clamp(bevelFrac, 0.04f, 0.35f);
        const float yIn = hy * (1.0f - b);
        const std::vector<LoftRing> rings = {
            {-hy, hx * (1.0f - b * 0.7f), hz * (1.0f - b * 0.7f), 0.0f, 0.0f, 0.30f},
            {-yIn, hx, hz, 0.0f, 0.0f, 0.30f},
            {yIn, hx, hz, 0.0f, 0.0f, 0.30f},
            {hy, hx * (1.0f - b * 0.7f), hz * (1.0f - b * 0.7f), 0.0f, 0.0f, 0.30f},
        };
        addLoftedHull(rings, 8, center, rx, ry, rz, false);
    }

    /** Add a smooth cylinder/frustum centered at `center` along local Y. */
    void addCylinder(const Vector3& center, float rBottom, float rTop, float height,
                     int slices = 10, float rx = 0.0f, float ry = 0.0f,
                     float rz = 0.0f) {
        const float hy = height * 0.5f;
        const std::vector<LoftRing> rings = {
            {-hy, rBottom, rBottom, 0.0f, 0.0f, 1.0f},
            {hy, rTop, rTop, 0.0f, 0.0f, 1.0f},
        };
        addLoftedHull(rings, slices, center, rx, ry, rz, true);
    }

    /** Add a smooth low-poly ellipsoid joint centered at `center`. */
    void addEllipsoid(const Vector3& center, float radX, float radY, float radZ,
                      int ringsCount = 5, int slices = 10) {
        std::vector<LoftRing> rings;
        rings.reserve(static_cast<size_t>(ringsCount) + 2);
        for (int i = 0; i <= ringsCount + 1; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(ringsCount + 1);
            const float phi = -PI * 0.5f + t * PI;
            const float c = std::max(0.05f, std::cos(phi));
            const float s = std::sin(phi);
            rings.push_back(LoftRing{s * radY, c * radX, c * radZ, 0.0f, 0.0f, 1.0f});
        }
        addLoftedHull(rings, slices, center, 0.0f, 0.0f, 0.0f, true);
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
    Mesh lowerArmBody{}, gunAccent{}, gunDetail{};

    explicit SharedMeshes(const RobotBuild& b) {
        // --- Sleek Thigh (sculpted tapered armor greave + inner piston/conduit) ---
        {
            MeshBuilder body, detail;
            const float hl = b.thighLen * 0.5f;
            const float r = b.thighWidth * 0.52f;
            body.addLoftedHull({
                {-hl, r * 0.72f, r * 0.80f, 0.0f, 0.0f, 0.60f},
                {-hl * 0.25f, r * 0.92f, r * 1.05f, 0.0f, r * 0.08f, 0.55f},
                {hl * 0.55f, r * 1.06f, r * 1.15f, 0.0f, r * 0.12f, 0.45f},
                {hl, r * 0.82f, r * 0.88f, 0.0f, 0.0f, 0.55f},
            }, 8);
            // Front armor ridge.
            body.addBevelBox(Vector3{0.0f, hl * 0.12f, r * 0.82f},
                             Vector3{r * 0.85f, b.thighLen * 0.62f, r * 0.34f},
                             0.25f, -0.06f, 0.0f, 0.0f);
            // Rear hydraulic cylinder.
            detail.addCylinder(Vector3{0.0f, 0.0f, -r * 0.72f},
                               r * 0.22f, r * 0.18f, b.thighLen * 0.76f, 8);
            thighBody = body.upload();
            thighDetail = detail.upload();
        }

        // --- Sleek Shin (tapered greave + angled knee guard + rear thruster calf) ---
        {
            MeshBuilder body, detail;
            const float hl = b.shinLen * 0.5f;
            const float r = b.shinWidth * 0.54f;
            body.addLoftedHull({
                {-hl, r * 0.62f, r * 0.68f, 0.0f, 0.0f, 0.65f},
                {-hl * 0.15f, r * 0.95f, r * 1.12f, 0.0f, -r * 0.10f, 0.50f},
                {hl * 0.65f, r * 1.08f, r * 1.18f, 0.0f, r * 0.10f, 0.45f},
                {hl, r * 0.84f, r * 0.90f, 0.0f, 0.0f, 0.60f},
            }, 8);
            // Angled sleek knee guard crest extending above the knee joint.
            body.addBevelBox(Vector3{0.0f, hl * 0.88f, r * 0.88f},
                             Vector3{r * 1.15f, b.shinLen * 0.34f, r * 0.46f},
                             0.28f, -0.22f, 0.0f, 0.0f);
            // Twin hydraulic knee actuators on the back of the shin.
            detail.addCylinder(Vector3{-r * 0.42f, hl * 0.30f, -r * 0.68f},
                               r * 0.16f, r * 0.14f, b.shinLen * 0.56f, 8);
            detail.addCylinder(Vector3{r * 0.42f, hl * 0.30f, -r * 0.68f},
                               r * 0.16f, r * 0.14f, b.shinLen * 0.56f, 8);
            shinBody = body.upload();
            shinDetail = detail.upload();
        }

        // --- Sleek Wedge Mecha Foot (sloped toe + heel stabilizer spur) ---
        {
            MeshBuilder accent, detail;
            const float hw = b.footWidth * 0.52f;
            const float hh = b.footHeight * 0.5f;
            const float hl = b.footLength * 0.5f;
            // Forward armored wedge tapering smoothly toward the toe.
            accent.addLoftedHull({
                {-hh, hw * 1.05f, hl * 1.02f, 0.0f, 0.0f, 0.35f},
                {0.0f, hw * 0.92f, hl * 0.86f, 0.0f, -hl * 0.06f, 0.40f},
                {hh, hw * 0.58f, hl * 0.46f, 0.0f, -hl * 0.24f, 0.45f},
            }, 8);
            // Sleek rear heel spur.
            detail.addBevelBox(Vector3{0.0f, -hh * 0.35f, -hl * 0.78f},
                               Vector3{b.footWidth * 0.52f, b.footHeight * 0.55f,
                                       b.footLength * 0.34f},
                               0.22f, 0.15f, 0.0f, 0.0f);
            // Ankle collar cylinder.
            detail.addCylinder(Vector3{0.0f, hh * 0.85f, -b.footForward},
                               hw * 0.55f, hw * 0.48f, b.footHeight * 0.65f, 10);
            footAccent = accent.upload();
            footDetail = detail.upload();
        }

        // --- Rounded Articulated Ball/Barrel Joint (shoulders, elbows, knees) ---
        {
            MeshBuilder joint;
            const float r = b.thighWidth * 0.44f;
            joint.addEllipsoid(Vector3{0.0f, 0.0f, 0.0f}, r * 0.95f, r * 0.85f, r * 0.95f, 4, 10);
            joint.addCylinder(Vector3{0.0f, 0.0f, 0.0f}, r * 0.48f, r * 0.48f,
                              r * 2.15f, 10, 0.0f, 0.0f, PI * 0.5f);
            jointAccent = joint.upload();
        }

        // --- Sleek Pelvis / Lower Torso (armored waist + hip skirts) ---
        {
            MeshBuilder body, detail;
            const float hh = b.torsoBottomHeight * 0.5f;
            const float hw = b.torsoWidth * 0.5f;
            const float hd = b.torsoDepth * 0.5f;
            body.addLoftedHull({
                {-hh, hw * 0.66f, hd * 0.76f, 0.0f, 0.0f, 0.42f},
                {-hh * 0.15f, hw * 0.98f, hd * 0.98f, 0.0f, hd * 0.06f, 0.38f},
                {hh * 0.55f, hw * 0.88f, hd * 0.90f, 0.0f, hd * 0.04f, 0.42f},
                {hh, hw * 0.76f, hd * 0.80f, 0.0f, 0.0f, 0.48f},
            }, 8);
            // Central pelvic armor skirt (angled forward).
            body.addBevelBox(Vector3{0.0f, -hh * 0.25f, hd * 0.74f},
                             Vector3{hw * 0.64f, b.torsoBottomHeight * 0.78f, hd * 0.42f},
                             0.24f, -0.18f, 0.0f, 0.0f);
            // Hip actuator collars + abdominal ribbed vents.
            for (const float side : {-1.0f, 1.0f}) {
                detail.addCylinder(Vector3{side * b.legOffsetX * 0.85f, -hh * 0.65f, 0.0f},
                                   hw * 0.24f, hw * 0.24f, hw * 0.42f, 10,
                                   0.0f, 0.0f, PI * 0.5f);
            }
            for (int r = 0; r < 2; ++r) {
                detail.addBevelBox(Vector3{0.0f, hh * (0.28f + r * 0.34f), hd * 0.86f},
                                   Vector3{hw * 0.96f, b.torsoBottomHeight * 0.14f, hd * 0.20f},
                                   0.20f);
            }
            torsoBottomBody = body.upload();
            torsoBottomDetail = detail.upload();
        }

        // --- Sleek Upper Torso (athletic V-taper + swept pauldrons + thruster pack) ---
        {
            MeshBuilder body, accent, detail;
            const float hh = b.torsoTopHeight * 0.5f;
            const float hw = b.torsoTopWidth * 0.5f;
            const float hd = b.torsoTopDepth * 0.5f;

            // Main sculpted V-tapered chest hull (narrow waist -> broad angled chest -> beveled collar).
            body.addLoftedHull({
                {-hh, b.torsoWidth * 0.39f, b.torsoDepth * 0.42f, 0.0f, 0.0f, 0.48f},
                {-hh * 0.20f, hw * 0.96f, hd * 1.04f, 0.0f, hd * 0.09f, 0.40f},
                {hh * 0.48f, hw * 1.08f, hd * 1.02f, 0.0f, hd * 0.10f, 0.36f},
                {hh, hw * 0.78f, hd * 0.74f, 0.0f, -hd * 0.04f, 0.44f},
            }, 8);

            // Swept angular shoulder pauldrons (sloped outward & hugging the shoulder).
            const float padY = (b.shoulderY - b.torsoTopY) + b.torsoTopHeight * 0.22f;
            for (const float side : {-1.0f, 1.0f}) {
                // Upper curved pauldron cap.
                body.addLoftedHull({
                    {-b.torsoTopHeight * 0.14f, b.shoulderX * 0.42f, b.shoulderX * 0.44f,
                     0.0f, 0.0f, 0.42f},
                    {b.torsoTopHeight * 0.05f, b.shoulderX * 0.46f, b.shoulderX * 0.46f,
                     0.0f, 0.0f, 0.36f},
                    {b.torsoTopHeight * 0.20f, b.shoulderX * 0.26f, b.shoulderX * 0.32f,
                     -side * b.shoulderX * 0.12f, 0.0f, 0.45f},
                }, 8, Vector3{side * (b.shoulderX * 0.96f), padY, b.shoulderZ},
                    0.0f, 0.0f, -side * 0.24f);
                // Slept outer wing guard hugging the upper arm.
                detail.addBevelBox(
                    Vector3{side * (b.shoulderX * 1.24f), padY - b.torsoTopHeight * 0.12f,
                            b.shoulderZ - 0.02f},
                    Vector3{b.shoulderX * 0.14f, b.torsoTopHeight * 0.42f,
                            b.shoulderX * 0.56f},
                    0.26f, 0.0f, 0.0f, side * 0.20f);
                // Accent crest strip atop each pauldron.
                accent.addBevelBox(
                    Vector3{side * (b.shoulderX * 0.92f), padY + b.torsoTopHeight * 0.16f,
                            b.shoulderZ + 0.02f},
                    Vector3{b.shoulderX * 0.46f, b.torsoTopHeight * 0.08f,
                            b.shoulderX * 0.28f},
                    0.24f, 0.0f, 0.0f, -side * 0.24f);
            }

            // Sculpted angled pectoral armor shield (accent).
            accent.addLoftedHull({
                {-b.torsoTopHeight * 0.32f, hw * 0.46f, hd * 0.30f, 0.0f, 0.0f, 0.35f},
                {0.0f, hw * 0.72f, hd * 0.36f, 0.0f, hd * 0.12f, 0.30f},
                {b.torsoTopHeight * 0.28f, hw * 0.62f, hd * 0.26f, 0.0f, hd * 0.04f, 0.35f},
            }, 8, Vector3{0.0f, -b.torsoTopHeight * 0.02f, hd * 0.94f});
            // Central sternum intake detail.
            detail.addBevelBox(Vector3{0.0f, -b.torsoTopHeight * 0.04f, hd * 1.26f},
                               Vector3{hw * 0.34f, b.torsoTopHeight * 0.22f, hd * 0.14f},
                               0.22f);

            // Streamlined sloped twin-thruster backpack hugging the upper back.
            const float packZ = -hd * 1.02f;
            body.addLoftedHull({
                {-b.torsoTopHeight * 0.36f, hw * 0.48f, hd * 0.38f, 0.0f, 0.0f, 0.42f},
                {b.torsoTopHeight * 0.10f, hw * 0.56f, hd * 0.46f, 0.0f, -hd * 0.08f, 0.38f},
                {b.torsoTopHeight * 0.42f, hw * 0.34f, hd * 0.28f, 0.0f, hd * 0.06f, 0.45f},
            }, 8, Vector3{0.0f, b.torsoTopHeight * 0.06f, packZ});
            // Twin angled exhaust nozzles.
            for (const float side : {-1.0f, 1.0f}) {
                detail.addCylinder(
                    Vector3{side * hw * 0.28f, -b.torsoTopHeight * 0.22f,
                            packZ - hd * 0.24f},
                    hw * 0.16f, hw * 0.12f, b.torsoTopHeight * 0.30f, 10,
                    0.28f, 0.0f, 0.0f);
            }

            torsoTopBody = body.upload();
            torsoTopAccent = accent.upload();
            torsoTopDetail = detail.upload();
        }

        // --- Sleek Aerodynamic Head + Integrated Neck Collar + Visor ---
        {
            MeshBuilder body, accent, detail, visorBuilder;
            const float hw = b.headWidth * 0.5f;
            const float hh = b.headHeight * 0.5f;
            const float hd = b.headDepth * 0.5f;

            // Tapered armored neck cylinder extending smoothly from chin into torso collar.
            const float nSpan = neckSpan(b) + b.headHeight * 0.45f;
            detail.addCylinder(Vector3{0.0f, -hh - neckSpan(b) * 0.45f, 0.0f},
                               hw * 0.58f, hw * 0.48f, nSpan, 10);

            if (b.bird) {
                // Heavy bird-class: sculpted low-profile angular avian cowl
                // sweeping forward into an armored prow + swept twin crest fins.
                body.addLoftedHull({
                    {-hh, hw * 0.64f, hd * 0.72f, 0.0f, hd * 0.14f, 0.40f},
                    {-hh * 0.10f, hw * 1.02f, hd * 1.06f, 0.0f, hd * 0.18f, 0.35f},
                    {hh * 0.45f, hw * 0.94f, hd * 1.00f, 0.0f, hd * 0.06f, 0.38f},
                    {hh, hw * 0.56f, hd * 0.72f, 0.0f, -hd * 0.14f, 0.45f},
                }, 8);
                // Swept aerodynamic twin crest fins.
                for (const float side : {-1.0f, 1.0f}) {
                    accent.addBevelBox(
                        Vector3{side * hw * 0.34f, hh * 0.96f, -hd * 0.24f},
                        Vector3{hw * 0.16f, b.headHeight * 0.56f, b.headDepth * 0.62f},
                        0.28f, -0.42f, 0.0f, -side * 0.18f);
                }
                // Angled glowing twin avian optics.
                for (const float side : {-1.0f, 1.0f}) {
                    visorBuilder.addBevelBox(
                        Vector3{side * hw * 0.46f, hh * 0.18f, hd * 1.06f},
                        Vector3{b.headWidth * 0.22f, b.headHeight * 0.18f,
                                b.headDepth * 0.22f},
                        0.25f, 0.0f, side * 0.24f, -side * 0.12f);
                }
            } else {
                // Standard humanoid: aerodynamic swept-back visor helmet with
                // tapered chin, sculpted brow, and crown ridge.
                body.addLoftedHull({
                    {-hh, hw * 0.60f, hd * 0.66f, 0.0f, hd * 0.14f, 0.42f},
                    {-hh * 0.20f, hw * 0.94f, hd * 0.94f, 0.0f, hd * 0.08f, 0.42f},
                    {hh * 0.38f, hw * 1.02f, hd * 1.04f, 0.0f, -hd * 0.04f, 0.44f},
                    {hh, hw * 0.58f, hd * 0.74f, 0.0f, -hd * 0.16f, 0.50f},
                }, 10);
                // Swept central crown fin (accent).
                accent.addBevelBox(Vector3{0.0f, hh * 0.96f, -hd * 0.14f},
                                   Vector3{hw * 0.24f, b.headHeight * 0.24f,
                                           b.headDepth * 0.64f},
                                   0.30f, -0.22f, 0.0f, 0.0f);
                // Side ear-pod comms/vents (detail).
                for (const float side : {-1.0f, 1.0f}) {
                    detail.addCylinder(Vector3{side * hw * 0.98f, hh * 0.04f, -hd * 0.06f},
                                       hh * 0.30f, hh * 0.24f, hw * 0.24f, 10,
                                       0.0f, 0.0f, PI * 0.5f);
                }
                // Sleek wrap-around recessed visor bar hugging the helmet brow.
                visorBuilder.addLoftedHull({
                    {-b.headHeight * 0.11f, hw * 0.84f, hd * 0.30f, 0.0f, 0.0f, 0.45f},
                    {b.headHeight * 0.11f, hw * 0.90f, hd * 0.32f, 0.0f, -hd * 0.04f, 0.45f},
                }, 8, Vector3{0.0f, b.headHeight * 0.06f, hd * 0.86f});
            }

            headBody = body.upload();
            headAccent = accent.upload();
            headDetail = detail.upload();
            visor = visorBuilder.upload();
        }

        // --- Sleek Upper Arm (aligned along local +Z, matching armPose & rayHit) ---
        {
            MeshBuilder body, detail;
            const float hl = b.upperArmLen * 0.5f;
            const float r = b.upperArmWidth * 0.54f;
            // Loft along Y then rotate +PI/2 about X so local +Y maps to +Z.
            body.addLoftedHull({
                {-hl, r * 0.84f, r * 0.88f, 0.0f, 0.0f, 0.55f},
                {-hl * 0.15f, r * 1.08f, r * 1.12f, 0.0f, 0.0f, 0.46f},
                {hl * 0.55f, r * 0.96f, r * 1.02f, 0.0f, 0.0f, 0.50f},
                {hl, r * 0.74f, r * 0.78f, 0.0f, 0.0f, 0.60f},
            }, 8, Vector3{0.0f, 0.0f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            detail.addCylinder(Vector3{0.0f, -r * 0.70f, 0.0f},
                               r * 0.18f, r * 0.16f, b.upperArmLen * 0.78f, 8,
                               PI * 0.5f, 0.0f, 0.0f);
            upperArmBody = body.upload();
            upperArmDetail = detail.upload();
        }

        // --- Sleek Lower Arm + Tapered Railgun Shroud & Barrel (aligned along local +Z) ---
        {
            MeshBuilder body, gun, detail;
            const float hl = b.lowerArmLen * 0.5f;
            const float r = b.lowerArmWidth * 0.54f;
            body.addLoftedHull({
                {-hl, r * 0.82f, r * 0.88f, 0.0f, 0.0f, 0.55f},
                {0.0f, r * 1.06f, r * 1.14f, 0.0f, 0.0f, 0.44f},
                {hl, r * 0.86f, r * 0.94f, 0.0f, 0.0f, 0.50f},
            }, 8, Vector3{0.0f, 0.0f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);

            // Sleek forearm weapon cowling + twin-vented cylindrical barrel
            // centered around the wrist (z = 0) extending to +barrelLength.
            gun.addLoftedHull({
                {-b.lowerArmWidth * 0.45f, r * 1.02f, r * 0.98f, 0.0f, 0.0f, 0.42f},
                {b.barrelLength * 0.35f, r * 0.86f, r * 0.82f, 0.0f, 0.0f, 0.45f},
                {b.barrelLength * 0.65f, r * 0.54f, r * 0.54f, 0.0f, 0.0f, 0.60f},
            }, 8, Vector3{0.0f, 0.0f, 0.0f}, PI * 0.5f, 0.0f, 0.0f);
            // Main energy barrel protruding cleanly to the muzzle tip.
            gun.addCylinder(Vector3{0.0f, 0.0f, b.barrelLength * 0.52f},
                            b.upperArmWidth * 0.24f, b.upperArmWidth * 0.20f,
                            b.barrelLength * 1.05f, 10, PI * 0.5f, 0.0f, 0.0f);
            // Barrel cooling shroud + elbow hydraulic rods.
            detail.addCylinder(Vector3{0.0f, r * 0.52f, b.barrelLength * 0.25f},
                               b.upperArmWidth * 0.11f, b.upperArmWidth * 0.10f,
                               b.barrelLength * 0.72f, 8, PI * 0.5f, 0.0f, 0.0f);
            detail.addCylinder(Vector3{0.0f, -r * 0.52f, b.barrelLength * 0.25f},
                               b.upperArmWidth * 0.11f, b.upperArmWidth * 0.10f,
                               b.barrelLength * 0.72f, 8, PI * 0.5f, 0.0f, 0.0f);

            lowerArmBody = body.upload();
            gunAccent = gun.upload();
            gunDetail = detail.upload();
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
        freeMesh(gunAccent);
        freeMesh(gunDetail);
    }

    SharedMeshes(const SharedMeshes&) = delete;
    SharedMeshes& operator=(const SharedMeshes&) = delete;

    static std::shared_ptr<SharedMeshes> acquire(const RobotBuild& build) {
        static std::weak_ptr<SharedMeshes> cache[2];
        const int slot = build.bird ? 1 : 0;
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
    scaleSkeleton(build, 2.13f);  // top of head ~ level-3 floor (6.84u)
    return build;
}

RobotBuild heavyBuild() {
    RobotBuild build;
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
    // stout legs, broad V-tapered carapace torso, aerodynamic crested cowl.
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
    build.shoulderX = 0.92f;
    build.shoulderY = 2.05f;
    build.shoulderZ = 0.16f;
    build.upperArmLen = 0.52f;
    build.upperArmWidth = 0.36f;
    build.lowerArmLen = 0.46f;
    build.lowerArmWidth = 0.32f;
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

RobotRig::ArmPose RobotRig::armPose(bool left) const {
    ArmPose pose;
    const float side = left ? -1.0f : 1.0f;
    const float shoulderElev = shoulderElevation();

    // Outward slope shared with the first-person viewmodel: the whole arm
    // chain yaws away from the body center by kArmSplay so scene robots
    // splay out exactly like the drawn viewmodel arms.
    const float splayYaw = side * kArmSplay;
    const float splaySin = std::sin(splayYaw);
    const float splayCos = std::cos(splayYaw);

    pose.shoulder = Vector3{side * build_.shoulderX, build_.shoulderY, build_.shoulderZ};
    const Vector3 upperDir{splaySin * std::cos(shoulderElev), std::sin(shoulderElev),
                           splayCos * std::cos(shoulderElev)};
    const Vector3 lowerDir{splaySin * std::cos(armAimPitch), std::sin(armAimPitch),
                           splayCos * std::cos(armAimPitch)};

    pose.elbow = Vector3Add(pose.shoulder, Vector3Scale(upperDir, build_.upperArmLen));
    pose.wrist = Vector3Add(pose.elbow, Vector3Scale(lowerDir, build_.lowerArmLen));
    pose.muzzle = Vector3Add(pose.wrist, Vector3Scale(lowerDir, build_.barrelLength));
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
                         const Material* overrideMaterial, float scale, RigLod lod) const {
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

    // --- Head / neck / visor (body space; skipped completely in first person) -
    if (!hideFace) {
        const Matrix headXf = placed(Vector3{0.0f, build_.headY, 0.0f});
        drawPart(*this, m.headBody, bodyMat, headXf, body);
        drawPart(*this, m.visor, visorMat, headXf, body);
        if (detail) {
            drawPart(*this, m.headAccent, accentMat, headXf, body);
            drawPart(*this, m.headDetail, detailMat, headXf, body);
        }
    }

    // --- Arms (body space): rounded joints + Z-aligned tapered armor sleeves --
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

        const Matrix gunXf = part(arm.wrist, arm.lowerPitch, 0.0f, arm.lowerYaw);
        drawPart(*this, m.gunAccent, accentMat, gunXf, body);
        if (detail) drawPart(*this, m.gunDetail, detailMat, gunXf, body);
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

Vector3 RobotRig::rocketMuzzleWorld() const {
    // Shoulder-mounted pod above the right shoulder plate; body space tracks
    // the aim yaw (plus walk swagger) like the arm muzzles do.
    return localToWorld(Vector3{build_.shoulderX, build_.shoulderY + 0.35f, 0.0f});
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
