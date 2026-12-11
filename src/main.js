/**
 * main.js — game shell for FPS Robot Duel.
 *
 * startGame() shows the MainMenu first; once New Game is clicked it builds
 * every subsystem and starts the render loop:
 *
 *   WebGLRenderer (into #app) + Scene + PerspectiveCamera
 *     -> SharedState (SharedArrayBuffer + reader/writer)
 *     -> DamageSystem (entity registry, death events)
 *     -> InputManager (WASD, mouse deltas, pointer lock)
 *     -> Arena (ground/walls/obstacles + collision)
 *     -> DebrisSystem (rubble chunks spawned when building pieces die)
 *     -> 4 destructible buildings (BuildingFactory pieces registered with
 *        DamageSystem so lasers destroy individual pieces; standing pieces
 *        are pushed into arena.collide as AABB obstacles)
 *     -> PlayerRobot (registered with DamageSystem, publishes to the buffer)
 *     -> CameraController (FPS camera + center-screen aim raycast)
 *     -> LaserSystem (instant-hit beams, resolved against DamageSystem)
 *     -> AIRobot (spawns the AI worker; its onFire pulses call laserSystem.fire)
 *     -> Reticle + HUD (DOM overlays inside #hud)
 *
 * Per frame (RAF, delta-time from THREE.Clock): update input camera, player
 * (fed aim + input), AI, lasers, reticle (red when the aim ray hits the AI),
 * and the HUD (health straight from DamageSystem). A left click while the
 * pointer is locked fires the player's lasers at the camera's aim point.
 *
 * When DamageSystem reports a death the loop stops, the pointer lock is
 * released, and the HUD shows the winner.
 */

import * as THREE from './lib/three.js';
import { createSharedState } from './core/SharedState.js';
import { DamageSystem } from './core/DamageSystem.js';
import { InputManager } from './core/InputManager.js';
import { createArena } from './world/Arena.js';
import { createBuilding } from './world/BuildingFactory.js';
import { DebrisSystem } from './world/DebrisSystem.js';
import { PlayerRobot } from './player/PlayerRobot.js';
import { CameraController } from './player/CameraController.js';
import { LaserSystem } from './weapons/LaserSystem.js';
import { AIRobot } from './ai/AIRobot.js';
import { Reticle } from './ui/Reticle.js';
import { HUD } from './ui/HUD.js';
import { MainMenu } from './ui/MainMenu.js';

/** Vertical field of view of the game camera (degrees). */
const CAMERA_FOV = 70;
/** Camera near/far planes (arena is 100x100, so 500 clears every wall). */
const CAMERA_NEAR = 0.1;
const CAMERA_FAR = 500;
/** Clamp for the frame delta so a paused/tabbed window can't teleport robots. */
const MAX_FRAME_DELTA = 0.1;

/**
 * Entry point: show the MainMenu overlay in #app. The renderer, arena and
 * robots are built only after the player clicks New Game (see buildGame()).
 *
 * @returns {MainMenu} the menu instance (it removes itself on New Game)
 */
export function startGame() {
  return new MainMenu(() => buildGame());
}

/**
 * Build the scene, wire every subsystem together, and run the game loop.
 * Invoked by startGame() once the player picks New Game.
 *
 * @returns {{
 *   scene: THREE.Scene,
 *   camera: THREE.PerspectiveCamera,
 *   renderer: THREE.WebGLRenderer,
 *   sharedState: object,
 *   damageSystem: DamageSystem,
 *   input: InputManager,
 *   arena: { obstacles: THREE.Mesh[], addBuildingPieces: Function, collide: Function },
 *   debrisSystem: DebrisSystem,
 *   buildings: Array<{ group: THREE.Group, floors: number, pieces: object[] }>,
 *   player: PlayerRobot,
 *   cameraController: CameraController,
 *   laserSystem: LaserSystem,
 *   aiRobot: AIRobot,
 *   reticle: Reticle,
 *   hud: HUD,
 *   stop: () => void,
 * }} handles to every subsystem (useful for tests/debugging)
 */
function buildGame() {
  // --- Renderer -----------------------------------------------------------
  const app = document.getElementById('app');
  if (!app) throw new Error('buildGame: #app element not found');

  const renderer = new THREE.WebGLRenderer({ antialias: true });
  renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
  renderer.setSize(window.innerWidth, window.innerHeight);
  app.appendChild(renderer.domElement);

  // --- Scene + camera + lights --------------------------------------------
  // No other module adds lighting, but every surface (Arena, RobotFactory)
  // uses MeshStandardMaterial — without lights the world renders black.
  const scene = new THREE.Scene();
  scene.background = new THREE.Color(0x0b0e14);
  scene.fog = new THREE.Fog(0x0b0e14, 60, 160);

  const camera = new THREE.PerspectiveCamera(
    CAMERA_FOV,
    window.innerWidth / window.innerHeight,
    CAMERA_NEAR,
    CAMERA_FAR
  );

  const hemisphere = new THREE.HemisphereLight(0x8fb4ff, 0x1b2130, 0.9);
  scene.add(hemisphere);
  const sun = new THREE.DirectionalLight(0xffffff, 1.4);
  sun.position.set(30, 60, 20);
  scene.add(sun);

  // --- Shared state + core systems -----------------------------------------
  const sharedState = createSharedState();
  const damageSystem = new DamageSystem();
  const input = new InputManager();
  const arena = createArena(scene);
  const debrisSystem = new DebrisSystem(scene, damageSystem);

  // --- Buildings --------------------------------------------------------------
  // Four buildings with 180° rotational symmetry (swap (x, z) signs), placed
  // between the spawns and clear of every fixed obstacle box, of both robots'
  // spawn points and of the fire line down the map center. Each piece
  // registers itself as a DamageSystem entity, so laserSystem automatically
  // hits, damages and destroys individual pieces (and rubble chunks); the
  // ground-standing pieces double as AABB obstacles for arena.collide.
  // DebrisSystem must be constructed BEFORE createBuilding: its death
  // listener has to fire first so the dying piece's mesh is still attached
  // when its rubble is measured.
  const BUILDING_POSITIONS = [
    { x: -32, z: -20 },
    { x: 32, z: 20 },
    { x: -14, z: 30 },
    { x: 14, z: -30 },
  ];
  const buildings = BUILDING_POSITIONS.map((position) =>
    createBuilding(scene, damageSystem, debrisSystem, position)
  );
  for (const building of buildings) {
    arena.addBuildingPieces(building.pieces);
  }

  // --- Robots ---------------------------------------------------------------
  const player = new PlayerRobot(scene, sharedState.writer, damageSystem, arena);
  const aiRobot = new AIRobot(scene, sharedState, damageSystem);

  // --- Camera + weapons + UI -----------------------------------------------
  const cameraController = new CameraController(
    camera,
    window,
    player,
    input,
    arena,
    aiRobot.mesh // the AI mesh is what the center-screen aim raycast hits
  );
  const laserSystem = new LaserSystem(scene, damageSystem, arena);
  // The AI's firing pulses (from the worker) become real lasers aimed at
  // the worker's target point — without this the AI can never shoot back.
  aiRobot.onFire((shot) => laserSystem.fire(shot));
  const reticle = new Reticle();
  const hud = new HUD();

  input.attach(renderer.domElement);

  // The New Game click itself is the user gesture pointer lock needs —
  // request it right away so mouse look is live from the first frame. If
  // the request is refused (gesture timing), the HUD's CLICK TO PLAY hint
  // tells the player to click the canvas instead.
  if (renderer.domElement.requestPointerLock) renderer.domElement.requestPointerLock();

  // --- Match state ----------------------------------------------------------
  let gameOver = false;
  let rafId = 0;

  /**
   * End the match when a ROBOT dies: freeze the loop, release the pointer,
   * announce the winner. Registered as a DamageSystem death listener; deaths
   * of building pieces and debris chunks are ignored.
   * @param {{ mesh: THREE.Object3D }} entity the entity that just died
   */
  function handleDeath(entity) {
    if (gameOver) return;
    if (entity !== player && entity !== aiRobot) return; // rubble/pieces die constantly
    gameOver = true;

    const playerWon = entity !== player;
    hud.showGameOver(playerWon ? 'YOU WIN' : 'AI WINS');
    input.releasePointerLock(); // give the mouse back to the user
    cancelAnimationFrame(rafId);
  }
  damageSystem.addDeathListener(handleDeath);

  // --- Player firing ---------------------------------------------------------
  // InputManager requests pointer lock on the first canvas click (its own
  // handler) and sets `fire` on mousedown only while the pointer is locked —
  // so a volley fires exactly on locked left-clicks, never on the locking
  // click itself.
  renderer.domElement.addEventListener('mousedown', () => {
    if (gameOver || !input.fire) return;

    // Make the rig's world matrices current so the muzzles report this
    // frame's positions, then fire toward the camera's aim point.
    player.mesh.updateMatrixWorld(true);
    laserSystem.fire({
      muzzleLeft: player.muzzleLeft,
      muzzleRight: player.muzzleRight,
      aimPoint: cameraController.aimPoint,
      source: player,
    });
  });

  // --- Resize ----------------------------------------------------------------
  const onResize = () => {
    camera.aspect = window.innerWidth / window.innerHeight;
    camera.updateProjectionMatrix();
    renderer.setSize(window.innerWidth, window.innerHeight);
  };
  window.addEventListener('resize', onResize);

  // --- Main loop ---------------------------------------------------------------
  const clock = new THREE.Clock();

  function animate() {
    rafId = requestAnimationFrame(animate);
    if (gameOver) return;

    const dt = Math.min(clock.getDelta(), MAX_FRAME_DELTA);

    // Camera first: integrates mouse look and refreshes aimPoint/hitEnemy,
    // which the player rig and the firing handler both consume.
    cameraController.update(dt);
    player.update(dt, input, cameraController); // aim.yaw/pitch drive the rig
    aiRobot.update(dt); // polls the worker; may pulse onFire -> laserSystem.fire
    // Rubble: tumble, bounce, despawn on robot contact. Runs before the
    // render so newly spawned chunks (piece deaths this frame) start moving.
    debrisSystem.update(dt, [player.position, aiRobot.mesh.position]);
    laserSystem.update(dt); // beam fade-out / disposal

    // Crosshair tint: red while the camera raycast is hitting the AI mesh.
    reticle.update({ hitEnemy: cameraController.hitEnemy });
    reticle.setFirstPerson(cameraController.firstPerson);
    // "CLICK TO PLAY" hint tracks pointer-lock state (mouse look only works
    // while the canvas owns the pointer).
    hud.setPointerLocked(input.pointerLocked);

    // Health bars read straight from the DamageSystem registry.
    hud.update(damageSystem.getHealth(player), damageSystem.getHealth(aiRobot));

    renderer.render(scene, camera);
  }
  animate();

  // TEMP-PROBE: expose internals for the Electron probe; removed after verify.
  window.__probe = { player, input, cameraController, laserSystem, aiRobot };

  return {
    scene,
    camera,
    renderer,
    sharedState,
    damageSystem,
    input,
    arena,
    debrisSystem,
    buildings,
    player,
    cameraController,
    laserSystem,
    aiRobot,
    reticle,
    hud,
    stop: () => {
      gameOver = true;
      cancelAnimationFrame(rafId);
      window.removeEventListener('resize', onResize);
      input.releasePointerLock();
      input.detach();
      cameraController.dispose();
      debrisSystem.dispose();
    },
  };
}

// Auto-start when this module is loaded by index.html — shows the main menu;
// the game loop itself starts only after New Game is clicked.
startGame();
