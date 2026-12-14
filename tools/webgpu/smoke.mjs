#!/usr/bin/env node
// WebGPU web backend smoke (docs/webgpu.md, stages W1-W2). Serves a build of tests/webgpu/webgpu_smoke_app.cpp
// (webgpu-smoke.html, linked with -DAIVERSE_WEBGPU_SMOKE_PACK=<pack of its programs>) and checks, in headless
// Chromium:
//   1. ?gfx=webgpu                      -> platform picks WebGPU and draws the scene;
//   2. ?gfx=webgpu, navigator.gpu gone  -> falls back to WebGL2 on the same build and draws it;
//   3. ?gfx=webgl2                      -> WebGL2 draws it.
// The scene is a red-right / green-up gradient rendered into a target and drawn back through a textured quad,
// so each quadrant has a known colour: the device readback and the page screenshot must both show it.
//
//   node tools/webgpu/smoke.mjs --dir $WEB_BUILD [--page webgpu-smoke.html] [--json report.json]
//
// Cloud containers: WebGPU runs on SwiftShader; pages are served from localhost (secure context).
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import zlib from 'node:zlib';
import { createRequire } from 'node:module';

const args = Object.fromEntries(process.argv.slice(2).reduce((acc, v, i, a) => {
    if (v.startsWith('--')) acc.push([v.slice(2), a[i + 1] && !a[i + 1].startsWith('--') ? a[i + 1] : true]);
    return acc;
}, []));
const dir = args.dir;
const pageName = args.page || 'webgpu-smoke.html';
if (!dir || !fs.existsSync(path.join(dir, pageName))) { console.error(`--dir must hold ${pageName}`); process.exit(2); }

const types = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm', '.data': 'application/octet-stream' };
const server = http.createServer((req, res) => {
    const url = decodeURIComponent(req.url.split('?')[0]);
    const root = path.resolve(dir);   // a relative --dir must match the resolved prefix below, or every file 404s
    const f = path.join(root, path.normalize(url).replace(/^(\.\.[/\\])+/, ''));
    if (!f.startsWith(root) || !fs.existsSync(f) || fs.statSync(f).isDirectory()) { res.writeHead(404); res.end(); return; }
    res.writeHead(200, { 'content-type': types[path.extname(f)] || 'application/octet-stream',
                         'cross-origin-opener-policy': 'same-origin', 'cross-origin-embedder-policy': 'require-corp' });
    fs.createReadStream(f).pipe(res);
});
await new Promise(r => server.listen(0, '127.0.0.1', r));
const port = server.address().port;

// Minimal PNG reader (8-bit RGB/RGBA, non-interlaced) for pixels of a screenshot.
function pngPixel(buf, x, y) {
    let off = 8, w = 0, h = 0, ct = 0; const idat = [];
    while (off < buf.length) {
        const len = buf.readUInt32BE(off), type = buf.toString('ascii', off + 4, off + 8);
        const data = buf.subarray(off + 8, off + 8 + len);
        if (type === 'IHDR') { w = data.readUInt32BE(0); h = data.readUInt32BE(4); ct = data[9]; }
        if (type === 'IDAT') idat.push(data);
        off += 12 + len;
    }
    const bpp = ct === 6 ? 4 : 3, stride = w * bpp, raw = zlib.inflateSync(Buffer.concat(idat));
    const out = Buffer.alloc(h * stride);
    for (let r = 0; r < h; r++) {
        const f = raw[r * (stride + 1)], src = raw.subarray(r * (stride + 1) + 1, (r + 1) * (stride + 1));
        for (let i = 0; i < stride; i++) {
            const a = i >= bpp ? out[r * stride + i - bpp] : 0, b = r ? out[(r - 1) * stride + i] : 0;
            const c = r && i >= bpp ? out[(r - 1) * stride + i - bpp] : 0;
            let v = src[i];
            if (f === 1) v += a; else if (f === 2) v += b; else if (f === 3) v += (a + b) >> 1;
            else if (f === 4) { const p = a + b - c, pa = Math.abs(p - a), pb = Math.abs(p - b), pc = Math.abs(p - c); v += pa <= pb && pa <= pc ? a : pb <= pc ? b : c; }
            out[r * stride + i] = v & 255;
        }
    }
    const o = y * stride + x * bpp;
    return [out[o], out[o + 1], out[o + 2]];
}

const require = createRequire(import.meta.url);
const { chromium } = require('playwright');
const cases = [
    { name: 'webgpu', query: '?gfx=webgpu', expect: 'webgpu' },
    { name: 'fallback-no-navigator-gpu', query: '?gfx=webgpu', expect: 'webgl2', hideGpu: true },
    { name: 'webgl2', query: '?gfx=webgl2', expect: 'webgl2' },
];
const results = [];
for (const c of cases) {
    const browser = await chromium.launch({ args: ['--headless=new', '--enable-unsafe-webgpu', '--ignore-gpu-blocklist',
                                                   // ANGLE on Vulkan + no Graphite: with the default
                                                   // compositor, presenting a WebGPU canvas once breaks every
                                                   // later mapAsync ("valid external Instance reference no
                                                   // longer exists") on headless SwiftShader.
                                                   '--enable-features=Vulkan,WebGPU', '--disable-features=SkiaGraphite',
                                                   '--use-gl=angle', '--use-angle=vulkan'] });
    const page = await browser.newPage({ viewport: { width: 640, height: 400 } });
    const logs = [];
    page.on('console', m => logs.push(m.text()));
    page.on('pageerror', e => logs.push('pageerror: ' + e.message));
    if (c.hideGpu) await page.addInitScript(() => { try { Object.defineProperty(Navigator.prototype, 'gpu', { get: () => undefined }); } catch (e) {} });
    await page.goto(`http://localhost:${port}/${pageName}${c.query}`);
    let state = {};
    const t0 = Date.now();
    while (Date.now() - t0 < 60000) {
        state = await page.evaluate(() => ({ backend: window.Module && Module.aiverseSmokeBackend, frames: window.Module && Module.aiverseSmokeFrames || 0,
                                             capture: window.Module && Module.aiverseSmokeQuadrants && Module.aiverseSmokeQuadrants.length === 12 ? Module.aiverseSmokeQuadrants : null,
                                             reads: window.Module ? { support: Module.aiverseSmokeReadSupport || null, texel: Module.aiverseSmokeTexel || null,
                                                                      indices: Module.aiverseSmokeIndices } : null,
                                             timeline: window.Module ? Module.aiverseSmokeTimeline : undefined,
                                             scissor: window.Module ? Module.aiverseSmokeScissor : undefined }));
        if (state.frames >= 90 && state.capture && (state.backend !== 'webgpu' || state.timeline !== 0)) break;
        await page.waitForTimeout(250);
    }
    const canvas = await page.$('#canvas');
    const box = canvas && await canvas.boundingBox();
    let pixel = null;
    if (box) {
        const png = await page.screenshot({ clip: { x: box.x, y: box.y, width: Math.max(1, Math.floor(box.width)), height: Math.max(1, Math.floor(box.height)) } });
        const w = Math.floor(box.width), h = Math.floor(box.height);
        pixel = [];
        for (const [x, y] of [[w / 4, h / 4], [3 * w / 4, h / 4], [w / 4, 3 * h / 4], [3 * w / 4, 3 * h / 4]])
            pixel.push(...pngPixel(png, Math.floor(x), Math.floor(y)).slice(0, 3));
    }
    // Quadrants TL, TR, BL, BR at their centres: gradient (0.25|0.75, 0.75|0.25) -> about 64|191 per channel.
    const expected = [[0, 1], [1, 1], [0, 0], [1, 0]];   // [red high, green high]
    const quadOk = q => !!q && q.length === 12 && expected.every(([r, g], i) =>
        (r ? q[i * 3] > 150 : q[i * 3] < 100) && (g ? q[i * 3 + 1] > 150 : q[i * 3 + 1] < 100) && q[i * 3 + 2] < 30);
    const colourOk = quadOk(state.capture) && quadOk(pixel);
    // Async readbacks (WebGPU must support both; other backends are checked where they report support).
    const r = state.reads || {};
    const sup = r.support || [0, 0];
    const readsOk = (state.backend !== 'webgpu' || (sup[0] && sup[1])) &&
        (!sup[0] || (r.texel && r.texel[0] > 150 && r.texel[1] > 150 && r.texel[2] < 30)) && (!sup[1] || r.indices === 1);
    // GPU pass timeline (W5): WebGPU with timestamp queries returns labelled frames (>= 2 passes); -1 = unsupported.
    const timelineOk = state.backend !== 'webgpu' || state.timeline === -1 || state.timeline >= 2;
    // Scissor rects are top-left window coordinates on every backend: the top-right corner turns black, the bright bottom-right corner keeps the scene.
    const scissorOk = !!state.scissor && state.scissor[0] < 30 && state.scissor[1] > 150;
    const ok = state.backend === c.expect && state.frames >= 90 && colourOk && readsOk && timelineOk && scissorOk;
    results.push({ case: c.name, ok, backend: state.backend, frames: state.frames, capture: state.capture, screenshot: pixel, reads: state.reads,
                   log: logs.filter(l => /webgpu|WebGPU|WebGL|gfx|error/i.test(l)).slice(0, 12) });
    console.log(`${ok ? 'PASS' : 'FAIL'} ${c.name}: backend=${state.backend} frames=${state.frames} capture=${JSON.stringify(state.capture)} screenshot=${JSON.stringify(pixel)} reads=${JSON.stringify(state.reads)} timeline=${state.timeline} scissor=${JSON.stringify(state.scissor)}`);
    if (!ok) for (const l of logs.slice(-20)) console.log('   ', l);
    await browser.close();
}
server.close();
if (args.json) fs.writeFileSync(args.json, JSON.stringify(results, null, 1));
process.exit(results.every(r => r.ok) ? 0 : 1);
