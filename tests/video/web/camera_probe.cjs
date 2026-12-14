// REEL web camera probe (tests/video/web/camera_probe.sh): serves the Emscripten build on localhost and opens it in
// headless Chromium with a fake camera; exit 0 once the page printed DONE (30 camera frames through CameraCapture).
const { chromium } = require('playwright');
const http = require('http'), fs = require('fs'), path = require('path');
(async () => {
  const dir = process.env.REEL_PROBE_DIR || process.cwd();
  const srv = http.createServer((q, r) => { const f = path.join(dir, q.url === '/' ? 'index.html' : q.url.slice(1)); try { const b = fs.readFileSync(f); r.writeHead(200, {'content-type': f.endsWith('.wasm') ? 'application/wasm' : f.endsWith('.js') ? 'text/javascript' : 'text/html'}); r.end(b); } catch { r.writeHead(404); r.end(); } }).listen(8765);
  const browser = await chromium.launch({ args: ['--use-fake-device-for-media-stream', '--use-fake-ui-for-media-stream'] });
  const page = await browser.newPage();
  const lines = [];
  page.on('console', m => { lines.push(m.text()); console.log(m.text()); });
  await page.goto('http://localhost:8765/');
  for (let i = 0; i < 100 && !lines.some(l => l.startsWith('DONE') || l.startsWith('ERROR') || l.startsWith('OPENFAIL')); ++i) await page.waitForTimeout(100);
  await browser.close(); srv.close();
  process.exit(lines.some(l => l.startsWith('DONE')) ? 0 : 1);
})();
