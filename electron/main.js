import { app, BrowserWindow, session } from 'electron';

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

  mainWindow.loadFile('index.html');
  return mainWindow;
}

app.whenReady().then(() => {
  // Register header injection before the window loads so the very first
  // document response is already cross-origin isolated.
  enableSharedArrayBufferSupport();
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
