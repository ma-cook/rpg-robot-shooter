/**
 * BuildingFactory — builds destructible buildings out of INDIVIDUAL pieces.
 *
 * Port of src/world/BuildingFactory.js. createBuilding() constructs one
 * building ~10x the robot's height, assembled from discrete pieces:
 *   - 4 corner pillars per floor        (health 60)
 *   - a 2x2 grid of floor panels/floor  (health 40)
 *   - window panes around the perimeter (health 10, translucent)
 *
 * Every piece registers as an entity in the DamageSystem, so LaserSystem can
 * damage/destroy them individually. Pieces are axis-aligned boxes except the
 * panes, which sit at 0 or 90° yaw.
 *
 * Differences from the JS original: there is no scene graph, so each piece
 * stores its world-space center/size directly (this also frees DebrisSystem
 * from measuring scene boxes), and drawing is immediate-mode via draw().
 * A piece "detaches" when it dies by simply being skipped at draw time.
 */

#pragma once

#include "common.hpp"
#include "core/DamageSystem.hpp"

/** Height of one storey; a building has 10 floors (~10x the robot's height). */
constexpr float kFloorHeight = 3.0f;
/** Total floors: rounds to 10 for the current robot scale. */
constexpr int kBuildingFloors = 10;

/** Piece kinds, in registration order used for the shared debris materials. */
enum class PieceType { Pillar, Panel, Pane, Count };

/** One damageable building piece (pillar, panel or pane). */
struct BuildingPiece : Damageable {
    PieceType type = PieceType::Pillar;
    int floorIndex = 0;

    // World-space box (already includes the building's group position).
    Vector3 center{};
    Vector3 half{};
    float yaw = 0.0f;  // panes: 0 or PI/2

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

    void draw() const;
};

/**
 * Create one building at `position` (world-space x/z of its center, y = 0)
 * and register every piece with the DamageSystem.
 */
Building createBuilding(const Vector3& position, DamageSystem& damageSystem);

/** Colors used for building pieces (also reused for debris of the same kind). */
Color pieceColor(PieceType type);
