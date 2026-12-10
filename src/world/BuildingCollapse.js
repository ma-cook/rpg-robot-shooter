/**
 * StructuralController — progressive building collapse.
 *
 * Watches pillar destruction per floor for every building registered through
 * trackBuilding(). Pieces come from src/world/BuildingFactory.js
 * (createBuilding returns { group, floors, pieces } where each piece is
 * { mesh, type, floorIndex, health, takeDamage }) and die through the shared
 * DamageSystem, so this controller learns about deaths via
 * damageSystem.addDeathListener — the same mechanism DebrisSystem uses.
 *
 * When >= COLLAPSE_THRESHOLD (60%) of a floor's pillars are destroyed, the
 * floor can no longer hold the storeys above it: ALL pieces on every floor
 * above are destroyed in a staggered bottom-up cascade. Destruction goes
 * through damageSystem.applyDamage(), which fires the normal death listeners:
 * DebrisSystem spawns rubble per piece (its listener is registered first), and
 * BuildingFactory's per-piece listener detaches/hides the mesh. On top of that
 * each collapsing floor emits one extra DebrisSystem.spawnBurst() for a
 * heavier crumble effect. Pieces are thereby removed from the scene exactly
 * like individually-shot pieces are.
 *
 * update(dt) drives the cascade timer; call it once per frame from main.js.
 */

import { FLOOR_HEIGHT } from './BuildingFactory.js';

/** Fraction of a floor's pillars that must die before the floor gives way. */
const COLLAPSE_THRESHOLD = 0.6;
/** Seconds between successive floors giving way during a cascade. */
const CRUMBLE_DELAY = 0.25;
/** Building footprint half-extent — mirrors BuildingFactory's internal HALF_W. */
const FOOTPRINT_HALF = 6;

export class StructuralController {
  /**
   * @param {THREE.Scene} scene
   * @param {import('../core/DamageSystem.js').DamageSystem} damageSystem
   * @param {import('./DebrisSystem.js').DebrisSystem|null} debrisSystem
   * @param {{ threshold?: number, crumbleDelay?: number }} [options]
   */
  constructor(scene, damageSystem, debrisSystem, options = {}) {
    if (!scene) throw new Error('StructuralController requires a THREE.Scene.');
    if (!damageSystem) throw new Error('StructuralController requires a DamageSystem instance.');

    this.scene = scene;
    this.damageSystem = damageSystem;
    this.debrisSystem = debrisSystem || null;
    this.threshold = options.threshold ?? COLLAPSE_THRESHOLD;
    this.crumbleDelay = options.crumbleDelay ?? CRUMBLE_DELAY;

    /** @type {Array<object>} records returned by trackBuilding(). */
    this.buildings = [];
    /** pillar piece -> building record, for O(1) death lookups. */
    this._pillarIndex = new Map();
    /** @type {Array<{ record: object, floorIndex: number, due: number }>} */
    this._pending = [];
    this._clock = 0;

    this._deathListener = (entity) => this._onPieceDeath(entity);
    damageSystem.addDeathListener(this._deathListener);
  }

  /**
   * Start tracking one building created by createBuilding().
   * @param {{ group: THREE.Group, floors: number, pieces: Array<object> }} building
   * @returns {object} the internal tracking record
   */
  trackBuilding(building) {
    if (!building || !Array.isArray(building.pieces)) {
      throw new Error('StructuralController.trackBuilding expects a createBuilding() result.');
    }

    const record = {
      building,
      floors: building.floors ?? 0,
      /** floorIndex -> { pillars: number, dead: number } */
      pillarStats: new Map(),
      /** Floors already destroyed or queued for destruction. */
      collapsed: new Set(),
      /** Every floor that still holds at least one alive piece. */
      remaining: new Set(),
    };

    for (const piece of building.pieces) {
      if (typeof piece.floorIndex !== 'number') continue;
      record.remaining.add(piece.floorIndex);
      if (piece.type !== 'pillar') continue;

      let stats = record.pillarStats.get(piece.floorIndex);
      if (!stats) {
        stats = { pillars: 0, dead: 0 };
        record.pillarStats.set(piece.floorIndex, stats);
      }
      stats.pillars++;
      this._pillarIndex.set(piece, record);
    }

    this.buildings.push(record);
    return record;
  }

  /**
   * Advance the collapse cascade. Call once per frame.
   * @param {number} dt seconds since the previous frame
   */
  update(dt) {
    this._clock += dt;
    if (this._pending.length === 0) return;

    // Due floors first so the crumble visibly climbs the building.
    this._pending.sort((a, b) => a.due - b.due);
    for (let i = this._pending.length - 1; i >= 0; i--) {
      const event = this._pending[i];
      if (event.due > this._clock) continue;
      this._pending.splice(i, 1);
      this._collapseFloor(event.record, event.floorIndex);
    }
  }

  /** True once any floor of any tracked building has begun collapsing. */
  hasCollapsedAnything() {
    for (const record of this.buildings) {
      if (record.collapsed.size > 0) return true;
    }
    return false;
  }

  /**
   * Drop all tracked buildings and queued collapses. DamageSystem offers no
   * listener removal, so the death listener stays registered — it becomes a
   * no-op because _pillarIndex is cleared here.
   */
  dispose() {
    this.buildings.length = 0;
    this._pillarIndex.clear();
    this._pending.length = 0;
  }

  // --- internals -------------------------------------------------------------

  /**
   * DamageSystem death callback: a pillar on some floor just died. Runs as
   * pure bookkeeping — a piece dies exactly once, so the per-floor dead count
   * cannot double-increment; the threshold check queues the cascade.
   * @private
   */
  _onPieceDeath(entity) {
    const record = this._pillarIndex.get(entity);
    if (!record) return; // not a tracked pillar (pane, panel, debris chunk, robot)

    const stats = record.pillarStats.get(entity.floorIndex);
    if (!stats) return;
    stats.dead++;

    const floorIndex = entity.floorIndex;
    if (record.collapsed.has(floorIndex)) return; // floor already gave way
    if (stats.pillars === 0) return;
    if (stats.dead / stats.pillars < this.threshold) return;

    // This floor just lost structural integrity: everything above it goes.
    record.collapsed.add(floorIndex);
    for (let f = floorIndex + 1; f < record.floors; f++) {
      if (record.collapsed.has(f)) continue;
      record.collapsed.add(f);
      this._pending.push({
        record,
        floorIndex: f,
        due: this._clock + this.crumbleDelay * (f - floorIndex),
      });
    }
  }

  /**
   * Destroy every alive piece on one floor: kills them through the
   * DamageSystem (which triggers the DebrisSystem + BuildingFactory death
   * listeners), and adds one bulk crumble burst for the floor volume.
   * @private
   */
  _collapseFloor(record, floorIndex) {
    let destroyed = 0;
    for (const piece of record.building.pieces) {
      if (piece.floorIndex !== floorIndex) continue;
      if (!this.damageSystem.isAlive(piece)) continue;
      // Overkill damage: fires death listeners exactly once per piece.
      this.damageSystem.applyDamage(piece, piece.health + 1);
      destroyed++;
    }

    if (destroyed > 0 && this.debrisSystem) {
      const group = record.building.group;
      this.debrisSystem.spawnBurst(
        {
          x: group.position.x,
          y: group.position.y + floorIndex * FLOOR_HEIGHT + FLOOR_HEIGHT * 0.5,
          z: group.position.z,
        },
        FOOTPRINT_HALF * 1.6,
        { count: 6 + Math.floor(Math.random() * 4) }
      );
    }

    if (!record.remaining.has(floorIndex)) return;
    record.remaining.delete(floorIndex);
    if (record.remaining.size === 0 && this.debrisSystem) {
      // Whole building is gone — a final dust-down at its base.
      this.debrisSystem.spawnBurst(
        { x: record.building.group.position.x, y: 1, z: record.building.group.position.z },
        FOOTPRINT_HALF * 2,
        { count: 8 }
      );
    }
  }
}
