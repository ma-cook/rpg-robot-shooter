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

#include <unordered_map>

#include "common.hpp"
#include "robot/RobotFactory.hpp"
#include "world/BuildingFactory.hpp"

class Arena;
class DamageSystem;
struct Damageable;
class Highway;

class CollapseSystem {
public:
    /** Destroyed-ratio threshold per floor (strictly greater triggers). */
    static constexpr float kCollapseRatio = 0.40f;
    /** Delay (seconds) before metal pillars collapse down to the collapsed floor. */
    static constexpr float kPillarCollapseDelay = 0.5f;
    /** Vertical gravity for falling pieces (matches DebrisSystem). */
    static constexpr float kGravity = 22.0f;
    /** Landing damage: 10 + 4 * (half-extent sum), clamped to [10, 70]. */
    static constexpr float kFallDamageScale = 4.0f;
    static constexpr float kFallDamageMin = 10.0f;
    static constexpr float kFallDamageMax = 70.0f;
    /** Titan-class robots take 80% less damage from collapsing buildings (0.20x). */
    static constexpr float kTitanFallDamageMultiplier = 0.20f;
    /** Ground rest margin under the thinnest half-extent. */
    static constexpr float kRestMargin = 0.05f;
    /** Failsafe: pieces below this height stop simulating. */
    static constexpr float kKillY = -50.0f;

    /** A damageable robot, its world position, and dimensions/class. */
    struct RobotTarget {
        Damageable* entity = nullptr;
        const Vector3* position = nullptr;
        float height = kRobotTopHeight;
        float radius = kRobotRadius;
        bool isLarge = false;
        bool isTitan = false;
    };

    /**
     * Owns the collapse trigger. Registers a DamageSystem death listener that
     * evaluates the 40% rule whenever a building piece dies.
     */
    CollapseSystem(std::vector<Building>* buildings, DamageSystem& damageSystem);

    /**
     * Optional elevated structure (highway) simulated alongside the buildings.
     * Invalidates the piece→owner map; it rebuilds lazily on the next death.
     */
    void setHighway(Highway* highway);

    /** Optional Arena reference so falling/destroyed pieces sync contiguous ray bounds. */
    void setArena(Arena* arena) { arena_ = arena; }

    /**
     * Callback fired once when a standing building is structurally destroyed
     * (ground-floor collapse or >45% total structural loss).
     */
    void onBuildingDestroyed(std::function<void(const Building&)> callback) {
        onBuildingDestroyed_ = std::move(callback);
    }

    /**
     * Callback fired whenever a floor (and all floors above it) or an entire
     * building collapses (used for building_collapse.ogg audio).
     */
    void onFloorCollapsed(std::function<void(const Building&, int)> callback) {
        onFloorCollapsed_ = std::move(callback);
    }

    /** Death-listener hook: evaluate the 40% rule for the floor that lost a piece. */
    void onPieceDeath(Damageable& entity);

    /** Immediately collapse the building owning `piece` down to ground floor
     *  (used when a colossal Titan-class robot walks into a building). */
    bool collapseBuildingForPiece(const BuildingPiece* piece);

    /**
     * Integrate falling pieces, damage robots under falling pieces, and
     * crumble resting rubble that gets stepped on. Call once per frame.
     *
     * Only pieces that already left the Standing state are simulated, from a
     * maintained active list — the ~100k-piece world is never scanned per
     * frame (a slow periodic rescan catches pieces collapsed externally,
     * e.g. by tests).
     */
    void update(float dt, const std::vector<RobotTarget>& robots);

    /** Stamp ownerBuildingIndex on all pieces (O(1) lookup, zero hash-map hitch). */
    void indexBuildingOwners();

    /** Mark active collapse list dirty (for external test fixtures mutating state). */
    void markActiveDirty() { activeDirty_ = true; }

private:
    void evaluateFloor(Building& building, int floor);
    /** Collect every alive non-Standing piece into activePieces_. */
    void rebuildActivePieces();
    /** Append newly falling / pillar-pending pieces from a single building (O(building)). */
    void enqueueActivePiecesFrom(Building& building);
    void damageRobotsUnder(BuildingPiece& piece, const std::vector<RobotTarget>& robots);
    void crumbleIfSteppedOn(BuildingPiece& piece, const std::vector<RobotTarget>& robots);
    [[nodiscard]] float fallDamage(const BuildingPiece& piece) const;
    /**
     * Building that owns `piece` (O(1) via piece->ownerBuildingIndex, linear
     * fallback caching into ownerBuildingIndex for late-created test fixtures).
     */
    [[nodiscard]] Building* findOwner(BuildingPiece* piece);

    std::vector<Building>* buildings_ = nullptr;
    Highway* highway_ = nullptr;
    Arena* arena_ = nullptr;
    DamageSystem& damageSystem_;

    /** Alive pieces in the Falling/Fallen states (the per-frame work list). */
    std::vector<BuildingPiece*> activePieces_;
    bool activeDirty_ = true;
    std::function<void(const Building&)> onBuildingDestroyed_;
    std::function<void(const Building&, int)> onFloorCollapsed_;
};
