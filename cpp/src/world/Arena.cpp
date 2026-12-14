#include "world/Arena.hpp"

#include "world/BuildingFactory.hpp"
#include "math/Geom.hpp"

namespace {
/** Skip slivers; a robot is ~1.2 wide. */
constexpr float kMinObstacleFootprint = 0.5f;
}  // namespace

Arena::Arena() {
    const float half = kArenaSize * 0.5f;

    // --- Boundary walls ------------------------------------------------------
    // Included in `obstacles` (so rays hit them) but NOT in the AABB push-out
    // list — collide() clamps against the wall inner faces instead, which is
    // cheaper and can never let a body slip through a corner.
    const float wallLen = kArenaSize + kWallThickness * 2.0f;
    const float wallOff = half + kWallThickness * 0.5f;
    obstacles_.push_back(BoundingBox{
        Vector3{-wallLen * 0.5f, 0.0f, -wallOff - kWallThickness * 0.5f},
        Vector3{wallLen * 0.5f, kWallHeight, -wallOff + kWallThickness * 0.5f}});
    obstacles_.push_back(BoundingBox{
        Vector3{-wallLen * 0.5f, 0.0f, wallOff - kWallThickness * 0.5f},
        Vector3{wallLen * 0.5f, kWallHeight, wallOff + kWallThickness * 0.5f}});
    obstacles_.push_back(BoundingBox{
        Vector3{-wallOff - kWallThickness * 0.5f, 0.0f, -wallLen * 0.5f},
        Vector3{-wallOff + kWallThickness * 0.5f, kWallHeight, wallLen * 0.5f}});
    obstacles_.push_back(BoundingBox{
        Vector3{wallOff - kWallThickness * 0.5f, 0.0f, -wallLen * 0.5f},
        Vector3{wallOff + kWallThickness * 0.5f, kWallHeight, wallLen * 0.5f}});
}

void Arena::addBuildingPieces(const std::vector<std::unique_ptr<BuildingPiece>>& pieces) {
    for (const auto& piece : pieces) {
        if (!piece) continue;
        const bool standsOnGround = piece->type == PieceType::Pillar ||
                                    (piece->type == PieceType::Panel && piece->floorIndex == 0);
        if (!standsOnGround) continue;

        // Skip slivers; a robot is ~1.2 wide.
        if (std::min(piece->half.x, piece->half.z) * 2.0f < kMinObstacleFootprint) continue;

        buildingBoxes_.push_back(
            {piece.get(), Vector3{piece->center.x - piece->half.x, 0.0f, piece->center.z - piece->half.z},
             Vector3{piece->center.x + piece->half.x, 0.0f, piece->center.z + piece->half.z}});
    }
}

void Arena::collide(Vector3& position, float radius) const {
    const float half = kArenaSize * 0.5f;

    // 1. Boundary walls: clamp inside the inner faces.
    const float limit = half - kWallThickness * 0.5f - radius;
    position.x = std::max(-limit, std::min(limit, position.x));
    position.z = std::max(-limit, std::min(limit, position.z));

    // 2. Standing building pieces: least-penetration push-out; the list prunes
    //    lazily — a dead piece no longer blocks.
    for (size_t i = buildingBoxes_.size(); i-- > 0;) {
        const PieceBox& entry = buildingBoxes_[i];
        if (entry.piece->health <= 0.0f) {
            buildingBoxes_.erase(buildingBoxes_.begin() + static_cast<long>(i));
            continue;
        }
        geom::pushOutCircleXz(position, radius, entry.min, entry.max);
    }
}

void Arena::draw() const {
    const float half = kArenaSize * 0.5f;

    // Ground + decorative floor grid (slightly above the ground plane to
    // avoid z-fighting).
    DrawPlane(Vector3{0.0f, 0.0f, 0.0f}, Vector2{kArenaSize, kArenaSize}, ColorHex(0x1b2130));
    rlPushMatrix();
    rlTranslatef(0.0f, 0.02f, 0.0f);
    DrawGrid(static_cast<int>(kArenaSize / 2.0f), 2.0f);
    rlPopMatrix();

    // Boundary walls (the +Z/-Z walls are long on x; the +X/-X walls long on z).
    const float wallLen = kArenaSize + kWallThickness * 2.0f;
    const float wallOff = half + kWallThickness * 0.5f;
    const Color wallColor = ColorHex(0x2a3348);
    DrawCube(Vector3{0.0f, kWallHeight * 0.5f, -wallOff}, wallLen, kWallHeight, kWallThickness,
             wallColor);
    DrawCube(Vector3{0.0f, kWallHeight * 0.5f, wallOff}, wallLen, kWallHeight, kWallThickness,
             wallColor);
    DrawCube(Vector3{-wallOff, kWallHeight * 0.5f, 0.0f}, kWallThickness, kWallHeight, wallLen,
             wallColor);
    DrawCube(Vector3{wallOff, kWallHeight * 0.5f, 0.0f}, kWallThickness, kWallHeight, wallLen,
             wallColor);
}
