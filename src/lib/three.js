// Local re-export of the three.js build shipped in node_modules.
//
// Why this file exists: the renderer is loaded from file:// on Electron 33
// (Chromium 130) with CSP script-src 'self'. An inline import map is blocked
// by that CSP, and external import map files (importmap.json, still present
// but inert) are only supported from Chromium 133+. Bare specifiers such as
// `import * as THREE from 'three'` therefore fail to resolve under file://,
// so every module imports from this relative path instead.
export * from '../../node_modules/three/build/three.module.js';
