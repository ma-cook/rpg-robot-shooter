/**
 * CollapseSystem — structural failure + physics for collapsed building pieces.
 *
 * Trigger: when a building loses more than kCollapseRatio (40%) of one floor's
 * structural metric pieces (Pillar, WallPanel, WindowFrame, WindowGlass),
 * every alive piece above that floor (plus the roof furniture) starts falling.
 * Pillars are single full-height pieces: they count toward every floor's ratio
 * but never fall themselves.
 *
 * Falling pieces integrate gravity + tumble (BuildingPiece fall state, with a
 * small per-piece stagger/drift so the collapse cascades) and settle into the
 * Fallen state on the ground. Fallen rubble stays in the scene until it is
 * damaged again (shot) or a robot steps on it, at which point it crumbles:
 * health hits zero and the existing DamageSystem death listeners (DebrisSystem)
 * spawn the debris burst and remove it from rendering/raycasts.
 *
 * A falling piece damages each robot it lands on once (size-scaled, shield
 * absorbs first via DamageSystem).
 */

#pragma once

#include "common.hpp"
#include "world/BuildingFactory.hpp"

class DamageSystem;
struct Damageable;
class Highway;

class CollapseSystem {
public:
    /** Destroyed-ratio threshold per floor (strictly greater triggers). */
    static constexpr float kCollapseRatio = 0.40f;
    /** Vertical gravity for falling pieces (matches DebrisSystem). */
    static constexpr float kGravity = 22.0f;
    /** Approximate robot height for falling-hit overlap tests. */
    static constexpr float kRobotTopHeight = 3.0f;
    /** Landing damage: 10 + 4 * (half-extent sum), clamped to [10, 70]. */
    static constexpr float kFallDamageScale = 4.0f;
    static constexpr float kFallDamageMin = 10.0f;
    static constexpr float kFallDamageMax = 70.0f;
    /** Ground rest margin under the thinnest half-extent. */
    static constexpr float kRestMargin = 0.05f;
    /** Failsafe: pieces below this height stop simulating. */
    static constexpr float kKillY = -50.0f;

    /** A damageable robot and where it currently stands. */
    struct RobotTarget {
        Damageable* entity = nullptr;
        const Vector3* position = nullptr;
    };

    /**
     * Owns the collapse trigger. Registers a DamageSystem death listener that
     * evaluates the 40% rule whenever a building piece dies.
     */
    CollapseSystem(std::vector<Building>* buildings, DamageSystem& damageSystem);

    /** Optional elevated structure (highway) simulated alongside the buildings. */
    void setHighway(Highway* highway) { highway_ = highway; }

    /** Death-listener hook: evaluate the 40% rule for the floor that lost a piece. */
    void onPieceDeath(Damageable& entity);

    /**
     * Integrate falling pieces, damage robots under falling pieces, and
     * crumble resting rubble that gets stepped on. Call once per frame.
     */
    void update(float dt, const std::vector<RobotTarget>& robots);

private:
    void evaluateFloor(Building& building, int floor);
    void updateStructure(Building& building, float dt, const std::vector<RobotTarget>& robots);
    void damageRobotsUnder(BuildingPiece& piece, const std::vector<RobotTarget>& robots);
    void crumbleIfSteppedOn(BuildingPiece& piece, const std::vector<RobotTarget>& robots);
    [[nodiscard]] float fallDamage(const BuildingPiece& piece) const;
    [[nodiscard]] static bool containsPiece(const Building& building,
                                            const BuildingPiece* piece);

    std::vector<Building>* buildings_ = nullptr;
    Highway* highway_ = nullptr;
    DamageSystem& damageSystem_;
};
