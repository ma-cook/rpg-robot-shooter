/**
 * aiWorker — the AI opponent's brain, running off the main thread.
 *
 * The renderer hands this worker the game's SharedArrayBuffer via
 * postMessage({ type: 'init', buffer }). On a ~33ms tick it:
 *
 *   1. reads the player's position/health and the AI's health from the
 *      shared buffer using the layout constants in src/core/SharedState.js
 *   2. steers toward the player (approach from afar, back off when too
 *      close, orbit at standoff distance) while steering away from the
 *      arena boundary walls
 *   3. takes a shot — raising the AI_FIRING flag — when the player is
 *      within range and the shot cooldown has elapsed
 *   4. writes back its position, yaw, aim target point and firing flag as
 *      plain Float32 fields, then publishes the batch with a monotonic
 *      Atomics.store on the VERSION counter
 *
 * Ordering contract: every Float32 field is written BEFORE the version
 * counter is bumped, so the renderer can treat a changed version as "a
 * complete, consistent snapshot has landed". No locks, no allocation in
 * the tick.
 *
 * This module has no exports — it is only ever loaded as a module worker.
 */

import { SAB_LAYOUT, AI_FIRING_OFF, AI_FIRING_ON } from '../core/SharedState.js';

// --- Tuning constants -------------------------------------------------------

/** Tick period. ~30Hz is plenty for hunt steering; the renderer interpolates. */
const TICK_MS = 33;
/** AI ground speed in world units per second (slightly slower than the player's 8). */
const AI_SPEED = 6.5;
/** Preferred combat distance: hunt until here, then orbit. */
const STANDOFF_DIST = 12;
/** Closer than this, the AI backs away instead of pushing in. */
const TOO_CLOSE_DIST = 7;
/** The AI only takes shots when the player is within this range. */
const FIRE_RANGE = 45;
/** Seconds between AI shots. */
const SHOT_COOLDOWN = 1.1;
/** Height of the aim point above the player's feet (RobotFactory chest center). */
const CHEST_HEIGHT = 2.0;
/** Soft bound: inside this ring the steering force pushes back toward center. */
const BOUND_SOFT = 42;
/**
 * Hard clamp: arena inner wall face (50 - 1/2) minus the robot body radius
 * (0.7) — matches what arena.collide would allow on the main thread.
 */
const BOUND_HARD = 48.8;
/** Seconds spent orbiting one way before the AI flips its strafe direction. */
const STRAFE_FLIP_TIME = 3;

// --- Worker state -----------------------------------------------------------

/** @type {Float32Array|null} view over the shared buffer (after init) */
let floats = null;
/** @type {Int32Array|null} view over the shared buffer (after init) */
let int32 = null;
/** @type {number|null} interval handle */
let timer = null;
/** Timestamp of the previous tick, ms (for real dt). */
let lastTick = 0;
/** Monotonic AI data revision published to the renderer. */
let version = 0;

/** AI kinematic state owned by this worker. */
const pos = { x: 0, y: 0, z: 40 }; // spawns opposite the player's (0, 0, -40)
let yaw = Math.PI; // facing -Z, toward the player spawn
let shotCooldown = 0;
let strafeTimer = 0;
let strafeDir = 1;

const clamp = (v, min, max) => Math.max(min, Math.min(max, v));

// --- Message protocol -------------------------------------------------------

self.onmessage = (event) => {
  const msg = event.data;
  if (!msg || typeof msg !== 'object') return;

  if (msg.type === 'init' && msg.buffer) {
    floats = new Float32Array(msg.buffer);
    int32 = new Int32Array(msg.buffer);
    lastTick = performance.now();
    publish(AI_FIRING_OFF); // land an initial pose so the renderer has something to show
    timer = setInterval(tick, TICK_MS);
  } else if (msg.type === 'stop' && timer !== null) {
    clearInterval(timer);
    timer = null;
  }
};

// --- The brain tick ---------------------------------------------------------

function tick() {
  if (!floats || !int32) return;

  const now = performance.now();
  let dt = (now - lastTick) / 1000;
  lastTick = now;
  if (dt <= 0) return;
  if (dt > 0.2) dt = 0.2; // clamp after long jank so the bot never teleports

  // 1. Read the world from the shared buffer.
  const px = floats[SAB_LAYOUT.PLAYER_POSITION_X >> 2];
  const py = floats[SAB_LAYOUT.PLAYER_POSITION_Y >> 2];
  const pz = floats[SAB_LAYOUT.PLAYER_POSITION_Z >> 2];
  const playerHealth = floats[SAB_LAYOUT.PLAYER_HEALTH >> 2];
  const aiHealth = floats[SAB_LAYOUT.AI_HEALTH >> 2];

  const playerDead = playerHealth <= 0;
  const aiDead = aiHealth <= 0;

  // 2. Hunt steering: move toward the player, hold standoff, avoid bounds.
  if (!aiDead && !playerDead) {
    let dx = px - pos.x;
    let dz = pz - pos.z;
    const dist = Math.hypot(dx, dz) || 1;
    dx /= dist;
    dz /= dist;

    let moveX;
    let moveZ;
    if (dist > STANDOFF_DIST) {
      // Hunt: close the distance.
      moveX = dx;
      moveZ = dz;
    } else if (dist < TOO_CLOSE_DIST) {
      // Too close: back off to keep the guns on target.
      moveX = -dx;
      moveZ = -dz;
    } else {
      // At standoff: strafe sideways around the player.
      strafeTimer += dt;
      if (strafeTimer >= STRAFE_FLIP_TIME) {
        strafeTimer = 0;
        strafeDir = -strafeDir;
      }
      moveX = -dz * strafeDir; // perpendicular to the line of sight
      moveZ = dx * strafeDir;
    }

    // Bounds avoidance: inside the soft ring, the inward push wins outright.
    if (pos.x > BOUND_SOFT) moveX = -1;
    else if (pos.x < -BOUND_SOFT) moveX = 1;
    if (pos.z > BOUND_SOFT) moveZ = -1;
    else if (pos.z < -BOUND_SOFT) moveZ = 1;

    pos.x = clamp(pos.x + moveX * AI_SPEED * dt, -BOUND_HARD, BOUND_HARD);
    pos.z = clamp(pos.z + moveZ * AI_SPEED * dt, -BOUND_HARD, BOUND_HARD);
    pos.y = 0; // ground robot
  }

  // 3. Fire control: shoot while the player is in range and the gun is ready.
  shotCooldown -= dt;
  let firing = AI_FIRING_OFF;
  if (!aiDead && !playerDead && shotCooldown <= 0) {
    const distToPlayer = Math.hypot(px - pos.x, pz - pos.z);
    if (distToPlayer <= FIRE_RANGE) {
      firing = AI_FIRING_ON; // one-tick pulse; AIRobot edge-detects this
      shotCooldown = SHOT_COOLDOWN;
    }
  }

  // 4. Aim: face the player, target point at its chest.
  yaw = Math.atan2(px - pos.x, pz - pos.z);

  // 5. Publish the whole snapshot, then bump the version counter last.
  publish(firing, px, py, pz);
}

/**
 * Write the AI snapshot into the shared buffer and publish it with
 * Atomics.store on the version counter (always last).
 * @param {number} firing AI_FIRING_OFF or AI_FIRING_ON
 * @param {number} [px] player x (target tracking); read from buffer when omitted
 * @param {number} [py] player y
 * @param {number} [pz] player z
 */
function publish(firing, px, py, pz) {
  if (!floats || !int32) return;
  if (px === undefined) {
    px = floats[SAB_LAYOUT.PLAYER_POSITION_X >> 2];
    py = floats[SAB_LAYOUT.PLAYER_POSITION_Y >> 2];
    pz = floats[SAB_LAYOUT.PLAYER_POSITION_Z >> 2];
  }

  floats[SAB_LAYOUT.AI_POSITION_X >> 2] = pos.x;
  floats[SAB_LAYOUT.AI_POSITION_Y >> 2] = pos.y;
  floats[SAB_LAYOUT.AI_POSITION_Z >> 2] = pos.z;
  floats[SAB_LAYOUT.AI_YAW >> 2] = yaw;
  floats[SAB_LAYOUT.AI_FIRING >> 2] = firing;
  floats[SAB_LAYOUT.AI_TARGET_X >> 2] = px;
  floats[SAB_LAYOUT.AI_TARGET_Y >> 2] = py + CHEST_HEIGHT;
  floats[SAB_LAYOUT.AI_TARGET_Z >> 2] = pz;

  Atomics.store(int32, SAB_LAYOUT.VERSION >> 2, ++version);
}
