#include "robot/RobotFactory.hpp"

#include <array>

#include "math/Geom.hpp"

namespace {

/**
 * Upload a hand-built mesh (positions/normals/uv per vertex + quad indices as
 * paired triangles). Colors default to white like GenMeshCube so the rig
 * materials tint the geometry.
 */
Mesh uploadQuadMesh(const std::vector<float>& vertices, const std::vector<float>& normals,
                    const std::vector<float>& uvs, int quadCount) {
    Mesh mesh{};
    const int vertexCount = quadCount * 4;
    mesh.vertexCount = vertexCount;
    mesh.triangleCount = quadCount * 2;
    mesh.vertices = static_cast<float*>(RL_MALLOC(static_cast<size_t>(vertexCount) * 3 *
                                                  sizeof(float)));
    mesh.normals = static_cast<float*>(RL_MALLOC(static_cast<size_t>(vertexCount) * 3 *
                                                 sizeof(float)));
    mesh.texcoords = static_cast<float*>(RL_MALLOC(static_cast<size_t>(vertexCount) * 2 *
                                                   sizeof(float)));
    mesh.colors = static_cast<unsigned char*>(RL_MALLOC(static_cast<size_t>(vertexCount) *
                                                        4 * sizeof(unsigned char)));
    mesh.indices = static_cast<unsigned short*>(
        RL_MALLOC(static_cast<size_t>(quadCount) * 6 * sizeof(unsigned short)));
    std::memcpy(mesh.vertices, vertices.data(),
                static_cast<size_t>(vertexCount) * 3 * sizeof(float));
    std::memcpy(mesh.normals, normals.data(),
                static_cast<size_t>(vertexCount) * 3 * sizeof(float));
    std::memcpy(mesh.texcoords, uvs.data(),
                static_cast<size_t>(vertexCount) * 2 * sizeof(float));
    for (int i = 0; i < vertexCount; ++i) {
        mesh.colors[i * 4 + 0] = 255;
        mesh.colors[i * 4 + 1] = 255;
        mesh.colors[i * 4 + 2] = 255;
        mesh.colors[i * 4 + 3] = 255;
    }
    for (int q = 0; q < quadCount; ++q) {
        const unsigned short base = static_cast<unsigned short>(q * 4);
        mesh.indices[q * 6 + 0] = base;
        mesh.indices[q * 6 + 1] = static_cast<unsigned short>(base + 1);
        mesh.indices[q * 6 + 2] = static_cast<unsigned short>(base + 2);
        mesh.indices[q * 6 + 3] = base;
        mesh.indices[q * 6 + 4] = static_cast<unsigned short>(base + 2);
        mesh.indices[q * 6 + 5] = static_cast<unsigned short>(base + 3);
    }
    UploadMesh(&mesh, false);
    return mesh;
}

/**
 * Box with beveled vertical edges (octagonal footprint): reads far less
 * "1990s crate" than a plain cube while keeping the same footprint.
 */
Mesh GenMeshChamferBox(float width, float height, float depth, float chamfer) {
    const float hx = width * 0.5f;
    const float hy = height * 0.5f;
    const float hz = depth * 0.5f;
    const float cx = std::min(chamfer, std::min(hx, hz) * 0.9f);
    // Octagonal footprint corners, local XZ at each y band (built
    // per-quadrant; see the perimeter reorder below).
    std::array<Vector2, 8> ring{};
    const float signs[4][2] = {{1, 1}, {-1, 1}, {-1, -1}, {1, -1}};
    for (int i = 0; i < 4; ++i) {
        const float x = signs[i][0] > 0 ? hx - cx : -hx + cx;
        const float z = signs[i][1] > 0 ? hz - cx : -hz + cx;
        ring[static_cast<size_t>(i * 2)] = Vector2{signs[i][0] * hx, z};      // edge mid
        ring[static_cast<size_t>(i * 2 + 1)] = Vector2{x, signs[i][1] * hz};  // chamfer
    }
    // The per-quadrant order above is not the octagon's perimeter order (the
    // -x and -z corner pairs come out swapped), so chaining it directly winds
    // most walls inward and they get backface-culled — the box renders
    // see-through. Reorder into true perimeter sequence so every wall and cap
    // faces outward.
    const std::array<Vector2, 8> perimeter = {ring[2], ring[3], ring[1], ring[0],
                                              ring[6], ring[7], ring[5], ring[4]};
    std::vector<float> v;
    std::vector<float> n;
    std::vector<float> uv;
    int quads = 0;
    const auto emitQuad = [&](const Vector3 a[4], const Vector3& normal) {
        for (int i = 0; i < 4; ++i) {
            v.push_back(a[i].x);
            v.push_back(a[i].y);
            v.push_back(a[i].z);
            n.push_back(normal.x);
            n.push_back(normal.y);
            n.push_back(normal.z);
            uv.push_back(static_cast<float>(i % 2));
            uv.push_back(static_cast<float>(i / 2));
        }
        ++quads;
    };
    // Side quads around the ring.
    for (int i = 0; i < 8; ++i) {
        const int j = (i + 1) % 8;
        const Vector2 mid{(perimeter[static_cast<size_t>(i)].x + perimeter[static_cast<size_t>(j)].x) * 0.5f,
                          (perimeter[static_cast<size_t>(i)].y + perimeter[static_cast<size_t>(j)].y) * 0.5f};
        Vector3 normal{mid.x, 0.0f, mid.y};
        const float len = std::sqrt(normal.x * normal.x + normal.z * normal.z);
        if (len > 1e-5f) {
            normal.x /= len;
            normal.z /= len;
        }
        const Vector3 quad[4] = {
            {perimeter[static_cast<size_t>(i)].x, -hy, perimeter[static_cast<size_t>(i)].y},
            {perimeter[static_cast<size_t>(j)].x, -hy, perimeter[static_cast<size_t>(j)].y},
            {perimeter[static_cast<size_t>(j)].x, hy, perimeter[static_cast<size_t>(j)].y},
            {perimeter[static_cast<size_t>(i)].x, hy, perimeter[static_cast<size_t>(i)].y}};
        emitQuad(quad, normal);
    }
    // Top and bottom caps (two quads each approximating the octagon ring); the
    // underside reverses the corner cycle so it stays front-facing downward.
    for (const float y : {-hy, hy}) {
        const bool top = y > 0.0f;
        const Vector3 normal{0.0f, top ? 1.0f : -1.0f, 0.0f};
        for (int o = 0; o < 2; ++o) {
            Vector3 quad[4] = {
                {perimeter[static_cast<size_t>(o)].x, y, perimeter[static_cast<size_t>(o)].y},
                {perimeter[static_cast<size_t>(o + 2)].x, y, perimeter[static_cast<size_t>(o + 2)].y},
                {perimeter[static_cast<size_t>(o + 4)].x, y, perimeter[static_cast<size_t>(o + 4)].y},
                {perimeter[static_cast<size_t>(o + 6)].x, y, perimeter[static_cast<size_t>(o + 6)].y}};
            if (!top) {
                const Vector3 tmp = quad[1];
                quad[1] = quad[3];
                quad[3] = tmp;
            }
            emitQuad(quad, normal);
        }
    }
    return uploadQuadMesh(v, n, uv, quads);
}

/**
 * Frustum box: bottom rectangle (width x depth), top rectangle scaled by
 * `topScale` — tapered torsos/limbs instead of parallel-sided slabs.
 */
Mesh GenMeshTaperedBox(float width, float height, float depth, float topScale) {
    const float hx = width * 0.5f;
    const float hz = depth * 0.5f;
    const float hy = height * 0.5f;
    const float tx = hx * topScale;
    const float tz = hz * topScale;
    std::vector<float> v;
    std::vector<float> n;
    std::vector<float> uv;
    int quads = 0;
    const auto emitQuad = [&](const Vector3 a[4], const Vector3& normal) {
        for (int i = 0; i < 4; ++i) {
            v.push_back(a[i].x);
            v.push_back(a[i].y);
            v.push_back(a[i].z);
            n.push_back(normal.x);
            n.push_back(normal.y);
            n.push_back(normal.z);
            uv.push_back(static_cast<float>(i % 2));
            uv.push_back(static_cast<float>(i / 2));
        }
        ++quads;
    };
    // Four tapered side faces (bottom wide -> top narrow).
    const Vector3 bl[4] = {{-hx, -hy, hz}, {hx, -hy, hz}, {tx, hy, tz}, {-tx, hy, tz}};
    emitQuad(bl, Vector3{0.0f, 0.0f, 1.0f});
    const Vector3 br[4] = {{hx, -hy, -hz}, {-hx, -hy, -hz}, {-tx, hy, -hz}, {tx, hy, -hz}};
    emitQuad(br, Vector3{0.0f, 0.0f, -1.0f});
    const Vector3 bf[4] = {{hx, -hy, hz}, {hx, -hy, -hz}, {tx, hy, -hz}, {tx, hy, tz}};
    emitQuad(bf, Vector3{1.0f, 0.0f, 0.0f});
    const Vector3 bb[4] = {{-hx, -hy, -hz}, {-hx, -hy, hz}, {-tx, hy, tz}, {-tx, hy, -hz}};
    emitQuad(bb, Vector3{-1.0f, 0.0f, 0.0f});
    // Caps.
    const Vector3 top[4] = {{-tx, hy, tz}, {tx, hy, tz}, {tx, hy, -hz}, {-tx, hy, -hz}};
    emitQuad(top, Vector3{0.0f, 1.0f, 0.0f});
    const Vector3 bottom[4] = {{-hx, -hy, -hz}, {hx, -hy, -hz}, {hx, -hy, hz},
                               {-hx, -hy, hz}};
    emitQuad(bottom, Vector3{0.0f, -1.0f, 0.0f});
    return uploadQuadMesh(v, n, uv, quads);
}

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

    // Squat bird skeleton: 1.3x bulk (radius ~0.91), short thick legs, broad
    // low torso, stubby arms, oversized beaked head.
    build.legHeight = 1.05f;
    build.legOffsetX = 0.55f;
    build.thighLen = 0.55f;
    build.thighWidth = 0.62f;
    build.shinLen = 0.50f;
    build.shinWidth = 0.50f;
    build.footWidth = 0.55f;
    build.footHeight = 0.26f;
    build.footLength = 0.95f;
    build.footForward = 0.16f;
    build.torsoBottomHeight = 0.5f;
    build.torsoTopHeight = 0.85f;
    build.torsoWidth = 1.65f;
    build.torsoDepth = 1.0f;
    build.torsoTopWidth = 1.5f;
    build.torsoTopDepth = 0.9f;
    build.shoulderX = 0.95f;
    build.shoulderY = 2.05f;
    build.shoulderZ = 0.18f;
    build.upperArmLen = 0.50f;
    build.upperArmWidth = 0.42f;
    build.lowerArmLen = 0.45f;
    build.lowerArmWidth = 0.36f;
    build.barrelLength = 0.22f;
    build.headWidth = 0.75f;
    build.headHeight = 0.55f;
    build.headDepth = 0.78f;
    build.bird = true;

    // Derived frame: total height ~3.3 (squat vs the 3.0 humanoid), head sits
    // above the broad upper torso on a short neck gap. Then the giant scale:
    // the heavy stands at the level-4 walking floor (~9.85u — the highway
    // deck height).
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

    // Initialize cached shield material for hit overlay
    shieldMaterial_ = LoadMaterialDefault();
    shieldMaterial_.maps[MATERIAL_MAP_DIFFUSE].color = Color{0, 255, 100, 180};
    shieldMaterialLoaded_ = true;

    // Core body parts, sized from the build profile (standard or heavy bird).
    // Silhouette parts use chamfered/tapered meshes — same footprints and hit
    // boxes, but far less crate-like than parallel-sided cubes.
    thigh_ = GenMeshTaperedBox(build_.thighWidth, build_.thighLen, build_.thighWidth, 0.78f);
    shin_ = GenMeshTaperedBox(build_.shinWidth, build_.shinLen, build_.shinWidth, 0.72f);
    foot_ = GenMeshChamferBox(build_.footWidth, build_.footHeight, build_.footLength,
                              build_.footHeight * 0.3f);
    joint_ = GenMeshCube(build_.thighWidth * 0.865f, build_.thighWidth * 0.73f,
                         build_.thighWidth * 0.865f);
    torsoBottom_ = GenMeshTaperedBox(build_.torsoWidth, build_.torsoBottomHeight,
                                     build_.torsoDepth, 0.88f);
    torsoTop_ = GenMeshTaperedBox(build_.torsoTopWidth, build_.torsoTopHeight,
                                  build_.torsoTopDepth, 0.82f);
    head_ = GenMeshChamferBox(build_.headWidth, build_.headHeight, build_.headDepth,
                              build_.headWidth * 0.22f);
    visor_ = GenMeshCube(build_.headWidth * 0.69f, build_.headHeight * 0.22f, 0.05f);
    chest_ = GenMeshCube(build_.torsoWidth * 0.65f, build_.torsoTopHeight * 0.64f, 0.05f);
    pad_ = GenMeshChamferBox(build_.shoulderX * 0.7f, build_.torsoTopHeight * 0.23f,
                             build_.shoulderX * 0.7f, build_.shoulderX * 0.12f);
    upperArm_ = GenMeshTaperedBox(build_.upperArmWidth, build_.upperArmLen,
                                  build_.upperArmWidth, 0.8f);
    lowerArm_ = GenMeshTaperedBox(build_.lowerArmWidth, build_.lowerArmLen,
                                  build_.lowerArmWidth, 0.82f);
    gunMount_ = GenMeshCube(build_.lowerArmWidth * 1.14f, build_.lowerArmWidth * 0.93f,
                            build_.lowerArmWidth * 0.93f);
    barrel_ = GenMeshCylinder(build_.upperArmWidth * 0.234f, build_.barrelLength, 10);
    // raylib's cylinder pivot is at its base and the mesh is uploaded during
    // generation; center it on the wrist..muzzle span and refresh the GPU copy.
    for (int i = 0; i < barrel_.vertexCount; i++) {
        barrel_.vertices[i * 3 + 1] -= build_.barrelLength * 0.5f;
    }
    if (barrel_.vboId != nullptr) {
        UpdateMeshBuffer(barrel_, 0, barrel_.vertices,
                         barrel_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }

    if (build_.bird) {
        // Bird-class head: 4-sided pyramid beak (upper + lower mandible),
        // glowing eyes and a swept-back crest fin.
        beak_ = GenMeshCone(build_.headWidth * 0.24f, build_.headDepth * 0.67f, 4);
        beakLower_ = GenMeshCone(build_.headWidth * 0.17f, build_.headDepth * 0.50f, 4);
        eye_ = GenMeshCube(build_.headWidth * 0.14f, build_.headWidth * 0.14f, 0.05f);
        crest_ = GenMeshCube(0.06f, build_.headHeight * 0.55f, build_.headDepth * 0.67f);
    }

    // --- Detail meshes for industrial/mech aesthetic ---
    // Torso panel lines (horizontal recessed panels)
    torsoPanel1_ = GenMeshCube(build_.torsoWidth * 0.95f, 0.03f, build_.torsoDepth * 1.02f);
    torsoPanel2_ = GenMeshCube(build_.torsoWidth * 0.95f, 0.03f, build_.torsoDepth * 1.02f);
    torsoPanel3_ = GenMeshCube(build_.torsoWidth * 0.95f, 0.03f, build_.torsoDepth * 1.02f);
    torsoPanel4_ = GenMeshCube(build_.torsoTopWidth * 0.95f, 0.03f, build_.torsoTopDepth * 1.02f);
    torsoPanel5_ = GenMeshCube(build_.torsoTopWidth * 0.95f, 0.03f, build_.torsoTopDepth * 1.02f);
    torsoPanel6_ = GenMeshCube(build_.torsoTopWidth * 0.95f, 0.03f, build_.torsoTopDepth * 1.02f);

    // Abdominal vents (front of lower torso)
    const float ventSize = build_.torsoWidth * 0.08f;
    vent1_ = GenMeshCube(ventSize, ventSize, 0.04f);
    vent2_ = GenMeshCube(ventSize, ventSize, 0.04f);
    vent3_ = GenMeshCube(ventSize, ventSize, 0.04f);
    vent4_ = GenMeshCube(ventSize, ventSize, 0.04f);
    vent5_ = GenMeshCube(ventSize, ventSize, 0.04f);
    vent6_ = GenMeshCube(ventSize, ventSize, 0.04f);

    // Shoulder armor plates
    shoulderPlateL_ = GenMeshCube(build_.shoulderX * 0.185f, build_.torsoTopHeight * 0.5f,
                                  build_.shoulderX * 0.69f);
    shoulderPlateR_ = GenMeshCube(build_.shoulderX * 0.185f, build_.torsoTopHeight * 0.5f,
                                  build_.shoulderX * 0.69f);

    // Elbow joint details (hydraulic pistons)
    const float elbowPistonRadius = build_.upperArmWidth * 0.078f;
    const float elbowPistonLen = build_.upperArmWidth * 0.56f;
    elbowPiston1_ = GenMeshCylinder(elbowPistonRadius, elbowPistonLen, 8);
    elbowPiston2_ = GenMeshCylinder(elbowPistonRadius, elbowPistonLen, 8);
    elbowJoint_ = GenMeshCube(build_.upperArmWidth * 1.06f, build_.upperArmWidth * 0.375f,
                              build_.upperArmWidth * 1.06f);

    // Knee joint details (articulated armor + pistons)
    const float kneePistonRadius = build_.thighWidth * 0.068f;
    const float kneePistonLen = build_.thighWidth * 0.5f;
    kneePiston1_ = GenMeshCylinder(kneePistonRadius, kneePistonLen, 8);
    kneePiston2_ = GenMeshCylinder(kneePistonRadius, kneePistonLen, 8);
    kneeArmor_ = GenMeshCube(build_.thighWidth * 0.91f, build_.thighWidth * 0.41f,
                             build_.thighWidth * 0.86f);

    // Ankle actuators
    ankleActuator_ = GenMeshCube(build_.footWidth * 0.3f, 0.15f, build_.footWidth * 0.25f);

    // Hip servos
    hipServo_ = GenMeshCube(build_.legOffsetX * 0.375f, build_.legOffsetX * 0.3f,
                            build_.legOffsetX * 0.375f);

    // Cable bundles (inner thighs/arms)
    cableThigh_ = GenMeshCylinder(build_.thighWidth * 0.041f, build_.thighLen * 0.8f, 6);
    cableShin_ = GenMeshCylinder(build_.shinWidth * 0.042f, build_.shinLen * 0.8f, 6);
    cableUpperArm_ =
        GenMeshCylinder(build_.upperArmWidth * 0.056f, build_.upperArmLen * 0.8f, 6);
    cableLowerArm_ =
        GenMeshCylinder(build_.lowerArmWidth * 0.054f, build_.lowerArmLen * 0.8f, 6);

    // Chest display panel
    chestDisplay_ = GenMeshCube(build_.torsoWidth * 0.25f, build_.torsoTopHeight * 0.21f, 0.03f);

    // Backpack unit
    backpack_ = GenMeshCube(build_.torsoWidth * 0.45f, build_.torsoTopHeight * 0.5f,
                            build_.torsoDepth * 0.33f);

    // Head helmet details - side vents
    helmetVentL_ = GenMeshCube(0.04f, build_.headHeight * 0.45f, 0.03f);
    helmetVentR_ = GenMeshCube(0.04f, build_.headHeight * 0.45f, 0.03f);

    // Center visor strips (vertical)
    visorStrip1_ = GenMeshCube(0.02f, build_.headHeight * 0.727f, 0.02f);
    visorStrip2_ = GenMeshCube(0.02f, build_.headHeight * 0.727f, 0.02f);

    // Center visor strips (horizontal)
    visorStrip3_ = GenMeshCube(build_.headWidth * 0.545f, 0.02f, 0.02f);

    // Center torso vertical seam
    torsoSeam_ = GenMeshCube(0.02f, build_.torsoTopHeight * 0.9f, 0.03f);

    // Barrel vents
    barrelVent1_ = GenMeshCylinder(build_.upperArmWidth * 0.094f, 0.04f, 8);
    barrelVent2_ = GenMeshCylinder(build_.upperArmWidth * 0.094f, 0.04f, 8);

    // Center torso panels (vertical)
    torsoSidePanel1_ = GenMeshCube(0.025f, build_.torsoTopHeight * 0.7f, build_.torsoTopDepth * 1.02f);
    torsoSidePanel2_ = GenMeshCube(0.025f, build_.torsoBottomHeight * 0.7f, build_.torsoDepth * 1.02f);

    // Center torso panels (horizontal)
    torsoHPanel1_ = GenMeshCube(build_.torsoTopWidth * 0.95f, 0.025f, build_.torsoTopDepth * 1.02f);
    torsoHPanel2_ = GenMeshCube(build_.torsoWidth * 0.95f, 0.025f, build_.torsoDepth * 1.02f);

    // Center torso bottom vent row
    const float torsoVent = build_.torsoWidth * 0.06f;
    torsoBottomVent1_ = GenMeshCube(torsoVent, torsoVent, 0.03f);
    torsoBottomVent2_ = GenMeshCube(torsoVent, torsoVent, 0.03f);
    torsoBottomVent3_ = GenMeshCube(torsoVent, torsoVent, 0.03f);
    torsoBottomVent4_ = GenMeshCube(torsoVent, torsoVent, 0.03f);

    // Cylinder vents (rotate to horizontal)
    for (int i = 0; i < elbowPiston1_.vertexCount; i++) {
        elbowPiston1_.vertices[i * 3 + 1] -= elbowPistonLen * 0.5f;
        elbowPiston2_.vertices[i * 3 + 1] -= elbowPistonLen * 0.5f;
    }
    if (elbowPiston1_.vboId != nullptr) {
        UpdateMeshBuffer(elbowPiston1_, 0, elbowPiston1_.vertices,
                         elbowPiston1_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
        UpdateMeshBuffer(elbowPiston2_, 0, elbowPiston2_.vertices,
                         elbowPiston2_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }

    for (int i = 0; i < kneePiston1_.vertexCount; i++) {
        kneePiston1_.vertices[i * 3 + 1] -= kneePistonLen * 0.5f;
        kneePiston2_.vertices[i * 3 + 1] -= kneePistonLen * 0.5f;
    }
    if (kneePiston1_.vboId != nullptr) {
        UpdateMeshBuffer(kneePiston1_, 0, kneePiston1_.vertices,
                         kneePiston1_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
        UpdateMeshBuffer(kneePiston2_, 0, kneePiston2_.vertices,
                         kneePiston2_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }

    for (int i = 0; i < cableThigh_.vertexCount; i++) {
        cableThigh_.vertices[i * 3 + 1] -= build_.thighLen * 0.8f * 0.5f;
    }
    if (cableThigh_.vboId != nullptr) {
        UpdateMeshBuffer(cableThigh_, 0, cableThigh_.vertices,
                         cableThigh_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }

    for (int i = 0; i < cableShin_.vertexCount; i++) {
        cableShin_.vertices[i * 3 + 1] -= build_.shinLen * 0.8f * 0.5f;
    }
    if (cableShin_.vboId != nullptr) {
        UpdateMeshBuffer(cableShin_, 0, cableShin_.vertices,
                         cableShin_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }

    for (int i = 0; i < cableUpperArm_.vertexCount; i++) {
        cableUpperArm_.vertices[i * 3 + 1] -= build_.upperArmLen * 0.8f * 0.5f;
    }
    if (cableUpperArm_.vboId != nullptr) {
        UpdateMeshBuffer(cableUpperArm_, 0, cableUpperArm_.vertices,
                         cableUpperArm_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }

    for (int i = 0; i < cableLowerArm_.vertexCount; i++) {
        cableLowerArm_.vertices[i * 3 + 1] -= build_.lowerArmLen * 0.8f * 0.5f;
    }
    if (cableLowerArm_.vboId != nullptr) {
        UpdateMeshBuffer(cableLowerArm_, 0, cableLowerArm_.vertices,
                         cableLowerArm_.vertexCount * 3 * static_cast<int>(sizeof(float)), 0);
    }
}

RobotRig::~RobotRig() { unload(); }

void RobotRig::setShader(const Shader& shader) {
    bodyMaterial_.shader = shader;
    accentMaterial_.shader = shader;
    shieldMaterial_.shader = shader;
    visorMaterial_.shader = shader;
}

void RobotRig::setMetalTexture(const Texture2D& texture) {
    if (texture.id == 0) return;
    bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = texture;
    accentMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture = texture;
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
    UnloadMesh(thigh_);
    UnloadMesh(shin_);
    UnloadMesh(foot_);
    UnloadMesh(joint_);
    UnloadMesh(torsoBottom_);
    UnloadMesh(torsoTop_);
    UnloadMesh(head_);
    UnloadMesh(visor_);
    UnloadMesh(chest_);
    UnloadMesh(pad_);
    UnloadMesh(upperArm_);
    UnloadMesh(lowerArm_);
    UnloadMesh(gunMount_);
    UnloadMesh(barrel_);
    if (build_.bird) {
        UnloadMesh(beak_);
        UnloadMesh(beakLower_);
        UnloadMesh(eye_);
        UnloadMesh(crest_);
    }

    // Detail meshes (unload each exactly once)
    UnloadMesh(torsoPanel1_); UnloadMesh(torsoPanel2_); UnloadMesh(torsoPanel3_);
    UnloadMesh(torsoPanel4_); UnloadMesh(torsoPanel5_); UnloadMesh(torsoPanel6_);
    UnloadMesh(vent1_); UnloadMesh(vent2_); UnloadMesh(vent3_);
    UnloadMesh(vent4_); UnloadMesh(vent5_); UnloadMesh(vent6_);
    UnloadMesh(shoulderPlateL_); UnloadMesh(shoulderPlateR_);
    UnloadMesh(elbowPiston1_); UnloadMesh(elbowPiston2_); UnloadMesh(elbowJoint_);
    UnloadMesh(kneePiston1_); UnloadMesh(kneePiston2_); UnloadMesh(kneeArmor_);
    UnloadMesh(ankleActuator_); UnloadMesh(hipServo_);
    UnloadMesh(cableThigh_); UnloadMesh(cableShin_); UnloadMesh(cableUpperArm_); UnloadMesh(cableLowerArm_);
    UnloadMesh(chestDisplay_); UnloadMesh(backpack_);
    UnloadMesh(helmetVentL_); UnloadMesh(helmetVentR_);
    UnloadMesh(visorStrip1_); UnloadMesh(visorStrip2_); UnloadMesh(visorStrip3_);
    UnloadMesh(torsoSeam_); UnloadMesh(barrelVent1_); UnloadMesh(barrelVent2_);
    UnloadMesh(torsoSidePanel1_); UnloadMesh(torsoSidePanel2_);
    UnloadMesh(torsoHPanel1_); UnloadMesh(torsoHPanel2_);
    UnloadMesh(torsoBottomVent1_); UnloadMesh(torsoBottomVent2_);
    UnloadMesh(torsoBottomVent3_); UnloadMesh(torsoBottomVent4_);

    // All rig materials may reference a shared external lighting shader and
    // shared metal texture. Restore defaults so UnloadMaterial does not unload
    // either shared resource.
    bodyMaterial_.shader = defaultShader_;
    accentMaterial_.shader = defaultShader_;
    const unsigned int defaultTextureId = rlGetTextureIdDefault();
    bodyMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id = defaultTextureId;
    accentMaterial_.maps[MATERIAL_MAP_DIFFUSE].texture.id = defaultTextureId;
    UnloadMaterial(bodyMaterial_);
    UnloadMaterial(accentMaterial_);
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
 */
Matrix partTransform(const Vector3& center, float rotationX, float rotationZ = 0.0f) {
    Matrix m = MatrixRotateX(rotationX);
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

/** Orthonormal camera basis used by the first-person viewmodel. */
struct CameraBasis {
    Vector3 right;
    Vector3 up;
    Vector3 forward;
};

CameraBasis cameraBasis(const Camera3D& camera) {
    CameraBasis basis;
    basis.forward = Vector3Normalize(Vector3Subtract(camera.target, camera.position));

    // Screen-right is forward x up for a right-handed camera looking along
    // +Z (raylib convention). Using up x forward yields a reflection, which
    // flips triangle winding and gets the viewmodel backface-culled.
    Vector3 right = Vector3CrossProduct(basis.forward, camera.up);
    if (Vector3Length(right) < 1e-6f) {
        // Degenerate look direction (straight up/down): fall back to world X.
        right = Vector3{1.0f, 0.0f, 0.0f};
    }
    basis.right = Vector3Normalize(right);
    basis.up = Vector3Normalize(Vector3CrossProduct(basis.right, basis.forward));
    return basis;
}

Vector3 basisPoint(const CameraBasis& basis, const Vector3& local) {
    return Vector3Add(
        Vector3Add(Vector3Scale(basis.right, local.x), Vector3Scale(basis.up, local.y)),
        Vector3Scale(basis.forward, local.z));
}

/** Rotation matrix taking first-person local axes into world space. */
Matrix basisRotation(const CameraBasis& basis) {
    return Matrix{
        basis.right.x, basis.up.x, basis.forward.x, 0.0f,
        basis.right.y, basis.up.y, basis.forward.y, 0.0f,
        basis.right.z, basis.up.z, basis.forward.z, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };
}

/**
 * Camera-space first-person frame shared by drawFirstPerson and
 * viewMuzzleWorld so the drawn arms and the bolt origins stay exact: the
 * anchor includes the walk-swagger offset and `roll` is the matching view
 * roll applied about the anchor.
 */
struct FpFrame {
    CameraBasis basis;
    float roll = 0.0f;  // view-space roll (radians)
    Vector3 anchorWorld{};
};

FpFrame fpFrame(const RobotRig& rig, const Camera3D& camera) {
    FpFrame frame;
    frame.basis = cameraBasis(camera);
    frame.roll = rig.fpViewRoll();
    frame.anchorWorld = Vector3Add(camera.position,
                                   basisPoint(frame.basis, rig.fpAnchorLocal()));
    return frame;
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

    pose.shoulder = Vector3{side * build_.shoulderX, build_.shoulderY, build_.shoulderZ};
    const Vector3 upperDir{
        0.0f, std::sin(shoulderElev), std::cos(shoulderElev)};
    const Vector3 lowerDir{0.0f, std::sin(armAimPitch), std::cos(armAimPitch)};

    pose.elbow = Vector3Add(pose.shoulder, Vector3Scale(upperDir, build_.upperArmLen));
    pose.wrist = Vector3Add(pose.elbow, Vector3Scale(lowerDir, build_.lowerArmLen));
    pose.muzzle = Vector3Add(pose.wrist, Vector3Scale(lowerDir, build_.barrelLength));
    pose.upperPitch = -shoulderElev;
    pose.lowerPitch = -armAimPitch;
    return pose;
}

RobotRig::ArmPose RobotRig::fpArmPose(bool left) const {
    ArmPose pose;
    const float side = left ? -1.0f : 1.0f;

    // The viewmodel is fixed to the camera: forearms aim slightly inward
    // (converging toward the crosshair) and tilt up a little so the barrels
    // are not seen exactly end-on. Only the shoulders drop in hip-fire.
    const float yaw = -side * kFpConverge;
    const float yawCos = std::cos(yaw);
    const float yawSin = std::sin(yaw);
    const float shoulderElev = -kFpHipDroop * (1.0f - armRaise);
    const float upperCos = std::cos(shoulderElev);
    const float forearmPitch = kFpForearmPitch;
    const float lowerCos = std::cos(forearmPitch);

    pose.shoulder = Vector3{side * kFpShoulderX, 0.0f, 0.0f};
    const Vector3 upperDir{yawSin * upperCos, std::sin(shoulderElev), yawCos * upperCos};
    const Vector3 lowerDir{yawSin * lowerCos, std::sin(forearmPitch), yawCos * lowerCos};

    pose.elbow = Vector3Add(pose.shoulder, Vector3Scale(upperDir, build_.upperArmLen));
    pose.wrist = Vector3Add(pose.elbow, Vector3Scale(lowerDir, build_.lowerArmLen));
    pose.muzzle = Vector3Add(pose.wrist, Vector3Scale(lowerDir, build_.barrelLength));
    pose.upperPitch = -shoulderElev;
    pose.lowerPitch = -forearmPitch;
    pose.upperYaw = yaw;
    pose.lowerYaw = yaw;
    return pose;
}

void RobotRig::poseWalk(float phase, float dt, float aimBlend) {
    const float crouch = crouchPoseAmount();
    const float swingScale = 1.0f - kCrouchWalkAmplitudeScale * crouch;
    aimBlend = std::max(0.0f, std::min(1.0f, aimBlend));
    const float hipBlend = 1.0f - aimBlend;  // forward-gait + swagger weight

    // Forward gait (fades out as the aim blend takes over).
    const float swing = std::sin(phase) * kWalkHipAmplitude * swingScale * hipBlend;

    // Knees bend during the forward swing (opposite legs, half a cycle apart).
    const float kneeLeftF =
        std::max(0.0f, -std::cos(phase)) * kWalkKneeAmplitude * swingScale * hipBlend;
    const float kneeRightF =
        std::max(0.0f, std::cos(phase)) * kWalkKneeAmplitude * swingScale * hipBlend;

    // Side-step shuffle (aiming gait, pelvis frame): the leading leg splays
    // out laterally (left leg out while sin > 0, right while sin < 0) and the
    // knee lifts the stepping foot; out-and-in alternation reads as a shuffle.
    const float stepAmp = kSideStepAbduction * swingScale;
    const float stepLeft = std::max(0.0f, std::sin(phase)) * stepAmp * aimBlend;
    const float stepRight = std::max(0.0f, -std::sin(phase)) * stepAmp * aimBlend;
    const float liftLeft = std::max(0.0f, std::sin(phase)) * kSideStepKneeLift *
                           swingScale * aimBlend;
    const float liftRight = std::max(0.0f, -std::sin(phase)) * kSideStepKneeLift *
                            swingScale * aimBlend;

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
    const Material& bodyMat = overrideMaterial != nullptr ? *overrideMaterial : bodyMaterial_;
    const Material& accentMat =
        overrideMaterial != nullptr ? *overrideMaterial : accentMaterial_;
    const Matrix partScale = MatrixScale(scale, scale, scale);
    // Core tier keeps the skeleton silhouette and skips every detail greeble
    // (panels, vents, cables, pistons, strips, plates, backpack). At 60-150u
    // the detail meshes are sub-pixel noise; dropping them removes ~70% of a
    // rig's draw calls.
    const bool detail = lod == RigLod::Full;

    auto part = [&](const Vector3& center, float rotationX, float rotationZ = 0.0f) {
        return MatrixMultiply(partScale, partTransform(center, rotationX, rotationZ));
    };
    auto placed = [&](const Vector3& center) {
        return MatrixMultiply(partScale, MatrixTranslate(center.x, center.y, center.z));
    };

    // Detail material (darker accent for mechanical details)
    Material detailMat = accentMaterial_;
    detailMat.maps[MATERIAL_MAP_DIFFUSE].color =
        build_.bird ? ColorHex(0x4a3a2a) : ColorHex(0x3a4560);  // warm bronze / steel blue

    // Vent material (dark grey for vents)
    Material ventMat = accentMaterial_;
    ventMat.maps[MATERIAL_MAP_DIFFUSE].color = ColorHex(0x1a1f2e);

    // Cable material (accent color)
    Material cableMat = accentMaterial_;
    cableMat.maps[MATERIAL_MAP_DIFFUSE].color =
        build_.bird ? ColorHex(0xff7a2f) : ColorHex(0x4da3ff);

    // Hydraulic piston material (metallic)
    Material pistonMat = accentMaterial_;
    pistonMat.maps[MATERIAL_MAP_DIFFUSE].color =
        build_.bird ? ColorHex(0x9a7a5a) : ColorHex(0x7a8a9a);

    // --- Legs (pelvis space): hip -> thigh -> knee -> shin -> level foot ------
    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        const LegPose leg = legPose(left);
        const float sideF = left ? -1.0f : 1.0f;

        const Vector3 thighCenter = Vector3Scale(Vector3Add(leg.hip, leg.knee), 0.5f);
        drawPart(*this, thigh_, bodyMat, part(thighCenter, leg.thighPitch, leg.abduct), pelvis);

        const Vector3 shinCenter = Vector3Scale(Vector3Add(leg.knee, leg.ankle), 0.5f);
        drawPart(*this, shin_, bodyMat, part(shinCenter, leg.shinPitch, leg.abduct), pelvis);

        drawPart(*this, joint_, accentMat, part(leg.knee, leg.shinPitch, leg.abduct), pelvis);
        drawPart(*this, foot_, accentMat, part(leg.footCenter, leg.footPitch, leg.abduct), pelvis);

        if (detail) {
            // Hip servo
            drawPart(*this, hipServo_, detailMat,
                     MatrixMultiply(partScale, MatrixTranslate(leg.hip.x, leg.hip.y - 0.08f, leg.hip.z)),
                     pelvis);

            // Thigh cable
            const Vector3 thighCableCenter{sideF * (build_.legOffsetX - build_.thighWidth * 0.18f),
                                           thighCenter.y, thighCenter.z};
            drawPart(*this, cableThigh_, cableMat,
                     part(thighCableCenter, leg.thighPitch, leg.abduct), pelvis);

            // Shin cable
            const Vector3 shinCableCenter{sideF * (build_.legOffsetX - build_.shinWidth * 0.17f),
                                          shinCenter.y, shinCenter.z};
            drawPart(*this, cableShin_, cableMat,
                     part(shinCableCenter, leg.shinPitch, leg.abduct), pelvis);

            // Knee armor + pistons
            const Vector3 kneePos = leg.knee;
            drawPart(*this, kneeArmor_, detailMat,
                     MatrixMultiply(partScale, MatrixTranslate(kneePos.x, kneePos.y - 0.02f, kneePos.z)),
                     pelvis);
            drawPart(*this, kneePiston1_, pistonMat,
                     MatrixMultiply(partScale,
                                    MatrixMultiply(MatrixRotateX(PI * 0.5f),
                                                   MatrixTranslate(kneePos.x - build_.thighWidth * 0.18f,
                                                                   kneePos.y + build_.thighWidth * 0.23f,
                                                                   kneePos.z))),
                     pelvis);
            drawPart(*this, kneePiston2_, pistonMat,
                     MatrixMultiply(partScale,
                                    MatrixMultiply(MatrixRotateX(PI * 0.5f),
                                                   MatrixTranslate(kneePos.x + build_.thighWidth * 0.18f,
                                                                   kneePos.y + build_.thighWidth * 0.23f,
                                                                   kneePos.z))),
                     pelvis);

            // Ankle actuator
            drawPart(*this, ankleActuator_, detailMat,
                     MatrixMultiply(partScale,
                                    MatrixTranslate(leg.footCenter.x, leg.footCenter.y - 0.05f,
                                                    leg.footCenter.z + build_.footLength * 0.29f)),
                     pelvis);
        }
    }

    // --- Lower torso (pelvis space) -------------------------------------------
    drawPart(*this, torsoBottom_, bodyMat, placed(Vector3{0.0f, build_.torsoBottomY, 0.0f}), pelvis);

    if (detail) {
        // Torso bottom panel lines
        for (int i = 0; i < 3; i++) {
            float py = build_.torsoBottomY - build_.torsoBottomHeight * 0.5f + (i + 1) * (build_.torsoBottomHeight * 0.25f);
            const Mesh* panel = (i == 0) ? &torsoPanel1_ : (i == 1 ? &torsoPanel2_ : &torsoPanel3_);
            drawPart(*this, *panel, detailMat,
                     MatrixMultiply(partScale, MatrixTranslate(0.0f, py, build_.torsoDepth * 0.5f + 0.02f)), pelvis);
        }

        // Torso bottom vents (front)
        float ventY = build_.torsoBottomY + build_.torsoBottomHeight * 0.3f;
        float ventZ = build_.torsoDepth * 0.5f + 0.03f;
        float ventXPos[3] = {-build_.torsoWidth * 0.25f, 0.0f, build_.torsoWidth * 0.25f};
        const Mesh* vents[6] = {&vent1_, &vent2_, &vent3_, &vent4_, &vent5_, &vent6_};
        for (int row = 0; row < 2; row++) {
            for (int col = 0; col < 3; col++) {
                int idx = row * 3 + col;
                float vy = ventY + row * 0.15f;
                drawPart(*this, *vents[idx], ventMat,
                         MatrixMultiply(partScale,
                                        MatrixTranslate(ventXPos[col], vy, ventZ)),
                         pelvis);
            }
        }

        // Torso bottom side panels (vertical)
        drawPart(*this, torsoSidePanel2_, detailMat,
                 MatrixMultiply(partScale, MatrixTranslate(-build_.torsoWidth * 0.5f - 0.02f, build_.torsoBottomY, 0.0f)), pelvis);

        // Torso bottom horizontal panels
        drawPart(*this, torsoHPanel2_, detailMat,
                 MatrixMultiply(partScale, MatrixTranslate(0.0f, build_.torsoBottomY - 0.08f, build_.torsoDepth * 0.5f + 0.02f)), pelvis);

        // Torso bottom vent row (front)
        float tbVentY = build_.torsoBottomY - build_.torsoBottomHeight * 0.5f + 0.05f;
        drawPart(*this, torsoBottomVent1_, ventMat,
                 MatrixMultiply(partScale, MatrixTranslate(-0.35f, tbVentY, ventZ)), pelvis);
        drawPart(*this, torsoBottomVent2_, ventMat,
                 MatrixMultiply(partScale, MatrixTranslate(0.35f, tbVentY, ventZ)), pelvis);
        drawPart(*this, torsoBottomVent3_, ventMat,
                 MatrixMultiply(partScale, MatrixTranslate(-0.35f, tbVentY - 0.12f, ventZ)), pelvis);
        drawPart(*this, torsoBottomVent4_, ventMat,
                 MatrixMultiply(partScale, MatrixTranslate(0.35f, tbVentY - 0.12f, ventZ)), pelvis);
    }

    // --- Upper torso / chest / head / visor (body space) ----------------------
    drawPart(*this, torsoTop_, bodyMat, placed(Vector3{0.0f, build_.torsoTopY, 0.0f}), body);

    if (detail) {
        // Torso top panel lines (horizontal)
        for (int i = 0; i < 3; i++) {
            float py = build_.torsoTopY - build_.torsoTopHeight * 0.5f + (i + 1) * (build_.torsoTopHeight * 0.25f);
            const Mesh* panel = (i == 0) ? &torsoPanel4_ : (i == 1 ? &torsoPanel5_ : &torsoPanel6_);
            drawPart(*this, *panel, detailMat,
                     MatrixMultiply(partScale, MatrixTranslate(0.0f, py, build_.torsoTopDepth * 0.5f + 0.02f)), body);
        }

        // Torso top side panels (vertical)
        drawPart(*this, torsoSidePanel1_, detailMat,
                 MatrixMultiply(partScale, MatrixTranslate(-build_.torsoTopWidth * 0.5f - 0.02f, build_.torsoTopY, 0.0f)), body);
        drawPart(*this, torsoSidePanel1_, detailMat,
                 MatrixMultiply(partScale, MatrixTranslate(build_.torsoTopWidth * 0.5f + 0.02f, build_.torsoTopY, 0.0f)), body);

        // Torso top horizontal panels
        drawPart(*this, torsoHPanel1_, detailMat,
                 MatrixMultiply(partScale, MatrixTranslate(0.0f, build_.torsoTopY - 0.08f, build_.torsoTopDepth * 0.5f + 0.02f)), body);
        drawPart(*this, torsoHPanel1_, detailMat,
                 MatrixMultiply(partScale, MatrixTranslate(0.0f, build_.torsoTopY + 0.08f, build_.torsoTopDepth * 0.5f + 0.02f)), body);

        // Torso vertical seam (center)
        drawPart(*this, torsoSeam_, detailMat,
                 MatrixMultiply(partScale, MatrixTranslate(0.0f, build_.torsoTopY, build_.torsoTopDepth * 0.5f + 0.02f)), body);

        // Chest display panel
        const float chestY = build_.torsoTopY - build_.torsoTopHeight * 0.07f;
        const float chestZ = build_.torsoTopDepth * 0.5f + 0.155f;
        drawPart(*this, chest_, accentMat,
                 placed(Vector3{0.0f, chestY, chestZ}), body);
        drawPart(*this, chestDisplay_, detailMat,
                 MatrixMultiply(partScale, MatrixTranslate(0.0f, chestY, chestZ + 0.03f)), body);
    }

    const float headY = build_.headY;
    drawPart(*this, head_, bodyMat, placed(Vector3{0.0f, headY, 0.0f}), body);

    if (build_.bird) {
        // Bird head: stacked 4-sided pyramid beak pointing forward (+Z), two
        // glowing eyes on the face, and a swept-back crest fin on the skull.
        // Core tier keeps only the beak — the silhouette-defining piece.
        const float faceZ = build_.headDepth * 0.5f - 0.05f;
        drawPart(*this, beak_, accentMat,
                 part(Vector3{0.0f, headY + build_.headHeight * 0.12f, faceZ}, PI * 0.5f), body);
        if (detail) {
            drawPart(*this, beakLower_, bodyMat,
                     part(Vector3{0.0f, headY - build_.headHeight * 0.18f, faceZ}, PI * 0.5f),
                     body);
              for (const int side : {-1, 1}) {
                drawPart(*this, eye_, visorMaterial_,
                         placed(Vector3{side * build_.headWidth * 0.28f,
                                        headY + build_.headHeight * 0.18f,
                                        build_.headDepth * 0.5f + 0.01f}),
                         body);
            }
            drawPart(*this, crest_, accentMat,
                     part(Vector3{0.0f, headY + build_.headHeight * 0.5f + 0.10f,
                                  -build_.headDepth * 0.10f},
                          -0.30f),
                     body);
        }
      } else {
          const float headZ = build_.headDepth * 0.5f + 0.055f;
        drawPart(*this, visor_, visorMaterial_,
                   placed(Vector3{0.0f, headY + build_.headHeight * 0.036f, headZ}), body);

        if (detail) {
            // Helmet vents
            drawPart(*this, helmetVentL_, ventMat,
                     MatrixMultiply(partScale,
                                    MatrixTranslate(-build_.headWidth * 0.51f,
                                                    headY + build_.headHeight * 0.09f,
                                                    build_.headDepth * 0.5f + 0.005f)),
                     body);
            drawPart(*this, helmetVentR_, ventMat,
                     MatrixMultiply(partScale,
                                    MatrixTranslate(build_.headWidth * 0.51f,
                                                    headY + build_.headHeight * 0.09f,
                                                    build_.headDepth * 0.5f + 0.005f)),
                     body);

            // Visor strips
            drawPart(*this, visorStrip1_, detailMat,
                     MatrixMultiply(partScale,
                                    MatrixTranslate(-build_.headWidth * 0.273f, headY, headZ)),
                     body);
            drawPart(*this, visorStrip2_, detailMat,
                     MatrixMultiply(partScale,
                                    MatrixTranslate(build_.headWidth * 0.273f, headY, headZ)),
                     body);
            drawPart(*this, visorStrip3_, detailMat,
                     MatrixMultiply(partScale, MatrixTranslate(0.0f, headY, headZ)), body);
        }
    }

    // --- Shoulder pads + armor plates ---
    // (visor/eyes draw with the dedicated visor material below)
    for (const int side : {-1, 1}) {
        const float sideF = side < 0 ? -1.0f : 1.0f;
        drawPart(*this, pad_, bodyMat,
                 placed(Vector3{sideF * build_.shoulderX,
                                build_.shoulderY + build_.torsoTopHeight * 0.26f,
                                build_.shoulderZ}),
                 body);

        // Shoulder armor plates
        if (detail) {
            drawPart(*this, (side < 0 ? shoulderPlateL_ : shoulderPlateR_), detailMat,
                     MatrixMultiply(partScale,
                                    MatrixTranslate(sideF * (build_.shoulderX + build_.shoulderX * 0.185f),
                                                    build_.shoulderY + build_.torsoTopHeight * 0.14f,
                                                    build_.shoulderZ - 0.02f)),
                     body);
        }
    }

    // Backpack unit
    if (detail) {
        drawPart(*this, backpack_, bodyMat,
                 MatrixMultiply(partScale,
                                MatrixTranslate(0.0f,
                                                build_.torsoTopY + build_.torsoTopHeight * 0.43f,
                                                -build_.torsoTopDepth * 0.5f -
                                                    build_.torsoDepth * 0.2f)),
                 body);
    }

    // --- Arms (body space): shoulder -> upper arm -> elbow -> lower arm -------
    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        if (armDestroyed[left ? 0 : 1]) continue;
        const ArmPose arm = armPose(left);
        const float sideF = left ? -1.0f : 1.0f;

        const Vector3 upperCenter = Vector3Scale(Vector3Add(arm.shoulder, arm.elbow), 0.5f);
        drawPart(*this, upperArm_, bodyMat, part(upperCenter, arm.upperPitch), body);

        // Elbow joint
        drawPart(*this, joint_, accentMat, part(arm.elbow, arm.lowerPitch), body);

        const Vector3 lowerCenter = Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f);
        drawPart(*this, lowerArm_, bodyMat, part(lowerCenter, arm.lowerPitch), body);

        drawPart(*this, gunMount_, accentMat, part(arm.wrist, arm.lowerPitch), body);

        // Barrel
        const Vector3 barrelCenter = Vector3Scale(Vector3Add(arm.wrist, arm.muzzle), 0.5f);
        drawPart(*this, barrel_, accentMat, part(barrelCenter, PI * 0.5f + arm.lowerPitch), body);

        if (detail) {
            // Shoulder cable
            drawPart(*this, cableUpperArm_, cableMat,
                     MatrixMultiply(partScale,
                                    MatrixMultiply(MatrixRotateZ(0.0f),
                                                   MatrixTranslate(sideF * (build_.shoulderX + build_.shoulderX * 0.077f),
                                                                   build_.shoulderY - build_.upperArmLen * 0.4f,
                                                                   build_.shoulderZ))),
                     body);

            // Elbow hardware + pistons
            drawPart(*this, elbowJoint_, detailMat,
                     MatrixMultiply(partScale, MatrixTranslate(arm.elbow.x, arm.elbow.y - 0.02f, arm.elbow.z)), body);
            drawPart(*this, elbowPiston1_, pistonMat,
                     MatrixMultiply(partScale,
                                    MatrixMultiply(MatrixRotateX(PI * 0.5f),
                                                   MatrixTranslate(arm.elbow.x - sideF * build_.upperArmWidth * 0.31f,
                                                                   arm.elbow.y + build_.upperArmWidth * 0.375f,
                                                                   arm.elbow.z))),
                     body);
            drawPart(*this, elbowPiston2_, pistonMat,
                     MatrixMultiply(partScale,
                                    MatrixMultiply(MatrixRotateX(PI * 0.5f),
                                                   MatrixTranslate(arm.elbow.x + sideF * build_.upperArmWidth * 0.31f,
                                                                   arm.elbow.y + build_.upperArmWidth * 0.375f,
                                                                   arm.elbow.z))),
                     body);

            // Lower arm cable
            drawPart(*this, cableLowerArm_, cableMat,
                     MatrixMultiply(partScale,
                                    MatrixMultiply(MatrixRotateZ(0.0f),
                                                   MatrixTranslate(sideF * (build_.shoulderX + build_.shoulderX * 0.077f),
                                                                   arm.wrist.y + build_.lowerArmLen * 0.27f,
                                                                   arm.wrist.z))),
                     body);

            // Barrel vents
            drawPart(*this, barrelVent1_, ventMat,
                     MatrixMultiply(partScale,
                                    MatrixMultiply(MatrixRotateX(PI * 0.5f),
                                                   MatrixTranslate(barrelCenter.x, barrelCenter.y,
                                                                   barrelCenter.z - build_.upperArmWidth * 0.31f))),
                     body);
            drawPart(*this, barrelVent2_, ventMat,
                     MatrixMultiply(partScale,
                                    MatrixMultiply(MatrixRotateX(PI * 0.5f),
                                                   MatrixTranslate(barrelCenter.x, barrelCenter.y,
                                                                   barrelCenter.z + build_.upperArmWidth * 0.31f))),
                     body);
        }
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

void RobotRig::drawFirstPerson(const Camera3D& camera) const {
    applyMaterialColors();

    const FpFrame frame = fpFrame(*this, camera);
    const Matrix rolledBasis = MatrixMultiply(MatrixRotateZ(frame.roll),
                                              basisRotation(frame.basis));

    auto toWorld = [&](const Vector3& local) {
        // Rigid viewmodel roll about the anchor (applied in view space), then
        // the camera basis — shared with viewMuzzleWorld.
        const Vector3 scaled = Vector3Scale(local, kFpScale);
        const Vector3 rolled = Vector3RotateByAxisAngle(scaled, Vector3{0.0f, 0.0f, 1.0f},
                                                        frame.roll);
        return Vector3Add(frame.anchorWorld, basisPoint(frame.basis, rolled));
    };

    auto drawFpPart = [&](const Mesh& mesh, const Material& material,
                          const Vector3& center, float rotationX, float rotationY) {
        const Vector3 worldCenter = toWorld(center);
        // raymath's MatrixMultiply(A, B) computes B*A; build Basis*roll*Ry*Rx.
        const Matrix rotLocal =
            MatrixMultiply(MatrixRotateX(rotationX), MatrixRotateY(rotationY));
        const Matrix rotWorld = MatrixMultiply(rotLocal, rolledBasis);
        const Matrix transform = MatrixMultiply(
            MatrixMultiply(MatrixScale(kFpScale, kFpScale, kFpScale), rotWorld),
            MatrixTranslate(worldCenter.x, worldCenter.y, worldCenter.z));
        DrawMesh(mesh, material, transform);
    };

    // The viewmodel sits in front of the camera, so walls only clip it when
    // the robot hugs one; keep depth testing on (disabling it suppressed
    // DrawMesh entirely on the current driver). Destroyed arms are not drawn.
    for (const int side : {-1, 1}) {
        const bool left = side < 0;
        if (armDestroyed[left ? 0 : 1]) continue;
        const ArmPose arm = fpArmPose(left);

        const Vector3 upperCenter = Vector3Scale(Vector3Add(arm.shoulder, arm.elbow), 0.5f);
        drawFpPart(upperArm_, bodyMaterial_, upperCenter, arm.upperPitch, arm.upperYaw);
        drawFpPart(joint_, accentMaterial_, arm.elbow, arm.lowerPitch, arm.lowerYaw);

        const Vector3 lowerCenter = Vector3Scale(Vector3Add(arm.elbow, arm.wrist), 0.5f);
        drawFpPart(lowerArm_, bodyMaterial_, lowerCenter, arm.lowerPitch, arm.lowerYaw);
        drawFpPart(gunMount_, accentMaterial_, arm.wrist, arm.lowerPitch, arm.lowerYaw);

        const Vector3 barrelCenter = Vector3Scale(Vector3Add(arm.wrist, arm.muzzle), 0.5f);
        drawFpPart(barrel_, accentMaterial_, barrelCenter, PI * 0.5f + arm.lowerPitch,
                   arm.lowerYaw);
    }
}

Vector3 RobotRig::muzzleWorld(bool left) const {
    return localToWorld(armPose(left).muzzle);
}

Vector3 RobotRig::headCenterWorld() const {
    return localToWorld(Vector3{0.0f, build_.headY, 0.0f});
}

Vector3 RobotRig::headFaceWorld() const {
    if (build_.bird) {
        return localToWorld(Vector3{0.0f, build_.headY, build_.headDepth * 1.22f});
    }
    return localToWorld(Vector3{0.0f, build_.headY + build_.headHeight * 0.036f,
                                build_.headDepth * 0.5f + 0.115f});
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

Vector3 RobotRig::viewMuzzleWorld(bool left, const Camera3D& camera) const {
    // Same swagger frame as drawFirstPerson so bolts leave the drawn barrels.
    const FpFrame frame = fpFrame(*this, camera);
    const Vector3 scaled = Vector3Scale(fpArmPose(left).muzzle, kFpScale);
    const Vector3 rolled = Vector3RotateByAxisAngle(scaled, Vector3{0.0f, 0.0f, 1.0f},
                                                    frame.roll);
    return Vector3Add(frame.anchorWorld, basisPoint(frame.basis, rolled));
}

Vector3 RobotRig::fpAnchorLocal() const {
    // The body sways under the steady camera, so its offset mirrors into view
    // space (body-local +X shows up on the mirrored viewmodel x axis) and the
    // bob dips the drawn arms with the body.
    return Vector3{-swaggerSway * kFpSwaggerSway,
                   -kFpShoulderDrop + swaggerBob * kFpSwaggerBob,
                   kFpForwardOffset};
}

float RobotRig::fpViewRoll() const { return -swaggerRoll * kFpSwaggerRoll; }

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
