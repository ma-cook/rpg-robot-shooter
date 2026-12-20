#include "world/BuildingFactory.hpp"

#include "math/Geom.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>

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

// Color palette: weathered dystopian concrete and corroded steel, lit by dim
// amber fixtures. (kColGlass survives only as an occasional rubble tint;
// buildings are built with open window frames and no glass panes.)
constexpr unsigned int kColFoundation   = 0x3a3d40;  // stained concrete
constexpr unsigned int kColPillar       = 0x4c5257;  // corroded structural steel
constexpr unsigned int kColFloor        = 0x43464a;  // dusty slab
constexpr unsigned int kColWall         = 0x565c60;  // grimy panel
constexpr unsigned int kColFrame        = 0x2b2f33;  // dark metal frame
constexpr unsigned int kColGlass        = 0x2f6a78;  // dark teal glass
constexpr unsigned int kColCladding     = 0x4b6360;  // oxidized teal strip
constexpr unsigned int kColCladdingRust = 0x6b4636;  // rusted strip
constexpr unsigned int kColRoofEdge     = 0x3d4145;
constexpr unsigned int kColRoofFeature  = 0x2c3033;
constexpr unsigned int kColRubble       = 0x4f4b47;  // dusty rubble
constexpr unsigned int kColLight        = 0xffd98a;  // dim warm amber
constexpr unsigned int kColHighwayDeck  = 0x565c64;  // asphalt grey
constexpr unsigned int kColHighwayRamp  = 0x4c525a;  // darker asphalt
constexpr unsigned int kColHighwayRail  = 0x7d848e;  // steel guardrail
// Street props
constexpr unsigned int kColFootpath     = 0x4a4238;  // packed dirt
constexpr unsigned int kColRoadMarking  = 0x8a8578;  // sun-bleached paint
constexpr unsigned int kColCrater       = 0x131315;  // scorched earth
constexpr unsigned int kColRock         = 0x555a5e;  // weathered stone
constexpr unsigned int kColDeadTree     = 0x3a3230;  // grey bark
constexpr unsigned int kColCarWreck     = 0x5a4a42;  // burnt shell fallback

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

/** Scorch below this (≈7 weapon hits) drops the cache for exact damage tints. */
constexpr float kCacheScorchFloor = 0.9f;  // relative to the piece's creation scorch
/** Bake budget per drawn frame: bounds upload hitches to ~2 buildings. */
constexpr int kMaxCacheBakesPerFrame = 2;
/** Bake meshes only this close to the camera; evict with hysteresis beyond. */
constexpr float kCacheBakeDistance = 320.0f;
constexpr float kCacheEvictDistance = 400.0f;
/** Beyond this range even buildings with missing pieces render as their one
 *  bounds box — per-piece detail is indistinguishable and unaffordable. */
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

SurfaceKind surfaceForPiece(PieceType type) {
    switch (type) {
        case PieceType::Foundation:
        case PieceType::FloorPanel:
        case PieceType::WallPanel:
        case PieceType::RoofEdge:
            return SurfaceKind::Concrete;
        case PieceType::Pillar:
        case PieceType::CarWreck:
            return SurfaceKind::Metal;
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

struct FrameBar {
    Vector3 offset;  // local-space bar center relative to the piece center
    Vector3 half;    // bar half extents
};

/** Fill `out` with the four border bars; returns the bar count (0 = solid). */
int frameBars(const BuildingPiece& piece, FrameBar out[4]) {
    const float border = frameBorderFor(piece.type);
    const float hx = piece.half.x;
    const float hy = piece.half.y;
    const float hz = piece.half.z;
    if (border <= 0.0f || hx <= border || hy <= border) return 0;

    out[0] = FrameBar{{0.0f, hy - border * 0.5f, 0.0f},
                      Vector3{hx, border * 0.5f, hz}};
    out[1] = FrameBar{{0.0f, -hy + border * 0.5f, 0.0f},
                      Vector3{hx, border * 0.5f, hz}};
    out[2] = FrameBar{{-hx + border * 0.5f, 0.0f, 0.0f},
                      Vector3{border * 0.5f, hy - border, hz}};
    out[3] = FrameBar{{hx - border * 0.5f, 0.0f, 0.0f},
                      Vector3{border * 0.5f, hy - border, hz}};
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
    int alive = 0;
    for (const auto& piece : pieces) {
        if (!piece || piece->health <= 0.0f) continue;
        ++alive;
        if (piece->state != PieceState::Standing) return true;
        if (piece->scorch < piece->baseScorch * kCacheScorchFloor) return true;
    }
    return alive != renderCacheAliveCount_;
}

bool Building::renderCacheBakeable() const {
    for (const auto& piece : pieces) {
        if (!piece || piece->health <= 0.0f) continue;
        if (piece->state != PieceState::Standing) return false;
        if (piece->scorch < piece->baseScorch * kCacheScorchFloor) return false;
    }
    return true;
}

void Building::bakeRenderCache() const {
    auto cache = std::make_unique<StaticCubeMeshCache>();

    // Per-surface accumulation (indexed by SurfaceKind).
    std::vector<float> pos[3];
    std::vector<float> nrm[3];
    std::vector<float> uv[3];
    std::vector<unsigned char> col[3];
    int faces[3] = {0, 0, 0};
    int alive = 0;

    const auto appendCube = [&](const Vector3& center, const Vector3& size,
                                const Color& tint, float yaw, float pitch,
                                float roll, SurfaceKind surface, float taper) {
        const int si = static_cast<int>(surface);
        const float tileSize = surface == SurfaceKind::Concrete ? 2.0f
                               : surface == SurfaceKind::Metal  ? 1.5f
                                                                : 1.0f;
        Vector3 p[LightingSystem::kCubeVertexCount];
        Vector3 n[LightingSystem::kCubeVertexCount];
        Vector2 t[LightingSystem::kCubeVertexCount];
        LightingSystem::writeCubeVertices(center, size, yaw, pitch, roll, tileSize,
                                          taper, p, n, t);
        for (int i = 0; i < LightingSystem::kCubeVertexCount; ++i) {
            pos[si].push_back(p[i].x);
            pos[si].push_back(p[i].y);
            pos[si].push_back(p[i].z);
            nrm[si].push_back(n[i].x);
            nrm[si].push_back(n[i].y);
            nrm[si].push_back(n[i].z);
            uv[si].push_back(t[i].x);
            uv[si].push_back(t[i].y);
            col[si].push_back(tint.r);
            col[si].push_back(tint.g);
            col[si].push_back(tint.b);
            col[si].push_back(tint.a);
        }
        faces[si] += 6;
    };

    for (const auto& piece : pieces) {
        if (!piece || piece->health <= 0.0f) continue;
        ++alive;
        // Light fixtures stay dynamic: their flicker glow animates per frame.
        if (piece->type == PieceType::LightFixture) continue;

        const float ratio = std::max(0.0f, piece->health / piece->maxHealth);
        Color tint = ColorLerp(piece->baseColor, Color{178, 45, 45, 255}, 0.35f * (1.0f - ratio));
        tint = Color{static_cast<unsigned char>(tint.r * piece->scorch),
                     static_cast<unsigned char>(tint.g * piece->scorch),
                     static_cast<unsigned char>(tint.b * piece->scorch), tint.a};
        const SurfaceKind surface = surfaceForPiece(piece->type);
        const Vector3 size = Vector3Scale(piece->half, 2.0f);

        FrameBar bars[4];
        const int barCount = isFramePiece(piece->type) ? frameBars(*piece, bars) : 0;
        if (barCount > 0) {
            for (int i = 0; i < barCount; ++i) {
                const Vector3 barCenter = Vector3Add(
                    piece->center,
                    rotatePieceOffset(bars[i].offset, piece->yaw, piece->fallPitch,
                                      piece->fallRoll));
                appendCube(barCenter, Vector3Scale(bars[i].half, 2.0f), tint,
                           piece->yaw, piece->fallPitch, piece->fallRoll, surface,
                           piece->taper);
            }
        } else {
            appendCube(piece->center, size, tint, piece->yaw, piece->fallPitch,
                       piece->fallRoll, surface, piece->taper);
        }
    }

    for (int si = 0; si < 3; ++si) {
        if (faces[si] == 0) continue;
        const int vertices = faces[si] * 4;
        Mesh mesh{};
        mesh.vertexCount = vertices;
        mesh.triangleCount = faces[si] * 2;
        mesh.vertices = static_cast<float*>(
            RL_MALLOC(static_cast<size_t>(vertices) * 3 * sizeof(float)));
        mesh.normals = static_cast<float*>(
            RL_MALLOC(static_cast<size_t>(vertices) * 3 * sizeof(float)));
        mesh.texcoords = static_cast<float*>(
            RL_MALLOC(static_cast<size_t>(vertices) * 2 * sizeof(float)));
        mesh.colors = static_cast<unsigned char*>(
            RL_MALLOC(static_cast<size_t>(vertices) * 4 * sizeof(unsigned char)));
        mesh.indices = static_cast<unsigned short*>(
            RL_MALLOC(static_cast<size_t>(faces[si]) * 6 * sizeof(unsigned short)));
        std::memcpy(mesh.vertices, pos[si].data(),
                    static_cast<size_t>(vertices) * 3 * sizeof(float));
        std::memcpy(mesh.normals, nrm[si].data(),
                    static_cast<size_t>(vertices) * 3 * sizeof(float));
        std::memcpy(mesh.texcoords, uv[si].data(),
                    static_cast<size_t>(vertices) * 2 * sizeof(float));
        std::memcpy(mesh.colors, col[si].data(),
                    static_cast<size_t>(vertices) * 4 * sizeof(unsigned char));
        for (int f = 0; f < faces[si]; ++f) {
            const unsigned short base = static_cast<unsigned short>(f * 4);
            mesh.indices[f * 6 + 0] = base;
            mesh.indices[f * 6 + 1] = static_cast<unsigned short>(base + 1);
            mesh.indices[f * 6 + 2] = static_cast<unsigned short>(base + 2);
            mesh.indices[f * 6 + 3] = base;
            mesh.indices[f * 6 + 4] = static_cast<unsigned short>(base + 2);
            mesh.indices[f * 6 + 5] = static_cast<unsigned short>(base + 3);
        }
          UploadMesh(&mesh, false);
        cache->meshes[si] = mesh;
    }
    renderCacheAliveCount_ = alive;
    renderCachePieceCount_ = alive;
    renderCache = std::move(cache);
    }

// --- BuildingPiece --------------------------------------------------------------

void BuildingPiece::takeDamage(float amount, const Vector3& /*hitPoint*/) {
    (void)amount;
    if (health <= 0.0f) return;
    scorch *= 0.985f;
    // Collapsed rubble crumbles away the first time it is damaged again; the
    // DamageSystem death listeners then spawn the debris burst.
    if (state != PieceState::Standing) health = 0.0f;
}

float BuildingPiece::rayHit(const Ray& ray, float maxDist, RobotPart* /*partOut*/) const {
    if (health <= 0.0f) return -1.0f;
    if (isFramePiece(type)) {
        FrameBar bars[4];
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
            return;
        default:
            break;
    }
    silhouetteValid = false;
    runtimeDamage = true;
}

int Building::draw(const LightingSystem* lighting, const geom::Frustum* frustum,
                   const Vector3* cameraPos) const {
    const bool lod = cameraPos != nullptr;

    // Whole-building view cull + tier from the (precomputed) bounds center.
    const Vector3 boundsCenter = Vector3Scale(Vector3Add(boundsMin, boundsMax), 0.5f);
    const Vector3 boundsHalf = Vector3Scale(Vector3Subtract(boundsMax, boundsMin), 0.5f);
    if (frustum != nullptr &&
        !frustum->intersectsSphere(boundsCenter, Vector3Length(boundsHalf))) {
        return 0;
    }
    // Fog cull: past the fog end even the nearest point of the building is
    // fully fogged into the sky, so skip the whole piece list.
    if (cameraPos != nullptr &&
        Vector3Distance(*cameraPos, boundsCenter) - Vector3Length(boundsHalf) >
            LightingSystem::kFogEnd) {
        return 0;
    }
    BuildingLodTier tier =
        lod ? buildingLodTier(Vector3Distance(*cameraPos, boundsCenter))
            : BuildingLodTier::Near;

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
              Vector3Distance(*cameraPos, boundsCenter) > kForcedBoxDistance;
          if (boxUsable || boxForced) {
              // The one-box silhouette replaces everything: reclaim the meshes.
              renderCache.reset();
              const Vector3 size = Vector3Scale(boundsHalf, 2.0f);
              if (lighting != nullptr) {
                  lighting->drawCube(boundsCenter, size, pieceColor(PieceType::Foundation));
              } else {
                  DrawCube(boundsCenter, size.x, size.y, size.z,
                           pieceColor(PieceType::Foundation));
              }
              return 1;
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
      if (lighting != nullptr && !pieces.empty()) {
          const float cacheDistance = cameraPos != nullptr
                                          ? Vector3Distance(*cameraPos, boundsCenter)
                                          : 0.0f;
          if (renderCache != nullptr &&
              (renderCacheStale() || cacheDistance > kCacheEvictDistance)) {
              renderCache.reset();
          }
          if (renderCache == nullptr && cacheDistance < kCacheBakeDistance &&
              g_cacheBakesThisFrame < kMaxCacheBakesPerFrame && renderCacheBakeable()) {
              bakeRenderCache();
              ++g_cacheBakesThisFrame;
          }
          if (renderCache != nullptr) {
              for (int si = 0; si < 3; ++si) {
                  lighting->drawStaticCubeMesh(renderCache->meshes[si],
                                               static_cast<SurfaceKind>(si));
              }
              // Flickering light fixtures stay dynamic (excluded from the bake).
            // A fixture whose support wall was destroyed goes dark with it.
              int drawn = renderCachePieceCount_;
              for (const auto& piece : pieces) {
                  if (!piece || piece->health <= 0.0f) continue;
                  if (piece->type != PieceType::LightFixture) continue;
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
                  ++drawn;
                  const float glow = piece->flickers
                                         ? LightingSystem::flickerLevel(piece->flickerSeed,
                                                                        lighting->time())
                                         : 1.0f;
                  const float size = piece->half.x * 2.0f;
                  lighting->drawLightOrb(
                      piece->center, size * 0.62f, piece->fixtureShape == 1,
                      rotatePieceOffset(piece->orbNormal, 0.0f, piece->fallPitch,
                                        piece->fallRoll));
              }
              return drawn;
          }
      }

      int drawn = 0;
      for (const auto& piece : pieces) {
          if (piece->health <= 0.0f) continue;  // dead pieces leave a visible gap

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
        const bool emissive = piece->type == PieceType::LightFixture;
        const SurfaceKind surface = surfaceForPiece(piece->type);

        // Window/door frames draw as four border bars so the opening stays
        // hollow: breaking the glass/door leaves a visible hole instead of a
        // solid backing slab.
        FrameBar bars[4];
        const int barCount = isFramePiece(piece->type) ? frameBars(*piece, bars) : 0;
        if (barCount > 0) {
            for (int i = 0; i < barCount; ++i) {
                const Vector3 barCenter = Vector3Add(
                    piece->center,
                    rotatePieceOffset(bars[i].offset, piece->yaw, piece->fallPitch,
                                      piece->fallRoll));
                const Vector3 barSize = Vector3Scale(bars[i].half, 2.0f);
                if (lighting != nullptr) {
                    lighting->drawCube(barCenter, barSize, tint, piece->yaw, false, 1.0f,
                                       piece->fallPitch, piece->fallRoll);
                } else {
                    DrawCube(barCenter, barSize.x, barSize.y, barSize.z, tint);
                }
            }
        } else if (lighting != nullptr) {
            const float glow =
                (emissive && piece->flickers)
                    ? LightingSystem::flickerLevel(piece->flickerSeed, lighting->time())
                    : 1.0f;
            if (emissive) {
                // Wall lights render as glowing wall-mounted sprites (see
                // drawLightOrb).
                lighting->drawLightOrb(
                    piece->center, size.x * 0.62f, piece->fixtureShape == 1,
                    rotatePieceOffset(piece->orbNormal, 0.0f, piece->fallPitch,
                                      piece->fallRoll));
            } else {
                lighting->drawCube(piece->center, size, tint, piece->yaw, false, 1.0f,
                                   piece->fallPitch, piece->fallRoll, surface);
            }
        } else {
            DrawCube(piece->center, size.x, size.y, size.z, tint);
        }
    }
    return drawn;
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

void Building::triggerCollapse(int floor) {
    // Roof furniture sits above the top storey (floorIndex -1 like the
    // foundation, distinguished by height). Pillars are single full-height
    // pieces and never fall.
    invalidateSilhouette();
    const float roofBaseY = kFoundationHeight + static_cast<float>(floors) * kFloorHeight;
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
              piece->type == PieceType::CarWreck) {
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

// --- Helper: add a piece to the building --------------------------------------

BuildingPiece* addBuildingPiece(Building& building, DamageSystem& damageSystem,
                                PieceType type, int floor, const Vector3& center,
                                const Vector3& size, float yaw, const Color& baseColor) {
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
    damageSystem.registerEntity(*piece);
    building.pieces.push_back(std::move(piece));
    return building.pieces.back().get();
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
    // Pre-decayed layouts intentionally omit facade/floor pieces; drop the
    // single-box silhouette so those gaps stay visible at long range too.
    building.silhouetteValid = spec.decay == BuildingDecay::None;

    // Deterministic RNG for this building.
    const uint32_t buildingSeed =
        spec.seed ? static_cast<uint32_t>(spec.seed)
                  : hash32(static_cast<uint32_t>(spec.position.x * 1000 +
                                                spec.position.z * 1000 + 12345));

    const std::vector<Vector2> poly = buildingFootprintLocal(spec.shape, spec.variant);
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

    // Variable height: 4-12 floors, or a forced low-rise block (2-3 floors),
    // then apply the decay preset.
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

    // Per-building random choices.
    const bool hasCladding = randBoolFromSeed(buildingSeed ^ 0x1, 0.7f);
    const bool hasRoofFeatures = randBoolFromSeed(buildingSeed ^ 0x2, 0.8f);
    const int numLightsPerFloor = randIntFromSeed(buildingSeed ^ 0x4, 1, 2);
    const int roofFeatureCount = randIntFromSeed(buildingSeed ^ 0x5, 2, 5);
    const Color claddingBase = randBoolFromSeed(buildingSeed ^ 0x6, 0.5f)
                                   ? ColorHex(kColCladding)
                                   : ColorHex(kColCladdingRust);

    // Edge facade layout: short chamfer edges get one (or zero) windows, long
    // walls reuse the legacy two-window pattern.
    struct EdgeFacade {
        int windows = 0;
        float usable = 0.0f;
        float winW = 0.0f;
        float wallW = 0.0f;
    };
    std::vector<EdgeFacade> facades(static_cast<size_t>(edgeCount));
    for (int s = 0; s < edgeCount; ++s) {
        EdgeFacade f;
        f.usable = std::max(0.0f, edges[static_cast<size_t>(s)].len - kPillarSize);
        f.windows = f.usable >= 8.0f ? 2 : (f.usable >= 4.6f ? 1 : 0);
        f.winW = f.windows > 0
                     ? std::min(2.8f, f.usable / (static_cast<float>(f.windows) + 1.6f))
                     : 0.0f;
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
        const float foundSize = 12.0f + kFoundationExtra * 2.0f;
        addPiece(building, damageSystem,
                 PieceType::Foundation, -1,
                 Vector3{spec.position.x, kFoundationHeight * 0.5f, spec.position.z},
                 Vector3{foundSize, kFoundationHeight, foundSize},
                 spec.yaw, ColorHex(kColFoundation), buildingSeed ^ 0x100);
    } else {
        for (int s = 0; s < edgeCount; ++s) {
            const FootEdge& e = edges[static_cast<size_t>(s)];
            // distOrigin is the signed plane offset (negative apothem for a
            // CCW footprint). The strip depth must use the positive apothem,
            // otherwise strips get placed *outside* the building.
            const float apothem = -e.distOrigin;
            const float depth = apothem + kFoundationExtra + 1.0f;
            // No along-edge extension: extending past a chamfered vertex used
            // to poke a foundation spike outside the polygon. The outward
            // skirt is intentional and stays.
            const float width = e.len + 0.05f;
            const Vector3 center = edgePoint(
                e, 0.0f, kFoundationExtra - depth * 0.5f, kFoundationHeight * 0.5f);
            addPiece(building, damageSystem,
                     PieceType::Foundation, -1, center,
                     Vector3{width, kFoundationHeight, depth},
                     spec.yaw + e.yaw, ColorHex(kColFoundation),
                     buildingSeed ^ (0x100u + static_cast<uint32_t>(s) * 7u));
        }
    }

    // Foundation step (stairs) at the door side.
    {
        const FootEdge& e = edges[static_cast<size_t>(doorSide)];
        const Vector3 stepCenter = edgePoint(
            e, 0.0f, kFoundationExtra + kStepDepth * 0.5f,
            kFoundationHeight + kStepHeight * 0.5f);
        addPiece(building, damageSystem,
                 PieceType::FoundationStep, -1,
                 stepCenter, Vector3{3.0f, kStepHeight, kStepDepth},
                 spec.yaw + e.yaw, ColorHex(kColFoundation), buildingSeed ^ 0x101);
    }

    // --- Corner / vertex pillars ---------------------------------------------
    const int vertexCount = static_cast<int>(poly.size());
    if (roofSurvives) {
        const float pillarHeight =
            kFoundationHeight + floors * kFloorHeight + kRoofEdgeHeight;
        const float pillarCenterY = kFoundationHeight + pillarHeight * 0.5f;
        for (int v = 0; v < vertexCount; ++v) {
            const Vector3 c = localWorldPoint(spec.position, spec.yaw, poly[v].x,
                                              poly[v].y, pillarCenterY);
            addPiece(building, damageSystem,
                     PieceType::Pillar, -1, c,
                     Vector3{kPillarSize, pillarHeight, kPillarSize},
                     spec.yaw, ColorHex(kColPillar),
                     buildingSeed ^ (0x200u + static_cast<uint32_t>(v) * 37u));
        }
    } else {
        const float roofTopY =
            kFoundationHeight + floors * kFloorHeight + kFloorThickness;
        for (int v = 0; v < vertexCount; ++v) {
            const uint32_t cornerSeed =
                buildingSeed ^ (0x200u + static_cast<uint32_t>(v) * 37u);
            const float topY =
                floors > 0
                    ? roofTopY + randFromSeed(cornerSeed ^ 0x71u, 0.0f, 1.15f)
                    : kFoundationHeight + randFromSeed(cornerSeed ^ 0x71u, 0.45f, 1.75f);
            const float pillarHeight = std::max(0.2f, topY - kFoundationHeight);
            const Vector3 c = localWorldPoint(spec.position, spec.yaw, poly[v].x,
                                              poly[v].y,
                                              kFoundationHeight + pillarHeight * 0.5f);
            addPiece(building, damageSystem,
                     PieceType::Pillar, -1, c,
                     Vector3{kPillarSize, pillarHeight, kPillarSize},
                     spec.yaw, ColorHex(kColPillar), cornerSeed);
        }
    }

    // --- Floors ---------------------------------------------------------------
    const float doorWidth = 1.8f;
    const float doorHeight = kFloorHeight * 0.75f;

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
        const float floorY = kFoundationHeight + f * kFloorHeight;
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

        // Floor panels: square keeps the legacy 2x2 slabs; other footprints
        // are covered by edge-anchored strips (each extending past the interior).
        if (spec.shape == BuildingShape::Square) {
            constexpr float panelHalf = 3.0f;
            for (const float cx : {-panelHalf, panelHalf}) {
                for (const float cz : {-panelHalf, panelHalf}) {
                    const Vector3 c = localWorldPoint(spec.position, spec.yaw, cx, cz,
                                                      floorY + kFloorHeight +
                                                          kFloorThickness * 0.5f);
                    addPiece(building, damageSystem,
                             PieceType::FloorPanel, f, c,
                             Vector3{panelHalf * 2.0f, kFloorThickness, panelHalf * 2.0f},
                             spec.yaw, ColorHex(kColFloor),
                             floorSeed ^ (0x10u + static_cast<uint32_t>(
                                                       (cx + panelHalf) * 10.0f +
                                                       (cz + panelHalf) * 3.0f)));
                }
            }
        } else {
            for (int s = 0; s < edgeCount; ++s) {
                const FootEdge& e = edges[static_cast<size_t>(s)];
                // Shallow strips that meet near the center instead of 8-deep
                // overlapping fans, aligned with the wall span so corners
                // never poke outside (even at acute quad vertices). A tiny
                // per-strip y jitter kills the coplanar z-fighting. Again:
                // depth uses the positive apothem, not the signed plane offset.
                const float depth = -e.distOrigin + 0.5f;
                const float jitter =
                    (rand01FromSeed(floorSeed ^ (0x10u +
                                                 static_cast<uint32_t>(s) * 13u)) -
                     0.5f) * 0.04f;
                Vector3 c = edgePoint(e, 0.0f, -depth * 0.5f,
                                      floorY + kFloorHeight +
                                          kFloorThickness * 0.5f + jitter);
                addPiece(building, damageSystem,
                         PieceType::FloorPanel, f, c,
                         Vector3{e.len - kPillarSize + 0.3f, kFloorThickness, depth},
                         spec.yaw + e.yaw, ColorHex(kColFloor),
                         floorSeed ^ (0x10u + static_cast<uint32_t>(s) * 13u));
            }
        }

        const float windowBottom = floorY + kFloorHeight * 0.2f;
        const float windowTop = floorY + kFloorHeight * 0.8f;
        const float windowHeight = windowTop - windowBottom;
        const float windowCenterY = (windowBottom + windowTop) * 0.5f;
        const float frameOuterHeight = windowHeight + kWindowFrameBorder * 2.0f;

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
            if (lay.wallW > 0.1f) {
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
                                 sideYaw, ColorHex(kColWall),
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
                        const Vector3 center =
                            edgePoint(e, along + lay.wallW * 0.5f, 0.0f,
                                      floorY + kFloorHeight * 0.5f);
                        addPiece(building, damageSystem,
                                 PieceType::WallPanel, f, center,
                                 Vector3{lay.wallW, kFloorHeight, kWallThickness},
                                 sideYaw, ColorHex(kColWall), wallSeed);
                        wallSurvived[static_cast<size_t>(seg)] = 1;
                        wallPieceIndex[static_cast<size_t>(seg)] =
                            static_cast<int>(building.pieces.size()) - 1;
                        // Pilaster strip between openings (visual rhythm).
                        if (randBoolFromSeed(wallSeed ^ 0x3Cu, 0.55f)) {
                            BuildingPiece* pilaster = addPiece(
                                building, damageSystem, PieceType::Cladding, f,
                                edgePoint(e, along + lay.wallW * 0.5f, 0.15f,
                                          floorY + kFloorHeight * 0.5f),
                                Vector3{0.34f, kFloorHeight * 0.96f, 0.28f}, sideYaw,
                                weatherColor(ColorHex(0x43474b), wallSeed ^ 0x3u),
                                wallSeed ^ 0x3u);
                            if (pilaster != nullptr) pilaster->taper = 0.8f;
                        }
                    }
                }
            } else {
                wallSurvived[static_cast<size_t>(seg)] = 1;
            }
            along += lay.wallW;
        }  // wall segments done

    // Facade layout, pass 2: window openings. A window requires both
        // flanking wall segments to have survived, so decayed buildings never
        // show frames hanging in mid-air over a missing wall.
        along = -lay.usable * 0.5f;
        for (int seg = 0; seg < lay.windows; ++seg) {
            along += lay.wallW;
            const float cxAlong = along + lay.winW * 0.5f;
            if (isDoorSide && seg == 0) {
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
                             sideYaw, ColorHex(kColWall),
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
            // No flanking walls: the opening is gone - no frame, no trim.
            const bool flanked = wallSurvived[static_cast<size_t>(seg)] != 0 &&
                                 wallSurvived[static_cast<size_t>(seg) + 1] != 0;
            if (!flanked) skipWindow = true;

            if (!skipWindow) {
                // Window frames only: buildings carry open frames with
                // no glass panes, so every window is a real opening.
                const Vector3 fcenter =
                    edgePoint(e, cxAlong, kFrameDepth * 0.5f, windowCenterY);
                addPiece(building, damageSystem,
                         PieceType::WindowFrame, f, fcenter,
                         Vector3{lay.winW, frameOuterHeight, kFrameDepth},
                         sideYaw, ColorHex(kColFrame),
                         floorSeed ^ (0x200u + static_cast<uint32_t>(side * 11 + seg)));

                // Trim: tapered sill below and lintel above the opening.
                const uint32_t trimSeed =
                    floorSeed ^ (0xA00u + static_cast<uint32_t>(side * 11 + seg));
                const bool skipTrim =
                    decayed && rand01FromSeed(trimSeed ^ 0x7Du) < 0.30f * wearBoost;
                if (!skipTrim) {
                    const Color trim =
                        weatherColor(ColorHex(0x4c5054), trimSeed);
                    BuildingPiece* sill = addPiece(
                        building, damageSystem, PieceType::Cladding, f,
                        edgePoint(e, cxAlong, 0.13f, windowBottom - 0.1f),
                        Vector3{lay.winW + 0.2f, 0.16f, 0.26f}, sideYaw, trim,
                        trimSeed);
                    if (sill != nullptr) sill->taper = 0.55f;
                    BuildingPiece* lintel = addPiece(
                        building, damageSystem, PieceType::Cladding, f,
                        edgePoint(e, cxAlong, 0.13f, windowTop + 0.1f),
                        Vector3{lay.winW + 0.2f, 0.16f, 0.26f}, sideYaw, trim,
                        trimSeed ^ 0x9u);
                    if (lintel != nullptr) lintel->taper = 0.55f;
                }
            }
            along += lay.winW;
        }

        // Wall-mounted light fixtures: only on surviving wall segments (never
        // above windows), upper third of the wall, ~30% fewer than the old
        // per-window placement. Each records its support wall so the light
        // goes out when the wall is destroyed.
        for (int seg = 0; seg <= lay.windows; ++seg) {
            if (wallSurvived[static_cast<size_t>(seg)] == 0 ||
                wallIsDoor[static_cast<size_t>(seg)] != 0) {
                continue;
            }
            const uint32_t lightSeed =
                floorSeed ^ (0x400u + static_cast<uint32_t>(side * 31 + seg));
            if (!randBoolFromSeed(lightSeed, 0.32f)) continue;
            const bool skipLight =
                decayed && rand01FromSeed(lightSeed ^ 0x6Du) < 0.35f;
            if (skipLight) continue;
            const float segCenterAlong =
                -lay.usable * 0.5f + static_cast<float>(seg) * (lay.wallW + lay.winW) +
                lay.wallW * 0.5f;
            const Vector3 lcenter = edgePoint(
                e, segCenterAlong, kWallThickness * 0.5f + 0.12f,
                floorY + kFloorHeight * 0.72f);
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
                // Facade outward normal: the footprint-local edge outward
                // direction rotated into world space (same yaw the edge
                // offset used via localWorldPoint).
                fixture->orbNormal = Vector3Normalize(Vector3RotateByAxisAngle(
                    Vector3{e.outward.x, 0.0f, e.outward.y},
                    Vector3{0.0f, 1.0f, 0.0f}, spec.yaw));
            }
            registerFixture(fixture);
        }
        }

        // Floor line ledge bands: one tapered trim strip per edge, tying the
        // storeys together visually.
        for (int side = 0; side < edgeCount; ++side) {
            const FootEdge& e = edges[static_cast<size_t>(side)];
            const uint32_t ledgeSeed =
                floorSeed ^ (0xB00u + static_cast<uint32_t>(side));
            const bool skipLedge =
                decayed && rand01FromSeed(ledgeSeed ^ 0x8Eu) < 0.30f * wearBoost;
            if (skipLedge) continue;
            BuildingPiece* ledge = addPiece(
                building, damageSystem, PieceType::Cladding, f,
                edgePoint(e, 0.0f, 0.17f, floorY + kFloorHeight - 0.1f),
                Vector3{e.len - kPillarSize + 0.3f, 0.2f, 0.3f}, spec.yaw + e.yaw,
                weatherColor(ColorHex(0x4a4e52), ledgeSeed), ledgeSeed);
            if (ledge != nullptr) ledge->taper = 0.5f;
        }

        // Cladding strips (vertical facade details), one per edge.
        if (hasCladding && f % 2 == 0) {
            for (int side = 0; side < edgeCount; ++side) {
                const FootEdge& e = edges[static_cast<size_t>(side)];
                const float claddingHeight = kFloorHeight * 0.9f;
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
    }

    // --- Roof: intact tops vs. collapsed tops ---------------------------------
    const float roofY = kFoundationHeight + floors * kFloorHeight;
    const float roofTop = roofY + kFloorThickness;

    if (roofSurvives) {
        // Parapet walls along every footprint edge.
        for (int side = 0; side < edgeCount; ++side) {
            const FootEdge& e = edges[static_cast<size_t>(side)];
            const uint32_t edgeSeed =
                buildingSeed ^ (0x800u + static_cast<uint32_t>(side));
            float edgeHeight = kRoofEdgeHeight;
            if (spec.decay == BuildingDecay::Weathered) {
                if (rand01FromSeed(edgeSeed ^ 0x91u) < 0.45f) continue;
                edgeHeight = kRoofEdgeHeight * randFromSeed(edgeSeed ^ 0x92u, 0.35f, 1.0f);
            }
              const Vector3 pcenter = edgePoint(
                  e, 0.0f, kRoofEdgeDepth * 0.5f, roofY + edgeHeight * 0.5f);
              BuildingPiece* parapet = addPiece(
                  building, damageSystem,
                  PieceType::RoofEdge, -1, pcenter,
                  Vector3{e.len + 0.05f, edgeHeight, kRoofEdgeDepth},
                  spec.yaw + e.yaw, ColorHex(kColRoofEdge), edgeSeed);
              if (parapet != nullptr) parapet->taper = 0.62f;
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

            if (randBoolFromSeed(buildingSeed ^ (0x1000 + i), 0.3f)) {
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
            addPiece(building, damageSystem,
                     PieceType::RoofEdge, -1, pcenter,
                     Vector3{stubWidth, stubHeight, kRoofEdgeDepth},
                     spec.yaw + e.yaw, ColorHex(kColRoofEdge), stubSeed);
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

    // World-space AABB (padded) used for LOS / cover broadphase rejects.
    float bMinX = 1e30f, bMaxX = -1e30f, bMinY = 0.0f, bMaxY = 0.0f;
    float bMinZ = 1e30f, bMaxZ = -1e30f;
    for (const auto& piece : building.pieces) {
        if (!piece) continue;
        const float c = std::fabs(std::cos(piece->yaw));
        const float s = std::fabs(std::sin(piece->yaw));
        const float hx = c * piece->half.x + s * piece->half.z;
        const float hz = s * piece->half.x + c * piece->half.z;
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
          default:                        return ColorHex(0x565f6e);
    }
}
