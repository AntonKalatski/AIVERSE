// AIVERSE XR stage X9b: runs the Emscripten WebXR host test (tests/xr/web/build.sh output) in headless Chromium with
// a mocked navigator.xr: VR session with a right controller, then an AR session with a screen tap and a plane.
// Usage: node tests/xr/web/run.mjs <build-dir>
import http from 'node:http';
import { readFileSync, existsSync } from 'node:fs';
import path from 'node:path';
import { createRequire } from 'node:module';
const require = createRequire(import.meta.url);
const { chromium } = require('playwright');
const dir = process.argv[2];
if (!dir || !existsSync(path.join(dir, 'index.html'))) { console.error('usage: node run.mjs <build-dir>'); process.exit(2); }
const types = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm' };
const server = http.createServer((req, res) => {
  const file = path.join(dir, path.normalize(decodeURIComponent(req.url.split('?')[0])).replace(/^([/\\])+/, '') || 'index.html');
  if (!file.startsWith(path.resolve(dir)) && !file.startsWith(dir)) { res.writeHead(403); res.end(); return; }
  try { res.writeHead(200, { 'content-type': types[path.extname(file)] || 'application/octet-stream' }); res.end(readFileSync(file)); }
  catch { res.writeHead(404); res.end(); }
});
await new Promise((r) => server.listen(0, '127.0.0.1', r));
const url = `http://127.0.0.1:${server.address().port}/index.html`;

// Mock WebXR, installed before the page's scripts run.
const mock = () => {
  const pose = (x, y, z, q = [0, 0, 0, 1]) => ({ transform: { position: { x, y, z }, orientation: { x: q[0], y: q[1], z: q[2], w: q[3] } } });
  const proj = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1.0002, -1, 0, 0, -0.20002, 0];
  window.__xr = { frames: 0, ended: 0 };
  class Session extends EventTarget {
    constructor(mode) {
      super(); this.mode = mode; this.environmentBlendMode = mode === 'immersive-ar' ? 'alpha-blend' : 'opaque'; this.renderState = {};
      const right = { handedness: 'right', targetRayMode: 'tracked-pointer', gripSpace: { s: 'g' }, targetRaySpace: { s: 'a' },
        gamepad: { mapping: 'xr-standard', buttons: [{ value: 0.6, pressed: false, touched: true }], axes: [] } };
      const tap = { handedness: 'none', targetRayMode: 'screen', targetRaySpace: { s: 't' } };
      this.inputSources = mode === 'immersive-ar' ? [tap] : [right];
      this.spaces = new Map([[right.gripSpace, pose(0.2, 1.1, -0.3)], [right.targetRaySpace, pose(0.2, 1.1, -0.3)], [tap.targetRaySpace, pose(0, 1.4, 0)]]);
      this.plane = { orientation: 'horizontal', planeSpace: { s: 'p' }, polygon: [{ x: -1, z: -1 }, { x: 1, z: -1 }, { x: 1, z: 1 }, { x: -1, z: 1 }] };
      this.spaces.set(this.plane.planeSpace, pose(0, 0, -1));
      this.endedFlag = false;
    }
    updateRenderState(s) { Object.assign(this.renderState, s); }
    requestReferenceSpace(type) { return type === 'local-floor' ? Promise.resolve({ type }) : Promise.reject(new Error('no')); }
    requestAnimationFrame(cb) {
      if (this.endedFlag) return 0;
      return setTimeout(() => {
        const session = this, views = [Object.assign(pose(-0.03, 1.6, 0), { projectionMatrix: proj, eye: 'left' }), Object.assign(pose(0.03, 1.6, 0), { projectionMatrix: proj, eye: 'right' })];
        const frame = { session, predictedDisplayTime: performance.now(),
          getViewerPose: () => Object.assign(pose(0, 1.6, 0), { views }),
          getPose: (space) => session.spaces.get(space) || null,
          detectedPlanes: session.mode === 'immersive-ar' ? new Set([session.plane]) : undefined };
        window.__xr.frames++;
        cb(performance.now(), frame);
      }, 16);
    }
    end() { this.endedFlag = true; window.__xr.ended++; this.dispatchEvent(new Event('end')); return Promise.resolve(); }
  }
  window.XRWebGLLayer = class { constructor(session, gl) { this.framebuffer = gl.createFramebuffer(); }
    getViewport(view) { return view.eye === 'left' ? { x: 0, y: 0, width: 800, height: 900 } : { x: 800, y: 0, width: 800, height: 900 }; } };
  // No XR device in headless Chromium: the real makeXRCompatible rejects, so the mock resolves it.
  WebGL2RenderingContext.prototype.makeXRCompatible = () => Promise.resolve();
  Object.defineProperty(navigator, 'xr', { value: {
    isSessionSupported: (m) => Promise.resolve(m === 'immersive-vr' || m === 'immersive-ar'),
    requestSession: (m) => Promise.resolve(new Session(m)) } });
};

const fail = (m) => { console.error('webxr host web test failed: ' + m); process.exitCode = 1; };
const browser = await chromium.launch({ args: ['--use-angle=swiftshader', '--enable-unsafe-swiftshader'] });
try {
  const page = await browser.newPage();
  page.on('console', (m) => { if (m.type() === 'error' || m.type() === 'warning') console.error('[page] ' + m.text()); });
  page.on('pageerror', (e) => console.error('[pageerror] ' + e.message));
  await page.addInitScript(mock);
  await page.goto(url);
  await page.waitForFunction(() => window.Module && Module._test_value && Module._test_value(0) > 3, null, { timeout: 30000 });
  const v = (i) => page.evaluate((k) => Module._test_value(k), i);
  await page.waitForFunction(() => Module._test_supported(0) === 1 && Module._test_supported(1) === 1, null, { timeout: 5000 });
  if (await page.evaluate(() => Module._test_available()) !== 1) fail('not available');
  // VR session.
  if (await page.evaluate(() => Module._test_start(0)) !== 1) fail('start refused');
  await page.waitForFunction(() => Module._test_value(1) >= 5, null, { timeout: 10000 });
  const windowDuring = await v(0);
  await page.waitForTimeout(200);
  if ((await v(0)) !== windowDuring) fail('window loop kept running during the XR session');
  if ((await v(8)) !== 1 || (await v(9)) !== 0) fail('not active in VR');
  if ((await v(2)) !== 2) fail('views ' + (await v(2)));
  if ((await v(4)) !== 1 || (await v(10)) < 2 || (await v(3)) <= 0) fail('present/framebuffer ' + (await v(4)) + ' ' + (await v(3)));
  if ((await v(5)) !== 60) fail('UseRightAmount via InputFlow = ' + (await v(5)));
  await page.evaluate(() => Module._test_end());
  await page.waitForTimeout(150);
  if ((await v(8)) !== 0) fail('still active after end');
  const windowAfter = await v(0);
  await page.waitForTimeout(200);
  if ((await v(0)) <= windowAfter) fail('window loop did not resume');
  // AR session: screen tap and a plane reach the engine.
  const before = await v(1);
  if (await page.evaluate(() => Module._test_start(1)) !== 1) fail('AR start refused');
  await page.waitForFunction((b) => Module._test_value(1) >= b + 3, before, { timeout: 10000 });
  if ((await v(9)) !== 1 || (await v(6)) !== 1 || (await v(7)) !== 1) fail('AR mode/screen/planes ' + (await v(9)) + ' ' + (await v(6)) + ' ' + (await v(7)));
  await page.evaluate(() => Module._test_end());
  if (!process.exitCode) console.log('webxr host: install, support query, VR session (loop pause, views, present, InputFlow), end/resume, AR session (screen pointer, planes) passed');
} finally {
  await browser.close();
  server.close();
}
