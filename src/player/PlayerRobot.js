/**
 * PlayerRobot — the human-controlled mech.
 *
 * Owns the player's kinematic state (position, yaw, health), animates the
 * blocky rig built by RobotFactory, and publishes its state into the
 * SharedArrayBuffer every frame so the AI worker can hunt it.
 *
 * Conventions (mirroring src/robot/RobotFactory.js):
 *   - The robot faces local +Z; `yaw = atan2(dx, dz)` turns it toward (dx, dz).
 *   - Arms aim by rotating their shoulder pivots on X: `rotation.x = -pitch`.
 *   - The walk cycle swings legLeft/legRight on X around the hip.
 *
 * Movement is WASD relative to yaw:
 *   forward = (sin yaw, 0, cos yaw)
 *   right   = forward x up = (-cos yaw, 0, sin yaw)
 * and the resulting position is resolved against the level with
 * `arena.collide(position, ROBOT_RADIUS)`.
 *
 * The primary constructor signature is (scene, writer, damageSystem); the
 * arena is accepted as an optional 4th argument (or assignable afterwards via
 * `playerRobot.arena = arena`) and only used for collision when present.
 */

import * as THREE from '../lib/three.js';
import { buildRobotMesh, ROBOT_RADIUS } from '../robot/RobotFactory.js';

/** Movement speed in world units per second. */
const PLAYER_SPEED = 8;
/** Angular speed of the leg-swing sine wave while walking (rad/s). */
const WALK_CYCLE_SPEED = 10;
/** Peak leg swing angle while walking (radians). */
const WALK_AMPLITUDE = 0.55;
/** How quickly idle legs settle back to standing (higher = snappier). */
const WALK_SETTLE_RATE = 10;
/** Clamp for the arm aim pitch so the arms never fold into the torso. */
const MAX_ARM_PITCH = 1.25;
/** How long the hit flash lasts (seconds). */
const DAMAGE_FLASH_TIME = 0.12;
/** Emissive color the body flashes while damaged. */
const DAMAGE_FLASH_COLOR = 0xff4d4d;

export class PlayerRobot {
  /**
   * @param {THREE.Scene} scene scene the rig is added to
   * @param {import('../core/SharedState.js').SharedStateWriter} writer
   *        publishes position/yaw/health into the SharedArrayBuffer
   * @param {import('../core/DamageSystem.js').DamageSystem|null} damageSystem
   *        this robot registers itself as an entity when the API is present
   * @param {{ collide: (position: THREE.Vector3, radius: number) => THREE.Vector3 }} [arena]
   *        optional level geometry used to clamp movement
   */
  constructor(scene, writer, damageSystem, arena = null) {
    const rig = buildRobotMesh({ color: 0x9aa3b2, accentColor: 0x4da3ff });

    this.mesh = rig.group;
    this.mesh.name = 'playerRobot';
    scene.add(this.mesh);

    // Rig handles: pivots/legs for animation, muzzles for firing (main.js
    // passes these to LaserSystem when the player shoots).
    this.armPivotLeft = rig.armPivotLeft;
    this.armPivotRight = rig.armPivotRight;
    this.legLeft = rig.legLeft;
    this.legRight = rig.legRight;
    this.muzzleLeft = rig.muzzleLeft;
    this.muzzleRight = rig.muzzleRight;

    this.health = 100;
    // South spawn, facing +Z (toward the arena center). main.js may override
    // by assigning position/yaw before the first update().
    this.position = new THREE.Vector3(0, 0, -40);
    this.yaw = 0;

    this.writer = writer;
    this.damageSystem = damageSystem;
    /** @type {{ collide: Function }|null} */
    this.arena = arena;

    // Animation / damage state.
    this._walkPhase = 0;
    this._aimPitch = 0;
    this._flashTimer = 0;
    this._materials = this.mesh.userData.materials; // { body, accent }
    this._bodyEmissiveDefault = this._materials.body.emissive.getHex();
    this._accentEmissiveDefault = this._materials.accent.emissiveIntensity;

    // Register as a DamageSystem entity ({ mesh, health, takeDamage }) so
    // lasers and the HUD can reach this robot through the damage system.
    if (damageSystem && typeof damageSystem.register === 'function') {
      damageSystem.register(this);
    }
  }

  /**
   * Advance the player one frame: aim, move, collide, animate, publish.
   *
   * @param {number} dt seconds since the previous frame
   * @param {import('../core/InputManager.js').InputManager} input
   *        WASD state (forward/back/left/right booleans)
   * @param {{ yaw: number, pitch: number }} aim camera-controller aim state;
   *        aim.yaw turns the whole robot, aim.pitch raises/lowers the arms
   */
  update(dt, input, aim) {
    if (dt <= 0) return;

    // 1. Aiming: the camera controller owns the look angles; the body and
    //    arms follow them.
    if (aim) {
      this.yaw = aim.yaw || 0;
      this._aimPitch = aim.pitch || 0;
    }

    // 2. WASD movement relative to yaw (normalized so diagonals aren't faster).
    const moveX = input ? (input.right ? 1 : 0) - (input.left ? 1 : 0) : 0;
    const moveZ = input ? (input.forward ? 1 : 0) - (input.back ? 1 : 0) : 0;
    const moving = moveX !== 0 || moveZ !== 0;

    if (moving) {
      const len = Math.hypot(moveX, moveZ);
      const sin = Math.sin(this.yaw);
      const cos = Math.cos(this.yaw);
      // forward = (sin, 0, cos); right = forward x up = (-cos, 0, sin)
      const dirX = (sin * moveZ - cos * moveX) / len;
      const dirZ = (cos * moveZ + sin * moveX) / len;
      this.position.x += dirX * PLAYER_SPEED * dt;
      this.position.z += dirZ * PLAYER_SPEED * dt;
    }

    // 3. Resolve collisions against arena walls and obstacle boxes.
    this.position.y = 0;
    if (this.arena) this.arena.collide(this.position, ROBOT_RADIUS);

    // 4. Sync the rig to the simulated state.
    this.mesh.position.copy(this.position);
    this.mesh.rotation.y = this.yaw;

    // 5. Animate: arms track the aim pitch, legs swing while walking.
    const pitch = Math.max(-MAX_ARM_PITCH, Math.min(MAX_ARM_PITCH, this._aimPitch));
    this.armPivotLeft.rotation.x = -pitch;
    this.armPivotRight.rotation.x = -pitch;

    if (moving) {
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

    // 7. Publish state to the SharedArrayBuffer for the AI worker.
    if (this.writer) {
      this.writer.setPlayerPosition(this.position);
      this.writer.setPlayerYaw(this.yaw);
      this.writer.setPlayerHealth(this.health);
    }
  }

  /**
   * Apply damage, flash the mesh, and publish the new health immediately so
   * the AI worker sees it on its next tick.
   * @param {number} amount
   */
  takeDamage(amount) {
    if (this.health <= 0) return;
    this.health = Math.max(0, this.health - amount);
    this._flashTimer = DAMAGE_FLASH_TIME;
    const { body, accent } = this._materials;
    body.emissive.setHex(DAMAGE_FLASH_COLOR);
    body.emissiveIntensity = 1;
    accent.emissiveIntensity = 1.4;
    if (this.writer) this.writer.setPlayerHealth(this.health);
  }

  /** @private Restore the materials to their pre-flash appearance. */
  _restoreMaterials() {
    const { body, accent } = this._materials;
    body.emissive.setHex(this._bodyEmissiveDefault);
    body.emissiveIntensity = 1;
    accent.emissiveIntensity = this._accentEmissiveDefault;
  }
}
