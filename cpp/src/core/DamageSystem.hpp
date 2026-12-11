/**
 * DamageSystem — central registry and bookkeeping for damageable entities.
 *
 * Port of src/core/DamageSystem.js. An entity is anything deriving from
 * Damageable: robots, building pieces, debris chunks. LaserSystem calls
 * applyDamage() on raycast hits; main.cpp reads entity health (via getHealth)
 * for the HUD and listens for deaths via addDeathListener() to end the match.
 *
 * Ownership stays with the creator (robots, BuildingFactory, DebrisSystem);
 * the registry holds raw non-owning pointers, so entities must outlive their
 * registration.
 */

#pragma once

#include "common.hpp"

/**
 * Base class for every damageable entity. Concrete entities override
 * takeDamage() for their own hit response (flash, mesh detach, ...) and may
 * override rayHit() to participate in laser/aim raycasts.
 */
struct Damageable {
    virtual ~Damageable() = default;

    /**
     * Called by DamageSystem after health has been decremented. `amount` is
     * the damage actually applied (>= 0); `hitPoint` is the world-space point
     * of impact (may be zero-vector when unknown).
     */
    virtual void takeDamage(float amount, const Vector3& hitPoint) { (void)amount; (void)hitPoint; }

    /**
     * Distance along the ray to the first hit, or -1.0f when the ray misses.
     * maxDist bounds the search; hits beyond it are ignored. Default: no hit
     * (entities without geometry never block beams).
     */
    virtual float rayHit(const Ray& ray, float maxDist) const {
        (void)ray;
        (void)maxDist;
        return -1.0f;
    }

    float health = 0.0f;
    float maxHealth = 0.0f;
};

class DamageSystem {
public:
    /**
     * Register a damageable entity. Snapshots maxHealth so callers can scale
     * health bars. The entity must outlive its registration.
     */
    void registerEntity(Damageable& entity);

    /**
     * Remove an entity from the registry (e.g. debris chunks that despawn
     * without dying). Later applyDamage/isAlive calls ignore it.
     */
    void unregister(Damageable& entity);

    /**
     * Apply damage to a registered, still-alive entity. Decrements health,
     * forwards the hit to the entity's own takeDamage hook, and fires death
     * listeners on the alive -> dead transition.
     * @returns true if damage was applied
     */
    bool applyDamage(Damageable& entity, float amount, const Vector3& hitPoint = Vector3{});

    /** True while the entity is registered and still has health remaining. */
    [[nodiscard]] bool isAlive(const Damageable& entity) const;

    /** Current health of a registered entity (0 for unknown/dead entities). */
    [[nodiscard]] float getHealth(const Damageable& entity) const;

    /** Register a callback fired when an entity's health reaches zero. */
    void addDeathListener(std::function<void(Damageable&)> listener);

    /** Registered entities in registration order (laser raycast targets). */
    [[nodiscard]] const std::vector<Damageable*>& entities() const { return entities_; }

private:
    std::vector<Damageable*> entities_;
    std::vector<std::function<void(Damageable&)>> deathListeners_;
};
