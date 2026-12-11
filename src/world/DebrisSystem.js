/**
 * DebrisSystem — tumbling rubble spawned when building pieces are destroyed.
 *
 * Constructed with the same DamageSystem that BuildingFactory registers its
 * pieces in. Two spawn paths:
 *
 *   1. Automatic: a DamageSystem death listener watches for building pieces
 *      (identified by `mesh.userData.piece === entity`) and, when one dies,
 *      spawns 4-8 smaller debris chunks inside the piece's world-space box.
 *      Because DebrisSystem is constructed BEFORE any building (its instance
 *      is passed INTO createBuilding), this listener runs before
 *      BuildingFactory's own per-piece listener detaches the mesh, so the
 *      piece's world transform is still valid for measuring.
 *
 *   2. Manual: spawnBurst(center, size, opts) — used by crumble effects
 *      (StructuralController) that destroy many pieces at once.
 *
 * Every chunk is registered as a DamageSystem entity with health 10, so a
 * single laser beam (BEAM_DAMAGE = 10) destroys it; its mesh is also a
 * LaserSystem raycast target automatically (LaserSystem iterates
 * damageSystem.entities). When a chunk dies its mesh is removed and disposed.
 *
 * update(dt, robotPositions) integrates tumble + gravity + ground bounces and
 * despawns any chunk that a robot (player or AI) walks into — pass the robots
 * themselves or their position vectors.
 */

import * as THREE from '../lib/three.js';
import { ROBOT_RADIUS } from '../robot/RobotFactory.js';

/** Vertical gravity acceleration (units/s^2) acting on debris. */
const GRAVITY = 22;
/** Seconds a chunk survives before it is cleaned up (shrinks out at the end). */
const CHUNK_LIFETIME = 14;
/** Seconds of shrink-out before a chunk is removed at end of life. */
const SHRINK_TIME = 1.2;
/** Maximum live chunks — the oldest are evicted first to cap cost. */
const DEFAULT_MAX_CHUNKS = 150;
/** Distance from a robot position (feet) at which a chunk despawns. */
const DEFAULT_DESPAWN_RADIUS = ROBOT_RADIUS + 0.6;
/** Clamp for a single chunk's edge length. */
const MIN_CHUNK_SIZE = 0.14;
const MAX_CHUNK_SIZE = 0.85;

/** Shared unit cube — every chunk scales it; nothing per-chunk to dispose. */
const CHUNK_GEOMETRY = new THREE.BoxGeometry(1, 1, 1);

/** Shared materials, keyed by the piece type the rubble came from. */
const MATERIALS = {
  pillar: new THREE.MeshStandardMaterial({ color: 0x4b5670, roughness: 0.8, metalness: 0.35 }),
  panel: new THREE.MeshStandardMaterial({ color: 0x39435c, roughness: 0.9, metalness: 0.15 }),
  pane: new THREE.MeshStandardMaterial({
    color: 0x6fa8dc, roughness: 0.25, metalness: 0.6, transparent: true, opacity: 0.7,
  }),
  generic: new THREE.MeshStandardMaterial({ color: 0x565f6e, roughness: 0.85, metalness: 0.2 }),
};

/** Scratch objects reused per update to avoid allocations. */
const _box = new THREE.Box3();
const _center = new THREE.Vector3();
const _size = new THREE.Vector3();
const _toChunk = new THREE.Vector3();

export class DebrisSystem {
  /**
   * @param {THREE.Scene} scene
   * @param {import('../core/DamageSystem.js').DamageSystem} damageSystem
   * @param {{
   *   maxChunks?: number,
   *   despawnRadius?: number,
   *   chunksPerPiece?: [number, number],
   * }} [options]
   */
  constructor(scene, damageSystem, options = {}) {
    if (!scene) throw new Error('DebrisSystem requires a THREE.Scene.');
    if (!damageSystem) throw new Error('DebrisSystem requires a DamageSystem instance.');

    this.scene = scene;
    this.damageSystem = damageSystem;

    /** @type {Array<{entity: object, mesh: THREE.Mesh, velocity: THREE.Vector3, spin: THREE.Vector3, half: number, age: number, settled: boolean}>} */
    this.chunks = [];
    this.maxChunks = options.maxChunks ?? DEFAULT_MAX_CHUNKS;
    this.despawnRadius = options.despawnRadius ?? DEFAULT_DESPAWN_RADIUS;
    /** Inclusive [min, max] chunk count per destroyed piece. */
    this.chunksPerPiece = options.chunksPerPiece ?? [4, 8];

    // Fire BEFORE BuildingFactory's per-piece listeners in practice (this
    // instance is handed to createBuilding, which registers them later), so
    // the dying piece's mesh is still attached when we measure its box.
    this._pieceDeathListener = (entity) => {
      if (entity && entity.mesh && entity.mesh.userData && entity.mesh.userData.piece === entity) {
        this.spawnFromPiece(entity);
      }
    };
    damageSystem.addDeathListener(this._pieceDeathListener);

    // Chunks are entities too: on death (a single laser shot), remove the mesh.
    this._chunkDeathListener = (entity) => {
      if (!entity || !entity.isDebrisChunk) return;
      const index = this.chunks.findIndex((chunk) => chunk.entity === entity);
      if (index !== -1) this._removeChunkAt(index);
    };
    damageSystem.addDeathListener(this._chunkDeathListener);
  }

  /**
   * Spawn 4-8 debris chunks inside a just-destroyed building piece.
   * Safe to call even if the mesh was already detached — the world box is
   * measured from whatever parent chain remains.
   * @param {{ mesh: THREE.Mesh, type?: string }} piece
   * @param {number} [countOverride] force an exact chunk count
   * @returns {number} number of chunks spawned
   */
  spawnFromPiece(piece, countOverride) {
    if (!piece || !piece.mesh) return 0;

    const mesh = piece.mesh;
    _box.setFromObject(mesh);
    if (_box.isEmpty()) return 0;
    _box.getCenter(_center);
    _box.getSize(_size);

    const material = MATERIALS[piece.type] || MATERIALS.generic;
    const count = countOverride ?? this._randomChunkCount();
    const baseSize = Math.min(_size.x, _size.y, _size.z);
    let spawned = 0;
    for (let i = 0; i < count; i++) {
      const position = {
        x: _center.x + (Math.random() - 0.5) * _size.x,
        y: _center.y + (Math.random() - 0.5) * _size.y,
        z: _center.z + (Math.random() - 0.5) * _size.z,
      };
      if (this._spawnChunk(position, baseSize, material)) spawned++;
    }
    return spawned;
  }

  /**
   * Manual burst at a world-space point — used for crumble effects where a
   * whole chunk of building goes at once.
   * @param {{ x: number, y: number, z: number }} center
   * @param {number} size approximate edge length of the destroyed volume
   * @param {{ count?: number, type?: 'pillar'|'panel'|'pane' }} [opts]
   * @returns {number} number of chunks spawned
   */
  spawnBurst(center, size, opts = {}) {
    const material = MATERIALS[opts.type] || MATERIALS.generic;
    const count = opts.count ?? this._randomChunkCount();
    let spawned = 0;
    for (let i = 0; i < count; i++) {
      const position = {
        x: center.x + (Math.random() - 0.5) * size,
        y: center.y + (Math.random() - 0.5) * size,
        z: center.z + (Math.random() - 0.5) * size,
      };
      if (this._spawnChunk(position, size, material)) spawned++;
    }
    return spawned;
  }

  /**
   * Advance debris physics and robot-contact despawning. Call once per frame.
   * @param {number} dt seconds since the previous frame
   * @param {Array<THREE.Vector3 | {position: THREE.Vector3}>} robotPositions
   *        the player and AI robots (or their feet-position vectors)
   */
  update(dt, robotPositions) {
    const robots = [];
    if (Array.isArray(robotPositions)) {
      for (const robot of robotPositions) {
        const position = robot && robot.position ? robot.position : robot;
        if (position && typeof position.distanceToSquared === 'function') robots.push(position);
      }
    }

    for (let i = this.chunks.length - 1; i >= 0; i--) {
      const chunk = this.chunks[i];
      const mesh = chunk.mesh;

      // --- Robot contact: despawn instantly ------------------------------
      let touched = false;
      for (const robotPosition of robots) {
        _toChunk.copy(mesh.position).sub(robotPosition);
        // Feet-relative: full radius horizontally, relaxed vertically so a
        // chunk at knee height still counts.
        _toChunk.y *= 0.5;
        if (_toChunk.lengthSq() <= this.despawnRadius * this.despawnRadius) {
          touched = true;
          break;
        }
      }
      if (touched) {
        this._removeChunkAt(i);
        continue;
      }

      // --- Tumble + gravity ------------------------------------------------
      chunk.age += dt;
      if (!chunk.settled) {
        chunk.velocity.y -= GRAVITY * dt;
        mesh.position.x += chunk.velocity.x * dt;
        mesh.position.y += chunk.velocity.y * dt;
        mesh.position.z += chunk.velocity.z * dt;
        mesh.rotation.x += chunk.spin.x * dt;
        mesh.rotation.y += chunk.spin.y * dt;
        mesh.rotation.z += chunk.spin.z * dt;

        // Ground bounce/settle (arena floor is at y = 0).
        if (mesh.position.y < chunk.half) {
          mesh.position.y = chunk.half;
          if (chunk.velocity.y < -1.5) {
            chunk.velocity.y *= -0.35; // small bounce
            chunk.velocity.x *= 0.55;
            chunk.velocity.z *= 0.55;
            chunk.spin.multiplyScalar(0.5);
          } else {
            chunk.velocity.set(0, 0, 0);
            chunk.spin.set(0, 0, 0);
            chunk.settled = true;
          }
        }
      }

      // --- Lifetime: shrink out at the end, then despawn -------------------
      const remaining = CHUNK_LIFETIME - chunk.age;
      if (remaining <= 0 || mesh.position.y < -10) {
        this._removeChunkAt(i);
        continue;
      }
      if (remaining < SHRINK_TIME) {
        const shrink = remaining / SHRINK_TIME;
        mesh.scale.setScalar(Math.max(0.001, chunk.baseScale * shrink));
      }
    }
  }

  /** Remove every chunk and stop listening. */
  dispose() {
    while (this.chunks.length > 0) this._removeChunkAt(this.chunks.length - 1);
  }

  // --- internals -------------------------------------------------------------

  /** Random chunk count within [min, max] of chunksPerPiece. */
  _randomChunkCount() {
    const [min, max] = this.chunksPerPiece;
    return min + Math.floor(Math.random() * (max - min + 1));
  }

  /**
   * Create one chunk mesh + DamageSystem entity at `position`.
   * @returns {boolean} true if a chunk was spawned
   * @private
   */
  _spawnChunk(position, baseSize, material) {
    if (this.chunks.length >= this.maxChunks) this._removeChunkAt(0); // evict oldest

    const size = Math.min(
      MAX_CHUNK_SIZE,
      Math.max(MIN_CHUNK_SIZE, baseSize * (0.28 + Math.random() * 0.3))
    );
    const mesh = new THREE.Mesh(CHUNK_GEOMETRY, material);
    mesh.name = 'debrisChunk';
    mesh.castShadow = true;
    mesh.receiveShadow = false;
    mesh.scale.set(size * (0.7 + Math.random() * 0.6), size * (0.7 + Math.random() * 0.6), size);
    const half = size * 0.5;
    mesh.position.set(position.x, Math.max(half, position.y), position.z);
    mesh.rotation.set(Math.random() * Math.PI * 2, Math.random() * Math.PI * 2, Math.random() * Math.PI * 2);

    const entity = {
      isDebrisChunk: true,
      mesh,
      health: 10, // one BEAM_DAMAGE (10) laser shot destroys a chunk
      maxHealth: 10,
      alive: true,
      takeDamage() { /* visual churn is unnecessary for small rubble */ },
    };
    this.damageSystem.register(entity);

    this.scene.add(mesh);
    this.chunks.push({
      entity,
      mesh,
      baseScale: mesh.scale.x,
      half,
      age: 0,
      settled: false,
      velocity: new THREE.Vector3(
        (Math.random() - 0.5) * 7,
        2 + Math.random() * 3.5,
        (Math.random() - 0.5) * 7
      ),
      spin: new THREE.Vector3(
        (Math.random() - 0.5) * 16,
        (Math.random() - 0.5) * 16,
        (Math.random() - 0.5) * 16
      ),
    });
    return true;
  }

  /**
   * Remove the chunk at `index` from the scene, the DamageSystem registry and
   * the chunk list. Shared geometry/materials are never disposed.
   * @private
   */
  _removeChunkAt(index) {
    const chunk = this.chunks[index];
    if (!chunk) return;
    this.chunks.splice(index, 1);
    this.scene.remove(chunk.mesh);
    chunk.entity.alive = false;
    this.damageSystem.entities.delete(chunk.entity);
  }
}
