/**
 * CameraController — pointer-lock FPS/third-person camera and aim raycasting.
 *
 * Owns the look angles (yaw/pitch) driven by InputManager's accumulated mouse
 * deltas while the pointer is locked, and toggles between first-person and
 * third-person view with KeyV.
 *
 * Each update(dt):
 *   1. drains the mouse deltas and integrates yaw/pitch,
 *   2. positions the camera at the robot's head (first person, using
 *      ROBOT_EYE_HEIGHT) or behind and above it (third person),
 *   3. raycasts from the camera through the screen center against the arena
 *      obstacles and the AI robot mesh to compute the aim point.
 *
 * Conventions (mirroring src/robot/RobotFactory.js / PlayerRobot.js):
 *   - yaw = atan2(dx, dz): the robot faces local +Z, so yaw 0 looks toward +Z.
 *   - aimDirection = (sin(yaw)·cos(pitch), sin(pitch), cos(yaw)·cos(pitch)).
 *
 * Exposed state: { yaw, pitch, aimPoint, aimDirection, firstPerson }.
 */

import * as THREE from '../lib/three.js';
import { ROBOT_EYE_HEIGHT } from '../robot/RobotFactory.js';

/** Mouse sensitivity: radians of look rotation per pixel of mouse movement. */
const LOOK_SENSITIVITY = 0.0022;
/** Clamp for pitch so the camera can never flip over. */
const MAX_PITCH = Math.PI / 2 - 0.05;
/** Third-person orbit: distance behind the robot and height above it. */
const THIRD_PERSON_DISTANCE = 7;
const THIRD_PERSON_HEIGHT = 3.2;
/** Upward offset of the third-person look target from the robot origin. */
const THIRD_PERSON_LOOK_HEIGHT = 2.4;

/** Key that toggles first-person / third-person view. */
const VIEW_TOGGLE_KEY = 'KeyV';

export class CameraController {
  /**
   * @param {THREE.PerspectiveCamera} camera the scene camera (moved each frame)
   * @param {HTMLElement} domElement element that receives keydown for the
   *        KeyV view toggle (pass the canvas or window)
   * @param {import('./PlayerRobot.js').PlayerRobot} playerRobot robot the
   *        camera follows; must expose .position and .mesh
   * @param {import('../core/InputManager.js').InputManager} inputManager
   *        source of pointer-lock mouse deltas (consumeMouseDelta())
   * @param {{ obstacles?: THREE.Mesh[] }} [arena] level geometry whose
   *        obstacles block the aim raycast
   * @param {THREE.Object3D|null} [targetMesh] opposing robot mesh the aim
   *        raycast should also hit (used for hitEnemy detection)
   */
  constructor(camera, domElement, playerRobot, inputManager = null, arena = null, targetMesh = null) {
    this.camera = camera;
    this.domElement = domElement;
    this.playerRobot = playerRobot;
    this.inputManager = inputManager;

    /** @type {THREE.Mesh[]} meshes the aim raycast is tested against */
    this.obstacles = arena && Array.isArray(arena.obstacles) ? arena.obstacles : [];
    /** @type {THREE.Object3D|null} AI robot mesh included in the aim raycast */
    this.targetMesh = targetMesh || null;

    /** Look angles (radians). yaw 0 faces +Z, matching the robot rig. */
    this.yaw = playerRobot ? playerRobot.yaw || 0 : 0;
    this.pitch = 0;

    /** true = camera inside the robot's head, false = orbiting behind it. */
    this.firstPerson = true;

    /** @type {THREE.Vector3} world point the crosshair is over (last raycast) */
    this.aimPoint = new THREE.Vector3(0, ROBOT_EYE_HEIGHT, 10);
    /** @type {THREE.Vector3} unit vector from the eye toward the aim point */
    this.aimDirection = new THREE.Vector3(0, 0, 1);

    /** true when the current aim raycast hit the AI robot before anything else */
    this.hitEnemy = false;

    this._raycaster = new THREE.Raycaster();
    /** Screen-center NDC coordinates for the aim raycast. */
    this._center = new THREE.Vector2(0, 0);

    // Scratch vectors to avoid per-frame allocation.
    this._eyePosition = new THREE.Vector3();
    this._cameraTarget = new THREE.Vector3();
    this._desiredPosition = new THREE.Vector3();

    this._onKeyDown = (event) => this._handleKeyDown(event);
    domElement.addEventListener('keydown', this._onKeyDown);
  }

  /**
   * Advance the camera one frame: read input, integrate look angles, place
   * the camera, then raycast to refresh aimPoint/aimDirection/hitEnemy.
   *
   * @param {number} dt seconds since the previous frame (unused for look —
   *        mouse deltas are already per-event; kept for interface parity)
   */
  update(dt) {
    // 1. Integrate pointer-lock mouse deltas into the look angles.
    if (this.inputManager) {
      const { dx, dy } = this.inputManager.consumeMouseDelta();
      if (dx !== 0 || dy !== 0) {
        // Moving the mouse right (dx > 0) turns right: yaw decreases because
        // yaw = atan2(dx, dz) grows counter-clockwise when seen from above.
        this.yaw -= dx * LOOK_SENSITIVITY;
        // Moving the mouse up (dy < 0) looks up: pitch increases.
        this.pitch -= dy * LOOK_SENSITIVITY;
        this.pitch = Math.max(-MAX_PITCH, Math.min(MAX_PITCH, this.pitch));

        // Wrap yaw into [-PI, PI] to keep it stable over long sessions.
        if (this.yaw > Math.PI) this.yaw -= Math.PI * 2;
        else if (this.yaw < -Math.PI) this.yaw += Math.PI * 2;
      }
    }

    // 2. Place the camera.
    const robot = this.playerRobot;
    if (robot) {
      // First person sits inside the rig's head, so the robot's own boxes
      // (visor, chest plate, arms) would fill the view like a wall — hide the
      // body while the camera is in the head. Raycasters ignore
      // Object3D.visible (they gate on layers only), so enemy lasers still
      // hit the player while the rig is hidden.
      if (robot.mesh) robot.mesh.visible = !this.firstPerson;

      this._eyePosition.copy(robot.position);
      this._eyePosition.y += ROBOT_EYE_HEIGHT;

      if (this.firstPerson) {
        this.camera.position.copy(this._eyePosition);
        // Look along the FRESH yaw/pitch: building the target from
        // this.aimDirection would feed the camera its own previous-frame
        // ray direction (refreshed below by _updateAim), freezing the
        // orientation so mouse look never turned the view.
        const cosPitch = Math.cos(this.pitch);
        this._cameraTarget.set(
          this._eyePosition.x + Math.sin(this.yaw) * cosPitch,
          this._eyePosition.y + Math.sin(this.pitch),
          this._eyePosition.z + Math.cos(this.yaw) * cosPitch
        );
        this.camera.lookAt(this._cameraTarget);
      } else {
        // Orbit behind and above the robot, looking at its head.
        const back = this._desiredPosition.set(
          -Math.sin(this.yaw) * Math.cos(this.pitch),
          0,
          -Math.cos(this.yaw) * Math.cos(this.pitch)
        );
        this.camera.position
          .copy(this._eyePosition)
          .addScaledVector(back, THIRD_PERSON_DISTANCE);
        this.camera.position.y = this._eyePosition.y + THIRD_PERSON_HEIGHT;
        this._cameraTarget.copy(robot.position);
        this._cameraTarget.y += THIRD_PERSON_LOOK_HEIGHT;
        this.camera.lookAt(this._cameraTarget);
      }
    }

    // 3. Raycast from the camera through the screen center to find the aim
    //    point. In third person this ray starts at the orbiting camera, so
    //    the lasers still converge on whatever is under the crosshair.
    this._updateAim();
  }

  /** @private Refresh aimPoint/aimDirection/hitEnemy via a center-screen raycast. */
  _updateAim() {
    // Fallback direction from the look angles, used when the ray hits nothing.
    const cosPitch = Math.cos(this.pitch);
    this.aimDirection
      .set(Math.sin(this.yaw) * cosPitch, Math.sin(this.pitch), Math.cos(this.yaw) * cosPitch)
      .normalize();

    this._raycaster.setFromCamera(this._center, this.camera);
    const rayDirection = this._raycaster.ray.direction;

    // Build the hit list: level obstacles plus the AI robot mesh (and its
    // children, so arms/head register hits too).
    const targets = this.obstacles.slice();
    let hitEnemy = false;
    if (this.targetMesh) {
      targets.push(this.targetMesh);
    }

    const hits = targets.length > 0 ? this._raycaster.intersectObjects(targets, true) : [];
    if (hits.length > 0) {
      const first = hits[0];
      // Ignore hits with the player's own robot (its body can sit between the
      // third-person camera and the crosshair).
      if (this.playerRobot && this.playerRobot.mesh && this._containsObject(first.object, this.playerRobot.mesh)) {
        if (hits.length > 1) {
          this.aimPoint.copy(hits[1].point);
          hitEnemy = this.targetMesh
            ? this._containsObject(hits[1].object, this.targetMesh)
            : false;
        } else {
          // Only the player body was hit: aim far along the look direction.
          this.aimPoint.copy(first.point).addScaledVector(rayDirection, 0.001);
        }
      } else {
        this.aimPoint.copy(first.point);
        hitEnemy = this.targetMesh
          ? this._containsObject(first.object, this.targetMesh)
          : false;
      }
      this.aimDirection.copy(rayDirection).normalize();
    } else {
      // Nothing in reach: aim 60 units out along the look direction.
      this.aimPoint.copy(this.camera.position).addScaledVector(this.aimDirection, 60);
      hitEnemy = false;
    }

    this.hitEnemy = hitEnemy;
  }

  /**
   * @private True when `object` is `root` or one of its descendants.
   * @param {THREE.Object3D} object
   * @param {THREE.Object3D} root
   * @returns {boolean}
   */
  _containsObject(object, root) {
    let current = object;
    while (current) {
      if (current === root) return true;
      current = current.parent;
    }
    return false;
  }

  /**
   * @private KeyV toggles first/third person. Other keys are ignored.
   * @param {KeyboardEvent} event
   */
  _handleKeyDown(event) {
    if (event.code !== VIEW_TOGGLE_KEY) return;
    this.firstPerson = !this.firstPerson;
  }

  /** Remove the KeyV listener registered in the constructor. */
  dispose() {
    this.domElement.removeEventListener('keydown', this._onKeyDown);
  }
}
