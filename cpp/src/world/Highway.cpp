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
}  // namespace

Highway createHighway(const Vector3& center, float halfLength, DamageSystem& damageSystem) {
    Highway highway;
    Building& building = highway.building;
    building.origin = center;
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
        const float midZ = center.z + (zLow + zHigh) * 0.5f;
        BuildingPiece* ramp = addBuildingPiece(
            building, damageSystem, PieceType::HighwayRamp, -1,
            Vector3{x, kDeckTop * 0.5f, midZ},
            Vector3{kDeckWidth, kDeckThickness, slopeLength * 0.5f}, 0.0f,
            pieceColor(PieceType::HighwayRamp));
        // Rising toward +z means the +z end is up: negative pitch about X in
        // the rayObb/drawCube convention.
        ramp->fallPitch = (zHigh > zLow) ? -pitch : pitch;
        highway.ramps_.push_back(Highway::RampSlope{
            x - kDeckWidth * 0.5f, x + kDeckWidth * 0.5f, center.z + zLow,
            center.z + zHigh, kDeckTop});
    };
    addRamp(center.z - halfLength + baseInset, center.z - deckHalfZ);  // south on-ramp
    addRamp(center.z + halfLength - baseInset, center.z + deckHalfZ);  // north off-ramp

    return highway;
}

float Highway::groundHeight(const Vector3& pos, float bodyY, float stepUp,
                            bool* blockedOut) const {
    float ground = 0.0f;
    bool blocked = false;
    const float reach = bodyY + stepUp;

    for (const auto& piece : building.pieces) {
        if (!piece || piece->health <= 0.0f) continue;
        if (piece->state != PieceState::Standing) continue;
        if (piece->type != PieceType::HighwayDeck &&
            piece->type != PieceType::HighwayRail) {
            continue;
        }
        if (std::fabs(pos.x - piece->center.x) > piece->half.x + kSurfaceMargin ||
            std::fabs(pos.z - piece->center.z) > piece->half.z + kSurfaceMargin) {
            continue;
        }
        const float top = piece->center.y + piece->half.y;
        const float bottom = piece->center.y - piece->half.y;
        if (top <= reach) {
            ground = std::max(ground, top);
        } else if (bottom <= reach) {
            blocked = true;  // wall: too tall to step, low enough to hit
        }
        // else: fully overhead — never blocks a ground-level body.
    }

    for (const RampSlope& ramp : ramps_) {
        if (pos.x < ramp.xMin - kSurfaceMargin || pos.x > ramp.xMax + kSurfaceMargin) {
            continue;
        }
        const float zMin = std::min(ramp.zLow, ramp.zHigh);
        const float zMax = std::max(ramp.zLow, ramp.zHigh);
        if (pos.z < zMin - kSurfaceMargin || pos.z > zMax + kSurfaceMargin) continue;
        const float t = (pos.z - ramp.zLow) / (ramp.zHigh - ramp.zLow);
        const float top = ramp.topHeight * t;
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
    float ceiling = 1e30f;
    for (const auto& piece : building.pieces) {
        if (!piece || piece->health <= 0.0f) continue;
        if (piece->state != PieceState::Standing) continue;
        if (piece->type != PieceType::HighwayDeck) continue;
        if (std::fabs(pos.x - piece->center.x) > piece->half.x + kSurfaceMargin ||
            std::fabs(pos.z - piece->center.z) > piece->half.z + kSurfaceMargin) {
            continue;
        }
        const float underside = piece->center.y - piece->half.y;
        if (underside > fromY) ceiling = std::min(ceiling, underside);
    }
    return ceiling;
}
