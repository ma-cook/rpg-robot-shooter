/**
 * Probe main process — boots the game in Electron and runs an automated
 * input/aim/movement verification. Prints one PROBE-RESULT JSON line.
 * Temporary file: deleted after verification.
 */
import { app, BrowserWindow, protocol, net } from 'electron';
import path from 'node:path';
import { pathToFileURL, fileURLToPath } from 'node:url';

const APP_SCHEME = 'app';

protocol.registerSchemesAsPrivileged([
  {
    scheme: APP_SCHEME,
    privileges: { standard: true, secure: true, supportFetchAPI: true, corsEnabled: true, stream: true },
  },
]);

function registerAppProtocol() {
  const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
  protocol.handle(APP_SCHEME, (request) => {
    const pathname = decodeURIComponent(new URL(request.url).pathname);
    const filePath = path.resolve(root, '.' + pathname);
    if (filePath !== root && !filePath.startsWith(root + path.sep)) {
      return new Response('Forbidden', { status: 403 });
    }
    return net.fetch(pathToFileURL(filePath)).then((response) => {
      if (!response.ok) return response;
      const headers = new Headers(response.headers);
      headers.set('Cross-Origin-Opener-Policy', 'same-origin');
      headers.set('Cross-Origin-Embedder-Policy', 'require-corp');
      headers.set('Cross-Origin-Resource-Policy', 'same-origin');
      return new Response(response.body, { status: response.status, headers });
    });
  });
}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const BOOT = `(() => {
  const b=[...document.querySelectorAll('button')].find(x=>x.textContent.trim().toLowerCase()==='new game');
  if(!b) return 'NO_BUTTON'; b.click(); return 'clicked';
})()`;

// Deterministic helpers injected once; each test runs synchronously inside a
// single JS task so the RAF loop / real mouse can never interleave.
const HELPERS = `
  window.__t = {
    sleep: (ms) => new Promise(r => setTimeout(r, ms)),
    zeroDeltas: () => { const i = window.__probe.input; i._dx = 0; i._dy = 0; },
    step: (times, dt) => { const p = window.__probe; for (let n = 0; n < times; n++) p.player.update(dt, p.input, p.cameraController); },
    camStep: () => { const p = window.__probe; p.cameraController.update(1/60); },
  };
`;

async function runTests(win) {
  const wc = win.webContents;
  const js = (code, gesture = false) => wc.executeJavaScript(code, gesture);

  wc.on('console-message', (_e, _level, message, line, sourceId) => {
    console.log(`[renderer] ${message} (${sourceId}:${line})`);
  });

  await sleep(500);
  console.log('new game ->', await js(BOOT));
  await sleep(800);

  if (!(await js('Boolean(window.__probe)'))) {
    console.log('PROBE-RESULT ' + JSON.stringify({ error: 'no __probe (buildGame failed?)' }));
    app.exit(2);
    return;
  }
  await js(HELPERS);

  const requestLock = async () => js(
    `(async () => {
      const canvas = document.querySelector('#app canvas');
      try {
        const r = canvas.requestPointerLock();
        if (r && typeof r.catch === 'function') await r;
        return 'requested';
      } catch (e) { return 'rejected: ' + (e && e.message); }
    })()`,
    true
  );
  console.log('pointer lock ->', await requestLock());
  let locked = false;
  for (let i = 0; i < 30 && !locked; i++) {
    locked = await js(`Boolean(document.pointerLockElement)`);
    if (!locked) await sleep(100);
  }
  console.log('pointer locked ->', locked);

  const out = {};

  // ---- Setup: immortal robots ----
  out.setup = await js(`(() => {
    const { player, aiRobot, input } = window.__probe;
    player.health = 100000; aiRobot.health = 100000;
    return { pointerLocked: input.pointerLocked };
  })()`);

  // ---- Test 1: mouse look (synchronous) ----
  out.mouseLook = await js(`(() => {
    const { player, cameraController, input } = window.__probe;
    const V = player.position.constructor;
    const cam = cameraController.camera;
    input._dx = 0; input._dy = 0;
    cameraController.yaw = 0; cameraController.pitch = 0;
    cameraController.update(1/60);
    const dir0 = cam.getWorldDirection(new V());
    document.dispatchEvent(new MouseEvent('mousemove', { movementX: 150, movementY: -60 }));
    cameraController.update(1/60);
    const dir1 = cam.getWorldDirection(new V());
    return {
      yawDelta: +(cameraController.yaw).toFixed(4),
      pitchDelta: +(cameraController.pitch).toFixed(4),
      camDirChanged: +dir0.distanceTo(dir1).toFixed(4),
      dirX: +dir1.x.toFixed(3), dirY: +dir1.y.toFixed(3), dirZ: +dir1.z.toFixed(3),
      dirTurnedScreenRight: dir1.x < -0.1, // facing +Z, screen-right is -X
      dirPitchedUp: dir1.y > 0.1,
    };
  })()`);

  // ---- Test 2: WASD screen-relative, synchronous, at two orientations ----
  const wasdTest = (yaw, codes) => js(`(() => {
    const { player, input, cameraController } = window.__probe;
    cameraController.yaw = ${yaw}; cameraController.pitch = 0;
    input._dx = 0; input._dy = 0;
    cameraController.update(1/60);
    const out = {};
    for (const code of ${JSON.stringify(codes)}) {
      player.position.set(0, 0, -40);
      document.dispatchEvent(new KeyboardEvent('keydown', { code }));
      for (let n = 0; n < 60; n++) player.update(0.05, input, cameraController); // 3s sim
      document.dispatchEvent(new KeyboardEvent('keyup', { code }));
      out[code] = { dx: +player.position.x.toFixed(2), dz: +player.position.z.toFixed(2) };
    }
    return out;
  })()`);

  const wasd0 = await wasdTest(0, ['KeyW', 'KeyS', 'KeyA', 'KeyD']);
  out.wasdFacingPlusZ = {
    raw: wasd0,
    W_forward: wasd0.KeyW.dz > 2 && Math.abs(wasd0.KeyW.dx) < 0.5,
    S_back: wasd0.KeyS.dz < -2 && Math.abs(wasd0.KeyS.dx) < 0.5,
    A_left: wasd0.KeyA.dx > 2 && Math.abs(wasd0.KeyA.dz) < 0.5,  // screen-left is +X at yaw 0
    D_right: wasd0.KeyD.dx < -2 && Math.abs(wasd0.KeyD.dz) < 0.5, // screen-right is -X at yaw 0
  };
  const wasdPi = await wasdTest(Math.PI, ['KeyW', 'KeyD']);
  out.wasdFacingMinusZ = {
    raw: wasdPi,
    W_forward: wasdPi.KeyW.dz < -2 && Math.abs(wasdPi.KeyW.dx) < 0.5,
    D_right: wasdPi.KeyD.dx > 2 && Math.abs(wasdPi.KeyD.dz) < 0.5, // screen-right is +X at yaw PI
  };

  // ---- Test 3: laser direction vs reticle aim point (synchronous) ----
  out.laserVsReticle = await js(`(() => {
    const { player, cameraController, laserSystem } = window.__probe;
    const V = player.position.constructor;
    input_zero: {
      input._dx = 0; input._dy = 0;
    }
    var input = window.__probe.input;
    input._dx = 0; input._dy = 0;
    cameraController.yaw = Math.PI / 2; cameraController.pitch = 0; // face +X
    cameraController.update(1/60);
    player.mesh.updateMatrixWorld(true);
    const aim = cameraController.aimPoint.clone();
    const muzzleR = player.muzzleRight.getWorldPosition(new V());
    const muzzleL = player.muzzleLeft.getWorldPosition(new V());
    const n0 = laserSystem.beams.length;
    laserSystem.fire({ muzzleLeft: player.muzzleLeft, muzzleRight: player.muzzleRight, aimPoint: aim, source: player });
    const beam = laserSystem.beams[laserSystem.beams.length - 1]; // right muzzle's beam
    const mid = beam.mesh.position.clone();
    const axis = new V(0, 1, 0).applyQuaternion(beam.mesh.quaternion);
    const length = beam.geometry.parameters.height;
    const start = mid.clone().addScaledVector(axis, -length / 2);
    const end = mid.clone().addScaledVector(axis, length / 2);
    const toAim = aim.clone().sub(muzzleR).normalize();
    return {
      beamsSpawned: laserSystem.beams.length - n0,
      beamStartsAtRightMuzzle: +start.distanceTo(muzzleR).toFixed(3),
      startVsLeftMuzzle: +start.distanceTo(muzzleL).toFixed(3),
      directionAlignment: +toAim.dot(axis).toFixed(4), // 1.0 == beam flies at the reticle point
      endpointVsAim: +end.distanceTo(aim).toFixed(2),  // 0 unless something blocked early
      aimPoint: { x: +aim.x.toFixed(1), y: +aim.y.toFixed(1), z: +aim.z.toFixed(1) },
    };
  })()`);

  // ---- Test 4: reticle on the AI -> hitEnemy + damage (synchronous) ----
  out.combatVsAi = await js(`(() => {
    const { player, aiRobot, cameraController, laserSystem, input } = window.__probe;
    const V = player.position.constructor;
    input._dx = 0; input._dy = 0;
    const aiChest = aiRobot.mesh.position.clone(); aiChest.y += 2;
    const eye = player.position.clone(); eye.y += 2.9;
    const toAi = aiChest.clone().sub(eye);
    cameraController.yaw = Math.atan2(toAi.x, toAi.z);
    cameraController.pitch = Math.atan2(toAi.y, Math.hypot(toAi.x, toAi.z));
    cameraController.update(1/60);
    const hitEnemy = cameraController.hitEnemy;
    const aiBefore = aiRobot.health;
    player.mesh.updateMatrixWorld(true);
    const aim = cameraController.aimPoint.clone();
    laserSystem.fire({ muzzleLeft: player.muzzleLeft, muzzleRight: player.muzzleRight, aimPoint: aim, source: player });
    return {
      hitEnemyWhileAiming: hitEnemy,
      aimDistanceToAiChest: +aim.distanceTo(aiChest).toFixed(2),
      damageDealt: aiBefore - aiRobot.health,
    };
  })()`);

  // ---- Test 5: click-to-fire input path (needs pointer lock) ----
  await requestLock();
  await sleep(150);
  out.clickPath = await js(`(() => {
    const { player, cameraController, laserSystem, input } = window.__probe;
    const V = player.position.constructor;
    input._dx = 0; input._dy = 0;
    cameraController.yaw = Math.PI / 2; cameraController.pitch = 0;
    cameraController.update(1/60);
    player.mesh.updateMatrixWorld(true);
    const aim = cameraController.aimPoint.clone();
    const n0 = laserSystem.beams.length;
    document.querySelector('#app canvas').dispatchEvent(new MouseEvent('mousedown', { button: 0 }));
    const fireFlag = input.fire;
    const spawned = laserSystem.beams.length - n0;
    let aimed = false;
    if (spawned > 0) {
      const b = laserSystem.beams[laserSystem.beams.length - 1];
      const axis = new V(0, 1, 0).applyQuaternion(b.mesh.quaternion);
      const muzzleR = player.muzzleRight.getWorldPosition(new V());
      aimed = aim.clone().sub(muzzleR).normalize().dot(axis) > 0.999;
    }
    document.dispatchEvent(new MouseEvent('mouseup', { button: 0 }));
    return { pointerLocked: input.pointerLocked, fireFlagWhileDown: fireFlag, beamsSpawned: spawned, beamAimedAtReticle: aimed };
  })()`, true);

  console.log('PROBE-RESULT ' + JSON.stringify(out, null, 2));
  app.exit(0);
}

app.whenReady().then(async () => {
  registerAppProtocol();
  const win = new BrowserWindow({
    width: 1280,
    height: 720,
    show: true,
    webPreferences: { contextIsolation: true, nodeIntegration: false },
  });
  await win.loadURL(`${APP_SCHEME}://app/index.html`);
  await runTests(win);
});

setTimeout(() => {
  console.log('PROBE-RESULT ' + JSON.stringify({ error: 'global timeout' }));
  app.exit(3);
}, 60000);
