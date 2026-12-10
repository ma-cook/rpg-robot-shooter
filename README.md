# FPS Robot Duel

A first-person robot duel game built as an Electron desktop app with Three.js. Battle AI robots inside a destructible city arena, laser cannons included.

## Prerequisites

- **Node.js 18+** — [https://nodejs.org](https://nodejs.org) (check with `node --version`)
- **npm** — ships with Node.js (check with `npm --version`)

## Getting Started

```bash
# 1. Install dependencies (three + electron)
npm install

# 2. Launch the game (starts the Electron app)
npm start
```

That's it — `npm start` runs `electron .` and opens the game window.

## Controls

| Input | Action |
| --- | --- |
| `W` / `A` / `S` / `D` | Move |
| Mouse | Aim (turn robot) |
| Left Click | Fire lasers |
| `V` | Toggle first-person / third-person camera |
| Click on canvas | Acquire pointer lock (needed for mouse aim) |

## Troubleshooting

**Performance issues / multi-threading not working**

The AI runs in a Web Worker backed by `SharedArrayBuffer` for lock-free shared memory. Browsers/Electron only expose `SharedArrayBuffer` when the page is served with cross-origin isolation headers:

```
Cross-Origin-Opener-Policy: same-origin
Cross-Origin-Embedder-Policy: require-corp
```

If COOP/COEP headers are missing, `SharedArrayBuffer` is unavailable and the AI falls back to single-threaded mode. The Electron main process (`electron/main.js`) sets these headers via `session.defaultSession.webRequest.onHeadersReceived`, so the game should be cross-origin isolated out of the box. If you serve the app with a custom server, make sure it sends these headers.