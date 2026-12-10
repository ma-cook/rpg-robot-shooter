/**
 * SharedState — lock-free cross-thread game state.
 *
 * The game state lives in one SharedArrayBuffer that is shared between the
 * renderer thread and the AI Web Worker. The layout is a fixed set of scalar
 * fields at known byte offsets (SAB_LAYOUT). The AI worker writes its own
 * outputs (position, yaw, health, firing flag, target point) and bumps the
 * Int32 version counter with Atomics.store; the renderer polls the version
 * field to know when new AI data has landed — no locks, no postMessage
 * serialization, no allocation in the frame loop.
 *
 * This module has no dependencies (deliberately not even three.js) so it can
 * be imported directly by src/workers/aiWorker.js.
 */

/**
 * Named byte offsets into the shared buffer.
 *
 * [0..3]   Int32   version — monotonic AI data revision (Atomics.store)
 * [4..59]  Float32 x 14 — game fields (see SAB_LAYOUT below)
 * [60..63] padding
 *
 * Total: 64 bytes.
 */
export const SAB_LAYOUT = {
  // Int32 scalar
  VERSION: 0,

  // Float32 fields (each 4 bytes, contiguous starting at byte 4)
  PLAYER_POSITION_X: 4,
  PLAYER_POSITION_Y: 8,
  PLAYER_POSITION_Z: 12,
  PLAYER_YAW: 16,
  PLAYER_HEALTH: 20,

  AI_POSITION_X: 24,
  AI_POSITION_Y: 28,
  AI_POSITION_Z: 32,
  AI_YAW: 36,
  AI_HEALTH: 40,
  AI_FIRING: 44,

  AI_TARGET_X: 48,
  AI_TARGET_Y: 52,
  AI_TARGET_Z: 56,
};

/** Byte size of the shared buffer. */
export const SAB_SIZE = 64;

/** Convenience groupings used by the writer/reader. */
const FLOAT_FIELDS = [
  'PLAYER_POSITION_X',
  'PLAYER_POSITION_Y',
  'PLAYER_POSITION_Z',
  'PLAYER_YAW',
  'PLAYER_HEALTH',
  'AI_POSITION_X',
  'AI_POSITION_Y',
  'AI_POSITION_Z',
  'AI_YAW',
  'AI_HEALTH',
  'AI_FIRING',
  'AI_TARGET_X',
  'AI_TARGET_Y',
  'AI_TARGET_Z',
];

/** Sentinel stored in AI_FIRING while the AI is between shots. */
export const AI_FIRING_OFF = 0;
/** Sentinel stored in AI_FIRING while the AI wants to fire. */
export const AI_FIRING_ON = 1;

/**
 * Allocate the shared buffer and wrap it in a writer/reader pair.
 * @returns {{ buffer: SharedArrayBuffer, writer: SharedStateWriter, reader: SharedStateReader }}
 */
export function createSharedState() {
  const buffer = new SharedArrayBuffer(SAB_SIZE);
  return {
    buffer,
    writer: new SharedStateWriter(buffer),
    reader: new SharedStateReader(buffer),
  };
}

/**
 * Writes game fields into the shared buffer. Int32 fields go through Atomics
 * so concurrent access from the worker stays race-free.
 */
export class SharedStateWriter {
  /**
   * @param {SharedArrayBuffer} buffer
   */
  constructor(buffer) {
    this.float32 = new Float32Array(buffer);
    this.int32 = new Int32Array(buffer);
  }

  /** @param {number} value */
  setVersion(value) {
    Atomics.store(this.int32, SAB_LAYOUT.VERSION >> 2, value | 0);
  }

  /** @param {number} value */
  setPlayerHealth(value) {
    this.float32[SAB_LAYOUT.PLAYER_HEALTH >> 2] = value;
  }

  /** @param {number} value */
  setPlayerYaw(value) {
    this.float32[SAB_LAYOUT.PLAYER_YAW >> 2] = value;
  }

  /**
   * @param {{ x: number, y: number, z: number }} v THREE.Vector3-compatible
   */
  setPlayerPosition(v) {
    const f = this.float32;
    f[SAB_LAYOUT.PLAYER_POSITION_X >> 2] = v.x;
    f[SAB_LAYOUT.PLAYER_POSITION_Y >> 2] = v.y;
    f[SAB_LAYOUT.PLAYER_POSITION_Z >> 2] = v.z;
  }

  /** @param {number} value */
  setAiHealth(value) {
    this.float32[SAB_LAYOUT.AI_HEALTH >> 2] = value;
  }

  /** @param {number} value */
  setAiYaw(value) {
    this.float32[SAB_LAYOUT.AI_YAW >> 2] = value;
  }

  /** @param {number} value 0 = idle, 1 = wants to fire */
  setAiFiring(value) {
    this.float32[SAB_LAYOUT.AI_FIRING >> 2] = value;
  }

  /**
   * @param {{ x: number, y: number, z: number }} v THREE.Vector3-compatible
   */
  setAiPosition(v) {
    const f = this.float32;
    f[SAB_LAYOUT.AI_POSITION_X >> 2] = v.x;
    f[SAB_LAYOUT.AI_POSITION_Y >> 2] = v.y;
    f[SAB_LAYOUT.AI_POSITION_Z >> 2] = v.z;
  }

  /**
   * @param {{ x: number, y: number, z: number }} v THREE.Vector3-compatible
   */
  setAiTarget(v) {
    const f = this.float32;
    f[SAB_LAYOUT.AI_TARGET_X >> 2] = v.x;
    f[SAB_LAYOUT.AI_TARGET_Y >> 2] = v.y;
    f[SAB_LAYOUT.AI_TARGET_Z >> 2] = v.z;
  }
}

/**
 * Reads game fields from the shared buffer. Vector getters write into the
 * caller-supplied target (a THREE.Vector3 or any {x,y,z}) to keep the frame
 * loop allocation-free; they also return the target for convenience.
 */
export class SharedStateReader {
  /**
   * @param {SharedArrayBuffer} buffer
   */
  constructor(buffer) {
    this.float32 = new Float32Array(buffer);
    this.int32 = new Int32Array(buffer);
  }

  /** @returns {number} current AI data revision */
  getVersion() {
    return Atomics.load(this.int32, SAB_LAYOUT.VERSION >> 2);
  }

  /** @returns {number} */
  getPlayerHealth() {
    return this.float32[SAB_LAYOUT.PLAYER_HEALTH >> 2];
  }

  /** @returns {number} */
  getPlayerYaw() {
    return this.float32[SAB_LAYOUT.PLAYER_YAW >> 2];
  }

  /**
   * @param {{ x: number, y: number, z: number }} [target] optional out param
   * @returns {{ x: number, y: number, z: number }} the target, or a fresh object
   */
  getPlayerPosition(target = {}) {
    target.x = this.float32[SAB_LAYOUT.PLAYER_POSITION_X >> 2];
    target.y = this.float32[SAB_LAYOUT.PLAYER_POSITION_Y >> 2];
    target.z = this.float32[SAB_LAYOUT.PLAYER_POSITION_Z >> 2];
    return target;
  }

  /** @returns {number} */
  getAiHealth() {
    return this.float32[SAB_LAYOUT.AI_HEALTH >> 2];
  }

  /** @returns {number} */
  getAiYaw() {
    return this.float32[SAB_LAYOUT.AI_YAW >> 2];
  }

  /** @returns {number} 0 = idle, 1 = wants to fire */
  getAiFiring() {
    return this.float32[SAB_LAYOUT.AI_FIRING >> 2];
  }

  /**
   * @param {{ x: number, y: number, z: number }} [target] optional out param
   * @returns {{ x: number, y: number, z: number }} the target, or a fresh object
   */
  getAiPosition(target = {}) {
    target.x = this.float32[SAB_LAYOUT.AI_POSITION_X >> 2];
    target.y = this.float32[SAB_LAYOUT.AI_POSITION_Y >> 2];
    target.z = this.float32[SAB_LAYOUT.AI_POSITION_Z >> 2];
    return target;
  }

  /**
   * @param {{ x: number, y: number, z: number }} [target] optional out param
   * @returns {{ x: number, y: number, z: number }} the target, or a fresh object
   */
  getAiTarget(target = {}) {
    target.x = this.float32[SAB_LAYOUT.AI_TARGET_X >> 2];
    target.y = this.float32[SAB_LAYOUT.AI_TARGET_Y >> 2];
    target.z = this.float32[SAB_LAYOUT.AI_TARGET_Z >> 2];
    return target;
  }
}

/** Debug helper: dump every field of the shared buffer. */
export function dumpSharedState(reader) {
  const out = { version: reader.getVersion() };
  for (const name of FLOAT_FIELDS) {
    out[name] = reader.float32[SAB_LAYOUT[name] >> 2];
  }
  return out;
}
