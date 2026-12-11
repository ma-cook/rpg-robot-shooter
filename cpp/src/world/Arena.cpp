#include "world/Arena.hpp"

#include "world/BuildingFactory.hpp"
#include "math/Geom.hpp"

namespace {
/** Fixed obstacle layout: center (x, z) plus box dimensions (w, h, d).
 *  All heights >= 2.5 so every box blocks movement and sight lines at robot
 *  height. Layout mirrors the JS original exactly. */
struct ObstacleSpec {
    float x, z, w, h, d;
};
constexpr ObstacleSpec kObstacles[] = {
    // Paired cover blocks flanking the center.
    {-18, -12, 8, 3, 4},
    {18, 12, 8, 3, 4},
    {-12, 18, 4, 5, 8},
    {12, -18, 4, 5, 8},
    // Long low walls across each spawn approach.
    {0, -28, 14, 2.5f, 3},
    {0, 28, 14, 2.5f, 3},
    {-30, 0, 3, 6, 14},
    {30, 0, 3, 6, 14},
    // Central pillars.
    {-6, -6, 4, 4, 4},
    {6, 6, 4, 4, 4},
    // Corner bunkers.
    {-24, -30, 6, 3.5f, 6},
    {24, 30, 6, 3.5f, 6},
};

constexpr Color kBoxColors[2] = {ColorHex(0x39435c), ColorHex(0x454f68)};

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

    // --- Obstacle boxes ------------------------------------------------------
    for (const ObstacleSpec& spec : kObstacles) {
        const BoundingBox bounds{
            Vector3{spec.x - spec.w * 0.5f, 0.0f, spec.z - spec.d * 0.5f},
            Vector3{spec.x + spec.w * 0.5f, spec.h, spec.z + spec.d * 0.5f}};
        boxes_.push_back({bounds, kBoxColors[boxes_.size() % 2]});
        obstacles_.push_back(bounds);
    }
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

    // 2. Obstacle boxes: push out along whichever axis penetrates least.
    for (const SolidBox& box : boxes_) {
        geom::pushOutCircleXz(position, radius, box.bounds.min, box.bounds.max);
    }

    // 3. Standing building pieces: same least-penetration push-out, but the
    //    list prunes lazily — a dead piece no longer blocks.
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

    // Obstacle boxes.
    for (const SolidBox& box : boxes_) {
        const Vector3 size = Vector3Subtract(box.bounds.max, box.bounds.min);
        const Vector3 center = Vector3Scale(Vector3Add(box.bounds.min, box.bounds.max), 0.5f);
        DrawCube(center, size.x, size.y, size.z, box.color);
    }
}
