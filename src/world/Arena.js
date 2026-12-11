/**
 * Arena — static level geometry for the robot duel.
 *
 * Builds a 100x100 ground plane, four boundary walls, and a fixed set of
 * 12 obstacle boxes laid out with 180° rotational symmetry so neither robot
 * starts with better cover. Exposes:
 *
 *   - obstacles: every solid mesh (walls + boxes) so raycasters (camera aim,
 *     laser beams) are stopped by the level, not just the robots.
 *   - addBuildingPieces(pieces): registers building pieces (from
 *     BuildingFactory.createBuilding) as dynamic AABB obstacles. Standing
 *     pieces block robot movement; destroyed ones stop blocking immediately.
 *   - collide(position, radius): resolves a circle/AABB body against the
 *     level. Walls are handled by clamping to the inner edge; obstacle boxes
 *     and standing building pieces by least-penetration-axis AABB push-out.
 *     Mutates and returns the passed position (x/z only — y is never touched).
 */

import * as THREE from '../lib/three.js';

/** Full side length of the square arena (extends from -50 to +50 on x/z). */
export const ARENA_SIZE = 100;

/** Height of the four boundary walls. */
const WALL_HEIGHT = 6;
/** Thickness of the four boundary walls. */
const WALL_THICKNESS = 1;

/**
 * Fixed obstacle layout: center (x, z) plus box dimensions (w along x,
 * h along y, d along z). All heights >= 2.5 so every box blocks movement
 * and sight lines at robot height.
 */
const OBSTACLES = [
  // Paired cover blocks flanking the center.
  { x: -18, z: -12, w: 8, h: 3, d: 4 },
  { x: 18, z: 12, w: 8, h: 3, d: 4 },
  { x: -12, z: 18, w: 4, h: 5, d: 8 },
  { x: 12, z: -18, w: 4, h: 5, d: 8 },
  // Long low walls across each spawn approach.
  { x: 0, z: -28, w: 14, h: 2.5, d: 3 },
  { x: 0, z: 28, w: 14, h: 2.5, d: 3 },
  { x: -30, z: 0, w: 3, h: 6, d: 14 },
  { x: 30, z: 0, w: 3, h: 6, d: 14 },
  // Central pillars.
  { x: -6, z: -6, w: 4, h: 4, d: 4 },
  { x: 6, z: 6, w: 4, h: 4, d: 4 },
  // Corner bunkers.
  { x: -24, z: -30, w: 6, h: 3.5, d: 6 },
  { x: 24, z: 30, w: 6, h: 3.5, d: 6 },
];

/**
 * Build the arena and attach its meshes to the scene.
 * @param {THREE.Scene} scene
 * @returns {{ obstacles: THREE.Mesh[], collide: (position: THREE.Vector3, radius: number) => THREE.Vector3 }}
 */
export function createArena(scene) {
  const half = ARENA_SIZE / 2;
  const obstacles = [];

  // --- Ground -------------------------------------------------------------
  const ground = new THREE.Mesh(
    new THREE.PlaneGeometry(ARENA_SIZE, ARENA_SIZE),
    new THREE.MeshStandardMaterial({ color: 0x1b2130, roughness: 0.95, metalness: 0.05 })
  );
  ground.rotation.x = -Math.PI / 2;
  ground.receiveShadow = true;
  scene.add(ground);

  // Decorative floor grid, slightly above the ground to avoid z-fighting.
  const grid = new THREE.GridHelper(ARENA_SIZE, ARENA_SIZE / 2, 0x33415e, 0x232c40);
  grid.position.y = 0.02;
  scene.add(grid);

  // --- Boundary walls -----------------------------------------------------
  // Included in `obstacles` (so rays hit them) but NOT in the AABB push-out
  // list — collide() clamps against the wall inner faces instead, which is
  // cheaper and can never let a body slip through a corner.
  const wallMaterial = new THREE.MeshStandardMaterial({
    color: 0x2a3348,
    roughness: 0.8,
    metalness: 0.2,
  });
  const wallGeometry = new THREE.BoxGeometry(ARENA_SIZE + WALL_THICKNESS * 2, WALL_HEIGHT, WALL_THICKNESS);
  const wallSpecs = [
    { x: 0, z: -half - WALL_THICKNESS / 2, rotY: 0 },
    { x: 0, z: half + WALL_THICKNESS / 2, rotY: 0 },
    { x: -half - WALL_THICKNESS / 2, z: 0, rotY: Math.PI / 2 },
    { x: half + WALL_THICKNESS / 2, z: 0, rotY: Math.PI / 2 },
  ];
  for (const spec of wallSpecs) {
    const wall = new THREE.Mesh(wallGeometry, wallMaterial);
    wall.position.set(spec.x, WALL_HEIGHT / 2, spec.z);
    wall.rotation.y = spec.rotY;
    wall.castShadow = true;
    wall.receiveShadow = true;
    scene.add(wall);
    obstacles.push(wall);
  }

  // --- Obstacle boxes -----------------------------------------------------
  // Alternate between two shared materials; boxes are fully described by an
  // AABB, cached below for the collision routine.
  const boxMaterials = [
    new THREE.MeshStandardMaterial({ color: 0x39435c, roughness: 0.7, metalness: 0.25 }),
    new THREE.MeshStandardMaterial({ color: 0x454f68, roughness: 0.6, metalness: 0.3 }),
  ];
  /** @type {{ minX: number, maxX: number, minZ: number, maxZ: number }[]} */
  const boxes = [];

  OBSTACLES.forEach((spec, i) => {
    const mesh = new THREE.Mesh(new THREE.BoxGeometry(spec.w, spec.h, spec.d), boxMaterials[i % boxMaterials.length]);
    mesh.position.set(spec.x, spec.h / 2, spec.z);
    mesh.castShadow = true;
    mesh.receiveShadow = true;
    scene.add(mesh);
    obstacles.push(mesh);

    boxes.push({
      minX: spec.x - spec.w / 2,
      maxX: spec.x + spec.w / 2,
      minZ: spec.z - spec.d / 2,
      maxZ: spec.z + spec.d / 2,
    });
  });

  // --- Building pieces (destructible AABB obstacles) -----------------------
  // BuildingFactory builds each building from hundreds of discrete meshes.
  // Only pieces that stand on the ground can block a walking robot, so only
  // those are cached here: the pillar AABBs plus the ground floor's ceiling
  // panels, so a standing building blocks its whole 12x12 footprint until
  // its ground floor is shot open. AABBs are captured once at registration
  // — buildings never move — and a dead piece's entry is pruned from the
  // list so it stops blocking immediately.
  const GROUND_FLOOR = 0;
  const MIN_OBSTACLE_FOOTPRINT = 0.5; // skip slivers; a robot is ~1.2 wide
  /** @type {{ piece: object, minX: number, maxX: number, minZ: number, maxZ: number }[]} */
  const buildingBoxes = [];
  const _pieceBox = new THREE.Box3();
  const _pieceSize = new THREE.Vector3();

  /**
   * Register building pieces as movement obstacles. Safe to call repeatedly
   * (per building); each call appends that building's standing pieces.
   *
   * @param {Array<{ mesh: THREE.Mesh, type: string, floorIndex: number, health: number }>} pieces
   *        the `pieces` array returned by createBuilding()
   */
  function addBuildingPieces(pieces) {
    if (!Array.isArray(pieces)) return;

    for (const piece of pieces) {
      if (!piece || !piece.mesh) continue;
      const standsOnGround =
        piece.type === 'pillar' || (piece.type === 'panel' && piece.floorIndex === GROUND_FLOOR);
      if (!standsOnGround) continue;

      // Ensure the piece's world matrix is current: registration can run
      // before the first render, when the building group's matrixWorld is
      // still the identity — measuring then would place every AABB at the
      // group's local coordinates instead of its real world position.
      piece.mesh.updateWorldMatrix(true, false);
      _pieceBox.setFromObject(piece.mesh);
      if (_pieceBox.isEmpty()) continue;
      _pieceBox.getSize(_pieceSize);
      if (Math.min(_pieceSize.x, _pieceSize.z) < MIN_OBSTACLE_FOOTPRINT) continue;

      buildingBoxes.push({
        piece,
        minX: _pieceBox.min.x,
        maxX: _pieceBox.max.x,
        minZ: _pieceBox.min.z,
        maxZ: _pieceBox.max.z,
      });
    }
  }

  /**
   * Resolve a body (AABB of half-extent `radius` on x/z) against walls,
   * obstacle boxes and standing building pieces. Walls clamp; boxes and
   * pieces push out along the axis of least penetration. Mutates and
   * returns `position`.
   *
   * @param {THREE.Vector3} position current position (y is left untouched)
   * @param {number} radius body half-extent in the x/z plane
   * @returns {THREE.Vector3} the corrected position (same instance)
   */
  function collide(position, radius) {
    // 1. Boundary walls: clamp inside the inner faces.
    const limit = half - WALL_THICKNESS / 2 - radius;
    position.x = Math.max(-limit, Math.min(limit, position.x));
    position.z = Math.max(-limit, Math.min(limit, position.z));

    // 2. Obstacle boxes: expand each AABB by the body radius; if the point
    //    is inside, push out along whichever axis penetrates least.
    for (let i = 0; i < boxes.length; i++) {
      const box = boxes[i];
      const dx = box.maxX + radius - position.x;
      if (dx <= 0) continue;
      const dxNeg = position.x - (box.minX - radius);
      if (dxNeg <= 0) continue;
      const dz = box.maxZ + radius - position.z;
      if (dz <= 0) continue;
      const dzNeg = position.z - (box.minZ - radius);
      if (dzNeg <= 0) continue;

      const penX = Math.min(dx, dxNeg);
      const penZ = Math.min(dz, dzNeg);
      if (penX < penZ) {
        // Push out along x, away from the box center.
        position.x += position.x > (box.minX + box.maxX) / 2 ? penX : -penX;
      } else {
        position.z += position.z > (box.minZ + box.maxZ) / 2 ? penZ : -penZ;
      }
    }

    // 3. Standing building pieces: same least-penetration push-out, but the
    //    list prunes lazily — BuildingFactory flips piece.alive to false when
    //    a piece dies, and a dead piece (or its rubble) no longer blocks.
    for (let i = buildingBoxes.length - 1; i >= 0; i--) {
      const entry = buildingBoxes[i];
      if (entry.piece.alive === false || entry.piece.health <= 0) {
        buildingBoxes.splice(i, 1);
        continue;
      }

      const dx = entry.maxX + radius - position.x;
      if (dx <= 0) continue;
      const dxNeg = position.x - (entry.minX - radius);
      if (dxNeg <= 0) continue;
      const dz = entry.maxZ + radius - position.z;
      if (dz <= 0) continue;
      const dzNeg = position.z - (entry.minZ - radius);
      if (dzNeg <= 0) continue;

      const penX = Math.min(dx, dxNeg);
      const penZ = Math.min(dz, dzNeg);
      if (penX < penZ) {
        position.x += position.x > (entry.minX + entry.maxX) / 2 ? penX : -penX;
      } else {
        position.z += position.z > (entry.minZ + entry.maxZ) / 2 ? penZ : -penZ;
      }
    }

    return position;
  }

  return { obstacles, addBuildingPieces, collide };
}
