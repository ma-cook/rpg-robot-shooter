#include "world/NorthFrontierSystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "math/Geom.hpp"

namespace {
constexpr Color kCliffUpper{136, 110, 82, 255};
constexpr Color kCliffMid{104, 84, 66, 255};
constexpr Color kCliffDeep{74, 62, 52, 255};
constexpr Color kCanyonFloor{84, 72, 58, 255};
constexpr Color kMountainBase{72, 74, 78, 255};
constexpr Color kMountainMid{96, 98, 104, 255};
constexpr Color kMountainPeak{148, 154, 164, 255};
constexpr Color kRockBoulder{86, 80, 74, 255};
constexpr Color kBridgeAsphalt{208, 206, 202, 255};
constexpr Color kBridgeSteel{56, 64, 76, 255};
constexpr Color kBridgeArmor{78, 86, 98, 255};
constexpr Color kBridgeConcrete{116, 120, 126, 255};
constexpr Color kTunnelConcrete{98, 102, 108, 255};
constexpr Color kBlastDoorSteel{52, 58, 66, 255};
constexpr Color kHazardYellow{222, 174, 42, 255};
constexpr Color kWhiteLine{220, 222, 216, 255};
constexpr Color kCyanGlow{72, 226, 255, 255};
constexpr Color kCrimsonGlow{255, 58, 46, 255};
constexpr Color kAmberGlow{255, 168, 52, 255};

uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float randRange(uint32_t seed, float lo, float hi) {
    return lo + (static_cast<float>(hash32(seed) & 0xFFFFFFu) / 0xFFFFFFu) * (hi - lo);
}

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

NorthFrontierSystem::~NorthFrontierSystem() { sections_.clear(); }

void NorthFrontierSystem::shutdown(LightingSystem* lighting) {
    if (lighting != nullptr) {
        for (int lid : lightIds_) {
            if (lid >= 0) lighting->unregisterPointLight(lid);
        }
    }
    lightIds_.clear();
    sections_.clear();
    cacheBuilt_ = false;
    solids_.clear();
    staticVisuals_.clear();
    warningBeacons_.clear();
    bridgeCyanBeacons_.clear();
    spec_.enabled = false;
}

void NorthFrontierSystem::configure(const NorthFrontierSpec& spec, float arenaSize,
                                    LightingSystem* lighting, float eastExtension,
                                    float westExtension) {
    shutdown(lighting);
    spec_ = spec;
    arenaSize_ = arenaSize;
    eastExtension_ = std::max(0.0f, eastExtension);
    westExtension_ = std::max(0.0f, westExtension);
    if (!spec_.enabled) return;
    buildGeometry(lighting);
}

bool NorthFrontierSystem::inCanyonChasm(float x, float z) const {
    if (!spec_.enabled) return false;
    return z > spec_.southRimZ && z < spec_.northRimZ &&
           std::fabs(x) > spec_.bridgeHalfWidth;
}

bool NorthFrontierSystem::onBridgeDeck(float x, float z, float margin) const {
    if (!spec_.enabled) return false;
    return z >= spec_.southRimZ - 2.0f - margin &&
           z <= spec_.northRimZ + 2.0f + margin &&
           std::fabs(x) <= spec_.bridgeHalfWidth + margin;
}

void NorthFrontierSystem::buildGeometry(LightingSystem* lighting) {
    const float minX = -arenaSize_ * 0.5f - eastExtension_;
    const float maxX = arenaSize_ * 0.5f + westExtension_;
    compoundBounds_ = BoundingBox{
        Vector3{minX - 4.0f, spec_.canyonFloorY - 4.0f, spec_.southRimZ - 14.0f},
        Vector3{maxX + 4.0f, 185.0f, spec_.northLimitZ + 6.0f}};
    buildCanyon(lighting);
    buildIndustrialBridge(lighting);
    buildMountainRangeAndBlockedTunnel(lighting);
}

void NorthFrontierSystem::buildCanyon(LightingSystem* lighting) {
    const float minX = -arenaSize_ * 0.5f - eastExtension_;
    const float maxX = arenaSize_ * 0.5f + westExtension_;
    const float zSouth = spec_.southRimZ;      // 632
    const float zNorth = spec_.northRimZ;      // 768
    const float floorY = spec_.canyonFloorY;   // -42
    const float depth = -floorY;               // 42
    const float bHalf = spec_.bridgeHalfWidth; // 14

    const auto addVis = [&](const Vector3& center, const Vector3& size, Color col,
                            SurfaceKind surf, float yaw = 0.0f, float pitch = 0.0f,
                            float roll = 0.0f, float taper = 1.0f,
                            bool emissive = false) {
        staticVisuals_.push_back(
            VisualBox{center, size, col, surf, yaw, pitch, roll, taper, emissive});
    };

    // 1. Deep rocky canyon floor slabs (spanning full E-W across the map including east extension).
    const float canyonMidZ = (zSouth + zNorth) * 0.5f;
    const float canyonW = zNorth - zSouth;
    constexpr float kFloorChunk = 120.0f;
    for (float x0 = minX; x0 < maxX - 1.0f; x0 += kFloorChunk) {
        const float x1 = std::min(maxX, x0 + kFloorChunk);
        addVis(Vector3{(x0 + x1) * 0.5f, floorY - 1.0f, canyonMidZ},
               Vector3{x1 - x0 + 0.5f, 2.0f, canyonW + 8.0f}, kCanyonFloor,
               SurfaceKind::Sand);
    }

    // 2. Stepped geological cliff faces on South & North rims (full E-W).
    // Three rock strata tiers stepping down from y = 0 -> -14 -> -28 -> -42
    // with deterministic organic jagged crags so the canyon looks natural & deep.
    constexpr float kCliffStep = 36.0f;
    int colIdx = 0;
    for (float x0 = minX; x0 < maxX - 1.0f; x0 += kCliffStep, ++colIdx) {
        const float x1 = std::min(maxX, x0 + kCliffStep);
        const float cx = (x0 + x1) * 0.5f;
        const float cw = (x1 - x0) + 1.5f;
        const uint32_t sS = 0x4100u + static_cast<uint32_t>(colIdx) * 197u;
        const uint32_t sN = 0x8200u + static_cast<uint32_t>(colIdx) * 251u;

        // Upper sheer rim cliff wall (y = -15 .. 0).
        const float jutS1 = randRange(sS ^ 1u, 1.0f, 5.5f);
        const float jutN1 = randRange(sN ^ 1u, 1.0f, 5.5f);
        addVis(Vector3{cx, -7.5f, zSouth + jutS1 * 0.5f - 1.5f},
               Vector3{cw, 15.2f, jutS1 + 3.0f}, kCliffUpper, SurfaceKind::Concrete,
               0.0f, 0.0f, 0.0f, 0.92f);
        addVis(Vector3{cx, -7.5f, zNorth - jutN1 * 0.5f + 1.5f},
               Vector3{cw, 15.2f, jutN1 + 3.0f}, kCliffUpper, SurfaceKind::Concrete,
               0.0f, 0.0f, 0.0f, 0.92f);

        // Mid canyon strata terrace (y = -29 .. -14).
        const float jutS2 = jutS1 + randRange(sS ^ 2u, 4.0f, 10.0f);
        const float jutN2 = jutN1 + randRange(sN ^ 2u, 4.0f, 10.0f);
        addVis(Vector3{cx, -21.5f, zSouth + jutS2 * 0.5f},
               Vector3{cw, 15.2f, jutS2 + 3.0f}, kCliffMid, SurfaceKind::Concrete,
               0.0f, 0.0f, 0.0f, 0.88f);
        addVis(Vector3{cx, -21.5f, zNorth - jutN2 * 0.5f},
               Vector3{cw, 15.2f, jutN2 + 3.0f}, kCliffMid, SurfaceKind::Concrete,
               0.0f, 0.0f, 0.0f, 0.88f);

        // Lower talus cliff base (y = -42 .. -28).
        const float jutS3 = jutS2 + randRange(sS ^ 3u, 5.0f, 12.0f);
        const float jutN3 = jutN2 + randRange(sN ^ 3u, 5.0f, 12.0f);
        addVis(Vector3{cx, -35.0f, zSouth + jutS3 * 0.5f},
               Vector3{cw, 14.4f, jutS3 + 4.0f}, kCliffDeep, SurfaceKind::Sand,
               0.0f, 0.0f, 0.0f, 0.84f);
        addVis(Vector3{cx, -35.0f, zNorth - jutN3 * 0.5f},
               Vector3{cw, 14.4f, jutN3 + 4.0f}, kCliffDeep, SurfaceKind::Sand,
               0.0f, 0.0f, 0.0f, 0.84f);

        // Canyon floor fallen boulders & crags (skip under the bridge center).
        if (std::fabs(cx) > bHalf + 18.0f && (colIdx % 2 == 0)) {
            const float bz = canyonMidZ + randRange(sS ^ 5u, -24.0f, 24.0f);
            const float bw = randRange(sS ^ 6u, 7.0f, 16.0f);
            const float bh = randRange(sS ^ 7u, 5.0f, 14.0f);
            addVis(Vector3{cx, floorY + bh * 0.45f, bz},
                   Vector3{bw, bh, bw * 0.85f}, kRockBoulder, SurfaceKind::Concrete,
                   randRange(sS ^ 8u, 0.0f, PI), 0.0f, 0.0f, 0.42f);
        }
    }

    // 3. Solid canyon cliff collision walls (keep bodies in the canyon from
    //    clipping under the plateau slabs) + rim concrete safety guardwalls
    //    outside the bridge opening (|x| > bridgeHalfWidth).
    for (const int side : {-1, 1}) {
        const float xA = (side < 0) ? minX : (bHalf + 1.0f);
        const float xB = (side < 0) ? -(bHalf + 1.0f) : maxX;
        const float segMidX = (xA + xB) * 0.5f;
        const float segLen = xB - xA;

        // South rim concrete safety wall + hazard cap + deep cliff backing.
        solids_.push_back(SolidBox{
            Vector3{xA, floorY, zSouth - 1.2f},
            Vector3{xB, 2.2f, zSouth + 2.5f},
            /*blocksNav=*/true, /*walkableTop=*/false, /*ceilingBlock=*/false});
        // North rim concrete safety wall + deep cliff backing.
        solids_.push_back(SolidBox{
            Vector3{xA, floorY, zNorth - 2.5f},
            Vector3{xB, 2.2f, zNorth + 1.2f},
            /*blocksNav=*/true, /*walkableTop=*/false, /*ceilingBlock=*/false});

        // Visual rim safety barriers along both canyon edges (chunked for UVs).
        for (float rx = xA; rx < xB - 1.0f; rx += 60.0f) {
            const float rx1 = std::min(xB, rx + 60.0f);
            const float rMid = (rx + rx1) * 0.5f;
            const float rLen = rx1 - rx;
            addVis(Vector3{rMid, 0.95f, zSouth - 0.6f},
                   Vector3{rLen, 1.9f, 1.2f}, kBridgeConcrete, SurfaceKind::Concrete,
                   0.0f, 0.0f, 0.0f, 0.72f);
            addVis(Vector3{rMid, 1.95f, zSouth - 0.6f},
                   Vector3{rLen, 0.20f, 0.92f}, kHazardYellow, SurfaceKind::Default);
            addVis(Vector3{rMid, 0.95f, zNorth + 0.6f},
                   Vector3{rLen, 1.9f, 1.2f}, kBridgeConcrete, SurfaceKind::Concrete,
                   0.0f, 0.0f, 0.0f, 0.72f);
            addVis(Vector3{rMid, 1.95f, zNorth + 0.6f},
                   Vector3{rLen, 0.20f, 0.92f}, kHazardYellow, SurfaceKind::Default);
        }
        (void)segMidX;
        (void)segLen;
    }

    // Rim warning beacons flanking the canyon chasm near the bridgehead.
    for (const float bx : {-56.0f, -28.0f, 28.0f, 56.0f}) {
        for (const float bz : {zSouth - 0.8f, zNorth + 0.8f}) {
            addVis(Vector3{bx, 2.6f, bz}, Vector3{0.6f, 1.2f, 0.6f},
                   kBridgeSteel, SurfaceKind::Metal);
            addVis(Vector3{bx, 3.4f, bz}, Vector3{0.55f, 0.45f, 0.55f},
                   kAmberGlow, SurfaceKind::Default, 0.0f, 0.0f, 0.0f, 1.0f, true);
            warningBeacons_.push_back(Vector3{bx, 3.4f, bz});
        }
    }

    // Dramatic canyon abyss floodlights near bridge abutments so the 42u drop
    // and stepped rocky cliff walls are clearly legible at night.
    if (lighting != nullptr) {
        for (const float lx : {-40.0f, 40.0f}) {
            const int lid = lighting->registerPointLight(
                Vector3{lx, -12.0f, canyonMidZ}, Vector3{0.96f, 0.58f, 0.30f},
                6.0f, 130.0f, false, 0, true);
            if (lid >= 0) lightIds_.push_back(lid);
        }
    }
    (void)depth;
}

void NorthFrontierSystem::buildIndustrialBridge(LightingSystem* lighting) {
    const float zSouth = spec_.southRimZ;      // 632
    const float zNorth = spec_.northRimZ;      // 768
    const float floorY = spec_.canyonFloorY;   // -42
    const float bHalf = spec_.bridgeHalfWidth; // 14 -> 28u total bridge width
    const float bridgeLen = (zNorth - zSouth) + 8.0f;  // 144u spanning both rims
    const float midZ = (zSouth + zNorth) * 0.5f;       // 700

    const auto addVis = [&](const Vector3& center, const Vector3& size, Color col,
                            SurfaceKind surf, float yaw = 0.0f, float pitch = 0.0f,
                            float roll = 0.0f, float taper = 1.0f,
                            bool emissive = false) {
        staticVisuals_.push_back(
            VisualBox{center, size, col, surf, yaw, pitch, roll, taper, emissive});
    };

    // 1. Walkable armored bridge deck slab (y = -1.8 .. 0.0u).
    solids_.push_back(SolidBox{
        Vector3{-bHalf, -1.8f, zSouth - 4.0f},
        Vector3{bHalf, 0.0f, zNorth + 4.0f},
        /*blocksNav=*/false, /*walkableTop=*/true, /*ceilingBlock=*/true});

    // Bridge carriageway asphalt deck, structural steel under-girders, lane
    // markings, armored crash parapets, and glowing cyan deck guide strips.
    constexpr float kDeckSeg = 24.0f;
    for (float z0 = zSouth - 4.0f; z0 < zNorth + 3.5f; z0 += kDeckSeg) {
        const float z1 = std::min(zNorth + 4.0f, z0 + kDeckSeg);
        const float cz = (z0 + z1) * 0.5f;
        const float slen = z1 - z0;

        // Roadway surface + thick steel girder substructure.
        addVis(Vector3{0.0f, -0.20f, cz}, Vector3{bHalf * 2.0f - 1.6f, 0.44f, slen},
               kBridgeAsphalt, SurfaceKind::Asphalt);
        addVis(Vector3{0.0f, -1.15f, cz}, Vector3{bHalf * 2.0f + 0.6f, 1.50f, slen},
               kBridgeSteel, SurfaceKind::Metal);

        // Twin yellow centerlines + solid white outer edge lines.
        for (const float s : {-0.45f, 0.45f}) {
            addVis(Vector3{s, 0.045f, cz}, Vector3{0.22f, 0.03f, slen},
                   kHazardYellow, SurfaceKind::Default);
        }
        for (const float s : {-1.0f, 1.0f}) {
            addVis(Vector3{s * (bHalf - 2.6f), 0.045f, cz},
                   Vector3{0.22f, 0.03f, slen}, kWhiteLine, SurfaceKind::Default);
            // Armored side crash parapet + steel upper guardrail + cyan edge strip.
            addVis(Vector3{s * (bHalf - 0.65f), 0.78f, cz},
                   Vector3{1.30f, 1.56f, slen}, kBridgeArmor, SurfaceKind::Metal,
                   0.0f, 0.0f, 0.0f, 0.78f);
            addVis(Vector3{s * (bHalf - 0.55f), 2.15f, cz},
                   Vector3{0.34f, 0.28f, slen}, kBridgeSteel, SurfaceKind::Metal);
            addVis(Vector3{s * (bHalf - 1.32f), 1.05f, cz},
                   Vector3{0.12f, 0.24f, slen * 0.82f}, kCyanGlow, SurfaceKind::Default,
                   0.0f, 0.0f, 0.0f, 1.0f, /*emissive=*/true);
        }
    }

    // Solid side parapets preventing players/AI from accidentally sliding off.
    for (const float s : {-1.0f, 1.0f}) {
        const float px = s * (bHalf - 0.65f);
        solids_.push_back(SolidBox{
            Vector3{px - 0.75f, 0.0f, zSouth - 3.0f},
            Vector3{px + 0.75f, 2.4f, zNorth + 3.0f},
            /*blocksNav=*/true, /*walkableTop=*/false, /*ceilingBlock=*/false});
    }

    // 2. Massive Canyon Abutment Piers + Under-Deck Steel Arch Truss Ribs.
    for (const float abZ : {zSouth + 3.0f, zNorth - 3.0f}) {
        for (const float side : {-1.0f, 1.0f}) {
            addVis(Vector3{side * (bHalf - 2.5f), (floorY - 1.8f) * 0.5f, abZ},
                   Vector3{6.5f, -floorY - 1.8f, 10.0f}, kBridgeConcrete,
                   SurfaceKind::Concrete, 0.0f, 0.0f, 0.0f, 0.90f);
            // Gateway bridgehead pylon monuments flanking road entrance.
            addVis(Vector3{side * (bHalf + 1.8f), 6.5f, abZ},
                   Vector3{3.6f, 13.0f, 4.4f}, kBridgeArmor, SurfaceKind::Metal,
                   0.0f, 0.0f, 0.0f, 0.76f);
            addVis(Vector3{side * (bHalf + 1.8f), 12.2f, abZ},
                   Vector3{2.4f, 0.8f, 3.8f}, kAmberGlow, SurfaceKind::Default,
                   0.0f, 0.0f, 0.0f, 1.0f, true);
        }
    }

    // Dramatic under-deck parabolic steel arch ribs curving down into the canyon.
    constexpr int kArchSteps = 12;
    const float archSpan = zNorth - zSouth - 8.0f;
    for (int i = 0; i < kArchSteps; ++i) {
        const float u0 = static_cast<float>(i) / static_cast<float>(kArchSteps) * 2.0f - 1.0f;
        const float u1 = static_cast<float>(i + 1) / static_cast<float>(kArchSteps) * 2.0f - 1.0f;
        const float za = midZ + u0 * (archSpan * 0.5f);
        const float zb = midZ + u1 * (archSpan * 0.5f);
        const float ya = -2.2f - 22.0f * (u0 * u0);
        const float yb = -2.2f - 22.0f * (u1 * u1);
        const float dz = zb - za;
        const float dy = yb - ya;
        const float segLen = std::sqrt(dz * dz + dy * dy);
        const float pitch = -std::atan2(dy, dz);
        const float zm = (za + zb) * 0.5f;
        const float ym = (ya + yb) * 0.5f;
        for (const float side : {-1.0f, 1.0f}) {
            addVis(Vector3{side * (bHalf - 2.2f), ym, zm},
                   Vector3{1.8f, 2.2f, segLen + 0.5f}, kBridgeSteel, SurfaceKind::Metal,
                   0.0f, pitch, 0.0f);
            // Vertical steel spandrel column connecting arch rib up to bridge deck.
            const float colH = std::max(0.5f, -1.8f - ym);
            if (colH > 1.5f) {
                addVis(Vector3{side * (bHalf - 2.2f), ym + colH * 0.5f, zm},
                       Vector3{1.0f, colH, 1.0f}, kBridgeArmor, SurfaceKind::Metal);
            }
        }
        // Transverse sway-bracing strut tying the twin arch ribs underneath.
        addVis(Vector3{0.0f, ym, zm}, Vector3{(bHalf - 2.2f) * 2.0f, 1.0f, 1.0f},
               kBridgeSteel, SurfaceKind::Metal);
    }

    // 3. Twin Towering Futuristic Cable-Stayed Pylons at z = 672 and z = 728.
    const float pylonZs[2] = {zSouth + 40.0f, zNorth - 40.0f};
    constexpr float kPylonTopY = 48.0f;
    for (float pz : pylonZs) {
        for (const float side : {-1.0f, 1.0f}) {
            const float px = side * (bHalf + 1.6f);
            // Lower reinforced canyon foundation pier plunging to y = -42.
            addVis(Vector3{px, floorY * 0.5f, pz}, Vector3{4.6f, -floorY, 6.2f},
                   kBridgeConcrete, SurfaceKind::Concrete, 0.0f, 0.0f, 0.0f, 0.88f);
            // Towering beveled dark-steel futuristic pylon spire (y = 0 .. 48u).
            addVis(Vector3{px, kPylonTopY * 0.5f, pz},
                   Vector3{3.6f, kPylonTopY, 5.2f}, kBridgeArmor, SurfaceKind::Metal,
                   0.0f, 0.0f, 0.0f, 0.56f);
            // Glowing vertical cyan energy spine along the inner face of each pylon.
            addVis(Vector3{px - side * 1.45f, 22.0f, pz},
                   Vector3{0.35f, 34.0f, 0.90f}, kCyanGlow, SurfaceKind::Default,
                   0.0f, 0.0f, 0.0f, 1.0f, true);
            // Aviation warning beacon atop each spire peak.
            addVis(Vector3{px, kPylonTopY + 1.0f, pz}, Vector3{1.2f, 1.4f, 1.2f},
                   kCrimsonGlow, SurfaceKind::Default, 0.0f, 0.0f, 0.0f, 1.0f, true);
            bridgeCyanBeacons_.push_back(Vector3{px, kPylonTopY + 1.2f, pz});
        }

        // Dual massive overhead futuristic cross-portal truss decks linking the twin spires.
        for (const float portalY : {24.0f, 42.5f}) {
            addVis(Vector3{0.0f, portalY, pz},
                   Vector3{(bHalf + 1.6f) * 2.0f + 2.0f, 3.2f, 3.8f},
                   kBridgeSteel, SurfaceKind::Metal, 0.0f, 0.0f, 0.0f, 0.85f);
            addVis(Vector3{0.0f, portalY, pz - 1.98f},
                   Vector3{bHalf * 1.65f, 0.55f, 0.16f}, kCyanGlow,
                   SurfaceKind::Default, 0.0f, 0.0f, 0.0f, 1.0f, true);
            addVis(Vector3{0.0f, portalY, pz + 1.98f},
                   Vector3{bHalf * 1.65f, 0.55f, 0.16f}, kCyanGlow,
                   SurfaceKind::Default, 0.0f, 0.0f, 0.0f, 1.0f, true);
        }

        // Fanned angled steel stay-cables radiating from pylon upper crown down to deck.
        for (const float dirZ : {-1.0f, 1.0f}) {
            for (int c = 1; c <= 4; ++c) {
                const float anchorY = 26.0f + static_cast<float>(c) * 4.8f;
                const float deckZ = pz + dirZ * (static_cast<float>(c) * 8.2f);
                const float dz = deckZ - pz;
                const float dy = 1.4f - anchorY;
                const float cLen = std::sqrt(dz * dz + dy * dy);
                const float pitch = -std::atan2(dy, dz);
                for (const float side : {-1.0f, 1.0f}) {
                    addVis(Vector3{side * (bHalf + 0.4f), (anchorY + 1.4f) * 0.5f,
                                   (pz + deckZ) * 0.5f},
                           Vector3{0.26f, 0.26f, cLen}, kBridgeArmor, SurfaceKind::Metal,
                           0.0f, pitch, 0.0f);
                }
            }
        }

        // Overhead bridge floodlights illuminating the entire roadway at night.
        if (lighting != nullptr) {
            const int lid = lighting->registerPointLight(
                Vector3{0.0f, 21.5f, pz}, Vector3{0.78f, 0.92f, 1.0f},
                4.8f, 88.0f, false, 0, true);
            if (lid >= 0) lightIds_.push_back(lid);
        }
    }

    // Center-span bridge floodlight so the middle of the canyon bridge is bright.
    if (lighting != nullptr) {
        const int lid = lighting->registerPointLight(
            Vector3{0.0f, 18.0f, midZ}, Vector3{0.84f, 0.94f, 1.0f},
            4.2f, 76.0f, false, 0, true);
        if (lid >= 0) lightIds_.push_back(lid);
    }
    (void)bridgeLen;
}

void NorthFrontierSystem::buildMountainRangeAndBlockedTunnel(LightingSystem* lighting) {
    const float halfX = arenaSize_ * 0.5f;      // 600
    const float mStartZ = spec_.mountainStartZ; // 824
    const float mLimitZ = spec_.northLimitZ;    // 960
    const float tZ = spec_.tunnelPortalZ;       // 828
    const float tHalfW = spec_.tunnelHalfWidth; // 12
    const float tH = spec_.tunnelHeight;        // 18

    const auto addVis = [&](const Vector3& center, const Vector3& size, Color col,
                            SurfaceKind surf, float yaw = 0.0f, float pitch = 0.0f,
                            float roll = 0.0f, float taper = 1.0f,
                            bool emissive = false) {
        staticVisuals_.push_back(
            VisualBox{center, size, col, surf, yaw, pitch, roll, taper, emissive});
    };

    // 1. Towering Jagged Multi-Peak Mountain Range blocking the entire north edge!
    // Three overlapping geological ridge bands (foothills, main crags, colossal skyline peaks).
    const float minX = -halfX - eastExtension_;
    const float maxX = halfX + westExtension_;
    const float spanX = maxX - minX;
    // Band A: Rocky foothill spurs (z ~ 830..865, h = 42..76u), leaving tunnel forecourts clear.
    const int bandACount = std::max(24, static_cast<int>(std::ceil(spanX / 50.0f)));
    for (int i = 0; i < bandACount; ++i) {
        const float px = minX + 25.0f + static_cast<float>(i) * 50.0f;
        if (px > maxX - 12.0f) break;
        if (std::fabs(px) < tHalfW + 24.0f) continue;  // central tunnel massif handled cleanly below
        bool nearHighwayTunnel = false;
        for (const auto& ht : spec_.highwayTunnels) {
            if (std::fabs(px - ht.portalPos.x) < ht.halfWidth + 28.0f) {
                nearHighwayTunnel = true;
                break;
            }
        }
        if (nearHighwayTunnel) continue;
        const uint32_t s = 0xA100u + static_cast<uint32_t>(i) * 313u;
        const float h = randRange(s ^ 1u, 44.0f, 78.0f);
        const float w = randRange(s ^ 2u, 62.0f, 88.0f);
        const float d = randRange(s ^ 3u, 52.0f, 78.0f);
        const float pz = mStartZ + 22.0f + randRange(s ^ 4u, 0.0f, 22.0f);
        addVis(Vector3{px, h * 0.48f, pz}, Vector3{w, h, d}, kMountainBase,
               SurfaceKind::Concrete, randRange(s ^ 5u, -0.25f, 0.25f), 0.0f, 0.0f,
               randRange(s ^ 6u, 0.16f, 0.30f));
    }

    // Band B: Mid-range jagged mountain walls (z ~ 868..912, h = 80..128u).
    const int bandBCount = std::max(18, static_cast<int>(std::ceil(spanX / 66.5f)));
    for (int i = 0; i < bandBCount; ++i) {
        const float px = minX + 34.0f + static_cast<float>(i) * 66.5f;
        if (px > maxX - 14.0f) break;
        const uint32_t s = 0xB200u + static_cast<uint32_t>(i) * 419u;
        const float h = randRange(s ^ 1u, 82.0f, 128.0f);
        const float w = randRange(s ^ 2u, 88.0f, 124.0f);
        const float d = randRange(s ^ 3u, 74.0f, 104.0f);
        const float pz = mStartZ + 58.0f + randRange(s ^ 4u, -8.0f, 18.0f);
        addVis(Vector3{px, h * 0.48f, pz}, Vector3{w, h, d}, kMountainMid,
               SurfaceKind::Concrete, randRange(s ^ 5u, -0.30f, 0.30f), 0.0f, 0.0f,
               randRange(s ^ 6u, 0.12f, 0.22f));
        // Pale moonlit upper peak crag cap.
        addVis(Vector3{px, h * 0.84f, pz}, Vector3{w * 0.34f, h * 0.36f, d * 0.34f},
               kMountainPeak, SurfaceKind::Concrete, randRange(s ^ 7u, 0.0f, 0.5f),
               0.0f, 0.0f, 0.10f);
    }

    // Band C: Colossal back skyline massif peaks sealing off the horizon (z ~ 915..955, h = 125..170u).
    const int bandCCount = std::max(12, static_cast<int>(std::ceil(spanX / 100.0f)));
    for (int i = 0; i < bandCCount; ++i) {
        const float px = minX + 50.0f + static_cast<float>(i) * 100.0f;
        if (px > maxX - 18.0f) break;
        const uint32_t s = 0xC300u + static_cast<uint32_t>(i) * 571u;
        const float h = randRange(s ^ 1u, 124.0f, 168.0f);
        const float w = randRange(s ^ 2u, 125.0f, 165.0f);
        const float d = randRange(s ^ 3u, 90.0f, 120.0f);
        const float pz = mLimitZ - 26.0f + randRange(s ^ 4u, -10.0f, 10.0f);
        addVis(Vector3{px, h * 0.48f, pz}, Vector3{w, h, d}, kMountainMid,
               SurfaceKind::Concrete, randRange(s ^ 5u, -0.22f, 0.22f), 0.0f, 0.0f,
               0.14f);
        addVis(Vector3{px, h * 0.86f, pz}, Vector3{w * 0.36f, h * 0.34f, d * 0.36f},
               kMountainPeak, SurfaceKind::Concrete, randRange(s ^ 7u, -0.4f, 0.4f),
               0.0f, 0.0f, 0.08f);
    }

    // Central towering peak rising directly over the mountain tunnel bore (x = 0).
    addVis(Vector3{0.0f, 64.0f, tZ + 48.0f}, Vector3{132.0f, 132.0f, 92.0f},
           kMountainMid, SurfaceKind::Concrete, 0.0f, 0.0f, 0.0f, 0.16f);
    addVis(Vector3{0.0f, 118.0f, tZ + 52.0f}, Vector3{48.0f, 46.0f, 42.0f},
           kMountainPeak, SurfaceKind::Concrete, 0.12f, 0.0f, 0.0f, 0.10f);
    // Flanking sheer rock cliffs framing the tunnel portal cut.
    for (const float side : {-1.0f, 1.0f}) {
        addVis(Vector3{side * (tHalfW + 26.0f), 32.0f, tZ + 18.0f},
               Vector3{42.0f, 66.0f, 46.0f}, kMountainBase, SurfaceKind::Concrete,
               side * 0.14f, 0.0f, 0.0f, 0.30f);
    }

    // Solid mountain collision barrier wall across the entire north frontier
    // (leaving only the shallow tunnel forecourt up to the blocked mouth).
    solids_.push_back(SolidBox{
        Vector3{minX, 0.0f, mStartZ - 2.0f},
        Vector3{-(tHalfW + 5.0f), 90.0f, mLimitZ},
        /*blocksNav=*/true, /*walkableTop=*/false, /*ceilingBlock=*/false});
    solids_.push_back(SolidBox{
        Vector3{tHalfW + 5.0f, 0.0f, mStartZ - 2.0f},
        Vector3{maxX, 90.0f, mLimitZ},
        /*blocksNav=*/true, /*walkableTop=*/false, /*ceilingBlock=*/false});

    // 2. Monumental Reinforced Concrete & Armored Steel Tunnel Portal (x = 0, z = 828).
    // Flanking heavy chamfered concrete portal buttresses & retaining wing walls.
    for (const float side : {-1.0f, 1.0f}) {
        addVis(Vector3{side * (tHalfW + 3.2f), tH * 0.56f, tZ + 4.0f},
               Vector3{6.4f, tH * 1.12f, 14.0f}, kTunnelConcrete, SurfaceKind::Concrete,
               0.0f, 0.0f, 0.0f, 0.86f);
        // Angled wing-wall buttress fanning outward toward the north road.
        addVis(Vector3{side * (tHalfW + 7.5f), 7.5f, tZ - 3.5f},
               Vector3{7.2f, 15.0f, 8.5f}, kTunnelConcrete, SurfaceKind::Concrete,
               side * 0.32f, 0.0f, 0.0f, 0.72f);
        // Tunnel interior concrete side-lining walls extending into the mountain.
        addVis(Vector3{side * (tHalfW + 0.8f), tH * 0.5f, tZ + 14.0f},
               Vector3{2.2f, tH, 24.0f}, kTunnelConcrete, SurfaceKind::Concrete);
    }
    // Massive concrete & steel overhead tunnel portal brow + vaulted lintel.
    addVis(Vector3{0.0f, tH + 3.8f, tZ + 6.0f},
           Vector3{tHalfW * 2.0f + 13.5f, 7.6f, 18.0f}, kTunnelConcrete,
           SurfaceKind::Concrete, 0.0f, 0.0f, 0.0f, 0.90f);
    addVis(Vector3{0.0f, tH + 0.8f, tZ - 2.6f},
           Vector3{tHalfW * 2.0f + 8.0f, 2.2f, 1.8f}, kBridgeSteel,
           SurfaceKind::Metal);
    // Hazard yellow chevron bar + glowing crimson "TUNNEL SEALED" beacon strip.
    addVis(Vector3{0.0f, tH + 2.3f, tZ - 3.1f},
           Vector3{tHalfW * 1.90f, 0.90f, 0.36f}, kHazardYellow, SurfaceKind::Default);
    addVis(Vector3{0.0f, tH + 4.2f, tZ - 3.1f},
           Vector3{tHalfW * 1.50f, 0.95f, 0.42f}, kCrimsonGlow, SurfaceKind::Default,
           0.0f, 0.0f, 0.0f, 1.0f, /*emissive=*/true);
    warningBeacons_.push_back(Vector3{-tHalfW * 0.75f, tH + 4.2f, tZ - 3.3f});
    warningBeacons_.push_back(Vector3{ tHalfW * 0.75f, tH + 4.2f, tZ - 3.3f});

    // 3. BLOCKED-OFF TUNNEL INTERIOR:
    //    (a) Massive sealed ribbed armored steel blast bulkhead doors at z = tZ + 9.
    addVis(Vector3{0.0f, tH * 0.5f, tZ + 9.5f},
           Vector3{tHalfW * 2.0f + 0.8f, tH, 2.8f}, kBlastDoorSteel, SurfaceKind::Metal);
    for (const float rx : {-7.5f, -2.5f, 2.5f, 7.5f}) {
        addVis(Vector3{rx, tH * 0.5f, tZ + 7.9f}, Vector3{1.1f, tH - 1.2f, 0.8f},
               kBridgeArmor, SurfaceKind::Metal);
    }
    // Diagonal steel locking rams + glowing crimson LOCKED bar on the blast doors.
    addVis(Vector3{0.0f, tH * 0.54f, tZ + 7.6f},
           Vector3{tHalfW * 1.8f, 1.4f, 0.9f}, kHazardYellow, SurfaceKind::Metal);
    addVis(Vector3{0.0f, tH * 0.72f, tZ + 7.5f},
           Vector3{tHalfW * 1.3f, 0.75f, 0.4f}, kCrimsonGlow, SurfaceKind::Default,
           0.0f, 0.0f, 0.0f, 1.0f, true);

    //    (b) Chaotic collapsed rockfall boulder heap + shattered concrete chunks
    //        completely sealing the tunnel entrance in front of the blast doors!
    struct BoulderSpec {
        float x, y, z, sx, sy, sz, yaw, pitch, taper;
        bool concrete;
    };
    const BoulderSpec rockfall[] = {
        { 0.0f, 4.6f, tZ + 3.2f, 11.5f, 9.5f, 8.8f,  0.22f,  0.08f, 0.45f, false},
        {-7.2f, 3.8f, tZ + 2.4f,  9.2f, 7.8f, 7.6f, -0.35f, -0.05f, 0.52f, false},
        { 7.4f, 4.1f, tZ + 2.8f,  9.6f, 8.2f, 7.8f,  0.41f,  0.10f, 0.48f, false},
        {-3.5f, 2.4f, tZ - 0.8f,  7.6f, 5.2f, 6.4f,  0.55f,  0.15f, 0.55f, false},
        { 4.2f, 2.6f, tZ - 1.0f,  8.0f, 5.4f, 6.2f, -0.48f, -0.12f, 0.50f, false},
        { 0.2f, 8.4f, tZ + 4.8f,  8.8f, 6.2f, 6.8f,  0.18f,  0.06f, 0.36f, false},
        {-8.6f, 1.8f, tZ - 2.6f,  5.4f, 3.8f, 4.6f,  0.30f,  0.12f, 0.60f, true},
        { 8.2f, 1.9f, tZ - 2.4f,  5.6f, 4.0f, 4.8f, -0.26f, -0.18f, 0.58f, true},
        { 0.0f, 1.7f, tZ - 3.6f,  6.8f, 3.4f, 4.4f,  0.10f,  0.24f, 0.72f, true},
        {-4.8f, 5.8f, tZ + 4.4f,  7.4f, 5.6f, 5.8f, -0.42f,  0.08f, 0.42f, false},
        { 5.2f, 5.9f, tZ + 4.2f,  7.2f, 5.8f, 5.8f,  0.36f, -0.06f, 0.44f, false},
    };
    for (const BoulderSpec& b : rockfall) {
        addVis(Vector3{b.x, b.y, b.z}, Vector3{b.sx, b.sy, b.sz},
               b.concrete ? kTunnelConcrete : kRockBoulder,
               SurfaceKind::Concrete, b.yaw, b.pitch, 0.0f, b.taper);
    }

    //    (c) Concrete roadblock Jersey barriers + warning light stanchions across
    //        the road right in front of the collapsed tunnel mouth (z = tZ - 7).
    for (const float bx : {-8.5f, -2.8f, 2.8f, 8.5f}) {
        const float yaw = (bx < 0.0f) ? 0.14f : -0.14f;
        addVis(Vector3{bx, 1.15f, tZ - 7.5f}, Vector3{4.8f, 2.3f, 1.35f},
               kBridgeConcrete, SurfaceKind::Concrete, yaw, 0.0f, 0.0f, 0.65f);
        addVis(Vector3{bx, 2.38f, tZ - 7.5f}, Vector3{4.4f, 0.28f, 0.96f},
               kHazardYellow, SurfaceKind::Default, yaw);
    }
    for (const float lx : {-11.5f, 11.5f}) {
        addVis(Vector3{lx, 3.0f, tZ - 8.0f}, Vector3{0.65f, 6.0f, 0.65f},
               kBridgeSteel, SurfaceKind::Metal);
        addVis(Vector3{lx, 6.3f, tZ - 8.0f}, Vector3{0.85f, 0.65f, 0.85f},
               kCrimsonGlow, SurfaceKind::Default, 0.0f, 0.0f, 0.0f, 1.0f, true);
        warningBeacons_.push_back(Vector3{lx, 6.3f, tZ - 8.0f});
    }

    // Solid collision volume blocking the entire sealed tunnel mouth & rockfall.
    solids_.push_back(SolidBox{
        Vector3{-tHalfW - 5.0f, 0.0f, tZ - 8.5f},
        Vector3{ tHalfW + 5.0f, tH + 8.0f, mLimitZ},
        /*blocksNav=*/true, /*walkableTop=*/false, /*ceilingBlock=*/false});

    // Dramatic red/amber floodlights + cool moonlight mountain uplight so the
    // collapsed tunnel portal, rockfall, and towering mountain massif read cleanly at night!
    if (lighting != nullptr) {
        const int lid1 = lighting->registerPointLight(
            Vector3{0.0f, 14.0f, tZ - 14.0f}, Vector3{1.0f, 0.36f, 0.24f},
            5.6f, 92.0f, false, 0, true);
        if (lid1 >= 0) lightIds_.push_back(lid1);
        const int lid2 = lighting->registerPointLight(
            Vector3{0.0f, 8.0f, tZ - 24.0f}, Vector3{0.96f, 0.82f, 0.56f},
            4.2f, 78.0f, false, 0, true);
        if (lid2 >= 0) lightIds_.push_back(lid2);
        const int lid3 = lighting->registerPointLight(
            Vector3{0.0f, 38.0f, tZ - 22.0f}, Vector3{0.68f, 0.78f, 0.96f},
            6.2f, 135.0f, false, 0, true);
        if (lid3 >= 0) lightIds_.push_back(lid3);
    }

    // 4. ELEVATED BLOCKED-OFF MOUNTAIN TUNNEL PORTALS FOR THE NORTH RAISED
    //    HIGHWAY CANYON BRIDGES (NW & NE diagonal spurs entering the mountains!):
    for (const auto& ht : spec_.highwayTunnels) {
        const float yaw = ht.yaw;
        const float cosY = std::cos(yaw);
        const float sinY = std::sin(yaw);
        // Local +Z advances into mountain bore, local +X points right (matches Highway.cpp spurPt!).
        const float fwdX = sinY;
        const float fwdZ = cosY;
        const float rightX = cosY;
        const float rightZ = -sinY;
        const float baseY = ht.portalPos.y;
        const float hw = ht.halfWidth;
        const float th = ht.height;

        const auto tunPt = [&](float lx, float ly, float lz) {
            return Vector3{
                ht.portalPos.x + rightX * lx + fwdX * lz,
                baseY + ly,
                ht.portalPos.z + rightZ * lx + fwdZ * lz,
            };
        };

        // Dedicated towering rocky massif rising directly behind & above this tunnel bore,
        // plus flanking sheer cliff walls framing the angled rock cut!
        addVis(tunPt(0.0f, 64.0f - baseY, 44.0f), Vector3{128.0f, 132.0f, 92.0f},
               kMountainMid, SurfaceKind::Concrete, yaw, 0.0f, 0.0f, 0.16f);
        addVis(tunPt(0.0f, 118.0f - baseY, 48.0f), Vector3{46.0f, 46.0f, 42.0f},
               kMountainPeak, SurfaceKind::Concrete, yaw + 0.12f, 0.0f, 0.0f, 0.10f);
        for (const float side : {-1.0f, 1.0f}) {
            addVis(tunPt(side * (hw + 24.0f), 32.0f - baseY, 16.0f),
                   Vector3{40.0f, 66.0f, 46.0f}, kMountainBase, SurfaceKind::Concrete,
                   yaw + side * 0.14f, 0.0f, 0.0f, 0.30f);
        }

        // Solid concrete substructure abutment anchoring the elevated tunnel portal to bedrock (y=0).
        if (baseY > 0.5f) {
            addVis(tunPt(0.0f, -baseY * 0.5f, 6.0f),
                   Vector3{hw * 2.0f + 16.0f, baseY + 0.4f, 20.0f},
                   kTunnelConcrete, SurfaceKind::Concrete, yaw, 0.0f, 0.0f, 0.94f);
        }

        // Flanking heavy chamfered concrete portal buttresses, angled wing walls & bore lining.
        for (const float side : {-1.0f, 1.0f}) {
            addVis(tunPt(side * (hw + 3.0f), th * 0.56f, 4.0f),
                   Vector3{6.0f, th * 1.12f, 14.0f}, kTunnelConcrete, SurfaceKind::Concrete,
                   yaw, 0.0f, 0.0f, 0.86f);
            addVis(tunPt(side * (hw + 7.2f), 7.2f, -3.4f),
                   Vector3{6.8f, 14.4f, 8.2f}, kTunnelConcrete, SurfaceKind::Concrete,
                   yaw + side * 0.30f, 0.0f, 0.0f, 0.72f);
            addVis(tunPt(side * (hw + 0.8f), th * 0.5f, 13.5f),
                   Vector3{2.2f, th, 22.0f}, kTunnelConcrete, SurfaceKind::Concrete, yaw);
        }

        // Overhead concrete portal brow, vaulted steel lintel, yellow chevron & crimson SEALED bar.
        addVis(tunPt(0.0f, th + 3.6f, 6.0f),
               Vector3{hw * 2.0f + 13.0f, 7.2f, 18.0f}, kTunnelConcrete,
               SurfaceKind::Concrete, yaw, 0.0f, 0.0f, 0.90f);
        addVis(tunPt(0.0f, th + 0.7f, -2.5f),
               Vector3{hw * 2.0f + 7.6f, 2.1f, 1.8f}, kBridgeSteel,
               SurfaceKind::Metal, yaw);
        addVis(tunPt(0.0f, th + 2.2f, -3.0f),
               Vector3{hw * 1.88f, 0.85f, 0.36f}, kHazardYellow, SurfaceKind::Default, yaw);
        addVis(tunPt(0.0f, th + 4.0f, -3.0f),
               Vector3{hw * 1.48f, 0.92f, 0.42f}, kCrimsonGlow, SurfaceKind::Default,
               yaw, 0.0f, 0.0f, 1.0f, /*emissive=*/true);
        warningBeacons_.push_back(tunPt(-hw * 0.74f, th + 4.0f, -3.2f));
        warningBeacons_.push_back(tunPt( hw * 0.74f, th + 4.0f, -3.2f));

        // Massive sealed ribbed armored steel blast bulkhead doors sealing the bore!
        addVis(tunPt(0.0f, th * 0.5f, 9.0f),
               Vector3{hw * 2.0f + 0.8f, th, 2.8f}, kBlastDoorSteel, SurfaceKind::Metal, yaw);
        for (const float rx : {-7.0f, -2.3f, 2.3f, 7.0f}) {
            addVis(tunPt(rx, th * 0.5f, 7.4f), Vector3{1.05f, th - 1.2f, 0.8f},
                   kBridgeArmor, SurfaceKind::Metal, yaw);
        }
        addVis(tunPt(0.0f, th * 0.54f, 7.1f),
               Vector3{hw * 1.78f, 1.35f, 0.9f}, kHazardYellow, SurfaceKind::Metal, yaw);
        addVis(tunPt(0.0f, th * 0.72f, 7.0f),
               Vector3{hw * 1.28f, 0.72f, 0.4f}, kCrimsonGlow, SurfaceKind::Default,
               yaw, 0.0f, 0.0f, 1.0f, true);

        // Collapsed rockfall boulder heap & shattered concrete sealing the tunnel mouth!
        struct TunBoulder { float lx, ly, lz, sx, sy, sz, dyaw, pitch, taper; bool conc; };
        const TunBoulder rocks[] = {
            { 0.0f, 4.4f,  3.0f, 10.8f, 9.0f, 8.4f,  0.22f,  0.08f, 0.45f, false},
            {-6.8f, 3.6f,  2.2f,  8.8f, 7.4f, 7.2f, -0.34f, -0.05f, 0.52f, false},
            { 6.8f, 3.9f,  2.6f,  9.2f, 7.8f, 7.4f,  0.40f,  0.10f, 0.48f, false},
            {-3.4f, 2.3f, -0.9f,  7.2f, 4.8f, 6.0f,  0.52f,  0.14f, 0.55f, false},
            { 4.0f, 2.5f, -1.1f,  7.6f, 5.0f, 5.8f, -0.46f, -0.12f, 0.50f, false},
            { 0.2f, 8.0f,  4.4f,  8.4f, 5.8f, 6.4f,  0.18f,  0.06f, 0.36f, false},
            {-7.6f, 1.7f, -2.8f,  5.2f, 3.6f, 4.4f,  0.30f,  0.12f, 0.60f, true},
            { 7.4f, 1.8f, -2.6f,  5.4f, 3.8f, 4.6f, -0.26f, -0.16f, 0.58f, true},
            { 0.0f, 1.6f, -3.8f,  6.4f, 3.2f, 4.2f,  0.10f,  0.22f, 0.72f, true},
        };
        for (const TunBoulder& rb : rocks) {
            addVis(tunPt(rb.lx, rb.ly, rb.lz), Vector3{rb.sx, rb.sy, rb.sz},
                   rb.conc ? kTunnelConcrete : kRockBoulder, SurfaceKind::Concrete,
                   yaw + rb.dyaw, rb.pitch, 0.0f, rb.taper);
        }

        // Concrete Jersey roadblock barriers + flashing warning stanchions on the deck!
        for (const float bx : {-7.6f, -2.5f, 2.5f, 7.6f}) {
            const float byaw = yaw + ((bx < 0.0f) ? 0.14f : -0.14f);
            addVis(tunPt(bx, 1.15f, -7.8f), Vector3{4.4f, 2.3f, 1.30f},
                   kBridgeConcrete, SurfaceKind::Concrete, byaw, 0.0f, 0.0f, 0.65f);
            addVis(tunPt(bx, 2.38f, -7.8f), Vector3{4.0f, 0.26f, 0.92f},
                   kHazardYellow, SurfaceKind::Default, byaw);
        }
        for (const float lx : {-10.2f, 10.2f}) {
            addVis(tunPt(lx, 2.9f, -8.2f), Vector3{0.60f, 5.8f, 0.60f},
                   kBridgeSteel, SurfaceKind::Metal, yaw);
            addVis(tunPt(lx, 6.1f, -8.2f), Vector3{0.82f, 0.62f, 0.82f},
                   kCrimsonGlow, SurfaceKind::Default, yaw, 0.0f, 0.0f, 1.0f, true);
            warningBeacons_.push_back(tunPt(lx, 6.1f, -8.2f));
        }

        // Solid rotated OBB collision volume sealing the elevated tunnel bore & rockfall!
        const Vector3 blockC = tunPt(0.0f, th * 0.5f, 4.0f);
        solids_.push_back(SolidBox{
            Vector3{blockC.x - (hw + 4.0f), baseY - 0.5f, blockC.z - 12.5f},
            Vector3{blockC.x + (hw + 4.0f), baseY + th + 6.0f, blockC.z + 12.5f},
            /*blocksNav=*/true, /*walkableTop=*/false, /*ceilingBlock=*/false, yaw});

        // Dramatic tunnel portal warning floodlights + canyon bridge pylon illumination!
        if (lighting != nullptr) {
            const int hl1 = lighting->registerPointLight(
                tunPt(0.0f, 12.5f, -6.5f), Vector3{1.0f, 0.42f, 0.26f},
                8.5f, 92.0f, false, 0, true);
            if (hl1 >= 0) lightIds_.push_back(hl1);
            const int hl2 = lighting->registerPointLight(
                tunPt(0.0f, 34.0f, -155.0f), Vector3{0.74f, 0.90f, 1.0f},
                9.5f, 155.0f, false, 0, true);
            if (hl2 >= 0) lightIds_.push_back(hl2);
            const int hl3 = lighting->registerPointLight(
                tunPt(0.0f, 32.0f, -238.0f), Vector3{0.68f, 0.88f, 1.0f},
                9.5f, 155.0f, false, 0, true);
            if (hl3 >= 0) lightIds_.push_back(hl3);
        }
    }
}

void NorthFrontierSystem::ensureStaticCache() const {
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
    const float minX = -arenaSize_ * 0.5f - eastExtension_;
    const float spanX = std::max(1.0f, arenaSize_ + eastExtension_ + westExtension_);

    Vector3 p[LightingSystem::kCubeVertexCount];
    Vector3 n[LightingSystem::kCubeVertexCount];
    Vector2 t[LightingSystem::kCubeVertexCount];

    for (const VisualBox& vb : staticVisuals_) {
        const float u = (vb.center.x - minX) / spanX;
        const int secIdx = std::clamp(static_cast<int>(std::floor(u * kSectionCount)),
                                      0, kSectionCount - 1);
        SectionAccum& sa = secAcc[static_cast<size_t>(secIdx)];
        const int si = static_cast<int>(vb.surface);
        MeshAccum& a = sa.acc[si];
        if (a.pos.size() / 3 + LightingSystem::kCubeVertexCount >= 65500) continue;

        const float bottomY = vb.center.y - vb.size.y * 0.5f;
        const bool groundSeated =
            vb.pitch == 0.0f && vb.roll == 0.0f &&
            ((bottomY <= 0.12f && bottomY >= -2.5f) ||
             (bottomY <= spec_.canyonFloorY + 0.5f));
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

void NorthFrontierSystem::collide(Vector3& pos, float radius, float bodyTop) const {
    if (!spec_.enabled) return;
    if (pos.z < spec_.southRimZ - 16.0f) return;

    for (const SolidBox& sb : solids_) {
        if (pos.y >= sb.max.y - 0.05f || pos.y + bodyTop <= sb.min.y + 0.05f) continue;
        const Vector3 center{(sb.min.x + sb.max.x) * 0.5f, 0.0f,
                             (sb.min.z + sb.max.z) * 0.5f};
        const Vector3 half{(sb.max.x - sb.min.x) * 0.5f, 0.0f,
                           (sb.max.z - sb.min.z) * 0.5f};
        if (sb.walkableTop &&
            geom::pointNearObbXz(pos, 0.0f, center, half, sb.yaw)) {
            continue;
        }
        geom::pushOutCircleObbXz(pos, radius, center, half, sb.yaw);
    }
}

bool NorthFrontierSystem::isBlockedXZ(const Vector3& pos, float radius,
                                      float levelY, float bodyTop) const {
    if (!spec_.enabled) return false;
    if (pos.z < spec_.southRimZ - 8.0f) return false;
    if (inCanyonChasm(pos.x, pos.z) && levelY >= -2.0f) return true;
    for (const SolidBox& sb : solids_) {
        if (!sb.blocksNav) continue;
        if (levelY >= sb.max.y - 0.05f || levelY + bodyTop <= sb.min.y + 0.05f) continue;
        const Vector3 center{(sb.min.x + sb.max.x) * 0.5f, 0.0f,
                             (sb.min.z + sb.max.z) * 0.5f};
        const Vector3 half{(sb.max.x - sb.min.x) * 0.5f, 0.0f,
                           (sb.max.z - sb.min.z) * 0.5f};
        if (geom::pointNearObbXz(pos, radius, center, half, sb.yaw)) return true;
    }
    return false;
}

float NorthFrontierSystem::groundHeight(const Vector3& pos, float bodyY,
                                        float stepUp) const {
    if (!spec_.enabled) return 0.0f;
    if (pos.z <= spec_.southRimZ || pos.z >= spec_.northRimZ) return 0.0f;
    if (onBridgeDeck(pos.x, pos.z, 0.25f) && bodyY + stepUp >= -0.35f) {
        return 0.0f;
    }
    return spec_.canyonFloorY;
}

float NorthFrontierSystem::ceilingAbove(const Vector3& pos, float fromY) const {
    if (!spec_.enabled) return 1e30f;
    if (fromY >= -1.8f) return 1e30f;
    if (onBridgeDeck(pos.x, pos.z, 0.25f)) return -1.8f;
    return 1e30f;
}

bool NorthFrontierSystem::rayHit(const Ray& ray, float maxDistance,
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
        float t = -1.0f;
        if (std::fabs(sb.yaw) > 1e-4f) {
            const Vector3 c = Vector3Scale(Vector3Add(sb.min, sb.max), 0.5f);
            const Vector3 h = Vector3Scale(Vector3Subtract(sb.max, sb.min), 0.5f);
            t = geom::rayObb(ray.position, ray.direction, c, h, sb.yaw, 0.0f, bestT);
        } else {
            t = geom::rayAabb(ray.position, ray.direction, box, bestT);
        }
        if (t >= 0.0f && t < bestT) {
            hit = true;
            bestT = t;
            if (normalOut != nullptr) {
                const Vector3 pt = Vector3Add(ray.position, Vector3Scale(ray.direction, t));
                bestN = std::fabs(sb.yaw) > 1e-4f
                            ? Vector3{-std::sin(sb.yaw), 0.0f, -std::cos(sb.yaw)}
                            : aabbNormalAt(box, pt);
            }
        }
    }
    if (hit) {
        hitDistOut = bestT;
        if (normalOut != nullptr) *normalOut = bestN;
    }
    return hit;
}

void NorthFrontierSystem::draw(const LightingSystem& lighting,
                               const geom::Frustum* frustum,
                               const Vector3& cameraPos,
                               float /*timeSec*/) const {
    if (!spec_.enabled) return;
    // Fast global Z-band range reject: skips the entire northern frontier when in the city.
    const float maxFog = lighting.activeCullRange(24.0f);
    if (cameraPos.z < spec_.southRimZ - maxFog) return;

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
}

void NorthFrontierSystem::drawEffects(const Vector3& cameraPos, float timeSec) const {
    if (!spec_.enabled) return;
    const float maxFog = LightingSystem::kFogEnd * 1.4f;
    if (cameraPos.z < spec_.southRimZ - maxFog) return;
    const float fogEndSq = maxFog * maxFog;
    const float pulse = 0.55f + 0.45f * std::sin(timeSec * 5.2f);
    BeginBlendMode(BLEND_ADDITIVE);
    rlDisableDepthMask();
    for (const Vector3& bp : warningBeacons_) {
        if (Vector3DistanceSqr(cameraPos, bp) > fogEndSq) continue;
        const unsigned char a = static_cast<unsigned char>(130.0f + 95.0f * pulse);
        DrawSphere(bp, 1.15f + 0.35f * pulse, Color{255, 68, 42, a});
    }
    for (const Vector3& cp : bridgeCyanBeacons_) {
        if (Vector3DistanceSqr(cameraPos, cp) > fogEndSq) continue;
        DrawSphere(cp, 1.45f, Color{255, 64, 48, 175});
    }
    rlEnableDepthMask();
    EndBlendMode();
}
