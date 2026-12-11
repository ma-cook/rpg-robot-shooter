/**
 * LaserSystem — instant-hit laser weapons for both robots.
 *
 * fire({ muzzleLeft, muzzleRight, aimPoint, source }) spawns one glowing
 * additive beam per arm. Each beam starts at its muzzle's world position and
 * travels toward `aimPoint`. A THREE.Raycaster along that ray determines the
 * endpoint: the first intersection against the opposing robot's mesh, the
 * arena obstacles (walls + boxes), or any other registered damageable entity
 * — BuildingFactory's building pieces and DebrisSystem's rubble chunks both
 * register themselves, so lasers hit, damage and destroy individual pieces
 * (and can shoot rubble out of the air). Dead entities stay registered after
 * death, so the target list only ever includes entities that are still
 * alive — a destroyed piece stops blocking beams the moment it dies. If the
 * opposing robot is hit, damageSystem.applyDamage(hitEntity, 10, point) is
 * called per beam.
 *
 * Beams fade out over BEAM_LIFETIME (0.12s) in update(dt), then their meshes
 * are removed from the scene and disposed.
 *
 * Beam color is keyed off the source: the player robot (mesh.name
 * 'playerRobot') shoots blue beams, anything else (the AI robot) red.
 */

import * as THREE from '../lib/three.js';
import { DamageSystem } from '../core/DamageSystem.js';

/** Seconds a beam stays visible before being removed. */
export const BEAM_LIFETIME = 0.12;
/** Damage dealt per beam that hits the opposing robot. */
export const BEAM_DAMAGE = 10;
/** Max raycast distance (arena is 100x100, so this always leaves the box). */
const BEAM_RANGE = 200;
/** Beam visuals. */
const BEAM_RADIUS = 0.035;
const PLAYER_BEAM_COLOR = 0x4da3ff;
const AI_BEAM_COLOR = 0xff4d4d;

/** Scratch vectors — reused every fire() to avoid per-shot allocations. */
const _origin = new THREE.Vector3();
const _direction = new THREE.Vector3();
const _end = new THREE.Vector3();
const _midpoint = new THREE.Vector3();
const _beamAxis = new THREE.Vector3(0, 1, 0);
const UP_Y = new THREE.Vector3(0, 1, 0);

export class LaserSystem {
  /**
   * @param {THREE.Scene} scene
   * @param {DamageSystem} damageSystem registry of damageable entities
   * @param {{ obstacles?: THREE.Mesh[] }|null} [arena] arena providing
   *        `obstacles` (walls + boxes) that beams must stop against
   *
   * Building pieces (BuildingFactory) and debris chunks (DebrisSystem)
   * register themselves in the DamageSystem, so they are raycast targets
   * automatically — no extra wiring is needed here.
   */
  constructor(scene, damageSystem, arena = null) {
    if (!scene) throw new Error('LaserSystem requires a THREE.Scene.');
    if (!(damageSystem instanceof DamageSystem)) {
      throw new Error('LaserSystem requires a DamageSystem instance.');
    }

    this.scene = scene;
    this.damageSystem = damageSystem;
    this.arena = arena;

    /** @type {{ mesh: THREE.Mesh, material: THREE.MeshBasicMaterial, geometry: THREE.CylinderGeometry, age: number }[]} */
    this.beams = [];

    /** Shared raycaster; target list is rebuilt per shot. */
    this._raycaster = new THREE.Raycaster();
    this._raycaster.far = BEAM_RANGE;
  }

  /**
   * Fire one beam per arm. Each beam runs muzzle -> aimPoint, clipped to the
   * first obstacle or opposing-robot intersection.
   *
   * @param {{
   *   muzzleLeft: THREE.Object3D,
   *   muzzleRight: THREE.Object3D,
   *   aimPoint: THREE.Vector3,
   *   source?: object, // the firing entity: { mesh, health, takeDamage, ... }
   * }} options
   * @returns {number} total damage actually dealt to the opposing robot
   */
  fire({ muzzleLeft, muzzleRight, aimPoint, source = null }) {
    if (!aimPoint) {
      throw new Error('LaserSystem.fire requires an `aimPoint` (world-space).');
    }

    let totalDamage = 0;
    for (const muzzle of [muzzleLeft, muzzleRight]) {
      if (!muzzle) continue;
      const damage = this._fireBeam(muzzle, aimPoint, source);
      totalDamage += damage;
    }
    return totalDamage;
  }

  /**
   * Spawn a single beam from `muzzle` toward `aimPoint` and resolve its hit.
   * @private
   * @returns {number} damage dealt by this beam (0 or BEAM_DAMAGE)
   */
  _fireBeam(muzzle, aimPoint, source) {
    // World-space origin (muzzles are children of arm pivots that rotate).
    muzzle.getWorldPosition(_origin);

    // Direction: from the muzzle toward the aim point (a full 3D aim, so
    // raised/lowered arms and camera pitch are respected).
    _direction.copy(aimPoint).sub(_origin);
    if (_direction.lengthSq() < 1e-8) return 0;
    _direction.normalize();

    // --- Raycast: first obstacle or opposing robot along the ray ----------
    const targets = this._collectTargets(source);
    this._raycaster.set(_origin, _direction);

    let hitPoint = null;
    let hitEntity = null;
    const intersections = this._raycaster.intersectObjects(targets, true);
    if (intersections.length > 0) {
      const hit = intersections[0];
      hitPoint = hit.point;
      hitEntity = this._entityForMesh(hit.object);
    }

    // Beam endpoint: the hit point, or full range into the void.
    _end.copy(hitPoint ?? _end.copy(_origin).addScaledVector(_direction, BEAM_RANGE));

    // --- Damage -----------------------------------------------------------
    // Any entity hit here is by construction the opposing robot: the source's
    // own meshes are excluded from the target list.
    let damageDealt = 0;
    if (hitEntity && this.damageSystem.isAlive(hitEntity)) {
      this.damageSystem.applyDamage(hitEntity, BEAM_DAMAGE, _end.clone());
      damageDealt = BEAM_DAMAGE;
    }

    // --- Beam mesh ----------------------------------------------------------
    this._spawnBeam(_origin, _end, source);

    return damageDealt;
  }

  /**
   * Raycast target list: opposing entity meshes + arena obstacles. The
   * source's own meshes are excluded so a beam can never clip its own arm
   * and self-damage, and beam meshes are never included. Dead entities
   * (robots, destroyed building pieces, removed debris chunks) are skipped:
   * DamageSystem keeps dead entries registered, and a destroyed piece's
   * detached mesh would otherwise still intercept — and invisibly block —
   * every beam fired through the gap it left.
   * @private
   * @returns {THREE.Object3D[]}
   */
  _collectTargets(source) {
    const targets = [];
    for (const entity of this.damageSystem.entities) {
      if (entity === source || !entity.mesh) continue;
      if (!this.damageSystem.isAlive(entity)) continue;
      targets.push(entity.mesh);
    }
    if (this.arena && Array.isArray(this.arena.obstacles)) {
      targets.push(...this.arena.obstacles);
    }
    return targets;
  }

  /**
   * Walk up the parent chain from a raycast hit object to find the registered
   * entity whose `mesh` contains it (hits usually land on child boxes like
   * legs, arms, visor).
   * @private
   * @param {THREE.Object3D} object
   * @returns {object|null} the owning entity, or null for level geometry
   */
  _entityForMesh(object) {
    let current = object;
    while (current) {
      for (const entity of this.damageSystem.entities) {
        if (entity.mesh && current === entity.mesh) return entity;
      }
      current = current.parent;
    }
    return null;
  }

  /**
   * Create the glowing beam cylinder between two points and register it for
   * fade-out. Additive blending + depthWrite:false keeps it a bright overlay
   * that never occludes the scene.
   * @private
   */
  _spawnBeam(origin, end, source) {
    const length = origin.distanceTo(end);
    if (length < 0.01) return;

    const isPlayer = source && source.mesh && source.mesh.name === 'playerRobot';
    const color = isPlayer ? PLAYER_BEAM_COLOR : AI_BEAM_COLOR;

    const geometry = new THREE.CylinderGeometry(BEAM_RADIUS, BEAM_RADIUS, length, 6, 1, true);
    const material = new THREE.MeshBasicMaterial({
      color,
      transparent: true,
      opacity: 0.9,
      blending: THREE.AdditiveBlending,
      depthWrite: false,
    });

    const mesh = new THREE.Mesh(geometry, material);
    mesh.name = 'laserBeam';
    mesh.renderOrder = 10; // draw after opaque geometry

    // Orient the default +Y cylinder along (end - origin), centered midway.
    _midpoint.copy(origin).add(end).multiplyScalar(0.5);
    _beamAxis.copy(end).sub(origin).normalize();
    if (_beamAxis.distanceToSquared(UP_Y) < 1e-10) {
      mesh.rotation.set(0, 0, 0); // straight up: identity orientation
    } else {
      mesh.quaternion.setFromUnitVectors(UP_Y, _beamAxis);
    }
    mesh.position.copy(_midpoint);

    this.scene.add(mesh);
    this.beams.push({ mesh, material, geometry, age: 0 });
  }

  /**
   * Advance beam fade-out. Beams reach full transparency at BEAM_LIFETIME,
   * then are removed from the scene and their GPU resources disposed.
   * @param {number} dt seconds since the previous frame
   */
  update(dt) {
    for (let i = this.beams.length - 1; i >= 0; i--) {
      const beam = this.beams[i];
      beam.age += dt;
      const t = beam.age / BEAM_LIFETIME;
      if (t >= 1) {
        this.scene.remove(beam.mesh);
        beam.geometry.dispose();
        beam.material.dispose();
        this.beams.splice(i, 1);
      } else {
        beam.material.opacity = 0.9 * (1 - t);
      }
    }
  }
}
