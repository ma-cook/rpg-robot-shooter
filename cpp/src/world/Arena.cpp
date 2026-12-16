#include "world/Arena.hpp"

#include "world/BuildingFactory.hpp"
#include "world/LightingSystem.hpp"
#include "math/Geom.hpp"

#include <algorithm>
#include <random>

namespace {
constexpr float kMinObstacleFootprint = 0.5f;

// Colors
constexpr unsigned int kColRoad      = 0x2a2a2a;  // dark grey
constexpr unsigned int kColWall      = 0x1a1a2e;  // very dark blue-grey
constexpr unsigned int kColGrass     = 0x2d5a2d;  // muted green

// Deterministic hash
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
}  // namespace

Arena::Arena() {
    generateRoadNetwork();
    generateGrassPatches();

    const float half = kArenaSize * 0.5f;

    // --- Boundary walls ------------------------------------------------------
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

Arena::~Arena() = default;

void Arena::init(LightingSystem* /*lighting*/) {
    // Fog is handled by the lighting shader
    // Could register ground/road materials here if needed
}

void Arena::generateRoadNetwork() {
    // City layout: 5 rows (z = -100, -60, -20, +20, +60), each with 2 buildings
    // Road spacing: 40 units between rows, 8 units between building pairs
    // Roads form a grid pattern

    constexpr int kRowCount = 5;
    const float rowZ[kRowCount] = {-100.0f, -60.0f, -20.0f, 20.0f, 60.0f};
    const float pairGap = 8.0f;  // distance between the two buildings in a row
    const float buildingWidth = 12.0f + 2.0f;  // 12 building + foundation extra
    const float rowStartX = -(pairGap + buildingWidth * 2.0f) * 0.5f;  // center the pair

    // Horizontal roads (between rows and at edges)
    const float roadWidth = 8.0f;
    const float arenaHalf = kArenaSize * 0.5f;

    // Main horizontal roads at row centers and edges
    float roadY = 0.02f;  // slightly above ground to avoid z-fighting

    // Road at each row center (between the building pairs)
    for (int r = 0; r < kRowCount; r++) {
        RoadSegment road;
        road.center = {0.0f, roadY, rowZ[r]};
        road.half = {arenaHalf, 0.01f, roadWidth * 0.5f};
        road.yaw = 0.0f;
        roads_.push_back(road);
    }

    // Horizontal roads at top/bottom of arena
    RoadSegment topRoad;
    topRoad.center = {0.0f, roadY, arenaHalf - roadWidth * 0.5f};
    topRoad.half = {arenaHalf, 0.01f, roadWidth * 0.5f};
    topRoad.yaw = 0.0f;
    roads_.push_back(topRoad);

    RoadSegment bottomRoad;
    bottomRoad.center = {0.0f, roadY, -arenaHalf + roadWidth * 0.5f};
    bottomRoad.half = {arenaHalf, 0.01f, roadWidth * 0.5f};
    bottomRoad.yaw = 0.0f;
    roads_.push_back(bottomRoad);

    // Vertical roads (between building pairs and at sides)
    // Between the two buildings in each row
    for (int r = 0; r < kRowCount; r++) {
        RoadSegment vroad;
        vroad.center = {0.0f, roadY, rowZ[r]};
        vroad.half = {roadWidth * 0.5f, 0.01f, roadWidth * 0.5f + 2.0f};  // cross intersection
        vroad.yaw = 0.0f;
        roads_.push_back(vroad);
    }

    // Vertical roads connecting rows (along building edges)
    const float buildingEdgeX[2] = {rowStartX - pairGap * 0.5f, rowStartX + pairGap * 0.5f + buildingWidth};
    for (int b = 0; b < 2; b++) {
        RoadSegment vroad;
        vroad.center = {buildingEdgeX[b], roadY, 0.0f};
        vroad.half = {roadWidth * 0.5f, 0.01f, arenaHalf};
        vroad.yaw = 0.0f;
        roads_.push_back(vroad);
    }

    // Perimeter roads
    RoadSegment leftRoad;
    leftRoad.center = {-arenaHalf + roadWidth * 0.5f, roadY, 0.0f};
    leftRoad.half = {roadWidth * 0.5f, 0.01f, arenaHalf};
    leftRoad.yaw = 0.0f;
    roads_.push_back(leftRoad);

    RoadSegment rightRoad;
    rightRoad.center = {arenaHalf - roadWidth * 0.5f, roadY, 0.0f};
    rightRoad.half = {roadWidth * 0.5f, 0.01f, arenaHalf};
    rightRoad.yaw = 0.0f;
    roads_.push_back(rightRoad);
}

void Arena::generateGrassPatches() {
    // Generate grass patches in areas not covered by roads or buildings
    // Use a grid-based approach with noise for organic shapes

    const float cellSize = 20.0f;
    const int gridSize = static_cast<int>(kArenaSize / cellSize);
    const float arenaHalf = kArenaSize * 0.5f;
    const float roadWidth = 8.0f;

    // Building positions (same as in main.cpp)
    constexpr int kRowCount = 5;
    const float rowZ[kRowCount] = {-100.0f, -60.0f, -20.0f, 20.0f, 60.0f};
    const float pairGap = 8.0f;
    const float buildingWidth = 14.0f;  // 12 + foundation
    const float rowStartX = -(pairGap + buildingWidth * 2.0f) * 0.5f;
    const float buildingX[2] = {rowStartX, rowStartX + pairGap + buildingWidth};

    std::vector<Vector3> buildingCenters;
    for (int r = 0; r < kRowCount; r++) {
        for (int b = 0; b < 2; b++) {
            buildingCenters.push_back({buildingX[b], 0.0f, rowZ[r]});
        }
    }
    // Column across the raised highway (east side).
    buildingCenters.push_back({89.0f, 0.0f, -20.0f});
    buildingCenters.push_back({89.0f, 0.0f, 20.0f});

    // Check each grid cell
    for (int gx = 0; gx < gridSize; gx++) {
        for (int gz = 0; gz < gridSize; gz++) {
            float cx = -arenaHalf + (gx + 0.5f) * cellSize;
            float cz = -arenaHalf + (gz + 0.5f) * cellSize;

            // Check if in road
            bool inRoad = false;
            for (const auto& road : roads_) {
                if (cx > road.center.x - road.half.x - roadWidth * 0.5f &&
                    cx < road.center.x + road.half.x + roadWidth * 0.5f &&
                    cz > road.center.z - road.half.z - roadWidth * 0.5f &&
                    cz < road.center.z + road.half.z + roadWidth * 0.5f) {
                    inRoad = true;
                    break;
                }
            }
            if (inRoad) continue;

            // Check if in building footprint
            bool inBuilding = false;
            for (const auto& bc : buildingCenters) {
                if (std::abs(cx - bc.x) < buildingWidth * 0.6f &&
                    std::abs(cz - bc.z) < buildingWidth * 0.6f) {
                    inBuilding = true;
                    break;
                }
            }
            if (inBuilding) continue;

            // Add grass patch with some randomness
            uint32_t seed = hash32(static_cast<uint32_t>((cx + arenaHalf) * 1000 + (cz + arenaHalf)));
            if (randFromSeed(seed, 0.0f, 1.0f) < 0.7f) {  // 70% chance
                GrassPatch patch;
                patch.center = {cx + randFromSeed(seed ^ 0x1, -4.0f, 4.0f), 0.01f,
                                cz + randFromSeed(seed ^ 0x2, -4.0f, 4.0f)};
                float size = randFromSeed(seed ^ 0x3, 8.0f, 18.0f);
                patch.half = {size * 0.5f, 0.01f, size * 0.5f};
                grassPatches_.push_back(patch);
            }
        }
    }
}

void Arena::addBuildingPieces(const std::vector<std::unique_ptr<BuildingPiece>>& pieces) {
    for (const auto& piece : pieces) {
        if (!piece) continue;
        const bool standsOnGround = piece->type == PieceType::Foundation ||
                                    piece->type == PieceType::FoundationStep ||
                                    piece->type == PieceType::Pillar ||
                                    (piece->type == PieceType::FloorPanel && piece->floorIndex == 0);
        // Highway ramps register nav-only: AI pathing avoids them, while the
        // player climbs their slope via the ground-height system.
        const bool isRamp = piece->type == PieceType::HighwayRamp;
        if (!standsOnGround && !isRamp) continue;

        if (std::min(piece->half.x, piece->half.z) * 2.0f < kMinObstacleFootprint) continue;

        buildingBoxes_.push_back(
            {piece.get(),
             Vector3{piece->center.x - piece->half.x, 0.0f, piece->center.z - piece->half.z},
             Vector3{piece->center.x + piece->half.x, 0.0f, piece->center.z + piece->half.z},
             piece->center.y + piece->half.y, isRamp});
    }
}

BuildingPiece* Arena::collide(Vector3& position, float radius) const {
    const float half = kArenaSize * 0.5f;

    // 1. Boundary walls: clamp inside the inner faces.
    const float limit = half - kWallThickness * 0.5f - radius;
    position.x = std::max(-limit, std::min(limit, position.x));
    position.z = std::max(-limit, std::min(limit, position.z));

    // 2. Standing building pieces: least-penetration push-out; the list prunes
    //    lazily - a dead piece no longer blocks. The last piece that actually
    //    pushed the body out is reported so callers can ram-damage it. Pieces
    //    entirely below the body's feet are stepped over (e.g. pillars under
    //    the highway deck) and nav-only ramps never push (the player climbs
    //    their slope).
    BuildingPiece* contacted = nullptr;
    for (size_t i = buildingBoxes_.size(); i-- > 0;) {
        const PieceBox& entry = buildingBoxes_[i];
        if (entry.piece->health <= 0.0f) {
            buildingBoxes_.erase(buildingBoxes_.begin() + static_cast<long>(i));
            continue;
        }
        if (entry.navOnly) continue;
        if (entry.top <= position.y + 0.1f) continue;
        if (geom::pushOutCircleXz(position, radius, entry.min, entry.max)) {
            contacted = entry.piece;
        }
    }
    return contacted;
}

bool Arena::isBlockedXZ(const Vector3& position, float radius) const {
    const float half = kArenaSize * 0.5f;
    const float limit = half - kWallThickness * 0.5f - radius;
    if (position.x < -limit || position.x > limit || position.z < -limit ||
        position.z > limit) {
        return true;
    }

    for (const PieceBox& entry : buildingBoxes_) {
        if (entry.piece->health <= 0.0f) continue;
        if (position.x > entry.min.x - radius && position.x < entry.max.x + radius &&
            position.z > entry.min.z - radius && position.z < entry.max.z + radius) {
            return true;
        }
    }
    return false;
}

bool Arena::isBlockedXZAt(const Vector3& position, float radius, float levelY) const {
    const float half = kArenaSize * 0.5f;
    const float limit = half - kWallThickness * 0.5f - radius;
    if (position.x < -limit || position.x > limit || position.z < -limit ||
        position.z > limit) {
        return true;
    }

    for (const PieceBox& entry : buildingBoxes_) {
        if (entry.piece->health <= 0.0f) continue;
        if (entry.navOnly) continue;  // ramps are the walkable surface there
        if (entry.top <= levelY + 0.1f) continue;  // piece is below this level
        if (position.x > entry.min.x - radius && position.x < entry.max.x + radius &&
            position.z > entry.min.z - radius && position.z < entry.max.z + radius) {
            return true;
        }
    }
    return false;
}

void Arena::draw(const LightingSystem* lighting) const {
    const float half = kArenaSize * 0.5f;

    const auto box = [&](const Vector3& center, const Vector3& size, Color color) {
        if (lighting != nullptr) {
            lighting->drawCube(center, size, color);
        } else {
            DrawCube(center, size.x, size.y, size.z, color);
        }
    };

    // Ground base is a thin box so it goes through the lit-cube path.
    box(Vector3{0.0f, -0.01f, 0.0f},
        Vector3{kArenaSize, 0.02f, kArenaSize}, ColorHex(0x08080a));

    const Color roadColor = ColorHex(kColRoad);
    for (const auto& road : roads_) {
        box(road.center, Vector3{road.half.x * 2.0f, 0.02f, road.half.z * 2.0f},
            roadColor);
    }

    const Color grassColor = ColorHex(kColGrass);
    for (const auto& patch : grassPatches_) {
        box(patch.center, Vector3{patch.half.x * 2.0f, 0.02f, patch.half.z * 2.0f},
            grassColor);
    }

    // Boundary walls
    const float wallLen = kArenaSize + kWallThickness * 2.0f;
    const float wallOff = half + kWallThickness * 0.5f;
    const Color wallColor = ColorHex(kColWall);

    box(Vector3{0.0f, kWallHeight * 0.5f, -wallOff},
        Vector3{wallLen, kWallHeight, kWallThickness}, wallColor);
    box(Vector3{0.0f, kWallHeight * 0.5f, wallOff},
        Vector3{wallLen, kWallHeight, kWallThickness}, wallColor);
    box(Vector3{-wallOff, kWallHeight * 0.5f, 0.0f},
        Vector3{kWallThickness, kWallHeight, wallLen}, wallColor);
    box(Vector3{wallOff, kWallHeight * 0.5f, 0.0f},
        Vector3{kWallThickness, kWallHeight, wallLen}, wallColor);
}