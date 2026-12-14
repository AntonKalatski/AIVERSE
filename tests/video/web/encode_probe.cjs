// REEL web encode probe (tests/video/web/encode_probe.sh): serves the Emscripten build on localhost, opens it in
// headless Chromium and, once the page printed DONE, copies /clip.mp4 and /ref.rgba out of MEMFS into REEL_PROBE_DIR.
const { chromium } = require('playwright');
const http = require('http'), fs = require('fs'), path = require('path');
(async () => {
  const dir = process.env.REEL_PROBE_DIR || process.cwd();
  const srv = http.createServer((q, r) => { const f = path.join(dir, q.url === '/' ? 'index.html' : q.url.slice(1)); try { const b = fs.readFileSync(f); r.writeHead(200, {'content-type': f.endsWith('.wasm') ? 'application/wasm' : f.endsWith('.js') ? 'text/javascript' : 'text/html'}); r.end(b); } catch { r.writeHead(404); r.end(); } }).listen(8768);
  const browser = await chromium.launch();
  const page = await browser.newPage();
  // REEL_PROBE_SLOW_SUPPORT=1: the support question never answers, so recording starts with the WebCodecs AAC
  // encoder and must fall back to PCM when it fails (ClipRecorder run-time fallback).
  if (process.env.REEL_PROBE_SLOW_SUPPORT === '1')
    await page.addInitScript(() => { if (window.AudioEncoder) AudioEncoder.isConfigSupported = () => new Promise(() => {}); });
  const lines = [];
  page.on('console', m => { lines.push(m.text()); console.log(m.text()); });
  await page.goto('http://localhost:8768/');
  for (let i = 0; i < 300 && !lines.some(l => l.startsWith('DONE') || l.startsWith('FAIL')); ++i) await page.waitForTimeout(100);
  const done = lines.find(l => l.startsWith('DONE'));
  if (done) {
    const file = done.match(/path=(\S+)/)[1];
    for (const [from, to] of [[file, 'web' + path.extname(file)], ['/ref.rgba', 'ref.rgba']]) {
      const b64 = await page.evaluate(p => { const a = Module.FS.readFile(p); let s = ''; for (let i = 0; i < a.length; i += 0x8000) s += String.fromCharCode.apply(null, a.subarray(i, i + 0x8000)); return btoa(s); }, from);
      fs.writeFileSync(path.join(dir, to), Buffer.from(b64, 'base64'));
    }
  }
  await browser.close(); srv.close();
  process.exit(done ? 0 : 1);
})();
