/**
 * BuildingFactory — builds detailed destructible buildings for the city arena.
 * 
 * Each building is assembled from discrete pieces with tight geometry (no gaps):
 *   - Foundation: ground-level base slab extending slightly beyond footprint
 *   - FoundationStep: stairs/ramps up to door level
 *   - Pillars: continuous corner columns (single piece per corner, full height)
 *   - FloorPanels: 2x2 grid per floor, edges touch exactly
 *   - WallPanels: solid wall sections between window frames
 *   - WindowFrames: frames around window openings (cladding)
 *   - WindowGlass: glass panes inset within frames
 *   - DoorFrames/Doors: entryways on ground floor
 *   - Cladding: vertical facade strips
 *   - RoofEdge: parapet/cornice
 *   - RoofFeatures: HVAC units, vents, antennae
 *   - LightFixtures: wall-mounted emissive lights
 * 
 * Variable heights (4-12 floors), procedural details per building.
 * All pieces register with DamageSystem for individual destruction.
 */

#pragma once

#include "common.hpp"
#include "core/DamageSystem.hpp"
#include "world/LightingSystem.hpp"

class LightingSystem;

/** Height of one storey. */
constexpr float kFloorHeight = 3.0f;

/** Collapse physics tuning for falling pieces (driven by CollapseSystem). */
constexpr float kCollapseDrift = 1.5f;     // max horizontal drift speed (u/s)
constexpr float kCollapseSpinRate = 1.2f;  // max tumble rate (rad/s)
constexpr float kCollapseStagger = 0.35f;  // max per-piece start delay (s)

/** Piece lifecycle: standing -> falling (collapse) -> fallen (resting rubble). */
enum class PieceState {
    Standing = 0,
    Falling,
    Fallen,
};

/** Piece kinds — order matters for debris material mapping. */
enum class PieceType {
    // Structural
    Foundation = 0,
    FoundationStep,
    Pillar,
    FloorPanel,
    WallPanel,
    WindowFrame,
    WindowGlass,
    DoorFrame,
    Door,
    Cladding,
    RoofEdge,
    RoofFeature,
    LightFixture,
    // Raised highway
    HighwayDeck,
    HighwayRamp,
    HighwayRail,
    Count
};

/** One damageable building piece. */
struct BuildingPiece : Damageable {
    PieceType type = PieceType::Pillar;
    int floorIndex = -1;  // -1 for foundation/roof pieces

    // World-space box (already includes the building's group position).
    Vector3 center{};
    Vector3 half{};
    float yaw = 0.0f;

    /** Base color before damage tinting. */
    Color baseColor{};
    /** Running scorch multiplier (darkens a little on every hit). */
    float scorch = 1.0f;

    /** Collapse lifecycle (CollapseSystem drives Falling/Fallen). */
    PieceState state = PieceState::Standing;
    /** Fall physics: linear velocity + pitch/roll tumble rates. */
    Vector3 velocity{};
    Vector3 spin{};
    float fallPitch = 0.0f;
    float fallRoll = 0.0f;
    /** Staggered start so a collapse cascades instead of moving as one block. */
    float fallDelay = 0.0f;
    /** A falling piece damages a robot at most once. */
    bool hasHitRobot = false;

    void takeDamage(float amount, const Vector3& hitPoint) override;
    float rayHit(const Ray& ray, float maxDist, RobotPart* partOut) const override;
};

/** One destructible building: origin + its pieces. */
struct Building {
    Vector3 origin{};
    int floors = 0;
    std::vector<std::unique_ptr<BuildingPiece>> pieces;
    /** Per-floor flags: floor f already triggered a collapse of everything above. */
    std::vector<char> collapsedFloors;

    void draw(const LightingSystem* lighting = nullptr) const;

    /**
     * Destroyed/total ratio of the floor's structural metric pieces (Pillar,
     * WallPanel, WindowFrame, WindowGlass). Pillars are single full-height
     * pieces, so they count toward every floor's ratio.
     */
    [[nodiscard]] float structuralRatio(int floor) const;

    /** Mark every alive standing piece above `floor` (plus the roof) as Falling. */
    void triggerCollapse(int floor);
};

/**
 * Create one building at `position` (world-space x/z of its center, y = 0)
 * and register every piece with the DamageSystem. Wall fixtures are emissive
 * geometry; street lamps provide the point-light illumination.
 */
Building createBuilding(const Vector3& position, DamageSystem& damageSystem,
                        int seed = 0);

/**
 * Add one piece to `building` and register it with the DamageSystem.
 * @returns the raw piece pointer (owned by the building) so callers can tweak
 *          piece state afterwards (e.g. the highway's ramp pitch).
 */
BuildingPiece* addBuildingPiece(Building& building, DamageSystem& damageSystem,
                                PieceType type, int floor, const Vector3& center,
                                const Vector3& size, float yaw, const Color& baseColor);

/** Colors used for building pieces (also reused for debris of the same kind). */
Color pieceColor(PieceType type);