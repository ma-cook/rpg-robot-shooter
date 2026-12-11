/**
 * RobotFactory — builds the blocky humanoid robot mesh shared by the player
 * robot and the AI opponent.
 *
 * buildRobotMesh({ color, accentColor }) assembles a mech from boxes:
 *
 *   - torso: 1.4 x 1.2 x 0.8 box standing on the hips
 *   - head:  0.6 box with an accent visor on the front face
 *   - armPivotLeft / armPivotRight: Object3D pivots at the shoulders, each
 *     holding an arm box pointing forward and a muzzle Object3D at the barrel
 *     tip. Rotating a pivot on its X axis raises/lowers that arm for aiming.
 *   - legLeft / legRight: leg boxes whose geometry is translated so the mesh
 *     origin sits at the hip — rotating on X swings the whole leg around the
 *     hip for a walk cycle.
 *
 * Conventions the rest of the game relies on:
 *
 *   Facing — the robot faces local +Z. With `group.rotation.y = yaw` the
 *   robot looks along (sin(yaw), 0, cos(yaw)), so `yaw = atan2(dx, dz)` turns
 *   it toward the direction (dx, dz).
 *
 *   Aiming — the arms point along +Z when `armPivot.rotation.x === 0`, and
 *   positive X rotation tilts them downward, so
 *   `armPivot.rotation.x = -pitch` aims up by `pitch` radians.
 *
 *   Walk cycle — swing the legs with
 *   `legLeft.rotation.x = sin(phase) * amplitude` and the opposite sign on
 *   legRight; both rotate around the hip.
 *
 * The returned group's origin is at ground level between the feet, so
 * `group.position.set(x, 0, z)` plants the robot on the arena floor. Every
 * robot gets its own material instances (no sharing between robots), stored
 * on `group.userData.materials` so damage-flash effects can tint them.
 */

import * as THREE from '../lib/three.js';

/** Body radius used for arena collision: arena.collide(position, ROBOT_RADIUS). */
export const ROBOT_RADIUS = 0.7;

/** Height of the head/eyes above the group origin (first-person camera height). */
export const ROBOT_EYE_HEIGHT = 2.9;

/** Distance from a shoulder pivot to the muzzle tip, along the arm. */
export const ROBOT_MUZZLE_REACH = 1.18;

// --- Skeleton dimensions (module-private) -----------------------------------

/** Hip height: leg length from hip pivot to the sole. */
const LEG_HEIGHT = 1.4;
/** Half the distance between the two legs. */
const LEG_OFFSET_X = 0.35;
const LEG_SIZE = { w: 0.45, d: 0.45 };

const TORSO_SIZE = { w: 1.4, h: 1.2, d: 0.8 };
const HEAD_SIZE = 0.6;

const ARM_SIZE = { w: 0.28, h: 0.28, len: 1.0 };
const BARREL_LENGTH = 0.18;
/** Shoulder pivot placement: outside the torso edge, near the torso top. */
const SHOULDER_X = (TORSO_SIZE.w + ARM_SIZE.w) / 2;
const SHOULDER_Y = 2.4;
const SHOULDER_Z = 0.2;

/**
 * Build a complete robot and attach it to nothing (callers add it to their
 * scene). Fresh geometries/materials are created per robot so two robots can
 * be tinted/flashed independently.
 *
 * @param {{ color?: number|string, accentColor?: number|string }} [options]
 * @returns {{
 *   group: THREE.Group,
 *   armPivotLeft: THREE.Object3D,
 *   armPivotRight: THREE.Object3D,
 *   legLeft: THREE.Mesh,
 *   legRight: THREE.Mesh,
 *   muzzleLeft: THREE.Object3D,
 *   muzzleRight: THREE.Object3D,
 * }}
 */
export function buildRobotMesh({ color = 0x9aa3b2, accentColor = 0x4da3ff } = {}) {
  const bodyMaterial = new THREE.MeshStandardMaterial({
    color: new THREE.Color(color),
    roughness: 0.55,
    metalness: 0.35,
  });
  const accentMaterial = new THREE.MeshStandardMaterial({
    color: new THREE.Color(accentColor),
    emissive: new THREE.Color(accentColor),
    emissiveIntensity: 0.35,
    roughness: 0.4,
    metalness: 0.2,
  });

  const group = new THREE.Group();

  // Shared per-robot geometries: legs mirror each other, so do the arms.
  const legGeometry = new THREE.BoxGeometry(LEG_SIZE.w, LEG_HEIGHT, LEG_SIZE.d);
  legGeometry.translate(0, -LEG_HEIGHT / 2, 0); // origin at the hip, leg hangs down
  const footGeometry = new THREE.BoxGeometry(0.5, 0.2, 0.75);
  const torsoGeometry = new THREE.BoxGeometry(TORSO_SIZE.w, TORSO_SIZE.h, TORSO_SIZE.d);
  const headGeometry = new THREE.BoxGeometry(HEAD_SIZE, HEAD_SIZE, HEAD_SIZE);
  const visorGeometry = new THREE.BoxGeometry(0.44, 0.16, 0.06);
  const chestGeometry = new THREE.BoxGeometry(0.9, 0.6, 0.06);
  const padGeometry = new THREE.BoxGeometry(0.55, 0.18, 0.55);
  const armGeometry = new THREE.BoxGeometry(ARM_SIZE.w, ARM_SIZE.h, ARM_SIZE.len);
  const barrelGeometry = new THREE.CylinderGeometry(0.06, 0.09, BARREL_LENGTH, 10);
  barrelGeometry.rotateX(Math.PI / 2); // cylinder axis: Y -> Z (points forward)

  const enableShadows = (mesh) => {
    mesh.castShadow = true;
    mesh.receiveShadow = true;
    return mesh;
  };

  // --- Legs (children of the group; swing on X around the hip) -------------

  const buildLeg = (side, name) => {
    const leg = enableShadows(new THREE.Mesh(legGeometry, bodyMaterial));
    leg.name = name;
    leg.position.set(LEG_OFFSET_X * side, LEG_HEIGHT, 0);

    const foot = enableShadows(new THREE.Mesh(footGeometry, accentMaterial));
    foot.position.set(0, -LEG_HEIGHT + 0.1, 0.1); // toes poke forward (+Z)
    leg.add(foot);

    group.add(leg);
    return leg;
  };

  const legLeft = buildLeg(-1, 'legLeft');
  const legRight = buildLeg(1, 'legRight');

  // --- Torso / head (children of the group) --------------------------------

  const torso = enableShadows(new THREE.Mesh(torsoGeometry, bodyMaterial));
  torso.name = 'torso';
  torso.position.set(0, LEG_HEIGHT + TORSO_SIZE.h / 2, 0);
  group.add(torso);

  const chestPlate = enableShadows(new THREE.Mesh(chestGeometry, accentMaterial));
  chestPlate.position.set(0, LEG_HEIGHT + TORSO_SIZE.h / 2, TORSO_SIZE.d / 2 + 0.03);
  group.add(chestPlate);

  const headY = LEG_HEIGHT + TORSO_SIZE.h + HEAD_SIZE / 2; // == ROBOT_EYE_HEIGHT
  const head = enableShadows(new THREE.Mesh(headGeometry, bodyMaterial));
  head.name = 'head';
  head.position.set(0, headY, 0);
  group.add(head);

  const visor = enableShadows(new THREE.Mesh(visorGeometry, accentMaterial));
  visor.position.set(0, headY + 0.02, HEAD_SIZE / 2 + 0.03); // front (+Z) face
  group.add(visor);

  // Shoulder pads sit on the torso, above each pivot (they must not rotate
  // with the aiming arms, so they are group children, not pivot children).
  for (const side of [-1, 1]) {
    const pad = enableShadows(new THREE.Mesh(padGeometry, bodyMaterial));
    pad.position.set(SHOULDER_X * side, SHOULDER_Y + 0.18, SHOULDER_Z);
    group.add(pad);
  }

  // --- Arms (pivots at the shoulders; aim by rotating on X) ----------------

  const buildArm = (side, names) => {
    const pivot = new THREE.Object3D();
    pivot.name = names.pivot;
    pivot.position.set(SHOULDER_X * side, SHOULDER_Y, SHOULDER_Z);

    const arm = enableShadows(new THREE.Mesh(armGeometry, bodyMaterial));
    arm.name = names.arm;
    arm.position.z = ARM_SIZE.len / 2; // arm extends forward (+Z) from the pivot
    pivot.add(arm);

    const barrel = enableShadows(new THREE.Mesh(barrelGeometry, accentMaterial));
    barrel.position.z = ARM_SIZE.len + BARREL_LENGTH / 2;
    pivot.add(barrel);

    // Invisible marker at the barrel tip: laser beams spawn here, so it must
    // stay a child of the pivot to follow up/down arm aiming.
    const muzzle = new THREE.Object3D();
    muzzle.name = names.muzzle;
    muzzle.position.set(0, 0, ROBOT_MUZZLE_REACH);
    pivot.add(muzzle);

    group.add(pivot);
    return { pivot, muzzle };
  };

  const leftArm = buildArm(-1, { pivot: 'armPivotLeft', arm: 'armLeft', muzzle: 'muzzleLeft' });
  const rightArm = buildArm(1, { pivot: 'armPivotRight', arm: 'armRight', muzzle: 'muzzleRight' });

  // Expose the materials for damage-flash / tint effects without widening
  // the factory's return contract.
  group.userData.materials = { body: bodyMaterial, accent: accentMaterial };

  return {
    group,
    armPivotLeft: leftArm.pivot,
    armPivotRight: rightArm.pivot,
    legLeft,
    legRight,
    muzzleLeft: leftArm.muzzle,
    muzzleRight: rightArm.muzzle,
  };
}
