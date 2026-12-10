/**
 * InputManager — keyboard + mouse input for the FPS controls.
 *
 * Tracks:
 *  - WASD movement (keydown/keyup on document, matched by KeyboardEvent.code)
 *  - left mouse button fire (mousedown on the canvas, mouseup on document so
 *    the button can never get stuck if released outside the canvas)
 *  - pointer lock (canvas click requests it; state tracked from the
 *    pointerlockchange event)
 *  - accumulated mouse deltas, drained once per frame via consumeMouseDelta()
 *
 * Usage:
 *   const input = new InputManager();
 *   input.attach(renderer.domElement);
 *   // each frame:
 *   const { dx, dy } = input.consumeMouseDelta();
 *   if (input.fire) { ... }
 */

/** Keys that map to movement, by KeyboardEvent.code. */
const MOVE_KEYS = {
  KeyW: 'forward',
  KeyS: 'back',
  KeyA: 'left',
  KeyD: 'right',
};

export class InputManager {
  constructor() {
    /** @type {boolean} W held */
    this.forward = false;
    /** @type {boolean} S held */
    this.back = false;
    /** @type {boolean} A held */
    this.left = false;
    /** @type {boolean} D held */
    this.right = false;
    /** @type {boolean} left mouse button held while pointer is locked */
    this.fire = false;
    /** @type {boolean} true while the canvas owns the pointer (pointer lock) */
    this.pointerLocked = false;

    /** @type {HTMLCanvasElement|null} canvas passed to attach() */
    this.canvas = null;

    /** Accumulated mouse movement since the last consumeMouseDelta() call. */
    this._dx = 0;
    this._dy = 0;

    // Pre-bound handlers so detach() can remove exactly what attach() added.
    this._onKeyDown = (e) => this._handleKey(e, true);
    this._onKeyUp = (e) => this._handleKey(e, false);
    this._onMouseDown = (e) => this._handleMouseDown(e);
    this._onMouseUp = (e) => this._handleMouseUp(e);
    this._onMouseMove = (e) => this._handleMouseMove(e);
    this._onPointerLockChange = () => this._handlePointerLockChange();
    this._onCanvasClick = () => this._handleCanvasClick();
    this._onBlur = () => this._reset();
  }

  /**
   * Register all DOM listeners. Call once after the renderer canvas exists.
   * @param {HTMLCanvasElement} canvas the WebGL canvas that receives the mouse
   */
  attach(canvas) {
    this.canvas = canvas;
    document.addEventListener('keydown', this._onKeyDown);
    document.addEventListener('keyup', this._onKeyUp);
    canvas.addEventListener('mousedown', this._onMouseDown);
    document.addEventListener('mouseup', this._onMouseUp);
    document.addEventListener('mousemove', this._onMouseMove);
    document.addEventListener('pointerlockchange', this._onPointerLockChange);
    canvas.addEventListener('click', this._onCanvasClick);
    window.addEventListener('blur', this._onBlur);
  }

  /** Remove every listener registered by attach(). */
  detach() {
    const canvas = this.canvas;
    if (canvas) {
      canvas.removeEventListener('mousedown', this._onMouseDown);
      canvas.removeEventListener('click', this._onCanvasClick);
    }
    document.removeEventListener('keydown', this._onKeyDown);
    document.removeEventListener('keyup', this._onKeyUp);
    document.removeEventListener('mouseup', this._onMouseUp);
    document.removeEventListener('mousemove', this._onMouseMove);
    document.removeEventListener('pointerlockchange', this._onPointerLockChange);
    window.removeEventListener('blur', this._onBlur);
    this.canvas = null;
    this._reset();
  }

  /**
   * Drain the accumulated mouse movement since the previous call. Call exactly
   * once per frame (typically from the camera controller).
   * @returns {{ dx: number, dy: number }} pixels moved since the last call
   */
  consumeMouseDelta() {
    const delta = { dx: this._dx, dy: this._dy };
    this._dx = 0;
    this._dy = 0;
    return delta;
  }

  /**
   * Exit pointer lock (e.g. when the game ends). No-op if not locked.
   */
  releasePointerLock() {
    if (this.pointerLocked && document.pointerLockElement) {
      document.exitPointerLock();
    }
  }

  /** @private */
  _handleKey(event, down) {
    const action = MOVE_KEYS[event.code];
    if (!action) return;
    // Keep WASD from scrolling/triggering browser shortcuts.
    event.preventDefault();
    this[action] = down;
  }

  /** @private */
  _handleMouseDown(event) {
    if (event.button !== 0) return;
    // Only treat as "fire" when already locked: the very click that requests
    // pointer lock (this.pointerLocked still false) must not shoot.
    if (this.pointerLocked) {
      this.fire = true;
    }
  }

  /** @private */
  _handleMouseUp(event) {
    if (event.button !== 0) return;
    this.fire = false;
  }

  /** @private */
  _handleMouseMove(event) {
    if (!this.pointerLocked) return;
    // movementX/movementY are deltas since the previous mousemove event.
    this._dx += event.movementX || 0;
    this._dy += event.movementY || 0;
  }

  /** @private */
  _handlePointerLockChange() {
    this.pointerLocked = document.pointerLockElement === this.canvas;
    if (!this.pointerLocked) {
      // Losing lock (Esc) must not leave the trigger held down.
      this.fire = false;
      this._dx = 0;
      this._dy = 0;
    }
  }

  /** @private */
  _handleCanvasClick() {
    if (!this.pointerLocked && this.canvas && this.canvas.requestPointerLock) {
      this.canvas.requestPointerLock();
    }
  }

  /**
   * Clear every pressed key/button and pending mouse movement (window blur,
   * pointer-lock loss, detach).
   * @private
   */
  _reset() {
    this.forward = false;
    this.back = false;
    this.left = false;
    this.right = false;
    this.fire = false;
    this._dx = 0;
    this._dy = 0;
  }
}
