#include "world/BuildingFactory.hpp"

#include "math/Geom.hpp"

// --- Building dimensions (mirroring the JS original) -------------------------
namespace {
/** Half-extent of the square footprint (12 x 12 units). */
constexpr float kHalfW = 6.0f;

/** Piece full sizes. */
constexpr Vector3 kPillarSize{0.6f, kFloorHeight, 0.6f};
constexpr Vector3 kPanelSize{kHalfW, 0.3f, kHalfW};
constexpr Vector3 kPaneSize{1.8f, 2.0f, 0.15f};

/** Window panes per side of the footprint. */
constexpr int kPanesPerSide = 3;
/** Gap between adjacent panes on a side. */
constexpr float kPaneGap = 0.2f;

/** Health per piece type (DamageSystem entity health). */
float healthByType(PieceType type) {
    switch (type) {
        case PieceType::Pillar: return 60.0f;
        case PieceType::Panel: return 40.0f;
        case PieceType::Pane: return 10.0f;
        default: return 10.0f;
    }
}

/** Alpha for translucent window panes (JS opacity 0.65). */
constexpr unsigned char kPaneAlpha = static_cast<unsigned char>(0.65f * 255.0f);

/** Vertical placement: floor `i` spans y = [i * FLOOR_HEIGHT, (i+1) * FLOOR_HEIGHT]. */
float floorBaseY(int i) { return static_cast<float>(i) * kFloorHeight; }
}  // namespace

// --- Piece colors -------------------------------------------------------------

Color pieceColor(PieceType type) {
    switch (type) {
        case PieceType::Pillar: return ColorHex(0x4b5670);
        case PieceType::Panel: return ColorHex(0x39435c);
        case PieceType::Pane: return ColorHex(0x6fa8dc, kPaneAlpha);
        default: return ColorHex(0x565f6e);
    }
}

// --- BuildingPiece --------------------------------------------------------------

void BuildingPiece::takeDamage(float /*amount*/, const Vector3& /*hitPoint*/) {
    if (health <= 0.0f) return;
    // Visual feedback: a red glow proportional to missing health, plus
    // progressive scorching (darkens a little on every hit).
    scorch *= 0.985f;
}

float BuildingPiece::rayHit(const Ray& ray, float maxDist, RobotPart* /*partOut*/) const {
    if (health <= 0.0f) return -1.0f;
    return geom::rayObb(ray.position, ray.direction, center, half, yaw, 0.0f, maxDist);
}

// --- Building -------------------------------------------------------------------

void Building::draw() const {
    for (const auto& piece : pieces) {
        if (piece->health <= 0.0f) continue;  // dead pieces leave a visible gap

        // Damage tint: lerp toward a red glow with missing health, then scorch.
        const float ratio = std::max(0.0f, piece->health / piece->maxHealth);
        Color tint = ColorLerp(piece->baseColor, Color{178, 45, 45, 255}, 0.35f * (1.0f - ratio));
        tint = Color{static_cast<unsigned char>(tint.r * piece->scorch),
                     static_cast<unsigned char>(tint.g * piece->scorch),
                     static_cast<unsigned char>(tint.b * piece->scorch), tint.a};

        // Panes sit at 0 or 90° yaw — swap the footprint for the rotated case.
        const float w = (piece->yaw == 0.0f) ? piece->half.x * 2.0f : piece->half.z * 2.0f;
        const float d = (piece->yaw == 0.0f) ? piece->half.z * 2.0f : piece->half.x * 2.0f;
        DrawCube(piece->center, w, piece->half.y * 2.0f, d, tint);
    }
}

// --- createBuilding ---------------------------------------------------------------

Building createBuilding(const Vector3& position, DamageSystem& damageSystem) {
    Building building;
    building.origin = position;
    building.floors = kBuildingFloors;

    auto addPiece = [&](PieceType type, int floor, const Vector3& center, const Vector3& size,
                        float yaw) {
        auto piece = std::make_unique<BuildingPiece>();
        piece->type = type;
        piece->floorIndex = floor;
        piece->center = center;
        piece->half = Vector3{size.x * 0.5f, size.y * 0.5f, size.z * 0.5f};
        piece->yaw = yaw;
        piece->health = healthByType(type);
        piece->maxHealth = piece->health;
        piece->baseColor = pieceColor(type);
        damageSystem.registerEntity(*piece);
        building.pieces.push_back(std::move(piece));
    };

    for (int i = 0; i < kBuildingFloors; i++) {
        const float floorY = floorBaseY(i);

        // 4 corner pillars.
        const float px = kHalfW - kPillarSize.x * 0.5f;
        for (const float sx : {-px, px}) {
            for (const float sz : {-px, px}) {
                addPiece(PieceType::Pillar, i,
                         Vector3{position.x + sx, floorY + kPillarSize.y * 0.5f, position.z + sz},
                         kPillarSize, 0.0f);
            }
        }

        // Floor panels: a 2x2 grid closing off the top of this floor.
        const float quarter = kPanelSize.x * 0.5f;
        for (const float cx : {-quarter, quarter}) {
            for (const float cz : {-quarter, quarter}) {
                addPiece(PieceType::Panel, i,
                         Vector3{position.x + cx, floorY + kFloorHeight + kPanelSize.y * 0.5f,
                                 position.z + cz},
                         kPanelSize, 0.0f);
            }
        }

        // Window panes around the perimeter, centered between the pillars.
        const float paneOffset = kHalfW - kPaneSize.z * 0.5f;
        for (int p = 0; p < kPanesPerSide; p++) {
            const float along = -kHalfW + kPillarSize.x * 0.5f +
                                (kPaneSize.x + kPaneGap) * (p + 0.5f) - kPaneGap * 0.5f;
            // +Z face (outward normal +Z) and -Z face.
            addPiece(PieceType::Pane, i,
                     Vector3{position.x + along, floorY + kFloorHeight * 0.5f, position.z + paneOffset},
                     kPaneSize, 0.0f);
            addPiece(PieceType::Pane, i,
                     Vector3{position.x + along, floorY + kFloorHeight * 0.5f, position.z - paneOffset},
                     kPaneSize, 0.0f);
            // +X face and -X face (rotated 90°).
            addPiece(PieceType::Pane, i,
                     Vector3{position.x + paneOffset, floorY + kFloorHeight * 0.5f, position.z + along},
                     kPaneSize, PI / 2.0f);
            addPiece(PieceType::Pane, i,
                     Vector3{position.x - paneOffset, floorY + kFloorHeight * 0.5f, position.z + along},
                     kPaneSize, PI / 2.0f);
        }
    }

    return building;
}
