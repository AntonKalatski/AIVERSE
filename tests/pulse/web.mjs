// Real HTML5 game built with -DAIVERSE_WEB_PRE_JS="$PWD/tests/pulse/web-pre.js".
// node tests/pulse/web.mjs build/web web-pulse-smoke
import {chromium} from 'playwright';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const analyzer = fileURLToPath(new URL('../../tools/pulse/analyze.py', import.meta.url));
const root = path.resolve(process.argv[2] || 'build/web');
const out = path.resolve(process.argv[3] || 'web-pulse-smoke');
const resources = new Map([
  ['/index.html', 'text/html'], ['/index.js', 'text/javascript'],
  ['/index.wasm', 'application/wasm'], ['/index.data', 'application/octet-stream'],
]);
const bodyRequests = {'/index.data': 0, '/index.wasm': 0};
const server = http.createServer((req, res) => {
  const name = new URL(req.url, 'http://localhost').pathname;
  if (name === '/favicon.ico') return res.writeHead(204).end();
  if (!resources.has(name)) return res.writeHead(404).end();
  const file = path.join(root, name.slice(1));
  if (!fs.existsSync(file) || !fs.lstatSync(file).isFile()) return res.writeHead(404).end();
  if (name in bodyRequests) ++bodyRequests[name];
  res.writeHead(200, {'Content-Type': resources.get(name), 'Content-Length': fs.statSync(file).size,
    'Cache-Control': name in bodyRequests ? 'public, max-age=3600, immutable' : 'no-store'});
  fs.createReadStream(file).on('error', () => res.destroy()).pipe(res);
});

let stage = 'setup';
let context;
try {
  fs.mkdirSync(out, {mode: 0o700});
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  const url = 'http://127.0.0.1:' + server.address().port + '/index.html?map=0&spectate';
  stage = 'launch';
  // Use one fresh, temporary profile for both pages. A persistent context allows
  // Chromium's disk cache to retain large packaged assets between visits.
  context = await chromium.launchPersistentContext('', {viewport: {width: 640, height: 380}, args: [
    '--disk-cache-size=1073741824',
    '--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist',
  ]});
  let identity;
  for (const visit of ['cold', 'repeat']) {
    stage = visit + ' startup';
    const page = await context.newPage();
    // The engine reports its own elapsed time. Sample the navigation clock at
    // the same log call to include the shell, downloads and WASM startup.
    await page.addInitScript(() => {
      const log = console.log.bind(console);
      console.log = (...args) => {
        const match = /^\[loading\] first map frame in ([\d.]+) ms/.exec(String(args[0]));
        if (match && !window.pulseFirstMapFrame)
          window.pulseFirstMapFrame = {navigationMs: Math.round(performance.now()), clientMs: Number(match[1])};
        log(...args);
      };
    });
    let ready = false;
    let failed = false;
    page.on('pageerror', () => { failed = true; });
    page.on('requestfailed', () => { failed = true; });
    page.on('console', message => {
      const text = message.text();
      if (text.includes('[pulse] web capture ready')) ready = true;
      // Emscripten forwards routine engine stderr messages to console.error.
      if (message.type() === 'error' &&
          (!/^\[[\w./:-]+\]\s|^warning:\s/i.test(text) ||
           /error|fail|abort|exception|assert|panic|fatal|crash|invalid/i.test(text))) failed = true;
    });
    await page.goto(url, {waitUntil: 'domcontentloaded', timeout: 90000});
    stage = visit + ' capture completion';
    const deadline = Date.now() + 240000;
    while (!ready && !failed && Date.now() < deadline) await page.waitForTimeout(250);
    if (!ready || failed) throw new Error();
    stage = visit + ' WebGL2 and MEMFS';
    const {trace, first, transferred, assets, agent} = await page.evaluate(() => {
      const gl = document.getElementById('canvas').getContext('webgl2');
      if (!gl || gl.isContextLost() || getComputedStyle(document.getElementById('status')).display !== 'none')
        throw new Error();
      const resources = performance.getEntriesByType('resource').filter(entry => entry.name.startsWith(location.origin + '/'));
      const bytes = entries => entries.reduce((sum, item) => sum + item.transferSize, 0);
      const assets = ['/index.wasm', '/index.data'].map(name => {
        const entries = resources.filter(item => new URL(item.name).pathname === name);
        return {name, bytes: bytes(entries), encodedBytes: entries.reduce((n, item) => n + item.encodedBodySize, 0)};
      });
      return {trace: window.readPulseTestCapture(), first: window.pulseFirstMapFrame,
        transferred: bytes([...performance.getEntriesByType('navigation'), ...resources]), assets,
        agent: navigator.userAgent.match(/Chrome\/[\d.]+/)?.[0]};
    });
    if (!trace.endsWith('\n')) throw new Error();
    stage = visit + ' first map frame';
    if (!(first?.navigationMs > 0) || !(first.clientMs >= 0)) throw new Error();
    stage = visit + ' WASM and data cache';
    // Confirm both browser observations and actual server requests. A missing
    // resource timing entry cannot be counted as a cache hit.
    for (const asset of assets) {
      const size = fs.statSync(path.join(root, asset.name.slice(1))).size;
      if (bodyRequests[asset.name] !== 1 || asset.encodedBytes !== size ||
          (visit === 'cold' ? asset.bytes < size : asset.bytes !== 0)) throw new Error();
    }
    stage = visit + ' measured map frames';
    const rows = trace.trimEnd().split('\n').map(line => JSON.parse(line));
    const frames = rows.filter(f => 'f' in f && !f.startup);
    if (frames.length !== 16 || frames.at(-1).ctx.tick <= frames[0].ctx.tick || frames.some((f, index) =>
      f.f !== frames[0].f + index || !(f.ms > 0) || f.ctx.region !== 'map.0' ||
      (index && (f.ctx.tick < frames[index - 1].ctx.tick || !(f.t > frames[index - 1].t))) ||
      !Number.isInteger(f.ctx.tick) || f.ctx.events.includes('first_view') !== (index === 0) ||
      !Number.isFinite(f.s['platform.begin']) || !Number.isFinite(f.s['platform.end']))) throw new Error();
    stage = visit + ' analyzer';
    const report = JSON.parse(execFileSync('python3', ['-I', '-B', analyzer, '-'],
      {input: trace, encoding: 'utf8', timeout: 30000, stdio: ['pipe', 'pipe', 'pipe']}));
    if (report.summary.frames !== 16 || report.coverage.positionedFrames !== 16 ||
        report.mapRegion !== 'map.0' || !report.projectIdentity || !report.mapIdentity ||
        !report.hotspots.length || report.summary.peakMs !== Math.max(...frames.map(f => f.ms))) throw new Error();
    const key = report.projectIdentity + ':' + report.mapIdentity;
    if (identity && identity !== key) throw new Error();
    identity = key;
    stage = visit + ' rendered frame';
    const png = await page.screenshot({timeout: 90000});
    const colours = await page.evaluate(async encoded => {
      const img = new Image();
      img.src = 'data:image/png;base64,' + encoded;
      await img.decode();
      const canvas = document.createElement('canvas');
      canvas.width = canvas.height = 64;
      const ctx = canvas.getContext('2d');
      ctx.drawImage(img, 0, 0, 64, 64);
      return new Set(new Uint32Array(ctx.getImageData(0, 0, 64, 64).data.buffer)).size;
    }, png.toString('base64'));
    if (colours < 32 || failed) throw new Error();
    fs.writeFileSync(path.join(out, visit + '.jsonl'), trace, {flag: 'wx'});
    fs.writeFileSync(path.join(out, visit + '.png'), png, {flag: 'wx'});
    fs.writeFileSync(path.join(out, visit + '.json'), JSON.stringify(report) + '\n', {flag: 'wx'});
    const stats = {visit, browser: agent, network: 'localhost', firstMapFrame: first,
      transferredBytes: transferred, assets, frames: frames.length, colours,
      firstTick: frames[0].ctx.tick, lastTick: frames.at(-1).ctx.tick, worstFrame: report.summary.worstFrame};
    fs.writeFileSync(path.join(out, visit + '-metrics.json'), JSON.stringify(stats) + '\n', {flag: 'wx'});
    console.log(JSON.stringify(stats));
    await page.close();
  }
} catch {
  console.error('PULSE browser check failed during ' + stage);
  process.exitCode = 1;
} finally {
  if (context) await context.close();
  server.close();
}
