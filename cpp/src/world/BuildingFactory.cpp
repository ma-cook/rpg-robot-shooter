#include "world/BuildingFactory.hpp"

#include "math/Geom.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <future>
#include <random>
#include <thread>

// --- Building dimensions ------------------------------------------------------
namespace {
constexpr float kHalfWidth = 6.0f;           // 12x12 footprint
constexpr float kFoundationHeight = 0.6f;    // Foundation slab height
constexpr float kFoundationExtra = 1.0f;     // Extends beyond footprint
constexpr float kStepHeight = 0.3f;          // Step height
constexpr float kStepDepth = 1.5f;           // Step depth
constexpr float kPillarSize = 0.5f;          // Pillar cross-section
constexpr float kFloorThickness = 0.25f;     // Floor panel thickness
constexpr float kWallThickness = 0.2f;       // Wall panel thickness
constexpr float kFrameDepth = 0.15f;         // Window/door frame depth
constexpr float kCladdingWidth = 0.3f;       // Cladding strip width
constexpr float kCladdingDepth = 0.08f;      // Cladding depth
constexpr float kRoofEdgeHeight = 1.2f;      // Parapet height
constexpr float kRoofEdgeDepth = 0.6f;       // Parapet depth
constexpr float kLightSize = 0.25f;          // Light fixture size
constexpr float kWindowFrameBorder = 0.3f;   // Window frame bar thickness
constexpr float kDoorFrameBorder = 0.25f;    // Door frame bar thickness

// Color palette: weathered urban concrete, masonry, and corroded steel.
// Tints are calibrated to multiply cleanly against full-color CC0 PBR diffuse
// textures (concrete, brick, metal, asphalt, sidewalk) so real surface grime
// and normal-map relief read richly under torch and street-lamp lighting.
constexpr unsigned int kColFoundation   = 0x9aa0a6;  // poured concrete plinth
constexpr unsigned int kColPillar       = 0x9ca4ac;  // structural steel / concrete pier
constexpr unsigned int kColFloor        = 0xa4a8ad;  // dusty concrete slab
constexpr unsigned int kColWall         = 0xb8bec2;  // weathered concrete panel
constexpr unsigned int kColWallBrick    = 0xc8b4a8;  // weathered masonry brick facade
constexpr unsigned int kColFutAlloy     = 0x728294;  // futuristic brushed titanium-slate
constexpr unsigned int kColFutDark      = 0x465260;  // futuristic dark gunmetal armor
constexpr unsigned int kColFutTrim      = 0x8ea6ba;  // bright alloy exo-fin trim
constexpr unsigned int kColFutCyan      = 0x42e4f5;  // futuristic cyan energy strip
constexpr unsigned int kColFutAmber     = 0xff9a3c;  // futuristic amber energy strip
constexpr unsigned int kColFutBlue      = 0x5aa8ff;  // futuristic ice-blue energy strip
constexpr unsigned int kColFrame        = 0x626870;  // dark industrial metal frame
constexpr unsigned int kColGlass        = 0x3f7a88;  // dark teal glass
constexpr unsigned int kColCladding     = 0x8ea4a0;  // oxidized teal architectural trim
constexpr unsigned int kColCladdingRust = 0xa87c68;  // rusted steel cladding
constexpr unsigned int kColRoofEdge     = 0x92989e;
constexpr unsigned int kColRoofFeature  = 0x6c7278;
constexpr unsigned int kColRubble       = 0x989088;  // dusty concrete rubble
constexpr unsigned int kColLight        = 0xffd98a;  // dim warm amber
constexpr unsigned int kColHighwayDeck  = 0xb2b6bc;  // weathered highway asphalt
constexpr unsigned int kColHighwayRamp  = 0xa4a8b0;  // highway ramp asphalt
constexpr unsigned int kColHighwayRail  = 0xb4bac2;  // concrete jersey barrier rail
// Street props
constexpr unsigned int kColFootpath     = 0xb8b4ac;  // concrete sidewalk slab
constexpr unsigned int kColRoadMarking  = 0xb8b09c;  // sun-bleached road paint
constexpr unsigned int kColCrater       = 0x423c34;  // scorched sandy earth
constexpr unsigned int kColRock         = 0x9c9284;  // dusty sandstone rock
constexpr unsigned int kColDeadTree     = 0x5c4c40;  // weathered dry bark
constexpr unsigned int kColCarWreck     = 0x8a7468;  // rusted shell fallback
constexpr unsigned int kColContainer    = 0x90a0a8;  // weathered shipping container
constexpr unsigned int kColBarrier      = 0xb0b4b8;  // concrete jersey barrier

// Health per piece type
float healthByType(PieceType type) {
    switch (type) {
        case PieceType::Foundation:     return 100.0f;
        case PieceType::FoundationStep: return 80.0f;
        case PieceType::Pillar:         return 120.0f;
        case PieceType::FloorPanel:     return 60.0f;
        case PieceType::WallPanel:      return 50.0f;
        case PieceType::WindowFrame:    return 30.0f;
        case PieceType::WindowGlass:    return 10.0f;
        case PieceType::DoorFrame:      return 40.0f;
        case PieceType::Door:           return 35.0f;
        case PieceType::Cladding:       return 25.0f;
        case PieceType::RoofEdge:       return 60.0f;
        case PieceType::RoofFeature:    return 40.0f;
        case PieceType::LightFixture:   return 5.0f;
        case PieceType::Rubble:         return 25.0f;
        case PieceType::HighwayDeck:    return 200.0f;
        case PieceType::HighwayRamp:    return 150.0f;
        case PieceType::HighwayRail:    return 60.0f;
        // Street props
        case PieceType::Footpath:       return 15.0f;
        case PieceType::RoadMarking:    return 8.0f;
        case PieceType::Crater:         return 30.0f;
        case PieceType::Rock:           return 300.0f;
        case PieceType::DeadTree:       return 90.0f;
        case PieceType::CarWreck:       return 100.0f;
        case PieceType::Container:      return 160.0f;
        case PieceType::Barrier:        return 120.0f;
        default:                        return 30.0f;
    }
}

// Deterministic hash for procedural variation
uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352d;
    x ^= x >> 15;
    x *= 0x846ca68b;
    x ^= x >> 16;
    return x;
}

float randFromSeed(uint32_t seed, float min, float max) {
    return min + (static_cast<float>(hash32(seed) & 0xFFFFFF) / 0xFFFFFF) * (max - min);
}

int randIntFromSeed(uint32_t seed, int min, int max) {
    return min + static_cast<int>(randFromSeed(seed, 0.0f, 1.0f) * (max - min + 1));
}

bool randBoolFromSeed(uint32_t seed, float prob = 0.5f) {
    return randFromSeed(seed, 0.0f, 1.0f) < prob;
}

/** Non-deterministic helpers for collapse physics (matches DebrisSystem). */
float rand01() {
    return static_cast<float>(GetRandomValue(0, 10000)) / 10000.0f;
}

float randRange(float amplitude) {  // [-amplitude, +amplitude]
    return (rand01() - 0.5f) * 2.0f * amplitude;
}

float rand01FromSeed(uint32_t seed) {
    return randFromSeed(seed, 0.0f, 1.0f);
}

// --- Static render cache -------------------------------------------------------
// Intact Standing buildings merge their per-piece cube emissions into one GPU
// mesh per surface kind. Any piece death, collapse or heavy scorch (>~7 hits)
// drops the cache and the exact per-piece path takes over, so destructibility
// and damage feedback are preserved.

/** Scorch below this (≈7 weapon hits) marks cache dirty for re-bake. */
constexpr float kCacheScorchFloor = 0.9f;  // relative to the piece's creation scorch
/** Bake budget per drawn frame: cap runtime damage rebakes to 1 building/frame
 *  so combat destruction never stalls frame pacing. */
constexpr int kMaxCacheBakesPerFrame = 1;
/** Bake meshes across the full fog range (300u) with hysteresis beyond so the
 *  235-300u ring never falls through to thousands of immediate-mode cubes. */
constexpr float kCacheBakeDistance = 315.0f;
constexpr float kCacheEvictDistance = 365.0f;
/** Short settle delay before re-baking a damaged building (avoids per-shot churn). */
constexpr double kCacheRebakeCooldown = 0.45;
/** Beyond this range even buildings with missing pieces render as their one
 *  bounds box — per-piece detail is indistinguishable in deep fog. */
constexpr float kForcedBoxDistance = 360.0f;
  int g_cacheBakesThisFrame = 0;

}  // namespace

void beginBuildingCacheFrame() { g_cacheBakesThisFrame = 0; }

namespace {

// --- Hollow frame helpers ------------------------------------------------------
// Window/door frames are one damageable piece but render (and hit-test) as four
// border bars, leaving a real opening for the door. Windows are built with the
// frame alone (no glass panes), so every window opening stays truly open.

bool isFramePiece(PieceType type) {
    return type == PieceType::WindowFrame || type == PieceType::DoorFrame;
}

SurfaceKind surfaceForPiece(const BuildingPiece& piece) {
    if (piece.surfaceOverride != SurfaceKind::Count) return piece.surfaceOverride;
    switch (piece.type) {
        case PieceType::Foundation:
        case PieceType::FoundationStep:
        case PieceType::FloorPanel:
        case PieceType::WallPanel:
        case PieceType::RoofEdge:
        case PieceType::Rubble:
        case PieceType::Rock:
        case PieceType::HighwayRail:
        case PieceType::Barrier:
            return SurfaceKind::Concrete;
        case PieceType::HighwayDeck:
        case PieceType::HighwayRamp:
            return SurfaceKind::Asphalt;
        case PieceType::Footpath:
            return SurfaceKind::Sidewalk;
        case PieceType::Crater:
            return SurfaceKind::Sand;
        case PieceType::Pillar:
        case PieceType::WindowFrame:
        case PieceType::DoorFrame:
        case PieceType::Door:
        case PieceType::CarWreck:
        case PieceType::Container:
            return SurfaceKind::Metal;
        case PieceType::Cladding:
        case PieceType::RoofFeature:
            return SurfaceKind::FacadeTrim;
        default:
            return SurfaceKind::Default;
    }
}

float frameBorderFor(PieceType type) {
    return type == PieceType::DoorFrame ? kDoorFrameBorder : kWindowFrameBorder;
}

/** local->world rotation: yaw(Y) * roll(Z) * pitch(X), matching drawCube/rayObb. */
Vector3 rotatePieceOffset(const Vector3& local, float yaw, float pitch, float roll) {
    const float cosYaw = std::cos(yaw);
    const float sinYaw = std::sin(yaw);
    const float cosPitch = std::cos(pitch);
    const float sinPitch = std::sin(pitch);
    const float cosRoll = std::cos(roll);
    const float sinRoll = std::sin(roll);

    float x = local.x;
    float y = local.y * cosPitch - local.z * sinPitch;
    float z = local.y * sinPitch + local.z * cosPitch;
    const float rolledX = x * cosRoll - y * sinRoll;
    const float rolledY = x * sinRoll + y * cosRoll;
    return Vector3{rolledX * cosYaw + z * sinYaw, rolledY,
                   -rolledX * sinYaw + z * cosYaw};
}

/** Housing color for the fixture mount (dark corroded steel). */
constexpr unsigned int kColFixtureMount = 0x272b30;

/**
 * Minimum glow-orb radius per world unit of distance: at the 70-degree FOV /
 * 720p window one pixel subtends ~0.002 rad, so this keeps a distant fixture
 * orb at roughly pixel size. Without it the sub-pixel additive quad can fail
 * to rasterize at all and far lights vanish entirely.
 */
constexpr float kOrbPixelRadius = 0.002f;

/**
 * Small mount mesh behind a light fixture's glow: wall fixtures get a back
 * plate seated through the wall face plus a hood over the orb; roof fixtures
 * get a short pedestal post. Without it the glow reads as a light floating
 * against the wall. `normal` is the (fall-rotated) surface outward normal.
 * Only worth drawing near (sub-pixel beyond the mid tier).
 */
void drawFixtureMount(const BuildingPiece& piece, const LightingSystem* lighting,
                      const Vector3& normal) {
    if (lighting == nullptr) return;
    if (std::fabs(normal.y) < 0.5f) {
        const float yaw = std::atan2(normal.x, normal.z);
        // Back plate: crosses the wall face so the mount is visibly bolted on.
        lighting->drawCube(
            Vector3Add(piece.center, Vector3Scale(normal, -0.06f)),
            Vector3{0.26f, 0.26f, 0.14f}, ColorHex(kColFixtureMount), yaw);
        // Hood over the orb.
        lighting->drawCube(
            Vector3Add(Vector3Add(piece.center, Vector3Scale(normal, -0.01f)),
                       Vector3{0.0f, 0.15f, 0.0f}),
            Vector3{0.32f, 0.06f, 0.22f}, ColorHex(kColFixtureMount), yaw);
    } else {
        // Pedestal post under a roof-mounted orb: the fixture center sits
        // kLightSize (0.25) above the feature top, so the post spans down to
        // -0.26 to seat 0.01 into the roof with no gap.
        lighting->drawCube(
            Vector3Add(piece.center, Vector3Scale(normal, -0.15f)),
            Vector3{0.14f, 0.22f, 0.14f}, ColorHex(kColFixtureMount), 0.0f);
    }
}

struct FrameBar {
    Vector3 offset;  // local-space bar center relative to the piece center
    Vector3 half;    // bar half extents
    bool isTrim = true;  // true = dark metal frame trim, false = facade wall body
};

/**
 * Fill `out` with the sub-boxes of a hollow framed piece; returns bar count
 * (0 = solid).
 *
 * Full-height WindowFrame pieces are unified framed-wall sections: a solid
 * spandrel wall below, solid header wall above, solid left/right wall jambs,
 * and four recessed dark-metal inner frame bars lining a square/rectangular
 * hollow opening. DoorFrames (and compact standalone frames) use the four-bar
 * perimeter border.
 */
int frameBars(const BuildingPiece& piece, FrameBar out[8]) {
    const float hx = piece.half.x;
    const float hy = piece.half.y;
    const float hz = piece.half.z;

    if (piece.type == PieceType::WindowFrame && hy >= 1.15f && hx >= 0.75f) {
        const float openHalfY = hy * 0.50f;  // 25% solid spandrel, 50% opening, 25% solid header
        const float spandrelH = hy - openHalfY;
        const float jambW = std::clamp(hx * 0.16f, 0.14f, 0.36f);
        const float openHalfX = std::max(0.25f, hx - jambW);
        const float trimT = std::clamp(std::min(openHalfX, openHalfY) * 0.14f, 0.06f, 0.12f);
        const float trimHz = hz + 0.035f;

        // 1-4: Solid facade wall body surrounding the square window cutout.
        out[0] = FrameBar{{0.0f, -hy + spandrelH * 0.5f, 0.0f},
                          Vector3{hx, spandrelH * 0.5f, hz}, false};
        out[1] = FrameBar{{0.0f, hy - spandrelH * 0.5f, 0.0f},
                          Vector3{hx, spandrelH * 0.5f, hz}, false};
        out[2] = FrameBar{{-hx + jambW * 0.5f, 0.0f, 0.0f},
                          Vector3{jambW * 0.5f, openHalfY, hz}, false};
        out[3] = FrameBar{{hx - jambW * 0.5f, 0.0f, 0.0f},
                          Vector3{jambW * 0.5f, openHalfY, hz}, false};

        // 5-8: Inner dark-metal window frame lining the hollow square opening.
        out[4] = FrameBar{{0.0f, -openHalfY + trimT * 0.5f, 0.0f},
                          Vector3{openHalfX + 0.04f, trimT * 0.65f, trimHz + 0.03f}, true};
        out[5] = FrameBar{{0.0f, openHalfY - trimT * 0.5f, 0.0f},
                          Vector3{openHalfX + 0.04f, trimT * 0.6f, trimHz + 0.02f}, true};
        out[6] = FrameBar{{-openHalfX + trimT * 0.5f, 0.0f, 0.0f},
                          Vector3{trimT * 0.5f, openHalfY - trimT, trimHz}, true};
        out[7] = FrameBar{{openHalfX - trimT * 0.5f, 0.0f, 0.0f},
                          Vector3{trimT * 0.5f, openHalfY - trimT, trimHz}, true};
        return 8;
    }

    const float border = frameBorderFor(piece.type);
    if (border <= 0.0f || hx <= border || hy <= border) return 0;

    out[0] = FrameBar{{0.0f, hy - border * 0.5f, 0.0f},
                      Vector3{hx, border * 0.5f, hz}, true};
    out[1] = FrameBar{{0.0f, -hy + border * 0.5f, 0.0f},
                      Vector3{hx, border * 0.5f, hz}, true};
    out[2] = FrameBar{{-hx + border * 0.5f, 0.0f, 0.0f},
                      Vector3{border * 0.5f, hy - border, hz}, true};
    out[3] = FrameBar{{hx - border * 0.5f, 0.0f, 0.0f},
                      Vector3{border * 0.5f, hy - border, hz}, true};
    return 4;
}

/** Per-piece grime: darken and slightly warm/cool the base colour. */
Color weatherColor(Color base, uint32_t seed, float amount = 1.0f) {
    const float brightness = 1.0f - amount * randFromSeed(seed ^ 0x51u, 0.0f, 0.24f);
    const float shift = amount * randFromSeed(seed ^ 0xA7u, -0.08f, 0.08f);
    const auto channel = [&](unsigned char v, float gain) {
        return static_cast<unsigned char>(
            std::clamp(static_cast<float>(v) * brightness * gain, 0.0f, 255.0f));
    };
    return Color{channel(base.r, 1.0f + shift), channel(base.g, 1.0f),
                 channel(base.b, 1.0f - shift), base.a};
}

/** Rubble chunk colour: mostly concrete/steel shades with occasional glass. */
Color rubbleColorFromSeed(uint32_t seed) {
    const uint32_t pick = hash32(seed ^ 0x2f6a78u) % 7u;
    unsigned int hex = kColRubble;
    switch (pick) {
        case 0: hex = kColWall; break;
        case 1: hex = kColFloor; break;
        case 2: hex = kColPillar; break;
        case 3: hex = kColFrame; break;
        case 4: hex = kColRoofEdge; break;
        case 5: hex = kColGlass; break;
        default: hex = kColRubble; break;
    }
    return ColorHex(hex);
}
}  // namespace

bool Building::renderCacheStale() const {
    if (renderCache == nullptr) return false;
    // Fast O(1) path: pieces mutate *cacheDirtyFlag_ on damage/death/collapse.
    if (cacheDirtyFlag_ != nullptr) return *cacheDirtyFlag_;
    int alive = 0;
    for (const auto& piece : pieces) {
        if (!piece || piece->health <= 0.0f) continue;
        ++alive;
        if (piece->state != PieceState::Standing) return true;
        if (piece->scorch < piece->bakedScorch - 0.30f) return true;
    }
    return alive != renderCacheAliveCount_;
}

bool Building::renderCacheBakeable() const {
    for (const auto& piece : pieces) {
        if (!piece || piece->health <= 0.0f) continue;
        // Only actively falling or collapsing-pillar pieces stay dynamic;
        // Standing and settled Fallen rubble pieces bake cleanly into the static VBO!
        if (piece->state == PieceState::Falling || piece->pillarCollapsePending) return false;
    }
    return true;
}

namespace {
void uploadSurfaceBuffers(const BakedSurfaceBuffers& buf, StaticCubeMeshCache& cache) {
    for (int si = 0; si < kSurfaceKindCount; ++si) {
        if (buf.faces[si] == 0) continue;
        const int vertices = buf.faces[si] * 4;
        Mesh mesh{};
        mesh.vertexCount = vertices;
        mesh.triangleCount = buf.faces[si] * 2;
        mesh.vertices = static_cast<float*>(
            RL_MALLOC(static_cast<size_t>(vertices) * 3 * sizeof(float)));
        mesh.normals = static_cast<float*>(
            RL_MALLOC(static_cast<size_t>(vertices) * 3 * sizeof(float)));
        mesh.texcoords = static_cast<float*>(
            RL_MALLOC(static_cast<size_t>(vertices) * 2 * sizeof(float)));
        mesh.colors = static_cast<unsigned char*>(
            RL_MALLOC(static_cast<size_t>(vertices) * 4 * sizeof(unsigned char)));
        mesh.indices = static_cast<unsigned short*>(
            RL_MALLOC(static_cast<size_t>(buf.faces[si]) * 6 * sizeof(unsigned short)));
        std::memcpy(mesh.vertices, buf.pos[si].data(),
                    static_cast<size_t>(vertices) * 3 * sizeof(float));
        std::memcpy(mesh.normals, buf.nrm[si].data(),
                    static_cast<size_t>(vertices) * 3 * sizeof(float));
        std::memcpy(mesh.texcoords, buf.uv[si].data(),
                    static_cast<size_t>(vertices) * 2 * sizeof(float));
        std::memcpy(mesh.colors, buf.col[si].data(),
                    static_cast<size_t>(vertices) * 4 * sizeof(unsigned char));
        for (int f = 0; f < buf.faces[si]; ++f) {
            const unsigned short base = static_cast<unsigned short>(f * 4);
            mesh.indices[f * 6 + 0] = base;
            mesh.indices[f * 6 + 1] = static_cast<unsigned short>(base + 1);
            mesh.indices[f * 6 + 2] = static_cast<unsigned short>(base + 2);
            mesh.indices[f * 6 + 3] = base;
            mesh.indices[f * 6 + 4] = static_cast<unsigned short>(base + 2);
            mesh.indices[f * 6 + 5] = static_cast<unsigned short>(base + 3);
        }
        UploadMesh(&mesh, false);
        // Free CPU-side static attribute mirrors (~85% RAM savings); keep mesh.indices
        // non-null so direct-VAO renderers dispatch rlDrawVertexArrayElements.
        RL_FREE(mesh.vertices);  mesh.vertices = nullptr;
        RL_FREE(mesh.normals);   mesh.normals = nullptr;
        RL_FREE(mesh.texcoords); mesh.texcoords = nullptr;
        RL_FREE(mesh.colors);    mesh.colors = nullptr;
        cache.meshes[si] = mesh;
    }
}

uint8_t faceMaskForPiece(const BuildingPiece& piece) {
    // Only cull bottom (-Y) faces on boxes that are flat and permanently seated
    // on the ground, foundation, or roof slab. Never cull undersides of floors,
    // highway decks/ramps, or tilted rubble!
    const bool flat = std::fabs(piece.fallPitch) < 0.01f &&
                      std::fabs(piece.fallRoll) < 0.01f;
    if (!flat) return LightingSystem::kFaceAll;
    switch (piece.type) {
        case PieceType::Foundation:
        case PieceType::FoundationStep:
        case PieceType::Footpath:
        case PieceType::RoadMarking:
        case PieceType::Crater:
        case PieceType::Barrier:
        case PieceType::Container:
        case PieceType::RoofEdge:
        case PieceType::RoofFeature:
            return LightingSystem::kFaceNoBottom;
        case PieceType::Pillar:
        case PieceType::WallPanel:
        case PieceType::WindowFrame:
        case PieceType::DoorFrame:
        case PieceType::Door:
            if (piece.center.y - piece.half.y <= kFoundationHeight + 0.15f) {
                return LightingSystem::kFaceNoBottom;
            }
            return LightingSystem::kFaceAll;
        case PieceType::Rock:
        case PieceType::Rubble:
            if (piece.center.y - piece.half.y <= 0.15f) {
                return LightingSystem::kFaceNoBottom;
            }
            return LightingSystem::kFaceAll;
        default:
            return LightingSystem::kFaceAll;
    }
}
}  // namespace

int Building::appendNearGeometry(BakedSurfaceBuffers& out,
                                 int sectorIdx, int sectorCount,
                                 const Vector3& sectorOrigin) const {
    const bool filterSector = sectorIdx >= 0 && sectorCount > 0;
    const auto inSector = [&](const Vector3& pt) -> bool {
        if (!filterSector) return true;
        float ang = std::atan2(pt.z - sectorOrigin.z, pt.x - sectorOrigin.x);
        if (ang < 0.0f) ang += 2.0f * PI;
        const int s = std::clamp(
            static_cast<int>(std::floor(ang / (2.0f * PI) * static_cast<float>(sectorCount))),
            0, sectorCount - 1);
        return s == sectorIdx;
    };
    int alive = 0;
    const float roofLineY =
        floors > 0 ? (kFoundationHeight + static_cast<float>(floors) * floorHeight) : -1.0f;

    const auto appendCube = [&](const Vector3& center, const Vector3& size,
                                const Color& tint, float yaw, float pitch,
                                float roll, SurfaceKind surface, float taper,
                                bool emissive, uint8_t faceMask, float panelJitter) {
        const int si = static_cast<int>(surface);
        const float tileSize = LightingSystem::tileSizeFor(surface);
        Vector3 p[LightingSystem::kCubeVertexCount];
        Vector3 n[LightingSystem::kCubeVertexCount];
        Vector2 t[LightingSystem::kCubeVertexCount];
        const int vertCount = LightingSystem::writeCubeVerticesMasked(
            center, size, yaw, pitch, roll, tileSize, taper, faceMask, p, n, t);
        if (vertCount == 0) return;

        for (int i = 0; i < vertCount; ++i) {
            float aoMul = 1.0f;
            if (!emissive) {
                // Ground-contact soot/grime ramp (strongest at y = 0..2.2u)
                const float groundAo =
                    0.68f + 0.32f * std::clamp(p[i].y / 2.6f, 0.0f, 1.0f);
                // Underside overhang AO
                const float underAo = n[i].y < -0.5f ? 0.78f : 1.0f;
                // Subtle under-cornice shadow just below the roofline
                float corniceAo = 1.0f;
                if (roofLineY > 2.0f && std::fabs(n[i].y) < 0.5f) {
                    const float belowRoof = roofLineY - p[i].y;
                    if (belowRoof >= 0.0f && belowRoof < 1.15f) {
                        corniceAo = 0.87f + 0.13f * (belowRoof / 1.15f);
                    }
                }
                aoMul = groundAo * underAo * corniceAo * panelJitter;
            }
            out.pos[si].push_back(p[i].x);
            out.pos[si].push_back(p[i].y);
            out.pos[si].push_back(p[i].z);
            out.nrm[si].push_back(n[i].x);
            out.nrm[si].push_back(n[i].y);
            out.nrm[si].push_back(n[i].z);
            out.uv[si].push_back(t[i].x);
            out.uv[si].push_back(t[i].y);
            out.col[si].push_back(static_cast<unsigned char>(std::clamp(tint.r * aoMul, 0.0f, 255.0f)));
            out.col[si].push_back(static_cast<unsigned char>(std::clamp(tint.g * aoMul, 0.0f, 255.0f)));
            out.col[si].push_back(static_cast<unsigned char>(std::clamp(tint.b * aoMul, 0.0f, 255.0f)));
            out.col[si].push_back(emissive ? static_cast<unsigned char>(0) : tint.a);
        }
        out.faces[si] += vertCount / 4;
    };

    for (const auto& piece : pieces) {
        if (!piece || piece->health <= 0.0f) continue;
        ++alive;
        if (!inSector(piece->center)) continue;
        // Light fixtures: bake their static metal wall/roof mount brackets
        // directly into the GPU mesh so only the flickering emissive glow orb
        // stays dynamic (eliminates hundreds of per-frame immediate cubes).
        if (piece->type == PieceType::LightFixture) {
            if (piece->supportIndex >= 0 &&
                piece->supportIndex < static_cast<int>(pieces.size())) {
                const auto& support = pieces[static_cast<size_t>(piece->supportIndex)];
                if (!support || support->health <= 0.0f) continue;
            }
            const Vector3 normal = rotatePieceOffset(piece->orbNormal, 0.0f,
                                                     piece->fallPitch,
                                                     piece->fallRoll);
            const Color mountCol = ColorHex(kColFixtureMount);
            if (std::fabs(normal.y) < 0.5f) {
                const float yaw = std::atan2(normal.x, normal.z);
                appendCube(Vector3Add(piece->center, Vector3Scale(normal, -0.06f)),
                           Vector3{0.26f, 0.26f, 0.14f}, mountCol, yaw, 0.0f, 0.0f,
                           SurfaceKind::Metal, 1.0f, false,
                           static_cast<uint8_t>(LightingSystem::kFaceAll & ~LightingSystem::kFaceNegZ),
                           1.0f);
                appendCube(Vector3Add(Vector3Add(piece->center, Vector3Scale(normal, -0.01f)),
                                      Vector3{0.0f, 0.15f, 0.0f}),
                           Vector3{0.32f, 0.06f, 0.22f}, mountCol, yaw, 0.0f, 0.0f,
                           SurfaceKind::Metal, 1.0f, false,
                           static_cast<uint8_t>(LightingSystem::kFaceAll & ~LightingSystem::kFaceNegZ),
                           1.0f);
            } else {
                appendCube(Vector3Add(piece->center, Vector3Scale(normal, -0.15f)),
                           Vector3{0.14f, 0.22f, 0.14f}, mountCol, 0.0f, 0.0f, 0.0f,
                           SurfaceKind::Metal, 1.0f, false,
                           LightingSystem::kFaceNoBottom, 1.0f);
            }
            continue;
        }

        const float ratio = std::max(0.0f, piece->health / piece->maxHealth);
        Color tint = ColorLerp(piece->baseColor, Color{178, 45, 45, 255}, 0.35f * (1.0f - ratio));
        tint = Color{static_cast<unsigned char>(tint.r * piece->scorch),
                     static_cast<unsigned char>(tint.g * piece->scorch),
                     static_cast<unsigned char>(tint.b * piece->scorch), tint.a};
        const SurfaceKind surface = surfaceForPiece(*piece);
        const Vector3 size = Vector3Scale(piece->half, 2.0f);
        const uint32_t jSeed =
            static_cast<uint32_t>(std::lround(piece->center.x * 3.0f)) * 73856093u ^
            static_cast<uint32_t>(std::lround(piece->center.y * 3.0f)) * 19349663u ^
            static_cast<uint32_t>(std::lround(piece->center.z * 3.0f)) * 83492791u;
        const float jitter = randFromSeed(jSeed, 0.94f, 1.05f);
        const uint8_t pieceMask = faceMaskForPiece(*piece);
        piece->bakedScorch = piece->scorch;

        FrameBar bars[8];
        const int barCount = isFramePiece(piece->type) ? frameBars(*piece, bars) : 0;
        if (barCount > 0) {
            Color trimTint = ColorLerp(ColorHex(kColFrame), Color{178, 45, 45, 255},
                                       0.35f * (1.0f - ratio));
            trimTint = Color{static_cast<unsigned char>(trimTint.r * piece->scorch),
                             static_cast<unsigned char>(trimTint.g * piece->scorch),
                             static_cast<unsigned char>(trimTint.b * piece->scorch),
                             trimTint.a};
            for (int i = 0; i < barCount; ++i) {
                const Vector3 barCenter = Vector3Add(
                    piece->center,
                    rotatePieceOffset(bars[i].offset, piece->yaw, piece->fallPitch,
                                      piece->fallRoll));
                const SurfaceKind barSurface =
                    bars[i].isTrim ? SurfaceKind::Metal : surface;
                const Color barTint = bars[i].isTrim ? trimTint : tint;
                const uint8_t barMask = (i == 0) ? pieceMask : LightingSystem::kFaceAll;
                appendCube(barCenter, Vector3Scale(bars[i].half, 2.0f), barTint,
                           piece->yaw, piece->fallPitch, piece->fallRoll, barSurface,
                           piece->taper, false, barMask, jitter);
            }
        } else {
            const Color pieceTint = piece->emissiveStrip ? piece->baseColor : tint;
            const SurfaceKind pieceSurf =
                piece->emissiveStrip ? SurfaceKind::Default : surface;
            appendCube(piece->center, size, pieceTint, piece->yaw, piece->fallPitch,
                       piece->fallRoll, pieceSurf, piece->taper, piece->emissiveStrip,
                       pieceMask, jitter);
        }
    }

    const auto appendRoundPrism = [&](const Vector3& center, const Vector3& size,
                                      const Color& tint, float yaw, SurfaceKind surface,
                                      float taper, bool emissive, int sides) {
        const int si = static_cast<int>(surface);
        const float tileSize = LightingSystem::tileSizeFor(surface);
        const float rx0 = size.x * 0.5f;
        const float rz0 = size.z * 0.5f;
        const float rx1 = rx0 * std::clamp(taper, 0.05f, 1.4f);
        const float rz1 = rz0 * std::clamp(taper, 0.05f, 1.4f);
        const float y0 = center.y - size.y * 0.5f;
        const float y1 = center.y + size.y * 0.5f;
        const float slopeY = (rx0 - rx1) / std::max(0.1f, size.y);
        const float cosY = std::cos(yaw);
        const float sinY = std::sin(yaw);

        const auto pushVert = [&](const Vector3& p, const Vector3& n, float u, float v) {
            float aoMul = 1.0f;
            if (!emissive) {
                const float groundAo =
                    0.68f + 0.32f * std::clamp(p.y / 2.6f, 0.0f, 1.0f);
                aoMul = groundAo * (n.y < -0.5f ? 0.78f : 1.0f);
            }
            out.pos[si].push_back(p.x);
            out.pos[si].push_back(p.y);
            out.pos[si].push_back(p.z);
            out.nrm[si].push_back(n.x);
            out.nrm[si].push_back(n.y);
            out.nrm[si].push_back(n.z);
            out.uv[si].push_back(u);
            out.uv[si].push_back(v);
            out.col[si].push_back(static_cast<unsigned char>(std::clamp(tint.r * aoMul, 0.0f, 255.0f)));
            out.col[si].push_back(static_cast<unsigned char>(std::clamp(tint.g * aoMul, 0.0f, 255.0f)));
            out.col[si].push_back(static_cast<unsigned char>(std::clamp(tint.b * aoMul, 0.0f, 255.0f)));
            out.col[si].push_back(emissive ? static_cast<unsigned char>(0) : tint.a);
        };

        const int nSides = (sides >= 12) ? 12 : 8;
        Vector3 bPts[12];
        Vector3 tPts[12];
        Vector3 sNrm[12];
        for (int k = 0; k < nSides; ++k) {
            const float a = (2.0f * PI * static_cast<float>(k)) / static_cast<float>(nSides);
            const float ca = std::cos(a);
            const float sa = std::sin(a);
            const float lx0 = ca * rx0, lz0 = sa * rz0;
            const float lx1 = ca * rx1, lz1 = sa * rz1;
            bPts[k] = Vector3{center.x + lx0 * cosY + lz0 * sinY, y0,
                              center.z - lx0 * sinY + lz0 * cosY};
            tPts[k] = Vector3{center.x + lx1 * cosY + lz1 * sinY, y1,
                              center.z - lx1 * sinY + lz1 * cosY};
            const Vector3 ln = Vector3Normalize(Vector3{ca, slopeY, sa});
            sNrm[k] = Vector3{ln.x * cosY + ln.z * sinY, ln.y,
                              -ln.x * sinY + ln.z * cosY};
        }
        const float circum = 2.0f * PI * std::max(rx0, rz0);
        for (int k = 0; k < nSides; ++k) {
            const int kn = (k + 1) % nSides;
            const float u0 = (static_cast<float>(k) / static_cast<float>(nSides)) * (circum / tileSize);
            const float u1 = (static_cast<float>(k + 1) / static_cast<float>(nSides)) * (circum / tileSize);
            const float v0 = y0 / tileSize;
            const float v1 = y1 / tileSize;
            // Smooth cylindrical normals per vertex for genuinely rounded shading!
            pushVert(bPts[kn], sNrm[kn], u1, v0);
            pushVert(bPts[k],  sNrm[k],  u0, v0);
            pushVert(tPts[k],  sNrm[k],  u0, v1);
            pushVert(tPts[kn], sNrm[kn], u1, v1);
        }
        out.faces[si] += nSides;

        // Top cap: (nSides / 2) CCW quads covering the 8-gon or 12-gon cleanly.
        const Vector3 topCenter{center.x, y1, center.z};
        const Vector3 upN{0.0f, 1.0f, 0.0f};
        const int capQuads = nSides / 2;
        for (int q = 0; q < capQuads; ++q) {
            const int k0 = q * 2;
            const int k1 = (k0 + 1) % nSides;
            const int k2 = (k0 + 2) % nSides;
            pushVert(topCenter, upN, topCenter.x / tileSize, topCenter.z / tileSize);
            pushVert(tPts[k2],  upN, tPts[k2].x / tileSize,  tPts[k2].z / tileSize);
            pushVert(tPts[k1],  upN, tPts[k1].x / tileSize,  tPts[k1].z / tileSize);
            pushVert(tPts[k0],  upN, tPts[k0].x / tileSize,  tPts[k0].z / tileSize);
        }
        out.faces[si] += capQuads;
    };

    const auto appendHorizCylinder = [&](const Vector3& center, const Vector3& size,
                                         const Color& tint, float yaw, SurfaceKind surface,
                                         bool emissive) {
        const int si = static_cast<int>(surface);
        const float tileSize = LightingSystem::tileSizeFor(surface);
        const float hx = size.x * 0.5f;
        const float ry = std::max(0.02f, size.y * 0.5f);
        const float rz = std::max(0.02f, size.z * 0.5f);
        const float cosY = std::cos(yaw);
        const float sinY = std::sin(yaw);

        const auto toWorld = [&](float lx, float ly, float lz) {
            return Vector3{
                center.x + lx * cosY + lz * sinY,
                center.y + ly,
                center.z - lx * sinY + lz * cosY};
        };
        const auto rotNormal = [&](float nx, float ny, float nz) {
            return Vector3{
                nx * cosY + nz * sinY,
                ny,
                -nx * sinY + nz * cosY};
        };
        const auto pushVert = [&](const Vector3& p, const Vector3& n, float u, float v) {
            float aoMul = 1.0f;
            if (!emissive) {
                const float groundAo =
                    0.68f + 0.32f * std::clamp(p.y / 2.6f, 0.0f, 1.0f);
                aoMul = groundAo * (n.y < -0.5f ? 0.78f : 1.0f);
            }
            out.pos[si].push_back(p.x);
            out.pos[si].push_back(p.y);
            out.pos[si].push_back(p.z);
            out.nrm[si].push_back(n.x);
            out.nrm[si].push_back(n.y);
            out.nrm[si].push_back(n.z);
            out.uv[si].push_back(u);
            out.uv[si].push_back(v);
            out.col[si].push_back(static_cast<unsigned char>(std::clamp(tint.r * aoMul, 0.0f, 255.0f)));
            out.col[si].push_back(static_cast<unsigned char>(std::clamp(tint.g * aoMul, 0.0f, 255.0f)));
            out.col[si].push_back(static_cast<unsigned char>(std::clamp(tint.b * aoMul, 0.0f, 255.0f)));
            out.col[si].push_back(emissive ? static_cast<unsigned char>(0) : tint.a);
        };

        constexpr int kSides = 8;
        Vector3 lPts[kSides];
        Vector3 rPts[kSides];
        Vector3 rNrm[kSides];
        for (int k = 0; k < kSides; ++k) {
            const float a = (2.0f * PI * static_cast<float>(k)) / static_cast<float>(kSides);
            const float sa = std::sin(a);
            const float ca = std::cos(a);
            const float ly = sa * ry;
            const float lz = ca * rz;
            lPts[k] = toWorld(-hx, ly, lz);
            rPts[k] = toWorld(+hx, ly, lz);
            const Vector3 ln = Vector3Normalize(Vector3{0.0f, sa / ry, ca / rz});
            rNrm[k] = rotNormal(0.0f, ln.y, ln.z);
        }
        const float uLen = size.x / tileSize;
        const float circum = 2.0f * PI * std::max(ry, rz);
        for (int k = 0; k < kSides; ++k) {
            const int kn = (k + 1) % kSides;
            const float v0 = (static_cast<float>(k) / static_cast<float>(kSides)) * (circum / tileSize);
            const float v1 = (static_cast<float>(k + 1) / static_cast<float>(kSides)) * (circum / tileSize);
            // CCW outward winding around the local X axis.
            pushVert(lPts[k],  rNrm[k],  0.0f, v0);
            pushVert(rPts[k],  rNrm[k],  uLen, v0);
            pushVert(rPts[kn], rNrm[kn], uLen, v1);
            pushVert(lPts[kn], rNrm[kn], 0.0f, v1);
        }
        out.faces[si] += kSides;

        // End caps at +X and -X (2 quads each covering the 8-gon) so rounded
        // parapet moldings, window sills, and pipes never appear hollow.
        const Vector3 capPosC = toWorld(+hx, 0.0f, 0.0f);
        const Vector3 capNegC = toWorld(-hx, 0.0f, 0.0f);
        const Vector3 posXN = rotNormal(1.0f, 0.0f, 0.0f);
        const Vector3 negXN = rotNormal(-1.0f, 0.0f, 0.0f);
        for (int q = 0; q < 4; ++q) {
            const int k0 = q * 2;
            const int k1 = (k0 + 1) % kSides;
            const int k2 = (k0 + 2) % kSides;
            pushVert(capPosC,  posXN, 0.5f, 0.5f);
            pushVert(rPts[k2], posXN, 0.5f, 0.5f);
            pushVert(rPts[k1], posXN, 0.5f, 0.5f);
            pushVert(rPts[k0], posXN, 0.5f, 0.5f);

            pushVert(capNegC,  negXN, 0.5f, 0.5f);
            pushVert(lPts[k0], negXN, 0.5f, 0.5f);
            pushVert(lPts[k1], negXN, 0.5f, 0.5f);
            pushVert(lPts[k2], negXN, 0.5f, 0.5f);
        }
        out.faces[si] += 8;
    };

    // Decoupled visual-only architectural decor (rounded 12-sided corner drums,
    // horizontal bullnose parapets/cornices, framed wall-panel relief plates,
    // louvers, service pipes, domed cupolas, cylindrical water tanks, HVAC,
    // antennas, canopies, wall AC condensers, drainpipes, ruin rebar).
    // Automatically skipped whenever its parent piece is destroyed or collapsing!
    for (const VisualDecor& d : visualDecors) {
        if (d.parentPieceIndex >= 0 &&
            d.parentPieceIndex < static_cast<int>(pieces.size())) {
            const auto& parent = pieces[static_cast<size_t>(d.parentPieceIndex)];
            if (!parent || parent->health <= 0.0f ||
                parent->state != PieceState::Standing ||
                parent->pillarCollapsePending ||
                (d.center.y + d.size.y * 0.5f > parent->center.y + parent->half.y + 0.35f)) {
                continue;
            }
            if (!inSector(parent->center)) continue;
        } else if (!inSector(d.center)) {
            continue;
        }
        if (d.shape == DecorShape::RoundColumn) {
            appendRoundPrism(d.center, d.size, d.color, d.yaw, d.surface, d.taper,
                             d.emissive, 12);
        } else if (d.shape == DecorShape::OctaPrism) {
            appendRoundPrism(d.center, d.size, d.color, d.yaw, d.surface, d.taper,
                             d.emissive, 8);
        } else if (d.shape == DecorShape::HorizCylinder) {
            appendHorizCylinder(d.center, d.size, d.color, d.yaw, d.surface, d.emissive);
        } else {
            appendCube(d.center, d.size, d.color, d.yaw, d.pitch, d.roll, d.surface,
                       d.taper, d.emissive, d.faceMask, 1.0f);
        }
    }

    return alive;
}

void Building::appendMidLodGeometry(BakedSurfaceBuffers& out) const {
    if (floors <= 0) return;

    const float bodyH = static_cast<float>(floors) * floorHeight;
    const float foundH = kFoundationHeight;
    const float w = std::max(4.0f, localHalfX * 2.0f);
    const float d = std::max(4.0f, localHalfZ * 2.0f);

    const auto appendShellBox = [&](const Vector3& center, const Vector3& size,
                                    const Color& tint, SurfaceKind surface,
                                    bool emissive, float taper = 1.0f) {
        const int si = static_cast<int>(surface);
        const float tileSize = LightingSystem::tileSizeFor(surface);
        Vector3 p[LightingSystem::kCubeVertexCount];
        Vector3 n[LightingSystem::kCubeVertexCount];
        Vector2 t[LightingSystem::kCubeVertexCount];
        const int vertCount = LightingSystem::writeCubeVerticesMasked(
            center, size, yaw, 0.0f, 0.0f, tileSize, taper,
            LightingSystem::kFaceNoBottom, p, n, t);
        for (int i = 0; i < vertCount; ++i) {
            const float aoMul =
                emissive ? 1.0f
                         : (0.70f + 0.30f * std::clamp(p[i].y / 3.0f, 0.0f, 1.0f));
            out.pos[si].push_back(p[i].x);
            out.pos[si].push_back(p[i].y);
            out.pos[si].push_back(p[i].z);
            out.nrm[si].push_back(n[i].x);
            out.nrm[si].push_back(n[i].y);
            out.nrm[si].push_back(n[i].z);
            out.uv[si].push_back(t[i].x);
            out.uv[si].push_back(t[i].y);
            out.col[si].push_back(static_cast<unsigned char>(std::clamp(tint.r * aoMul, 0.0f, 255.0f)));
            out.col[si].push_back(static_cast<unsigned char>(std::clamp(tint.g * aoMul, 0.0f, 255.0f)));
            out.col[si].push_back(static_cast<unsigned char>(std::clamp(tint.b * aoMul, 0.0f, 255.0f)));
            out.col[si].push_back(emissive ? static_cast<unsigned char>(0) : tint.a);
        }
        out.faces[si] += vertCount / 4;
    };

    // Smooth 8-sided chamfered/rounded Mid-LOD drum (12 faces) so distant
    // buildings keep rounded corners and architectural trim relief too!
    const auto appendShellOcta = [&](const Vector3& center, const Vector3& size,
                                     const Color& tint, SurfaceKind surface,
                                     float taper = 1.0f) {
        const int si = static_cast<int>(surface);
        const float tileSize = LightingSystem::tileSizeFor(surface);
        const float rx0 = size.x * 0.54f;
        const float rz0 = size.z * 0.54f;
        const float rx1 = rx0 * std::clamp(taper, 0.1f, 1.2f);
        const float rz1 = rz0 * std::clamp(taper, 0.1f, 1.2f);
        const float y0 = center.y - size.y * 0.5f;
        const float y1 = center.y + size.y * 0.5f;
        const float slopeY = (rx0 - rx1) / std::max(0.1f, size.y);
        const float rotYaw = yaw + PI * 0.125f;  // flat faces align with cardinal facades, corners rounded!
        const float cosY = std::cos(rotYaw);
        const float sinY = std::sin(rotYaw);

        const auto pushVert = [&](const Vector3& p, const Vector3& n, float u, float v) {
            const float aoMul = 0.70f + 0.30f * std::clamp(p.y / 3.0f, 0.0f, 1.0f);
            out.pos[si].push_back(p.x);
            out.pos[si].push_back(p.y);
            out.pos[si].push_back(p.z);
            out.nrm[si].push_back(n.x);
            out.nrm[si].push_back(n.y);
            out.nrm[si].push_back(n.z);
            out.uv[si].push_back(u);
            out.uv[si].push_back(v);
            out.col[si].push_back(static_cast<unsigned char>(std::clamp(tint.r * aoMul, 0.0f, 255.0f)));
            out.col[si].push_back(static_cast<unsigned char>(std::clamp(tint.g * aoMul, 0.0f, 255.0f)));
            out.col[si].push_back(static_cast<unsigned char>(std::clamp(tint.b * aoMul, 0.0f, 255.0f)));
            out.col[si].push_back(tint.a);
        };

        Vector3 bPts[8], tPts[8], sNrm[8];
        for (int k = 0; k < 8; ++k) {
            const float a = (2.0f * PI * static_cast<float>(k)) / 8.0f;
            const float ca = std::cos(a), sa = std::sin(a);
            const float lx0 = ca * rx0, lz0 = sa * rz0;
            const float lx1 = ca * rx1, lz1 = sa * rz1;
            bPts[k] = Vector3{center.x + lx0 * cosY + lz0 * sinY, y0,
                              center.z - lx0 * sinY + lz0 * cosY};
            tPts[k] = Vector3{center.x + lx1 * cosY + lz1 * sinY, y1,
                              center.z - lx1 * sinY + lz1 * cosY};
            const Vector3 ln = Vector3Normalize(Vector3{ca, slopeY, sa});
            sNrm[k] = Vector3{ln.x * cosY + ln.z * sinY, ln.y,
                              -ln.x * sinY + ln.z * cosY};
        }
        const float circum = 2.0f * PI * std::max(rx0, rz0);
        for (int k = 0; k < 8; ++k) {
            const int kn = (k + 1) % 8;
            const float u0 = (static_cast<float>(k) / 8.0f) * (circum / tileSize);
            const float u1 = (static_cast<float>(k + 1) / 8.0f) * (circum / tileSize);
            pushVert(bPts[kn], sNrm[kn], u1, y0 / tileSize);
            pushVert(bPts[k],  sNrm[k],  u0, y0 / tileSize);
            pushVert(tPts[k],  sNrm[k],  u0, y1 / tileSize);
            pushVert(tPts[kn], sNrm[kn], u1, y1 / tileSize);
        }
        const Vector3 topCenter{center.x, y1, center.z};
        const Vector3 upN{0.0f, 1.0f, 0.0f};
        for (int q = 0; q < 4; ++q) {
            const int k0 = q * 2, k1 = (k0 + 1) % 8, k2 = (k0 + 2) % 8;
            pushVert(topCenter, upN, topCenter.x / tileSize, topCenter.z / tileSize);
            pushVert(tPts[k2],  upN, tPts[k2].x / tileSize,  tPts[k2].z / tileSize);
            pushVert(tPts[k1],  upN, tPts[k1].x / tileSize,  tPts[k1].z / tileSize);
            pushVert(tPts[k0],  upN, tPts[k0].x / tileSize,  tPts[k0].z / tileSize);
        }
        out.faces[si] += 12;
    };

    // 1. Concrete plinth foundation (5 faces)
    appendShellBox(Vector3{origin.x, foundH * 0.5f, origin.z},
                   Vector3{w + 1.2f, foundH, d + 1.2f},
                   ColorHex(kColFoundation), SurfaceKind::Concrete, false);
    // 2. Rounded 8-sided textured architectural hull with FacadeTrim panel relief (12 faces)
    appendShellOcta(Vector3{origin.x, foundH + bodyH * 0.5f, origin.z},
                    Vector3{w, bodyH, d},
                    primaryWallColor,
                    primaryWallSurface == SurfaceKind::Concrete ? SurfaceKind::FacadeTrim
                                                                : primaryWallSurface);
    // 3. Rounded tapered roof parapet crown (12 faces -> 29 total classic faces)
    appendShellOcta(Vector3{origin.x, foundH + bodyH + 0.65f, origin.z},
                    Vector3{w * 0.96f, 1.3f, d * 0.96f},
                    style == BuildingStyle::Futuristic ? ColorHex(kColFutDark)
                                                       : ColorHex(kColRoofEdge),
                    SurfaceKind::FacadeTrim, 0.86f);
    // 4. Futuristic / Hybrid emissive roofline band (5 faces -> 34 total)
    if (!noLights && (style == BuildingStyle::Futuristic || style == BuildingStyle::Hybrid)) {
        appendShellBox(Vector3{origin.x, foundH + bodyH - 0.25f, origin.z},
                       Vector3{w + 0.28f, 0.26f, d + 0.28f},
                       primaryAccentColor, SurfaceKind::Default, true);
    }
}

void BakedSurfaceBuffers::appendBox(SurfaceKind surface, const Vector3& center,
                                    const Vector3& size, float yaw, float pitch,
                                    float roll, Color color, uint8_t faceMask,
                                    float taper) {
    const int si = static_cast<int>(surface);
    if (si < 0 || si >= kSurfaceKindCount) return;
    Vector3 vPos[LightingSystem::kCubeVertexCount];
    Vector3 vNrm[LightingSystem::kCubeVertexCount];
    Vector2 vUv[LightingSystem::kCubeVertexCount];
    const int vCount = LightingSystem::writeCubeVerticesMasked(
        center, size, yaw, pitch, roll, LightingSystem::tileSizeFor(surface),
        taper, faceMask, vPos, vNrm, vUv);
    if (vCount <= 0) return;
    auto& pOut = pos[si];
    auto& nOut = nrm[si];
    auto& uOut = uv[si];
    auto& cOut = col[si];
    for (int i = 0; i < vCount; ++i) {
        pOut.push_back(vPos[i].x); pOut.push_back(vPos[i].y); pOut.push_back(vPos[i].z);
        nOut.push_back(vNrm[i].x); nOut.push_back(vNrm[i].y); nOut.push_back(vNrm[i].z);
        uOut.push_back(vUv[i].x);  uOut.push_back(vUv[i].y);
        cOut.push_back(color.r);   cOut.push_back(color.g);
        cOut.push_back(color.b);   cOut.push_back(color.a);
    }
    faces[si] += vCount / 4;
}

void uploadBakedSurfaceBuffers(const BakedSurfaceBuffers& buf, StaticCubeMeshCache& out) {
    uploadSurfaceBuffers(buf, out);
}

void Building::bakeRenderCache() const {
    auto cache = std::make_unique<StaticCubeMeshCache>();
    static BakedSurfaceBuffers sBuf;
    sBuf.clear();
    const int alive = appendNearGeometry(sBuf);
    uploadSurfaceBuffers(sBuf, *cache);
    renderCacheAliveCount_ = alive;
    renderCachePieceCount_ = alive;
    renderCache = std::move(cache);
    lastCacheDirtyTime_ = GetTime();
    if (cacheDirtyFlag_ != nullptr) *cacheDirtyFlag_ = false;
}

void Building::bakeMidLodCache() const {
    auto cache = std::make_unique<StaticCubeMeshCache>();
    static BakedSurfaceBuffers sBuf;
    sBuf.clear();
    appendMidLodGeometry(sBuf);
    uploadSurfaceBuffers(sBuf, *cache);
    midLodCache = std::move(cache);
}

int Building::drawFixtureGlows(const LightingSystem* lighting,
                               const geom::Frustum* frustum,
                               const Vector3* cameraPos,
                               bool mountsBaked) const {
    if (lighting == nullptr || lightFixtures.empty()) return 0;
    if (lighting->isShadowPass()) return 0;
    int count = 0;
    for (const BuildingPiece* piece : lightFixtures) {
        if (!piece || piece->health <= 0.0f) continue;
        if (piece->supportIndex >= 0 &&
            piece->supportIndex < static_cast<int>(pieces.size())) {
            const auto& support = pieces[static_cast<size_t>(piece->supportIndex)];
            if (!support || support->health <= 0.0f) continue;
        }
        if (frustum != nullptr &&
            !frustum->intersectsSphere(piece->center,
                                       Vector3Length(piece->half))) {
            continue;
        }
        const float dist = cameraPos != nullptr
                               ? Vector3Distance(*cameraPos, piece->center)
                               : 0.0f;
        const Vector3 orbNormal =
            (piece->fallPitch == 0.0f && piece->fallRoll == 0.0f)
                ? piece->orbNormal
                : rotatePieceOffset(piece->orbNormal, 0.0f,
                                    piece->fallPitch, piece->fallRoll);
        if (!mountsBaked && dist < kLodMidDistance) {
            drawFixtureMount(*piece, lighting, orbNormal);
        }
        const float orbRadius = std::max(piece->half.x * 2.0f * 0.62f,
                                         dist * kOrbPixelRadius);
        lighting->queueLightOrb(piece->center, orbRadius,
                                piece->fixtureShape == 1, orbNormal);
        ++count;
    }
    return count;
}

// --- BuildingPiece --------------------------------------------------------------

void BuildingPiece::takeDamage(float amount, const Vector3& /*hitPoint*/) {
    if (health <= 0.0f) {
        if (ownerCacheDirty != nullptr) *ownerCacheDirty = true;
        return;
    }
    // Scale scorch darkening by actual damage (5 dmg = 1 standard laser hit) so
    // tiny per-frame walk-brush chips do not rapidly darken & thrash static VBOs.
    const float hitEquiv = std::clamp(amount / 5.0f, 0.0f, 3.0f);
    scorch *= std::pow(0.985f, hitEquiv);
    // Collapsed rubble crumbles away the first time it is damaged again; the
    // DamageSystem death listeners then spawn the debris burst.
    if (state != PieceState::Standing) health = 0.0f;
    if (ownerCacheDirty != nullptr &&
        (health <= 0.0f || state != PieceState::Standing ||
         scorch < bakedScorch - 0.30f)) {
        *ownerCacheDirty = true;
    }
}

float BuildingPiece::rayHit(const Ray& ray, float maxDist, RobotPart* /*partOut*/) const {
    if (health <= 0.0f) return -1.0f;
    if (isFramePiece(type)) {
        FrameBar bars[8];
        const int barCount = frameBars(*this, bars);
        if (barCount > 0) {
            float best = -1.0f;
            for (int i = 0; i < barCount; ++i) {
                const Vector3 barCenter = Vector3Add(
                    center, rotatePieceOffset(bars[i].offset, yaw, fallPitch, fallRoll));
                const float t = geom::rayObb(ray.position, ray.direction, barCenter,
                                             bars[i].half, yaw, fallPitch,
                                             best < 0.0f ? maxDist : best, fallRoll);
                if (t >= 0.0f && (best < 0.0f || t < best)) best = t;
            }
            return best;
        }
    }
    return geom::rayObb(ray.position, ray.direction, center, half, yaw, fallPitch, maxDist,
                        fallRoll);
}

bool BuildingPiece::rayBounds(Vector3& minOut, Vector3& maxOut) const {
    // Exact world AABB of the oriented box: rotate the three local axes with
    // the same order geom::rayObb peels (pitch about X, roll about Z, yaw about
    // Y) and sum |component| * half extents per world axis.
    const auto axis = [&](float x, float y, float z) {
        Vector3 v = Vector3RotateByAxisAngle(Vector3{x, y, z}, Vector3{1.0f, 0.0f, 0.0f},
                                             fallPitch);
        v = Vector3RotateByAxisAngle(v, Vector3{0.0f, 0.0f, 1.0f}, fallRoll);
        return Vector3RotateByAxisAngle(v, Vector3{0.0f, 1.0f, 0.0f}, yaw);
    };
    const Vector3 ax = axis(1.0f, 0.0f, 0.0f);
    const Vector3 ay = axis(0.0f, 1.0f, 0.0f);
    const Vector3 az = axis(0.0f, 0.0f, 1.0f);
    const Vector3 extent{
        std::fabs(ax.x) * half.x + std::fabs(ay.x) * half.y + std::fabs(az.x) * half.z,
        std::fabs(ax.y) * half.x + std::fabs(ay.y) * half.y + std::fabs(az.y) * half.z,
        std::fabs(ax.z) * half.x + std::fabs(ay.z) * half.y + std::fabs(az.z) * half.z,
    };
    minOut = Vector3Subtract(center, extent);
    maxOut = Vector3Add(center, extent);
    return true;
}

// --- Building -------------------------------------------------------------------

BuildingLodTier buildingLodTier(float distance) {
    if (distance < kLodNearDistance) return BuildingLodTier::Near;
    if (distance < kLodMidDistance) return BuildingLodTier::Mid;
    if (distance < kLodFarDistance) return BuildingLodTier::Far;
    return BuildingLodTier::Silhouette;
}

bool isUprightFacadePiece(PieceType type) {
    switch (type) {
        case PieceType::WallPanel:
        case PieceType::WindowFrame:
        case PieceType::WindowGlass:
        case PieceType::DoorFrame:
        case PieceType::Door:
        case PieceType::Cladding:
        case PieceType::RoofEdge:
            return true;
        default:
            return false;
    }
}

bool isDetailPiece(PieceType type) {
    switch (type) {
        case PieceType::WindowGlass:
        case PieceType::LightFixture:
        case PieceType::Cladding:
        case PieceType::DoorFrame:
        // Ground decal props vanish with the detail tiers (the static cache
        // keeps them visible; this only trims the per-piece fallback).
        case PieceType::Footpath:
        case PieceType::RoadMarking:
        case PieceType::Crater:
            return true;
        default:
            return false;
    }
}

bool isFarDetailPiece(PieceType type) {
    return isDetailPiece(type) || type == PieceType::WindowFrame ||
           type == PieceType::Door ||
           type == PieceType::Rock || type == PieceType::DeadTree ||
           type == PieceType::CarWreck;
}

bool pieceVisibleInTier(const BuildingPiece& piece, BuildingLodTier tier) {
    // Light fixture glows stay visible across every piece-list tier (the
    // one-box silhouette path draws them too), so buildings carry their lit
    // lamps to the fog line — 4x the old Near-tier cutoff at which the
    // detail-piece culling used to hide them.
    if (piece.type == PieceType::LightFixture) return true;
    switch (tier) {
        case BuildingLodTier::Near:
            return true;
        case BuildingLodTier::Mid:
            return !isDetailPiece(piece.type);
        case BuildingLodTier::Far:
            return !isFarDetailPiece(piece.type);
        case BuildingLodTier::Silhouette:
            return false;
    }
    return true;
}

void Building::markPieceLost(const BuildingPiece& piece) {
    if (cacheDirtyFlag_ != nullptr) *cacheDirtyFlag_ = true;
    // Lights, ground rubble and street props do not change the facade
    // silhouette. Every other loss means real damage: drop the one-box fast
    // path and remember it so the fallback renders full detail with the
    // missing piece visible.
    switch (piece.type) {
        case PieceType::LightFixture:
        case PieceType::Rubble:
        case PieceType::Footpath:
        case PieceType::RoadMarking:
        case PieceType::Crater:
        case PieceType::Rock:
        case PieceType::DeadTree:
        case PieceType::CarWreck:
        case PieceType::Container:
        case PieceType::Barrier:
            return;
        default:
            break;
    }
    silhouetteValid = false;
    runtimeDamage = true;
}

int Building::draw(const LightingSystem* lighting, const geom::Frustum* frustum,
                   const Vector3* cameraPos, bool allowStaticCache) const {
    const bool lod = cameraPos != nullptr;

    // Whole-building view cull + tier from the (precomputed) bounds center.
    const Vector3 boundsCenter = Vector3Scale(Vector3Add(boundsMin, boundsMax), 0.5f);
    const Vector3 boundsHalf = Vector3Scale(Vector3Subtract(boundsMax, boundsMin), 0.5f);
    if (frustum != nullptr &&
        !frustum->intersectsSphere(boundsCenter, Vector3Length(boundsHalf))) {
        return 0;
    }

    const auto emitFixtureGlows = [&](bool mountsBaked = false) -> int {
        return drawFixtureGlows(lighting, frustum, cameraPos, mountsBaked);
    };

    // Fog cull: past the fog end the building's geometry is fully fogged into
    // the sky, so skip the piece list entirely. The fixture glows punch
    // through: the emissive shader path fades 4x slower than lit geometry, so
    // the surviving orbs draw (and read as points of light) far beyond the
    // fog line.
    const bool shadowPass = (lighting != nullptr && lighting->isShadowPass());
    const float cullRange = (lighting != nullptr) ? lighting->activeCullRange(0.0f)
                                                  : LightingSystem::kFogEnd;
    if (cameraPos != nullptr &&
        Vector3Distance(*cameraPos, boundsCenter) - Vector3Length(boundsHalf) > cullRange) {
        return shadowPass ? 0 : emitFixtureGlows();
    }
    // Measure horizontal distance to the nearest point on the building's XZ
    // footprint (ignoring vertical Y boom shifts when looking up/down a tall
    // building!) so standing close to a tall building and pitching the camera
    // up and down NEVER flips LOD tiers!
    float surfaceDist = 0.0f;
    if (lod) {
        const float cx = std::clamp(cameraPos->x, boundsMin.x, boundsMax.x);
        const float cz = std::clamp(cameraPos->z, boundsMin.z, boundsMax.z);
        const float dx = cameraPos->x - cx;
        const float dz = cameraPos->z - cz;
        surfaceDist = std::sqrt(dx * dx + dz * dz);
    }
    BuildingLodTier tier =
        lod ? buildingLodTier(surfaceDist) : BuildingLodTier::Near;

      // Two-tier textured Mid-LOD shell for intact buildings in the 155-305u
      // mid-far ring (when GPU lighting is active), with 15u hysteresis so
      // camera pitch / slight movement never flips detail back and forth.
      if (!shadowPass && lighting != nullptr && cameraPos != nullptr && allowStaticCache &&
          canUseMidLod()) {
          if (!midLodActive_ && surfaceDist >= kBuildingMidLodDistance + 5.0f) {
              midLodActive_ = true;
          } else if (midLodActive_ && surfaceDist <= kBuildingMidLodDistance - 10.0f) {
              midLodActive_ = false;
          }
          if (midLodActive_) {
              if (midLodCache == nullptr) bakeMidLodCache();
              if (midLodCache != nullptr) {
                  if (cacheDirtyFlag_ != nullptr) *cacheDirtyFlag_ = false;
                  for (int si = 0; si < kSurfaceKindCount; ++si) {
                      lighting->queueStaticCubeMesh(midLodCache->meshes[si],
                                                    static_cast<SurfaceKind>(si));
                  }
                  return 4 + emitFixtureGlows(/*mountsBaked=*/true);
              }
          }
      } else if (!shadowPass) {
          midLodActive_ = false;
      }

      // Far beyond the fog line: one silhouette box replaces the piece list
      // while the building may use it and is still intact. Damaged buildings
      // fall through to full Near-tier geometry so destroyed frames/walls are
      // visibly missing; pre-decayed layouts only need the cheaper Far tier
      // for their missing structural pieces.
      if (tier == BuildingLodTier::Silhouette) {
          const bool boxUsable = allowSilhouette && silhouetteValid;
          // District-spanning buildings (street props, the highway) set
          // allowSilhouette=false because their bounds are not a valid single
          // box: the forced path must respect that opt-out too.
          const bool boxForced =
              allowSilhouette && cameraPos != nullptr &&
              surfaceDist > kForcedBoxDistance;
          if (boxUsable || boxForced) {
              // Keep any baked renderCache resident in VRAM instead of unloading
              // and re-uploading VAOs whenever the player walks away and back.
              const Vector3 size = Vector3Scale(boundsHalf, 2.0f);
              if (lighting != nullptr) {
                  lighting->drawCube(boundsCenter, size, pieceColor(PieceType::Foundation));
              } else {
                  DrawCube(boundsCenter, size.x, size.y, size.z,
                           pieceColor(PieceType::Foundation));
              }
              // The box replaces the piece geometry, not the lights: surviving
              // fixtures keep their glow orbs so distant buildings read as
              // occupied out to the emissive visibility range.
              return 1 + emitFixtureGlows();
          }
          tier = runtimeDamage ? BuildingLodTier::Near : BuildingLodTier::Far;
      }

      // --- Static render cache ------------------------------------------------
      // Intact buildings draw from merged per-surface meshes (one DrawMesh per
      // non-empty surface) instead of emitting hundreds of batched cubes. Any
      // piece death, collapse or heavy scorch drops the cache and the exact
      // per-piece path below takes over, preserving destructibility. The
      // lighting-free fallback (tests) never engages the cache. Baking is
      // distance-gated with hysteresis so far buildings neither churn re-bakes
      // nor hold GPU buffers forever.
      if (lighting != nullptr && allowStaticCache && !pieces.empty()) {
          // Measure distance to the nearest point on the building's AABB so
          // wide structures (street-prop districts, oval highway) bake cleanly
          // instead of failing the center-distance check and falling back to
          // thousands of per-frame immediate cubes!
          float cacheDistance = 0.0f;
          if (cameraPos != nullptr) {
              const Vector3 clamped{
                  std::clamp(cameraPos->x, boundsMin.x, boundsMax.x),
                  std::clamp(cameraPos->y, boundsMin.y, boundsMax.y),
                  std::clamp(cameraPos->z, boundsMin.z, boundsMax.z),
              };
              cacheDistance = Vector3Distance(*cameraPos, clamped);
          }
          const double now = GetTime();
          if (!shadowPass && renderCache != nullptr && renderCacheStale()) {
              int aliveNow = 0;
              for (const auto& piece : pieces) {
                  if (piece && piece->health > 0.0f) ++aliveNow;
              }
              const bool structuralChange =
                  (aliveNow != renderCacheAliveCount_) || !renderCacheBakeable();
              if (structuralChange) {
                  // Piece died or started collapsing: drop cache immediately so
                  // gaps and falling pieces render live on this exact frame.
                  renderCache.reset();
                  lastCacheDirtyTime_ = now;
              } else if (cacheDistance < kCacheBakeDistance &&
                         g_cacheBakesThisFrame < kMaxCacheBakesPerFrame &&
                         (now - lastCacheDirtyTime_ >= kCacheRebakeCooldown) &&
                         tryConsumeFrameMeshBakeBudget(/*criticalDestruction=*/false)) {
                  // Scorch-only update: keep the existing VAO live until
                  // cooldown + shared frame budget allow a seamless swap.
                  bakeRenderCache();
                  ++g_cacheBakesThisFrame;
              }
          }
          if (!shadowPass && renderCache == nullptr && cacheDistance < kCacheBakeDistance &&
              g_cacheBakesThisFrame < kMaxCacheBakesPerFrame &&
              (now - lastCacheDirtyTime_ >= kCacheRebakeCooldown) &&
              renderCacheBakeable() &&
              tryConsumeFrameMeshBakeBudget(/*criticalDestruction=*/true)) {
              bakeRenderCache();
              ++g_cacheBakesThisFrame;
          }
          if (renderCache != nullptr) {
              for (int si = 0; si < kSurfaceKindCount; ++si) {
                  lighting->queueStaticCubeMesh(renderCache->meshes[si],
                                                static_cast<SurfaceKind>(si));
              }
              // Flickering light fixtures stay dynamic (mounts already baked
              // into the static metal mesh); only their glow orbs draw live.
              return renderCachePieceCount_ + emitFixtureGlows(/*mountsBaked=*/true);
          }
      }

      int drawn = 0;
      for (const auto& piece : pieces) {
          if (piece->health <= 0.0f) continue;  // dead pieces leave a visible gap
          // Fixture glows draw through drawFixtureGlows (all tiers, plus the
          // mount mesh near the camera); the lighting-free fallback keeps the
          // plain emissive cube.
          if (piece->type == PieceType::LightFixture && lighting != nullptr) {
              continue;
          }

          // View cull + tier simplification.
          if (frustum != nullptr &&
              !frustum->intersectsSphere(piece->center, Vector3Length(piece->half))) {
              continue;
          }
          if (lod && !pieceVisibleInTier(*piece, tier)) continue;
          ++drawn;

        // Damage tint: lerp toward a red glow with missing health, then scorch.
        const float ratio = std::max(0.0f, piece->health / piece->maxHealth);
        Color tint = ColorLerp(piece->baseColor, Color{178, 45, 45, 255}, 0.35f * (1.0f - ratio));
        tint = Color{static_cast<unsigned char>(tint.r * piece->scorch),
                     static_cast<unsigned char>(tint.g * piece->scorch),
                     static_cast<unsigned char>(tint.b * piece->scorch), tint.a};

        const Vector3 size = Vector3Scale(piece->half, 2.0f);
        const SurfaceKind surface = surfaceForPiece(*piece);

        // Unified framed-window walls & door frames draw as solid wall
        // spandrel/header/jambs + inner metal frame bars so the central square
        // opening stays hollow and no frame ever floats in mid-air.
        FrameBar bars[8];
        const int barCount = isFramePiece(piece->type) ? frameBars(*piece, bars) : 0;
        if (barCount > 0) {
            Color trimTint = ColorLerp(ColorHex(kColFrame), Color{178, 45, 45, 255},
                                       0.35f * (1.0f - ratio));
            trimTint = Color{static_cast<unsigned char>(trimTint.r * piece->scorch),
                             static_cast<unsigned char>(trimTint.g * piece->scorch),
                             static_cast<unsigned char>(trimTint.b * piece->scorch),
                             trimTint.a};
            for (int i = 0; i < barCount; ++i) {
                const Vector3 barCenter = Vector3Add(
                    piece->center,
                    rotatePieceOffset(bars[i].offset, piece->yaw, piece->fallPitch,
                                      piece->fallRoll));
                const Vector3 barSize = Vector3Scale(bars[i].half, 2.0f);
                const SurfaceKind barSurface =
                    bars[i].isTrim ? SurfaceKind::Metal : surface;
                const Color barTint = bars[i].isTrim ? trimTint : tint;
                if (lighting != nullptr) {
                    lighting->drawCube(barCenter, barSize, barTint, piece->yaw, false, 1.0f,
                                       piece->fallPitch, piece->fallRoll, barSurface);
                } else {
                    DrawCube(barCenter, barSize.x, barSize.y, barSize.z, barTint);
                }
            }
        } else if (lighting != nullptr) {
            const Color drawTint = piece->emissiveStrip ? piece->baseColor : tint;
            const SurfaceKind drawSurf =
                piece->emissiveStrip ? SurfaceKind::Default : surface;
            lighting->drawCube(piece->center, size, drawTint, piece->yaw,
                               piece->emissiveStrip, piece->emissiveStrip ? 1.0f : 1.0f,
                               piece->fallPitch, piece->fallRoll, drawSurf, piece->taper);
        } else {
            DrawCube(piece->center, size.x, size.y, size.z, tint);
        }
    }

    // Preserve wall-panel relief & corner architectural decor during the brief
    // per-piece fallback (e.g. active gunfire/collapse before static re-bake)
    // so standing buildings near the player never visibly lose detail.
    if (lighting != nullptr && tier == BuildingLodTier::Near && !visualDecors.empty()) {
        for (const VisualDecor& d : visualDecors) {
            if (d.parentPieceIndex >= 0 &&
                d.parentPieceIndex < static_cast<int>(pieces.size())) {
                const auto& parent = pieces[static_cast<size_t>(d.parentPieceIndex)];
                if (!parent || parent->health <= 0.0f ||
                    parent->state != PieceState::Standing ||
                    parent->pillarCollapsePending ||
                    (d.center.y + d.size.y * 0.5f > parent->center.y + parent->half.y + 0.35f)) {
                    continue;
                }
            }
            if (frustum != nullptr &&
                !frustum->intersectsSphere(d.center, Vector3Length(d.size) * 0.55f)) {
                continue;
            }
            lighting->drawCube(d.center, d.size, d.color, d.yaw, d.emissive, 1.0f,
                               d.pitch, d.roll, d.emissive ? SurfaceKind::Default : d.surface,
                               d.taper);
        }
    }
    return drawn + emitFixtureGlows();
}

float Building::structuralRatio(int floor) const {
    if (floor < 0) return 0.0f;
    float total = 0.0f;
    float destroyed = 0.0f;
    for (const auto& piece : pieces) {
        if (!piece) continue;
        const bool metric =
            piece->type == PieceType::Pillar ||
            (piece->floorIndex == floor &&
             (piece->type == PieceType::WallPanel ||
              piece->type == PieceType::WindowFrame ||
              piece->type == PieceType::WindowGlass));
        if (!metric) continue;
        total += 1.0f;
        if (piece->health <= 0.0f) destroyed += 1.0f;
    }
    return total > 0.0f ? destroyed / total : 0.0f;
}

void Building::prewarmRenderCache() const {
    if (renderCache == nullptr && !pieces.empty() && renderCacheBakeable()) {
        bakeRenderCache();
    }
}

void Building::triggerCollapse(int floor) {
    // Roof furniture sits above the top storey (floorIndex -1 like the
    // foundation, distinguished by height). Pillars are single full-height
    // pieces and never fall.
    invalidateSilhouette();
    if (cacheDirtyFlag_ != nullptr) *cacheDirtyFlag_ = true;
    const float roofBaseY = kFoundationHeight + static_cast<float>(floors) * floorHeight;
    for (auto& piece : pieces) {
        if (!piece || piece->health <= 0.0f) continue;
        if (piece->state != PieceState::Standing) continue;
          if (piece->type == PieceType::Rubble ||
              piece->type == PieceType::Foundation ||
              piece->type == PieceType::FoundationStep ||
              piece->type == PieceType::Footpath ||
              piece->type == PieceType::RoadMarking ||
              piece->type == PieceType::Crater ||
              piece->type == PieceType::Rock ||
              piece->type == PieceType::DeadTree ||
              piece->type == PieceType::CarWreck ||
              piece->type == PieceType::Container ||
              piece->type == PieceType::Barrier) {
              continue;
          }
        const bool highwayPiece =
            piece->type == PieceType::HighwayDeck ||
            piece->type == PieceType::HighwayRamp ||
            piece->type == PieceType::HighwayRail;
        const bool above = piece->floorIndex > floor;
        const bool roof = piece->floorIndex < 0 &&
                          piece->type != PieceType::Pillar &&
                          piece->type != PieceType::Foundation &&
                          piece->type != PieceType::FoundationStep &&
                          piece->center.y >= roofBaseY;
        if (!above && !roof && !highwayPiece) continue;

        piece->state = PieceState::Falling;
        piece->fallDelay = rand01() * kCollapseStagger;
        piece->velocity = Vector3{randRange(kCollapseDrift), 0.0f, randRange(kCollapseDrift)};
        piece->spin = Vector3{randRange(kCollapseSpinRate), 0.0f, randRange(kCollapseSpinRate)};
    }
}

void Building::schedulePillarCollapse(int floor, float delaySec) {
    // Target floor elevation the building collapsed down to:
    //   floor == 0 -> foundation / ground level (kFoundationHeight)
    //   floor >  0 -> top of surviving lower structure (kFoundationHeight + floor * floorHeight)
    const float targetTopY =
        kFoundationHeight + static_cast<float>(std::max(0, floor)) * floorHeight;
    bool anyScheduled = false;
    for (auto& piece : pieces) {
        if (!piece || piece->health <= 0.0f) continue;
        if (piece->state != PieceState::Standing) continue;
        const bool isPillar = (piece->type == PieceType::Pillar);
        const bool isFullHeightCornerFin =
            (piece->type == PieceType::Cladding && piece->floorIndex < 0 &&
             (piece->center.y - piece->half.y) <= kFoundationHeight + 0.5f);
        if (!isPillar && !isFullHeightCornerFin) continue;

        const float currentTopY = piece->center.y + piece->half.y;
        if (currentTopY <= targetTopY + 0.15f) continue;

        if (!piece->pillarCollapsePending) {
            piece->pillarCollapsePending = true;
            piece->pillarCollapseDelay = std::max(0.0f, delaySec);
            piece->pillarTargetTopY = targetTopY;
            piece->pillarCollapseVel = 0.0f;
        } else {
            piece->pillarTargetTopY = std::min(piece->pillarTargetTopY, targetTopY);
        }
        anyScheduled = true;
    }
    if (anyScheduled && cacheDirtyFlag_ != nullptr) {
        *cacheDirtyFlag_ = true;
    }
}

namespace {
// When true on a worker thread, addBuildingPiece skips DamageSystem::registerEntity
// so buildings can be built in parallel and registered in one main-thread pass.
thread_local bool gDeferDamageRegister = false;
}  // namespace

// --- Helper: add a piece to the building --------------------------------------

BuildingPiece* addBuildingPiece(Building& building, DamageSystem& damageSystem,
                                PieceType type, int floor, const Vector3& center,
                                const Vector3& size, float yaw, const Color& baseColor) {
    if (!building.cacheDirtyFlag_) {
        building.cacheDirtyFlag_ = std::make_unique<bool>(false);
    }
    auto piece = std::make_unique<BuildingPiece>();
    piece->type = type;
    piece->floorIndex = floor;
    piece->center = center;
    piece->half = Vector3{size.x * 0.5f, size.y * 0.5f, size.z * 0.5f};
    piece->yaw = yaw;
    piece->health = healthByType(type);
    piece->maxHealth = piece->health;
    piece->baseColor = baseColor;
    piece->scorch = 1.0f;
    piece->affectsElevatedNavigation =
        (type == PieceType::HighwayDeck ||
         type == PieceType::HighwayRamp ||
         type == PieceType::HighwayRail);
    piece->ownerCacheDirty = building.cacheDirtyFlag_.get();
    if (!gDeferDamageRegister) {
        damageSystem.registerEntity(*piece);
    }
    BuildingPiece* raw = piece.get();
    building.pieces.push_back(std::move(piece));
    if (type == PieceType::LightFixture) {
        building.lightFixtures.push_back(raw);
    }
    return raw;
}

static BuildingPiece* addPiece(Building& building, DamageSystem& damageSystem,
                               PieceType type, int floor, const Vector3& center,
                               const Vector3& size, float yaw, const Color& baseColor,
                               uint32_t seed) {
    return addBuildingPiece(building, damageSystem, type, floor, center, size, yaw,
                            weatherColor(baseColor, seed));
}

// --- Rubble helpers -------------------------------------------------------------

/** One tumbled chunk of rubble (tilted block or broken slab). */
BuildingPiece* addRubbleChunk(Building& building, DamageSystem& damageSystem,
                              uint32_t seed, const Vector3& center, const Vector3& size,
                              float yaw, float pitch, float roll, int floorIndex) {
    const Color color =
        weatherColor(rubbleColorFromSeed(seed), seed ^ 0x3C3Cu, 0.8f);
    BuildingPiece* piece = addBuildingPiece(building, damageSystem, PieceType::Rubble,
                                            floorIndex, center, size, yaw, color);
      piece->fallPitch = pitch;
      piece->fallRoll = roll;
      piece->scorch = 0.62f + 0.38f * rand01FromSeed(seed ^ 0x4D4Du);
      piece->baseScorch = piece->scorch;
      return piece;
}

/**
 * Deterministic mound of rubble: tall near the middle, thinning out to a
 * skirt of smaller blocks at the rim. `baseY` is the surface it rests on.
 */
void addRubbleMound(Building& building, DamageSystem& damageSystem, uint32_t seed,
                    const Vector3& baseCenter, float baseY, float radiusX,
                    float radiusZ, float height, int count, int floorIndex) {
    for (int i = 0; i < count; ++i) {
        const uint32_t s =
            hash32(seed ^ (static_cast<uint32_t>(i) * 0x9e3779b1u + 0x7f4a7c15u));
        const float radial = std::sqrt(rand01FromSeed(s ^ 0x1111u));
        const float angle = randFromSeed(s ^ 0x2222u, 0.0f, 2.0f * PI);
        const float px = baseCenter.x + std::cos(angle) * radial * radiusX;
        const float pz = baseCenter.z + std::sin(angle) * radial * radiusZ;

        const bool slab = rand01FromSeed(s ^ 0x3333u) < 0.24f;
        const float scale =
            randFromSeed(s ^ 0x4444u, 0.55f, 1.35f) * (1.0f - 0.25f * radial);
        Vector3 size;
        if (slab) {
            size = Vector3{scale * randFromSeed(s ^ 0x5555u, 1.3f, 2.1f),
                           scale * randFromSeed(s ^ 0x6666u, 0.28f, 0.42f),
                           scale * randFromSeed(s ^ 0x7777u, 0.7f, 1.15f)};
        } else {
            size = Vector3{scale * randFromSeed(s ^ 0x5555u, 0.65f, 1.15f),
                           scale * randFromSeed(s ^ 0x6666u, 0.5f, 0.95f),
                           scale * randFromSeed(s ^ 0x7777u, 0.65f, 1.15f)};
        }
        size.x = std::clamp(size.x, 0.24f, 2.2f);
        size.y = std::clamp(size.y, 0.16f, 1.4f);
        size.z = std::clamp(size.z, 0.24f, 2.2f);

        const float profile = 1.0f - radial * radial;
        const float pileTop =
            height * profile * randFromSeed(s ^ 0x8888u, 0.55f, 1.0f);
        const float y = std::max(baseY + size.y * 0.40f,
                                 baseY + pileTop + size.y * 0.35f);

        const float yaw = randFromSeed(s ^ 0x9999u, 0.0f, 2.0f * PI);
        const float tilt = (slab ? 0.45f : 0.30f) * (0.4f + radial * 0.6f);
        const float pitch = randFromSeed(s ^ 0xAAAau, -tilt, tilt);
        const float roll = randFromSeed(s ^ 0xBBBBu, -tilt, tilt);
        addRubbleChunk(building, damageSystem, s, Vector3{px, y, pz}, size, yaw, pitch,
                       roll, floorIndex);
    }
}

// --- Footprint helpers ----------------------------------------------------------

namespace {
struct FootEdge {
    Vector2 a{};
    Vector2 b{};
    Vector2 mid{};
    Vector2 tangent{};
    Vector2 outward{};
    float len = 0.0f;
    float yaw = 0.0f;
    float distOrigin = 0.0f;
};

std::vector<FootEdge> buildEdges(const std::vector<Vector2>& poly) {
    std::vector<FootEdge> edges;
    const size_t n = poly.size();
    edges.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        const Vector2 a = poly[i];
        const Vector2 b = poly[(i + 1) % n];
        FootEdge e;
        e.a = a;
        e.b = b;
        e.mid = Vector2{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f};
        const float dx = b.x - a.x;
        const float dz = b.y - a.y;
        e.len = std::sqrt(dx * dx + dz * dz);
        if (e.len < 1e-4f) continue;
        e.tangent = Vector2{dx / e.len, dz / e.len};
        // CCW polygon (x right, z up): outward normal is (tz, -tx).
        e.outward = Vector2{e.tangent.y, -e.tangent.x};
        // Local +X maps to the edge tangent; local +Z maps inward.
        e.yaw = std::atan2(-e.tangent.y, e.tangent.x);
        e.distOrigin = -(a.x * e.outward.x + a.y * e.outward.y);
        edges.push_back(e);
    }
    return edges;
}

bool pointInPolygon(const std::vector<Vector2>& poly, float x, float z) {
    bool inside = false;
    const size_t n = poly.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const Vector2& pi = poly[i];
        const Vector2& pj = poly[j];
        if (((pi.y > z) != (pj.y > z)) &&
            (x < (pj.x - pi.x) * (z - pi.y) / (pj.y - pi.y) + pi.x)) {
            inside = !inside;
        }
    }
    return inside;
}

Vector3 localWorldPoint(const Vector3& origin, float yaw, float lx, float lz, float y) {
    const Vector3 world = buildingLocalToWorld(Vector3{lx, 0.0f, lz}, yaw);
    return Vector3{origin.x + world.x, y, origin.z + world.z};
}
}  // namespace

std::vector<Vector2> buildingFootprintLocal(BuildingShape shape, int variant) {
    switch (shape) {
        case BuildingShape::Octagon: {
            constexpr float h = 7.0f;
            constexpr float c = 2.9f;
            return {{-c, -h}, {c, -h}, {h, -c}, {h, c},
                    {c, h},   {-c, h}, {-h, c}, {-h, -c}};
        }
        case BuildingShape::HalfSquareHalfOctagon:
            // Left half square, right half octagonal (chamfered corners).
            return {{-8.0f, -6.0f}, {3.5f, -6.0f}, {8.0f, -1.5f},
                    {8.0f, 1.5f},   {3.5f, 6.0f},  {-8.0f, 6.0f}};
        case BuildingShape::Quadrilateral: {
            switch (((variant % 4) + 4) % 4) {
                case 0:  // trapezoid
                    return {{-8.0f, -6.0f}, {8.0f, -6.0f}, {5.0f, 6.0f}, {-5.0f, 6.0f}};
                case 1:  // parallelogram
                    return {{-7.5f, -5.5f}, {5.5f, -5.5f}, {8.0f, 5.5f}, {-5.0f, 5.5f}};
                case 2:  // irregular convex quad
                    return {{-7.5f, -6.0f}, {8.0f, -4.5f}, {5.5f, 6.5f}, {-6.5f, 5.0f}};
                default: // skewed quad
                    return {{-8.0f, -6.0f}, {7.0f, -5.0f}, {8.0f, 5.0f}, {-4.0f, 6.5f}};
            }
        }
        case BuildingShape::Square:
        default:
            return {{-6.0f, -6.0f}, {6.0f, -6.0f}, {6.0f, 6.0f}, {-6.0f, 6.0f}};
    }
}

std::vector<Vector2> transformFootprint(const std::vector<Vector2>& local,
                                        const Vector3& origin, float yaw) {
    std::vector<Vector2> world;
    world.reserve(local.size());
    for (const Vector2& p : local) {
        const Vector3 w = buildingLocalToWorld(Vector3{p.x, 0.0f, p.y}, yaw);
        world.push_back(Vector2{origin.x + w.x, origin.z + w.z});
    }
    return world;
}

Vector3 buildingLocalToWorld(const Vector3& local, float yaw) {
    const float c = std::cos(yaw);
    const float s = std::sin(yaw);
    return Vector3{local.x * c + local.z * s, local.y, -local.x * s + local.z * c};
}

/** Several mounds of fallen debris banked against the footprint edges. */
void addBaseDebris(Building& building, DamageSystem& damageSystem, uint32_t seed,
                   const std::vector<FootEdge>& edges, const Vector3& origin, float yaw,
                   int pileCount, float heightScale, int extraChunks) {
    if (edges.empty()) return;
    for (int i = 0; i < pileCount; ++i) {
        const uint32_t s =
            hash32(seed ^ (static_cast<uint32_t>(i) * 131u + 17u));
        const int side = std::clamp(randIntFromSeed(s ^ 0x11u, 0,
                                                    static_cast<int>(edges.size()) - 1),
                                    0, static_cast<int>(edges.size()) - 1);
        const FootEdge& e = edges[static_cast<size_t>(side)];
        const float alongOffset = randFromSeed(s ^ 0x22u, -e.len * 0.3f, e.len * 0.3f);
        const float outward = randFromSeed(s ^ 0x33u, 1.25f, 1.9f);
        const float lx = e.mid.x + e.tangent.x * alongOffset + e.outward.x * outward;
        const float lz = e.mid.y + e.tangent.y * alongOffset + e.outward.y * outward;
        const Vector3 center = localWorldPoint(origin, yaw, lx, lz, 0.0f);
        const float radius = randFromSeed(s ^ 0x44u, 1.25f, 1.75f);
        const float radiusZ = radius * randFromSeed(s ^ 0x55u, 0.8f, 1.25f);
        const float height = randFromSeed(s ^ 0x66u, 0.45f, 0.95f) * heightScale;
        const int count = 10 + extraChunks + randIntFromSeed(s ^ 0x77u, 0, 4);
        addRubbleMound(building, damageSystem, s ^ 0x8800u, center, 0.0f, radius,
                       radiusZ, height, count, 0);
    }
}

// --- createBuilding -------------------------------------------------------------

Building createBuilding(const BuildingSpec& spec, DamageSystem& damageSystem) {
    Building building;
    building.origin = spec.position;
    building.yaw = spec.yaw;
    building.shape = spec.shape;
    building.decay = spec.decay;
    building.pieces.reserve(spec.isLandmark ? 512u : 180u);
    building.visualDecors.reserve(spec.isLandmark ? 256u : 128u);
    // Pre-decayed layouts intentionally omit facade/floor pieces; drop the
    // single-box silhouette so those gaps stay visible at long range too.
    building.silhouetteValid = spec.decay == BuildingDecay::None;

    // Deterministic RNG for this building.
    const uint32_t buildingSeed =
        spec.seed ? static_cast<uint32_t>(spec.seed)
                  : hash32(static_cast<uint32_t>(spec.position.x * 1000 +
                                                spec.position.z * 1000 + 12345));

    const float scaleX = spec.footprintScaleX > 0.1f ? spec.footprintScaleX : 1.0f;
    const float scaleZ = spec.footprintScaleZ > 0.1f ? spec.footprintScaleZ : 1.0f;
    const float floorH = spec.floorHeight > 0.1f ? spec.floorHeight : kFloorHeight;
    const float foundH = spec.isLandmark ? kFoundationHeight * 1.6f : kFoundationHeight;
    const float pillarW = spec.isLandmark ? kPillarSize * 2.2f : kPillarSize;
    const bool isLeaning = std::fabs(spec.leanRoll) > 0.01f;
    building.floorHeight = floorH;
    if (spec.isLandmark || isLeaning) {
        building.allowSilhouette = false;
        building.silhouetteValid = false;
    }

    std::vector<Vector2> poly = buildingFootprintLocal(spec.shape, spec.variant);
    if (scaleX != 1.0f || scaleZ != 1.0f) {
        for (Vector2& p : poly) {
            p.x *= scaleX;
            p.y *= scaleZ;
        }
    }
    const std::vector<FootEdge> edges = buildEdges(poly);
    const int edgeCount = static_cast<int>(edges.size());
    building.footprint = transformFootprint(poly, spec.position, spec.yaw);

    float minLX = 1e9f, maxLX = -1e9f, minLZ = 1e9f, maxLZ = -1e9f;
    for (const Vector2& p : poly) {
        minLX = std::min(minLX, p.x);
        maxLX = std::max(maxLX, p.x);
        minLZ = std::min(minLZ, p.y);
        maxLZ = std::max(maxLZ, p.y);
    }
    const float bboxHalfX = (maxLX - minLX) * 0.5f;
    const float bboxHalfZ = (maxLZ - minLZ) * 0.5f;

    // Variable height: 4-12 floors, or a forced low-rise/landmark height.
    const int plannedFloors = spec.floorsOverride > 0
                                  ? spec.floorsOverride
                                  : randIntFromSeed(buildingSeed, 4, 12);
    int keptFloors = plannedFloors;
    switch (spec.decay) {
        case BuildingDecay::TopFloorLost: keptFloors = plannedFloors - 1; break;
        case BuildingDecay::TopHalfLost:
            keptFloors = plannedFloors - plannedFloors / 2;
            break;
        case BuildingDecay::TotalRuin: keptFloors = 0; break;
        default: break;
    }
    keptFloors = std::clamp(keptFloors, 0, plannedFloors);
    const int floors = keptFloors;
    building.plannedFloors = plannedFloors;
    building.floors = floors;
    building.collapsedFloors.assign(static_cast<size_t>(floors), 0);

    const bool decayed = spec.decay != BuildingDecay::None;
    // A roof survives only when every planned storey is still standing.
    const bool roofSurvives = floors > 0 && floors == plannedFloors;

    // Resolve architectural style: city buildings get a rich mix of Classic
    // concrete/brick, Hybrid futuristic-retrofitted, and full Futuristic
    // titanium-alloy arcologies (intact unit-test baselines stay Classic).
    BuildingStyle style = spec.style;
    if (style == BuildingStyle::Auto) {
        if (spec.isLandmark) {
            style = BuildingStyle::Hybrid;
        } else if (spec.decay == BuildingDecay::None) {
            style = BuildingStyle::Classic;
        } else {
            const float styleRoll = rand01FromSeed(buildingSeed ^ 0x5A3Cu);
            if (styleRoll < 0.34f) style = BuildingStyle::Futuristic;
            else if (styleRoll < 0.68f) style = BuildingStyle::Hybrid;
            else style = BuildingStyle::Classic;
        }
    }
    building.style = style;
    const bool isFuturistic = style == BuildingStyle::Futuristic;
    const bool isHybrid = style == BuildingStyle::Hybrid;
    const bool hasFuturisticPieces = isFuturistic || isHybrid;

    // Pick vibrant primary & secondary futuristic neon glow colors from an
    // 8-color cyber-architectural spectrum so building strips have rich variety!
    static constexpr unsigned int kFutNeonPalette[8] = {
        0x38e8ffu,  // electric cyan
        0xff38b8u,  // hot neon magenta
        0xffa432u,  // solar amber gold
        0x2ef2a4u,  // emerald mint teal
        0xa658ffu,  // royal ultraviolet
        0xff4858u,  // crimson laser coral
        0x4c9effu,  // electric ice blue
        0xb8ff3cu,  // cyber lime
    };
    const uint32_t neonPick = hash32(buildingSeed ^ 0x9E37u) % 8u;
    const uint32_t neonAltPick = (neonPick + 1u + (hash32(buildingSeed ^ 0x51C3u) % 6u)) % 8u;
    const Color futNeonColor = ColorHex(kFutNeonPalette[neonPick]);
    const Color futNeonSecondary = ColorHex(kFutNeonPalette[neonAltPick]);

    // Per-building material & architectural style variety: rich weathered urban
    // stone/terracotta/slate palettes (replacing uniform blank grey walls) plus
    // brick masonry and futuristic brushed titanium-alloy arcologies.
    const bool brickFacade =
        !spec.isLandmark && !isFuturistic && randBoolFromSeed(buildingSeed ^ 0x77u, 0.44f);
    const SurfaceKind wallSurface =
        isFuturistic ? SurfaceKind::Metal
                     : (brickFacade ? SurfaceKind::Brick : SurfaceKind::Concrete);
    static constexpr unsigned int kConcretePalette[5] = {
        0xc8bca8u,  // warm weathered limestone concrete
        0xbcb4a8u,  // dusty sandstone precast
        0x9caab6u,  // cool industrial slate-blue precast
        0xb0b6a6u,  // weathered sage-olive brutalist concrete
        0xc6b0a0u,  // warm terracotta-washed concrete
    };
    static constexpr unsigned int kBrickPalette[3] = {
        0xc99f8au,  // terracotta masonry brick
        0xb88a78u,  // burnt umber industrial brick
        0xcab39au,  // ochre sandstone masonry
    };
    static constexpr unsigned int kFutPalette[3] = {
        0x728498u,  // brushed titanium-slate alloy
        0x4c5b6eu,  // deep gunmetal composite
        0x92a2b2u,  // satin ceramic-titanium plating
    };
    const Color wallBaseColor =
        isFuturistic
            ? ColorHex(kFutPalette[hash32(buildingSeed ^ 0x78u) % 3u])
            : (brickFacade
                   ? ColorHex(kBrickPalette[hash32(buildingSeed ^ 0x79u) % 3u])
                   : ColorHex(kConcretePalette[hash32(buildingSeed ^ 0x7Au) % 5u]));
    const Color wallTrimColor =
        isFuturistic
            ? ColorHex(0x5e7084u)
            : (brickFacade ? ColorHex(0x8a7c72u)
                           : weatherColor(ColorHex(0x889098u), buildingSeed ^ 0x7Cu, 0.55f));

    // Per-building random choices.
    const bool hasCladding =
        spec.isLandmark || hasFuturisticPieces || randBoolFromSeed(buildingSeed ^ 0x1, 0.72f);
    const bool hasRoofFeatures =
        spec.isLandmark || hasFuturisticPieces || randBoolFromSeed(buildingSeed ^ 0x2, 0.85f);
    const int numLightsPerFloor = randIntFromSeed(buildingSeed ^ 0x4, 1, 2);
    const int roofFeatureCount = spec.isLandmark ? 8 : randIntFromSeed(buildingSeed ^ 0x5, 2, 5);
    const Color claddingBase =
        spec.isLandmark
            ? ColorHex(0x88949e)
            : (hasFuturisticPieces
                   ? ColorHex(kColFutTrim)
                   : (randBoolFromSeed(buildingSeed ^ 0x6, 0.5f)
                          ? ColorHex(kColCladding)
                          : ColorHex(kColCladdingRust)));

    // Edge facade layout: scales naturally from short chamfers (0-1 windows)
    // to standard 12u facades (2 windows) to the 56u landmark (6-8 bays).
    struct EdgeFacade {
        int windows = 0;
        float usable = 0.0f;
        float winW = 0.0f;
        float wallW = 0.0f;
    };
    std::vector<EdgeFacade> facades(static_cast<size_t>(edgeCount));
    for (int s = 0; s < edgeCount; ++s) {
        EdgeFacade f;
        f.usable = std::max(0.0f, edges[static_cast<size_t>(s)].len - pillarW);
        if (spec.isLandmark) {
            f.windows = std::clamp(static_cast<int>(std::floor(f.usable / 7.2f)), 3, 8);
            f.winW = std::min(4.2f, f.usable / (static_cast<float>(f.windows) + 1.45f));
        } else {
            f.windows = f.usable >= 8.0f ? 2 : (f.usable >= 4.6f ? 1 : 0);
            f.winW = f.windows > 0
                         ? std::min(2.8f, f.usable / (static_cast<float>(f.windows) + 1.6f))
                         : 0.0f;
        }
        f.wallW = (f.usable - static_cast<float>(f.windows) * f.winW) /
                  static_cast<float>(f.windows + 1);
        facades[static_cast<size_t>(s)] = f;
    }

    // Pick the door edge among edges wide enough for the entrance.
    std::vector<int> doorCandidates;
    for (int s = 0; s < edgeCount; ++s) {
        if (edges[static_cast<size_t>(s)].len >= 4.5f) doorCandidates.push_back(s);
    }
    if (doorCandidates.empty()) {
        int longest = 0;
        for (int s = 1; s < edgeCount; ++s) {
            if (edges[static_cast<size_t>(s)].len > edges[static_cast<size_t>(longest)].len) {
                longest = s;
            }
        }
        doorCandidates.push_back(longest);
    }
    const int doorSide =
        doorCandidates[static_cast<size_t>(
            randIntFromSeed(buildingSeed ^ 0x3, 0,
                            static_cast<int>(doorCandidates.size()) - 1)) % doorCandidates.size()];

    // Collect wall/roof light fixtures; half of them are wired to flicker.
    std::vector<BuildingPiece*> fixtures;
    const auto registerFixture = [&](BuildingPiece* piece) {
        if (piece != nullptr) fixtures.push_back(piece);
    };

    // Edge anchor helper: local edge frame -> world point.
    const auto edgePoint = [&](const FootEdge& e, float along, float outwardOffset,
                               float y) {
        const float lx = e.mid.x + e.tangent.x * along + e.outward.x * outwardOffset;
        const float lz = e.mid.y + e.tangent.y * along + e.outward.y * outwardOffset;
        return localWorldPoint(spec.position, spec.yaw, lx, lz, y);
    };

    // --- Foundation -----------------------------------------------------------
    if (spec.shape == BuildingShape::Square) {
        const float foundW = bboxHalfX * 2.0f + kFoundationExtra * 2.0f;
        const float foundD = bboxHalfZ * 2.0f + kFoundationExtra * 2.0f;
        addPiece(building, damageSystem,
                 PieceType::Foundation, -1,
                 Vector3{spec.position.x, foundH * 0.5f, spec.position.z},
                 Vector3{foundW, foundH, foundD},
                 spec.yaw, ColorHex(kColFoundation), buildingSeed ^ 0x100);
    } else {
        for (int s = 0; s < edgeCount; ++s) {
            const FootEdge& e = edges[static_cast<size_t>(s)];
            const float apothem = -e.distOrigin;
            const float depth = apothem + kFoundationExtra + 1.0f;
            const float width = e.len + 0.05f;
            const Vector3 center = edgePoint(
                e, 0.0f, kFoundationExtra - depth * 0.5f, foundH * 0.5f);
            addPiece(building, damageSystem,
                     PieceType::Foundation, -1, center,
                     Vector3{width, foundH, depth},
                     spec.yaw + e.yaw, ColorHex(kColFoundation),
                     buildingSeed ^ (0x100u + static_cast<uint32_t>(s) * 7u));
        }
    }

    // Foundation step (stairs) at the door side.
    {
        const FootEdge& e = edges[static_cast<size_t>(doorSide)];
        const float stepW = spec.isLandmark ? 9.0f : 3.0f;
        const Vector3 stepCenter = edgePoint(
            e, 0.0f, kFoundationExtra + kStepDepth * 0.5f,
            foundH + kStepHeight * 0.5f);
        addPiece(building, damageSystem,
                 PieceType::FoundationStep, -1,
                 stepCenter, Vector3{stepW, kStepHeight, kStepDepth},
                 spec.yaw + e.yaw, ColorHex(kColFoundation), buildingSeed ^ 0x101);
    }

    // --- Corner / vertex pillars (+ perimeter & interior piers on large/landmark footprints)
    const int vertexCount = static_cast<int>(poly.size());
    const float roofParapetH = spec.isLandmark ? kRoofEdgeHeight * 2.0f : kRoofEdgeHeight;
    if (roofSurvives) {
        const float pillarHeight = foundH + floors * floorH + roofParapetH;
        const float pillarCenterY = foundH + pillarHeight * 0.5f;
        for (int v = 0; v < vertexCount; ++v) {
            const Vector3 c = localWorldPoint(spec.position, spec.yaw, poly[v].x,
                                              poly[v].y, pillarCenterY);
            BuildingPiece* p = addPiece(
                building, damageSystem,
                PieceType::Pillar, -1, c,
                Vector3{pillarW, pillarHeight, pillarW},
                spec.yaw,
                hasFuturisticPieces ? ColorHex(kColFutDark) : ColorHex(kColPillar),
                buildingSeed ^ (0x200u + static_cast<uint32_t>(v) * 37u));
            if (p != nullptr && hasFuturisticPieces) {
                p->surfaceOverride = SurfaceKind::Metal;
            }
            // Futuristic exterior angled exo-buttress fins clamping corners.
            if (hasFuturisticPieces && !spec.isLandmark) {
                const float rLen = std::max(0.1f, std::hypot(poly[v].x, poly[v].y));
                const float nx = poly[v].x / rLen;
                const float nz = poly[v].y / rLen;
                const float finYaw = spec.yaw + std::atan2(nx, nz);
                const float finH = pillarHeight * (isFuturistic ? 0.94f : 0.65f);
                const Vector3 finPos = localWorldPoint(
                    spec.position, spec.yaw, poly[v].x + nx * 0.42f,
                    poly[v].y + nz * 0.42f, foundH + finH * 0.5f);
                BuildingPiece* exoFin = addPiece(
                    building, damageSystem, PieceType::Cladding, -1, finPos,
                    Vector3{0.34f, finH, 0.68f}, finYaw,
                    ColorHex(kColFutTrim),
                    buildingSeed ^ (0x240u + static_cast<uint32_t>(v) * 19u));
                if (exoFin != nullptr) {
                    exoFin->taper = 0.42f;
                    exoFin->surfaceOverride = SurfaceKind::Metal;
                }
                // Detailed vertical corner luminaire conduit on select primary
                // corners only (~25-35% of corners) with dark armored housing,
                // clamping collars, and segmented recessed glowing cells.
                if ((v == 0 || (vertexCount >= 6 && v == 4)) &&
                    randBoolFromSeed(buildingSeed ^ (0x265u + static_cast<uint32_t>(v)), 0.62f)) {
                    const int finIdx = static_cast<int>(building.pieces.size()) - 1;
                    const Color cellCol = (v == 0) ? futNeonColor : futNeonSecondary;
                    const float conduitH = finH * 0.72f;
                    const float baseY = foundH + finH * 0.14f;
                    // Recessed dark metallic spine housing
                    building.visualDecors.push_back(VisualDecor{
                        finIdx,
                        localWorldPoint(spec.position, spec.yaw, poly[v].x + nx * 0.68f,
                                        poly[v].y + nz * 0.68f, baseY + conduitH * 0.5f),
                        Vector3{0.24f, conduitH + 0.35f, 0.18f}, finYaw, 0.0f, 0.0f,
                        ColorHex(kColFutDark), SurfaceKind::Metal, false,
                        LightingSystem::kFaceAll});
                    // Segmented illuminated cells separated by dark structural clamps
                    const int segCount = std::clamp(static_cast<int>(conduitH / 4.2f), 2, 4);
                    const float segStep = conduitH / static_cast<float>(segCount);
                    for (int s = 0; s < segCount; ++s) {
                        const float segMidY = baseY + (static_cast<float>(s) + 0.5f) * segStep;
                        building.visualDecors.push_back(VisualDecor{
                            finIdx,
                            localWorldPoint(spec.position, spec.yaw, poly[v].x + nx * 0.77f,
                                            poly[v].y + nz * 0.77f, segMidY),
                            Vector3{0.10f, segStep * 0.52f, 0.09f}, finYaw, 0.0f, 0.0f,
                            cellCol, SurfaceKind::Default, true, LightingSystem::kFaceAll});
                        // Clamping collar between segments
                        building.visualDecors.push_back(VisualDecor{
                            finIdx,
                            localWorldPoint(spec.position, spec.yaw, poly[v].x + nx * 0.72f,
                                            poly[v].y + nz * 0.72f, baseY + static_cast<float>(s) * segStep),
                            Vector3{0.34f, 0.24f, 0.28f}, finYaw, 0.0f, 0.0f,
                            ColorHex(kColFutTrim), SurfaceKind::FacadeTrim, false,
                            LightingSystem::kFaceAll});
                    }
                }
            }
        }
        // Monumental exterior buttress piers + interior support grid for the
        // central 10-story landmark tower.
        if (spec.isLandmark) {
            for (int s = 0; s < edgeCount; ++s) {
                const FootEdge& e = edges[static_cast<size_t>(s)];
                const int bays = std::max(2, static_cast<int>(std::round(e.len / 12.0f)));
                for (int b = 1; b < bays; ++b) {
                    const float frac = static_cast<float>(b) / static_cast<float>(bays);
                    const float along = (frac - 0.5f) * e.len;
                    const Vector3 pc = edgePoint(e, along, 0.35f, pillarCenterY);
                    BuildingPiece* fin = addPiece(
                        building, damageSystem, PieceType::Pillar, -1, pc,
                        Vector3{pillarW * 0.85f, pillarHeight, pillarW * 1.15f},
                        spec.yaw + e.yaw, ColorHex(0x8a929a),
                        buildingSeed ^ (0x250u + static_cast<uint32_t>(s * 17 + b)));
                    if (fin != nullptr) fin->taper = 0.88f;
                }
            }
            // Interior column grid supporting the wide double-height floor bays.
            for (const float ix : {-bboxHalfX * 0.45f, 0.0f, bboxHalfX * 0.45f}) {
                for (const float iz : {-bboxHalfZ * 0.42f, bboxHalfZ * 0.42f}) {
                    const Vector3 c = localWorldPoint(spec.position, spec.yaw, ix, iz,
                                                      pillarCenterY - roofParapetH * 0.5f);
                    addPiece(building, damageSystem, PieceType::Pillar, -1, c,
                             Vector3{pillarW * 0.85f, pillarHeight - roofParapetH,
                                     pillarW * 0.85f},
                             spec.yaw, ColorHex(kColPillar),
                             buildingSeed ^ 0x2A0u);
                }
            }
        }
    } else if (isLeaning && floors > 0) {
        // Segmented pillars for catastrophically leaning towers: upright base
        // columns up to the fracture hinge + per-floor columns above so every
        // upper structural segment rotates cleanly across the highway!
        const int hingeFloor = std::clamp(spec.leanHingeFloor, 1, std::max(1, floors - 2));
        const float pivotY = foundH + static_cast<float>(hingeFloor) * floorH;
        const float lowerH = std::max(0.5f, pivotY - foundH);
        const Color pCol = hasFuturisticPieces ? ColorHex(kColFutDark) : ColorHex(kColPillar);
        for (int v = 0; v < vertexCount; ++v) {
            const uint32_t cornerSeed =
                buildingSeed ^ (0x200u + static_cast<uint32_t>(v) * 37u);
            BuildingPiece* baseP = addPiece(
                building, damageSystem, PieceType::Pillar, -1,
                localWorldPoint(spec.position, spec.yaw, poly[v].x, poly[v].y,
                                foundH + lowerH * 0.5f),
                Vector3{pillarW, lowerH, pillarW}, spec.yaw, pCol, cornerSeed);
            if (baseP != nullptr && hasFuturisticPieces) {
                baseP->surfaceOverride = SurfaceKind::Metal;
            }
            for (int f = hingeFloor; f < floors; ++f) {
                const float extraTop =
                    (f == floors - 1) ? randFromSeed(cornerSeed ^ 0x71u, 0.5f, 2.2f) : 0.0f;
                const float segH = floorH + extraTop;
                const float segY = foundH + static_cast<float>(f) * floorH + segH * 0.5f;
                BuildingPiece* upP = addPiece(
                    building, damageSystem, PieceType::Pillar, f,
                    localWorldPoint(spec.position, spec.yaw, poly[v].x, poly[v].y, segY),
                    Vector3{pillarW, segH, pillarW}, spec.yaw, pCol,
                    cornerSeed ^ static_cast<uint32_t>(f * 131u));
                if (upP != nullptr && hasFuturisticPieces) {
                    upP->surfaceOverride = SurfaceKind::Metal;
                }
            }
        }
    } else {
        const float roofTopY = foundH + floors * floorH + kFloorThickness;
        for (int v = 0; v < vertexCount; ++v) {
            const uint32_t cornerSeed =
                buildingSeed ^ (0x200u + static_cast<uint32_t>(v) * 37u);
            const float topY =
                floors > 0
                    ? roofTopY + randFromSeed(cornerSeed ^ 0x71u, 0.0f,
                                              hasFuturisticPieces ? 2.4f : 1.15f)
                    : foundH + randFromSeed(cornerSeed ^ 0x71u, 0.45f, 1.75f);
            const float pillarHeight = std::max(0.2f, topY - foundH);
            const Vector3 c = localWorldPoint(spec.position, spec.yaw, poly[v].x,
                                              poly[v].y, foundH + pillarHeight * 0.5f);
            BuildingPiece* p = addPiece(
                building, damageSystem,
                PieceType::Pillar, -1, c,
                Vector3{pillarW, pillarHeight, pillarW},
                spec.yaw,
                hasFuturisticPieces ? ColorHex(kColFutDark) : ColorHex(kColPillar),
                cornerSeed);
            if (p != nullptr && hasFuturisticPieces) {
                p->surfaceOverride = SurfaceKind::Metal;
            }
            // Sheared/broken futuristic exo-buttress fin along surviving corners.
            if (hasFuturisticPieces && floors > 0) {
                const float rLen = std::max(0.1f, std::hypot(poly[v].x, poly[v].y));
                const float nx = poly[v].x / rLen;
                const float nz = poly[v].y / rLen;
                const float finYaw = spec.yaw + std::atan2(nx, nz);
                const float finH = std::max(1.2f, pillarHeight * randFromSeed(cornerSeed ^ 0x75u, 0.72f, 1.05f));
                const Vector3 finPos = localWorldPoint(
                    spec.position, spec.yaw, poly[v].x + nx * 0.42f,
                    poly[v].y + nz * 0.42f, foundH + finH * 0.5f);
                BuildingPiece* exoFin = addPiece(
                    building, damageSystem, PieceType::Cladding, -1, finPos,
                    Vector3{0.34f, finH, 0.68f}, finYaw,
                    ColorHex(kColFutTrim), cornerSeed ^ 0x240u);
                if (exoFin != nullptr) {
                    exoFin->taper = 0.42f;
                    exoFin->surfaceOverride = SurfaceKind::Metal;
                }
                // Damaged vertical luminaire conduit on at most 1-2 corners with
                // dark housing, mounting collars, and partial recessed emitter cells.
                if ((v == 0 || (vertexCount >= 6 && v == 4)) &&
                    randBoolFromSeed(cornerSeed ^ 0x79u, 0.50f)) {
                    const int finIdx = static_cast<int>(building.pieces.size()) - 1;
                    const float conduitH = std::max(1.2f, finH * randFromSeed(cornerSeed ^ 0x7Au, 0.36f, 0.62f));
                    const float baseY = foundH + 0.8f;
                    building.visualDecors.push_back(VisualDecor{
                        finIdx,
                        localWorldPoint(spec.position, spec.yaw, poly[v].x + nx * 0.68f,
                                        poly[v].y + nz * 0.68f, baseY + conduitH * 0.5f),
                        Vector3{0.24f, conduitH + 0.30f, 0.18f}, finYaw, 0.0f, 0.0f,
                        ColorHex(kColFutDark), SurfaceKind::Metal, false,
                        LightingSystem::kFaceAll});
                    const int segCount = std::clamp(static_cast<int>(conduitH / 4.0f), 1, 3);
                    const float segStep = conduitH / static_cast<float>(segCount);
                    for (int s = 0; s < segCount; ++s) {
                        const float segMidY = baseY + (static_cast<float>(s) + 0.5f) * segStep;
                        building.visualDecors.push_back(VisualDecor{
                            finIdx,
                            localWorldPoint(spec.position, spec.yaw, poly[v].x + nx * 0.77f,
                                            poly[v].y + nz * 0.77f, segMidY),
                            Vector3{0.10f, segStep * 0.48f, 0.09f}, finYaw, 0.0f, 0.0f,
                            (s % 2 == 0) ? futNeonColor : futNeonSecondary,
                            SurfaceKind::Default, true, LightingSystem::kFaceAll});
                        building.visualDecors.push_back(VisualDecor{
                            finIdx,
                            localWorldPoint(spec.position, spec.yaw, poly[v].x + nx * 0.72f,
                                            poly[v].y + nz * 0.72f, baseY + static_cast<float>(s) * segStep),
                            Vector3{0.34f, 0.24f, 0.28f}, finYaw, 0.0f, 0.0f,
                            ColorHex(kColFutTrim), SurfaceKind::FacadeTrim, false,
                            LightingSystem::kFaceAll});
                    }
                }
            }
        }
    }

    // --- Floors ---------------------------------------------------------------
    const float doorWidth = spec.isLandmark ? 4.8f : 1.8f;
    const float doorHeight = spec.isLandmark ? floorH * 0.82f : floorH * 0.75f;

    int baseMetric = vertexCount;
    for (int s = 0; s < edgeCount; ++s) {
        const EdgeFacade& f = facades[static_cast<size_t>(s)];
        baseMetric += f.windows * 2;
        if (f.usable > 0.1f) baseMetric += f.windows + 1;  // walls per edge
    }
    const int doorWindows =
        facades[static_cast<size_t>(doorSide)].windows;
    const bool doorReplacesWindowSlot = doorWindows > 0;

    for (int f = 0; f < floors; ++f) {
        const float floorY = foundH + f * floorH;
        const uint32_t floorSeed = buildingSeed ^ (0x1000u + static_cast<uint32_t>(f) * 17u);

        // Wear budget: missing metric pieces per storey are capped so the
        // structural ratio stays far below the 40% collapse threshold.
        int metricBudget = 0;
        if (decayed) {
            if (spec.decay == BuildingDecay::Weathered) {
                const float frac = randFromSeed(floorSeed ^ 0x71u, 0.08f, 0.16f);
                metricBudget = std::clamp(
                    static_cast<int>(std::lround(static_cast<float>(baseMetric) * frac)),
                    1, 7);
            } else {
                metricBudget = std::clamp(2 + f, 2, 7);
            }
        }
        const float wearBoost = (!roofSurvives && f == floors - 1) ? 1.35f : 1.0f;

        // Floor panels: square tiles dynamically across (nx x nz) bays so both
        // standard 12x12 buildings (2x2) and the 56x36 landmark (6x4) stay
        // cleanly subdivided and destructible.
        if (spec.shape == BuildingShape::Square) {
            const int nx = std::max(2, static_cast<int>(std::round((bboxHalfX * 2.0f) / 9.0f)));
            const int nz = std::max(2, static_cast<int>(std::round((bboxHalfZ * 2.0f) / 9.0f)));
            const float slabW = (bboxHalfX * 2.0f) / static_cast<float>(nx);
            const float slabD = (bboxHalfZ * 2.0f) / static_cast<float>(nz);
            const float slabThick = spec.isLandmark ? kFloorThickness * 1.6f : kFloorThickness;
            for (int ix = 0; ix < nx; ++ix) {
                for (int iz = 0; iz < nz; ++iz) {
                    const float cx = minLX + (static_cast<float>(ix) + 0.5f) * slabW;
                    const float cz = minLZ + (static_cast<float>(iz) + 0.5f) * slabD;
                    const Vector3 c = localWorldPoint(spec.position, spec.yaw, cx, cz,
                                                      floorY + floorH + slabThick * 0.5f);
                    addPiece(building, damageSystem,
                             PieceType::FloorPanel, f, c,
                             Vector3{slabW, slabThick, slabD},
                             spec.yaw, ColorHex(kColFloor),
                             floorSeed ^ (0x10u + static_cast<uint32_t>(ix * 13 + iz * 7)));
                }
            }
        } else {
            for (int s = 0; s < edgeCount; ++s) {
                const FootEdge& e = edges[static_cast<size_t>(s)];
                const float depth = -e.distOrigin + 0.5f;
                const float jitter =
                    (rand01FromSeed(floorSeed ^ (0x10u +
                                                 static_cast<uint32_t>(s) * 13u)) -
                     0.5f) * 0.04f;
                Vector3 c = edgePoint(e, 0.0f, -depth * 0.5f,
                                      floorY + floorH + kFloorThickness * 0.5f + jitter);
                addPiece(building, damageSystem,
                         PieceType::FloorPanel, f, c,
                         Vector3{e.len - pillarW + 0.3f, kFloorThickness, depth},
                         spec.yaw + e.yaw, ColorHex(kColFloor),
                         floorSeed ^ (0x10u + static_cast<uint32_t>(s) * 13u));
            }
        }

        for (int side = 0; side < edgeCount; ++side) {
            const FootEdge& e = edges[static_cast<size_t>(side)];
            const EdgeFacade& lay = facades[static_cast<size_t>(side)];
            const bool isDoorSide = (f == 0) && (side == doorSide);
            const float sideYaw = spec.yaw + e.yaw;
            std::vector<char> wallSurvived(static_cast<size_t>(lay.windows) + 1, 0);
            std::vector<char> wallIsDoor(static_cast<size_t>(lay.windows) + 1, 0);
            std::vector<int> wallPieceIndex(static_cast<size_t>(lay.windows) + 1, -1);

        // Facade layout, pass 1: walls (and doors). Window/opening placement
        // runs in pass 2 - a window requires both flanking wall segments to
        // have survived, so decayed buildings never show frames hanging in
        // mid-air over a missing wall.
        float along = -lay.usable * 0.5f;
        for (int seg = 0; seg <= lay.windows; ++seg) {
            const bool doorReplacesOnlyWall =
                isDoorSide && !doorReplacesWindowSlot && seg == 0;
            // Landmark ground-floor grand colonnade: leave central wall bays
            // open on the ground level so the lobby reads as a monumental hall.
            const bool landmarkLobbyArch =
                spec.isLandmark && f == 0 && (side == 0 || side == 2) &&
                seg >= lay.windows / 2 && seg <= (lay.windows + 1) / 2;
            if (lay.wallW > 0.1f && !landmarkLobbyArch) {
                if (doorReplacesOnlyWall) {
                    const float cxAlong = along + lay.wallW * 0.5f;
                    const Vector3 dcenter = edgePoint(e, cxAlong, kFrameDepth,
                                                      floorY + doorHeight * 0.5f);
                    addPiece(building, damageSystem,
                             PieceType::DoorFrame, f, dcenter,
                             Vector3{doorWidth + kDoorFrameBorder * 2.0f,
                                     doorHeight + kDoorFrameBorder,
                                     kFrameDepth * 1.5f},
                             sideYaw, ColorHex(kColFrame),
                             floorSeed ^ (0x500u + static_cast<uint32_t>(side)));
                    const bool skipDoor =
                        decayed && rand01FromSeed(floorSeed ^ (0x6A0u + side)) < 0.30f;
                    if (!skipDoor) {
                        const Vector3 doorCenter =
                            edgePoint(e, cxAlong, kFrameDepth + kFrameDepth * 0.75f,
                                      floorY + doorHeight * 0.5f);
                        addPiece(building, damageSystem,
                                 PieceType::Door, f, doorCenter,
                                 Vector3{doorWidth, doorHeight, kFrameDepth},
                                 sideYaw, wallBaseColor,
                                 floorSeed ^ (0x600u + static_cast<uint32_t>(side)));
                    }
                    wallSurvived[static_cast<size_t>(seg)] = 1;
                    wallIsDoor[static_cast<size_t>(seg)] = 1;
                } else {
                    const uint32_t wallSeed =
                        floorSeed ^ (0x100u + static_cast<uint32_t>(side * 31 + seg));
                    const bool skipWall =
                        decayed && metricBudget > 0 &&
                        rand01FromSeed(wallSeed ^ 0x5Au) < 0.16f * wearBoost;
                    if (skipWall) {
                        --metricBudget;
                    } else {
                        const float wallThick =
                            spec.isLandmark ? kWallThickness * 2.2f : kWallThickness;
                        const Vector3 center =
                            edgePoint(e, along + lay.wallW * 0.5f, 0.0f,
                                      floorY + floorH * 0.5f);
                        const bool hybridMetalFloor =
                            isHybrid && !spec.isLandmark && (f % 2 == 1);
                        const SurfaceKind segSurf =
                            hybridMetalFloor ? SurfaceKind::Metal : wallSurface;
                        const Color segColor =
                            hybridMetalFloor ? ColorHex(kColFutAlloy) : wallBaseColor;
                        BuildingPiece* wallPiece = addPiece(
                            building, damageSystem,
                            PieceType::WallPanel, f, center,
                            Vector3{lay.wallW, floorH, wallThick},
                            sideYaw, segColor, wallSeed);
                        if (wallPiece != nullptr) wallPiece->surfaceOverride = segSurf;
                        wallSurvived[static_cast<size_t>(seg)] = 1;
                        wallPieceIndex[static_cast<size_t>(seg)] =
                            static_cast<int>(building.pieces.size()) - 1;
                        // Pilaster / futuristic armor rib between openings.
                        if (spec.isLandmark || hasFuturisticPieces ||
                            randBoolFromSeed(wallSeed ^ 0x3Cu, 0.60f)) {
                            const bool futRib = hasFuturisticPieces && !spec.isLandmark;
                            BuildingPiece* pilaster = addPiece(
                                building, damageSystem, PieceType::Cladding, f,
                                edgePoint(e, along + lay.wallW * 0.5f,
                                          spec.isLandmark ? 0.35f : (futRib ? 0.28f : 0.15f),
                                          floorY + floorH * 0.5f),
                                Vector3{spec.isLandmark ? 0.65f : (futRib ? 0.28f : 0.34f),
                                        floorH * 0.96f,
                                        spec.isLandmark ? 0.55f : (futRib ? 0.52f : 0.28f)},
                                sideYaw,
                                futRib ? ColorHex(kColFutTrim)
                                       : weatherColor(ColorHex(0x888f96), wallSeed ^ 0x3u),
                                wallSeed ^ 0x3u);
                            if (pilaster != nullptr) {
                                pilaster->taper = futRib ? 0.52f : 0.8f;
                                pilaster->surfaceOverride =
                                    futRib ? SurfaceKind::Metal : SurfaceKind::Concrete;
                            }
                        }
                    }
                }
            } else {
                wallSurvived[static_cast<size_t>(seg)] = 1;
            }
            along += lay.wallW + lay.winW;
        }  // wall segments done

        // Facade layout, pass 2: unified framed-window wall bays (each
        // WindowFrame piece is a full-height wall section with a square framed
        // opening cut through it, seated directly on the floor slab so frames
        // never hang in mid-air).
        along = -lay.usable * 0.5f;
        for (int seg = 0; seg < lay.windows; ++seg) {
            along += lay.wallW;
            const float cxAlong = along + lay.winW * 0.5f;
            if (isDoorSide && seg == 0 && !spec.isLandmark) {
                const Vector3 dcenter = edgePoint(e, cxAlong, kFrameDepth,
                                                  floorY + doorHeight * 0.5f);
                addPiece(building, damageSystem,
                         PieceType::DoorFrame, f, dcenter,
                         Vector3{doorWidth + kDoorFrameBorder * 2.0f,
                                 doorHeight + kDoorFrameBorder,
                                 kFrameDepth * 1.5f},
                         sideYaw, ColorHex(kColFrame),
                         floorSeed ^ (0x500u + static_cast<uint32_t>(side)));
                const bool skipDoor =
                    decayed && rand01FromSeed(floorSeed ^ (0x6A0u + side)) < 0.30f;
                if (!skipDoor) {
                    const Vector3 doorCenter =
                        edgePoint(e, cxAlong, kFrameDepth + kFrameDepth * 0.75f,
                                  floorY + doorHeight * 0.5f);
                    addPiece(building, damageSystem,
                             PieceType::Door, f, doorCenter,
                             Vector3{doorWidth, doorHeight, kFrameDepth},
                             sideYaw, wallBaseColor,
                             floorSeed ^ (0x600u + static_cast<uint32_t>(side)));
                }
                along += lay.winW;
                continue;
            }

            const uint32_t wearSeed =
                floorSeed ^ (0x850u + static_cast<uint32_t>(side * 31 + seg));
            bool skipWindow = false;
            if (decayed && metricBudget >= 2 &&
                rand01FromSeed(wearSeed ^ 0x31u) < 0.10f * wearBoost) {
                skipWindow = true;
                metricBudget -= 2;
            }
            if (spec.isLandmark && f == 0 && (side == 0 || side == 2) &&
                seg >= lay.windows / 2 - 1 && seg <= lay.windows / 2) {
                skipWindow = true;  // open grand lobby portal
            }

            if (!skipWindow) {
                const float wallThick =
                    spec.isLandmark ? kWallThickness * 2.2f : kWallThickness;
                const Vector3 fcenter =
                    edgePoint(e, cxAlong, 0.0f, floorY + floorH * 0.5f);
                const bool hybridMetalFloor =
                    isHybrid && !spec.isLandmark && (f % 2 == 1);
                BuildingPiece* framePiece = addPiece(
                    building, damageSystem,
                    PieceType::WindowFrame, f, fcenter,
                    Vector3{lay.winW, floorH, wallThick},
                    sideYaw,
                    hybridMetalFloor ? ColorHex(kColFutAlloy) : wallBaseColor,
                    floorSeed ^ (0x200u + static_cast<uint32_t>(side * 11 + seg)));
                if (framePiece != nullptr) {
                    framePiece->surfaceOverride =
                        hybridMetalFloor ? SurfaceKind::Metal : wallSurface;
                }
                // Futuristic angled sun-visor cowl over window bays.
                if (isFuturistic && !spec.isLandmark) {
                    BuildingPiece* cowl = addPiece(
                        building, damageSystem, PieceType::Cladding, f,
                        edgePoint(e, cxAlong, 0.32f, floorY + floorH - 0.36f),
                        Vector3{lay.winW * 0.96f, 0.20f, 0.52f},
                        sideYaw, ColorHex(kColFutDark),
                        floorSeed ^ (0x290u + static_cast<uint32_t>(side * 11 + seg)));
                    if (cowl != nullptr) {
                        cowl->taper = 0.45f;
                        cowl->surfaceOverride = SurfaceKind::Metal;
                    }
                }
            }
            along += lay.winW;
        }

        // Wall-mounted light fixtures on surviving wall segments.
        if (!spec.noLights) {
        for (int seg = 0; seg <= lay.windows; ++seg) {
            if (wallSurvived[static_cast<size_t>(seg)] == 0 ||
                wallIsDoor[static_cast<size_t>(seg)] != 0) {
                continue;
            }
            const uint32_t lightSeed =
                floorSeed ^ (0x400u + static_cast<uint32_t>(side * 31 + seg));
            const float lightProb = spec.isLandmark ? 0.12f : 0.07f;
            if (!randBoolFromSeed(lightSeed, lightProb)) continue;
            const bool skipLight =
                decayed && rand01FromSeed(lightSeed ^ 0x6Du) < 0.35f;
            if (skipLight) continue;
            const float segCenterAlong =
                -lay.usable * 0.5f + static_cast<float>(seg) * (lay.wallW + lay.winW) +
                lay.wallW * 0.5f;
            const Vector3 lcenter = edgePoint(
                e, segCenterAlong,
                (spec.isLandmark ? kWallThickness * 1.1f : kWallThickness * 0.5f) + 0.14f,
                floorY + floorH * 0.72f);
            BuildingPiece* fixture = addPiece(
                building, damageSystem,
                PieceType::LightFixture, f, lcenter,
                Vector3{kLightSize, kLightSize, kLightSize},
                0.0f, ColorHex(kColLight), lightSeed);
            if (fixture != nullptr) {
                fixture->fixtureShape =
                    randBoolFromSeed(lightSeed ^ 0x51u, 0.5f) ? 1 : 0;
                fixture->supportIndex =
                    wallPieceIndex[static_cast<size_t>(seg)];
                fixture->orbNormal = Vector3Normalize(Vector3RotateByAxisAngle(
                    Vector3{e.outward.x, 0.0f, e.outward.y},
                    Vector3{0.0f, 1.0f, 0.0f}, spec.yaw));
            }
            registerFixture(fixture);
        }
        }
        }

        // Floor line ledge bands: cantilevered metallic visor overhangs on
        // Futuristic/Hybrid buildings, tapered concrete cornices on Classic.
        for (int side = 0; side < edgeCount; ++side) {
            const FootEdge& e = edges[static_cast<size_t>(side)];
            const uint32_t ledgeSeed =
                floorSeed ^ (0xB00u + static_cast<uint32_t>(side));
            const bool skipLedge =
                !spec.isLandmark && decayed &&
                rand01FromSeed(ledgeSeed ^ 0x8Eu) < 0.30f * wearBoost;
            if (skipLedge) continue;
            const bool futVisor = hasFuturisticPieces && !spec.isLandmark;
            BuildingPiece* ledge = addPiece(
                building, damageSystem, PieceType::Cladding, f,
                edgePoint(e, 0.0f,
                          spec.isLandmark ? 0.36f : (futVisor ? 0.38f : 0.17f),
                          floorY + floorH - (spec.isLandmark ? 0.22f : 0.1f)),
                Vector3{e.len - pillarW + (futVisor ? 0.75f : 0.3f),
                        spec.isLandmark ? 0.44f : (futVisor ? 0.26f : 0.22f),
                        spec.isLandmark ? 0.65f : (futVisor ? 0.68f : 0.32f)},
                spec.yaw + e.yaw,
                futVisor ? ColorHex(kColFutDark)
                         : weatherColor(ColorHex(0x949aa0), ledgeSeed),
                ledgeSeed);
            if (ledge != nullptr) {
                ledge->taper = futVisor ? 0.34f : 0.55f;
                ledge->surfaceOverride =
                    futVisor ? SurfaceKind::Metal : SurfaceKind::Concrete;
            }
            // Reduced, detailed architectural light fixture assembly on select
            // crown and accent tiers (instead of plain neon strips on every floor):
            // dark armored bezel housing + machined endcaps + louvered emitter cells.
            const bool isAccentTier =
                (f == floors - 1) || (f > 0 && f % 4 == 0 && (side % 2 == 0));
            if (!spec.noLights && hasFuturisticPieces && isAccentTier && ledge != nullptr &&
                e.len - pillarW >= 3.2f &&
                randBoolFromSeed(ledgeSeed ^ 0x9Au, decayed ? 0.45f : 0.62f)) {
                const int ledgeIdx = static_cast<int>(building.pieces.size()) - 1;
                const Color bandGlow = (f == floors - 1) ? futNeonColor : futNeonSecondary;
                const float fixW = std::min((e.len - pillarW) * 0.56f, 6.2f);
                const float outOff = spec.isLandmark ? 0.68f : 0.72f;
                const float fixY = floorY + floorH - (spec.isLandmark ? 0.22f : 0.14f);
                const float faceYaw = spec.yaw + e.yaw;
                // Recessed dark metal luminaire housing
                building.visualDecors.push_back(VisualDecor{
                    ledgeIdx, edgePoint(e, 0.0f, outOff, fixY),
                    Vector3{fixW + 0.35f, 0.26f, 0.20f}, faceYaw, 0.0f, 0.0f,
                    ColorHex(kColFutDark), SurfaceKind::Metal, false,
                    LightingSystem::kFaceAll});
                // Machined endcap brackets flanking the fixture
                for (const float endS : {-1.0f, 1.0f}) {
                    building.visualDecors.push_back(VisualDecor{
                        ledgeIdx, edgePoint(e, endS * (fixW * 0.5f + 0.18f), outOff + 0.04f, fixY),
                        Vector3{0.34f, 0.34f, 0.28f}, faceYaw, 0.0f, 0.0f,
                        ColorHex(kColFutTrim), SurfaceKind::FacadeTrim, false,
                        LightingSystem::kFaceAll});
                }
                // 3 recessed louvered emitter cells separated by dark divider fins
                constexpr int kCells = 3;
                const float cellPitch = fixW / static_cast<float>(kCells);
                for (int c = 0; c < kCells; ++c) {
                    const float cxOff = -fixW * 0.5f + (static_cast<float>(c) + 0.5f) * cellPitch;
                    building.visualDecors.push_back(VisualDecor{
                        ledgeIdx, edgePoint(e, cxOff, outOff + 0.11f, fixY),
                        Vector3{cellPitch * 0.68f, 0.11f, 0.07f}, faceYaw, 0.0f, 0.0f,
                        bandGlow, SurfaceKind::Default, true, LightingSystem::kFaceAll});
                }
                // Divider louver ribs between the 3 cells
                for (int d = 1; d < kCells; ++d) {
                    const float dxOff = -fixW * 0.5f + static_cast<float>(d) * cellPitch;
                    building.visualDecors.push_back(VisualDecor{
                        ledgeIdx, edgePoint(e, dxOff, outOff + 0.06f, fixY),
                        Vector3{0.18f, 0.30f, 0.24f}, faceYaw, 0.0f, 0.0f,
                        ColorHex(kColFutTrim), SurfaceKind::FacadeTrim, false,
                        LightingSystem::kFaceAll});
                }
            }
        }

        // Cladding strips (horizontal/vertical architectural fascia).
        if (hasCladding && f % 2 == 0) {
            for (int side = 0; side < edgeCount; ++side) {
                const FootEdge& e = edges[static_cast<size_t>(side)];
                const float claddingHeight = floorH * 0.88f;
                const float width =
                    std::max(0.5f, facades[static_cast<size_t>(side)].usable - 0.2f);
                const Vector3 ccenter =
                    edgePoint(e, 0.0f, kCladdingDepth * 0.5f,
                              floorY + claddingHeight * 0.5f);
                const uint32_t cladSeed =
                    floorSeed ^ (0x700u + static_cast<uint32_t>(side));
                const bool skipCladding =
                    decayed && rand01FromSeed(cladSeed ^ 0x3Bu) < 0.40f * wearBoost;
                if (!skipCladding) {
                    addPiece(building, damageSystem,
                             PieceType::Cladding, f, ccenter,
                             Vector3{width, claddingHeight, kCladdingDepth},
                             spec.yaw + e.yaw, claddingBase, cladSeed);
                }
            }
        }

        // Walkable exterior balconies on tall buildings (6+ floors), sized
        // just large enough (5.0u x 3.6u) for a small robot to land on!
        if (floors >= 6 && !spec.isLandmark && spec.decay != BuildingDecay::TotalRuin &&
            f >= 2 && f < floors - 1 &&
            randBoolFromSeed(buildingSeed ^ 0xBA1Cu, 0.72f) &&
            ((f + static_cast<int>(buildingSeed & 1u)) % 2 == 0)) {
            const int balconySide =
                static_cast<int>((hash32(floorSeed ^ 0xB41Cu)) % static_cast<uint32_t>(edgeCount));
            const FootEdge& be = edges[static_cast<size_t>(balconySide)];
            if (be.len >= 6.0f) {
                const float balcW = std::min(5.0f, be.len - 2.2f);
                const float balcD = 3.6f;
                const float balcT = 0.42f;
                const float sideYaw = spec.yaw + be.yaw;
                const Vector3 slabCenter =
                    edgePoint(be, 0.0f, balcD * 0.5f + 0.12f, floorY - balcT * 0.5f + 0.08f);
                const int balcIdx = static_cast<int>(building.pieces.size());
                BuildingPiece* balcSlab = addPiece(
                    building, damageSystem, PieceType::FloorPanel, f, slabCenter,
                    Vector3{balcW, balcT, balcD}, sideYaw,
                    hasFuturisticPieces ? ColorHex(kColFutDark) : ColorHex(kColFloor),
                    floorSeed ^ 0xBA10u);
                if (balcSlab != nullptr) {
                    if (hasFuturisticPieces) balcSlab->surfaceOverride = SurfaceKind::Metal;
                    const Color railCol =
                        hasFuturisticPieces ? ColorHex(kColFutTrim) : ColorHex(0x8a929a);
                    const Color trimGlow = (f % 4 == 0) ? futNeonSecondary : futNeonColor;
                    // Front & side waist-high balcony guardrails + cantilever brackets.
                    building.visualDecors.push_back(VisualDecor{
                        balcIdx,
                        edgePoint(be, 0.0f, balcD + 0.02f, floorY + 0.46f),
                        Vector3{balcW, 0.84f, 0.18f}, sideYaw, 0.0f, 0.0f,
                        railCol, SurfaceKind::Metal, false, LightingSystem::kFaceAll});
                    for (const float sSide : {-1.0f, 1.0f}) {
                        building.visualDecors.push_back(VisualDecor{
                            balcIdx,
                            edgePoint(be, sSide * (balcW * 0.5f - 0.09f),
                                      balcD * 0.5f + 0.12f, floorY + 0.46f),
                            Vector3{0.18f, 0.84f, balcD}, sideYaw, 0.0f, 0.0f,
                            railCol, SurfaceKind::Metal, false, LightingSystem::kFaceAll});
                        building.visualDecors.push_back(VisualDecor{
                            balcIdx,
                            edgePoint(be, sSide * (balcW * 0.36f),
                                      balcD * 0.35f + 0.10f, floorY - 0.62f),
                            Vector3{0.32f, 0.78f, balcD * 0.65f}, sideYaw, 0.0f, 0.0f,
                            ColorHex(kColFutDark), SurfaceKind::Metal, false,
                            LightingSystem::kFaceAll, DecorShape::Box, 0.55f});
                    }
                    if (!spec.noLights && hasFuturisticPieces && (f % 4 == 0)) {
                        // Recessed twin handrail edge sconces with dark corner caps
                        for (const float sSide : {-1.0f, 1.0f}) {
                            building.visualDecors.push_back(VisualDecor{
                                balcIdx,
                                edgePoint(be, sSide * (balcW * 0.24f), balcD + 0.12f, floorY + 0.84f),
                                Vector3{balcW * 0.30f, 0.10f, 0.10f}, sideYaw, 0.0f, 0.0f,
                                trimGlow, SurfaceKind::Default, true, LightingSystem::kFaceAll});
                        }
                    }
                }
            }
        }
    }

    // --- Roof: intact tops vs. collapsed tops ---------------------------------
    const float roofY = foundH + floors * floorH;
    const float roofTop = roofY + kFloorThickness;

    if (roofSurvives) {
        // Parapet walls along every footprint edge.
        for (int side = 0; side < edgeCount; ++side) {
            const FootEdge& e = edges[static_cast<size_t>(side)];
            const uint32_t edgeSeed =
                buildingSeed ^ (0x800u + static_cast<uint32_t>(side));
            float edgeHeight = roofParapetH;
            if (spec.decay == BuildingDecay::Weathered && !spec.isLandmark) {
                if (rand01FromSeed(edgeSeed ^ 0x91u) < 0.45f) continue;
                edgeHeight = roofParapetH * randFromSeed(edgeSeed ^ 0x92u, 0.35f, 1.0f);
            }
            const float parapetDepth = spec.isLandmark ? kRoofEdgeDepth * 1.8f : kRoofEdgeDepth;
            const Vector3 pcenter = edgePoint(
                e, 0.0f, parapetDepth * 0.5f, roofY + edgeHeight * 0.5f);
            BuildingPiece* parapet = addPiece(
                building, damageSystem,
                PieceType::RoofEdge, -1, pcenter,
                Vector3{e.len + 0.05f, edgeHeight, parapetDepth},
                spec.yaw + e.yaw,
                hasFuturisticPieces ? ColorHex(kColFutDark) : ColorHex(kColRoofEdge),
                edgeSeed);
            if (parapet != nullptr) {
                parapet->taper = hasFuturisticPieces ? 0.45f : 0.62f;
                if (hasFuturisticPieces) parapet->surfaceOverride = SurfaceKind::Metal;
            }
        }

        // Futuristic rooftop crown fins, tapered relay spire & tilted solar array.
        if (hasFuturisticPieces && !spec.isLandmark) {
            for (int v = 0; v < vertexCount; ++v) {
                const float rLen = std::max(0.1f, std::hypot(poly[v].x, poly[v].y));
                const float nx = poly[v].x / rLen;
                const float nz = poly[v].y / rLen;
                const float finYaw = spec.yaw + std::atan2(nx, nz);
                BuildingPiece* crownFin = addPiece(
                    building, damageSystem, PieceType::RoofFeature, -1,
                    localWorldPoint(spec.position, spec.yaw, poly[v].x * 0.96f,
                                    poly[v].y * 0.96f, roofTop + 1.35f),
                    Vector3{0.42f, 2.7f, 1.35f}, finYaw,
                    ColorHex(kColFutTrim),
                    buildingSeed ^ (0x850u + static_cast<uint32_t>(v) * 17u));
                if (crownFin != nullptr) {
                    crownFin->taper = 0.25f;
                    crownFin->surfaceOverride = SurfaceKind::Metal;
                }
            }
            // Needle-tapered communications / energy spire + glowing tip.
            const float spireH = isFuturistic ? 7.2f : 5.0f;
            BuildingPiece* spire = addPiece(
                building, damageSystem, PieceType::RoofFeature, -1,
                localWorldPoint(spec.position, spec.yaw, 0.0f, 0.0f,
                                roofTop + spireH * 0.5f),
                Vector3{0.95f, spireH, 0.95f}, spec.yaw,
                ColorHex(kColFutDark), buildingSeed ^ 0x890u);
            if (spire != nullptr) {
                spire->taper = 0.16f;
                spire->surfaceOverride = SurfaceKind::Metal;
            }
            if (!spec.noLights) {
                BuildingPiece* tip = addPiece(
                    building, damageSystem, PieceType::RoofFeature, -1,
                    localWorldPoint(spec.position, spec.yaw, 0.0f, 0.0f,
                                    roofTop + spireH + 0.35f),
                    Vector3{0.26f, 0.70f, 0.26f}, spec.yaw,
                    futNeonColor, buildingSeed ^ 0x891u);
                if (tip != nullptr) {
                    tip->emissiveStrip = true;
                    tip->surfaceOverride = SurfaceKind::Default;
                }
            }
            // Angled solar-collector / cooling wing panels.
            for (const float sideX : {-bboxHalfX * 0.42f, bboxHalfX * 0.42f}) {
                if (!pointInPolygon(poly, sideX, 0.0f)) continue;
                BuildingPiece* panel = addPiece(
                    building, damageSystem, PieceType::RoofFeature, -1,
                    localWorldPoint(spec.position, spec.yaw, sideX, 0.0f,
                                    roofTop + 1.05f),
                    Vector3{2.4f, 0.18f, 3.4f}, spec.yaw,
                    ColorHex(0x3a526e),
                    buildingSeed ^ (sideX < 0 ? 0x892u : 0x893u));
                if (panel != nullptr) {
                    panel->fallPitch = 0.36f;
                    panel->surfaceOverride = SurfaceKind::Metal;
                }
            }
        }

        // Monumental rooftop crown for the central 10-story landmark: stepped
        // penthouse, twin communications spire masts, and 4 rooftop beacon orbs.
        if (spec.isLandmark) {
            addPiece(building, damageSystem, PieceType::RoofFeature, -1,
                     localWorldPoint(spec.position, spec.yaw, 0.0f, 0.0f, roofTop + 2.2f),
                     Vector3{bboxHalfX * 0.9f, 4.4f, bboxHalfZ * 0.75f}, spec.yaw,
                     ColorHex(kColRoofEdge), buildingSeed ^ 0x9100u);
            for (const float sx : {-bboxHalfX * 0.25f, bboxHalfX * 0.25f}) {
                BuildingPiece* mast = addPiece(
                    building, damageSystem, PieceType::RoofFeature, -1,
                    localWorldPoint(spec.position, spec.yaw, sx, 0.0f, roofTop + 10.0f),
                    Vector3{0.8f, 12.0f, 0.8f}, spec.yaw,
                    ColorHex(kColPillar), buildingSeed ^ 0x9200u);
                if (mast != nullptr) mast->taper = 0.30f;
            }
            for (int v = 0; v < vertexCount; ++v) {
                const Vector3 bPos = localWorldPoint(
                    spec.position, spec.yaw, poly[v].x * 0.92f, poly[v].y * 0.92f,
                    roofTop + roofParapetH + 0.35f);
                BuildingPiece* beacon = addPiece(
                    building, damageSystem, PieceType::LightFixture, -1, bPos,
                    Vector3{0.45f, 0.45f, 0.45f}, 0.0f, ColorHex(0xffb860),
                    buildingSeed ^ (0x9300u + static_cast<uint32_t>(v)));
                if (beacon != nullptr) {
                    beacon->orbNormal = Vector3{0.0f, 1.0f, 0.0f};
                }
                registerFixture(beacon);
            }
        }

        // Roof features (HVAC, vents, antennae), sampled inside the footprint.
        for (int i = 0; i < roofFeatureCount; ++i) {
            const uint32_t featSeed = buildingSeed ^ (0xF00u + static_cast<uint32_t>(i));
            if (spec.decay == BuildingDecay::Weathered &&
                rand01FromSeed(featSeed ^ 0x51u) < 0.45f) {
                continue;
            }
            float rx = 0.0f;
            float rz = 0.0f;
            bool placed = false;
            for (int attempt = 0; attempt < 12 && !placed; ++attempt) {
                const uint32_t as = buildingSeed ^ (0x900u + i * 13 + attempt * 101);
                rx = randFromSeed(as, -bboxHalfX * 0.62f, bboxHalfX * 0.62f);
                rz = randFromSeed(as ^ 0x1717u, -bboxHalfZ * 0.62f, bboxHalfZ * 0.62f);
                placed = pointInPolygon(poly, rx, rz);
            }
            if (!placed) continue;
            const float featHeight = randFromSeed(buildingSeed ^ (0xB00 + i * 19), 1.0f, 2.5f);
            const float featW = randFromSeed(buildingSeed ^ (0xC00 + i * 23), 1.5f, 2.5f);
            const float featD = randFromSeed(buildingSeed ^ (0xD00 + i * 29), 1.5f, 2.5f);
            const Vector3 featureCenter =
                localWorldPoint(spec.position, spec.yaw, rx, rz,
                                roofY + featHeight * 0.5f);

            BuildingPiece* feature = addPiece(
                building, damageSystem,
                PieceType::RoofFeature, -1, featureCenter,
                Vector3{featW, featHeight, featD},
                spec.yaw + randFromSeed(buildingSeed ^ (0xE00 + i * 31), 0.0f, PI * 2.0f),
                ColorHex(kColRoofFeature), featSeed);
            if (spec.decay == BuildingDecay::Weathered && feature != nullptr) {
                feature->fallPitch = randFromSeed(featSeed ^ 0x61u, -0.18f, 0.18f);
                feature->fallRoll = randFromSeed(featSeed ^ 0x62u, -0.18f, 0.18f);
            }

            if (!spec.noLights && randBoolFromSeed(buildingSeed ^ (0x1000 + i), 0.07f)) {
                const bool skipLight =
                    spec.decay == BuildingDecay::Weathered &&
                    rand01FromSeed(featSeed ^ 0x71u) < 0.30f;
                if (!skipLight) {
                    const Vector3 lcenter =
                        localWorldPoint(spec.position, spec.yaw, rx, rz,
                                        roofY + featHeight + kLightSize);
                    BuildingPiece* roofFixture = addPiece(
                        building, damageSystem,
                        PieceType::LightFixture, -1, lcenter,
                        Vector3{kLightSize, kLightSize, kLightSize},
                        0.0f, ColorHex(kColLight), buildingSeed ^ (0x1100 + i));
                    if (roofFixture != nullptr) {
                        roofFixture->orbNormal = Vector3{0.0f, 1.0f, 0.0f};
                    }
                    registerFixture(roofFixture);
                }
            }
        }
    } else if (floors > 0) {
        // Broken top: jagged parapet stubs plus the collapsed storeys piled on
        // the surviving roof slab. floorIndex = floors so the pile drops too
        // if the top remaining storey later collapses.
        for (int side = 0; side < edgeCount; ++side) {
            const FootEdge& e = edges[static_cast<size_t>(side)];
            const uint32_t stubSeed =
                buildingSeed ^ (0x800u + static_cast<uint32_t>(side));
            if (rand01FromSeed(stubSeed ^ 0xA1u) < 0.35f) continue;
            const float stubWidth =
                e.len * randFromSeed(stubSeed ^ 0xA2u, 0.22f, 0.55f);
            const float stubHeight = randFromSeed(stubSeed ^ 0xA3u, 0.25f, 0.75f);
            const float offAlong =
                randFromSeed(stubSeed ^ 0xA4u, -(e.len - stubWidth) * 0.5f,
                             (e.len - stubWidth) * 0.5f);
            const Vector3 pcenter = edgePoint(
                e, offAlong, kRoofEdgeDepth * 0.5f, roofTop + stubHeight * 0.5f);
            BuildingPiece* stub = addPiece(
                building, damageSystem,
                PieceType::RoofEdge, -1, pcenter,
                Vector3{stubWidth, stubHeight, kRoofEdgeDepth},
                spec.yaw + e.yaw,
                hasFuturisticPieces ? ColorHex(kColFutDark) : ColorHex(kColRoofEdge),
                stubSeed);
            if (stub != nullptr && hasFuturisticPieces) {
                stub->surfaceOverride = SurfaceKind::Metal;
            }
        }

        // Half-destroyed futuristic tops: bent steel exo-ribs jutting out of
        // the sheared roofline + a collapsed tilted communications spire!
        if (hasFuturisticPieces) {
            for (int v = 0; v < vertexCount; ++v) {
                const uint32_t ribSeed =
                    buildingSeed ^ (0xA80u + static_cast<uint32_t>(v) * 29u);
                if (rand01FromSeed(ribSeed) < 0.25f) continue;
                const float ribH = randFromSeed(ribSeed ^ 0x1u, 1.8f, 4.4f);
                BuildingPiece* rib = addPiece(
                    building, damageSystem, PieceType::RoofFeature, -1,
                    localWorldPoint(spec.position, spec.yaw, poly[v].x * 0.92f,
                                    poly[v].y * 0.92f, roofTop + ribH * 0.42f),
                    Vector3{0.38f, ribH, 0.56f}, spec.yaw,
                    ColorHex(kColFutTrim), ribSeed);
                if (rib != nullptr) {
                    rib->taper = 0.36f;
                    rib->fallPitch = randFromSeed(ribSeed ^ 0x2u, -0.45f, 0.45f);
                    rib->fallRoll = randFromSeed(ribSeed ^ 0x3u, -0.45f, 0.45f);
                    rib->surfaceOverride = SurfaceKind::Metal;
                }
            }
            // Collapsed broken futuristic spire girder lying diagonally across roof.
            const uint32_t spireSeed = buildingSeed ^ 0xA99u;
            BuildingPiece* fallenSpire = addPiece(
                building, damageSystem, PieceType::RoofFeature, -1,
                localWorldPoint(spec.position, spec.yaw,
                                randFromSeed(spireSeed, -1.5f, 1.5f),
                                randFromSeed(spireSeed ^ 0x1u, -1.5f, 1.5f),
                                roofTop + 1.85f),
                Vector3{0.78f, 6.2f, 0.78f},
                spec.yaw + randFromSeed(spireSeed ^ 0x2u, 0.0f, PI),
                ColorHex(kColFutDark), spireSeed);
            if (fallenSpire != nullptr) {
                fallenSpire->taper = 0.22f;
                fallenSpire->fallPitch = 1.18f;  // leaning sharply across the ruins
                fallenSpire->fallRoll = 0.28f;
                fallenSpire->surfaceOverride = SurfaceKind::Metal;
            }
            // Flickering damaged cyan/amber rooftop conduit fragment.
            if (!spec.noLights) {
                BuildingPiece* brokenGlow = addPiece(
                    building, damageSystem, PieceType::RoofFeature, -1,
                    localWorldPoint(spec.position, spec.yaw, 0.0f, 0.0f, roofTop + 2.35f),
                    Vector3{0.14f, 2.2f, 0.14f}, spec.yaw,
                    futNeonColor, spireSeed ^ 0x7u);
                if (brokenGlow != nullptr) {
                    brokenGlow->emissiveStrip = true;
                    brokenGlow->fallPitch = 0.65f;
                    brokenGlow->fallRoll = -0.35f;
                    brokenGlow->surfaceOverride = SurfaceKind::Default;
                }
            }
        }

        const float moundRadiusX =
            bboxHalfX * randFromSeed(buildingSeed ^ 0xB1u, 0.74f, 0.92f);
        const float moundRadiusZ =
            bboxHalfZ * randFromSeed(buildingSeed ^ 0xB2u, 0.72f, 0.90f);
        const bool halfLost = spec.decay == BuildingDecay::TopHalfLost;
        const float moundHeight =
            halfLost ? randFromSeed(buildingSeed ^ 0xB3u, 1.7f, 2.4f)
                     : randFromSeed(buildingSeed ^ 0xB3u, 1.0f, 1.6f);
        const int moundChunks =
            halfLost ? randIntFromSeed(buildingSeed ^ 0xB4u, 46, 60)
                     : randIntFromSeed(buildingSeed ^ 0xB4u, 34, 42);
        addRubbleMound(building, damageSystem, buildingSeed ^ 0xB0000u,
                       Vector3{spec.position.x, 0.0f, spec.position.z}, roofTop,
                       moundRadiusX, moundRadiusZ, moundHeight, moundChunks, floors);
    }

    // --- Ground debris piles (all decay presets) ------------------------------
    switch (spec.decay) {
        case BuildingDecay::Weathered:
            addBaseDebris(building, damageSystem, buildingSeed ^ 0xD0000u, edges,
                          spec.position, spec.yaw, 2, 0.85f, 0);
            break;
        case BuildingDecay::TopFloorLost:
            addBaseDebris(building, damageSystem, buildingSeed ^ 0xD0000u, edges,
                          spec.position, spec.yaw, 3, 1.0f, 1);
            break;
        case BuildingDecay::TopHalfLost:
            addBaseDebris(building, damageSystem, buildingSeed ^ 0xD0000u, edges,
                          spec.position, spec.yaw, 4, 1.2f, 3);
            break;
        default:
            break;
    }

    if (spec.decay == BuildingDecay::TotalRuin) {
        addRubbleMound(building, damageSystem, buildingSeed ^ 0xE0000u,
                       Vector3{spec.position.x, 0.0f, spec.position.z},
                       kFoundationHeight,
                       bboxHalfX * randFromSeed(buildingSeed ^ 0xC0u, 0.90f, 0.96f),
                       bboxHalfZ * randFromSeed(buildingSeed ^ 0xC3u, 0.86f, 0.93f),
                       randFromSeed(buildingSeed ^ 0xC1u, 2.4f, 3.2f),
                       randIntFromSeed(buildingSeed ^ 0xC2u, 78, 96), 0);
        addBaseDebris(building, damageSystem, buildingSeed ^ 0xF0000u, edges,
                      spec.position, spec.yaw, 2, 0.9f, 4);
    }

    // --- Large banked debris piles piled up against 20% of buildings up to a
    //     random level between the 1st, 2nd, and 3rd floors (spilling freely
    //     out across surrounding walkways and roads) ----------------------------
    if (spec.wallDebrisHeightFloors > 0.05f && !spec.isLandmark &&
        floors >= 1 && !edges.empty()) {
        const uint32_t pileSeed = buildingSeed ^ 0xD3B512u;
        const float maxAllowedFloors =
            (floors >= 3) ? 3.0f : std::max(1.0f, static_cast<float>(floors) - 0.12f);
        const float effFloors = std::clamp(spec.wallDebrisHeightFloors, 1.0f, maxAllowedFloors);
        const float peakH = foundH + effFloors * floorH;  // 1st ~3.6u, 2nd ~6.6u, 3rd ~9.6u

        // Pick a wide exterior wall edge (avoiding the main entrance door side when possible).
        int chosenEdge = static_cast<int>(hash32(pileSeed ^ 0x17u) % static_cast<uint32_t>(edges.size()));
        if (edges.size() >= 2 && chosenEdge == doorSide) {
            chosenEdge = (chosenEdge + 1) % static_cast<int>(edges.size());
        }
        const FootEdge& pe = edges[static_cast<size_t>(chosenEdge)];
        const float edgeLen = std::max(6.0f, pe.len);
        const float outSpan = std::clamp(peakH * 1.18f + 3.0f, 6.8f, 15.8f);
        const float alongHalf = std::max(3.8f, edgeLen * 0.56f);

        // Build a solid, grounded talus mountain of destructible Rubble core
        // blocks banked flush against the facade from ground level (y = 0) up
        // to peakH (1st..3rd floor), sloping outward across sidewalks/roads,
        // dressed with tilted concrete/brick slabs, masonry chunks, and
        // protruding steel girders (VisualDecor).
        const int crestCount = 4;
        const int midCount = (effFloors >= 1.6f) ? 6 : 4;
        const int skirtCount = (effFloors >= 2.1f) ? 6 : 4;
        const int coreCount = crestCount + midCount + skirtCount;
        std::vector<int> coreIndices;
        coreIndices.reserve(static_cast<size_t>(coreCount));

        for (int c = 0; c < coreCount; ++c) {
            const uint32_t cs = hash32(pileSeed ^ (static_cast<uint32_t>(c) * 0x9e3779b1u + 0x51u));
            float uOut = 0.0f;
            float uAlong = 0.0f;
            float tierScale = 1.0f;
            if (c < crestCount) {
                // Inner crest tier: grounded columns banked right up against the wall to peakH.
                const float frac = (crestCount > 1)
                    ? (static_cast<float>(c) / static_cast<float>(crestCount - 1)) * 2.0f - 1.0f
                    : 0.0f;
                uOut = randFromSeed(cs ^ 0x11u, 0.02f, 0.14f);
                uAlong = frac * 0.62f + randFromSeed(cs ^ 0x12u, -0.08f, 0.08f);
                tierScale = (c == 1 || c == 2) ? 1.0f : 0.86f;
            } else if (c < crestCount + midCount) {
                // Mid-slope tier: thick banked rubble stepping down from ~72% to ~42% of peakH.
                const int m = c - crestCount;
                const float frac = (midCount > 1)
                    ? (static_cast<float>(m) / static_cast<float>(midCount - 1)) * 2.0f - 1.0f
                    : 0.0f;
                uOut = randFromSeed(cs ^ 0x13u, 0.24f, 0.52f);
                uAlong = frac * 0.82f + randFromSeed(cs ^ 0x14u, -0.10f, 0.10f);
                tierScale = randFromSeed(cs ^ 0x15u, 0.88f, 1.04f);
            } else {
                // Outer skirt apron: low broken chunks spilling outward across sidewalks/roads.
                const int sIdx = c - crestCount - midCount;
                const float frac = (skirtCount > 1)
                    ? (static_cast<float>(sIdx) / static_cast<float>(skirtCount - 1)) * 2.0f - 1.0f
                    : 0.0f;
                uOut = randFromSeed(cs ^ 0x16u, 0.58f, 0.94f);
                uAlong = frac * 0.96f + randFromSeed(cs ^ 0x17u, -0.10f, 0.10f);
                tierScale = randFromSeed(cs ^ 0x18u, 0.82f, 1.05f);
            }
            const float outSlope = std::pow(std::max(0.0f, 1.0f - uOut), 1.12f);
            const float sideFalloff = std::max(0.32f, 1.0f - 0.52f * uAlong * uAlong);
            const float localTop =
                (c == 1) ? peakH
                         : std::max(1.05f, peakH * outSlope * sideFalloff * tierScale);

            const float sx = randFromSeed(cs ^ 0x21u, 2.3f, 3.6f) * (1.0f - 0.14f * uOut);
            const float sz = randFromSeed(cs ^ 0x22u, 2.1f, 3.3f) * (1.0f - 0.14f * uOut);
            // Ground every core block solidly below y=0 all the way up to localTop so
            // the rubble mountain has zero floating gaps underneath upper tiers!
            const float coreTop = (c < crestCount) ? (localTop * 0.92f) : localTop;
            const float sy = coreTop + 0.30f;
            const float centerY = coreTop * 0.5f - 0.15f;
            const float outDist = kFoundationExtra * 0.30f + uOut * outSpan + sz * 0.36f;
            const float alongDist = uAlong * alongHalf;
            const Vector3 wp = edgePoint(pe, alongDist, outDist, centerY);

            const float rYaw = spec.yaw + pe.yaw + randFromSeed(cs ^ 0x31u, -0.42f, 0.42f);
            // Pitch core blocks outward down the talus slope so tops read as angled wreckage.
            const float rPitch = (c < crestCount)
                ? randFromSeed(cs ^ 0x32u, 0.14f, 0.28f)
                : randFromSeed(cs ^ 0x32u, -0.14f, 0.18f);
            const float rRoll = randFromSeed(cs ^ 0x33u, -0.16f, 0.16f);

            const int pIdx = static_cast<int>(building.pieces.size());
            BuildingPiece* core = addRubbleChunk(building, damageSystem, cs, wp,
                                                 Vector3{sx, sy, sz}, rYaw, rPitch, rRoll, -1);
            if (core != nullptr) {
                core->health = 110.0f;
                core->maxHealth = 110.0f;
                coreIndices.push_back(pIdx);
            }
        }

        // Rich dense VisualDecor rubble skin: fractured concrete/brick wall slabs,
        // masonry blocks, and protruding bent steel girders blanketing the slope!
        if (!coreIndices.empty()) {
            const int decorChunks = (effFloors >= 2.2f) ? 66 : ((effFloors >= 1.5f) ? 52 : 38);
            for (int d = 0; d < decorChunks; ++d) {
                const uint32_t ds = hash32(pileSeed ^ (static_cast<uint32_t>(d) * 0x85ebca6bu + 0xA9u));
                const bool isCrestCap = (d < 10);
                const float uOut = isCrestCap
                    ? randFromSeed(ds ^ 0x11u, 0.03f, 0.28f)
                    : std::pow(rand01FromSeed(ds ^ 0x11u), 0.85f);
                const float uAlong = isCrestCap
                    ? randFromSeed(ds ^ 0x12u, -0.68f, 0.68f)
                    : randFromSeed(ds ^ 0x12u, -1.04f, 1.04f);
                const float outSlope = std::pow(std::max(0.0f, 1.0f - uOut), 1.10f);
                const float sideFalloff = std::max(0.24f, 1.0f - 0.56f * uAlong * uAlong);
                const float slopeY = peakH * outSlope * sideFalloff;

                const bool isGirder = (d % 6 == 0) && (uOut < 0.78f);
                const bool isSlab = !isGirder && (isCrestCap || (d % 3 != 0));
                Vector3 sz{};
                SurfaceKind surf = SurfaceKind::Concrete;
                Color col = weatherColor(rubbleColorFromSeed(ds), ds ^ 0x3Cu, 0.85f);
                float pitch = 0.0f;
                float roll = 0.0f;
                if (isGirder) {
                    // Protruding twisted steel I-beam / rebar girder jutting out of the slope.
                    sz = Vector3{randFromSeed(ds ^ 0x21u, 0.26f, 0.44f),
                                 randFromSeed(ds ^ 0x22u, 0.26f, 0.44f),
                                 randFromSeed(ds ^ 0x23u, 3.0f, 5.6f)};
                    surf = SurfaceKind::Metal;
                    col = weatherColor(ColorHex(0x5a4c46), ds ^ 0x29u, 0.85f);
                    pitch = randFromSeed(ds ^ 0x24u, -0.52f, 0.52f);
                    roll = randFromSeed(ds ^ 0x25u, -0.40f, 0.40f);
                } else if (isSlab) {
                    // Tilted fractured concrete floor / wall slab resting along the talus slope.
                    sz = Vector3{randFromSeed(ds ^ 0x21u, 1.8f, 3.8f),
                                 randFromSeed(ds ^ 0x22u, 0.42f, 0.82f),
                                 randFromSeed(ds ^ 0x23u, 1.8f, 3.5f)};
                    surf = (d % 4 == 0) ? SurfaceKind::Brick : SurfaceKind::Concrete;
                    pitch = randFromSeed(ds ^ 0x24u, 0.26f, 0.58f);  // tilted down the slope
                    roll = randFromSeed(ds ^ 0x25u, -0.32f, 0.32f);
                } else {
                    // Angular masonry chunk clustering on the slopes & base skirt.
                    sz = Vector3{randFromSeed(ds ^ 0x21u, 1.2f, 2.7f),
                                 randFromSeed(ds ^ 0x22u, 0.95f, 2.15f),
                                 randFromSeed(ds ^ 0x23u, 1.2f, 2.5f)};
                    pitch = randFromSeed(ds ^ 0x24u, -0.34f, 0.34f);
                    roll = randFromSeed(ds ^ 0x25u, -0.34f, 0.34f);
                }
                const float outDist = kFoundationExtra * 0.25f + uOut * (outSpan + 1.8f) + 0.8f;
                const float alongDist = uAlong * (alongHalf + 1.4f);
                // Keep surface dressing nestled right onto the sloped talus surface.
                const float cy = std::max(sz.y * 0.42f,
                                          slopeY * randFromSeed(ds ^ 0x26u, 0.80f, 1.00f));
                const Vector3 dp = edgePoint(pe, alongDist, outDist, cy);
                const float dYaw = spec.yaw + pe.yaw + randFromSeed(ds ^ 0x27u, -0.58f, 0.58f);
                const int parentIdx = coreIndices[static_cast<size_t>(d) % coreIndices.size()];
                building.visualDecors.push_back(VisualDecor{
                    parentIdx, dp, sz, dYaw, pitch, roll, col, surf,
                    false, LightingSystem::kFaceAll, DecorShape::Box,
                    isSlab ? 0.94f : 0.86f});
            }
        }
    }

    // Store Mid-LOD architectural summary and generate decoupled visual-only
    // architectural decor (rooftop HVAC/tanks/antennas, facade AC units, corner
    // drainpipes, and exposed ruin rebar). Zero DamageSystem / Arena entries!
    building.primaryWallSurface = wallSurface;
    building.primaryWallColor = wallBaseColor;
    building.primaryAccentColor = futNeonColor;
    building.noLights = spec.noLights;
    building.localHalfX = bboxHalfX;
    building.localHalfZ = bboxHalfZ;

    if (floors > 0 && !building.pieces.empty()) {
        int topFloorPieceIdx = -1;
        std::vector<int> pillarIndices;
        std::vector<int> wallIndices;
        std::vector<int> windowIndices;
        std::vector<int> doorIndices;
        std::vector<int> roofEdgeIndices;
        for (int idx = 0; idx < static_cast<int>(building.pieces.size()); ++idx) {
            const BuildingPiece* p = building.pieces[static_cast<size_t>(idx)].get();
            if (!p) continue;
            if (p->type == PieceType::FloorPanel && p->floorIndex == floors - 1 &&
                topFloorPieceIdx < 0) {
                topFloorPieceIdx = idx;
            } else if (p->type == PieceType::Pillar) {
                pillarIndices.push_back(idx);
            } else if (p->type == PieceType::WallPanel) {
                wallIndices.push_back(idx);
            } else if (p->type == PieceType::WindowFrame) {
                windowIndices.push_back(idx);
            } else if (p->type == PieceType::DoorFrame) {
                doorIndices.push_back(idx);
            } else if (p->type == PieceType::RoofEdge) {
                roofEdgeIndices.push_back(idx);
            }
        }
        const int roofParent =
            topFloorPieceIdx >= 0 ? topFloorPieceIdx
                                  : (!pillarIndices.empty() ? pillarIndices.front() : 0);

        // 1. Rooftop mechanical detail on surviving roofs (HVAC chiller, water
        //    cistern on stilts, comms antenna mast + red beacon tip).
        if (roofSurvives && !spec.isLandmark) {
            const uint32_t dSeed = buildingSeed ^ 0x6100u;
            // Compact HVAC chiller + exhaust cowling
            const float hx = randFromSeed(dSeed ^ 0x11u, -bboxHalfX * 0.45f, bboxHalfX * 0.45f);
            const float hz = randFromSeed(dSeed ^ 0x12u, -bboxHalfZ * 0.45f, bboxHalfZ * 0.45f);
            if (pointInPolygon(poly, hx, hz)) {
                const Vector3 hCenter = localWorldPoint(spec.position, spec.yaw, hx, hz, roofTop + 0.55f);
                building.visualDecors.push_back(VisualDecor{
                    roofParent, hCenter, Vector3{1.9f, 1.1f, 1.35f},
                    spec.yaw, 0.0f, 0.0f, ColorHex(0x78828a),
                    SurfaceKind::FacadeTrim, false, LightingSystem::kFaceNoBottom});
                building.visualDecors.push_back(VisualDecor{
                    roofParent, Vector3{hCenter.x, roofTop + 1.24f, hCenter.z},
                    Vector3{1.45f, 0.28f, 0.95f}, spec.yaw, 0.0f, 0.0f,
                    ColorHex(0x4a525a), SurfaceKind::Metal, false,
                    LightingSystem::kFaceNoBottom});
            }
            // Rooftop true 8-sided cylindrical water tank + conical roof cap on 4 stilts
            if (!isFuturistic && randBoolFromSeed(dSeed ^ 0x20u, 0.50f)) {
                const float wx = -hx * 0.7f;
                const float wz = -hz * 0.7f;
                if (pointInPolygon(poly, wx, wz)) {
                    for (const float sx : {-0.55f, 0.55f}) {
                        for (const float sz : {-0.55f, 0.55f}) {
                            building.visualDecors.push_back(VisualDecor{
                                roofParent,
                                localWorldPoint(spec.position, spec.yaw, wx + sx, wz + sz, roofTop + 0.85f),
                                Vector3{0.14f, 1.7f, 0.14f}, spec.yaw, 0.0f, 0.0f,
                                ColorHex(0x464e56), SurfaceKind::Metal, false,
                                LightingSystem::kFaceNoBottom});
                        }
                    }
                    building.visualDecors.push_back(VisualDecor{
                        roofParent,
                        localWorldPoint(spec.position, spec.yaw, wx, wz, roofTop + 2.65f),
                        Vector3{1.95f, 1.95f, 1.95f}, spec.yaw, 0.0f, 0.0f,
                        ColorHex(0x8a7866), SurfaceKind::FacadeTrim, false,
                        LightingSystem::kFaceNoBottom, DecorShape::OctaPrism, 1.0f});
                    building.visualDecors.push_back(VisualDecor{
                        roofParent,
                        localWorldPoint(spec.position, spec.yaw, wx, wz, roofTop + 3.98f),
                        Vector3{2.15f, 0.72f, 2.15f}, spec.yaw, 0.0f, 0.0f,
                        ColorHex(0x5a5652), SurfaceKind::Metal, false,
                        LightingSystem::kFaceNoBottom, DecorShape::OctaPrism, 0.16f});
                }
            }
            // Futuristic/Hybrid rounded octagonal rooftop skylight cupola / radome!
            if (hasFuturisticPieces && randBoolFromSeed(dSeed ^ 0x28u, 0.75f)) {
                const float domeW = std::min(bboxHalfX, bboxHalfZ) * 0.65f;
                building.visualDecors.push_back(VisualDecor{
                    roofParent,
                    localWorldPoint(spec.position, spec.yaw, 0.0f, 0.0f, roofTop + 1.05f),
                    Vector3{domeW, 2.1f, domeW}, spec.yaw, 0.0f, 0.0f,
                    ColorHex(kColFutAlloy), SurfaceKind::FacadeTrim, false,
                    LightingSystem::kFaceNoBottom, DecorShape::OctaPrism, 0.62f});
                building.visualDecors.push_back(VisualDecor{
                    roofParent,
                    localWorldPoint(spec.position, spec.yaw, 0.0f, 0.0f, roofTop + 2.35f),
                    Vector3{domeW * 0.58f, 0.65f, domeW * 0.58f}, spec.yaw, 0.0f, 0.0f,
                    ColorHex(kColFutDark), SurfaceKind::Metal, false,
                    LightingSystem::kFaceNoBottom, DecorShape::OctaPrism, 0.28f});
            }
            // Cylindrical rooftop exhaust stack vent beside HVAC
            if (pointInPolygon(poly, hx + 1.4f, hz)) {
                building.visualDecors.push_back(VisualDecor{
                    roofParent,
                    localWorldPoint(spec.position, spec.yaw, hx + 1.4f, hz, roofTop + 0.95f),
                    Vector3{0.68f, 1.9f, 0.68f}, spec.yaw, 0.0f, 0.0f,
                    ColorHex(0x5e666e), SurfaceKind::Metal, false,
                    LightingSystem::kFaceNoBottom, DecorShape::OctaPrism, 0.85f});
            }
            // Communications antenna mast + crossbar + dim red warning beacon (~60% of roofs)
            if (randBoolFromSeed(dSeed ^ 0x30u, 0.60f)) {
                const float ax = randFromSeed(dSeed ^ 0x31u, -bboxHalfX * 0.55f, bboxHalfX * 0.55f);
                const float az = randFromSeed(dSeed ^ 0x32u, -bboxHalfZ * 0.55f, bboxHalfZ * 0.55f);
                if (pointInPolygon(poly, ax, az)) {
                    const float mastH = randFromSeed(dSeed ^ 0x33u, 3.2f, 5.8f);
                    building.visualDecors.push_back(VisualDecor{
                        roofParent,
                        localWorldPoint(spec.position, spec.yaw, ax, az, roofTop + mastH * 0.5f),
                        Vector3{0.12f, mastH, 0.12f}, spec.yaw, 0.0f, 0.0f,
                        ColorHex(0x5c646e), SurfaceKind::Metal, false,
                        LightingSystem::kFaceNoBottom});
                    building.visualDecors.push_back(VisualDecor{
                        roofParent,
                        localWorldPoint(spec.position, spec.yaw, ax, az, roofTop + mastH * 0.72f),
                        Vector3{1.35f, 0.09f, 0.09f}, spec.yaw + 0.4f, 0.0f, 0.0f,
                        ColorHex(0x6e7680), SurfaceKind::Metal, false,
                        LightingSystem::kFaceAll});
                    building.visualDecors.push_back(VisualDecor{
                        roofParent,
                        localWorldPoint(spec.position, spec.yaw, ax, az, roofTop + mastH + 0.14f),
                        Vector3{0.18f, 0.18f, 0.18f}, spec.yaw, 0.0f, 0.0f,
                        ColorHex(0xff3b2f), SurfaceKind::Default, true,
                        LightingSystem::kFaceAll});
                }
            }
        }

        // 2a. Bold 12-sided rounded bullnose corner columns + flared base
        //     plinths, multi-floor banded rings, and domed finial caps sheathing
        //     exterior corner pillars on ALL buildings (including the Landmark)
        //     so building silhouettes read with smooth rounded edges!
        if (floors >= 2) {
            const Color colTone =
                hasFuturisticPieces ? ColorHex(kColFutTrim) : wallTrimColor;
            const SurfaceKind colSurf =
                hasFuturisticPieces ? SurfaceKind::FacadeTrim
                                    : (brickFacade ? SurfaceKind::Concrete : SurfaceKind::FacadeTrim);
            for (size_t pi = 0; pi < pillarIndices.size(); ++pi) {
                const int pIdx = pillarIndices[pi];
                const BuildingPiece* pillar = building.pieces[static_cast<size_t>(pIdx)].get();
                if (!pillar) continue;
                // Skip interior landmark columns; wrap only exterior perimeter/corner piers.
                if (spec.isLandmark) {
                    const float dx = pillar->center.x - spec.position.x;
                    const float dz = pillar->center.z - spec.position.z;
                    const float distFromCenter = std::hypot(dx, dz);
                    if (distFromCenter < std::min(bboxHalfX, bboxHalfZ) * 0.85f) continue;
                }
                const float colH = pillar->half.y * 2.0f;
                const float colD = spec.isLandmark
                                       ? std::max(2.65f, pillar->half.x * 2.85f)
                                       : std::max(1.26f, pillar->half.x * 3.15f);
                // Smooth 12-sided rounded corner drum
                building.visualDecors.push_back(VisualDecor{
                    pIdx, pillar->center, Vector3{colD, colH, colD},
                    spec.yaw, 0.0f, 0.0f, colTone, colSurf, false,
                    LightingSystem::kFaceNoBottom, DecorShape::RoundColumn, 1.0f});
                // Tapered flared rounded base plinth collar at ground level
                building.visualDecors.push_back(VisualDecor{
                    pIdx, Vector3{pillar->center.x, foundH + 0.62f, pillar->center.z},
                    Vector3{colD * 1.32f, 1.24f, colD * 1.32f},
                    spec.yaw, 0.0f, 0.0f, ColorHex(0x666e76), SurfaceKind::FacadeTrim,
                    false, LightingSystem::kFaceNoBottom, DecorShape::RoundColumn, 0.78f});
                // Rounded decorative collar rings wrapping the corner every 2 floors
                const float colTopY = pillar->center.y + pillar->half.y;
                for (int rf = 2; rf < floors; rf += 2) {
                    const float ringY = foundH + static_cast<float>(rf) * floorH;
                    if (ringY >= colTopY - 0.8f) break;
                    building.visualDecors.push_back(VisualDecor{
                        pIdx, Vector3{pillar->center.x, ringY, pillar->center.z},
                        Vector3{colD * 1.18f, 0.34f, colD * 1.18f},
                        spec.yaw, 0.0f, 0.0f, ColorHex(0x5c646c), SurfaceKind::Metal,
                        false, LightingSystem::kFaceNoBottom, DecorShape::RoundColumn, 0.94f});
                }
                // Rounded capital collar + domed bullnose cap crowning the corner
                if (roofSurvives) {
                    const float capY = colTopY - 0.52f;
                    building.visualDecors.push_back(VisualDecor{
                        pIdx, Vector3{pillar->center.x, capY, pillar->center.z},
                        Vector3{colD * 1.26f, 0.82f, colD * 1.26f},
                        spec.yaw, 0.0f, 0.0f, ColorHex(0x5e666e), SurfaceKind::Metal,
                        false, LightingSystem::kFaceNoBottom, DecorShape::RoundColumn, 1.10f});
                    building.visualDecors.push_back(VisualDecor{
                        pIdx, Vector3{pillar->center.x, colTopY + 0.24f, pillar->center.z},
                        Vector3{colD * 1.12f, 0.52f, colD * 1.12f},
                        spec.yaw, 0.0f, 0.0f, colTone, SurfaceKind::FacadeTrim,
                        false, LightingSystem::kFaceNoBottom, DecorShape::RoundColumn, 0.26f});
                }
            }
        }

        // 2a-ii. Horizontal rounded bullnose parapet coping tubes crowning
        //        every surviving roof edge so horizontal rooflines are rounded!
        for (const int reIdx : roofEdgeIndices) {
            const BuildingPiece* re = building.pieces[static_cast<size_t>(reIdx)].get();
            if (!re || re->half.x < 1.0f) continue;
            const float copeD = spec.isLandmark ? 0.92f : 0.52f;
            building.visualDecors.push_back(VisualDecor{
                reIdx,
                Vector3{re->center.x, re->center.y + re->half.y + copeD * 0.24f, re->center.z},
                Vector3{re->half.x * 2.0f + 0.14f, copeD, copeD * 1.18f},
                re->yaw, 0.0f, 0.0f,
                hasFuturisticPieces ? ColorHex(kColFutTrim) : wallTrimColor,
                SurfaceKind::FacadeTrim, false, LightingSystem::kFaceAll,
                DecorShape::HorizCylinder, 1.0f});
        }

        // 2a-iii. Rich 3D Architectural Wall Panel Detailing (anchored to each
        //         WallPanel so destroying a wall removes its decor cleanly):
        //         recessed/framed FacadeTrim coffer plates with 512x512 normal
        //         relief, rounded horizontal cornice moldings, industrial vents,
        //         service pipes, bolted access hatches, and futuristic ribs!
        for (size_t wi = 0; wi < wallIndices.size(); ++wi) {
            const int wIdx = wallIndices[wi];
            const BuildingPiece* wall = building.pieces[static_cast<size_t>(wIdx)].get();
            if (!wall) continue;
            const float panelW = wall->half.x * 2.0f;
            const float panelH = wall->half.y * 2.0f;
            if (panelW < 0.95f || panelH < 1.5f) continue;

            // Exact outward wall normal (-Z in local piece frame) and tangent (+X).
            const Vector3 outN{-std::sin(wall->yaw), 0.0f, -std::cos(wall->yaw)};
            const Vector3 rightT{std::cos(wall->yaw), 0.0f, -std::sin(wall->yaw)};
            const uint32_t wSeed =
                buildingSeed ^ (0x7200u + static_cast<uint32_t>(wi) * 53u +
                                static_cast<uint32_t>(wall->floorIndex + 2) * 19u);

            // (1) Sculpted FacadeTrim architectural relief panel plate seated
            //     flush onto the exterior wall face (512x512 coffers/rivets/vents).
            const float plateW = panelW * 0.84f;
            const float plateH = panelH * 0.78f;
            const float plateDepth = spec.isLandmark ? 0.16f : 0.09f;
            const Vector3 platePos = Vector3Add(
                wall->center,
                Vector3Scale(outN, wall->half.z + plateDepth * 0.45f));
            const Color plateColor =
                hasFuturisticPieces
                    ? weatherColor(ColorHex(0x6c7d90), wSeed, 0.40f)
                    : weatherColor(ColorLerp(wall->baseColor, wallTrimColor, 0.48f),
                                   wSeed, 0.45f);
            building.visualDecors.push_back(VisualDecor{
                wIdx, platePos, Vector3{plateW, plateH, plateDepth},
                wall->yaw, 0.0f, 0.0f, plateColor, SurfaceKind::FacadeTrim,
                false, static_cast<uint8_t>(LightingSystem::kFaceAll & ~LightingSystem::kFacePosZ),
                DecorShape::Box, 1.0f});

            // (2) Rounded horizontal bullnose molding bar along the top edge of
            //     every alternating floor (and ground floor) so horizontal wall
            //     bands read as smooth sculpted cornices rather than sharp slabs!
            if (wall->floorIndex == 0 || wall->floorIndex % 2 == 1) {
                const float moldD = spec.isLandmark ? 0.36f : 0.22f;
                const Vector3 moldPos = Vector3Add(
                    Vector3{wall->center.x, wall->center.y + wall->half.y - moldD * 0.42f,
                            wall->center.z},
                    Vector3Scale(outN, wall->half.z + moldD * 0.42f));
                building.visualDecors.push_back(VisualDecor{
                    wIdx, moldPos, Vector3{panelW * 0.98f, moldD, moldD * 1.15f},
                    wall->yaw, 0.0f, 0.0f, wallTrimColor, SurfaceKind::FacadeTrim,
                    false, LightingSystem::kFaceAll, DecorShape::HorizCylinder, 1.0f});
            }

            // (3) Varied secondary architectural wall relief (cycled cleanly
            //     across panels so facades feel detailed and organic, not flat).
            const uint32_t motif = hash32(wSeed ^ 0x33u) % 4u;
            if (motif == 0u && panelW >= 1.35f) {
                // Rounded horizontal service / coolant pipe run with end brackets
                const float pipeD = spec.isLandmark ? 0.24f : 0.14f;
                const float pipeY = wall->center.y - wall->half.y * 0.56f;
                const Vector3 pipePos = Vector3Add(
                    Vector3{wall->center.x, pipeY, wall->center.z},
                    Vector3Scale(outN, wall->half.z + plateDepth + pipeD * 0.48f));
                building.visualDecors.push_back(VisualDecor{
                    wIdx, pipePos, Vector3{panelW * 0.80f, pipeD, pipeD},
                    wall->yaw, 0.0f, 0.0f,
                    hasFuturisticPieces ? ColorHex(0x52606e) : ColorHex(0x6e5648),
                    SurfaceKind::Metal, false, LightingSystem::kFaceAll,
                    DecorShape::HorizCylinder, 1.0f});
            } else if (motif == 1u && panelW >= 1.45f) {
                // Industrial wall louver exhaust grille with sloped rain hood
                const float vW = std::min(panelW * 0.56f, 1.35f);
                const float vH = std::min(panelH * 0.30f, 0.85f);
                const Vector3 ventPos = Vector3Add(
                    Vector3{wall->center.x, wall->center.y + wall->half.y * 0.16f,
                            wall->center.z},
                    Vector3Scale(outN, wall->half.z + plateDepth + 0.09f));
                building.visualDecors.push_back(VisualDecor{
                    wIdx, ventPos, Vector3{vW, vH, 0.18f},
                    wall->yaw, 0.0f, 0.0f, ColorHex(0x464e56),
                    SurfaceKind::FacadeTrim, false,
                    static_cast<uint8_t>(LightingSystem::kFaceAll & ~LightingSystem::kFacePosZ),
                    DecorShape::Box, 0.88f});
                // Protective upper louver brow
                const Vector3 browPos = Vector3Add(
                    Vector3{ventPos.x, ventPos.y + vH * 0.54f, ventPos.z},
                    Vector3Scale(outN, 0.06f));
                building.visualDecors.push_back(VisualDecor{
                    wIdx, browPos, Vector3{vW + 0.12f, 0.10f, 0.24f},
                    wall->yaw, 0.0f, 0.0f, ColorHex(0x363c42),
                    SurfaceKind::Metal, false, LightingSystem::kFaceAll,
                    DecorShape::Box, 0.65f});
            } else if (motif == 2u && panelW >= 1.25f) {
                // Twin beveled vertical architectural ribs flanking the panel bay
                const float ribOff = panelW * 0.36f;
                for (const float s : {-1.0f, 1.0f}) {
                    const Vector3 ribPos = Vector3Add(
                        Vector3Add(wall->center, Vector3Scale(rightT, s * ribOff)),
                        Vector3Scale(outN, wall->half.z + plateDepth + 0.06f));
                    building.visualDecors.push_back(VisualDecor{
                        wIdx, ribPos, Vector3{0.16f, plateH * 0.92f, 0.14f},
                        wall->yaw, 0.0f, 0.0f,
                        hasFuturisticPieces ? ColorHex(kColFutTrim) : wallTrimColor,
                        SurfaceKind::Metal, false,
                        static_cast<uint8_t>(LightingSystem::kFaceAll & ~LightingSystem::kFacePosZ),
                        DecorShape::Box, 0.72f});
                }
                if (hasFuturisticPieces) {
                    const Vector3 slitPos = Vector3Add(
                        Vector3{wall->center.x, wall->center.y + wall->half.y * 0.32f,
                                wall->center.z},
                        Vector3Scale(outN, wall->half.z + plateDepth + 0.05f));
                    building.visualDecors.push_back(VisualDecor{
                        wIdx, slitPos, Vector3{plateW * 0.48f, 0.07f, 0.05f},
                        wall->yaw, 0.0f, 0.0f, futNeonColor,
                        SurfaceKind::Default, true, LightingSystem::kFaceAll,
                        DecorShape::Box, 1.0f});
                }
            } else if (panelW >= 1.30f) {
                // Bolted metal utility access cabinet / reinforced armor plate
                const float cW = std::min(panelW * 0.46f, 1.10f);
                const float cH = std::min(panelH * 0.38f, 1.05f);
                const Vector3 cabPos = Vector3Add(
                    Vector3{wall->center.x, wall->center.y - wall->half.y * 0.12f,
                            wall->center.z},
                    Vector3Scale(outN, wall->half.z + plateDepth + 0.07f));
                building.visualDecors.push_back(VisualDecor{
                    wIdx, cabPos, Vector3{cW, cH, 0.15f},
                    wall->yaw, 0.0f, 0.0f,
                    hasFuturisticPieces ? ColorHex(kColFutDark) : ColorHex(0x5a626a),
                    SurfaceKind::Metal, false,
                    static_cast<uint8_t>(LightingSystem::kFaceAll & ~LightingSystem::kFacePosZ),
                    DecorShape::Box, 0.90f});
            }
        }

        // 2a-iv. Sculpted rounded window sill ledges & spandrel relief panels
        //        below every WindowFrame opening so window bays match the rich
        //        architectural wall panel relief!
        for (size_t wi = 0; wi < windowIndices.size(); ++wi) {
            const int wIdx = windowIndices[wi];
            const BuildingPiece* win = building.pieces[static_cast<size_t>(wIdx)].get();
            if (!win || win->half.x < 0.70f || win->half.y < 1.15f) continue;

            const Vector3 outN{-std::sin(win->yaw), 0.0f, -std::cos(win->yaw)};
            const float winW = win->half.x * 2.0f;
            const float openHalfY = win->half.y * 0.50f;
            const float sillY = win->center.y - openHalfY;
            const float spandrelH = win->half.y - openHalfY;

            // Smooth rounded horizontal bullnose sill directly under the window opening
            const float sillD = spec.isLandmark ? 0.32f : 0.20f;
            const Vector3 sillPos = Vector3Add(
                Vector3{win->center.x, sillY - sillD * 0.32f, win->center.z},
                Vector3Scale(outN, win->half.z + sillD * 0.42f));
            building.visualDecors.push_back(VisualDecor{
                wIdx, sillPos, Vector3{winW * 0.90f, sillD, sillD * 1.25f},
                win->yaw, 0.0f, 0.0f, wallTrimColor, SurfaceKind::FacadeTrim,
                false, LightingSystem::kFaceAll, DecorShape::HorizCylinder, 1.0f});

            // Detailed spandrel relief plate beneath the sill (breaks up flat spandrel wall)
            if (spandrelH >= 0.45f) {
                const Vector3 spPos = Vector3Add(
                    Vector3{win->center.x, win->center.y - win->half.y + spandrelH * 0.46f,
                            win->center.z},
                    Vector3Scale(outN, win->half.z + 0.045f));
                building.visualDecors.push_back(VisualDecor{
                    wIdx, spPos, Vector3{winW * 0.82f, spandrelH * 0.68f, 0.08f},
                    win->yaw, 0.0f, 0.0f,
                    ColorLerp(win->baseColor, wallTrimColor, 0.55f),
                    SurfaceKind::FacadeTrim, false,
                    static_cast<uint8_t>(LightingSystem::kFaceAll & ~LightingSystem::kFacePosZ),
                    DecorShape::Box, 1.0f});
            }
        }

        // 2b. Vertical corner utility conduits / drainpipes + clamping collars
        for (size_t pi = 0; pi < pillarIndices.size() && pi < 2; ++pi) {
            const int pIdx = pillarIndices[pi * 2 % pillarIndices.size()];
            const BuildingPiece* pillar = building.pieces[static_cast<size_t>(pIdx)].get();
            if (!pillar) continue;
            const Vector3 outDir = Vector3Normalize(
                Vector3{pillar->center.x - spec.position.x, 0.0f,
                        pillar->center.z - spec.position.z});
            const float pipeH = std::max(1.0f, pillar->half.y * 1.88f);
            const Vector3 pipePos{
                pillar->center.x + outDir.x * (pillar->half.x + 0.14f),
                pillar->center.y,
                pillar->center.z + outDir.z * (pillar->half.z + 0.14f)};
            building.visualDecors.push_back(VisualDecor{
                pIdx, pipePos, Vector3{0.16f, pipeH, 0.16f}, spec.yaw, 0.0f, 0.0f,
                ColorHex(0x4a525a), SurfaceKind::Metal, false,
                LightingSystem::kFaceNoBottom});
            const int collars = std::min(5, std::max(2, floors));
            for (int ci = 0; ci < collars; ++ci) {
                const float cy = foundH + (static_cast<float>(ci) + 0.5f) * floorH;
                if (cy >= pipePos.y + pipeH * 0.48f) break;
                building.visualDecors.push_back(VisualDecor{
                    pIdx, Vector3{pipePos.x, cy, pipePos.z},
                    Vector3{0.26f, 0.14f, 0.26f}, spec.yaw, 0.0f, 0.0f,
                    ColorHex(0x323840), SurfaceKind::Metal, false,
                    LightingSystem::kFaceAll});
            }
        }

        // 3. Exterior wall-mounted AC condenser boxes under select upper windows
        if (!isFuturistic && !spec.isLandmark) {
            for (size_t wi = 0; wi < windowIndices.size(); ++wi) {
                const int wIdx = windowIndices[wi];
                const BuildingPiece* win = building.pieces[static_cast<size_t>(wIdx)].get();
                if (!win || win->floorIndex <= 0) continue;
                const uint32_t acSeed = buildingSeed ^ (0x6400u + static_cast<uint32_t>(wi) * 43u);
                if (!randBoolFromSeed(acSeed, 0.24f)) continue;
                // Push slightly outward away from building center along window normal
                Vector3 outN{win->center.x - spec.position.x, 0.0f,
                             win->center.z - spec.position.z};
                const float len = std::hypot(outN.x, outN.z);
                if (len < 0.1f) continue;
                outN.x /= len;
                outN.z /= len;
                const Vector3 acPos{
                    win->center.x + outN.x * (win->half.z + 0.22f),
                    win->center.y - win->half.y * 0.58f,
                    win->center.z + outN.z * (win->half.z + 0.22f)};
                building.visualDecors.push_back(VisualDecor{
                    wIdx, acPos, Vector3{0.78f, 0.46f, 0.38f}, win->yaw, 0.0f, 0.0f,
                    weatherColor(ColorHex(0x8a9096), acSeed), SurfaceKind::FacadeTrim,
                    false, LightingSystem::kFaceAll});
            }
        }

        // 4. Beveled doorway entrance canopy + mechanical utility junction box
        if (!doorIndices.empty()) {
            const int dIdx = doorIndices.front();
            const BuildingPiece* door = building.pieces[static_cast<size_t>(dIdx)].get();
            if (door != nullptr) {
                const Vector3 right{std::cos(door->yaw), 0.0f, -std::sin(door->yaw)};
                const Vector3 out{door->center.x - spec.position.x, 0.0f,
                                  door->center.z - spec.position.z};
                const float olen = std::max(0.1f, std::hypot(out.x, out.z));
                const Vector3 outN{out.x / olen, 0.0f, out.z / olen};
                const Vector3 boxPos{
                    door->center.x + right.x * (door->half.x + 0.42f) + outN.x * 0.16f,
                    foundH + 1.35f,
                    door->center.z + right.z * (door->half.x + 0.42f) + outN.z * 0.16f};
                building.visualDecors.push_back(VisualDecor{
                    dIdx, boxPos, Vector3{0.48f, 0.64f, 0.24f}, door->yaw, 0.0f, 0.0f,
                    ColorHex(0x6e767c), SurfaceKind::FacadeTrim, false,
                    LightingSystem::kFaceAll});
                // Tapered architectural awning canopy projecting over entrance door
                const Vector3 canopyPos{
                    door->center.x + outN.x * (door->half.z + 0.72f),
                    door->center.y + door->half.y + 0.22f,
                    door->center.z + outN.z * (door->half.z + 0.72f)};
                building.visualDecors.push_back(VisualDecor{
                    dIdx, canopyPos, Vector3{door->half.x * 2.35f, 0.34f, 1.35f},
                    door->yaw, 0.0f, 0.0f,
                    hasFuturisticPieces ? ColorHex(kColFutDark) : ColorHex(0x5c646c),
                    SurfaceKind::FacadeTrim, false, LightingSystem::kFaceAll,
                    DecorShape::Box, 0.74f});
                // Slim twin cylindrical canopy support columns flanking the doorway
                for (const float sSide : {-1.0f, 1.0f}) {
                    const float strutH = door->half.y * 2.0f;
                    building.visualDecors.push_back(VisualDecor{
                        dIdx,
                        Vector3{canopyPos.x + right.x * (door->half.x * 1.08f * sSide),
                                foundH + strutH * 0.5f,
                                canopyPos.z + right.z * (door->half.x * 1.08f * sSide)},
                        Vector3{0.18f, strutH, 0.18f}, door->yaw, 0.0f, 0.0f,
                        ColorHex(0x4a525a), SurfaceKind::Metal, false,
                        LightingSystem::kFaceNoBottom, DecorShape::OctaPrism, 1.0f});
                }
            }
        }

        // 5. Protruding bent steel rebar rods on sheared / ruined tops
        if (!roofSurvives && !pillarIndices.empty()) {
            for (size_t pi = 0; pi < pillarIndices.size(); ++pi) {
                const int pIdx = pillarIndices[pi];
                const BuildingPiece* pillar = building.pieces[static_cast<size_t>(pIdx)].get();
                if (!pillar) continue;
                const float topY = pillar->center.y + pillar->half.y;
                for (int r = 0; r < 3; ++r) {
                    const uint32_t rSeed =
                        buildingSeed ^ (0x6800u + static_cast<uint32_t>(pi * 7 + r) * 59u);
                    const float rLen = randFromSeed(rSeed, 0.85f, 1.55f);
                    building.visualDecors.push_back(VisualDecor{
                        pIdx,
                        Vector3{pillar->center.x + randFromSeed(rSeed ^ 0x1u, -0.18f, 0.18f),
                                topY + rLen * 0.38f,
                                pillar->center.z + randFromSeed(rSeed ^ 0x2u, -0.18f, 0.18f)},
                        Vector3{0.055f, rLen, 0.055f},
                        randFromSeed(rSeed ^ 0x3u, 0.0f, 2.0f * PI),
                        randFromSeed(rSeed ^ 0x4u, -0.55f, 0.55f),
                        randFromSeed(rSeed ^ 0x5u, -0.55f, 0.55f),
                        ColorHex(0x4a3830), SurfaceKind::Metal, false,
                        LightingSystem::kFaceNoBottom});
                }
            }
        }
    }

    // Guarantee zero emissive visual decor when spec.noLights is requested.
    if (spec.noLights) {
        building.visualDecors.erase(
            std::remove_if(building.visualDecors.begin(), building.visualDecors.end(),
                           [](const VisualDecor& d) { return d.emissive; }),
            building.visualDecors.end());
    }

    // Wire exactly half of the building's fixtures (alternating in creation
    // order) to the occasional-flicker pattern.
    const int fixtureTotal = static_cast<int>(fixtures.size());
    for (int i = 0; i < fixtureTotal; ++i) {
        BuildingPiece* piece = fixtures[static_cast<size_t>(i)];
        const bool selected =
            (i % 2 == 0) && (i < fixtureTotal - 1 || fixtureTotal % 2 == 0);
        piece->flickers = selected;
        piece->flickerSeed =
            hash32(buildingSeed ^ (0x9100u + static_cast<uint32_t>(i) * 131u));
    }

    // Catastrophic fractured lean transformation: pivot every storey at or above
    // `leanHingeFloor` around the highway-facing edge so the half-destroyed tall
    // tower arches diagonally across the 4-lane highway and rests flush against
    // the opposing skyscraper!
    if (isLeaning && floors > 2) {
        const int hingeFloor = std::clamp(spec.leanHingeFloor, 1, std::max(1, floors - 2));
        const float leanDirSign = (spec.leanRoll < 0.0f) ? 1.0f : -1.0f;
        const float pivotX = spec.position.x + leanDirSign * bboxHalfX;
        const float pivotY = foundH + static_cast<float>(hingeFloor) * floorH;
        const float cosR = std::cos(spec.leanRoll);
        const float sinR = std::sin(spec.leanRoll);

        // Give the upper tilted shaft authentic war-torn battle damage (remove a
        // scatter of upper facade walls & windows + scorch near the fracture & crown).
        std::vector<char> pieceTilted(building.pieces.size(), 0);
        for (size_t pi = 0; pi < building.pieces.size(); ++pi) {
            BuildingPiece* piece = building.pieces[pi].get();
            if (!piece) continue;
            const bool aboveHinge =
                (piece->floorIndex >= hingeFloor) ||
                (piece->floorIndex < 0 && piece->center.y >= pivotY - 0.12f);
            if (!aboveHinge) continue;

            // Shear extra facade gaps in the top third of the leaning shaft so it
            // reads unmistakably as a heavily damaged half-destroyed skyscraper!
            if (piece->floorIndex >= floors - 5 &&
                (piece->type == PieceType::WallPanel ||
                 piece->type == PieceType::WindowGlass ||
                 piece->type == PieceType::WindowFrame ||
                 piece->type == PieceType::Cladding)) {
                const uint32_t dHash = hash32(buildingSeed ^ static_cast<uint32_t>(pi * 2654435761u));
                const float dropProb = (piece->floorIndex >= floors - 2) ? 0.58f : 0.28f;
                if (rand01FromSeed(dHash) < dropProb) {
                    piece->health = 0.0f;
                    piece->scorch = 0.45f;
                    continue;
                }
            }

            const float dx = piece->center.x - pivotX;
            const float dy = piece->center.y - pivotY;
            piece->center.x = pivotX + dx * cosR - dy * sinR;
            piece->center.y = pivotY + dx * sinR + dy * cosR;
            piece->fallRoll  += spec.leanRoll * std::cos(piece->yaw);
            piece->fallPitch -= spec.leanRoll * std::sin(piece->yaw);
            pieceTilted[pi] = 1;

            // Subtle blast scorching near the hinge fracture and upper impact crown.
            if (piece->floorIndex == hingeFloor || piece->floorIndex >= floors - 3) {
                piece->scorch = std::min(piece->scorch, 0.72f);
                piece->baseScorch = piece->scorch;
            }
        }

        // Remove dead sheared pieces cleanly before rotating anchored visual decors.
        for (VisualDecor& d : building.visualDecors) {
            const bool parentMoved =
                d.parentPieceIndex >= 0 &&
                static_cast<size_t>(d.parentPieceIndex) < pieceTilted.size() &&
                pieceTilted[static_cast<size_t>(d.parentPieceIndex)] != 0;
            if (!parentMoved && d.center.y < pivotY - 0.12f) continue;
            if (d.parentPieceIndex >= 0 &&
                static_cast<size_t>(d.parentPieceIndex) < building.pieces.size() &&
                building.pieces[static_cast<size_t>(d.parentPieceIndex)]->health <= 0.0f) {
                d.size = Vector3{0.0f, 0.0f, 0.0f};
                continue;
            }
            const float dx = d.center.x - pivotX;
            const float dy = d.center.y - pivotY;
            d.center.x = pivotX + dx * cosR - dy * sinR;
            d.center.y = pivotY + dx * sinR + dy * cosR;
            d.roll  += spec.leanRoll * std::cos(d.yaw);
            d.pitch -= spec.leanRoll * std::sin(d.yaw);
        }

        // Add jagged concrete fracture rubble & bent steel beams at the hinge collar
        // (tension crack on the outer side of the bend at y ~ pivotY) and crushed
        // impact debris right where the crown leans into the opposite skyscraper!
        const float outerBendX = spec.position.x - leanDirSign * (bboxHalfX * 0.45f);
        addRubbleMound(building, damageSystem, buildingSeed ^ 0x7A10u,
                       Vector3{outerBendX, pivotY - 0.6f, spec.position.z},
                       pivotY - 0.9f, 5.2f, bboxHalfZ * 0.85f, 3.6f, 10, hingeFloor);
        const float shaftH = static_cast<float>(floors - hingeFloor) * floorH;
        const float impactX = pivotX - shaftH * sinR;
        const float impactY = pivotY + shaftH * cosR;
        addRubbleMound(building, damageSystem, buildingSeed ^ 0x7A20u,
                       Vector3{impactX, impactY - 1.2f, spec.position.z},
                       impactY - 2.0f, 3.4f, bboxHalfZ * 0.82f, 3.8f, 9, floors - 1);
    }

    // World-space AABB (padded) used for LOS / cover broadphase rejects.
    float bMinX = 1e30f, bMaxX = -1e30f, bMinY = 0.0f, bMaxY = 0.0f;
    float bMinZ = 1e30f, bMaxZ = -1e30f;
    for (const auto& piece : building.pieces) {
        if (!piece || piece->health <= 0.0f) continue;
        const float c = std::fabs(std::cos(piece->yaw));
        const float s = std::fabs(std::sin(piece->yaw));
        const float cp = std::fabs(std::cos(piece->fallPitch));
        const float sp = std::fabs(std::sin(piece->fallPitch));
        const float cr = std::fabs(std::cos(piece->fallRoll));
        const float sr = std::fabs(std::sin(piece->fallRoll));
        const float rHx = cr * piece->half.x + sr * piece->half.y;
        const float rHy = sr * piece->half.x + cr * (cp * piece->half.y + sp * piece->half.z);
        const float rHz = sp * piece->half.y + cp * piece->half.z;
        const float hx = c * rHx + s * rHz;
        const float hz = s * rHx + c * rHz;
        const float hy = rHy;
        bMinX = std::min(bMinX, piece->center.x - hx);
        bMaxX = std::max(bMaxX, piece->center.x + hx);
        bMinY = std::min(bMinY, piece->center.y - hy);
        bMaxY = std::max(bMaxY, piece->center.y + hy);
        bMinZ = std::min(bMinZ, piece->center.z - hz);
        bMaxZ = std::max(bMaxZ, piece->center.z + hz);
    }
    building.boundsMin = Vector3{bMinX - 0.5f, std::max(0.0f, bMinY - 0.5f), bMinZ - 0.5f};
    building.boundsMax = Vector3{bMaxX + 0.5f, bMaxY + 0.5f, bMaxZ + 0.5f};

    return building;
}

Building createBuilding(const Vector3& position, DamageSystem& damageSystem, int seed,
                        BuildingDecay decay) {
    BuildingSpec spec;
    spec.position = position;
    spec.yaw = 0.0f;
    spec.shape = BuildingShape::Square;
    spec.variant = 0;
    spec.seed = seed;
    spec.decay = decay;
    spec.floorsOverride = 0;
    return createBuilding(spec, damageSystem);
}

void createBuildingsRangeParallel(const std::vector<BuildingSpec>& specs,
                                  size_t startIdx, size_t endIdx,
                                  DamageSystem& damageSystem,
                                  std::vector<Building>& out) {
    if (startIdx >= endIdx || startIdx >= specs.size()) return;
    endIdx = std::min(endIdx, specs.size());
    const size_t count = endIdx - startIdx;
    if (count < 8) {
        for (size_t i = startIdx; i < endIdx; ++i) {
            out.push_back(createBuilding(specs[i], damageSystem));
        }
        return;
    }

    const size_t hw = std::max<size_t>(2, std::min<size_t>(4, std::thread::hardware_concurrency()));
    const size_t workerCount = std::min(hw, count);
    std::vector<Building> batch(count);

    auto runSlice = [&](size_t s0, size_t s1) {
        struct DeferGuard {
            bool prev;
            DeferGuard() : prev(gDeferDamageRegister) { gDeferDamageRegister = true; }
            ~DeferGuard() { gDeferDamageRegister = prev; }
        } guard;
        DamageSystem dummyDamage;
        for (size_t k = s0; k < s1; ++k) {
            batch[k] = createBuilding(specs[startIdx + k], dummyDamage);
        }
    };

    std::vector<std::future<void>> futures;
    futures.reserve(workerCount - 1);
    const size_t chunk = (count + workerCount - 1) / workerCount;
    for (size_t w = 1; w < workerCount; ++w) {
        const size_t s0 = w * chunk;
        const size_t s1 = std::min(count, s0 + chunk);
        if (s0 < s1) {
            futures.push_back(std::async(std::launch::async, runSlice, s0, s1));
        }
    }
    runSlice(0, std::min(count, chunk));
    for (auto& f : futures) f.get();

    size_t totalPieces = 0;
    for (const Building& b : batch) totalPieces += b.pieces.size();
    damageSystem.reserveAdditional(totalPieces);
    for (Building& b : batch) {
        for (const auto& piece : b.pieces) {
            if (piece) damageSystem.registerEntity(*piece);
        }
        out.push_back(std::move(b));
    }
}

// --- Street props ----------------------------------------------------------------

namespace {

/** One wrecked-car paint job (some burnt out). */
Color carPaintFromSeed(uint32_t seed) {
    static constexpr unsigned int kPaints[6] = {
        0x7a3b30,  // rust red
        0x3f625f,  // faded teal
        0x6a6d70,  // primer grey
        0x8f8262,  // dusty sand
        0x3a4a63,  // tired blue
        0x26262a,  // burnt shell
    };
    return ColorHex(kPaints[hash32(seed) % 6u]);
}

/** Grey spread for rock chunks. */
Color rockColorFromSeed(uint32_t seed) {
    const unsigned int shades[3] = {0x555a5e, 0x494e52, 0x606569};
    return ColorHex(shades[hash32(seed ^ 0x51u) % 3u]);
}

}  // namespace

Building makePropsBuilding(const std::vector<PropSpec>& props,
                           DamageSystem& damageSystem) {
    Building building;
    building.allowSilhouette = false;   // spans the district: never one box
    building.silhouetteValid = false;

    const auto add = [&](PieceType type, const Vector3& center, const Vector3& size,
                         float yaw, float pitch, float roll, const Color& color,
                         unsigned int seed) {
        BuildingPiece* piece =
            addBuildingPiece(building, damageSystem, type, -1, center, size, yaw, color);
        if (piece != nullptr) {
            piece->fallPitch = pitch;
            piece->fallRoll = roll;
        }
        return piece;
    };

    for (const PropSpec& prop : props) {
        const Vector3& at = prop.position;
        const float s = std::max(0.3f, prop.scale);
        const uint32_t seed = prop.seed != 0 ? prop.seed : 0x9e37u;

        switch (prop.kind) {
            case PropSpec::Kind::Footpath: {
                add(PieceType::Footpath, Vector3{at.x, 0.035f, at.z},
                    Vector3{4.0f * s, 0.06f, 1.15f}, prop.yaw, 0.0f, 0.0f,
                    weatherColor(ColorHex(kColFootpath), seed), seed);
                break;
            }
            case PropSpec::Kind::RoadMarking: {
                add(PieceType::RoadMarking, Vector3{at.x, 0.045f, at.z},
                    Vector3{2.6f * s, 0.04f, 0.28f}, prop.yaw, 0.0f, 0.0f,
                    weatherColor(ColorHex(kColRoadMarking), seed, 0.6f), seed);
                break;
            }
            case PropSpec::Kind::Crater: {
                // Charred slab pair (offset rotations fake an irregular rim)
                // plus a scatter of fused debris around the edge.
                add(PieceType::Crater, Vector3{at.x, 0.04f, at.z},
                    Vector3{3.4f * s, 0.05f, 3.0f * s}, prop.yaw, 0.0f, 0.0f,
                    weatherColor(ColorHex(kColCrater), seed), seed);
                add(PieceType::Crater, Vector3{at.x, 0.045f, at.z},
                    Vector3{2.6f * s, 0.05f, 3.4f * s}, prop.yaw + 0.42f, 0.0f, 0.0f,
                    weatherColor(ColorHex(kColCrater), seed ^ 0x7Au), seed ^ 0x7Au);
                const int chunks = 5 + static_cast<int>(randFromSeed(seed, 0.0f, 3.9f));
                for (int i = 0; i < chunks; ++i) {
                    const uint32_t cs = hash32(seed ^ (0x51u + static_cast<uint32_t>(i) * 37u));
                    const float angle = randFromSeed(cs, 0.0f, 2.0f * PI);
                    const float radius = randFromSeed(cs ^ 0x11u, 1.6f, 2.3f) * s;
                    const float size = randFromSeed(cs ^ 0x22u, 0.2f, 0.5f) * s;
                    add(PieceType::Crater,
                        Vector3{at.x + std::cos(angle) * radius, size * 0.4f,
                                at.z + std::sin(angle) * radius},
                        Vector3{size * 1.6f, size, size}, randFromSeed(cs, 0.0f, PI),
                        randFromSeed(cs ^ 0x33u, -0.4f, 0.4f),
                        randFromSeed(cs ^ 0x44u, -0.4f, 0.4f),
                        weatherColor(ColorHex(0x2c2a28), cs), cs);
                }
                break;
            }
            case PropSpec::Kind::Rock: {
                const Color rock = weatherColor(rockColorFromSeed(seed), seed);
                const float w = (0.7f + randFromSeed(seed, 0.0f, 0.9f)) * s;
                const float h = (0.45f + randFromSeed(seed ^ 0x21u, 0.0f, 0.7f)) * s;
                const float d = (0.6f + randFromSeed(seed ^ 0x31u, 0.0f, 0.8f)) * s;
                add(PieceType::Rock, Vector3{at.x, h * 0.5f + 0.02f, at.z},
                    Vector3{w, h, d}, randFromSeed(seed, 0.0f, PI),
                    randFromSeed(seed ^ 0x41u, -0.15f, 0.15f),
                    randFromSeed(seed ^ 0x42u, -0.15f, 0.15f), rock, seed);
                if (randBoolFromSeed(seed ^ 0x5u, 0.45f)) {
                    // A smaller chunk resting against the main stone.
                    const uint32_t cs = hash32(seed ^ 0x99u);
                    const float sw = w * randFromSeed(cs, 0.35f, 0.55f);
                    add(PieceType::Rock,
                        Vector3{at.x + std::cos(prop.yaw + 1.1f) * w * 0.55f,
                                h * 0.3f + 0.02f,
                                at.z + std::sin(prop.yaw + 1.1f) * w * 0.55f},
                        Vector3{sw, h * 0.6f, sw},
                        randFromSeed(cs, 0.0f, PI), 0.0f,
                        randFromSeed(cs ^ 0x7u, -0.2f, 0.2f),
                        weatherColor(rockColorFromSeed(cs), cs), cs);
                }
                break;
            }
            case PropSpec::Kind::DeadTree: {
                const Color bark = weatherColor(ColorHex(kColDeadTree), seed);
                const float trunkH = (2.8f + randFromSeed(seed, 0.0f, 1.4f)) * s;
                const float lean = randFromSeed(seed ^ 0x61u, -0.12f, 0.12f);
                add(PieceType::DeadTree, Vector3{at.x, trunkH * 0.5f, at.z},
                    Vector3{0.5f * s, trunkH, 0.5f * s}, prop.yaw, lean,
                    randFromSeed(seed ^ 0x62u, -0.12f, 0.12f), bark, seed);
                // Snapped branches around the upper trunk.
                const int branches = 3 + static_cast<int>(randFromSeed(seed, 0.0f, 2.9f));
                for (int i = 0; i < branches; ++i) {
                    const uint32_t bs = hash32(seed ^ (0x71u + static_cast<uint32_t>(i) * 53u));
                    const float angle = randFromSeed(bs, 0.0f, 2.0f * PI);
                    const float height =
                        trunkH * randFromSeed(bs ^ 0x11u, 0.45f, 0.85f);
                    const float len = (0.9f + randFromSeed(bs ^ 0x22u, 0.0f, 1.0f)) * s;
                    const float droop = randFromSeed(bs ^ 0x33u, 0.25f, 0.9f);
                    add(PieceType::DeadTree,
                        Vector3{at.x + std::sin(angle) * len * 0.42f * s, height,
                                at.z + std::cos(angle) * len * 0.42f * s},
                        Vector3{len, 0.13f * s, 0.13f * s}, angle, -droop, 0.0f,
                        weatherColor(bark, bs), bs);
                }
                break;
            }
            case PropSpec::Kind::CarWreck: {
                const Color paint = weatherColor(carPaintFromSeed(seed), seed, 0.5f);
                const bool overturned = std::fabs(prop.pitch) > 1.0f;
                const float bodyW = 4.3f * s;
                const float bodyH = 1.0f * s;
                const float bodyD = 1.8f * s;
                const float bodyY = overturned ? bodyD * 0.5f + 0.06f : bodyH * 0.5f + 0.12f;
                add(PieceType::CarWreck, Vector3{at.x, bodyY, at.z},
                    Vector3{bodyW, bodyH, bodyD}, prop.yaw, prop.pitch, prop.roll,
                    paint, seed);
                if (randBoolFromSeed(seed ^ 0x9u, 0.65f)) {
                    // Cabin: still on the car, or blasted loose beside it.
                    const bool cabinLoose = randBoolFromSeed(seed ^ 0xAu, 0.35f);
                    const Vector3 cabinSize{1.9f * s, 0.8f * s, 1.6f * s};
                    if (overturned) {
                        const float side = prop.pitch > 0.0f ? -1.0f : 1.0f;
                        const Vector3 lateral{std::cos(prop.yaw) * 1.25f * s * side, 0.0f,
                                              -std::sin(prop.yaw) * 1.25f * s * side};
                        add(PieceType::CarWreck,
                            Vector3{at.x + lateral.x, cabinSize.y * 0.5f + 0.06f,
                                    at.z + lateral.z},
                            cabinSize, prop.yaw + 0.3f, 0.0f,
                            randFromSeed(seed ^ 0xBu, -0.2f, 0.2f),
                            weatherColor(paint, seed ^ 0xCu), seed ^ 0xCu);
                    } else if (cabinLoose) {
                        add(PieceType::CarWreck,
                            Vector3{at.x + std::sin(prop.yaw + 1.4f) * 2.2f * s,
                                    cabinSize.y * 0.5f + 0.06f,
                                    at.z + std::cos(prop.yaw + 1.4f) * 2.2f * s},
                            cabinSize, prop.yaw + randFromSeed(seed, -0.8f, 0.8f), 0.0f,
                            randFromSeed(seed ^ 0xDu, -0.25f, 0.25f),
                            weatherColor(paint, seed ^ 0xEu), seed ^ 0xEu);
                    } else {
                        const Vector3 back = Vector3RotateByAxisAngle(
                            Vector3{-0.5f * s, 0.0f, 0.0f}, Vector3{0.0f, 1.0f, 0.0f},
                            prop.yaw);
                        add(PieceType::CarWreck,
                            Vector3{at.x + back.x, bodyH + cabinSize.y * 0.5f + 0.1f,
                                    at.z + back.z},
                            cabinSize, prop.yaw, prop.pitch * 0.4f, prop.roll * 0.4f,
                            weatherColor(paint, seed ^ 0xEu), seed ^ 0xEu);
                    }
                }
                break;
            }
            case PropSpec::Kind::Container: {
                // Weathered steel shipping container (tactical cover in open
                // industrial/sandy lots) with recessed end ribs.
                static constexpr unsigned int kContainerPaints[5] = {
                    0x9e5044,  // rusted red
                    0x4c7484,  // faded marine blue
                    0x768468,  // olive cargo
                    0xa68e5e,  // sun-bleached ochre
                    0x787e84,  // weathered grey
                };
                const Color paint = weatherColor(
                    ColorHex(kContainerPaints[hash32(seed) % 5u]), seed, 0.35f);
                const float w = 6.2f * s;
                const float h = 2.6f * s;
                const float d = 2.5f * s;
                add(PieceType::Container, Vector3{at.x, h * 0.5f, at.z},
                    Vector3{w, h, d}, prop.yaw, prop.pitch, prop.roll, paint, seed);
                break;
            }
            case PropSpec::Kind::Barrier: {
                // Tapered concrete jersey barrier (roadblock / lot divider).
                BuildingPiece* b = add(
                    PieceType::Barrier, Vector3{at.x, 0.55f * s, at.z},
                    Vector3{3.6f * s, 1.1f * s, 0.85f * s}, prop.yaw, 0.0f, 0.0f,
                    weatherColor(ColorHex(kColBarrier), seed, 0.4f), seed);
                if (b != nullptr) b->taper = 0.48f;
                break;
            }
        }
    }

    // World-space AABB (padded), matching createBuilding's pass — draw()
    // needs it for frustum culling and the LOD tier.
    float bMinX = 1e30f, bMaxX = -1e30f, bMinY = 0.0f, bMaxY = 0.0f;
    float bMinZ = 1e30f, bMaxZ = -1e30f;
    for (const auto& piece : building.pieces) {
        if (!piece) continue;
        const float c = std::fabs(std::cos(piece->yaw));
        const float sn = std::fabs(std::sin(piece->yaw));
        const float hx = c * piece->half.x + sn * piece->half.z;
        const float hz = sn * piece->half.x + c * piece->half.z;
        const float cp = std::fabs(std::cos(piece->fallPitch));
        const float sp = std::fabs(std::sin(piece->fallPitch));
        const float hy = cp * piece->half.y + sp * piece->half.z;
        bMinX = std::min(bMinX, piece->center.x - hx);
        bMaxX = std::max(bMaxX, piece->center.x + hx);
        bMinY = std::min(bMinY, piece->center.y - hy);
        bMaxY = std::max(bMaxY, piece->center.y + hy);
        bMinZ = std::min(bMinZ, piece->center.z - hz);
        bMaxZ = std::max(bMaxZ, piece->center.z + hz);
    }
    building.boundsMin = Vector3{bMinX - 0.5f, std::max(0.0f, bMinY - 0.5f), bMinZ - 0.5f};
    building.boundsMax = Vector3{bMaxX + 0.5f, bMaxY + 0.5f, bMaxZ + 0.5f};
    building.origin = Vector3Scale(Vector3Add(building.boundsMin, building.boundsMax), 0.5f);
    return building;
}

Building makeSkyBridgesBuilding(const std::vector<SkyBridgeSpec>& bridges,
                                DamageSystem& damageSystem) {
    Building building;
    building.allowSilhouette = false;
    building.silhouetteValid = false;
    building.floors = 0;
    building.plannedFloors = 0;
    building.decay = BuildingDecay::None;
    building.style = BuildingStyle::Futuristic;
    if (bridges.empty()) return building;

    building.pieces.reserve(bridges.size() * 44u);
    building.visualDecors.reserve(bridges.size() * 40u);

    const Color girderSteel = ColorHex(0x3a4452);
    const Color deckConc    = ColorHex(0x7c848e);
    const Color trimCol     = ColorHex(0x505c6c);
    const Color roofCol     = ColorHex(0x424d5c);
    const Color glassTint   = ColorHex(0x5a8ca6, 108);
    static constexpr unsigned int kBridgeAccents[4] = {
        0x38e4ffu, 0xffa838u, 0x3ef2a8u, 0x5ca4ffu};

    for (size_t bi = 0; bi < bridges.size(); ++bi) {
        const SkyBridgeSpec& br = bridges[bi];
        const float dx = br.end.x - br.start.x;
        const float dz = br.end.z - br.start.z;
        const float span = std::hypot(dx, dz);
        if (span < 4.0f) continue;

        const float yaw = std::atan2(dz, dx);  // local +X runs along span start->end
        const float cosY = std::cos(yaw);
        const float sinY = std::sin(yaw);
        const Vector3 mid{(br.start.x + br.end.x) * 0.5f,
                          (br.start.y + br.end.y) * 0.5f,
                          (br.start.z + br.end.z) * 0.5f};
        const float w = br.width;
        const float h = br.height;
        const uint32_t bSeed = br.seed ? br.seed : (0x5B00u + static_cast<uint32_t>(bi) * 977u);
        const Color accentCol = ColorHex(kBridgeAccents[bi % 4u]);

        // Transform local bridge offset (lx along span, ly above deck bottom, lz across width)
        const auto toWorld = [&](float lx, float ly, float lz) {
            return Vector3{
                mid.x + lx * cosY - lz * sinY,
                mid.y + ly,
                mid.z + lx * sinY + lz * cosY};
        };

        // 1. Segmented structural deck slabs (FloorPanels -> shootable & walkable if jump-jetted onto!)
        const int bays = std::clamp(static_cast<int>(std::round(span / 6.2f)), 4, 8);
        const float bayLen = span / static_cast<float>(bays);
        int deckAnchorIdx = -1;
        for (int s = 0; s < bays; ++s) {
            const float lx = -span * 0.5f + (static_cast<float>(s) + 0.5f) * bayLen;
            // Heavy underside steel box-girder + concrete walking deck
            BuildingPiece* deck = addBuildingPiece(
                building, damageSystem, PieceType::FloorPanel, -1,
                toWorld(lx, 0.45f, 0.0f), Vector3{bayLen - 0.08f, 0.90f, w},
                -yaw, deckConc);
            if (deck != nullptr) {
                deck->surfaceOverride = SurfaceKind::Metal;
                deck->maxHealth = 120.0f;
                deck->health = 120.0f;
                if (br.damaged && s == bays / 2) {
                    deck->scorch = 0.62f;
                    deck->baseScorch = 0.62f;
                }
                if (deckAnchorIdx < 0) {
                    deckAnchorIdx = static_cast<int>(building.pieces.size()) - 1;
                }
            }
            // Armored roof canopy slab above each bay
            const bool roofMissing = br.damaged && (s == bays / 2);
            if (!roofMissing) {
                BuildingPiece* roof = addBuildingPiece(
                    building, damageSystem, PieceType::FloorPanel, -1,
                    toWorld(lx, h + 0.35f, 0.0f), Vector3{bayLen - 0.06f, 0.68f, w + 0.55f},
                    -yaw, roofCol);
                if (roof != nullptr) {
                    roof->surfaceOverride = SurfaceKind::FacadeTrim;
                    roof->maxHealth = 95.0f;
                    roof->health = 95.0f;
                }
            }

            // 2. Side lower armored spandrel wall, upper fascia beam, vertical mullions & glazing
            for (const float side : {-1.0f, 1.0f}) {
                const float sideZ = side * (w * 0.5f - 0.20f);
                // Lower armored knee-wall spandrel
                BuildingPiece* spandrel = addBuildingPiece(
                    building, damageSystem, PieceType::WallPanel, -1,
                    toWorld(lx, 1.35f, sideZ), Vector3{bayLen - 0.10f, 0.95f, 0.40f},
                    -yaw, girderSteel);
                if (spandrel != nullptr) {
                    spandrel->surfaceOverride = SurfaceKind::Metal;
                    spandrel->maxHealth = 90.0f;
                    spandrel->health = 90.0f;
                }
                // Panoramic observation window glass (skip center bay on battle-damaged bridges!)
                const bool glassBroken =
                    br.damaged && (s == bays / 2 || (s == bays / 2 - 1 && side > 0.0f));
                if (!glassBroken) {
                    BuildingPiece* glass = addBuildingPiece(
                        building, damageSystem, PieceType::WindowGlass, -1,
                        toWorld(lx, 2.75f, sideZ), Vector3{bayLen - 0.55f, 1.85f, 0.14f},
                        -yaw, glassTint);
                    if (glass != nullptr) {
                        glass->maxHealth = 22.0f;
                        glass->health = 22.0f;
                    }
                }
            }
        }

        // 3. Structural rib portal frames every bay + underslung diagonal steel V-trusses
        //    + tapered concrete/steel wall anchor corbels at both skyscraper junctions!
        const int anchorIdx = std::max(0, deckAnchorIdx);
        for (int r = 0; r <= bays; ++r) {
            const float lx = -span * 0.5f + static_cast<float>(r) * bayLen;
            for (const float side : {-1.0f, 1.0f}) {
                const float sideZ = side * (w * 0.5f - 0.14f);
                // Vertical structural steel mullion rib
                building.visualDecors.push_back(VisualDecor{
                    anchorIdx, toWorld(lx, h * 0.52f, sideZ),
                    Vector3{0.46f, h + 0.55f, 0.54f}, -yaw, 0.0f, 0.0f,
                    trimCol, SurfaceKind::FacadeTrim, false, LightingSystem::kFaceAll});
            }
            // Overhead exterior portal arch rib across the roof
            if (!br.damaged || r != bays / 2) {
                building.visualDecors.push_back(VisualDecor{
                    anchorIdx, toWorld(lx, h + 0.80f, 0.0f),
                    Vector3{0.52f, 0.44f, w + 0.85f}, -yaw, 0.0f, 0.0f,
                    girderSteel, SurfaceKind::Metal, false, LightingSystem::kFaceAll});
            }
            // Underslung diagonal steel V-truss cross-braces beneath each bay
            if (r < bays) {
                const float midBayX = lx + bayLen * 0.5f;
                for (const float side : {-1.0f, 1.0f}) {
                    const float trussZ = side * (w * 0.38f);
                    building.visualDecors.push_back(VisualDecor{
                        anchorIdx, toWorld(midBayX - bayLen * 0.24f, -0.75f, trussZ),
                        Vector3{0.34f, 2.35f, 0.34f}, -yaw, 0.0f, 0.62f,
                        girderSteel, SurfaceKind::Metal, false, LightingSystem::kFaceAll});
                    building.visualDecors.push_back(VisualDecor{
                        anchorIdx, toWorld(midBayX + bayLen * 0.24f, -0.75f, trussZ),
                        Vector3{0.34f, 2.35f, 0.34f}, -yaw, 0.0f, -0.62f,
                        girderSteel, SurfaceKind::Metal, false, LightingSystem::kFaceAll});
                }
            }
        }
        // Underslung twin longitudinal lower chord girders + recessed EmissivePanel accent light bars
        for (const float side : {-1.0f, 1.0f}) {
            building.visualDecors.push_back(VisualDecor{
                anchorIdx, toWorld(0.0f, -1.62f, side * (w * 0.38f)),
                Vector3{span - 1.2f, 0.44f, 0.46f}, -yaw, 0.0f, 0.0f,
                girderSteel, SurfaceKind::Metal, false, LightingSystem::kFaceAll});
            // Subtle segmented armored architectural lighting trim along the lower side fascia
            if (!br.damaged) {
                building.visualDecors.push_back(VisualDecor{
                    anchorIdx, toWorld(0.0f, 0.52f, side * (w * 0.5f + 0.08f)),
                    Vector3{span - 3.6f, 0.24f, 0.14f}, -yaw, 0.0f, 0.0f,
                    Color{accentCol.r, accentCol.g, accentCol.b, 0},
                    SurfaceKind::EmissivePanel, true, LightingSystem::kFaceAll});
            }
        }
        // Heavy tapered structural anchor corbel brackets bolting each end into the skyscrapers
        for (const float endSign : {-1.0f, 1.0f}) {
            const float endX = endSign * (span * 0.5f - 1.6f);
            building.visualDecors.push_back(VisualDecor{
                anchorIdx, toWorld(endX, -1.85f, 0.0f),
                Vector3{3.6f, 3.6f, w + 0.4f}, -yaw, 0.0f, endSign * 0.45f,
                trimCol, SurfaceKind::Concrete, false, LightingSystem::kFaceAll});
        }
        (void)bSeed;
    }

    float bMinX = 1e30f, bMaxX = -1e30f, bMinY = 1e30f, bMaxY = -1e30f;
    float bMinZ = 1e30f, bMaxZ = -1e30f;
    for (const auto& piece : building.pieces) {
        if (!piece) continue;
        const float c = std::fabs(std::cos(piece->yaw));
        const float sn = std::fabs(std::sin(piece->yaw));
        const float hx = c * piece->half.x + sn * piece->half.z;
        const float hz = sn * piece->half.x + c * piece->half.z;
        bMinX = std::min(bMinX, piece->center.x - hx);
        bMaxX = std::max(bMaxX, piece->center.x + hx);
        bMinY = std::min(bMinY, piece->center.y - piece->half.y);
        bMaxY = std::max(bMaxY, piece->center.y + piece->half.y);
        bMinZ = std::min(bMinZ, piece->center.z - hz);
        bMaxZ = std::max(bMaxZ, piece->center.z + hz);
    }
    building.boundsMin = Vector3{bMinX - 1.0f, std::max(0.0f, bMinY - 2.5f), bMinZ - 1.0f};
    building.boundsMax = Vector3{bMaxX + 1.0f, bMaxY + 1.5f, bMaxZ + 1.0f};
    building.origin = Vector3Scale(Vector3Add(building.boundsMin, building.boundsMax), 0.5f);
    return building;
}

// --- Piece colors ---------------------------------------------------------------

Color pieceColor(PieceType type) {
    switch (type) {
        case PieceType::Foundation:     return ColorHex(kColFoundation);
        case PieceType::FoundationStep: return ColorHex(kColFoundation);
        case PieceType::Pillar:         return ColorHex(kColPillar);
        case PieceType::FloorPanel:     return ColorHex(kColFloor);
        case PieceType::WallPanel:      return ColorHex(kColWall);
        case PieceType::WindowFrame:    return ColorHex(kColFrame);
        case PieceType::WindowGlass:    return ColorHex(kColGlass, 89);
        case PieceType::DoorFrame:      return ColorHex(kColFrame);
        case PieceType::Door:           return ColorHex(kColWall);
        case PieceType::Cladding:       return ColorHex(kColCladding);
        case PieceType::RoofEdge:       return ColorHex(kColRoofEdge);
        case PieceType::RoofFeature:    return ColorHex(kColRoofFeature);
        case PieceType::LightFixture:   return ColorHex(kColLight);
        case PieceType::Rubble:         return ColorHex(kColRubble);
          case PieceType::HighwayDeck:    return ColorHex(kColHighwayDeck);
          case PieceType::HighwayRamp:    return ColorHex(kColHighwayRamp);
          case PieceType::HighwayRail:    return ColorHex(kColHighwayRail);
          case PieceType::Footpath:       return ColorHex(kColFootpath);
          case PieceType::RoadMarking:    return ColorHex(kColRoadMarking);
          case PieceType::Crater:         return ColorHex(kColCrater);
          case PieceType::Rock:           return ColorHex(kColRock);
          case PieceType::DeadTree:       return ColorHex(kColDeadTree);
          case PieceType::CarWreck:       return ColorHex(kColCarWreck);
          case PieceType::Container:      return ColorHex(kColContainer);
          case PieceType::Barrier:        return ColorHex(kColBarrier);
          default:                        return ColorHex(0x565f6e);
    }
}
