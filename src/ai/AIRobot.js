/**
 * AIRobot — the AI opponent, renderer-thread half.
 *
 * Pairs with src/workers/aiWorker.js: the worker owns the AI's simulated
 * state (hunt steering, fire control) and publishes position/yaw/target/
 * firing into the SharedArrayBuffer with a monotonic Atomics version
 * counter. This class:
 *
 *   - spawns the module worker and hands it the shared buffer
 *   - update(dt) polls the version counter, and when new data has landed
 *     interpolates the mesh toward the worker-written position/yaw, aims
 *     the arms at the worker-written target point, and animates the walk
 *     cycle from the observed movement
 *   - when the worker raises the AI_FIRING flag (a one-tick pulse per
 *     shot), invokes every callback registered via onFire(cb). Callbacks
 *     receive { muzzleLeft, muzzleRight, aimPoint, source } — exactly the
 *     argument shape of LaserSystem.fire — so main.js can simply do
 *     `aiRobot.onFire((shot) => laserSystem.fire(shot))`.
 *
 * takeDamage(amount) is the visual hit response (red flash). The health
 * decrement itself is owned by DamageSystem.applyDamage, which calls this
 * hook after subtracting — so hits are never applied twice. The current
 * health is mirrored into the buffer via the shared writer on change so
 * the worker sees its own death on its next tick.
 *
 * Conventions (mirroring src/robot/RobotFactory.js):
 *   - The robot faces local +Z; `yaw = atan2(dx, dz)` turns it toward (dx, dz).
 *   - Arms aim by rotating their shoulder pivots on X: `rotation.x = -pitch`.
 *   - The walk cycle swings legLeft/legRight on X around the hip.
 */

import * as THREE from '../lib/three.js';
import { buildRobotMesh } from '../robot/RobotFactory.js';
import { AI_FIRING_ON } from '../core/SharedState.js';

/** AI starting health. */
const AI_HEALTH = 80;

/** How quickly the mesh eases toward the worker's position (higher = tighter). */
const INTERP_RATE = 10;
/** How quickly the mesh eases toward the worker's yaw. */
const YAW_INTERP_RATE = 12;

/** Angular speed of the leg-swing sine wave while moving (rad/s). */
const WALK_CYCLE_SPEED = 10;
/** Peak leg swing angle while walking (radians). */
const WALK_AMPLITUDE = 0.55;
/** How quickly idle legs settle back to standing (higher = snappier). */
const WALK_SETTLE_RATE = 10;
/** Per-frame mesh movement below this counts as standing still. */
const WALK_MOVE_EPSILON = 0.001;

/** Clamp for the arm aim pitch so the arms never fold into the torso. */
const MAX_ARM_PITCH = 1.25;
/** Height of the shoulder pivots above the group origin (RobotFactory). */
const SHOULDER_HEIGHT = 2.4;
/** Aim height used before the worker's first target snapshot lands. */
const CHEST_AIM_HEIGHT_DEFAULT = 2;

/** How long the hit flash lasts (seconds). */
const DAMAGE_FLASH_TIME = 0.12;
/** Emissive color the body flashes while damaged. */
const DAMAGE_FLASH_COLOR = 0xff4d4d;

export class AIRobot {
  /**
   * @param {THREE.Scene} scene scene the rig is added to
   * @param {{ buffer: SharedArrayBuffer, writer: object, reader: object }} sharedState
   *        the object returned by createSharedState(); the buffer is handed
   *        to the worker, the reader is polled every update, and the writer
   *        (optional) mirrors this robot's health back to the worker
   * @param {import('../core/DamageSystem.js').DamageSystem|null} damageSystem
   *        this robot registers itself as an entity when the API is present
   */
  constructor(scene, sharedState, damageSystem) {
    if (!scene) throw new Error('AIRobot requires a THREE.Scene.');
    if (!sharedState || !sharedState.buffer || !sharedState.reader) {
      throw new Error('AIRobot requires a shared state exposing { buffer, reader }.');
    }

    const rig = buildRobotMesh({ color: 0xa85555, accentColor: 0xff4d4d });

    this.mesh = rig.group;
    this.mesh.name = 'aiRobot';
    // North spawn, facing -Z toward the player spawn — matches the worker's
    // initial state so there is no visible jump when the first snapshot lands.
    this.mesh.position.set(0, 0, 40);
    this.mesh.rotation.y = Math.PI;
    scene.add(this.mesh);

    // Rig handles: pivots/legs for animation, muzzles for firing (main.js
    // can also pass these to LaserSystem directly if it prefers).
    this.armPivotLeft = rig.armPivotLeft;
    this.armPivotRight = rig.armPivotRight;
    this.legLeft = rig.legLeft;
    this.legRight = rig.legRight;
    this.muzzleLeft = rig.muzzleLeft;
    this.muzzleRight = rig.muzzleRight;

    this.health = AI_HEALTH;

    this.sharedState = sharedState;
    this.reader = sharedState.reader;
    /** @type {object|null} writer half; may be absent in headless tests */
    this.writer = sharedState.writer || null;
    this.damageSystem = damageSystem;

    // --- AI brain worker ----------------------------------------------------
    this._worker = new Worker(new URL('../workers/aiWorker.js', import.meta.url), {
      type: 'module',
    });
    // A worker that fails to load otherwise dies without a trace; surface it.
    this._worker.onerror = (event) => {
      console.error('AIRobot worker failed:', event.message || 'unknown error', `(${event.filename}:${event.lineno})`);
    };
    this._worker.postMessage({ type: 'init', buffer: sharedState.buffer });

    // Latest worker-published state (interpolation targets).
    this._targetPos = new THREE.Vector3(0, 0, 40);
    this._targetYaw = Math.PI;
    // The worker's first publish stores version 1; only trust versions > 0
    // so the zeroed pre-init buffer is never read as a snapshot.
    this._lastVersion = 0;

    // Scratch state (reused; the aim target is read into, the fire point
    // handed out per shot — shots are infrequent so one Vector3 is plenty).
    this._aimTarget = new THREE.Vector3(0, CHEST_AIM_HEIGHT_DEFAULT, 0);
    this._fireShot = null;

    // Animation / damage state.
    this._walkPhase = 0;
    this._flashTimer = 0;
    this._materials = this.mesh.userData.materials; // { body, accent }
    this._bodyEmissiveDefault = this._materials.body.emissive.getHex();
    this._accentEmissiveDefault = this._materials.accent.emissiveIntensity;

    // Seed the buffer with the spawn health: the worker treats
    // AI_HEALTH <= 0 as dead, and the zero-initialized buffer would
    // otherwise make it skip hunting and firing from its very first tick.
    if (this.writer) this.writer.setAiHealth(this.health);
    this._publishedHealth = this.health;

    /** @type {Array<Function>} callbacks fired when the worker raises AI_FIRING */
    this._fireCallbacks = [];

    // Register as a DamageSystem entity ({ mesh, health, takeDamage }) so
    // lasers can hit this robot and the HUD can read its health.
    if (damageSystem && typeof damageSystem.register === 'function') {
      damageSystem.register(this);
    }
  }

  /**
   * Register a callback fired whenever the worker pulses the AI_FIRING flag.
   * The callback receives { muzzleLeft, muzzleRight, aimPoint, source }, the
   * exact argument shape of LaserSystem.fire.
   * @param {(shot: { muzzleLeft: THREE.Object3D, muzzleRight: THREE.Object3D, aimPoint: THREE.Vector3, source: AIRobot }) => void} cb
   * @returns {AIRobot} this, for chaining
   */
  onFire(cb) {
    if (typeof cb === 'function') this._fireCallbacks.push(cb);
    return this;
  }

  /**
   * Advance the AI one frame: poll the worker's snapshot, interpolate the
   * rig toward it, aim the arms at the target point, animate the legs, and
   * fire the onFire callbacks when the worker raised its firing flag.
   * @param {number} dt seconds since the previous frame
   */
  update(dt) {
    if (dt <= 0) return;

    // 1. Consume any new snapshot from the worker (may trigger onFire).
    this._pollWorkerState();

    // 2. Interpolate position toward the worker-written position.
    const alpha = 1 - Math.exp(-INTERP_RATE * dt);
    const prevX = this.mesh.position.x;
    const prevZ = this.mesh.position.z;
    this.mesh.position.x += (this._targetPos.x - this.mesh.position.x) * alpha;
    this.mesh.position.y += (this._targetPos.y - this.mesh.position.y) * alpha;
    this.mesh.position.z += (this._targetPos.z - this.mesh.position.z) * alpha;

    // 3. Interpolate yaw along the shortest arc (worker yaw wraps at ±PI).
    let dyaw = this._targetYaw - this.mesh.rotation.y;
    dyaw = Math.atan2(Math.sin(dyaw), Math.cos(dyaw));
    this.mesh.rotation.y += dyaw * (1 - Math.exp(-YAW_INTERP_RATE * dt));

    // 4. Aim: raise/lower the arms so the muzzles track the target point.
    const dx = this._aimTarget.x - this.mesh.position.x;
    const dz = this._aimTarget.z - this.mesh.position.z;
    const dy = this._aimTarget.y - SHOULDER_HEIGHT;
    const pitch = Math.max(-MAX_ARM_PITCH, Math.min(MAX_ARM_PITCH, Math.atan2(dy, Math.hypot(dx, dz))));
    this.armPivotLeft.rotation.x = -pitch;
    this.armPivotRight.rotation.x = -pitch;

    // 5. Animate: legs swing while the interpolation is actually moving.
    const moved = Math.hypot(this.mesh.position.x - prevX, this.mesh.position.z - prevZ);
    if (moved > WALK_MOVE_EPSILON) {
      this._walkPhase += dt * WALK_CYCLE_SPEED;
      const swing = Math.sin(this._walkPhase) * WALK_AMPLITUDE;
      this.legLeft.rotation.x = swing;
      this.legRight.rotation.x = -swing;
    } else {
      // Settle back to a standing pose, frame-rate independent.
      const settle = 1 - Math.exp(-WALK_SETTLE_RATE * dt);
      this.legLeft.rotation.x += -this.legLeft.rotation.x * settle;
      this.legRight.rotation.x += -this.legRight.rotation.x * settle;
    }

    // 6. Damage flash decay.
    if (this._flashTimer > 0) {
      this._flashTimer -= dt;
      if (this._flashTimer <= 0) this._restoreMaterials();
    }

    // 7. Mirror health into the buffer so the worker stops hunting once dead.
    if (this.writer && this.health !== this._publishedHealth) {
      this._publishedHealth = this.health;
      this.writer.setAiHealth(this.health);
    }
  }

  /**
   * Visual hit response. DamageSystem.applyDamage owns the health decrement
   * and calls this hook afterwards, so damage is applied exactly once per hit.
   * @param {number} amount damage dealt (used only to ignore no-ops)
   * @param {THREE.Vector3} [hitPoint] unused; kept for DamageSystem compatibility
   */
  takeDamage(amount) {
    const dmg = Math.max(0, Number(amount) || 0);
    if (dmg <= 0 || this.health <= 0) return;

    this._flashTimer = DAMAGE_FLASH_TIME;
    const { body, accent } = this._materials;
    body.emissive.setHex(DAMAGE_FLASH_COLOR);
    body.emissiveIntensity = 1;
    accent.emissiveIntensity = 1.4;
  }

  /**
   * Stop the worker and release GPU resources (desktop apps should call this
   * when tearing the match down so the AI thread never outlives the game).
   */
  dispose() {
    try {
      this._worker.postMessage({ type: 'stop' });
      this._worker.terminate();
    } catch {
      // Worker already gone — nothing to clean up.
    }
    this.mesh.traverse((object) => {
      if (object.geometry) object.geometry.dispose();
      if (object.material) {
        for (const material of Array.isArray(object.material) ? object.material : [object.material]) {
          material.dispose();
        }
      }
    });
    if (this.mesh.parent) this.mesh.parent.remove(this.mesh);
  }

  /**
   * Read the worker's latest publish. A changed version counter means a
   * complete snapshot (position, yaw, target, firing) has landed — consume
   * it as a unit. The firing flag is a one-tick pulse, so it is acted on
   * exactly once per shot, on the frame its snapshot arrives.
   * @private
   */
  _pollWorkerState() {
    const version = this.reader.getVersion();
    if (version === this._lastVersion || version <= 0) return;
    this._lastVersion = version;

    this.reader.getAiPosition(this._targetPos);
    this._targetYaw = this.reader.getAiYaw();
    this.reader.getAiTarget(this._aimTarget);

    if (this.reader.getAiFiring() === AI_FIRING_ON && this.health > 0) {
      this._fire();
    }
  }

  /**
   * Invoke the registered onFire callbacks with a LaserSystem.fire-shaped
   * argument object. Callback failures are logged, never fatal: one bad
   * listener must not stop the others (or the game) from running.
   * @private
   */
  _fire() {
    if (this._fireCallbacks.length === 0) return;

    const shot = {
      muzzleLeft: this.muzzleLeft,
      muzzleRight: this.muzzleRight,
      aimPoint: this._aimTarget.clone(),
      source: this,
    };
    for (const cb of this._fireCallbacks) {
      try {
        cb(shot);
      } catch (err) {
        console.error('AIRobot fire callback failed:', err);
      }
    }
  }

  /** @private Restore the materials to their pre-flash appearance. */
  _restoreMaterials() {
    const { body, accent } = this._materials;
    body.emissive.setHex(this._bodyEmissiveDefault);
    body.emissiveIntensity = 1;
    accent.emissiveIntensity = this._accentEmissiveDefault;
  }
}
