#include "world/BuildingFactory.hpp"

#include "math/Geom.hpp"

#include <algorithm>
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
constexpr float kGlassInset = 0.12f;         // Glass inset from frame
constexpr float kCladdingWidth = 0.3f;       // Cladding strip width
constexpr float kCladdingDepth = 0.08f;      // Cladding depth
constexpr float kRoofEdgeHeight = 1.2f;      // Parapet height
constexpr float kRoofEdgeDepth = 0.6f;       // Parapet depth
constexpr float kLightSize = 0.25f;          // Light fixture size

// Color palette (light grey buildings)
constexpr unsigned int kColFoundation   = 0x7a7a7a;
constexpr unsigned int kColPillar       = 0xa8a8a8;
constexpr unsigned int kColFloor        = 0x909090;
constexpr unsigned int kColWall         = 0xa8a8a8;
constexpr unsigned int kColFrame        = 0x606060;
constexpr unsigned int kColGlass        = 0x4da3ff;
constexpr unsigned int kColCladding     = 0xa0a0a0;
constexpr unsigned int kColRoofEdge     = 0x7a7a7a;
constexpr unsigned int kColRoofFeature  = 0x555555;
constexpr unsigned int kColLight        = 0xffe8a0;  // warm yellow
constexpr unsigned int kColHighwayDeck  = 0x565c64;  // asphalt grey
constexpr unsigned int kColHighwayRamp  = 0x4c525a;  // darker asphalt
constexpr unsigned int kColHighwayRail  = 0x7d848e;  // steel guardrail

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
        case PieceType::HighwayDeck:    return 200.0f;
        case PieceType::HighwayRamp:    return 150.0f;
        case PieceType::HighwayRail:    return 60.0f;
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
}  // namespace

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
    return geom::rayObb(ray.position, ray.direction, center, half, yaw, fallPitch, maxDist,
                        fallRoll);
}

// --- Building -------------------------------------------------------------------

void Building::draw(const LightingSystem* lighting) const {
    for (const auto& piece : pieces) {
        if (piece->health <= 0.0f) continue;  // dead pieces leave a visible gap

        // Damage tint: lerp toward a red glow with missing health, then scorch.
        const float ratio = std::max(0.0f, piece->health / piece->maxHealth);
        Color tint = ColorLerp(piece->baseColor, Color{178, 45, 45, 255}, 0.35f * (1.0f - ratio));
        tint = Color{static_cast<unsigned char>(tint.r * piece->scorch),
                     static_cast<unsigned char>(tint.g * piece->scorch),
                     static_cast<unsigned char>(tint.b * piece->scorch), tint.a};

        const Vector3 size = Vector3Scale(piece->half, 2.0f);
        const bool emissive = piece->type == PieceType::LightFixture;
        if (lighting != nullptr) {
            lighting->drawCube(piece->center, size, tint, piece->yaw, emissive, 3.0f,
                               piece->fallPitch, piece->fallRoll);
        } else {
            DrawCube(piece->center, size.x, size.y, size.z, tint);
        }
    }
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
    const float roofBaseY = kFoundationHeight + static_cast<float>(floors) * kFloorHeight;
    for (auto& piece : pieces) {
        if (!piece || piece->health <= 0.0f) continue;
        if (piece->state != PieceState::Standing) continue;
        const bool above = piece->floorIndex > floor;
        const bool roof = piece->floorIndex < 0 &&
                          piece->type != PieceType::Pillar &&
                          piece->type != PieceType::Foundation &&
                          piece->type != PieceType::FoundationStep &&
                          piece->center.y >= roofBaseY;
        if (!above && !roof) continue;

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

static void addPiece(Building& building, DamageSystem& damageSystem,
                     PieceType type, int floor, const Vector3& center, const Vector3& size,
                     float yaw, const Color& baseColor, uint32_t seed) {
    (void)seed;
    addBuildingPiece(building, damageSystem, type, floor, center, size, yaw, baseColor);
}

// --- createBuilding -------------------------------------------------------------

Building createBuilding(const Vector3& position, DamageSystem& damageSystem, int seed) {
    Building building;
    building.origin = position;

    // Deterministic RNG for this building
    uint32_t buildingSeed = seed ? seed : hash32(static_cast<uint32_t>(position.x * 1000 + position.z * 1000 + 12345));

    // Variable height: 4-12 floors
    const int minFloors = 4;
    const int maxFloors = 12;
    const int floors = randIntFromSeed(buildingSeed, minFloors, maxFloors);
    building.floors = floors;
    building.collapsedFloors.assign(static_cast<size_t>(floors), 0);

    // Per-building random choices
    const bool hasCladding = randBoolFromSeed(buildingSeed ^ 0x1, 0.7f);
    const bool hasRoofFeatures = randBoolFromSeed(buildingSeed ^ 0x2, 0.8f);
    const int doorSide = randIntFromSeed(buildingSeed ^ 0x3, 0, 3);  // 0=+Z, 1=+X, 2=-Z, 3=-X
    const int numLightsPerFloor = randIntFromSeed(buildingSeed ^ 0x4, 1, 2);
    const int roofFeatureCount = randIntFromSeed(buildingSeed ^ 0x5, 2, 5);

    // Foundation slab (extends beyond footprint)
    const float foundSize = kHalfWidth * 2.0f + kFoundationExtra * 2.0f;
    addPiece(building, damageSystem,
             PieceType::Foundation, -1,
             Vector3{position.x, kFoundationHeight * 0.5f, position.z},
             Vector3{foundSize, kFoundationHeight, foundSize},
             0.0f, ColorHex(kColFoundation), buildingSeed ^ 0x100);

    // Foundation step (stairs) at door side
    const float stepOffset = kHalfWidth + kFoundationExtra + kStepDepth * 0.5f;
    Vector3 stepCenter = position;
    Vector3 stepSize = {3.0f, kStepHeight, kStepDepth};
    float stepYaw = 0.0f;
    switch (doorSide) {
        case 0: stepCenter = {position.x, kFoundationHeight + kStepHeight * 0.5f, position.z + stepOffset}; stepYaw = 0.0f; break;
        case 1: stepCenter = {position.x + stepOffset, kFoundationHeight + kStepHeight * 0.5f, position.z}; stepYaw = PI / 2.0f; break;
        case 2: stepCenter = {position.x, kFoundationHeight + kStepHeight * 0.5f, position.z - stepOffset}; stepYaw = 0.0f; break;
        case 3: stepCenter = {position.x - stepOffset, kFoundationHeight + kStepHeight * 0.5f, position.z}; stepYaw = PI / 2.0f; break;
    }
    addPiece(building, damageSystem,
             PieceType::FoundationStep, -1,
             stepCenter, stepSize, stepYaw,
             ColorHex(kColFoundation), buildingSeed ^ 0x101);

    // Four continuous corner pillars (full height from foundation to roof)
    const float pillarX = kHalfWidth - kPillarSize * 0.5f;
    const float pillarHeight = kFoundationHeight + floors * kFloorHeight + kRoofEdgeHeight;
    const float pillarCenterY = kFoundationHeight + pillarHeight * 0.5f;

    for (const float sx : {-pillarX, pillarX}) {
        for (const float sz : {-pillarX, pillarX}) {
            addPiece(building, damageSystem,
                     PieceType::Pillar, -1,
                     Vector3{position.x + sx, pillarCenterY, position.z + sz},
                     Vector3{kPillarSize, pillarHeight, kPillarSize},
                     0.0f, ColorHex(kColPillar), buildingSeed ^ (0x200 + static_cast<int>((sx + pillarX) * 10 + (sz + pillarX))));
        }
    }

    // Window/Door layout constants (same for all floors)
    const float sideLength = kHalfWidth * 2.0f - kPillarSize;  // 11.5
    const float windowWidth = 2.8f;
    const float frameWidth = 0.3f;  // frame border around glass
    const float glassWidth = windowWidth - frameWidth * 2.0f;
    const float wallSegment = (sideLength - 2.0f * windowWidth) / 3.0f;  // ~2.3

    // Per-floor construction
    for (int f = 0; f < floors; f++) {
        const float floorY = kFoundationHeight + f * kFloorHeight;
        const uint32_t floorSeed = buildingSeed ^ (0x1000 + f * 17);

        // Floor panels: 2x2 grid, edges touch exactly (no gaps)
        const float panelHalf = kHalfWidth * 0.5f;
        for (const float cx : {-panelHalf, panelHalf}) {
            for (const float cz : {-panelHalf, panelHalf}) {
                addPiece(building, damageSystem,
                         PieceType::FloorPanel, f,
                         Vector3{position.x + cx, floorY + kFloorHeight + kFloorThickness * 0.5f, position.z + cz},
                         Vector3{panelHalf * 2.0f, kFloorThickness, panelHalf * 2.0f},
                         0.0f, ColorHex(kColFloor), floorSeed ^ (0x10 + static_cast<int>((cx + panelHalf) * 10 + (cz + panelHalf))));
            }
        }

        // Window vertical position
        const float windowBottom = floorY + kFloorHeight * 0.2f;
        const float windowTop = floorY + kFloorHeight * 0.8f;
        const float windowHeight = windowTop - windowBottom;
        const float windowCenterY = (windowBottom + windowTop) * 0.5f;
        const float frameOuterHeight = windowHeight + frameWidth * 2.0f;
        const float frameCenterY = windowCenterY;

        // Door on ground floor at chosen side
        const bool hasDoor = (f == 0);
        const float doorWidth = 1.8f;
        const float doorHeight = kFloorHeight * 0.75f;
        const float doorFrameWidth = 0.25f;

        // Process 4 sides: 0=+Z, 1=+X, 2=-Z, 3=-X
        for (int side = 0; side < 4; side++) {
            const bool isDoorSide = hasDoor && (side == doorSide);
            const float sideYaw = side * PI / 2.0f;
            const float cosY = std::cos(sideYaw);
            const float sinY = std::sin(sideYaw);

            // Wall offset from center
            const float wallOffset = kHalfWidth;

            // Three wall segments per side (left, middle, right of two windows)
            float along = -sideLength * 0.5f;
            for (int seg = 0; seg < 3; seg++) {
                float segWidth = (seg == 1) ? wallSegment : (sideLength - 2.0f * windowWidth) * 0.5f / 2.0f;
                if (seg == 1) segWidth = wallSegment;  // middle wider
                else segWidth = (sideLength - 2.0f * windowWidth) * 0.5f;

                // Wall panel (solid)
                if (segWidth > 0.1f) {
                    float cx = along + segWidth * 0.5f;
                    Vector3 center;
                    if (side == 0) center = {position.x + cx * cosY, floorY + kFloorHeight * 0.5f, position.z + wallOffset};
                    else if (side == 1) center = {position.x + wallOffset, floorY + kFloorHeight * 0.5f, position.z + cx * sinY};
                    else if (side == 2) center = {position.x - cx * cosY, floorY + kFloorHeight * 0.5f, position.z - wallOffset};
                    else center = {position.x - wallOffset, floorY + kFloorHeight * 0.5f, position.z - cx * sinY};

                    addPiece(building, damageSystem,
                             PieceType::WallPanel, f,
                             center,
                             Vector3{segWidth, kFloorHeight, kWallThickness},
                             sideYaw, ColorHex(kColWall), floorSeed ^ (0x100 + side * 10 + seg));
                }
                along += segWidth;

                // Window (skip if this is the door segment on ground floor)
                if (seg < 2 && !(isDoorSide && seg == 0)) {  // two windows per side
                    // Window frame
                    float cx = along + windowWidth * 0.5f;
                    Vector3 fcenter;
                    if (side == 0) fcenter = {position.x + cx * cosY, frameCenterY, position.z + wallOffset + kFrameDepth * 0.5f};
                    else if (side == 1) fcenter = {position.x + wallOffset + kFrameDepth * 0.5f, frameCenterY, position.z + cx * sinY};
                    else if (side == 2) fcenter = {position.x - cx * cosY, frameCenterY, position.z - wallOffset - kFrameDepth * 0.5f};
                    else fcenter = {position.x - wallOffset - kFrameDepth * 0.5f, frameCenterY, position.z - cx * sinY};

                    addPiece(building, damageSystem,
                             PieceType::WindowFrame, f,
                             fcenter,
                             Vector3{windowWidth, frameOuterHeight, kFrameDepth},
                             sideYaw, ColorHex(kColFrame), floorSeed ^ (0x200 + side * 10 + seg));

                    // Window glass (inset)
                    Vector3 gcenter = fcenter;
                    if (side == 0) gcenter.z += kGlassInset;
                    else if (side == 1) gcenter.x += kGlassInset;
                    else if (side == 2) gcenter.z -= kGlassInset;
                    else gcenter.x -= kGlassInset;

                    addPiece(building, damageSystem,
                             PieceType::WindowGlass, f,
                             gcenter,
                             Vector3{glassWidth, windowHeight, kFrameDepth * 0.5f},
                             sideYaw, ColorHex(kColGlass, 89), floorSeed ^ (0x300 + side * 10 + seg));  // alpha ~0.35

                    // Light fixture above window (on frame)
                    if (randBoolFromSeed(floorSeed ^ (side * 7 + seg * 3), 0.5f)) {
                        Vector3 lcenter = fcenter;
                        if (side == 0) lcenter.y += frameOuterHeight * 0.5f + kLightSize;
                        else if (side == 1) lcenter.y += frameOuterHeight * 0.5f + kLightSize;
                        else if (side == 2) lcenter.y += frameOuterHeight * 0.5f + kLightSize;
                        else lcenter.y += frameOuterHeight * 0.5f + kLightSize;

                        addPiece(building, damageSystem,
                                 PieceType::LightFixture, f,
                                 lcenter,
                                 Vector3{kLightSize, kLightSize, kLightSize},
                                 0.0f, ColorHex(kColLight), floorSeed ^ (0x400 + side * 10 + seg));
                    }

                    along += windowWidth;
                } else {
                    // Door on ground floor
                    if (isDoorSide && seg == 0) {
                        const float doorCenterX = along + doorWidth * 0.5f;
                        Vector3 dcenter;
                        if (side == 0) dcenter = {position.x + doorCenterX * cosY, floorY + doorHeight * 0.5f, position.z + wallOffset + kFrameDepth};
                        else if (side == 1) dcenter = {position.x + wallOffset + kFrameDepth, floorY + doorHeight * 0.5f, position.z + doorCenterX * sinY};
                        else if (side == 2) dcenter = {position.x - doorCenterX * cosY, floorY + doorHeight * 0.5f, position.z - wallOffset - kFrameDepth};
                        else dcenter = {position.x - wallOffset - kFrameDepth, floorY + doorHeight * 0.5f, position.z - doorCenterX * sinY};

                        // Door frame
                        addPiece(building, damageSystem,
                                 PieceType::DoorFrame, f,
                                 dcenter,
                                 Vector3{doorWidth + doorFrameWidth * 2.0f, doorHeight + doorFrameWidth, kFrameDepth * 1.5f},
                                 sideYaw, ColorHex(kColFrame), floorSeed ^ (0x500 + side));

                        // Door panel
                        Vector3 doorCenter = dcenter;
                        if (side == 0) doorCenter.z += kFrameDepth * 0.75f;
                        else if (side == 1) doorCenter.x += kFrameDepth * 0.75f;
                        else if (side == 2) doorCenter.z -= kFrameDepth * 0.75f;
                        else doorCenter.x -= kFrameDepth * 0.75f;

                        addPiece(building, damageSystem,
                                 PieceType::Door, f,
                                 doorCenter,
                                 Vector3{doorWidth, doorHeight, kFrameDepth},
                                 sideYaw, ColorHex(kColWall), floorSeed ^ (0x600 + side));

                        along += doorWidth;
                    }
                }
            }
        }

        // Cladding strips (vertical facade details)
        if (hasCladding && f % 2 == 0) {
            for (int side = 0; side < 4; side++) {
                const float sideYaw = side * PI / 2.0f;
                const float wallOffset = kHalfWidth + kCladdingDepth * 0.5f;
                const float claddingHeight = kFloorHeight * 0.9f;
                const float claddingCenterY = floorY + claddingHeight * 0.5f;

                Vector3 ccenter;
                if (side == 0) ccenter = {position.x, claddingCenterY, position.z + wallOffset};
                else if (side == 1) ccenter = {position.x + wallOffset, claddingCenterY, position.z};
                else if (side == 2) ccenter = {position.x, claddingCenterY, position.z - wallOffset};
                else ccenter = {position.x - wallOffset, claddingCenterY, position.z};

                addPiece(building, damageSystem,
                         PieceType::Cladding, f,
                         ccenter,
                         Vector3{sideLength - 0.2f, claddingHeight, kCladdingDepth},
                         sideYaw, ColorHex(kColCladding), floorSeed ^ (0x700 + side));
            }
        }
    }

    // Roof edge (parapet) around the top
    const float roofY = kFoundationHeight + floors * kFloorHeight;
    const float parapetY = roofY + kRoofEdgeHeight * 0.5f;
    const float parapetOffset = kHalfWidth + kRoofEdgeDepth * 0.5f;

    // Four parapet walls
    for (int side = 0; side < 4; side++) {
        const float sideYaw = side * PI / 2.0f;
        Vector3 pcenter;
        if (side == 0) pcenter = {position.x, parapetY, position.z + parapetOffset};
        else if (side == 1) pcenter = {position.x + parapetOffset, parapetY, position.z};
        else if (side == 2) pcenter = {position.x, parapetY, position.z - parapetOffset};
        else pcenter = {position.x - parapetOffset, parapetY, position.z};

        addPiece(building, damageSystem,
                 PieceType::RoofEdge, -1,
                 pcenter,
                 Vector3{sideLength + kRoofEdgeDepth * 2.0f, kRoofEdgeHeight, kRoofEdgeDepth},
                 sideYaw, ColorHex(kColRoofEdge), buildingSeed ^ (0x800 + side));
    }

    // Roof features (HVAC, vents, antennae)
    for (int i = 0; i < roofFeatureCount; i++) {
        const float rx = randFromSeed(buildingSeed ^ (0x900 + i * 13), -kHalfWidth * 0.6f, kHalfWidth * 0.6f);
        const float rz = randFromSeed(buildingSeed ^ (0xA00 + i * 17), -kHalfWidth * 0.6f, kHalfWidth * 0.6f);
        const float featHeight = randFromSeed(buildingSeed ^ (0xB00 + i * 19), 1.0f, 2.5f);
        const float featW = randFromSeed(buildingSeed ^ (0xC00 + i * 23), 1.5f, 2.5f);
        const float featD = randFromSeed(buildingSeed ^ (0xD00 + i * 29), 1.5f, 2.5f);

        addPiece(building, damageSystem,
                 PieceType::RoofFeature, -1,
                 Vector3{position.x + rx, roofY + featHeight * 0.5f, position.z + rz},
                 Vector3{featW, featHeight, featD},
                 randFromSeed(buildingSeed ^ (0xE00 + i * 31), 0.0f, PI * 2.0f),
                 ColorHex(kColRoofFeature), buildingSeed ^ (0xF00 + i));

        // Light on roof feature
        if (randBoolFromSeed(buildingSeed ^ (0x1000 + i), 0.3f)) {
            addPiece(building, damageSystem,
                     PieceType::LightFixture, -1,
                     Vector3{position.x + rx, roofY + featHeight + kLightSize, position.z + rz},
                     Vector3{kLightSize, kLightSize, kLightSize},
                     0.0f, ColorHex(kColLight), buildingSeed ^ (0x1100 + i));
        }
    }

    // Additional light fixtures along walls (per floor)
    for (int f = 0; f < floors; f++) {
        for (int l = 0; l < numLightsPerFloor; l++) {
            int side = randIntFromSeed(buildingSeed ^ (0x2000 + f * 7 + l * 3), 0, 3);
            const float sideYaw = side * PI / 2.0f;
            const float wallOffset = kHalfWidth + 0.3f;
            const float ly = kFoundationHeight + f * kFloorHeight + randFromSeed(buildingSeed ^ (0x3000 + f * 11 + l * 5), kFloorHeight * 0.2f, kFloorHeight * 0.8f);
            const float lx = randFromSeed(buildingSeed ^ (0x4000 + f * 13 + l * 7), -kHalfWidth * 0.7f, kHalfWidth * 0.7f);

            Vector3 lcenter;
            if (side == 0) lcenter = {position.x + lx, ly, position.z + wallOffset};
            else if (side == 1) lcenter = {position.x + wallOffset, ly, position.z + lx};
            else if (side == 2) lcenter = {position.x + lx, ly, position.z - wallOffset};
            else lcenter = {position.x - wallOffset, ly, position.z + lx};

            addPiece(building, damageSystem,
                     PieceType::LightFixture, f,
                     lcenter,
                     Vector3{kLightSize, kLightSize, kLightSize},
                     0.0f, ColorHex(kColLight), buildingSeed ^ (0x5000 + f * 17 + l * 11));
        }
    }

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
        case PieceType::HighwayDeck:    return ColorHex(kColHighwayDeck);
        case PieceType::HighwayRamp:    return ColorHex(kColHighwayRamp);
        case PieceType::HighwayRail:    return ColorHex(kColHighwayRail);
        default:                        return ColorHex(0x565f6e);
    }
}