#include "world/Highway.hpp"

#include "core/DamageSystem.hpp"

#include <algorithm>
#include <cmath>

namespace {
// Deck top matches a 3-storey building: 0.6 foundation + 3 * 3.0 floors.
constexpr float kDeckTop = 9.6f;
constexpr float kDeckThickness = 1.0f;
constexpr float kDeckWidth = 12.0f;
constexpr float kRampRun = 40.0f;
constexpr float kRailHeight = 0.8f;
constexpr float kRailThickness = 0.7f;
constexpr float kPillarSize = 1.5f;
constexpr float kPillarSpacing = 20.0f;
/** Containment slack for surface sampling (deck seams, edges). */
constexpr float kSurfaceMargin = 0.25f;
/** Deck segment overlap so seams stay covered across chords. */
constexpr float kDeckOverlap = 0.15f;
/** Gap debris pile tuning. */
constexpr int kPilesPerGap = 3;
constexpr int kGapPileChunks = 5;
/** Stub rubble pile tuning. */
constexpr int kStubChunks = 8;

uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float randFromSeed(uint32_t seed, float min, float max) {
    return min + (static_cast<float>(hash32(seed) & 0xFFFFFFu) / 0xFFFFFFu) * (max - min);
}

float angleDelta(float a, float b) {
    float d = std::fmod(a - b + PI, 2.0f * PI);
    if (d < 0.0f) d += 2.0f * PI;
    return d - PI;
}

bool deckSurfaceContains(const BuildingPiece& piece, const Vector3& pos) {
    const float c = std::cos(piece.yaw);
    const float s = std::sin(piece.yaw);
    const float dx = pos.x - piece.center.x;
    const float dz = pos.z - piece.center.z;
    const float lx = dx * c - dz * s;
    const float lz = dx * s + dz * c;
    return std::fabs(lx) <= piece.half.x + kSurfaceMargin &&
           std::fabs(lz) <= piece.half.z + kSurfaceMargin;
}
}  // namespace

Highway createHighway(const Vector3& center, float halfLength, DamageSystem& damageSystem) {
    Highway highway;
    Building& building = highway.building;
    building.origin = center;
    // A single AABB over the deck/ramps would read as a solid wall hiding the
    // support pillars and any destroyed gaps; draw Far-tier pieces instead.
    building.allowSilhouette = false;
    highway.deckTop_ = kDeckTop;
    // floors = 1 puts the deck/ramps/rails (floorIndex -1, y >= 3.6) above the
    // collapse roof line: destroying >40% of the pillars drops them all.
    building.floors = 1;
    building.collapsedFloors.assign(1, 0);

    const float x = center.x;
    const float deckHalfZ = halfLength - kRampRun;
    const float deckBottom = kDeckTop - kDeckThickness;

    // Deck segments.
    constexpr int kDeckSegments = 20;
    const float segmentLength = (deckHalfZ * 2.0f) / static_cast<float>(kDeckSegments);
    for (int i = 0; i < kDeckSegments; ++i) {
        const float z =
            center.z - deckHalfZ + segmentLength * (static_cast<float>(i) + 0.5f);
        addBuildingPiece(building, damageSystem, PieceType::HighwayDeck, -1,
                         Vector3{x, kDeckTop - kDeckThickness * 0.5f, z},
                         Vector3{kDeckWidth, kDeckThickness, segmentLength}, 0.0f,
                         pieceColor(PieceType::HighwayDeck));
    }

    // Edge rails (guard the deck; ground-level bodies pass beneath).
    for (const float side : {-1.0f, 1.0f}) {
        for (int i = 0; i < kDeckSegments; ++i) {
            const float z =
                center.z - deckHalfZ + segmentLength * (static_cast<float>(i) + 0.5f);
            addBuildingPiece(building, damageSystem, PieceType::HighwayRail, -1,
                             Vector3{x + side * (kDeckWidth * 0.5f - kRailThickness * 0.5f),
                                     kDeckTop + kRailHeight * 0.5f, z},
                             Vector3{kRailThickness, kRailHeight, segmentLength}, 0.0f,
                             pieceColor(PieceType::HighwayRail));
        }
    }

    // Support pillars (PieceType::Pillar: feeds the collapse ratio and
    // registers as a ground obstacle automatically), inset half a spacing
    // from the deck ends so no pillar sits on a spawn/road crossing.
    for (float z = -deckHalfZ + kPillarSpacing * 0.5f; z < deckHalfZ;
         z += kPillarSpacing) {
        addBuildingPiece(building, damageSystem, PieceType::Pillar, -1,
                         Vector3{x, deckBottom * 0.5f, center.z + z},
                         Vector3{kPillarSize, deckBottom, kPillarSize}, 0.0f,
                         pieceColor(PieceType::Pillar));
    }

    // End ramps: tilted slabs from just inside the boundary walls up to the
    // deck ends. The base inset keeps the first ramp cells on nav-walkable
    // ground (the boundary-wall clearance would otherwise sever the ground ->
    // ramp transition in the navigation graph).
    const float baseInset = 1.5f;
    const auto addRamp = [&](float zLow, float zHigh) {
        const float run = std::fabs(zHigh - zLow);
        const float slopeLength = std::sqrt(run * run + kDeckTop * kDeckTop);
        const float pitch = std::atan2(kDeckTop, run);
        const float midZ = (zLow + zHigh) * 0.5f;
        BuildingPiece* ramp = addBuildingPiece(
            building, damageSystem, PieceType::HighwayRamp, -1,
            Vector3{x, kDeckTop * 0.5f, midZ},
            Vector3{kDeckWidth, kDeckThickness, slopeLength * 0.5f}, 0.0f,
            pieceColor(PieceType::HighwayRamp));
        // Rising toward +z means the +z end is up: negative pitch about X in
        // the rayObb/drawCube convention.
        ramp->fallPitch = (zHigh > zLow) ? -pitch : pitch;
        highway.ramps_.push_back(Highway::RampSurface{
            Vector3{x, 0.0f, zLow}, Vector3{x, 0.0f, zHigh},
            0.0f, kDeckTop, kDeckWidth * 0.5f, ramp});
    };
    addRamp(center.z - halfLength + baseInset, center.z - deckHalfZ);  // south on-ramp
    addRamp(center.z + halfLength - baseInset, center.z + deckHalfZ);  // north off-ramp

    building.boundsMin =
        Vector3{x - kDeckWidth * 0.5f - 1.0f, 0.0f, center.z - halfLength - 1.0f};
    building.boundsMax = Vector3{x + kDeckWidth * 0.5f + 1.0f,
                                 kDeckTop + kRailHeight + 1.0f, center.z + halfLength + 1.0f};
    for (const auto& p : building.pieces) {
        if (!p) continue;
        if (p->type == PieceType::HighwayDeck) {
            highway.surfacePieces_.push_back(p.get());
            highway.deckPieces_.push_back(p.get());
        } else if (p->type == PieceType::HighwayRail) {
            highway.surfacePieces_.push_back(p.get());
        }
    }
    highway.buildSurfaceGrid();
    return highway;
}

Highway createHighway(const HighwaySpec& spec, DamageSystem& damageSystem,
                      const std::vector<CityRoad>* roads,
                      const CircularRoadSpec* circularRoad) {
    Highway highway;
    Building& building = highway.building;
    building.origin = spec.center;
    // The oval ring's bounds enclose the whole city; never collapse it into
    // one silhouette box (that would hide the ring, pillars and deck gaps).
    building.allowSilhouette = false;
    highway.deckTop_ = spec.deckTop;
    building.floors = 1;
    building.collapsedFloors.assign(1, 0);

    const auto isOnAnyRoad = [&](float x, float z, float pad) -> bool {
        if (circularRoad != nullptr && circularRoad->enabled) {
            const float dx = x - circularRoad->center.x;
            const float dz = z - circularRoad->center.z;
            const float r = std::hypot(dx, dz);
            if (r >= circularRoad->radius - circularRoad->halfWidth - pad &&
                r <= circularRoad->radius + circularRoad->halfWidth + pad) {
                return true;
            }
        }
        if (roads != nullptr) {
            const Vector3 p{x, 0.0f, z};
            for (const CityRoad& road : *roads) {
                if (geom::pointNearObbXz(p, pad, road.center, road.half, road.yaw)) {
                    return true;
                }
            }
        }
        return false;
    };

    const auto addBreakableSignPiece = [&](const Vector3& center, const Vector3& size,
                                           float yaw, Color col, float hp) -> int {
        const int idx = static_cast<int>(building.pieces.size());
        BuildingPiece* piece = addBuildingPiece(
            building, damageSystem, PieceType::RoofEdge, -1,
            center, size, yaw, col);
        piece->health = hp;
        piece->maxHealth = hp;
        piece->surfaceOverride = SurfaceKind::Metal;
        piece->fragileWalkThrough = true;
        return idx;
    };

    const int segmentCount = std::max(4, spec.segmentCount);
    const float step = 2.0f * PI / static_cast<float>(segmentCount);
    const float cx = spec.center.x;
    const float cz = spec.center.z;
    const float rx = spec.radiusX;
    const float rz = spec.radiusZ;
    const float deckBottom = spec.deckTop - spec.deckThickness;
    const float chordLengthExtra = kDeckOverlap;

    std::vector<char> destroyed(static_cast<size_t>(segmentCount), 0);
    for (int index : spec.destroyedSegments) {
        if (index >= 0 && index < segmentCount) destroyed[static_cast<size_t>(index)] = 1;
    }
    const float crossFlareR =
        spec.hasCentralCrossBranch ? std::min(34.0f, rz * 0.16f) : 0.0f;
    // Keep the oval junctions intact where the East-West cross-branch AND all 4
    // outward diagonal corner spurs (NW, NE, SE, SW) merge into the oval highway!
    if (spec.hasCentralCrossBranch) {
        const float keepArc =
            std::atan2(spec.crossBranchWidth * 0.5f + crossFlareR + 6.0f, std::max(1.0f, rz)) + step;
        for (int i = 0; i < segmentCount; ++i) {
            const float ang = step * (static_cast<float>(i) + 0.5f);
            if (std::fabs(angleDelta(ang, 0.0f)) <= keepArc ||
                std::fabs(angleDelta(ang, PI)) <= keepArc) {
                destroyed[static_cast<size_t>(i)] = 0;
            }
        }
    }
    for (const HighwaySpurSpec& spur : spec.spurs) {
        const float sinA = std::sin(spur.ringAngle);
        const float cosA = std::cos(spur.ringAngle);
        const float localR = std::max(1.0f, std::hypot(rx * sinA, rz * cosA));
        const float keepArc = (spur.width * 0.5f + spur.flareRadius + 8.0f) / localR + step;
        for (int i = 0; i < segmentCount; ++i) {
            const float ang = step * (static_cast<float>(i) + 0.5f);
            if (std::fabs(angleDelta(ang, spur.ringAngle)) <= keepArc) {
                destroyed[static_cast<size_t>(i)] = 0;
            }
        }
    }

    const auto ellipsePoint = [&](float angle) {
        return Vector3{cx + rx * std::cos(angle), 0.0f, cz + rz * std::sin(angle)};
    };
    const auto railSkippedAtMerge = [&](int segment, float sideSign) {
        const float segmentCenterAngle = step * (static_cast<float>(segment) + 0.5f);
        if (spec.hasCentralCrossBranch && sideSign < 0.0f) {
            // Open inner parapet across the full curved trumpet merge flare!
            const float branchHalfArc =
                std::atan2(spec.crossBranchWidth * 0.5f + crossFlareR, std::max(1.0f, rz)) +
                0.35f * step;
            if (std::fabs(angleDelta(segmentCenterAngle, 0.0f)) <= branchHalfArc ||
                std::fabs(angleDelta(segmentCenterAngle, PI)) <= branchHalfArc) {
                return true;
            }
        }
        if (sideSign > 0.0f) {
            // Open outer parapet across each diagonal corner spur's curved merge flare!
            for (const HighwaySpurSpec& spur : spec.spurs) {
                const float sinA = std::sin(spur.ringAngle);
                const float cosA = std::cos(spur.ringAngle);
                const float localR = std::max(1.0f, std::hypot(rx * sinA, rz * cosA));
                const float spurHalfArc =
                    (spur.width * 0.5f + spur.flareRadius) / localR + 0.45f * step;
                if (std::fabs(angleDelta(segmentCenterAngle, spur.ringAngle)) <= spurHalfArc) {
                    return true;
                }
            }
        }
        for (const HighwayRampSpec& ramp : spec.ramps) {
            const float rampSide = ramp.side >= 0 ? 1.0f : -1.0f;
            if (rampSide != sideSign) continue;
            // Open the outer/inner parapet across the curved ramp merge arc so
            // traffic transitions seamlessly from ramp onto the 4-lane highway.
            const HighwayRampPoint splitPt =
                sampleHighwayRamp(spec, ramp, ramp.curveSplitT);
            const float mergeHalfArc =
                std::max(1.6f * step, std::fabs(angleDelta(ramp.angle, splitPt.theta)) * 0.65f);
            const float mergeMidAngle = ramp.angle - mergeHalfArc * 0.55f;
            if (std::fabs(angleDelta(segmentCenterAngle, mergeMidAngle)) <=
                mergeHalfArc + 0.75f * step) {
                return true;
            }
        }
        return false;
    };

    const Color colYellowLine{226, 178, 52, 255};
    const Color colWhiteLine{222, 224, 218, 255};
    const Color colMedianConcrete{116, 120, 126, 255};
    const Color colSteelGirder{56, 62, 70, 255};
    const Color colPierConcrete{118, 122, 126, 255};
    const Color colSignGreen{34, 134, 96, 255};
    const Color colSignGlow{96, 232, 182, 255};
    const Color colLampGlow{255, 224, 152, 255};
    const Color colAmberStud{255, 174, 52, 255};
    const Color colGuardSteel{84, 92, 102, 255};

    // --- Deck + rails + realistic 4-lane highway architectural details ---------
    for (int i = 0; i < segmentCount; ++i) {
        if (destroyed[static_cast<size_t>(i)]) continue;
        const float angleA = step * static_cast<float>(i);
        const float angleB = step * static_cast<float>(i + 1);
        const Vector3 pa = ellipsePoint(angleA);
        const Vector3 pb = ellipsePoint(angleB);
        const float dx = pb.x - pa.x;
        const float dz = pb.z - pa.z;
        const float chordLen = std::sqrt(dx * dx + dz * dz);
        if (chordLen < 1.0e-4f) continue;

        const float yaw = std::atan2(dx, dz);
        const float cosYaw = std::cos(yaw);
        const float sinYaw = std::sin(yaw);
        const float midX = (pa.x + pb.x) * 0.5f;
        const float midZ = (pa.z + pb.z) * 0.5f;
        const float span = chordLen + chordLengthExtra;
        const auto deckPt = [&](float localX, float y, float localZ = 0.0f) {
            return Vector3{
                midX + localX * cosYaw + localZ * sinYaw,
                y,
                midZ - localX * sinYaw + localZ * cosYaw,
            };
        };

        const int deckIdx = static_cast<int>(building.pieces.size());
        addBuildingPiece(building, damageSystem, PieceType::HighwayDeck, -1,
                         Vector3{midX, spec.deckTop - spec.deckThickness * 0.5f, midZ},
                         Vector3{spec.deckWidth, spec.deckThickness, span}, yaw,
                         pieceColor(PieceType::HighwayDeck));

        // 1. Center concrete Jersey median barrier + twin yellow center lines.
        const float halfW = spec.deckWidth * 0.5f;
        building.visualDecors.push_back(VisualDecor{
            deckIdx, deckPt(0.0f, spec.deckTop + 0.44f),
            Vector3{1.05f, 0.88f, span}, yaw, 0.0f, 0.0f,
            colMedianConcrete, SurfaceKind::Concrete, false,
            LightingSystem::kFaceNoBottom, DecorShape::Box, 0.52f});
        for (const float sSide : {-1.0f, 1.0f}) {
            // Double yellow median edge stripes.
            building.visualDecors.push_back(VisualDecor{
                deckIdx, deckPt(sSide * 0.92f, spec.deckTop + 0.025f),
                Vector3{0.20f, 0.03f, span}, yaw, 0.0f, 0.0f,
                colYellowLine, SurfaceKind::Default, false,
                LightingSystem::kFaceNoBottom});
            // Dashed white lane divider splitting each 2-lane carriageway into 4 total lanes.
            if (halfW >= 9.0f) {
                const float laneDivX = sSide * (halfW * 0.48f);
                building.visualDecors.push_back(VisualDecor{
                    deckIdx, deckPt(laneDivX, spec.deckTop + 0.025f),
                    Vector3{0.22f, 0.03f, chordLen * 0.48f}, yaw, 0.0f, 0.0f,
                    colWhiteLine, SurfaceKind::Default, false,
                    LightingSystem::kFaceNoBottom});
            }
            // Solid white outer shoulder stripe.
            const float shoulderX = sSide * (halfW - spec.railThickness - 0.55f);
            building.visualDecors.push_back(VisualDecor{
                deckIdx, deckPt(shoulderX, spec.deckTop + 0.025f),
                Vector3{0.22f, 0.03f, span}, yaw, 0.0f, 0.0f,
                colWhiteLine, SurfaceKind::Default, false,
                LightingSystem::kFaceNoBottom});
        }
        // Subtle glowing amber reflector stud atop the median every 2 chords.
        if ((i & 1) == 0) {
            building.visualDecors.push_back(VisualDecor{
                deckIdx, deckPt(0.0f, spec.deckTop + 0.92f),
                Vector3{0.26f, 0.14f, 0.48f}, yaw, 0.0f, 0.0f,
                colAmberStud, SurfaceKind::Default, true,
                LightingSystem::kFaceNoBottom});
        }

        // 2. Under-deck structural steel longitudinal box girders + transverse crossbeam.
        const float girderY = deckBottom - 0.42f;
        for (const float gx : {-halfW * 0.66f, 0.0f, halfW * 0.66f}) {
            building.visualDecors.push_back(VisualDecor{
                deckIdx, deckPt(gx, girderY),
                Vector3{0.85f, 0.84f, span}, yaw, 0.0f, 0.0f,
                colSteelGirder, SurfaceKind::Metal, false,
                LightingSystem::kFaceAll});
        }
        building.visualDecors.push_back(VisualDecor{
            deckIdx, deckPt(0.0f, deckBottom - 0.30f),
            Vector3{spec.deckWidth - 1.4f, 0.56f, 0.72f}, yaw, 0.0f, 0.0f,
            colSteelGirder, SurfaceKind::Metal, false,
            LightingSystem::kFaceAll});

        // 3. Outer crash parapets + top steel tubular guardrail.
        for (const float sideSign : {-1.0f, 1.0f}) {
            if (railSkippedAtMerge(i, sideSign)) continue;
            const float localX =
                sideSign * (halfW - spec.railThickness * 0.5f);
            const int railIdx = static_cast<int>(building.pieces.size());
            addBuildingPiece(building, damageSystem, PieceType::HighwayRail, -1,
                             deckPt(localX, spec.deckTop + spec.railHeight * 0.5f),
                             Vector3{spec.railThickness, spec.railHeight, span}, yaw,
                             pieceColor(PieceType::HighwayRail));
            building.visualDecors.push_back(VisualDecor{
                railIdx, deckPt(localX, spec.deckTop + spec.railHeight + 0.24f),
                Vector3{0.26f, 0.20f, span}, yaw, 0.0f, 0.0f,
                colGuardSteel, SurfaceKind::Metal, false,
                LightingSystem::kFaceAll});
        }

        // 4. Twin-arm median highway lamp standards (every 5 chords).
        if (i % 5 == 2 && !railSkippedAtMerge(i, 1.0f) && !railSkippedAtMerge(i, -1.0f)) {
            const float poleH = 6.2f;
            building.visualDecors.push_back(VisualDecor{
                deckIdx, deckPt(0.0f, spec.deckTop + 0.85f + poleH * 0.5f),
                Vector3{0.34f, poleH, 0.34f}, yaw, 0.0f, 0.0f,
                colGuardSteel, SurfaceKind::Metal, false,
                LightingSystem::kFaceNoBottom, DecorShape::RoundColumn});
            building.visualDecors.push_back(VisualDecor{
                deckIdx, deckPt(0.0f, spec.deckTop + 0.85f + poleH),
                Vector3{5.8f, 0.24f, 0.28f}, yaw, 0.0f, 0.0f,
                colGuardSteel, SurfaceKind::Metal, false,
                LightingSystem::kFaceAll});
            for (const float armS : {-2.6f, 2.6f}) {
                building.visualDecors.push_back(VisualDecor{
                    deckIdx, deckPt(armS, spec.deckTop + 0.72f + poleH),
                    Vector3{0.95f, 0.16f, 0.55f}, yaw, 0.0f, 0.0f,
                    colLampGlow, SurfaceKind::Default, true,
                    LightingSystem::kFaceAll});
            }
        }

        // 5. Overhead steel truss highway sign gantries spanning all 4 lanes.
        //    Every sign panel, truss chord, and post is a fragile destructible
        //    BuildingPiece so walking or jumping through them breaks them apart
        //    into flying debris!
        if (i % 10 == 4 && !railSkippedAtMerge(i, 1.0f) && !railSkippedAtMerge(i, -1.0f)) {
            const float gH = 6.5f;
            const float postX = halfW + 0.35f;
            for (const float sSide : {-1.0f, 1.0f}) {
                addBreakableSignPiece(
                    deckPt(sSide * postX, spec.deckTop + gH * 0.5f),
                    Vector3{0.75f, gH, 0.75f}, yaw, colSteelGirder, 22.0f);
            }
            // Twin horizontal truss chords spanning the 4-lane roadway.
            addBreakableSignPiece(
                deckPt(0.0f, spec.deckTop + gH - 0.35f),
                Vector3{spec.deckWidth + 1.4f, 0.42f, 0.65f}, yaw, colSteelGirder, 18.0f);
            addBreakableSignPiece(
                deckPt(0.0f, spec.deckTop + gH - 1.55f),
                Vector3{spec.deckWidth + 1.4f, 0.38f, 0.65f}, yaw, colSteelGirder, 18.0f);
            // Dual illuminated green/teal overhead directional exit sign panels
            // positioned so even small robots walking along the deck smash straight
            // through them into debris!
            for (const float sx : {-halfW * 0.46f, halfW * 0.46f}) {
                const int signIdx = addBreakableSignPiece(
                    deckPt(sx, spec.deckTop + gH - 1.15f),
                    Vector3{6.4f, 2.15f, 0.40f}, yaw, colSignGreen, 16.0f);
                building.visualDecors.push_back(VisualDecor{
                    signIdx, deckPt(sx, spec.deckTop + gH - 1.15f, 0.24f),
                    Vector3{5.6f, 0.34f, 0.08f}, yaw, 0.0f, 0.0f,
                    colSignGlow, SurfaceKind::Default, true,
                    LightingSystem::kFaceAll});
                building.visualDecors.push_back(VisualDecor{
                    signIdx, deckPt(sx, spec.deckTop + gH - 1.15f, -0.24f),
                    Vector3{5.6f, 0.34f, 0.08f}, yaw, 0.0f, 0.0f,
                    colSignGlow, SurfaceKind::Default, true,
                    LightingSystem::kFaceAll});
            }
        }
    }

    // --- Support piers every 2 segments: road-clearing straddle portal bents --
    //     When city road geometry is supplied, every bent straddles the edges
    //     of any road running underneath (or steps clear of perpendicular
    //     cross-streets / intersections) so NO pillar ever stands in the middle
    //     of a road!
    const float pierRoadPad = spec.pillarSize * 0.5f + 1.1f;
    const int boundaryCount = segmentCount / 2;
    for (int j = 0; j < boundaryCount; ++j) {
        const int boundary = 2 * j;
        bool nearGap = false;
        for (int offset = -2; offset <= 2; ++offset) {
            int seg = (boundary + offset) % segmentCount;
            if (seg < 0) seg += segmentCount;
            if (destroyed[static_cast<size_t>(seg)]) {
                nearGap = true;
                break;
            }
        }
        const float angle = 2.0f * PI * static_cast<float>(boundary) /
                            static_cast<float>(segmentCount);
        const Vector3 base = ellipsePoint(angle);
        if (nearGap) {
            if (!isOnAnyRoad(base.x, base.z, 2.2f)) {
                addRubbleMound(building, damageSystem,
                               0x7100u + static_cast<uint32_t>(boundary) * 131u,
                               Vector3{base.x, 0.0f, base.z}, 0.0f, 2.4f, 2.4f, 2.2f,
                               kStubChunks, -1);
            }
            continue;
        }

        const bool hasRoadLayout = (roads != nullptr && !roads->empty()) ||
                                   (circularRoad != nullptr && circularRoad->enabled);
        const float dAngles[5] = {0.0f, step * 0.45f, -step * 0.45f,
                                  step * 0.90f, -step * 0.90f};
        const float lateralMults[3] = {0.42f, 0.49f, 0.56f};
        const int maxAngleTries = hasRoadLayout ? 5 : 1;
        const int maxLatTries = hasRoadLayout ? 3 : 1;

        bool placedBent = false;
        for (int ai = 0; ai < maxAngleTries && !placedBent; ++ai) {
            const float candAng = angle + dAngles[ai];
            const Vector3 candBase = ellipsePoint(candAng);
            const Vector3 nextP = ellipsePoint(candAng + step * 0.5f);
            const Vector3 prevP = ellipsePoint(candAng - step * 0.5f);
            const float pyaw = std::atan2(nextP.x - prevP.x, nextP.z - prevP.z);
            const float cpy = std::cos(pyaw);
            const float spy = std::sin(pyaw);

            for (int li = 0; li < maxLatTries && !placedBent; ++li) {
                const float twinOff = spec.deckWidth * lateralMults[li];
                const float lxA = -twinOff;
                const float lxB =  twinOff;
                const float wxA = candBase.x + lxA * cpy;
                const float wzA = candBase.z - lxA * spy;
                const float wxB = candBase.x + lxB * cpy;
                const float wzB = candBase.z - lxB * spy;
                if (hasRoadLayout &&
                    (isOnAnyRoad(wxA, wzA, pierRoadPad) ||
                     isOnAnyRoad(wxB, wzB, pierRoadPad))) {
                    continue;
                }

                // Twin flanking destructible concrete portal columns off the road,
                // linked overhead by a sculpted hammerhead cap beam!
                int firstPillarIdx = -1;
                const Vector2 legPos[2] = {{wxA, wzA}, {wxB, wzB}};
                for (int k = 0; k < 2; ++k) {
                    const int pIdx = static_cast<int>(building.pieces.size());
                    if (firstPillarIdx < 0) firstPillarIdx = pIdx;
                    addBuildingPiece(building, damageSystem, PieceType::Pillar, -1,
                                     Vector3{legPos[k].x, (deckBottom - 1.15f) * 0.5f, legPos[k].y},
                                     Vector3{spec.pillarSize, deckBottom - 1.15f, spec.pillarSize},
                                     pyaw, colPierConcrete);
                    building.visualDecors.push_back(VisualDecor{
                        pIdx, Vector3{legPos[k].x, 0.55f, legPos[k].y},
                        Vector3{2.45f, 1.1f, 2.45f}, pyaw, 0.0f, 0.0f,
                        colMedianConcrete, SurfaceKind::Concrete, false,
                        LightingSystem::kFaceNoBottom, DecorShape::Box, 0.80f});
                }
                const float capSpan = std::max(spec.deckWidth - 1.2f, twinOff * 2.0f + 1.8f);
                building.visualDecors.push_back(VisualDecor{
                    firstPillarIdx, Vector3{candBase.x, deckBottom - 0.85f, candBase.z},
                    Vector3{capSpan, 1.45f, 2.25f}, pyaw, 0.0f, 0.0f,
                    colPierConcrete, SurfaceKind::Concrete, false,
                    LightingSystem::kFaceAll, DecorShape::Box, 0.88f});
                placedBent = true;
            }
        }
    }

    // --- Gap rubble piles (3 per contiguous destroyed run) -------------------
    int runIndex = 0;
    for (int i = 0; i < segmentCount; ++i) {
        if (!destroyed[static_cast<size_t>(i)]) continue;
        const int prev = (i - 1 + segmentCount) % segmentCount;
        if (destroyed[static_cast<size_t>(prev)]) continue;  // not a run start

        std::vector<int> run;
        int cursor = i;
        while (destroyed[static_cast<size_t>(cursor)] &&
               static_cast<int>(run.size()) < segmentCount) {
            run.push_back(cursor);
            cursor = (cursor + 1) % segmentCount;
        }
        const int len = static_cast<int>(run.size());
        const int pileCount = std::min(kPilesPerGap, len);
        for (int p = 0; p < pileCount; ++p) {
            const int pos = len == 1 ? 0 : (p * (len - 1)) / std::max(1, pileCount - 1);
            const int seg = run[static_cast<size_t>(std::clamp(pos, 0, len - 1))];
            const float angle = step * (static_cast<float>(seg) + 0.5f);
            const Vector3 centerPoint = ellipsePoint(angle);
            const uint32_t seed =
                0x9100u + static_cast<uint32_t>(runIndex) * 0x101u +
                static_cast<uint32_t>(p) * 0x37u + 0x9e3779b9u;
            const float radius = randFromSeed(seed ^ 0x1u, 5.0f, 7.5f);
            const float height = randFromSeed(seed ^ 0x2u, 1.4f, 2.5f);
            addRubbleMound(building, damageSystem, seed,
                           Vector3{centerPoint.x, 0.0f, centerPoint.z}, 0.0f, radius,
                           radius, height, kGapPileChunks, 0);
        }
        ++runIndex;
    }

    // --- Curved on/off ramps (curving smoothly into the 4-lane deck at top) --
    for (const HighwayRampSpec& ramp : spec.ramps) {
        const int rampSegments = std::max(1, ramp.segments);
        const float sideSign = ramp.side >= 0 ? 1.0f : -1.0f;

        HighwayRampPoint prev = sampleHighwayRamp(spec, ramp, 0.0f);
        for (int k = 0; k < rampSegments; ++k) {
            const float t1 = static_cast<float>(k + 1) / static_cast<float>(rampSegments);
            const float tMid = (static_cast<float>(k) + 0.5f) / static_cast<float>(rampSegments);
            const HighwayRampPoint next = sampleHighwayRamp(spec, ramp, t1);
            const float dx = next.x - prev.x;
            const float dz = next.z - prev.z;
            const float run = std::sqrt(dx * dx + dz * dz);
            if (run < 1.0e-4f) {
                prev = next;
                continue;
            }
            const float dy = next.h - prev.h;
            const float slopeLength = std::sqrt(run * run + dy * dy);
            const float yaw = std::atan2(dx, dz);
            const float pitch = -std::atan2(dy, run);
            const float midX = (prev.x + next.x) * 0.5f;
            const float midZ = (prev.z + next.z) * 0.5f;
            const float midH = (prev.h + next.h) * 0.5f;
            const float cosPitch = run / slopeLength;
            const float centerY = midH - spec.deckThickness * 0.5f * cosPitch;
            const float cosYaw = std::cos(yaw);
            const float sinYaw = std::sin(yaw);

            const int rampPieceIdx = static_cast<int>(building.pieces.size());
            BuildingPiece* piece = addBuildingPiece(
                building, damageSystem, PieceType::HighwayRamp, -1,
                Vector3{midX, centerY, midZ},
                Vector3{ramp.width, spec.deckThickness, slopeLength + 0.35f}, yaw,
                pieceColor(PieceType::HighwayRamp));
            piece->fallPitch = pitch;

            // Ramp crash barriers: outer rail runs all the way to merge; inner
            // rail stops cleanly once the ramp curves onto the highway deck!
            const bool inMergeCurve = tMid > ramp.curveSplitT - 0.04f;
            for (const float rSide : {-1.0f, 1.0f}) {
                // Determine which local side faces the highway deck vs outside.
                const Vector3 sideVec{rSide * cosYaw, 0.0f, -rSide * sinYaw};
                const Vector3 toCenter{cx - midX, 0.0f, cz - midZ};
                const bool facesDeck =
                    (sideVec.x * toCenter.x + sideVec.z * toCenter.z) * sideSign > 0.0f;
                if (inMergeCurve && facesDeck) continue;
                const float lx = rSide * (ramp.width * 0.5f - 0.35f);
                building.visualDecors.push_back(VisualDecor{
                    rampPieceIdx,
                    Vector3{midX + lx * cosYaw, midH + 0.45f, midZ - lx * sinYaw},
                    Vector3{0.55f, 0.90f, slopeLength + 0.25f}, yaw, pitch, 0.0f,
                    colMedianConcrete, SurfaceKind::Concrete, false,
                    LightingSystem::kFaceAll});
            }
            // Center dashed ramp lane stripe.
            if ((k & 1) == 0) {
                building.visualDecors.push_back(VisualDecor{
                    rampPieceIdx, Vector3{midX, midH + 0.03f, midZ},
                    Vector3{0.20f, 0.03f, slopeLength * 0.60f}, yaw, pitch, 0.0f,
                    colWhiteLine, SurfaceKind::Default, false,
                    LightingSystem::kFaceNoBottom});
            }
            // Concrete support piers under elevated ramp sections — skip or straddle
            // if the ramp passes over a ground road!
            if (midH >= 2.8f && (k % 3 == 1) && !inMergeCurve) {
                const float pierH = midH - spec.deckThickness * 0.85f;
                if (pierH > 1.2f) {
                    if (!isOnAnyRoad(midX, midZ, 1.8f)) {
                        building.visualDecors.push_back(VisualDecor{
                            rampPieceIdx, Vector3{midX, pierH * 0.5f, midZ},
                            Vector3{1.4f, pierH, 1.4f}, yaw, 0.0f, 0.0f,
                            colPierConcrete, SurfaceKind::Concrete, false,
                            LightingSystem::kFaceNoBottom, DecorShape::RoundColumn});
                    } else {
                        const float sideOff = ramp.width * 0.5f + 1.4f;
                        const float rxA = midX - sideOff * cosYaw;
                        const float rzA = midZ + sideOff * sinYaw;
                        const float rxB = midX + sideOff * cosYaw;
                        const float rzB = midZ - sideOff * sinYaw;
                        if (!isOnAnyRoad(rxA, rzA, 1.4f) && !isOnAnyRoad(rxB, rzB, 1.4f)) {
                            for (const Vector2 lp : {Vector2{rxA, rzA}, Vector2{rxB, rzB}}) {
                                building.visualDecors.push_back(VisualDecor{
                                    rampPieceIdx, Vector3{lp.x, pierH * 0.5f, lp.y},
                                    Vector3{1.2f, pierH, 1.2f}, yaw, 0.0f, 0.0f,
                                    colPierConcrete, SurfaceKind::Concrete, false,
                                    LightingSystem::kFaceNoBottom, DecorShape::RoundColumn});
                            }
                            building.visualDecors.push_back(VisualDecor{
                                rampPieceIdx, Vector3{midX, pierH - 0.45f, midZ},
                                Vector3{sideOff * 2.0f + 1.2f, 0.90f, 1.4f}, yaw, 0.0f, 0.0f,
                                colPierConcrete, SurfaceKind::Concrete, false,
                                LightingSystem::kFaceAll});
                        }
                    }
                }
            }

            highway.ramps_.push_back(Highway::RampSurface{
                Vector3{prev.x, 0.0f, prev.z}, Vector3{next.x, 0.0f, next.z}, prev.h,
                next.h, ramp.width * 0.5f, piece});
            prev = next;
        }
    }

    // --- East-West Central Cross-Branch Viaduct (branches off East & West of
    //     the oval highway and meets in the middle intersecting the Central Tower!) ---
    if (spec.hasCentralCrossBranch && rx > 60.0f) {
        const float branchW = spec.crossBranchWidth;
        const float branchHalfW = branchW * 0.5f;
        const float xMinB = cx - rx + spec.deckWidth * 0.35f;
        const float xMaxB = cx + rx - spec.deckWidth * 0.35f;
        const float totalSpan = xMaxB - xMinB;
        const int segs = std::max(8, static_cast<int>(std::round(totalSpan / 16.0f)));
        const float segLen = totalSpan / static_cast<float>(segs);
        const float deckY = spec.deckTop - spec.deckThickness * 0.5f;
        const float clearCentral = spec.centralClearHalfX;

        for (int i = 0; i < segs; ++i) {
            const float sx = xMinB + (static_cast<float>(i) + 0.5f) * segLen;
            const float spanX = segLen + kDeckOverlap;
            const bool insideCentral = std::fabs(sx - cx) < clearCentral + 1.0f;
            const int deckIdx = static_cast<int>(building.pieces.size());
            addBuildingPiece(building, damageSystem, PieceType::HighwayDeck, -1,
                             Vector3{sx, deckY, cz},
                             Vector3{spanX, spec.deckThickness, branchW}, 0.0f,
                             pieceColor(PieceType::HighwayDeck));

            // Lane markings + under-deck structural steel box girders.
            for (const float sSide : {-1.0f, 1.0f}) {
                const float shoulderZ = cz + sSide * (branchHalfW - spec.railThickness - 0.55f);
                building.visualDecors.push_back(VisualDecor{
                    deckIdx, Vector3{sx, spec.deckTop + 0.025f, shoulderZ},
                    Vector3{spanX, 0.03f, 0.22f}, 0.0f, 0.0f, 0.0f,
                    colWhiteLine, SurfaceKind::Default, false,
                    LightingSystem::kFaceNoBottom});
                building.visualDecors.push_back(VisualDecor{
                    deckIdx, Vector3{sx, deckBottom - 0.42f, cz + sSide * (branchHalfW * 0.62f)},
                    Vector3{spanX, 0.84f, 0.82f}, 0.0f, 0.0f, 0.0f,
                    colSteelGirder, SurfaceKind::Metal, false,
                    LightingSystem::kFaceAll});
            }
            if ((i & 1) == 0) {
                building.visualDecors.push_back(VisualDecor{
                    deckIdx, Vector3{sx, spec.deckTop + 0.026f, cz},
                    Vector3{segLen * 0.52f, 0.03f, 0.24f}, 0.0f, 0.0f, 0.0f,
                    colYellowLine, SurfaceKind::Default, false,
                    LightingSystem::kFaceNoBottom});
            }

            // Outer crash parapets + guardrails (skipped inside Central Tower AND
            // inside the East/West curved merge flare zones where sweeping Bezier
            // rails connect seamlessly to the oval highway!).
            const float railStopX = rx - spec.deckWidth * 0.5f - crossFlareR;
            const bool inCurvedFlare = std::fabs(sx - cx) > railStopX - segLen * 0.35f;
            if (!insideCentral && !inCurvedFlare) {
                for (const float sSide : {-1.0f, 1.0f}) {
                    const float railZ = cz + sSide * (branchHalfW - spec.railThickness * 0.5f);
                    const int railIdx = static_cast<int>(building.pieces.size());
                    addBuildingPiece(building, damageSystem, PieceType::HighwayRail, -1,
                                     Vector3{sx, spec.deckTop + spec.railHeight * 0.5f, railZ},
                                     Vector3{spanX, spec.railHeight, spec.railThickness}, 0.0f,
                                     pieceColor(PieceType::HighwayRail));
                    building.visualDecors.push_back(VisualDecor{
                        railIdx, Vector3{sx, spec.deckTop + spec.railHeight + 0.24f, railZ},
                        Vector3{spanX, 0.20f, 0.26f}, 0.0f, 0.0f, 0.0f,
                        colGuardSteel, SurfaceKind::Metal, false,
                        LightingSystem::kFaceAll});
                }
            }

            // Breakable overhead sign gantries on the East & West cross-branch spans
            // (outside Central Tower, Rocket Foundry, and flare junctions).
            const bool insideRocketFoundry =
                (rx > 350.0f) && (sx >= -418.0f && sx <= -308.0f);
            if (!insideCentral && !inCurvedFlare && !insideRocketFoundry &&
                std::fabs(sx - cx) > 105.0f && std::fabs(sx - cx) < railStopX - 24.0f &&
                (i % 10 == 5)) {
                const float gH = 6.5f;
                const float postZ = branchHalfW + 0.35f;
                for (const float sSide : {-1.0f, 1.0f}) {
                    addBreakableSignPiece(
                        Vector3{sx, spec.deckTop + gH * 0.5f, cz + sSide * postZ},
                        Vector3{0.75f, gH, 0.75f}, 0.0f, colSteelGirder, 22.0f);
                }
                addBreakableSignPiece(
                    Vector3{sx, spec.deckTop + gH - 0.35f, cz},
                    Vector3{0.65f, 0.42f, branchW + 1.4f}, 0.0f, colSteelGirder, 18.0f);
                addBreakableSignPiece(
                    Vector3{sx, spec.deckTop + gH - 1.55f, cz},
                    Vector3{0.65f, 0.38f, branchW + 1.4f}, 0.0f, colSteelGirder, 18.0f);
                for (const float szOff : {-branchHalfW * 0.44f, branchHalfW * 0.44f}) {
                    const int signIdx = addBreakableSignPiece(
                        Vector3{sx, spec.deckTop + gH - 1.15f, cz + szOff},
                        Vector3{0.40f, 2.15f, 5.4f}, 0.0f, colSignGreen, 16.0f);
                    building.visualDecors.push_back(VisualDecor{
                        signIdx, Vector3{sx + 0.24f, spec.deckTop + gH - 1.15f, cz + szOff},
                        Vector3{0.08f, 0.34f, 4.6f}, 0.0f, 0.0f, 0.0f,
                        colSignGlow, SurfaceKind::Default, true,
                        LightingSystem::kFaceAll});
                    building.visualDecors.push_back(VisualDecor{
                        signIdx, Vector3{sx - 0.24f, spec.deckTop + gH - 1.15f, cz + szOff},
                        Vector3{0.08f, 0.34f, 4.6f}, 0.0f, 0.0f, 0.0f,
                        colSignGlow, SurfaceKind::Default, true,
                        LightingSystem::kFaceAll});
                }
            }

            // Road-clearing straddle portal piers along East & West spans:
            // legs straddle OUTSIDE the East-West Central Avenue underneath
            // (and step clear of cross-streets & the central circular ring road),
            // linked overhead by a sculpted concrete portal cross-beam!
            const bool skipPillar =
                std::fabs(sx - cx) < 76.0f ||
                insideRocketFoundry ||
                std::fabs(sx - cx) > railStopX - 6.0f ||
                (i % 2 != 0);
            if (!skipPillar) {
                const bool hasRoadLayout =
                    (roads != nullptr && !roads->empty()) ||
                    (circularRoad != nullptr && circularRoad->enabled);
                const float xNudges[5] = {0.0f, 4.0f, -4.0f, 7.5f, -7.5f};
                const float zOffs[4] = {branchHalfW + 1.5f, branchHalfW + 2.8f,
                                        branchHalfW + 4.2f, branchHalfW + 5.6f};
                const int maxXN = hasRoadLayout ? 5 : 1;
                const int maxZO = hasRoadLayout ? 4 : 1;

                bool placedCrossBent = false;
                for (int xi = 0; xi < maxXN && !placedCrossBent; ++xi) {
                    const float cxCand = sx + xNudges[xi];
                    if (std::fabs(cxCand - cx) < 74.0f ||
                        std::fabs(cxCand - cx) > railStopX - 5.0f) {
                        continue;
                    }
                    if ((rx > 350.0f) && (cxCand >= -420.0f && cxCand <= -306.0f)) continue;
                    for (int zi = 0; zi < maxZO && !placedCrossBent; ++zi) {
                        const float pierOff = zOffs[zi];
                        if (hasRoadLayout &&
                            (isOnAnyRoad(cxCand, cz - pierOff, pierRoadPad) ||
                             isOnAnyRoad(cxCand, cz + pierOff, pierRoadPad))) {
                            continue;
                        }
                        int firstPillarIdx = -1;
                        for (const float sSide : {-1.0f, 1.0f}) {
                            const int pIdx = static_cast<int>(building.pieces.size());
                            if (firstPillarIdx < 0) firstPillarIdx = pIdx;
                            addBuildingPiece(
                                building, damageSystem, PieceType::Pillar, -1,
                                Vector3{cxCand, (deckBottom - 1.15f) * 0.5f, cz + sSide * pierOff},
                                Vector3{spec.pillarSize, deckBottom - 1.15f, spec.pillarSize},
                                0.0f, colPierConcrete);
                            building.visualDecors.push_back(VisualDecor{
                                pIdx, Vector3{cxCand, 0.55f, cz + sSide * pierOff},
                                Vector3{2.4f, 1.1f, 2.4f}, 0.0f, 0.0f, 0.0f,
                                colMedianConcrete, SurfaceKind::Concrete, false,
                                LightingSystem::kFaceNoBottom, DecorShape::Box, 0.80f});
                        }
                        building.visualDecors.push_back(VisualDecor{
                            firstPillarIdx, Vector3{cxCand, deckBottom - 0.85f, cz},
                            Vector3{2.2f, 1.45f, pierOff * 2.0f + 1.8f}, 0.0f, 0.0f, 0.0f,
                            colPierConcrete, SurfaceKind::Concrete, false,
                            LightingSystem::kFaceAll, DecorShape::Box, 0.88f});
                        placedCrossBent = true;
                    }
                }
            }
        }

        // --- Smooth Curved Trumpet Merge Junctions (4 quadratic Bezier fillets
        //     connecting the E-W cross-branch tangentially into the oval ring
        //     with smooth sweeping decks & guardrails — zero 90-degree corners!) ---
        constexpr int kFlareSegs = 6;
        const float ringInnerHalfW = spec.deckWidth * 0.5f;
        for (const float endSign : {-1.0f, 1.0f}) {
            const float xRingInner = cx + endSign * (rx - ringInnerHalfW);
            const float xStart = xRingInner - endSign * crossFlareR;
            for (const float zSign : {-1.0f, 1.0f}) {
                const float zBranchEdge = cz + zSign * branchHalfW;
                const float zEnd = cz + zSign * (branchHalfW + crossFlareR);
                const float sinTheta = std::clamp((zEnd - cz) / std::max(1.0f, rz), -0.92f, 0.92f);
                const float cosTheta = std::sqrt(std::max(0.0f, 1.0f - sinTheta * sinTheta));
                const float xEnd = cx + endSign * (rx * cosTheta - ringInnerHalfW);

                const Vector2 p0{xStart, zBranchEdge};
                const Vector2 p1{xRingInner, zBranchEdge};
                const Vector2 p2{xEnd, zEnd};
                const auto evalCurve = [&](float t) {
                    const float u = 1.0f - t;
                    return Vector2{
                        u * u * p0.x + 2.0f * u * t * p1.x + t * t * p2.x,
                        u * u * p0.y + 2.0f * u * t * p1.y + t * t * p2.y,
                    };
                };

                Vector2 prevPt = evalCurve(0.0f);
                for (int k = 0; k < kFlareSegs; ++k) {
                    const float t1 = static_cast<float>(k + 1) / static_cast<float>(kFlareSegs);
                    const Vector2 nextPt = evalCurve(t1);
                    const float dx = nextPt.x - prevPt.x;
                    const float dz = nextPt.y - prevPt.y;
                    const float segL = std::hypot(dx, dz);
                    if (segL < 1e-3f) {
                        prevPt = nextPt;
                        continue;
                    }
                    const float yaw = std::atan2(dx, dz);
                    const float midX = (prevPt.x + nextPt.x) * 0.5f;
                    const float midZ = (prevPt.y + nextPt.y) * 0.5f;

                    // Inward normal pointing into the curved highway junction deck
                    // (toward xRingInner + endSign*4, cz).
                    float nx = -dz / segL;
                    float nz =  dx / segL;
                    const float toCoreX = (xRingInner + endSign * 4.0f) - midX;
                    const float toCoreZ = cz - midZ;
                    if (nx * toCoreX + nz * toCoreZ < 0.0f) {
                        nx = -nx;
                        nz = -nz;
                    }

                    // Walkable flared curved asphalt deck fillet overlapping seamlessly
                    // with both the oval deck and cross-branch deck.
                    const float apronW = std::min(15.0f, crossFlareR * 0.52f);
                    const float deckCX = midX + nx * (apronW * 0.5f - 0.35f);
                    const float deckCZ = midZ + nz * (apronW * 0.5f - 0.35f);
                    const int fDeckIdx = static_cast<int>(building.pieces.size());
                    addBuildingPiece(building, damageSystem, PieceType::HighwayDeck, -1,
                                     Vector3{deckCX, deckY - 0.01f, deckCZ},
                                     Vector3{apronW, spec.deckThickness, segL + 1.4f}, yaw,
                                     pieceColor(PieceType::HighwayDeck));
                    // Curved white shoulder line & under-deck steel flange girder
                    building.visualDecors.push_back(VisualDecor{
                        fDeckIdx, Vector3{midX + nx * 1.15f, spec.deckTop + 0.028f, midZ + nz * 1.15f},
                        Vector3{0.22f, 0.03f, segL + 0.5f}, yaw, 0.0f, 0.0f,
                        colWhiteLine, SurfaceKind::Default, false,
                        LightingSystem::kFaceNoBottom});
                    building.visualDecors.push_back(VisualDecor{
                        fDeckIdx, Vector3{midX + nx * 1.6f, deckBottom - 0.42f, midZ + nz * 1.6f},
                        Vector3{0.85f, 0.84f, segL + 0.8f}, yaw, 0.0f, 0.0f,
                        colSteelGirder, SurfaceKind::Metal, false,
                        LightingSystem::kFaceAll});

                    // Sweeping curved outer crash parapet + tubular steel guardrail
                    const int fRailIdx = static_cast<int>(building.pieces.size());
                    const float rX = midX + nx * (spec.railThickness * 0.45f);
                    const float rZ = midZ + nz * (spec.railThickness * 0.45f);
                    addBuildingPiece(building, damageSystem, PieceType::HighwayRail, -1,
                                     Vector3{rX, spec.deckTop + spec.railHeight * 0.5f, rZ},
                                     Vector3{spec.railThickness, spec.railHeight, segL + 0.65f},
                                     yaw, pieceColor(PieceType::HighwayRail));
                    building.visualDecors.push_back(VisualDecor{
                        fRailIdx, Vector3{rX, spec.deckTop + spec.railHeight + 0.24f, rZ},
                        Vector3{0.26f, 0.20f, segL + 0.65f}, yaw, 0.0f, 0.0f,
                        colGuardSteel, SurfaceKind::Metal, false,
                        LightingSystem::kFaceAll});
                    prevPt = nextPt;
                }
            }
        }
        highway.hasCrossBranch_ = true;
        highway.crossBranchHalfW_ = branchHalfW;
    }

    // --- Four Outward Diagonal Corner Highway Extensions (NW, NE, SE, SW) ---
    // Each spur branches cleanly from the oval ring with sweeping quadratic
    // Bezier curved merge corners (zero 90-degree corners), road-clearing
    // twin straddle portal piers, full 4-lane highway details, and collapsed
    // shattered highway deck pieces + rubble where it meets the map boundary!
    Vector3 boundsMin{cx - rx - 36.0f, 0.0f, cz - rz - 36.0f};
    Vector3 boundsMax{cx + rx + 36.0f, spec.deckTop + 8.5f, cz + rz + 36.0f};
    const float ringOuterHalfW = spec.deckWidth * 0.5f;
    const float deckYSpur = spec.deckTop - spec.deckThickness * 0.5f;

    for (size_t sIdx = 0; sIdx < spec.spurs.size(); ++sIdx) {
        const HighwaySpurSpec& spur = spec.spurs[sIdx];
        const float dxTot = spur.end.x - spur.start.x;
        const float dzTot = spur.end.z - spur.start.z;
        const float totalLen = std::hypot(dxTot, dzTot);
        if (totalLen < 24.0f) continue;

        const float ux = dxTot / totalLen;
        const float uz = dzTot / totalLen;
        const float spurYaw = std::atan2(ux, uz);
        const float cosY = std::cos(spurYaw);
        const float sinY = std::sin(spurYaw);
        // Local right axis matching deckPt(localX, y, localZ): (+cosY, 0, -sinY)
        const float rightX = cosY;
        const float rightZ = -sinY;
        const float spurW = spur.width;
        const float spurHalfW = spurW * 0.5f;
        const float collapsedLen = std::clamp(spur.collapsedEndLength, 18.0f, totalLen * 0.45f);
        const bool isCanyonBridge = spur.crossesNorthCanyon && uz > 0.1f;
        const float dSouthRim = isCanyonBridge
                                    ? std::clamp((spur.canyonSouthRimZ - spur.start.z) / uz,
                                                 ringOuterHalfW + 32.0f, totalLen - 48.0f)
                                    : totalLen;
        const float dNorthRim = isCanyonBridge
                                    ? std::clamp((spur.canyonNorthRimZ - spur.start.z) / uz,
                                                 dSouthRim + 48.0f, totalLen - 18.0f)
                                    : totalLen;
        const float canyonSpan = std::max(1.0f, dNorthRim - dSouthRim);
        // Two dramatic missing bridge spans across the deep canyon chasm!
        const float gap1A = dSouthRim + canyonSpan * 0.22f;
        const float gap1B = dSouthRim + canyonSpan * 0.43f;
        const float gap2A = dSouthRim + canyonSpan * 0.65f;
        const float gap2B = dSouthRim + canyonSpan * 0.85f;
        const float intactEnd = isCanyonBridge
                                    ? (totalLen - 4.0f)
                                    : std::max(ringOuterHalfW + 12.0f, totalLen - collapsedLen);
        const float flareDist = ringOuterHalfW + spur.flareRadius;

        const auto spurPt = [&](float distAlong, float lateralX, float y) {
            return Vector3{
                spur.start.x + ux * distAlong + rightX * lateralX,
                y,
                spur.start.z + uz * distAlong + rightZ * lateralX,
            };
        };

        // Expand highway AABB to enclose this diagonal extension all the way to the map edge.
        for (const Vector3& ep : {spur.start, spur.end}) {
            boundsMin.x = std::min(boundsMin.x, ep.x - spurW - 16.0f);
            boundsMin.z = std::min(boundsMin.z, ep.z - spurW - 16.0f);
            boundsMax.x = std::max(boundsMax.x, ep.x + spurW + 16.0f);
            boundsMax.z = std::max(boundsMax.z, ep.z + spurW + 16.0f);
        }
        if (isCanyonBridge) {
            boundsMin.y = std::min(boundsMin.y, spur.canyonFloorY - 2.0f);
            boundsMax.y = std::max(boundsMax.y, spec.deckTop + 48.0f);
        }

        // 1. Intact elevated highway segments from oval centerline to collapsed break point
        //    (or across the half-destroyed canyon bridge with missing spans to the mountain tunnel!).
        const float startOff = 2.0f;  // overlap slightly into oval centerline for flush deck seam
        const float intactSpan = intactEnd - startOff;
        const int segs = std::max(4, static_cast<int>(std::round(intactSpan / 16.0f)));
        const float segLen = intactSpan / static_cast<float>(segs);

        for (int i = 0; i < segs; ++i) {
            const float dMid = startOff + (static_cast<float>(i) + 0.5f) * segLen;
            const float dSeg0 = dMid - segLen * 0.5f;
            const float dSeg1 = dMid + segLen * 0.5f;
            // Leave genuine open vertical drops across BOTH missing canyon bridge spans!
            if (isCanyonBridge &&
                ((dMid >= gap1A && dMid <= gap1B) || (dMid >= gap2A && dMid <= gap2B))) {
                continue;
            }
            // Trim segments immediately bordering a missing span so broken edges sit crisp.
            float trim0 = dSeg0;
            float trim1 = dSeg1;
            if (isCanyonBridge) {
                if (trim0 < gap1A && trim1 > gap1A) trim1 = gap1A;
                if (trim0 < gap1B && trim1 > gap1B) trim0 = gap1B;
                if (trim0 < gap2A && trim1 > gap2A) trim1 = gap2A;
                if (trim0 < gap2B && trim1 > gap2B) trim0 = gap2B;
            }
            const float effLen = trim1 - trim0;
            if (effLen < 2.5f) continue;
            const float effMid = (trim0 + trim1) * 0.5f;
            const float spanL = effLen + (isCanyonBridge && (trim1 == gap1A || trim0 == gap1B ||
                                                             trim1 == gap2A || trim0 == gap2B)
                                              ? 0.05f
                                              : kDeckOverlap);
            const bool insideRing = effMid < ringOuterHalfW + 1.0f;
            const bool inCurvedFlare = effMid < flareDist + segLen * 0.25f;
            const bool inCanyonSpan = isCanyonBridge &&
                                      effMid >= dSouthRim - 2.0f &&
                                      effMid <= dNorthRim + 2.0f;
            const bool nearTunnelMouth = isCanyonBridge && effMid > totalLen - 22.0f;

            const int deckIdx = static_cast<int>(building.pieces.size());
            addBuildingPiece(building, damageSystem, PieceType::HighwayDeck, -1,
                             spurPt(effMid, 0.0f, deckYSpur),
                             Vector3{spurW, spec.deckThickness, spanL}, spurYaw,
                             pieceColor(PieceType::HighwayDeck));

            // Center Jersey median barrier + twin yellow lines (past ring merge).
            if (!insideRing && effMid > ringOuterHalfW + 8.0f && !nearTunnelMouth) {
                building.visualDecors.push_back(VisualDecor{
                    deckIdx, spurPt(effMid, 0.0f, spec.deckTop + 0.44f),
                    Vector3{0.95f, 0.88f, spanL}, spurYaw, 0.0f, 0.0f,
                    colMedianConcrete, SurfaceKind::Concrete, false,
                    LightingSystem::kFaceNoBottom, DecorShape::Box, 0.52f});
                if ((i & 1) == 0) {
                    building.visualDecors.push_back(VisualDecor{
                        deckIdx, spurPt(effMid, 0.0f, spec.deckTop + 0.92f),
                        Vector3{0.24f, 0.14f, 0.48f}, spurYaw, 0.0f, 0.0f,
                        colAmberStud, SurfaceKind::Default, true,
                        LightingSystem::kFaceNoBottom});
                }
            }
            for (const float sSide : {-1.0f, 1.0f}) {
                if (!insideRing) {
                    building.visualDecors.push_back(VisualDecor{
                        deckIdx, spurPt(effMid, sSide * 0.88f, spec.deckTop + 0.025f),
                        Vector3{0.20f, 0.03f, spanL}, spurYaw, 0.0f, 0.0f,
                        colYellowLine, SurfaceKind::Default, false,
                        LightingSystem::kFaceNoBottom});
                    building.visualDecors.push_back(VisualDecor{
                        deckIdx, spurPt(effMid, sSide * (spurHalfW * 0.50f), spec.deckTop + 0.025f),
                        Vector3{0.20f, 0.03f, effLen * 0.48f}, spurYaw, 0.0f, 0.0f,
                        colWhiteLine, SurfaceKind::Default, false,
                        LightingSystem::kFaceNoBottom});
                    building.visualDecors.push_back(VisualDecor{
                        deckIdx, spurPt(effMid, sSide * (spurHalfW - spec.railThickness - 0.55f),
                                        spec.deckTop + 0.025f),
                        Vector3{0.22f, 0.03f, spanL}, spurYaw, 0.0f, 0.0f,
                        colWhiteLine, SurfaceKind::Default, false,
                        LightingSystem::kFaceNoBottom});
                }
                // Under-deck structural steel box girders (deeper bridge stiffening trusses over canyon!).
                const float girderH = inCanyonSpan ? 1.85f : 0.84f;
                building.visualDecors.push_back(VisualDecor{
                    deckIdx, spurPt(effMid, sSide * (spurHalfW * 0.68f), deckBottom - girderH * 0.5f),
                    Vector3{inCanyonSpan ? 1.15f : 0.82f, girderH, spanL}, spurYaw, 0.0f, 0.0f,
                    colSteelGirder, SurfaceKind::Metal, false,
                    LightingSystem::kFaceAll});
                if (inCanyonSpan) {
                    // Exterior side steel Warren-truss upper chord & diagonal web struts!
                    // Unparented (-1) so they rise freely above the flat deck piece without
                    // triggering BuildingFactory's floor-ruin parent-height clip.
                    building.visualDecors.push_back(VisualDecor{
                        -1, spurPt(effMid, sSide * (spurHalfW + 0.35f), spec.deckTop + 2.75f),
                        Vector3{0.52f, 0.50f, spanL}, spurYaw, 0.0f, 0.0f,
                        colSteelGirder, SurfaceKind::Metal, false,
                        LightingSystem::kFaceAll});
                    for (const float diagS : {-1.0f, 1.0f}) {
                        building.visualDecors.push_back(VisualDecor{
                            -1,
                            spurPt(effMid + diagS * (effLen * 0.24f),
                                   sSide * (spurHalfW + 0.35f), spec.deckTop + 1.40f),
                            Vector3{0.38f, 3.25f, 0.40f}, spurYaw, diagS * 0.58f, 0.0f,
                            colGuardSteel, SurfaceKind::Metal, false,
                            LightingSystem::kFaceAll});
                    }
                }
            }
            building.visualDecors.push_back(VisualDecor{
                deckIdx, spurPt(effMid, 0.0f, deckBottom - (inCanyonSpan ? 1.25f : 0.30f)),
                Vector3{spurW - 1.2f, inCanyonSpan ? 0.85f : 0.56f, 0.85f}, spurYaw, 0.0f, 0.0f,
                colSteelGirder, SurfaceKind::Metal, false,
                LightingSystem::kFaceAll});

            // Outer crash parapets + steel guardrails (skipped inside the oval merge
            // flare and selectively blown out on one side of the surviving mid-canyon island!).
            if (!inCurvedFlare) {
                for (const float sSide : {-1.0f, 1.0f}) {
                    const bool blownRail =
                        inCanyonSpan && effMid > gap1B && effMid < gap2A &&
                        ((i % 2 == 0 && sSide > 0.0f) || (i % 3 == 0 && sSide < 0.0f));
                    if (blownRail) continue;
                    const float railLat = sSide * (spurHalfW - spec.railThickness * 0.5f);
                    const int railIdx = static_cast<int>(building.pieces.size());
                    addBuildingPiece(building, damageSystem, PieceType::HighwayRail, -1,
                                     spurPt(effMid, railLat, spec.deckTop + spec.railHeight * 0.5f),
                                     Vector3{spec.railThickness, spec.railHeight, spanL}, spurYaw,
                                     pieceColor(PieceType::HighwayRail));
                    building.visualDecors.push_back(VisualDecor{
                        railIdx, spurPt(effMid, railLat, spec.deckTop + spec.railHeight + 0.24f),
                        Vector3{0.26f, 0.20f, spanL}, spurYaw, 0.0f, 0.0f,
                        colGuardSteel, SurfaceKind::Metal, false,
                        LightingSystem::kFaceAll});
                }
            }

            // Median highway lamp standards every 5 segments (keep clear of raised railway & canyon).
            const Vector3 segWorld = spurPt(effMid, 0.0f, 0.0f);
            const bool nearRailway =
                (std::fabs(segWorld.z + 265.0f) < 22.0f) ||
                (std::fabs(segWorld.z + 188.0f) < 22.0f);
            if (!inCurvedFlare && !inCanyonSpan && !nearRailway && !nearTunnelMouth &&
                effMid < intactEnd - 14.0f && (i % 5 == 3)) {
                const float poleH = 6.0f;
                building.visualDecors.push_back(VisualDecor{
                    deckIdx, spurPt(effMid, 0.0f, spec.deckTop + 0.85f + poleH * 0.5f),
                    Vector3{0.34f, poleH, 0.34f}, spurYaw, 0.0f, 0.0f,
                    colGuardSteel, SurfaceKind::Metal, false,
                    LightingSystem::kFaceNoBottom, DecorShape::RoundColumn});
                building.visualDecors.push_back(VisualDecor{
                    deckIdx, spurPt(effMid, 0.0f, spec.deckTop + 0.85f + poleH),
                    Vector3{5.2f, 0.24f, 0.28f}, spurYaw, 0.0f, 0.0f,
                    colGuardSteel, SurfaceKind::Metal, false,
                    LightingSystem::kFaceAll});
                for (const float armS : {-2.3f, 2.3f}) {
                    building.visualDecors.push_back(VisualDecor{
                        deckIdx, spurPt(effMid, armS, spec.deckTop + 0.72f + poleH),
                        Vector3{0.90f, 0.16f, 0.52f}, spurYaw, 0.0f, 0.0f,
                        colLampGlow, SurfaceKind::Default, true,
                        LightingSystem::kFaceAll});
                }
            }

            // Breakable overhead steel sign gantry every 10 segments (clear of railway, canyon & ends).
            if (!inCurvedFlare && !inCanyonSpan && !nearRailway && !nearTunnelMouth &&
                effMid > flareDist + 24.0f && effMid < intactEnd - 22.0f && (i % 10 == 6)) {
                const float gH = 6.5f;
                const float postLat = spurHalfW + 0.35f;
                for (const float sSide : {-1.0f, 1.0f}) {
                    addBreakableSignPiece(
                        spurPt(effMid, sSide * postLat, spec.deckTop + gH * 0.5f),
                        Vector3{0.75f, gH, 0.75f}, spurYaw, colSteelGirder, 22.0f);
                }
                addBreakableSignPiece(
                    spurPt(effMid, 0.0f, spec.deckTop + gH - 0.35f),
                    Vector3{spurW + 1.4f, 0.42f, 0.65f}, spurYaw, colSteelGirder, 18.0f);
                addBreakableSignPiece(
                    spurPt(effMid, 0.0f, spec.deckTop + gH - 1.55f),
                    Vector3{spurW + 1.4f, 0.38f, 0.65f}, spurYaw, colSteelGirder, 18.0f);
                for (const float sx : {-spurHalfW * 0.46f, spurHalfW * 0.46f}) {
                    const int signIdx = addBreakableSignPiece(
                        spurPt(effMid, sx, spec.deckTop + gH - 1.15f),
                        Vector3{5.6f, 2.15f, 0.40f}, spurYaw, colSignGreen, 16.0f);
                    building.visualDecors.push_back(VisualDecor{
                        signIdx, spurPt(effMid + 0.24f, sx, spec.deckTop + gH - 1.15f),
                        Vector3{4.8f, 0.34f, 0.08f}, spurYaw, 0.0f, 0.0f,
                        colSignGlow, SurfaceKind::Default, true,
                        LightingSystem::kFaceAll});
                    building.visualDecors.push_back(VisualDecor{
                        signIdx, spurPt(effMid - 0.24f, sx, spec.deckTop + gH - 1.15f),
                        Vector3{4.8f, 0.34f, 0.08f}, spurYaw, 0.0f, 0.0f,
                        colSignGlow, SurfaceKind::Default, true,
                        LightingSystem::kFaceAll});
                }
            }

            // Road-clearing straddle portal piers every 2 segments along the spur
            // (skipped over the deep canyon abyss where dedicated canyon piers & pylons sit!).
            const bool insideCanyonPierZone =
                isCanyonBridge && effMid >= dSouthRim - 8.0f && effMid <= dNorthRim + 8.0f;
            if (!insideCanyonPierZone && !nearTunnelMouth &&
                effMid >= flareDist + 4.0f && effMid <= intactEnd - 6.0f && (i % 2 == 0)) {
                const bool hasRoadLayout =
                    (roads != nullptr && !roads->empty()) ||
                    (circularRoad != nullptr && circularRoad->enabled);
                const float dNudges[5] = {0.0f, 5.0f, -5.0f, 10.0f, -10.0f};
                const float latOffs[4] = {spurHalfW + 0.6f, spurHalfW + 2.2f,
                                          spurHalfW + 4.0f, spurHalfW + 5.8f};
                const int maxDN = hasRoadLayout ? 5 : 1;
                const int maxLO = hasRoadLayout ? 4 : 1;

                bool placedSpurBent = false;
                for (int di = 0; di < maxDN && !placedSpurBent; ++di) {
                    const float candD = effMid + dNudges[di];
                    if (candD < flareDist + 2.0f || candD > intactEnd - 4.0f) continue;
                    if (isCanyonBridge && candD >= dSouthRim - 8.0f && candD <= dNorthRim + 8.0f) {
                        continue;
                    }
                    for (int li = 0; li < maxLO && !placedSpurBent; ++li) {
                        const float lat = latOffs[li];
                        const Vector3 legA = spurPt(candD, -lat, 0.0f);
                        const Vector3 legB = spurPt(candD,  lat, 0.0f);
                        if (hasRoadLayout &&
                            (isOnAnyRoad(legA.x, legA.z, pierRoadPad) ||
                             isOnAnyRoad(legB.x, legB.z, pierRoadPad))) {
                            continue;
                        }
                        int firstPillarIdx = -1;
                        for (const Vector3& lp : {legA, legB}) {
                            const int pIdx = static_cast<int>(building.pieces.size());
                            if (firstPillarIdx < 0) firstPillarIdx = pIdx;
                            addBuildingPiece(
                                building, damageSystem, PieceType::Pillar, -1,
                                Vector3{lp.x, (deckBottom - 1.15f) * 0.5f, lp.z},
                                Vector3{spec.pillarSize, deckBottom - 1.15f, spec.pillarSize},
                                spurYaw, colPierConcrete);
                            building.visualDecors.push_back(VisualDecor{
                                pIdx, Vector3{lp.x, 0.55f, lp.z},
                                Vector3{2.4f, 1.1f, 2.4f}, spurYaw, 0.0f, 0.0f,
                                colMedianConcrete, SurfaceKind::Concrete, false,
                                LightingSystem::kFaceNoBottom, DecorShape::Box, 0.80f});
                        }
                        const Vector3 capC = spurPt(candD, 0.0f, deckBottom - 0.85f);
                        building.visualDecors.push_back(VisualDecor{
                            firstPillarIdx, capC,
                            Vector3{lat * 2.0f + 1.8f, 1.45f, 2.2f}, spurYaw, 0.0f, 0.0f,
                            colPierConcrete, SurfaceKind::Concrete, false,
                            LightingSystem::kFaceAll, DecorShape::Box, 0.88f});
                        placedSpurBent = true;
                    }
                }
            }
        }

        // 2. Smooth Curved Trumpet Merge Fillets on BOTH sides of the spur junction
        //    (quadratic Bezier curves seamlessly joining the oval ring's outer edge
        //    into the diagonal spur edges — zero 90-degree corners!).
        constexpr int kSpurFlareSegs = 6;
        const float sinA = std::sin(spur.ringAngle);
        const float cosA = std::cos(spur.ringAngle);
        const float localR = std::max(1.0f, std::hypot(rx * sinA, rz * cosA));
        const float ringOutPt = [&](float ang, bool isX) {
            const float ex = cx + rx * std::cos(ang);
            const float ez = cz + rz * std::sin(ang);
            const float nxE = rz * std::cos(ang);
            const float nzE = rx * std::sin(ang);
            const float nL = std::max(1e-4f, std::hypot(nxE, nzE));
            return isX ? (ex + (nxE / nL) * ringOuterHalfW)
                       : (ez + (nzE / nL) * ringOuterHalfW);
        }(spur.ringAngle, true);
        (void)ringOutPt;

        const auto ovalOuterAt = [&](float ang) {
            const float ex = cx + rx * std::cos(ang);
            const float ez = cz + rz * std::sin(ang);
            const float nxE = rz * std::cos(ang);
            const float nzE = rx * std::sin(ang);
            const float nL = std::max(1e-4f, std::hypot(nxE, nzE));
            return Vector2{ex + (nxE / nL) * ringOuterHalfW,
                           ez + (nzE / nL) * ringOuterHalfW};
        };

        // Determine which angular sign (+1 or -1) aligns with spur's +right axis.
        const Vector2 ovalPlus = ovalOuterAt(spur.ringAngle + 0.04f);
        const Vector2 ovalZero = ovalOuterAt(spur.ringAngle);
        const float plusDotRight =
            (ovalPlus.x - ovalZero.x) * rightX + (ovalPlus.y - ovalZero.y) * rightZ;
        const float angDirForRight = (plusDotRight >= 0.0f) ? 1.0f : -1.0f;
        const float flareArc = (spurHalfW + spur.flareRadius) / localR;
        const float cornerArc = spurHalfW / localR;

        for (const float sideS : {-1.0f, 1.0f}) {
            const Vector3 p0w = spurPt(flareDist, sideS * spurHalfW, 0.0f);
            const Vector2 p0{p0w.x, p0w.z};
            const Vector2 p1 = ovalOuterAt(spur.ringAngle + sideS * angDirForRight * cornerArc);
            const Vector2 p2 = ovalOuterAt(spur.ringAngle + sideS * angDirForRight * flareArc);
            const auto evalCurve = [&](float t) {
                const float u = 1.0f - t;
                return Vector2{
                    u * u * p0.x + 2.0f * u * t * p1.x + t * t * p2.x,
                    u * u * p0.y + 2.0f * u * t * p1.y + t * t * p2.y,
                };
            };
            const Vector3 junctionCore = spurPt(ringOuterHalfW * 0.65f, 0.0f, 0.0f);
            Vector2 prevPt = evalCurve(0.0f);
            for (int k = 0; k < kSpurFlareSegs; ++k) {
                const float t1 = static_cast<float>(k + 1) / static_cast<float>(kSpurFlareSegs);
                const Vector2 nextPt = evalCurve(t1);
                const float dx = nextPt.x - prevPt.x;
                const float dz = nextPt.y - prevPt.y;
                const float segL = std::hypot(dx, dz);
                if (segL < 1e-3f) {
                    prevPt = nextPt;
                    continue;
                }
                const float fYaw = std::atan2(dx, dz);
                const float midX = (prevPt.x + nextPt.x) * 0.5f;
                const float midZ = (prevPt.y + nextPt.y) * 0.5f;
                float nx = -dz / segL;
                float nz =  dx / segL;
                if (nx * (junctionCore.x - midX) + nz * (junctionCore.z - midZ) < 0.0f) {
                    nx = -nx;
                    nz = -nz;
                }

                const float apronW = std::min(15.0f, spur.flareRadius * 0.54f);
                const float deckCX = midX + nx * (apronW * 0.5f - 0.35f);
                const float deckCZ = midZ + nz * (apronW * 0.5f - 0.35f);
                const int fDeckIdx = static_cast<int>(building.pieces.size());
                addBuildingPiece(building, damageSystem, PieceType::HighwayDeck, -1,
                                 Vector3{deckCX, deckYSpur - 0.01f, deckCZ},
                                 Vector3{apronW, spec.deckThickness, segL + 1.4f}, fYaw,
                                 pieceColor(PieceType::HighwayDeck));
                building.visualDecors.push_back(VisualDecor{
                    fDeckIdx, Vector3{midX + nx * 1.15f, spec.deckTop + 0.028f, midZ + nz * 1.15f},
                    Vector3{0.22f, 0.03f, segL + 0.5f}, fYaw, 0.0f, 0.0f,
                    colWhiteLine, SurfaceKind::Default, false,
                    LightingSystem::kFaceNoBottom});
                building.visualDecors.push_back(VisualDecor{
                    fDeckIdx, Vector3{midX + nx * 1.6f, deckBottom - 0.42f, midZ + nz * 1.6f},
                    Vector3{0.85f, 0.84f, segL + 0.8f}, fYaw, 0.0f, 0.0f,
                    colSteelGirder, SurfaceKind::Metal, false,
                    LightingSystem::kFaceAll});

                const int fRailIdx = static_cast<int>(building.pieces.size());
                const float rX = midX + nx * (spec.railThickness * 0.45f);
                const float rZ = midZ + nz * (spec.railThickness * 0.45f);
                addBuildingPiece(building, damageSystem, PieceType::HighwayRail, -1,
                                 Vector3{rX, spec.deckTop + spec.railHeight * 0.5f, rZ},
                                 Vector3{spec.railThickness, spec.railHeight, segL + 0.65f},
                                 fYaw, pieceColor(PieceType::HighwayRail));
                building.visualDecors.push_back(VisualDecor{
                    fRailIdx, Vector3{rX, spec.deckTop + spec.railHeight + 0.24f, rZ},
                    Vector3{0.26f, 0.20f, segL + 0.65f}, fYaw, 0.0f, 0.0f,
                    colGuardSteel, SurfaceKind::Metal, false,
                    LightingSystem::kFaceAll});
                prevPt = nextPt;
            }
        }

        // 3. Terminal Section:
        //    - SE & SW spurs: collapsed broken highway plunging to the ground at the map edge.
        //    - NW & NE spurs (`isCanyonBridge`): monumental half-destroyed cable-stayed canyon
        //      bridge pylons, broken girders & dangling cables at BOTH missing spans, sunken
        //      bridge wreckage on the -42u canyon floor, and collapsed tunnel-mouth debris!
        const uint32_t endSeed = 0xC011A0u + static_cast<uint32_t>(sIdx) * 0x137u;
        if (isCanyonBridge) {
            const float floorY = spur.canyonFloorY;  // -42.0
            const float pierDropH = deckBottom - floorY;
            const Color colBridgeCyan{68, 224, 255, 255};
            const Color colBridgeBeacon{255, 62, 46, 255};

            // (a) Heavy concrete canyon-rim abutment piers at South & North rims plunging to -42u,
            //     topped by solid steel bridgehead gateway monuments & glowing amber beacons.
            for (const float abD : {dSouthRim + 2.5f, dNorthRim - 2.5f}) {
                for (const float sSide : {-1.0f, 1.0f}) {
                    addBuildingPiece(
                        building, damageSystem, PieceType::Pillar, -1,
                        spurPt(abD, sSide * (spurHalfW - 1.5f), floorY + pierDropH * 0.5f),
                        Vector3{4.6f, pierDropH, 7.6f}, spurYaw, colPierConcrete);
                    BuildingPiece* gateTower = addBuildingPiece(
                        building, damageSystem, PieceType::Pillar, -1,
                        spurPt(abD, sSide * (spurHalfW + 1.4f), spec.deckTop + 5.8f),
                        Vector3{2.8f, 11.6f, 3.4f}, spurYaw, colSteelGirder);
                    gateTower->surfaceOverride = SurfaceKind::Metal;
                    gateTower->taper = 0.74f;
                    building.visualDecors.push_back(VisualDecor{
                        -1, spurPt(abD, sSide * (spurHalfW + 1.4f), spec.deckTop + 12.1f),
                        Vector3{2.1f, 0.72f, 2.8f}, spurYaw, 0.0f, 0.0f,
                        colAmberStud, SurfaceKind::Default, true,
                        LightingSystem::kFaceAll});
                }
            }

            // (b) Twin Towering Cable-Stayed Canyon Bridge Pylons (Pylon 0 intact by Missing
            //     Span #1; Pylon 1 battle-scarred & half-destroyed overlooking Missing Span #2!).
            const float pylonDs[2] = {gap1A - 3.2f, gap2A - 3.2f};
            for (int pi = 0; pi < 2; ++pi) {
                const float pD = pylonDs[pi];
                const bool scarred = (pi == 1);
                const float spireH = scarred ? 38.0f : 44.0f;
                for (const float sSide : {-1.0f, 1.0f}) {
                    const float pLat = sSide * (spurHalfW + 1.65f);
                    // Deep stepped concrete foundation pier plunging to the -42u canyon floor.
                    addBuildingPiece(
                        building, damageSystem, PieceType::Pillar, -1,
                        spurPt(pD, pLat, floorY + pierDropH * 0.5f),
                        Vector3{4.4f, pierDropH, 6.0f}, spurYaw, colPierConcrete);
                    // Solid towering dark-steel beveled bridge spire rising above deckTop (9.6u).
                    const float thisH = (scarred && sSide > 0.0f) ? (spireH - 8.5f) : spireH;
                    BuildingPiece* spire = addBuildingPiece(
                        building, damageSystem, PieceType::Pillar, -1,
                        spurPt(pD, pLat, spec.deckTop + thisH * 0.5f),
                        Vector3{3.6f, thisH, 4.8f}, spurYaw, colSteelGirder);
                    spire->surfaceOverride = SurfaceKind::Metal;
                    spire->taper = 0.60f;
                    // Vertical glowing structural lighting spine along the inner pylon face.
                    building.visualDecors.push_back(VisualDecor{
                        -1, spurPt(pD, pLat - sSide * 1.45f, spec.deckTop + thisH * 0.48f),
                        Vector3{0.34f, thisH * 0.68f, 0.86f}, spurYaw, 0.0f, 0.0f,
                        scarred ? colAmberStud : colBridgeCyan, SurfaceKind::Default, true,
                        LightingSystem::kFaceAll});
                    // Peak crimson aviation warning beacon (intact spires only).
                    if (!scarred || sSide < 0.0f) {
                        building.visualDecors.push_back(VisualDecor{
                            -1, spurPt(pD, pLat, spec.deckTop + thisH + 1.1f),
                            Vector3{1.45f, 1.65f, 1.45f}, spurYaw, 0.0f, 0.0f,
                            colBridgeBeacon, SurfaceKind::Default, true,
                            LightingSystem::kFaceAll});
                    }
                }
                // Overhead cross-portal truss beams tying the twin spires (upper beam cracked &
                // tilted sharply on the battle-scarred second pylon!).
                building.visualDecors.push_back(VisualDecor{
                    -1, spurPt(pD, 0.0f, spec.deckTop + 21.5f),
                    Vector3{(spurHalfW + 1.65f) * 2.0f + 1.8f, 3.0f, 3.4f}, spurYaw,
                    0.0f, 0.0f, colSteelGirder, SurfaceKind::Metal, false,
                    LightingSystem::kFaceAll, DecorShape::Box, 0.86f});
                building.visualDecors.push_back(VisualDecor{
                    -1, spurPt(pD, scarred ? -1.6f : 0.0f, spec.deckTop + 35.5f),
                    Vector3{(spurHalfW + 1.65f) * 2.0f * (scarred ? 0.84f : 1.0f) + 1.6f,
                            2.8f, 3.2f},
                    spurYaw, 0.0f, scarred ? 0.24f : 0.0f, colSteelGirder, SurfaceKind::Metal,
                    false, LightingSystem::kFaceAll, DecorShape::Box, 0.86f});

                // Fanned steel stay-cables:
                //   - South (-1) side of each pylon anchors cleanly onto the surviving deck span!
                //   - North (+1) side faces a MISSING SPAN -> snapped, sagging steel cables dangling
                //     down into the canyon chasm!
                for (int c = 1; c <= 4; ++c) {
                    const float anchorY = spec.deckTop + 18.5f + static_cast<float>(c) * 4.6f;
                    // Intact South stay-cable anchoring surviving bridge deck
                    const float deckD = pD - static_cast<float>(c) * 7.8f;
                    const float fwdD = pD - deckD;
                    const float fwdY = anchorY - (spec.deckTop + 1.2f);
                    const float cLen = std::hypot(fwdD, fwdY);
                    const float cPitch = -std::atan2(fwdY, fwdD);
                    for (const float sSide : {-1.0f, 1.0f}) {
                        if (scarred && sSide > 0.0f && c == 4) continue;
                        building.visualDecors.push_back(VisualDecor{
                            -1,
                            spurPt((pD + deckD) * 0.5f, sSide * (spurHalfW + 0.55f),
                                   (anchorY + spec.deckTop + 1.2f) * 0.5f),
                            Vector3{0.34f, 0.34f, cLen}, spurYaw, cPitch, 0.0f,
                            colGuardSteel, SurfaceKind::Metal, false,
                            LightingSystem::kFaceAll});
                    }
                    // Snapped dangling cable stub hanging steeply downward over the missing span!
                    if (c <= 3) {
                        const float dangleLen = 12.0f + static_cast<float>(c) * 4.2f;
                        const float dPitch = 1.22f + static_cast<float>(c) * 0.06f;
                        const float dOffD = std::cos(dPitch) * (dangleLen * 0.5f);
                        const float dOffY = -std::sin(dPitch) * (dangleLen * 0.5f);
                        for (const float sSide : {-1.0f, 1.0f}) {
                            if (scarred && sSide > 0.0f && c == 3) continue;
                            building.visualDecors.push_back(VisualDecor{
                                -1,
                                spurPt(pD + dOffD, sSide * (spurHalfW + 0.55f), anchorY + dOffY),
                                Vector3{0.32f, 0.32f, dangleLen}, spurYaw, dPitch, 0.0f,
                                colGuardSteel, SurfaceKind::Metal, false,
                                LightingSystem::kFaceAll});
                        }
                    }
                }
            }

            // (c) Jagged Break Edges, Hanging Collapsed Bridge Slabs, & Canyon-Floor Wreckage
            //     for BOTH Missing Bridge Spans!
            const float gaps[2][2] = {{gap1A, gap1B}, {gap2A, gap2B}};
            for (int gi = 0; gi < 2; ++gi) {
                const float gA = gaps[gi][0];
                const float gB = gaps[gi][1];
                const float gMid = (gA + gB) * 0.5f;
                const uint32_t gSeed = endSeed ^ (0x5A00u + static_cast<uint32_t>(gi) * 0x211u);

                // Protruding snapped steel I-beams + glowing amber hazard edge markers at BOTH lips!
                for (int edge = 0; edge < 2; ++edge) {
                    const float edgeD = (edge == 0) ? gA : gB;
                    const float dirSign = (edge == 0) ? 1.0f : -1.0f;
                    for (const float gx : {-spurHalfW * 0.68f, -spurHalfW * 0.22f,
                                            spurHalfW * 0.22f,  spurHalfW * 0.68f}) {
                        const float stubLen = randFromSeed(
                            gSeed ^ static_cast<uint32_t>((edge * 31 + static_cast<int>(gx * 13.0f)) + 200),
                            4.5f, 9.2f);
                        BuildingPiece* girder = addBuildingPiece(
                            building, damageSystem, PieceType::Rubble, -1,
                            spurPt(edgeD + dirSign * stubLen * 0.44f, gx, deckBottom - 0.65f),
                            Vector3{0.78f, 0.76f, stubLen}, spurYaw, colSteelGirder);
                        girder->fallPitch = dirSign * 0.24f;
                        girder->surfaceOverride = SurfaceKind::Metal;
                    }
                    for (const float sideS : {-1.0f, 1.0f}) {
                        building.visualDecors.push_back(VisualDecor{
                            -1, spurPt(edgeD - dirSign * 1.1f, sideS * (spurHalfW - 0.6f),
                                       spec.deckTop + 1.8f),
                            Vector3{0.65f, 0.65f, 0.65f}, spurYaw, 0.0f, 0.0f,
                            colAmberStud, SurfaceKind::Default, true,
                            LightingSystem::kFaceAll});
                    }
                }

                // Massive fractured hanging roadway slab plunging down from one broken lip!
                const bool hangFromSouth = (gi == 0);
                const float hangLen = 15.5f;
                const float hangPitch = hangFromSouth ? 0.56f : -0.56f;
                const float hangEdge = hangFromSouth ? gA : gB;
                const float hangDir = hangFromSouth ? 1.0f : -1.0f;
                const float hangMidD = hangEdge + hangDir * (std::cos(0.56f) * hangLen * 0.46f);
                const float hangY = spec.deckTop - std::sin(0.56f) * (hangLen * 0.50f) - 0.45f;
                BuildingPiece* hangSlab = addBuildingPiece(
                    building, damageSystem, PieceType::Rubble, -1,
                    spurPt(hangMidD, hangFromSouth ? -0.4f : 0.4f, hangY),
                    Vector3{spurW * 0.92f, spec.deckThickness, hangLen},
                    spurYaw + (hangFromSouth ? 0.05f : -0.05f),
                    pieceColor(PieceType::HighwayDeck));
                hangSlab->fallPitch = hangPitch;
                hangSlab->fallRoll = hangFromSouth ? -0.10f : 0.10f;
                hangSlab->surfaceOverride = SurfaceKind::Asphalt;

                // Fallen shattered bridge deck slabs & concrete rubble resting on the -42u canyon floor!
                for (int cs = 0; cs < 2; ++cs) {
                    const float cOffD = (cs == 0) ? -7.5f : 8.0f;
                    const float cLat = (cs == 0) ? -2.8f : 3.2f;
                    const float cPitch = (cs == 0) ? 0.28f : -0.22f;
                    BuildingPiece* fallenSlab = addBuildingPiece(
                        building, damageSystem, PieceType::Rubble, -1,
                        spurPt(gMid + cOffD, cLat, floorY + 2.2f),
                        Vector3{spurW * 0.84f, spec.deckThickness, 14.5f},
                        spurYaw + (cs == 0 ? 0.18f : -0.24f),
                        pieceColor(PieceType::HighwayDeck));
                    fallenSlab->fallPitch = cPitch;
                    fallenSlab->fallRoll = (cs == 0) ? 0.14f : -0.16f;
                    fallenSlab->surfaceOverride = SurfaceKind::Asphalt;
                }
                const Vector3 floorRubble = spurPt(gMid, 0.0f, floorY);
                addRubbleMound(building, damageSystem, gSeed + 99u,
                               floorRubble, floorY, 8.8f, 8.8f, 4.2f,
                               kGapPileChunks + 4, -1);
            }

            // (d) Collapsed rockfall & pitched broken highway concrete slabs spilling onto
            //     the elevated deck right at the blocked mountain tunnel entrance!
            for (int ts = 0; ts < 2; ++ts) {
                const float td = totalLen - (ts == 0 ? 11.5f : 6.2f);
                const float tLat = (ts == 0) ? -3.4f : 3.6f;
                BuildingPiece* tSlab = addBuildingPiece(
                    building, damageSystem, PieceType::Rubble, -1,
                    spurPt(td, tLat, spec.deckTop + 1.25f),
                    Vector3{7.2f, 1.4f, 6.4f}, spurYaw + (ts == 0 ? 0.22f : -0.18f),
                    colPierConcrete);
                tSlab->fallPitch = (ts == 0) ? 0.36f : -0.30f;
                tSlab->fallRoll = (ts == 0) ? -0.14f : 0.16f;
                tSlab->surfaceOverride = SurfaceKind::Concrete;
            }
        } else {
            // Standard SE / SW map-edge collapsed highway end!
            // Snapped steel I-beam stubs protruding from the broken deck edge.
            for (const float gx : {-spurHalfW * 0.65f, -spurHalfW * 0.22f,
                                    spurHalfW * 0.22f,  spurHalfW * 0.65f}) {
                const float stubLen = randFromSeed(endSeed ^ static_cast<uint32_t>(gx * 17.0f + 100.0f),
                                                   4.0f, 8.2f);
                BuildingPiece* girder = addBuildingPiece(
                    building, damageSystem, PieceType::Rubble, -1,
                    spurPt(intactEnd + stubLen * 0.42f, gx, deckBottom - 0.55f),
                    Vector3{0.75f, 0.72f, stubLen}, spurYaw, colSteelGirder);
                girder->fallPitch = 0.18f;
                girder->surfaceOverride = SurfaceKind::Metal;
            }

            // First collapsed fractured highway deck slab plunging down off the snapped end.
            const float slab1Len = std::min(16.0f, collapsedLen * 0.50f);
            const float slab1Pitch = 0.42f;  // ~24 deg downward plunge from snapped deck edge
            const float slab1MidD = intactEnd + slab1Len * 0.44f;
            const float slab1Y = spec.deckTop - std::sin(slab1Pitch) * (slab1Len * 0.50f) - 0.45f;
            BuildingPiece* slab1 = addBuildingPiece(
                building, damageSystem, PieceType::Rubble, -1,
                spurPt(slab1MidD, -0.35f, slab1Y),
                Vector3{spurW * 0.94f, spec.deckThickness, slab1Len},
                spurYaw + 0.04f, pieceColor(PieceType::HighwayDeck));
            slab1->fallPitch = slab1Pitch;
            slab1->fallRoll = -0.07f;
            slab1->surfaceOverride = SurfaceKind::Asphalt;

            // Second shattered highway deck slab lying low & grounded on the rubble at the map edge.
            const float slab2Len = std::min(14.0f, collapsedLen * 0.44f);
            const float slab2Pitch = 0.20f;  // low collapsed slab resting solidly into ground rubble
            const float slab2MidD = std::min(totalLen - 5.5f, intactEnd + slab1Len + slab2Len * 0.34f);
            const float slab2Y = std::sin(slab2Pitch) * (slab2Len * 0.45f) + 0.55f;
            BuildingPiece* slab2 = addBuildingPiece(
                building, damageSystem, PieceType::Rubble, -1,
                spurPt(slab2MidD, 0.55f, slab2Y),
                Vector3{spurW * 0.88f, spec.deckThickness, slab2Len},
                spurYaw - 0.06f, pieceColor(PieceType::HighwayDeck));
            slab2->fallPitch = slab2Pitch;
            slab2->fallRoll = 0.09f;
            slab2->surfaceOverride = SurfaceKind::Asphalt;

            // Fallen concrete Jersey barrier & parapet chunks tumbled on the ground beside the collapse.
            for (const float rSide : {-1.0f, 1.0f}) {
                BuildingPiece* railChunk = addBuildingPiece(
                    building, damageSystem, PieceType::Rubble, -1,
                    spurPt(slab1MidD + 4.5f, rSide * (spurHalfW * 0.72f), 0.75f),
                    Vector3{0.85f, 1.0f, 9.5f}, spurYaw + rSide * 0.22f,
                    pieceColor(PieceType::HighwayRail));
                railChunk->fallPitch = 0.10f;
                railChunk->fallRoll = rSide * 0.65f;
            }

            // Ground rubble mounds beneath the collapsed highway end (kept off any road).
            for (int rp = 0; rp < 2; ++rp) {
                const float dR = std::min(totalLen - 5.0f, intactEnd + 7.5f + static_cast<float>(rp) * 12.5f);
                const Vector3 rPos = spurPt(dR, (rp == 0 ? -2.2f : 2.2f), 0.0f);
                if (!isOnAnyRoad(rPos.x, rPos.z, 5.0f)) {
                    addRubbleMound(building, damageSystem, endSeed + static_cast<uint32_t>(rp) * 59u,
                                   Vector3{rPos.x, 0.0f, rPos.z}, 0.0f, 6.2f, 6.2f, 2.6f,
                                   kGapPileChunks + 2, -1);
                }
            }
        }
    }

    building.boundsMin = boundsMin;
    building.boundsMax = boundsMax;
    highway.isOval_ = true;
    highway.spurs_ = spec.spurs;
    highway.ringCenter_ = spec.center;
    highway.ringRadiusX_ = rx;
    highway.ringRadiusZ_ = rz;
    highway.ringBandPad_ = spec.deckWidth + 36.0f;
    for (const auto& p : building.pieces) {
        if (!p) continue;
        if (p->type == PieceType::HighwayDeck) {
            highway.surfacePieces_.push_back(p.get());
            highway.deckPieces_.push_back(p.get());
        } else if (p->type == PieceType::HighwayRail) {
            highway.surfacePieces_.push_back(p.get());
        }
    }
    highway.buildSurfaceGrid();
    return highway;
}

void Highway::buildSurfaceGrid() {
    surfaceEntries_.clear();
    surfaceGrid_.clear();
    rampGrid_.clear();
    surfGridCols_ = 0;
    surfGridRows_ = 0;
    if (surfacePieces_.empty() && ramps_.empty()) return;

    float minX = building.boundsMin.x - 16.0f;
    float minZ = building.boundsMin.z - 16.0f;
    float maxX = building.boundsMax.x + 16.0f;
    float maxZ = building.boundsMax.z + 16.0f;
    for (const RampSurface& r : ramps_) {
        const float pad = r.halfWidth + kSurfaceMargin + 2.0f;
        minX = std::min(minX, std::min(r.p0.x, r.p1.x) - pad);
        minZ = std::min(minZ, std::min(r.p0.z, r.p1.z) - pad);
        maxX = std::max(maxX, std::max(r.p0.x, r.p1.x) + pad);
        maxZ = std::max(maxZ, std::max(r.p0.z, r.p1.z) + pad);
    }
    surfGridMinX_ = std::floor(minX / kSurfaceCellSize) * kSurfaceCellSize;
    surfGridMinZ_ = std::floor(minZ / kSurfaceCellSize) * kSurfaceCellSize;
    surfGridCols_ = std::max(1, static_cast<int>(std::ceil((maxX - surfGridMinX_) / kSurfaceCellSize)) + 1);
    surfGridRows_ = std::max(1, static_cast<int>(std::ceil((maxZ - surfGridMinZ_) / kSurfaceCellSize)) + 1);
    const size_t nCells = static_cast<size_t>(surfGridCols_ * surfGridRows_);
    surfaceGrid_.resize(nCells);
    rampGrid_.resize(nCells);

    const float invCell = 1.0f / kSurfaceCellSize;
    surfaceEntries_.reserve(surfacePieces_.size());
    for (const BuildingPiece* piece : surfacePieces_) {
        if (!piece) continue;
        SurfaceEntry e{};
        e.piece = piece;
        e.cx = piece->center.x;
        e.cz = piece->center.z;
        e.hx = piece->half.x + kSurfaceMargin;
        e.hz = piece->half.z + kSurfaceMargin;
        e.cosYaw = std::cos(piece->yaw);
        e.sinYaw = std::sin(piece->yaw);
        e.top = piece->center.y + piece->half.y;
        e.bottom = piece->center.y - piece->half.y;
        e.isDeck = (piece->type == PieceType::HighwayDeck);
        const uint16_t idx = static_cast<uint16_t>(surfaceEntries_.size());
        surfaceEntries_.push_back(e);

        const float ex = std::fabs(e.cosYaw) * e.hx + std::fabs(e.sinYaw) * e.hz;
        const float ez = std::fabs(e.sinYaw) * e.hx + std::fabs(e.cosYaw) * e.hz;
        const int x0 = std::clamp(static_cast<int>(std::floor((e.cx - ex - surfGridMinX_) * invCell)), 0, surfGridCols_ - 1);
        const int x1 = std::clamp(static_cast<int>(std::floor((e.cx + ex - surfGridMinX_) * invCell)), 0, surfGridCols_ - 1);
        const int z0 = std::clamp(static_cast<int>(std::floor((e.cz - ez - surfGridMinZ_) * invCell)), 0, surfGridRows_ - 1);
        const int z1 = std::clamp(static_cast<int>(std::floor((e.cz + ez - surfGridMinZ_) * invCell)), 0, surfGridRows_ - 1);
        for (int cz = z0; cz <= z1; ++cz) {
            for (int cx = x0; cx <= x1; ++cx) {
                surfaceGrid_[static_cast<size_t>(cz * surfGridCols_ + cx)].push_back(idx);
            }
        }
    }

    for (size_t ri = 0; ri < ramps_.size() && ri < 65535u; ++ri) {
        const RampSurface& r = ramps_[ri];
        const float pad = r.halfWidth + kSurfaceMargin + 1.0f;
        const int x0 = std::clamp(static_cast<int>(std::floor((std::min(r.p0.x, r.p1.x) - pad - surfGridMinX_) * invCell)), 0, surfGridCols_ - 1);
        const int x1 = std::clamp(static_cast<int>(std::floor((std::max(r.p0.x, r.p1.x) + pad - surfGridMinX_) * invCell)), 0, surfGridCols_ - 1);
        const int z0 = std::clamp(static_cast<int>(std::floor((std::min(r.p0.z, r.p1.z) - pad - surfGridMinZ_) * invCell)), 0, surfGridRows_ - 1);
        const int z1 = std::clamp(static_cast<int>(std::floor((std::max(r.p0.z, r.p1.z) + pad - surfGridMinZ_) * invCell)), 0, surfGridRows_ - 1);
        for (int cz = z0; cz <= z1; ++cz) {
            for (int cx = x0; cx <= x1; ++cx) {
                rampGrid_[static_cast<size_t>(cz * surfGridCols_ + cx)].push_back(static_cast<uint16_t>(ri));
            }
        }
    }
}

bool Highway::nearHighwayFootprint(const Vector3& pos) const {
    if (pos.x < building.boundsMin.x - 4.0f || pos.x > building.boundsMax.x + 4.0f ||
        pos.z < building.boundsMin.z - 4.0f || pos.z > building.boundsMax.z + 4.0f) {
        return false;
    }
    if (isOval_ && ringRadiusX_ > 1.0f && ringRadiusZ_ > 1.0f) {
        if (hasCrossBranch_ &&
            std::fabs(pos.z - ringCenter_.z) <= crossBranchHalfW_ + 14.0f &&
            std::fabs(pos.x - ringCenter_.x) <= ringRadiusX_ + 14.0f) {
            return true;
        }
        for (const HighwaySpurSpec& spur : spurs_) {
            const float vx = spur.end.x - spur.start.x;
            const float vz = spur.end.z - spur.start.z;
            const float lenSq = vx * vx + vz * vz;
            if (lenSq < 1e-4f) continue;
            const float t = std::clamp(
                ((pos.x - spur.start.x) * vx + (pos.z - spur.start.z) * vz) / lenSq,
                0.0f, 1.0f);
            const float dx = pos.x - (spur.start.x + vx * t);
            const float dz = pos.z - (spur.start.z + vz * t);
            const float pad = spur.width * 0.5f + spur.flareRadius * 0.5f + 8.0f;
            if (dx * dx + dz * dz <= pad * pad) return true;
        }
        // Normalized ellipse radius: ~1.0 on the deck centerline; skip interior
        // and exterior ground far from the ring/ramps in 4 float ops.
        const float nx = (pos.x - ringCenter_.x) / ringRadiusX_;
        const float nz = (pos.z - ringCenter_.z) / ringRadiusZ_;
        const float eSq = nx * nx + nz * nz;
        const float pad = ringBandPad_ / std::min(ringRadiusX_, ringRadiusZ_);
        const float lo = std::max(0.0f, 1.0f - pad);
        const float hi = 1.0f + pad;
        if (eSq < lo * lo || eSq > hi * hi) return false;
    }
    return true;
}

float Highway::groundHeight(const Vector3& pos, float bodyY, float stepUp,
                            bool* blockedOut) const {
    if (!nearHighwayFootprint(pos)) {
        if (blockedOut != nullptr) *blockedOut = false;
        return 0.0f;
    }

    float ground = 0.0f;
    bool blocked = false;
    const float reach = bodyY + stepUp;

    // Fast O(1) 32u cell lookup with precomputed cos/sin (0 trig, ~2-4 pieces vs ~900)!
    if (!surfaceGrid_.empty()) {
        const int gx = static_cast<int>(std::floor((pos.x - surfGridMinX_) / kSurfaceCellSize));
        const int gz = static_cast<int>(std::floor((pos.z - surfGridMinZ_) / kSurfaceCellSize));
        if (gx >= 0 && gx < surfGridCols_ && gz >= 0 && gz < surfGridRows_) {
            const size_t cellIdx = static_cast<size_t>(gz * surfGridCols_ + gx);
            for (const uint16_t idx : surfaceGrid_[cellIdx]) {
                const SurfaceEntry& e = surfaceEntries_[idx];
                if (e.piece->health <= 0.0f || e.piece->state != PieceState::Standing) continue;
                const float dx = pos.x - e.cx;
                const float dz = pos.z - e.cz;
                const float lx = dx * e.cosYaw - dz * e.sinYaw;
                const float lz = dx * e.sinYaw + dz * e.cosYaw;
                if (std::fabs(lx) > e.hx || std::fabs(lz) > e.hz) continue;
                if (e.top <= reach) {
                    ground = std::max(ground, e.top);
                } else if (e.bottom <= reach) {
                    blocked = true;
                }
            }
            for (const uint16_t ri : rampGrid_[cellIdx]) {
                const RampSurface& ramp = ramps_[ri];
                if (ramp.piece != nullptr && (ramp.piece->health <= 0.0f ||
                                              ramp.piece->state != PieceState::Standing)) {
                    continue;
                }
                const float dx = ramp.p1.x - ramp.p0.x;
                const float dz = ramp.p1.z - ramp.p0.z;
                const float len2 = dx * dx + dz * dz;
                if (len2 < 1.0e-6f) continue;
                const float len = std::sqrt(len2);
                const float uRaw = ((pos.x - ramp.p0.x) * dx + (pos.z - ramp.p0.z) * dz) / len2;
                const float uSlack = kSurfaceMargin / len;
                if (uRaw < -uSlack || uRaw > 1.0f + uSlack) continue;
                const float u = std::clamp(uRaw, 0.0f, 1.0f);
                const float cx = ramp.p0.x + dx * u;
                const float cz = ramp.p0.z + dz * u;
                const float distSq = (pos.x - cx) * (pos.x - cx) + (pos.z - cz) * (pos.z - cz);
                const float lateralLimit = ramp.halfWidth + kSurfaceMargin;
                if (distSq > lateralLimit * lateralLimit) continue;
                const float top = ramp.h0 + (ramp.h1 - ramp.h0) * u;
                if (top <= reach) {
                    ground = std::max(ground, top);
                } else {
                    blocked = true;
                }
            }
        }
        if (blockedOut != nullptr) *blockedOut = blocked;
        return ground;
    }

    for (const BuildingPiece* piece : surfacePieces_) {
        if (piece->health <= 0.0f || piece->state != PieceState::Standing) continue;
        if (!deckSurfaceContains(*piece, pos)) continue;
        const float top = piece->center.y + piece->half.y;
        const float bottom = piece->center.y - piece->half.y;
        if (top <= reach) {
            ground = std::max(ground, top);
        } else if (bottom <= reach) {
            blocked = true;  // wall: too tall to step, low enough to hit
        }
    }

    for (const RampSurface& ramp : ramps_) {
        if (ramp.piece != nullptr && (ramp.piece->health <= 0.0f ||
                                      ramp.piece->state != PieceState::Standing)) {
            continue;
        }
        const float dx = ramp.p1.x - ramp.p0.x;
        const float dz = ramp.p1.z - ramp.p0.z;
        const float len2 = dx * dx + dz * dz;
        if (len2 < 1.0e-6f) continue;
        const float len = std::sqrt(len2);
        const float uRaw = ((pos.x - ramp.p0.x) * dx + (pos.z - ramp.p0.z) * dz) / len2;
        const float uSlack = kSurfaceMargin / len;
        if (uRaw < -uSlack || uRaw > 1.0f + uSlack) continue;
        const float u = std::clamp(uRaw, 0.0f, 1.0f);
        const float cx = ramp.p0.x + dx * u;
        const float cz = ramp.p0.z + dz * u;
        const float distSq = (pos.x - cx) * (pos.x - cx) + (pos.z - cz) * (pos.z - cz);
        const float lateralLimit = ramp.halfWidth + kSurfaceMargin;
        if (distSq > lateralLimit * lateralLimit) continue;

        const float top = ramp.h0 + (ramp.h1 - ramp.h0) * u;
        if (top <= reach) {
            ground = std::max(ground, top);
        } else {
            blocked = true;  // ramps are solid wedges from the ground up
        }
    }

    if (blockedOut != nullptr) *blockedOut = blocked;
    return ground;
}

float Highway::ceilingAbove(const Vector3& pos, float fromY) const {
    if (!nearHighwayFootprint(pos)) return 1e30f;
    float ceiling = 1e30f;
    if (!surfaceGrid_.empty()) {
        const int gx = static_cast<int>(std::floor((pos.x - surfGridMinX_) / kSurfaceCellSize));
        const int gz = static_cast<int>(std::floor((pos.z - surfGridMinZ_) / kSurfaceCellSize));
        if (gx >= 0 && gx < surfGridCols_ && gz >= 0 && gz < surfGridRows_) {
            for (const uint16_t idx : surfaceGrid_[static_cast<size_t>(gz * surfGridCols_ + gx)]) {
                const SurfaceEntry& e = surfaceEntries_[idx];
                if (!e.isDeck || e.piece->health <= 0.0f || e.piece->state != PieceState::Standing) continue;
                const float dx = pos.x - e.cx;
                const float dz = pos.z - e.cz;
                const float lx = dx * e.cosYaw - dz * e.sinYaw;
                const float lz = dx * e.sinYaw + dz * e.cosYaw;
                if (std::fabs(lx) > e.hx || std::fabs(lz) > e.hz) continue;
                if (e.bottom > fromY) ceiling = std::min(ceiling, e.bottom);
            }
        }
        return ceiling;
    }
    for (const BuildingPiece* piece : deckPieces_) {
        if (piece->health <= 0.0f || piece->state != PieceState::Standing) continue;
        if (!deckSurfaceContains(*piece, pos)) continue;
        const float underside = piece->center.y - piece->half.y;
        if (underside > fromY) ceiling = std::min(ceiling, underside);
    }
    return ceiling;
}

int Highway::sectorIndexFor(const Vector3& pt) const {
    float ang = std::atan2(pt.z - ringCenter_.z, pt.x - ringCenter_.x);
    if (ang < 0.0f) ang += 2.0f * PI;
    return std::clamp(
        static_cast<int>(std::floor(ang / (2.0f * PI) * static_cast<float>(kSectorCount))),
        0, kSectorCount - 1);
}

void Highway::bakeSector(int sectorIdx) const {
    if (sectorIdx < 0 || sectorIdx >= static_cast<int>(sectorCaches_.size())) return;
    SectorCache& sc = sectorCaches_[static_cast<size_t>(sectorIdx)];

    sectorBakeScratch_.clear();
    BakedSurfaceBuffers& buf = sectorBakeScratch_;
    const int alive =
        building.appendNearGeometry(buf, sectorIdx, kSectorCount, ringCenter_);
    Vector3 bMin{1e30f, 1e30f, 1e30f};
    Vector3 bMax{-1e30f, -1e30f, -1e30f};
    bool any = false;
    for (int si = 0; si < kSurfaceKindCount; ++si) {
        const auto& p = buf.pos[si];
        for (size_t i = 0; i + 2 < p.size(); i += 3) {
            bMin.x = std::min(bMin.x, p[i]);
            bMin.y = std::min(bMin.y, p[i + 1]);
            bMin.z = std::min(bMin.z, p[i + 2]);
            bMax.x = std::max(bMax.x, p[i]);
            bMax.y = std::max(bMax.y, p[i + 1]);
            bMax.z = std::max(bMax.z, p[i + 2]);
            any = true;
        }
    }
    if (any) {
        sc.boundsMin = bMin;
        sc.boundsMax = bMax;
        sc.boundsCenter = Vector3Scale(Vector3Add(bMin, bMax), 0.5f);
        sc.boundsRadius =
            Vector3Length(Vector3Scale(Vector3Subtract(bMax, bMin), 0.5f));
        auto nextCache = std::make_unique<StaticCubeMeshCache>();
        uploadBakedSurfaceBuffers(buf, *nextCache);
        sc.cache = std::move(nextCache);
    } else {
        sc.cache.reset();
        sc.boundsRadius = 0.0f;
    }
    sc.aliveCount = alive;
    if (sc.dirtyFlag) *sc.dirtyFlag = false;
    sc.lastBakeTime = GetTime();
    sc.built = true;
}

void Highway::initSectorCaches() const {
    sectorCaches_.clear();
    sectorCaches_.resize(kSectorCount);
    for (int s = 0; s < kSectorCount; ++s) {
        sectorCaches_[static_cast<size_t>(s)].dirtyFlag = std::make_unique<bool>(false);
    }
    // Route each highway piece's cache-dirty pointer directly to its OWN sector
    // so damage in 1 sector NEVER invalidates or re-uploads the other 7 sectors!
    for (const auto& piece : building.pieces) {
        if (!piece) continue;
        const int s = sectorIndexFor(piece->center);
        piece->ownerCacheDirty = sectorCaches_[static_cast<size_t>(s)].dirtyFlag.get();
    }
    int totalAlive = 0;
    for (int s = 0; s < kSectorCount; ++s) {
        bakeSector(s);
        totalAlive += sectorCaches_[static_cast<size_t>(s)].aliveCount;
    }
    building.renderCacheAliveCount_ = totalAlive;
    building.renderCachePieceCount_ = totalAlive;
    if (building.cacheDirtyFlag_ != nullptr) *building.cacheDirtyFlag_ = false;
    sectorCachesBuilt_ = true;
}

void Highway::prewarmDrawCaches() const {
    if (building.pieces.empty() || !building.renderCacheBakeable()) return;
    if (!isOval_) {
        building.prewarmRenderCache();
        return;
    }
    if (!sectorCachesBuilt_) {
        initSectorCaches();
    }
}

void Highway::draw(const LightingSystem* lighting, const geom::Frustum* frustum,
                   const Vector3* cameraPos) const {
    if (!isOval_ || lighting == nullptr || !lighting->isReady() ||
        cameraPos == nullptr || !building.renderCacheBakeable()) {
        if (sectorCachesBuilt_) {
            // Restore building-wide dirty flag while falling back during active collapse.
            for (const auto& piece : building.pieces) {
                if (piece) piece->ownerCacheDirty = building.cacheDirtyFlag_.get();
            }
            sectorCaches_.clear();
            sectorCachesBuilt_ = false;
        }
        building.draw(lighting, frustum, cameraPos);
        return;
    }

    if (!sectorCachesBuilt_) {
        initSectorCaches();
    }

    const bool shadowPass = lighting->isShadowPass();
    const double now = GetTime();
    const float fogMax = lighting->activeCullRange(20.0f);
    const float fogSq = fogMax * fogMax;
    for (int s = 0; s < static_cast<int>(sectorCaches_.size()); ++s) {
        SectorCache& sc = sectorCaches_[static_cast<size_t>(s)];
        // Cull sectors outside active range or frustum BEFORE considering any re-bake
        // so distant AI collisions never trigger GPU uploads off-screen!
        if (sc.built && sc.boundsRadius > 0.1f) {
            const Vector3 clamped{
                std::clamp(cameraPos->x, sc.boundsMin.x, sc.boundsMax.x),
                std::clamp(cameraPos->y, sc.boundsMin.y, sc.boundsMax.y),
                std::clamp(cameraPos->z, sc.boundsMin.z, sc.boundsMax.z),
            };
            if (Vector3DistanceSqr(*cameraPos, clamped) > fogSq) continue;
            if (frustum != nullptr &&
                !frustum->intersectsSphere(sc.boundsCenter, sc.boundsRadius)) {
                continue;
            }
        }
        const bool dirty = (!shadowPass && sc.dirtyFlag != nullptr && *sc.dirtyFlag);
        if (dirty) {
            int aliveNow = 0;
            for (const auto& piece : building.pieces) {
                if (piece && piece->health > 0.0f &&
                    piece->ownerCacheDirty == sc.dirtyFlag.get()) {
                    ++aliveNow;
                }
            }
            const bool structuralChange = (aliveNow != sc.aliveCount);
            const double cooldown = structuralChange ? 0.05 : 1.50;
            if (now - sc.lastBakeTime >= cooldown &&
                tryConsumeFrameMeshBakeBudget(/*criticalDestruction=*/structuralChange)) {
                bakeSector(s);
            }
        }
        if (!sc.cache) continue;
        for (int si = 0; si < kSurfaceKindCount; ++si) {
            if (sc.cache->meshes[si].vertexCount > 0) {
                lighting->queueStaticCubeMesh(sc.cache->meshes[si],
                                              static_cast<SurfaceKind>(si));
            }
        }
    }
    building.drawFixtureGlows(lighting, frustum, cameraPos, /*mountsBaked=*/true);
}
