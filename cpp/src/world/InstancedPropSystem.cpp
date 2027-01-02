#include "world/InstancedPropSystem.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "raymath.h"
#include "world/Arena.hpp"

namespace {

uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float rand01(uint32_t seed) {
    return static_cast<float>(hash32(seed) & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu);
}

float randRange(uint32_t seed, float lo, float hi) {
    return lo + rand01(seed) * (hi - lo);
}

struct MeshBuilder {
    std::vector<float> pos;
    std::vector<float> nrm;
    std::vector<float> uv;
    std::vector<unsigned char> col;
    std::vector<unsigned short> idx;

    void addBox(const Vector3& center, const Vector3& size, float yaw, float pitch,
                float roll, const Color& tint, float tileSize, float taper = 1.0f,
                uint8_t faceMask = LightingSystem::kFaceAll) {
        Vector3 p[LightingSystem::kCubeVertexCount];
        Vector3 n[LightingSystem::kCubeVertexCount];
        Vector2 t[LightingSystem::kCubeVertexCount];
        const int vCount = LightingSystem::writeCubeVerticesMasked(
            center, size, yaw, pitch, roll, tileSize, taper, faceMask, p, n, t);
        if (vCount == 0) return;

        const unsigned short base = static_cast<unsigned short>(pos.size() / 3);
        for (int i = 0; i < vCount; ++i) {
            // Subtle baked ground-contact AO + downward face shadow
            const float ao = (0.72f + 0.28f * std::clamp(p[i].y / 1.4f, 0.0f, 1.0f)) *
                             (n[i].y < -0.5f ? 0.80f : 1.0f);
            pos.push_back(p[i].x);
            pos.push_back(p[i].y);
            pos.push_back(p[i].z);
            nrm.push_back(n[i].x);
            nrm.push_back(n[i].y);
            nrm.push_back(n[i].z);
            uv.push_back(t[i].x);
            uv.push_back(t[i].y);
            col.push_back(static_cast<unsigned char>(std::clamp(tint.r * ao, 0.0f, 255.0f)));
            col.push_back(static_cast<unsigned char>(std::clamp(tint.g * ao, 0.0f, 255.0f)));
            col.push_back(static_cast<unsigned char>(std::clamp(tint.b * ao, 0.0f, 255.0f)));
            col.push_back(255);
        }
        const int faceCount = vCount / 4;
        for (int f = 0; f < faceCount; ++f) {
            const unsigned short fb = static_cast<unsigned short>(base + f * 4);
            idx.push_back(fb);
            idx.push_back(static_cast<unsigned short>(fb + 1));
            idx.push_back(static_cast<unsigned short>(fb + 2));
            idx.push_back(fb);
            idx.push_back(static_cast<unsigned short>(fb + 2));
            idx.push_back(static_cast<unsigned short>(fb + 3));
        }
    }

    /** Add an N-sided tapered prism/cylinder centered on (cx, y0..y1, cz). */
    void addPrism(float cx, float cz, float y0, float y1, float r0, float r1,
                  int sides, const Color& tint, float tileSize, bool capTop = true) {
        const float h = y1 - y0;
        for (int i = 0; i < sides; ++i) {
            const float a0 = (2.0f * PI * static_cast<float>(i)) / static_cast<float>(sides);
            const float a1 = (2.0f * PI * static_cast<float>(i + 1)) / static_cast<float>(sides);
            const float am = 0.5f * (a0 + a1);
            const Vector3 n = Vector3Normalize(Vector3{std::cos(am), (r0 - r1) / std::max(0.05f, h), std::sin(am)});
            // CCW outward face when viewed from outside:
            // bottom-right (a1), bottom-left (a0), top-left (a0), top-right (a1)
            const Vector3 v[4] = {
                {cx + std::cos(a1) * r0, y0, cz + std::sin(a1) * r0},
                {cx + std::cos(a0) * r0, y0, cz + std::sin(a0) * r0},
                {cx + std::cos(a0) * r1, y1, cz + std::sin(a0) * r1},
                {cx + std::cos(a1) * r1, y1, cz + std::sin(a1) * r1},
            };
            const float u0 = (static_cast<float>(i) / static_cast<float>(sides)) * (2.0f * PI * r0 / tileSize);
            const float u1 = (static_cast<float>(i + 1) / static_cast<float>(sides)) * (2.0f * PI * r0 / tileSize);
            const Vector2 t[4] = {
                {u1, y0 / tileSize}, {u0, y0 / tileSize},
                {u0, y1 / tileSize}, {u1, y1 / tileSize},
            };
            const unsigned short base = static_cast<unsigned short>(pos.size() / 3);
            for (int k = 0; k < 4; ++k) {
                const float ao = 0.72f + 0.28f * std::clamp(v[k].y / 1.4f, 0.0f, 1.0f);
                pos.push_back(v[k].x); pos.push_back(v[k].y); pos.push_back(v[k].z);
                nrm.push_back(n.x);    nrm.push_back(n.y);    nrm.push_back(n.z);
                uv.push_back(t[k].x);  uv.push_back(t[k].y);
                col.push_back(static_cast<unsigned char>(std::clamp(tint.r * ao, 0.0f, 255.0f)));
                col.push_back(static_cast<unsigned char>(std::clamp(tint.g * ao, 0.0f, 255.0f)));
                col.push_back(static_cast<unsigned char>(std::clamp(tint.b * ao, 0.0f, 255.0f)));
                col.push_back(255);
            }
            idx.push_back(base);
            idx.push_back(static_cast<unsigned short>(base + 1));
            idx.push_back(static_cast<unsigned short>(base + 2));
            idx.push_back(base);
            idx.push_back(static_cast<unsigned short>(base + 2));
            idx.push_back(static_cast<unsigned short>(base + 3));
        }

        if (capTop && r1 > 0.01f) {
            const unsigned short centerIdx = static_cast<unsigned short>(pos.size() / 3);
            const float ao = 0.76f + 0.24f * std::clamp(y1 / 1.4f, 0.0f, 1.0f);
            pos.push_back(cx); pos.push_back(y1); pos.push_back(cz);
            nrm.push_back(0.0f); nrm.push_back(1.0f); nrm.push_back(0.0f);
            uv.push_back(0.5f); uv.push_back(0.5f);
            col.push_back(static_cast<unsigned char>(std::clamp(tint.r * ao, 0.0f, 255.0f)));
            col.push_back(static_cast<unsigned char>(std::clamp(tint.g * ao, 0.0f, 255.0f)));
            col.push_back(static_cast<unsigned char>(std::clamp(tint.b * ao, 0.0f, 255.0f)));
            col.push_back(255);

            for (int i = 0; i < sides; ++i) {
                const float a = (2.0f * PI * static_cast<float>(i)) / static_cast<float>(sides);
                const float px = cx + std::cos(a) * r1;
                const float pz = cz + std::sin(a) * r1;
                pos.push_back(px); pos.push_back(y1); pos.push_back(pz);
                nrm.push_back(0.0f); nrm.push_back(1.0f); nrm.push_back(0.0f);
                uv.push_back(0.5f + std::cos(a) * 0.45f);
                uv.push_back(0.5f + std::sin(a) * 0.45f);
                col.push_back(static_cast<unsigned char>(std::clamp(tint.r * ao, 0.0f, 255.0f)));
                col.push_back(static_cast<unsigned char>(std::clamp(tint.g * ao, 0.0f, 255.0f)));
                col.push_back(static_cast<unsigned char>(std::clamp(tint.b * ao, 0.0f, 255.0f)));
                col.push_back(255);
            }
            for (int i = 0; i < sides; ++i) {
                const unsigned short v0 = static_cast<unsigned short>(centerIdx + 1 + i);
                const unsigned short v1 = static_cast<unsigned short>(centerIdx + 1 + ((i + 1) % sides));
                // CCW when viewed from +Y: center -> v1 -> v0
                idx.push_back(centerIdx);
                idx.push_back(v1);
                idx.push_back(v0);
            }
        }
    }

    Mesh upload() const {
        Mesh m{};
        const int vCount = static_cast<int>(pos.size() / 3);
        const int tCount = static_cast<int>(idx.size() / 3);
        if (vCount == 0 || tCount == 0) return m;
        m.vertexCount = vCount;
        m.triangleCount = tCount;
        m.vertices = static_cast<float*>(RL_MALLOC(pos.size() * sizeof(float)));
        m.normals = static_cast<float*>(RL_MALLOC(nrm.size() * sizeof(float)));
        m.texcoords = static_cast<float*>(RL_MALLOC(uv.size() * sizeof(float)));
        m.colors = static_cast<unsigned char*>(RL_MALLOC(col.size() * sizeof(unsigned char)));
        m.indices = static_cast<unsigned short*>(RL_MALLOC(idx.size() * sizeof(unsigned short)));
        std::memcpy(m.vertices, pos.data(), pos.size() * sizeof(float));
        std::memcpy(m.normals, nrm.data(), nrm.size() * sizeof(float));
        std::memcpy(m.texcoords, uv.data(), uv.size() * sizeof(float));
        std::memcpy(m.colors, col.data(), col.size() * sizeof(unsigned char));
        std::memcpy(m.indices, idx.data(), idx.size() * sizeof(unsigned short));
        UploadMesh(&m, false);
        return m;
    }
};

Mesh buildRustedBarrelMesh() {
    MeshBuilder b;
    const float tile = LightingSystem::tileSizeFor(SurfaceKind::Metal);
    const Color body = ColorHex(0x8a523e);
    const Color rim = ColorHex(0x523830);
    // Twin drum pair (upright + slightly angled side drum) for rich silhouette
    b.addPrism(-0.32f, 0.0f, 0.0f, 1.18f, 0.38f, 0.38f, 8, body, tile, true);
    b.addPrism(-0.32f, 0.0f, 0.34f, 0.42f, 0.415f, 0.415f, 8, rim, tile, false);
    b.addPrism(-0.32f, 0.0f, 0.76f, 0.84f, 0.415f, 0.415f, 8, rim, tile, false);
    b.addPrism(0.46f, 0.22f, 0.0f, 1.12f, 0.37f, 0.37f, 8, ColorHex(0x566a74), tile, true);
    b.addPrism(0.46f, 0.22f, 0.38f, 0.45f, 0.405f, 0.405f, 8, ColorHex(0x3a464e), tile, false);
    return b.upload();
}

Mesh buildCrateClusterMesh() {
    MeshBuilder b;
    const float tile = LightingSystem::tileSizeFor(SurfaceKind::FacadeTrim);
    // Lower wide military supply crate + reinforced top lid + smaller angled top case
    b.addBox({0.0f, 0.44f, 0.0f}, {1.35f, 0.88f, 0.95f}, 0.0f, 0.0f, 0.0f,
             ColorHex(0x6c7462), tile, 1.0f, LightingSystem::kFaceNoBottom);
    b.addBox({0.0f, 0.92f, 0.0f}, {1.42f, 0.10f, 1.02f}, 0.0f, 0.0f, 0.0f,
             ColorHex(0x4c5246), tile, 0.96f, LightingSystem::kFaceNoBottom);
    b.addBox({-0.18f, 1.24f, 0.04f}, {0.72f, 0.54f, 0.62f}, 0.26f, 0.0f, 0.0f,
             ColorHex(0x887a5c), tile, 0.98f, LightingSystem::kFaceNoBottom);
    b.addBox({0.78f, 0.28f, 0.28f}, {0.62f, 0.56f, 0.54f}, -0.35f, 0.0f, 0.0f,
             ColorHex(0x5a646e), tile, 1.0f, LightingSystem::kFaceNoBottom);
    return b.upload();
}

Mesh buildBrokenSlabMesh() {
    MeshBuilder b;
    const float tile = LightingSystem::tileSizeFor(SurfaceKind::Concrete);
    // Main cracked tilted concrete slab + secondary chunk + protruding rebar rods
    b.addBox({0.0f, 0.22f, 0.0f}, {1.85f, 0.36f, 1.25f}, 0.15f, 0.14f, -0.09f,
             ColorHex(0x9a9690), tile, 0.88f, LightingSystem::kFaceAll);
    b.addBox({0.75f, 0.18f, -0.35f}, {0.82f, 0.32f, 0.68f}, -0.45f, -0.18f, 0.12f,
             ColorHex(0x88847e), tile, 0.85f, LightingSystem::kFaceNoBottom);
    b.addBox({-0.65f, 0.52f, 0.25f}, {0.06f, 0.85f, 0.06f}, 0.3f, 0.55f, -0.32f,
             ColorHex(0x4e3c34), tile, 1.0f, LightingSystem::kFaceAll);
    b.addBox({0.38f, 0.46f, 0.42f}, {0.06f, 0.72f, 0.06f}, -0.6f, -0.48f, 0.36f,
             ColorHex(0x4e3c34), tile, 1.0f, LightingSystem::kFaceAll);
    return b.upload();
}

Mesh buildJerseyBarrierMesh() {
    MeshBuilder b;
    const float tile = LightingSystem::tileSizeFor(SurfaceKind::Concrete);
    // Authentic stepped-profile concrete jersey barrier (wide foot + tapered neck)
    b.addBox({0.0f, 0.16f, 0.0f}, {2.85f, 0.32f, 0.86f}, 0.0f, 0.0f, 0.0f,
             ColorHex(0x989ca0), tile, 0.74f, LightingSystem::kFaceNoBottom);
    b.addBox({0.0f, 0.62f, 0.0f}, {2.82f, 0.62f, 0.54f}, 0.0f, 0.0f, 0.0f,
             ColorHex(0xb0b4b8), tile, 0.52f, LightingSystem::kFaceNoBottom);
    // High-visibility weathered yellow-ochre top stripe cap
    b.addBox({0.0f, 0.96f, 0.0f}, {2.65f, 0.08f, 0.28f}, 0.0f, 0.0f, 0.0f,
             ColorHex(0xb89648), tile, 0.90f, LightingSystem::kFaceNoBottom);
    return b.upload();
}

Mesh buildBoulderMesh() {
    MeshBuilder b;
    const float tile = LightingSystem::tileSizeFor(SurfaceKind::Sand);
    // Faceted 2-tier sandstone rock cluster
    b.addPrism(0.0f, 0.0f, 0.0f, 0.62f, 1.05f, 0.78f, 6, ColorHex(0x9e8c76), tile, false);
    b.addPrism(0.0f, 0.0f, 0.62f, 1.08f, 0.78f, 0.36f, 6, ColorHex(0xa89680), tile, true);
    b.addPrism(0.88f, 0.35f, 0.0f, 0.54f, 0.62f, 0.34f, 6, ColorHex(0x8e7e6a), tile, true);
    b.addPrism(-0.78f, -0.28f, 0.0f, 0.42f, 0.52f, 0.26f, 5, ColorHex(0x968470), tile, true);
    return b.upload();
}

Mesh buildPipeConduitMesh() {
    MeshBuilder b;
    const float tile = LightingSystem::tileSizeFor(SurfaceKind::FacadeTrim);
    // Industrial vent / utility manifold box + twin flanged pipe stubs
    b.addBox({0.0f, 0.52f, 0.0f}, {1.25f, 1.04f, 0.85f}, 0.0f, 0.0f, 0.0f,
             ColorHex(0x6e7880), tile, 0.96f, LightingSystem::kFaceNoBottom);
    b.addBox({0.0f, 1.12f, 0.0f}, {1.05f, 0.16f, 0.68f}, 0.0f, 0.0f, 0.0f,
             ColorHex(0x4a5258), tile, 0.85f, LightingSystem::kFaceNoBottom);
    b.addPrism(-0.32f, -0.58f, 0.0f, 0.92f, 0.16f, 0.16f, 6, ColorHex(0x58626a), tile, true);
    b.addPrism(0.32f, -0.58f, 0.0f, 0.76f, 0.16f, 0.16f, 6, ColorHex(0x7c5a48), tile, true);
    return b.upload();
}

Mesh buildRubbleMoundMesh() {
    MeshBuilder b;
    const float tile = LightingSystem::tileSizeFor(SurfaceKind::Concrete);
    // Layered urban concrete/masonry debris heap with protruding bent steel rebar
    b.addPrism(0.0f, 0.0f, 0.0f, 0.75f, 1.85f, 0.95f, 7, ColorHex(0x8a857e), tile, true);
    b.addBox({-0.55f, 0.42f, 0.35f}, {1.25f, 0.58f, 0.85f}, 0.45f, 0.24f, -0.18f,
             ColorHex(0x9a948c), tile, 0.86f, LightingSystem::kFaceAll);
    b.addBox({0.68f, 0.34f, -0.32f}, {1.05f, 0.52f, 0.78f}, -0.62f, -0.22f, 0.19f,
             ColorHex(0x7c766e), tile, 0.88f, LightingSystem::kFaceAll);
    b.addBox({0.08f, 0.88f, 0.12f}, {0.92f, 0.34f, 0.64f}, 0.95f, 0.32f, 0.25f,
             ColorHex(0xa29c92), tile, 0.90f, LightingSystem::kFaceAll);
    b.addBox({-0.35f, 0.95f, -0.22f}, {0.06f, 1.05f, 0.06f}, 0.2f, 0.48f, -0.42f,
             ColorHex(0x4c3a32), tile, 1.0f, LightingSystem::kFaceAll);
    b.addBox({0.42f, 0.85f, 0.34f}, {0.06f, 0.95f, 0.06f}, -0.4f, -0.52f, 0.38f,
             ColorHex(0x4c3a32), tile, 1.0f, LightingSystem::kFaceAll);
    return b.upload();
}

Mesh buildWreckedChassisMesh() {
    MeshBuilder b;
    const float tile = LightingSystem::tileSizeFor(SurfaceKind::Metal);
    // Low-poly burnt-out vehicle/utility chassis resting crookedly in the sand
    b.addBox({0.0f, 0.46f, 0.0f}, {3.65f, 0.72f, 1.62f}, 0.0f, 0.06f, -0.09f,
             ColorHex(0x785648), tile, 0.92f, LightingSystem::kFaceNoBottom);
    b.addBox({-0.32f, 1.06f, 0.0f}, {1.75f, 0.62f, 1.44f}, 0.0f, 0.06f, -0.09f,
             ColorHex(0x524844), tile, 0.72f, LightingSystem::kFaceNoBottom);
    // Hood bulge + blown rear fender + crooked wheel drums
    b.addBox({1.15f, 0.82f, 0.0f}, {1.15f, 0.22f, 1.38f}, 0.0f, 0.12f, -0.09f,
             ColorHex(0x644a40), tile, 0.88f, LightingSystem::kFaceNoBottom);
    for (const float wx : {-1.18f, 1.18f}) {
        for (const float wz : {-0.78f, 0.78f}) {
            b.addPrism(wx, wz, 0.0f, 0.52f, 0.34f, 0.34f, 6, ColorHex(0x282a2e), tile, true);
        }
    }
    return b.upload();
}

Mesh buildScrapPileMesh() {
    MeshBuilder b;
    const float tile = LightingSystem::tileSizeFor(SurfaceKind::FacadeTrim);
    // Tangled industrial sheet-metal hull plates, crushed drum & shattered mech armor
    b.addBox({0.0f, 0.24f, 0.0f}, {2.1f, 0.26f, 1.65f}, 0.3f, 0.14f, -0.10f,
             ColorHex(0x6e7880), tile, 0.92f, LightingSystem::kFaceAll);
    b.addBox({-0.45f, 0.58f, 0.22f}, {1.35f, 0.22f, 0.95f}, -0.55f, 0.42f, 0.28f,
             ColorHex(0x8a6450), tile, 0.90f, LightingSystem::kFaceAll);
    b.addBox({0.62f, 0.46f, -0.28f}, {1.12f, 0.48f, 0.72f}, 0.72f, -0.26f, -0.22f,
             ColorHex(0x54626e), tile, 0.84f, LightingSystem::kFaceAll);
    b.addPrism(0.15f, 0.65f, 0.0f, 0.72f, 0.34f, 0.32f, 7, ColorHex(0x7c503c), tile, true);
    return b.upload();
}

Mesh buildCollapsedGirderMesh() {
    MeshBuilder b;
    const float tile = LightingSystem::tileSizeFor(SurfaceKind::Metal);
    // Snapped steel I-beam truss section resting diagonally on cracked concrete blocks
    b.addBox({-1.15f, 0.28f, 0.0f}, {0.95f, 0.56f, 0.85f}, 0.18f, 0.0f, 0.0f,
             ColorHex(0x908c86), tile, 0.88f, LightingSystem::kFaceNoBottom);
    b.addBox({0.0f, 0.72f, 0.0f}, {3.8f, 0.14f, 0.46f}, 0.0f, 0.0f, -0.24f,
             ColorHex(0x5c443a), tile, 1.0f, LightingSystem::kFaceAll);
    b.addBox({0.0f, 0.48f, 0.0f}, {3.8f, 0.36f, 0.12f}, 0.0f, 0.0f, -0.24f,
             ColorHex(0x4a3830), tile, 1.0f, LightingSystem::kFaceAll);
    b.addBox({0.0f, 0.28f, 0.0f}, {3.8f, 0.14f, 0.46f}, 0.0f, 0.0f, -0.24f,
             ColorHex(0x5c443a), tile, 1.0f, LightingSystem::kFaceAll);
    return b.upload();
}

}  // namespace

InstancedPropSystem::~InstancedPropSystem() {
    shutdown();
}

void InstancedPropSystem::shutdown() {
    if (meshesReady_) {
        for (int k = 0; k < kPropKindCount; ++k) {
            if (meshes_[k].vertexCount > 0) {
                UnloadMesh(meshes_[k]);
                meshes_[k] = Mesh{};
            }
        }
        meshesReady_ = false;
    }
    cells_.clear();
    totalInstances_ = 0;
}

void InstancedPropSystem::ensureMeshes() {
    if (meshesReady_) return;
    meshes_[static_cast<int>(PropKind::RustedBarrel)]    = buildRustedBarrelMesh();
    meshes_[static_cast<int>(PropKind::CrateCluster)]    = buildCrateClusterMesh();
    meshes_[static_cast<int>(PropKind::BrokenSlab)]      = buildBrokenSlabMesh();
    meshes_[static_cast<int>(PropKind::JerseyBarrier)]   = buildJerseyBarrierMesh();
    meshes_[static_cast<int>(PropKind::Boulder)]         = buildBoulderMesh();
    meshes_[static_cast<int>(PropKind::PipeConduit)]     = buildPipeConduitMesh();
    meshes_[static_cast<int>(PropKind::RubbleMound)]     = buildRubbleMoundMesh();
    meshes_[static_cast<int>(PropKind::WreckedChassis)]  = buildWreckedChassisMesh();
    meshes_[static_cast<int>(PropKind::ScrapPile)]       = buildScrapPileMesh();
    meshes_[static_cast<int>(PropKind::CollapsedGirder)] = buildCollapsedGirderMesh();
    meshesReady_ = true;
}

void InstancedPropSystem::addInstance(PropKind kind, const Vector3& pos, float yaw,
                                      float pitch, float roll, float scale) {
    // Compose raylib transform: S -> R(pitch, roll, yaw) -> T
    Matrix m = MatrixScale(scale, scale, scale);
    if (pitch != 0.0f) m = MatrixMultiply(m, MatrixRotateX(pitch));
    if (roll != 0.0f)  m = MatrixMultiply(m, MatrixRotateZ(roll));
    if (yaw != 0.0f)   m = MatrixMultiply(m, MatrixRotateY(yaw));
    m = MatrixMultiply(m, MatrixTranslate(pos.x, pos.y, pos.z));

    PropInstance inst;
    inst.transform = m;
    inst.position = pos;
    inst.radius = 2.0f * scale;
    inst.kind = kind;

    const int cx = static_cast<int>(std::floor(pos.x / kCellSize));
    const int cz = static_cast<int>(std::floor(pos.z / kCellSize));
    cells_[cellKey(cx, cz)].push_back(inst);
    ++totalInstances_;
}

void InstancedPropSystem::configure(const CityLayout& layout, const Arena& arena) {
    shutdown();
    ensureMeshes();

    const auto onRoad = [&](float x, float z, float margin) {
        for (const CityRoad& r : layout.roads) {
            const float dx = x - r.center.x;
            const float dz = z - r.center.z;
            const float c = std::cos(-r.yaw);
            const float s = std::sin(-r.yaw);
            const float lx = dx * c - dz * s;
            const float lz = dx * s + dz * c;
            if (std::fabs(lx) <= r.half.x + margin &&
                std::fabs(lz) <= r.half.z + margin) {
                return true;
            }
        }
        return false;
    };

    const auto blockedZone = [&](float x, float z) {
        // Keep clear of the central basement ramp opening & spawn plaza
        if (x > 34.0f && x < 102.0f && z > -24.0f && z < 24.0f) return true;
        // Keep clear of the central landmark footprint
        if (std::fabs(x) < 36.0f && std::fabs(z) < 36.0f) return true;
        // Keep clear of North Military Base & East Weapons Factory interiors
        if (layout.militaryBase.enabled &&
            x > layout.militaryBase.center.x - layout.militaryBase.halfX - 6.0f &&
            x < layout.militaryBase.center.x + layout.militaryBase.halfX + 6.0f &&
            z > layout.militaryBase.center.z - layout.militaryBase.halfZ - 6.0f &&
            z < layout.militaryBase.center.z + layout.militaryBase.halfZ + 6.0f) {
            return true;
        }
        if (layout.weaponsFactory.enabled &&
            x > layout.weaponsFactory.center.x - layout.weaponsFactory.halfX - 6.0f &&
            x < layout.weaponsFactory.center.x + layout.weaponsFactory.halfX + 6.0f &&
            z > layout.weaponsFactory.center.z - layout.weaponsFactory.halfZ - 6.0f &&
            z < layout.weaponsFactory.center.z + layout.weaponsFactory.halfZ + 6.0f) {
            return true;
        }
        return false;
    };

    // 1. Building-perimeter architectural clutter: industrial conduits, rusted
    //    barrel pairs, supply crates, and shattered concrete slabs placed right
    //    beside building plinths so alleys and sidewalks look richly lived-in.
    for (size_t i = 0; i < layout.buildings.size(); ++i) {
        const BuildingSpec& b = layout.buildings[i];
        if (b.isLandmark) continue;
        const uint32_t seed = hash32(static_cast<uint32_t>(b.seed) ^
                                     static_cast<uint32_t>(i * 2654435761u));
        const float radius = 8.4f * std::max(b.footprintScaleX, b.footprintScaleZ);
        const int count = (b.decay == BuildingDecay::TotalRuin ||
                           b.decay == BuildingDecay::TopHalfLost) ? 3 : 2;
        for (int k = 0; k < count; ++k) {
            const uint32_t s = hash32(seed ^ (0x101u + static_cast<uint32_t>(k) * 97u));
            const float ang = b.yaw + randRange(s, 0.0f, 2.0f * PI);
            const float dist = radius + randRange(s ^ 0x11u, 0.6f, 2.6f);
            const float px = b.position.x + std::cos(ang) * dist;
            const float pz = b.position.z + std::sin(ang) * dist;
            if (onRoad(px, pz, 0.8f) || blockedZone(px, pz)) continue;

            const uint32_t pick = hash32(s ^ 0x22u) % 10u;
            PropKind kind = PropKind::RustedBarrel;
            if (b.decay == BuildingDecay::TotalRuin && pick < 5) {
                kind = PropKind::BrokenSlab;
            } else if (pick < 3) {
                kind = PropKind::RustedBarrel;
            } else if (pick < 6) {
                kind = PropKind::CrateCluster;
            } else if (pick < 8) {
                kind = PropKind::PipeConduit;
            } else {
                kind = PropKind::BrokenSlab;
            }
            const float scale = randRange(s ^ 0x33u, 0.85f, 1.25f);
            addInstance(kind, Vector3{px, 0.0f, pz},
                        randRange(s ^ 0x44u, 0.0f, 2.0f * PI), 0.0f, 0.0f, scale);
        }
    }

    // 2. Dense empty-area & wasteland debris clusters scattered across open
    //    sandy lots, highway corridors, and outer flats (2-4 complementary
    //    pieces per debris pocket so empty ground looks richly war-torn!).
    const float halfMap = std::max(200.0f, arena.size() * 0.5f - 22.0f);
    const int clusterAttempts = (arena.size() > 700.0f) ? 620 : 280;
    for (int i = 0; i < clusterAttempts; ++i) {
        const uint32_t s = hash32(0x771199u ^ (static_cast<uint32_t>(i) * 0x9e3779b1u));
        const float px = randRange(s ^ 0x1u, -halfMap, halfMap);
        const float pz = randRange(s ^ 0x2u, -halfMap, halfMap);
        if (onRoad(px, pz, 2.2f) || blockedZone(px, pz)) continue;

        // Avoid embedding inside any building footprint
        bool insideBuilding = false;
        for (const BuildingSpec& b : layout.buildings) {
            const float r = 10.8f * std::max(b.footprintScaleX, b.footprintScaleZ);
            if (std::fabs(px - b.position.x) < r && std::fabs(pz - b.position.z) < r) {
                insideBuilding = true;
                break;
            }
        }
        if (insideBuilding) continue;

        const uint32_t pick = hash32(s ^ 0x3u) % 12u;
        PropKind primary = PropKind::RubbleMound;
        if (pick < 2)       primary = PropKind::RubbleMound;
        else if (pick < 4)  primary = PropKind::ScrapPile;
        else if (pick < 6)  primary = PropKind::Boulder;
        else if (pick < 8)  primary = PropKind::WreckedChassis;
        else if (pick < 9)  primary = PropKind::CollapsedGirder;
        else if (pick < 10) primary = PropKind::BrokenSlab;
        else if (pick < 11) primary = PropKind::JerseyBarrier;
        else                primary = PropKind::CrateCluster;

        const float scale = randRange(s ^ 0x4u, 0.85f, 1.45f);
        addInstance(primary, Vector3{px, 0.0f, pz},
                    randRange(s ^ 0x5u, 0.0f, 2.0f * PI), 0.0f, 0.0f, scale);

        // Scatter 1-2 smaller companion debris pieces right beside the main piece
        const int companions = 1 + static_cast<int>(hash32(s ^ 0x6u) % 2u);
        for (int c = 0; c < companions; ++c) {
            const uint32_t cs = hash32(s ^ (0x500u + static_cast<uint32_t>(c) * 73u));
            const float ang = randRange(cs ^ 0x1u, 0.0f, 2.0f * PI);
            const float dist = randRange(cs ^ 0x2u, 2.4f, 5.4f);
            const float cx = px + std::cos(ang) * dist;
            const float cz = pz + std::sin(ang) * dist;
            if (onRoad(cx, cz, 1.8f) || blockedZone(cx, cz)) continue;
            const uint32_t cPick = hash32(cs ^ 0x3u) % 6u;
            PropKind compKind = PropKind::BrokenSlab;
            if (cPick == 0)      compKind = PropKind::RustedBarrel;
            else if (cPick == 1) compKind = PropKind::ScrapPile;
            else if (cPick == 2) compKind = PropKind::RubbleMound;
            else if (cPick == 3) compKind = PropKind::CollapsedGirder;
            else if (cPick == 4) compKind = PropKind::Boulder;
            addInstance(compKind, Vector3{cx, 0.0f, cz},
                        randRange(cs ^ 0x4u, 0.0f, 2.0f * PI), 0.0f, 0.0f,
                        randRange(cs ^ 0x5u, 0.68f, 1.15f));
        }
    }

    TraceLog(LOG_INFO, "PROPS: InstancedPropSystem populated %d sculpted props across %zu cells",
             totalInstances_, cells_.size());
}

void InstancedPropSystem::draw(const LightingSystem& lighting,
                               const geom::Frustum* frustum,
                               const Vector3& cameraPos) const {
    lastDrawnInstances_ = 0;
    lastDrawCalls_ = 0;
    if (!meshesReady_ || totalInstances_ == 0 || !lighting.instancedReady()) return;

    for (int k = 0; k < kPropKindCount; ++k) scratch_[k].clear();

    const float maxDistSq = kDrawDistance * kDrawDistance;
    const int minCx = static_cast<int>(std::floor((cameraPos.x - kDrawDistance) / kCellSize));
    const int maxCx = static_cast<int>(std::floor((cameraPos.x + kDrawDistance) / kCellSize));
    const int minCz = static_cast<int>(std::floor((cameraPos.z - kDrawDistance) / kCellSize));
    const int maxCz = static_cast<int>(std::floor((cameraPos.z + kDrawDistance) / kCellSize));

    for (int cz = minCz; cz <= maxCz; ++cz) {
        for (int cx = minCx; cx <= maxCx; ++cx) {
            const auto it = cells_.find(cellKey(cx, cz));
            if (it == cells_.end()) continue;
            for (const PropInstance& inst : it->second) {
                const float dx = inst.position.x - cameraPos.x;
                const float dz = inst.position.z - cameraPos.z;
                if (dx * dx + dz * dz > maxDistSq) continue;
                if (frustum != nullptr &&
                    !frustum->intersectsSphere(inst.position, inst.radius)) {
                    continue;
                }
                scratch_[static_cast<int>(inst.kind)].push_back(inst.transform);
            }
        }
    }

    // Group draws by SurfaceKind inside 1 instanced batch bracket (1 shader bind,
    // <= 4 surface binds, 0 glGenBuffers/glDeleteBuffers!).
    bool batchStarted = false;
    for (int s = 0; s < kSurfaceKindCount; ++s) {
        for (int k = 0; k < kPropKindCount; ++k) {
            if (static_cast<int>(surfaces_[k]) != s) continue;
            const int count = static_cast<int>(scratch_[k].size());
            if (count == 0 || meshes_[k].vertexCount == 0) continue;
            if (!batchStarted) {
                lighting.beginInstancedBatch();
                batchStarted = true;
            }
            lighting.drawInstancedMesh(meshes_[k], surfaces_[k], scratch_[k].data(), count);
            lastDrawnInstances_ += count;
            ++lastDrawCalls_;
        }
    }
    if (batchStarted) lighting.endInstancedBatch();
}
