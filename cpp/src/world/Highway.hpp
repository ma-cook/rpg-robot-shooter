/**
 * Highway — the raised north-south freeway spanning the arena: deck, tilted
 * end ramps, edge rails and support pillars.
 *
 * The structure is built as a Building so every piece is a registered
 * Damageable for free (laser raycasts, ram damage, debris-on-death) and the
 * existing CollapseSystem tears it down: the highway Building uses floors = 1,
 * putting deck/ramps/rails above the collapse roof line, so destroying >40%
 * of the pillars (PieceType::Pillar feeds the ratio) drops the whole elevated
 * structure onto whatever is underneath.
 *
 * It also provides the elevation queries the player's ground-height movement
 * needs: groundHeight() resolves walkable surfaces (deck tops, rail tops and
 * the linear ramp slopes — ramps behave as solid wedges so their sides wall
 * the player off, while the deck itself is overhead and never blocks) and
 * ceilingAbove() finds the deck underside for jumpjet bonks. Only Standing
 * pieces count, so fallen rubble stops providing ground and a collapse
 * carries anyone standing on the deck down with it.
 */

#pragma once

#include "common.hpp"
#include "world/BuildingFactory.hpp"

class DamageSystem;

class Highway {
public:
    /** All highway pieces (registered Damageables; collapse-integrated). */
    Building building;

    /** Analytic ramp slope used by the ground-height query. */
    struct RampSlope {
        float xMin = 0.0f;
        float xMax = 0.0f;
        float zLow = 0.0f;   // ground-level end
        float zHigh = 0.0f;  // deck-level end
        float topHeight = 0.0f;
    };

    Highway() = default;
    Highway(Highway&&) = default;
    Highway& operator=(Highway&&) = default;
    Highway(const Highway&) = delete;
    Highway& operator=(const Highway&) = delete;

    /**
     * Walkable-surface query for a body whose feet are at `bodyY`.
     * @returns the highest Standing surface top at (x, z) that is at or below
     *          bodyY + stepUp (0.0f when only bare ground qualifies). When
     *          `blockedOut` is non-null it is set to true when a solid surface
     *          walls the position off instead (top above the step limit with
     *          its underside at/below it — ramps are solid from the ground up,
     *          rails sit on the deck; the deck itself is overhead and never
     *          blocks a ground-level body).
     */
    [[nodiscard]] float groundHeight(const Vector3& pos, float bodyY, float stepUp,
                                     bool* blockedOut = nullptr) const;

    /** Lowest Standing deck underside above fromY at (x,z) (1e30f when clear). */
    [[nodiscard]] float ceilingAbove(const Vector3& pos, float fromY) const;

private:
    std::vector<RampSlope> ramps_;

    friend Highway createHighway(const Vector3& center, float halfLength,
                                 DamageSystem& damageSystem);
};

/**
 * Build the raised highway: deck along z = -halfLength + rampRun ..
 * +halfLength - rampRun at deck-top height, tilted end ramps down to the
 * ground, edge rails and support pillars every kPillarSpacing. `center` is
 * the deck centerline (x matters; z is the span midpoint).
 */
Highway createHighway(const Vector3& center, float halfLength, DamageSystem& damageSystem);
