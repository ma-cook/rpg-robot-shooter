/**
 * DamageSystem — central registry and bookkeeping for damageable entities.
 *
 * An entity is any object shaped like:
 *   { mesh: THREE.Object3D, health: number, takeDamage(amount, hitPoint?) }
 *
 * LaserSystem calls applyDamage() on raycast hits; main.js reads entity
 * health (via getHealth) for the HUD and listens for deaths via
 * addDeathListener() to end the match.
 */
export class DamageSystem {
  constructor() {
    /** @type {Set<object>} registered damageable entities */
    this.entities = new Set();
    /** @type {Array<Function>} callbacks fired as (entity) when an entity dies */
    this.deathListeners = [];
  }

  /**
   * Register a damageable entity. Snapshots maxHealth so callers can scale
   * health bars. Returns the entity for chaining.
   * @param {{ mesh: object, health: number, takeDamage?: Function }} entity
   */
  register(entity) {
    if (!entity || !entity.mesh) {
      throw new Error('DamageSystem.register expects an entity with a `mesh`.');
    }
    if (typeof entity.health !== 'number' || !Number.isFinite(entity.health)) {
      throw new Error('DamageSystem.register expects a numeric `health`.');
    }
    if (entity.maxHealth === undefined) {
      entity.maxHealth = entity.health;
    }
    this.entities.add(entity);
    return entity;
  }

  /**
   * Apply damage to a registered, still-alive entity. Decrements health,
   * forwards the hit to the entity's own takeDamage hook, and fires death
   * listeners on the alive -> dead transition.
   * @param {object} entity
   * @param {number} amount
   * @param {THREE.Vector3} [hitPoint] world-space point of impact
   * @returns {boolean} true if damage was applied
   */
  applyDamage(entity, amount, hitPoint) {
    if (!entity || !this.entities.has(entity)) return false;
    if (!this.isAlive(entity)) return false;

    const dmg = Math.max(0, Number(amount) || 0);
    entity.health = Math.max(0, entity.health - dmg);

    if (typeof entity.takeDamage === 'function') {
      entity.takeDamage(dmg, hitPoint);
    }

    if (entity.health <= 0) {
      for (const listener of this.deathListeners) {
        try {
          listener(entity);
        } catch (err) {
          console.error('DamageSystem death listener failed:', err);
        }
      }
    }
    return true;
  }

  /**
   * True while the entity is registered and still has health remaining.
   * @param {object} entity
   * @returns {boolean}
   */
  isAlive(entity) {
    return Boolean(entity) && this.entities.has(entity) && entity.health > 0;
  }

  /**
   * Current health of a registered entity (0 for unknown/dead entities).
   * @param {object} entity
   * @returns {number}
   */
  getHealth(entity) {
    return entity && this.entities.has(entity) ? entity.health : 0;
  }

  /**
   * Register a callback fired once per entity when its health reaches zero.
   * @param {(entity: object) => void} cb
   */
  addDeathListener(cb) {
    if (typeof cb === 'function') {
      this.deathListeners.push(cb);
    }
  }
}
