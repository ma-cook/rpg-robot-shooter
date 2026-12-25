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

float smoothstep01(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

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
    return highway;
}

Highway createHighway(const HighwaySpec& spec, DamageSystem& damageSystem) {
    Highway highway;
    Building& building = highway.building;
    building.origin = spec.center;
    // The oval ring's bounds enclose the whole city; never collapse it into
    // one silhouette box (that would hide the ring, pillars and deck gaps).
    building.allowSilhouette = false;
    highway.deckTop_ = spec.deckTop;
    building.floors = 1;
    building.collapsedFloors.assign(1, 0);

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

    const auto ellipsePoint = [&](float angle) {
        return Vector3{cx + rx * std::cos(angle), 0.0f, cz + rz * std::sin(angle)};
    };
    const auto outwardNormal = [&](float angle) {
        const float nx = rz * std::cos(angle);
        const float nz = rx * std::sin(angle);
        const float len = std::sqrt(nx * nx + nz * nz);
        if (len < 1.0e-5f) return Vector3{1.0f, 0.0f, 0.0f};
        return Vector3{nx / len, 0.0f, nz / len};
    };
    const auto railSkippedAtMerge = [&](int segment, float sideSign) {
        const float segmentCenterAngle = step * (static_cast<float>(segment) + 0.5f);
        for (const HighwayRampSpec& ramp : spec.ramps) {
            const float rampSide = ramp.side >= 0 ? 1.0f : -1.0f;
            if (rampSide != sideSign) continue;
            if (std::fabs(angleDelta(segmentCenterAngle, ramp.angle)) <= 1.6f * step) {
                return true;
            }
        }
        return false;
    };

    // --- Deck + rails (skipping destroyed chords) ----------------------------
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

        addBuildingPiece(building, damageSystem, PieceType::HighwayDeck, -1,
                         Vector3{midX, spec.deckTop - spec.deckThickness * 0.5f, midZ},
                         Vector3{spec.deckWidth, spec.deckThickness, span}, yaw,
                         pieceColor(PieceType::HighwayDeck));

        for (const float sideSign : {-1.0f, 1.0f}) {
            if (railSkippedAtMerge(i, sideSign)) continue;
            const float localX =
                sideSign * (spec.deckWidth * 0.5f - spec.railThickness * 0.5f);
            const float wx = midX + localX * cosYaw;
            const float wz = midZ - localX * sinYaw;
            addBuildingPiece(building, damageSystem, PieceType::HighwayRail, -1,
                             Vector3{wx, spec.deckTop + spec.railHeight * 0.5f, wz},
                             Vector3{spec.railThickness, spec.railHeight, span}, yaw,
                             pieceColor(PieceType::HighwayRail));
        }
    }

    // --- Support pillars every 2 segments; those near gaps become stubs ------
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
            addRubbleMound(building, damageSystem,
                           0x7100u + static_cast<uint32_t>(boundary) * 131u,
                           Vector3{base.x, 0.0f, base.z}, 0.0f, 1.85f, 1.85f, 2.0f,
                           kStubChunks, -1);
        } else {
            addBuildingPiece(building, damageSystem, PieceType::Pillar, -1,
                             Vector3{base.x, deckBottom * 0.5f, base.z},
                             Vector3{spec.pillarSize, deckBottom, spec.pillarSize}, 0.0f,
                             pieceColor(PieceType::Pillar));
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
            const float radius = randFromSeed(seed ^ 0x1u, 4.0f, 6.0f);
            const float height = randFromSeed(seed ^ 0x2u, 1.2f, 2.2f);
            addRubbleMound(building, damageSystem, seed,
                           Vector3{centerPoint.x, 0.0f, centerPoint.z}, 0.0f, radius,
                           radius, height, kGapPileChunks, 0);
        }
        ++runIndex;
    }

    // --- Diagonal ramps ------------------------------------------------------
    for (const HighwayRampSpec& ramp : spec.ramps) {
        const int rampSegments = std::max(1, ramp.segments);
        const float sideSign = ramp.side >= 0 ? 1.0f : -1.0f;
        const float thetaMerge = ramp.angle;
        const float sinM = std::sin(thetaMerge);
        const float cosM = std::cos(thetaMerge);
        float localRadius = std::sqrt((rx * sinM) * (rx * sinM) + (rz * cosM) * (rz * cosM));
        if (localRadius < 1.0e-3f) localRadius = 1.0f;
        const float deltaTheta = ramp.arcLength / localRadius;
        const float thetaBase = thetaMerge - deltaTheta;

        struct Sample {
            float x = 0.0f;
            float z = 0.0f;
            float h = 0.0f;
        };
        const auto sampleAt = [&](float t) {
            const float s = smoothstep01(t);
            const float theta = thetaBase + deltaTheta * t;
            const Vector3 p = ellipsePoint(theta);
            const Vector3 n = outwardNormal(theta);
            const float lateral =
                sideSign * (ramp.startLateral + (ramp.mergeLateral - ramp.startLateral) * s);
            Sample sample;
            sample.x = p.x + n.x * lateral;
            sample.z = p.z + n.z * lateral;
            sample.h = spec.deckTop * s;
            return sample;
        };

        Sample prev = sampleAt(0.0f);
        for (int k = 0; k < rampSegments; ++k) {
            const Sample next = sampleAt(static_cast<float>(k + 1) / rampSegments);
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

            BuildingPiece* piece = addBuildingPiece(
                building, damageSystem, PieceType::HighwayRamp, -1,
                Vector3{midX, centerY, midZ},
                Vector3{ramp.width, spec.deckThickness, slopeLength + 0.05f}, yaw,
                pieceColor(PieceType::HighwayRamp));
            piece->fallPitch = pitch;

            highway.ramps_.push_back(Highway::RampSurface{
                Vector3{prev.x, 0.0f, prev.z}, Vector3{next.x, 0.0f, next.z}, prev.h,
                next.h, ramp.width * 0.5f, piece});
            prev = next;
        }
    }

    building.boundsMin =
        Vector3{cx - rx - 20.0f, 0.0f, cz - rz - 20.0f};
    building.boundsMax =
        Vector3{cx + rx + 20.0f, spec.deckTop + spec.railHeight + 1.0f, cz + rz + 20.0f};
    highway.isOval_ = true;
    highway.ringCenter_ = spec.center;
    highway.ringRadiusX_ = rx;
    highway.ringRadiusZ_ = rz;
    highway.ringBandPad_ = spec.deckWidth + 24.0f;
    for (const auto& p : building.pieces) {
        if (!p) continue;
        if (p->type == PieceType::HighwayDeck) {
            highway.surfacePieces_.push_back(p.get());
            highway.deckPieces_.push_back(p.get());
        } else if (p->type == PieceType::HighwayRail) {
            highway.surfacePieces_.push_back(p.get());
        }
    }
    return highway;
}

bool Highway::nearHighwayFootprint(const Vector3& pos) const {
    if (pos.x < building.boundsMin.x - 4.0f || pos.x > building.boundsMax.x + 4.0f ||
        pos.z < building.boundsMin.z - 4.0f || pos.z > building.boundsMax.z + 4.0f) {
        return false;
    }
    if (isOval_ && ringRadiusX_ > 1.0f && ringRadiusZ_ > 1.0f) {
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
        // else: fully overhead — never blocks a ground-level body.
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
    for (const BuildingPiece* piece : deckPieces_) {
        if (piece->health <= 0.0f || piece->state != PieceState::Standing) continue;
        if (!deckSurfaceContains(*piece, pos)) continue;
        const float underside = piece->center.y - piece->half.y;
        if (underside > fromY) ceiling = std::min(ceiling, underside);
    }
    return ceiling;
}
