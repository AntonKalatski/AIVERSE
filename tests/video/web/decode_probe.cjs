// REEL web decode probe (tests/video/web/decode_probe.sh): serves the Emscripten build on localhost and opens it in
// headless Chromium; exit 0 once the page printed DONE (every picture of the clip decoded through WebCodecs).
const { chromium } = require('playwright');
const http = require('http'), fs = require('fs'), path = require('path');
(async () => {
  const dir = process.env.REEL_PROBE_DIR || process.cwd();
  const srv = http.createServer((q, r) => { const f = path.join(dir, q.url === '/' ? 'index.html' : q.url.slice(1)); try { const b = fs.readFileSync(f); r.writeHead(200, {'content-type': f.endsWith('.wasm') ? 'application/wasm' : f.endsWith('.js') ? 'text/javascript' : 'text/html'}); r.end(b); } catch { r.writeHead(404); r.end(); } }).listen(8767);
  const browser = await chromium.launch();
  const page = await browser.newPage();
  const lines = [];
  page.on('console', m => { lines.push(m.text()); console.log(m.text()); });
  await page.goto('http://localhost:8767/');
  for (let i = 0; i < 100 && !lines.some(l => l.startsWith('DONE') || l.startsWith('ERROR') || l.startsWith('FAIL')); ++i) await page.waitForTimeout(100);
  await browser.close(); srv.close();
  process.exit(lines.some(l => l.startsWith('DONE')) ? 0 : 1);
})();
