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

    void takeDamage(float amount, const Vector3& hitPoint) override;
    float rayHit(const Ray& ray, float maxDist, RobotPart* partOut) const override;
};

/** One destructible building: origin + its pieces. */
struct Building {
    Vector3 origin{};
    int floors = 0;
    std::vector<std::unique_ptr<BuildingPiece>> pieces;

    void draw(const LightingSystem* lighting = nullptr) const;
};

/**
 * Create one building at `position` (world-space x/z of its center, y = 0)
 * and register every piece with the DamageSystem.
 * @param lighting Optional LightingSystem to register point lights (fixtures).
 */
Building createBuilding(const Vector3& position, DamageSystem& damageSystem,
                        LightingSystem* lighting = nullptr, int seed = 0);

/** Colors used for building pieces (also reused for debris of the same kind). */
Color pieceColor(PieceType type);