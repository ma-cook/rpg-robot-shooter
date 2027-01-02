/**
 * DamageSystem — central registry and bookkeeping for damageable entities.
 *
 * Port of src/core/DamageSystem.js. An entity is anything deriving from
 * Damageable: robots, building pieces, debris chunks. LaserSystem calls
 * applyDamage() on raycast hits; main.cpp reads entity health (via getHealth)
 * for the HUD and listens for deaths via addDeathListener() to end the match.
 * Robots also carry a shield: damage drains it before health, and update(dt)
 * recharges it after a no-damage delay. Buildings and debris leave maxShield
 * at zero, so they behave exactly as before.
 *
 * Ownership stays with the creator (robots, BuildingFactory, DebrisSystem);
 * the registry holds raw non-owning pointers, so entities must outlive their
 * registration.
 */

#pragma once

#include "common.hpp"

#include <unordered_set>

/**
 * Base class for every damageable entity. Concrete entities override
 * takeDamage() for their own hit response (flash, mesh detach, ...) and may
 * override rayHit() to participate in laser/aim raycasts.
 */
struct Damageable {
    virtual ~Damageable() = default;

    /**
     * Hit-feedback hook called by DamageSystem for whole-body hits and for
     * section hits fully absorbed by a shield (so the target can flash).
     * `amount` is the post-shield damage that reached health (0 when fully
     * absorbed); health/shield bookkeeping has already been done. Section
     * hits that deal damage go through takePartDamage() instead.
     */
    virtual void takeDamage(float amount, const Vector3& hitPoint) { (void)amount; (void)hitPoint; }

    /**
     * Shield-feedback hook called whenever a shield absorbed any damage,
     * including the final points before it breaks or when overflow also
     * reaches a body section. `absorbed` is the amount removed from the
     * shield. Robots override this to flash their shield overlay.
     */
    virtual void takeShieldDamage(float absorbed, const Vector3& hitPoint) {
        (void)absorbed;
        (void)hitPoint;
    }

    /**
     * Part-aware hit hook, invoked by applyDamage() instead of takeDamage()
     * when a RobotPart was identified by the raycast. Robots override this to
     * route damage into their sectional health; the default is a no-op (only
     * robots ever report parts).
     */
    virtual void takePartDamage(RobotPart part, float amount, const Vector3& hitPoint) {
        (void)part;
        (void)amount;
        (void)hitPoint;
    }

    /**
     * Distance along the ray to the first hit, or -1.0f when the ray misses.
     * maxDist bounds the search; hits beyond it are ignored. When `partOut`
     * is non-null and the hit lands, entities with body sections (robots)
     * store the hit RobotPart there. Default: no hit (entities without
     * geometry never block beams).
     */
    virtual float rayHit(const Ray& ray, float maxDist, RobotPart* partOut) const {
        (void)ray;
        (void)maxDist;
        (void)partOut;
        return -1.0f;
    }

    /**
     * Conservative world-space AABB for cheap raycast broadphase rejection.
     * @returns false when the entity supplies no bounds (always tested exactly).
     */
    virtual bool rayBounds(Vector3& minOut, Vector3& maxOut) const {
        (void)minOut;
        (void)maxOut;
        return false;
    }

    /**
     * Representative world-space center used by radial damage queries
     * (e.g. rocket splash). Robots return their body position, building
     * pieces their box center, debris chunks their chunk position.
     */
    [[nodiscard]] virtual Vector3 worldCenter() const { return Vector3{}; }

    float health = 0.0f;
    float maxHealth = 0.0f;

    /** Team ownership for robots; -1 for neutral world entities. */
    int teamId = -1;

    /** Shield points absorb damage before any body section; 0 max = unshielded. */
    float shield = 0.0f;
    float maxShield = 0.0f;
    /** Seconds remaining of weapon-fire shield invulnerability (0 = normal). */
    float shieldInvulnerableTimer = 0.0f;
    /** Time since this entity last took damage, reset by applyDamage(). */
    float shieldRechargeTimer = 0.0f;
    /** Seconds without damage before the shield starts recharging. */
    float shieldRechargeDelay = 10.0f;
    /** Shield points restored per second once recharging. */
    float shieldRechargeRate = 10.0f;

    /**
     * Laser energy: each bolt fired spends kLaserCostPerBolt from this pool;
     * it regenerates at energyRegenRate per second with no delay. 0 max =
     * unenergy-ed (buildings, debris, test fixtures fire free).
     */
    float energy = 0.0f;
    float maxEnergy = 0.0f;
    float energyRegenRate = 0.0f;

    /** Set by world registration for entities whose destruction changes nav. */
    bool affectsNavigation = false;
    /** Set for highway/bridge pieces whose loss modifies the elevated nav layer. */
    bool affectsElevatedNavigation = false;
    /** True when Arena's static-geometry XZ grid supplies ray candidates. */
    bool raySpatiallyIndexed = false;
    /** True for transient debris chunks (skipped by AI raycasts & friendly-fire checks). */
    bool isDebris = false;
    /** True while registered in DamageSystem (enables O(1) isAlive()). */
    bool registered = false;
    /** True when the most recent applyDamage() call came from weapons fire. */
    bool lastDamageWasWeaponFire = false;
    /** O(1) swap-and-pop slot indices inside DamageSystem vectors (-1 = not present). */
    int32_t entitySlot = -1;
    int32_t shieldedSlot = -1;
    int32_t raycastSlot = -1;
    int32_t raycastCombatSlot = -1;
};

class DamageSystem {
public:
    /**
     * Register a damageable entity. Snapshots maxHealth so callers can scale
     * health bars. The entity must outlive its registration.
     */
    void registerEntity(Damageable& entity);

    /** Pre-reserve capacity in the entity registry vector. */
    void reserveAdditional(size_t extraCount) {
        entities_.reserve(entities_.size() + extraCount);
    }

    /**
     * Remove an entity from the registry (e.g. debris chunks that despawn
     * without dying). Later applyDamage/isAlive calls ignore it.
     */
    void unregister(Damageable& entity);

    /**
     * Apply damage to a registered, still-alive entity. Damage is absorbed by
     * the entity's shield first; only the remainder reaches the body. With
     * part == None the remaining damage is subtracted from health and the hit
     * is forwarded to takeDamage(); with a real RobotPart, takePartDamage()
     * receives the remaining damage and owns the section bookkeeping (robots
     * set health = 0 on a killing blow). Any absorbed damage triggers
     * takeShieldDamage() for shield feedback; a hit fully absorbed by the
     * shield also calls takeDamage(0) so the target can flash. Death
     * listeners fire on the alive -> dead (health <= 0) transition.
     * @returns true if damage was applied
     */
    bool applyDamage(Damageable& entity, float amount, const Vector3& hitPoint = Vector3{},
                     RobotPart part = RobotPart::None, bool isWeaponFire = true);

    /** Advance shield + energy recharge. Call once per simulated frame. */
    void update(float dt);

    /** True while the entity is registered and still has health remaining. */
    [[nodiscard]] bool isAlive(const Damageable& entity) const;

    /** Current health of a registered entity (0 for unknown/dead entities). */
    [[nodiscard]] float getHealth(const Damageable& entity) const;

    /** Current shield of a registered entity (0 for unknown/dead entities). */
    [[nodiscard]] float getShield(const Damageable& entity) const;

    /** Current laser energy of a registered entity (0 for unknown entities). */
    [[nodiscard]] float getEnergy(const Damageable& entity) const;

    /**
     * Spend laser energy from a registered, living entity.
     * @returns true when the entity had at least `amount` energy (spent here)
     */
    bool spendEnergy(Damageable& entity, float amount);

    /** Register a callback fired when an entity's health reaches zero. */
    void addDeathListener(std::function<void(Damageable&)> listener);

    /** Registered entities in registration order (laser raycast targets). */
    [[nodiscard]] const std::vector<Damageable*>& entities() const { return entities_; }
    /** Registered ray targets excluding static geometry indexed by Arena (maintained in O(1)). */
    [[nodiscard]] const std::vector<Damageable*>& raycastEntities() const { return raycastEntities_; }
    /** Combat ray targets excluding both Arena geometry AND transient debris chunks (O(1)). */
    [[nodiscard]] const std::vector<Damageable*>& raycastCombatEntities() const {
        return raycastCombatEntities_;
    }
    void markRaySpatiallyIndexed(Damageable& entity);
    /** World-space AABB of a destroyed navigation blocker for O(local) nav/shadow refresh. */
    struct NavDirtyBox {
        Vector3 min{};
        Vector3 max{};
        bool affectsElevated = false;
    };

    [[nodiscard]] uint64_t navigationRevision() const { return navigationRevision_; }
    void notifyNavigationChanged() {
        ++navigationRevision_;
        navFullRebuildRequested_ = true;
        shadowFullInvalidate_ = true;
    }
    void notifyNavigationDirtyBox(const Vector3& bMin, const Vector3& bMax,
                                  bool affectsElevated = false) {
        ++navigationRevision_;
        navDirtyBoxes_.push_back(NavDirtyBox{bMin, bMax, affectsElevated});
        if (shadowDirtyBoxes_.size() < 64u) {
            shadowDirtyBoxes_.push_back(NavDirtyBox{bMin, bMax, affectsElevated});
        } else {
            shadowFullInvalidate_ = true;
        }
    }
    void consumeNavDirtyBoxes(std::vector<NavDirtyBox>& out, bool& fullRebuildOut) {
        out.swap(navDirtyBoxes_);
        navDirtyBoxes_.clear();
        fullRebuildOut = navFullRebuildRequested_;
        navFullRebuildRequested_ = false;
    }
    void consumeShadowDirtyBoxes(std::vector<NavDirtyBox>& out, bool& fullInvalidateOut) {
        out.swap(shadowDirtyBoxes_);
        shadowDirtyBoxes_.clear();
        fullInvalidateOut = shadowFullInvalidate_;
        shadowFullInvalidate_ = false;
    }

private:
    std::vector<Damageable*> entities_;
    /** Only robots currently have shields; do not scan world pieces per frame. */
    std::vector<Damageable*> shieldedEntities_;
    std::vector<Damageable*> raycastEntities_;
    std::vector<Damageable*> raycastCombatEntities_;
    std::vector<std::function<void(Damageable&)>> deathListeners_;
    uint64_t navigationRevision_ = 0;
    std::vector<NavDirtyBox> navDirtyBoxes_;
    bool navFullRebuildRequested_ = false;
    std::vector<NavDirtyBox> shadowDirtyBoxes_;
    bool shadowFullInvalidate_ = false;
};
