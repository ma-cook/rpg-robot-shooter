/**
 * BuildingFactory — builds destructible buildings out of INDIVIDUAL pieces.
 *
 * createBuilding(scene, damageSystem, debrisSystem, position) constructs one
 * building ~10x the robot's height, assembled from discrete meshes:
 *   - 4 corner pillars per floor        (health 60)
 *   - a 2x2 grid of floor panels/floor  (health 40)
 *   - window panes around the perimeter (health 10)
 *
 * Every piece registers as an entity in the DamageSystem, so LaserSystem can
 * damage/destroy them individually (see main.js wiring) and
 * StructuralController can track pillar deaths per floor.
 *
 * Returns { group, floors, pieces } where each piece is
 *   { mesh, type, floorIndex, health, takeDamage(amount) }.
 *
 * The debrisSystem parameter is accepted for forward-compatibility with
 * DebrisSystem (piece destruction -> debris chunks); it is unused here.
 */

import * as THREE from '../lib/three.js';
import { ROBOT_EYE_HEIGHT } from '../robot/RobotFactory.js';

// --- Building dimensions -----------------------------------------------------
// The robot stands ~ROBOT_EYE_HEIGHT (2.9) tall; a building is ~10x that.
// FLOOR_HEIGHT is kept small enough that floors read as storeys.
export const FLOOR_HEIGHT = 3;
/** Total floors: rounds to 10 for the current robot scale (10 floors = 30u ≈ 10x robot height). */
export const FLOORS = Math.round((ROBOT_EYE_HEIGHT * 10) / FLOOR_HEIGHT);

/** Half-extent of the square footprint (12 x 12 units). */
const HALF_W = 6;

/** Piece sizes. */
const PILLAR_SIZE = { w: 0.6, h: FLOOR_HEIGHT, d: 0.6 };
const PANEL_SIZE = { w: HALF_W, h: 0.3, d: HALF_W };
const PANE_SIZE = { w: 1.8, h: 2.0, d: 0.15 };
/** Window panes per side of the footprint. */
const PANES_PER_SIDE = 3;
/** Gap between adjacent panes on a side. */
const PANE_GAP = 0.2;

/** Health per piece type (DamageSystem entity health). */
const HEALTH_BY_TYPE = {
  pillar: 60,
  panel: 40,
  pane: 10,
};

/** Vertical placement: floor `i` spans y = [i * FLOOR_HEIGHT, (i+1) * FLOOR_HEIGHT]. */
const floorBaseY = (i) => i * FLOOR_HEIGHT;

// --- Shared geometry cache (reused across every building) --------------------

const geometries = {};

function getGeometry(kind) {
  if (!geometries[kind]) {
    switch (kind) {
      case 'pillar':
        geometries[kind] = new THREE.BoxGeometry(PILLAR_SIZE.w, PILLAR_SIZE.h, PILLAR_SIZE.d);
        break;
      case 'panel':
        geometries[kind] = new THREE.BoxGeometry(PANEL_SIZE.w, PANEL_SIZE.h, PANEL_SIZE.d);
        break;
      case 'pane':
        geometries[kind] = new THREE.BoxGeometry(PANE_SIZE.w, PANE_SIZE.h, PANE_SIZE.d);
        break;
      default:
        throw new Error(`BuildingFactory: unknown geometry kind "${kind}".`);
    }
  }
  return geometries[kind];
}

// --- Piece meshes (positioned relative to the building group origin) ---------

function createPillarMesh(floorY, x, z) {
  const mesh = new THREE.Mesh(getGeometry('pillar'), new THREE.MeshStandardMaterial({
    color: 0x4b5670,
    roughness: 0.75,
    metalness: 0.35,
  }));
  mesh.position.set(x, floorY + PILLAR_SIZE.h / 2, z);
  mesh.castShadow = true;
  mesh.receiveShadow = true;
  return mesh;
}

function createPanelMesh(floorY, cx, cz) {
  const mesh = new THREE.Mesh(getGeometry('panel'), new THREE.MeshStandardMaterial({
    color: 0x39435c,
    roughness: 0.85,
    metalness: 0.15,
  }));
  mesh.position.set(cx, floorY + FLOOR_HEIGHT + PANEL_SIZE.h / 2, cz);
  mesh.castShadow = true;
  mesh.receiveShadow = true;
  return mesh;
}

function createPaneMesh(floorY, x, z, rotY) {
  const mesh = new THREE.Mesh(getGeometry('pane'), new THREE.MeshStandardMaterial({
    color: 0x6fa8dc,
    roughness: 0.25,
    metalness: 0.6,
    transparent: true,
    opacity: 0.65,
  }));
  mesh.position.set(x, floorY + FLOOR_HEIGHT / 2, z);
  mesh.rotation.y = rotY;
  mesh.castShadow = true;
  mesh.receiveShadow = true;
  return mesh;
}

// --- Piece creation + DamageSystem registration -------------------------------

/**
 * Build one damageable piece, register it with the DamageSystem and add its
 * mesh to the building group. Returns the piece object.
 */
function createPiece(group, damageSystem, mesh, type, floorIndex) {
  const piece = {
    mesh,
    type,
    floorIndex,
    health: HEALTH_BY_TYPE[type],
    maxHealth: HEALTH_BY_TYPE[type],
    alive: true,
    /**
     * Visual feedback hook. DamageSystem.applyDamage decrements `health`
     * BEFORE calling this, so `piece.health` is the post-hit value.
     * @param {number} _amount
     */
    takeDamage(_amount) {
      if (!piece.alive) return;
      const ratio = Math.max(0, piece.health / piece.maxHealth);
      const material = mesh.material;
      material.emissive = material.emissive || new THREE.Color(0x000000);
      material.emissive.setRGB(0.35 * (1 - ratio), 0.05, 0.05);
      // Progressive scorching: darken a little on every hit.
      material.color.multiplyScalar(0.985);
    },
  };

  mesh.userData.piece = piece;
  group.add(mesh);
  damageSystem.register(piece);
  // On death: detach + hide the piece's mesh so a visible gap appears where
  // it stood. DebrisSystem/StructuralController layer effects on top of this
  // via their own DamageSystem death listeners.
  damageSystem.addDeathListener((entity) => {
    if (entity !== piece) return;
    piece.alive = false;
    if (mesh.parent) mesh.parent.remove(mesh);
    mesh.visible = false;
  });
  return piece;
}

// --- Public API --------------------------------------------------------------

/**
 * Create one building at `position` (world-space x/z of its center, y = 0).
 *
 * @param {THREE.Scene} scene
 * @param {import('../core/DamageSystem.js').DamageSystem} damageSystem
 * @param {object|null} [debrisSystem] — reserved for DebrisSystem wiring
 * @param {{ x: number, z: number }} position
 * @returns {{
 *   group: THREE.Group,
 *   floors: number,
 *   pieces: Array<{ mesh: THREE.Mesh, type: 'pillar'|'panel'|'pane', floorIndex: number, health: number, takeDamage: Function }>,
 * }}
 */
export function createBuilding(scene, damageSystem, debrisSystem, position) {
  const group = new THREE.Group();
  const pieces = [];

  for (let i = 0; i < FLOORS; i++) {
    const floorY = floorBaseY(i);

    // 4 corner pillars.
    const cornerXZ = [
      { x: -HALF_W + PILLAR_SIZE.w / 2, z: -HALF_W + PILLAR_SIZE.w / 2 },
      { x: HALF_W - PILLAR_SIZE.w / 2, z: -HALF_W + PILLAR_SIZE.w / 2 },
      { x: -HALF_W + PILLAR_SIZE.w / 2, z: HALF_W - PILLAR_SIZE.w / 2 },
      { x: HALF_W - PILLAR_SIZE.w / 2, z: HALF_W - PILLAR_SIZE.w / 2 },
    ];
    for (const { x, z } of cornerXZ) {
      pieces.push(createPiece(group, damageSystem, createPillarMesh(floorY, x, z), 'pillar', i));
    }

    // Floor panels: a 2x2 grid closing off the top of this floor.
    const quarter = PANEL_SIZE.w / 2;
    for (const cx of [-quarter, quarter]) {
      for (const cz of [-quarter, quarter]) {
        pieces.push(createPiece(group, damageSystem, createPanelMesh(floorY, cx, cz), 'panel', i));
      }
    }

    // Window panes around the perimeter, centered between the pillars.
    const paneOffset = HALF_W - PANE_SIZE.d / 2;
    for (let p = 0; p < PANES_PER_SIDE; p++) {
      const along = -HALF_W + PILLAR_SIZE.w / 2 + (PANE_SIZE.w + PANE_GAP) * (p + 0.5) - PANE_GAP / 2;
      // +Z face (outward normal +Z) and -Z face.
      pieces.push(createPiece(group, damageSystem, createPaneMesh(floorY, along, paneOffset, 0), 'pane', i));
      pieces.push(createPiece(group, damageSystem, createPaneMesh(floorY, along, -paneOffset, 0), 'pane', i));
      // +X face and -X face (rotated 90deg).
      pieces.push(createPiece(group, damageSystem, createPaneMesh(floorY, paneOffset, along, Math.PI / 2), 'pane', i));
      pieces.push(createPiece(group, damageSystem, createPaneMesh(floorY, -paneOffset, along, Math.PI / 2), 'pane', i));
    }
  }

  group.position.set(position.x, position.y || 0, position.z);
  scene.add(group);

  return { group, floors: FLOORS, pieces };
}
