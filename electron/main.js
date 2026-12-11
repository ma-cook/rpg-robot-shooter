import { app, BrowserWindow, net, protocol, session } from 'electron';
import path from 'node:path';
import { pathToFileURL } from 'node:url';

/**
 * Custom scheme the app is served from. A file:// renderer has an OPAQUE
 * origin, where the COOP/COEP response headers needed for SharedArrayBuffer
 * silently break all worker loading (Chromium refuses to fetch worker
 * scripts for an isolated file:// context) — so the AI worker can never
 * start. A privileged standard scheme gives the renderer a real origin:
 * cross-origin isolation works AND module workers load normally.
 */
const APP_SCHEME = 'app';

/**
 * Relaunch marker: when present on the command line, WebGL runs through
 * SwiftShader (software) instead of the GPU.
 */
const SOFTWARE_WEBGL_FLAG = '--software-webgl';

// Chromium only allows the SwiftShader WebGL fallback when opted in, and this
// old-GPU path needs the GPU process out of the way. Must run before ready.
if (process.argv.includes(SOFTWARE_WEBGL_FLAG)) {
  app.commandLine.appendSwitch('disable-gpu');
  app.commandLine.appendSwitch('enable-unsafe-swiftshader');
}

// Must run before app is ready: makes app:// a standard, secure scheme with
// fetch/CORS support so module scripts, workers and CSP 'self' behave like
// on a real website.
protocol.registerSchemesAsPrivileged([
  {
    scheme: APP_SCHEME,
    privileges: { standard: true, secure: true, supportFetchAPI: true, corsEnabled: true, stream: true },
  },
]);

/**
 * Inject cross-origin isolation response headers (COOP/COEP) on every
 * response so the renderer is treated as a cross-origin isolated context
 * and SharedArrayBuffer becomes available to the game code.
 */
function enableSharedArrayBufferSupport() {
  session.defaultSession.webRequest.onHeadersReceived((details, callback) => {
    const responseHeaders = { ...details.responseHeaders };
    responseHeaders['Cross-Origin-Opener-Policy'] = ['same-origin'];
    responseHeaders['Cross-Origin-Embedder-Policy'] = ['require-corp'];
    callback({ responseHeaders });
  });
}

/**
 * Serve every file inside the app root from app:// (e.g. app://app/index.html)
 * and stamp responses with the isolation headers. Unlike file://, an app://
 * document is a genuine same-origin context: the AI's module worker can load,
 * and COOP/COEP still make SharedArrayBuffer available.
 */
function registerAppProtocol() {
  const root = path.resolve(app.getAppPath());
  protocol.handle(APP_SCHEME, (request) => {
    const pathname = decodeURIComponent(new URL(request.url).pathname);
    const filePath = path.resolve(root, '.' + pathname);
    // Only files inside the app are served; reject path escapes.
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

/**
 * Create the main game window (1280x720) with a sandboxed renderer.
 * @returns {BrowserWindow} the created main window
 */
export function createMainWindow() {
  const mainWindow = new BrowserWindow({
    width: 1280,
    height: 720,
    backgroundColor: '#0b0e14',
    webPreferences: {
      contextIsolation: true,
      nodeIntegration: false,
    },
  });

  mainWindow.loadURL(`${APP_SCHEME}://app/index.html`);
  return mainWindow;
}

/**
 * True when the renderer can create a WebGL2 context (three.js requires it).
 * GPUs too old for Chromium's ANGLE/D3D11 backend expose only WebGL1, which
 * makes THREE.WebGLRenderer throw on startup — so probe once, hidden.
 * @returns {Promise<boolean>}
 */
async function hasWebGL2() {
  const probe = new BrowserWindow({
    show: false,
    webPreferences: { contextIsolation: true, nodeIntegration: false },
  });
  try {
    await probe.loadURL('about:blank');
    return await probe.webContents.executeJavaScript(
      'Boolean(document.createElement("canvas").getContext("webgl2"))'
    );
  } catch {
    return false;
  } finally {
    probe.destroy();
  }
}

app.whenReady().then(async () => {
  registerAppProtocol();

  // Register header injection before the window loads so the very first
  // document response is already cross-origin isolated.
  enableSharedArrayBufferSupport();

  // Hardware WebGL2 unavailable (old GPU/blocked driver)? Relaunch once with
  // software WebGL so the game still runs instead of dying in buildGame().
  if (!process.argv.includes(SOFTWARE_WEBGL_FLAG) && !(await hasWebGL2())) {
    app.relaunch({ args: [...process.argv.slice(1), SOFTWARE_WEBGL_FLAG] });
    app.exit(0);
    return;
  }

  createMainWindow();
});

app.on('window-all-closed', () => {
  if (process.platform !== 'darwin') {
    app.quit();
  }
});

app.on('activate', () => {
  if (BrowserWindow.getAllWindows().length === 0) {
    createMainWindow();
  }
});
