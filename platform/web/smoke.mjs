// Smoke test for the web build: serves the build folder, opens it in headless Chromium (WebGL2 via
// SwiftShader), starts a spectated bot match through the URL (?map=0&spectate), and fails on
// page/console errors, a missing WebGL2 context, or a blank frame.
//
//   npm install --no-save playwright && npx playwright install chromium
//   node platform/web/smoke.mjs <build dir with index.html> [out dir] [seconds] [query]
// AIVERSE_SMOKE_REQUIRE_MATCH=1 requires the engine's first-map-frame log.
// AIVERSE_SMOKE_VIEWPORT=WxH (default 1280x760) sizes the page, e.g. 640x380 for a heavy scene on a software-GL runner.
import { chromium } from 'playwright';
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';

const root = path.resolve(process.argv[2] ?? 'build/web');
const outDir = path.resolve(process.argv[3] ?? 'web-smoke');
const seconds = Number(process.argv[4] ?? 20);
const query = process.argv[5] ?? 'map=0&spectate';
const requireMatch = process.env.AIVERSE_SMOKE_REQUIRE_MATCH === '1';
fs.mkdirSync(outDir, { recursive: true });

const types = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm', '.data': 'application/octet-stream' };
const server = http.createServer((req, res) => {
  const file = path.join(root, decodeURIComponent(new URL(req.url, 'http://x').pathname));
  if (!file.startsWith(root) || !fs.existsSync(file) || fs.statSync(file).isDirectory()) { res.writeHead(404); res.end(); return; }
  res.writeHead(200, { 'Content-Type': types[path.extname(file)] ?? 'application/octet-stream' });
  fs.createReadStream(file).pipe(res);
});
await new Promise((r) => server.listen(0, '127.0.0.1', r));
const url = `http://127.0.0.1:${server.address().port}/index.html?${query}`;

const errors = [];
const log = [];
const browser = await chromium.launch({
  args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist'],
});
let failed = false;
try {
  // AIVERSE_SMOKE_VIEWPORT=WxH: a smaller canvas for heavy scenes on software GL runners (SwiftShader is fill-bound).
  const [vw, vh] = (process.env.AIVERSE_SMOKE_VIEWPORT ?? '1280x760').split('x').map(Number);
  const page = await browser.newPage({ viewport: { width: vw > 0 ? vw : 1280, height: vh > 0 ? vh : 760 } });
  if (process.env.AIVERSE_SMOKE_NO_PARALLEL_SHADER_COMPILE === '1') {
    // Exercise the non-KHR route even when SwiftShader supports it.
    await page.addInitScript(() => {
      const proto = WebGL2RenderingContext.prototype;
      const supported = proto.getSupportedExtensions;
      const extension = proto.getExtension;
      const isParallel = (name) => String(name).toLowerCase().includes('parallel_shader_compile');
      proto.getSupportedExtensions = function () {
        const list = supported.call(this);
        return list && list.filter((name) => !isParallel(name));
      };
      proto.getExtension = function (name) {
        return isParallel(name) ? null : extension.call(this, name);
      };
    });
  }
  // Emscripten prints the engine's stderr through console.error, so tagged engine log lines
  // ("[pack] mounted ...", "[spectrafx-entities] ...") and Emscripten's "warning: ..." notes arrive
  // as errors. They count only when they say that something failed.
  const failure = /error|fail|abort|exception|assert|panic|fatal|crash|invalid/i;
  const engineLog = (t) => (/^\[[\w./:-]+\]\s/.test(t) || /^warning:\s/i.test(t)) && !failure.test(t);
  page.on('console', (m) => {
    log.push(`[${m.type()}] ${m.text()}`);
    if (m.type() === 'error' && !engineLog(m.text())) errors.push(m.text());
  });
  page.on('pageerror', (e) => errors.push(`pageerror: ${e.message}`));
  page.on('requestfailed', (r) => {
    // A page that falls back to WebGL2 aborts its WebGPU shader pack download on purpose (GfxWebGPU.cpp).
    if (/\/shaders\.wgslpack$/.test(new URL(r.url()).pathname) && r.failure()?.errorText === 'net::ERR_ABORTED') return;
    errors.push(`request failed: ${r.url()}`);
  });

  await page.goto(url);
  // Loading is done when the shell hides its status line (content preloaded, runtime started).
  await page.waitForFunction(() => getComputedStyle(document.getElementById('status')).display === 'none', null, { timeout: 60000 });
  // This route deliberately finishes warmup before starting gameplay.
  // A splash screenshot alone must not count as a successful smoke.
  if (process.env.AIVERSE_SMOKE_NO_PARALLEL_SHADER_COMPILE === '1') {
    await page.waitForFunction(() => {
      // The C++ shell publishes this through the browser console; see
      // the Node-side log check below after each browser event-loop turn.
      return !!document.querySelector('canvas');
    }, null, { timeout: 60000 });
    const limit = Date.now() + 180000;
    while (!log.some((line) => line.includes('[loading] map assets ready')) && Date.now() < limit)
      await page.waitForTimeout(250);
    if (!log.some((line) => line.includes('[loading] map assets ready')))
      throw new Error('non-KHR map loading did not finish');
  }
  if (requireMatch) {
    // A nonblank menu or an error screen does not prove that the match started.
    const marker = /\[loading\].*first map frame/i;
    const deadline = Date.now() + 180000;
    while (!log.some(line => marker.test(line))) {
      if (errors.length) throw new Error('client reported errors before first map frame');
      if (Date.now() >= deadline) throw new Error('no first map frame log');
      await page.waitForTimeout(250);
    }
  }
  await page.waitForTimeout(seconds * 1000);

  const shot = path.join(outDir, 'web.png');
  // SwiftShader draws a frame of the match in 2-3 s, and the screenshot waits for a new frame.
  await page.screenshot({ path: shot, timeout: 120000 });

  // Analyse the screenshot in a 2D canvas: a rendered match has many distinct colours.
  const b64 = fs.readFileSync(shot).toString('base64');
  const probe = await browser.newPage();
  const stats = await probe.evaluate(async (src) => {
    const img = new Image(); img.src = src; await img.decode();
    const c = document.createElement('canvas'); c.width = img.width; c.height = img.height;
    const g = c.getContext('2d'); g.drawImage(img, 0, 0);
    const d = g.getImageData(0, 0, c.width, c.height).data;
    const colours = new Set(); let lum = 0, n = 0;
    for (let y = 0; y < c.height; y += Math.max(1, c.height >> 6))
      for (let x = 0; x < c.width; x += Math.max(1, c.width >> 6)) {
        const i = (y * c.width + x) * 4;
        colours.add((d[i] << 16) | (d[i + 1] << 8) | d[i + 2]);
        lum += d[i] * 0.3 + d[i + 1] * 0.59 + d[i + 2] * 0.11; n++;
      }
    return { colours: colours.size, lum: lum / n };
  }, `data:image/png;base64,${b64}`);
  console.log(`screenshot: ${stats.colours} distinct sampled colours, mean luminance ${stats.lum.toFixed(0)}`);
  if (stats.colours < 32 || stats.lum < 8) errors.push('frame is blank — WebGL2 rendering is broken');
} catch (e) {
  errors.push(String(e));
} finally {
  fs.writeFileSync(path.join(outDir, 'console.txt'), log.join('\n') + '\n');
  await browser.close();
  server.close();
}
if (errors.length) {
  failed = true;
  for (const e of errors) console.log(`::error::web: ${e}`);
}
console.log(failed ? 'Web smoke test FAILED' : 'Web smoke test passed');
process.exit(failed ? 1 : 0);
