#!/usr/bin/env node
// Walk regression captures (issue #484): open a served web walk build at each named pose of the recipe
// (walk.poses, ?start=<name>), freeze time, save the still and the run report, and compare with an earlier run.
//
//   node tools/web/walk_regress.mjs --url http://127.0.0.1:8000/ --poses door,hall,yard,breach --out regress/after \
//        [--compare regress/before] [--time 0.5] [--frames 120] [--size 1280x720] [--timeout 300] [--chromium <path>]
//
// Writes <out>/<pose>.ppm, <out>/<pose>.report.json and <out>/summary.json:
//   per pose: framePacing p50 / p95 (wall-clock frame intervals while holding the pose, not GPU time),
//   gpuTimingSupported and gpuPasses (GPU queries; null when the browser exposes none), dynamic GI
//   convergence, light-cache stale inputs, WebGL / page errors, and with --compare the image difference
//   (PSNR, mean absolute error, changed pixels) and the timing deltas.
// Exit code 1 when a pose fails to capture or a page error occurs. Same browser, size and device for both runs.
import fs from 'node:fs';
import path from 'node:path';
import { createRequire } from 'node:module';

const require = createRequire(import.meta.url);
const args = Object.fromEntries(process.argv.slice(2).reduce((acc, a, i, all) => {
    if (a.startsWith('--')) acc.push([a.slice(2), all[i + 1] && !all[i + 1].startsWith('--') ? all[i + 1] : 'true']);
    return acc;
}, []));
if (!args.url || !args.poses || !args.out) {
    console.error('usage: walk_regress.mjs --url <served build> --poses a,b,c --out <dir> [--compare <dir>] [--time 0.5] [--frames 120] [--size WxH] [--timeout s]');
    process.exit(2);
}
const poses = args.poses.split(',').map(s => s.trim()).filter(Boolean);
const [width, height] = (args.size || '1280x720').split('x').map(Number);
const timeoutMs = Number(args.timeout || 300) * 1000;
fs.mkdirSync(args.out, { recursive: true });

function readPpm(file) {
    const b = fs.readFileSync(file);
    const fields = []; let i = 0;
    while (fields.length < 4) {
        while (/\s/.test(String.fromCharCode(b[i]))) ++i;
        if (b[i] === 0x23) { while (b[i] !== 0x0a) ++i; continue; }
        let s = ''; while (!/\s/.test(String.fromCharCode(b[i]))) s += String.fromCharCode(b[i++]);
        fields.push(s);
    }
    return { width: Number(fields[1]), height: Number(fields[2]), data: b.subarray(i + 1) };
}

export function compareImages(a, b) {
    if (a.width !== b.width || a.height !== b.height) return { error: `size ${a.width}x${a.height} vs ${b.width}x${b.height}` };
    let se = 0, ae = 0, changed = 0; const n = a.width * a.height;
    for (let p = 0; p < n; ++p) {
        let worst = 0;
        for (let c = 0; c < 3; ++c) { const d = a.data[p * 3 + c] - b.data[p * 3 + c]; se += d * d; ae += Math.abs(d); worst = Math.max(worst, Math.abs(d)); }
        if (worst > 8) ++changed;
    }
    const mse = se / (n * 3);
    return { psnr: mse === 0 ? Infinity : 10 * Math.log10(255 * 255 / mse), meanAbs: ae / (n * 3), changedPixels: changed / n };
}

function pick(report) {
    const w = report.walk || {};
    return {
        pose: report.walkPose ?? null,
        complete: report.complete === true,
        error: report.error || '',
        framePacing: w.framePacing ? { frames: w.framePacing.frames, p50Ms: w.framePacing.p50Ms, p95Ms: w.framePacing.p95Ms, maxMs: w.framePacing.maxMs } : null,
        gpuTimingSupported: report.gpuTimingSupported === true,
        gpuPasses: report.gpuTimingSupported ? (report.gpuPasses ?? null) : null,
        dynamicGiConvergenceMs: report.dynamicGiConvergenceMs ?? null,
        lightCacheChangedInputs: report.lightCacheChangedInputs ?? [],
        pipelineBuild: report.pipelineBuild ?? null,
    };
}

async function main() {
    const { chromium } = require('playwright');
    const launch = { args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'] };
    if (args.chromium) launch.executablePath = args.chromium;
    const browser = await chromium.launch(launch);
    const summary = { url: args.url, size: `${width}x${height}`, browser: browser.version(), poses: {} };
    let failed = false;
    for (const pose of poses) {
        const page = await browser.newPage({ viewport: { width, height } });
        const errors = [];
        // The engine's stderr arrives as console errors too: keep only real problems.
        page.on('console', m => { const t = m.text(); if (/\b(error|errors|failed|invalid|exception|abort(ed)?)\b|WebGL: |GL_INVALID/i.test(t) && !/\b0 errors\b/.test(t)) errors.push(t); });
        page.on('pageerror', e => errors.push('page error: ' + e));
        const q = new URLSearchParams({ start: pose, capture: '/tmp/capture.ppm', 'capture-frames': String(args.frames || 120), 'freeze-time': String(args.time ?? 0.5) });
        const url = args.url + (args.url.includes('?') ? '&' : '?') + q;
        const started = Date.now();
        await page.goto(url);
        const report = await page.waitForFunction(() => window.aiverseReport, null, { timeout: timeoutMs, polling: 1000 })
            .then(h => h.jsonValue()).catch(() => null);
        const entry = { seconds: (Date.now() - started) / 1000, errors };
        if (report) {
            fs.writeFileSync(path.join(args.out, `${pose}.report.json`), JSON.stringify(report, null, 1));
            Object.assign(entry, pick(report));
            const bytes = await page.evaluate(() => window.aiverseCapture ? Array.from(window.aiverseCapture) : []);
            if (bytes.length) fs.writeFileSync(path.join(args.out, `${pose}.ppm`), Buffer.from(bytes));
            else entry.errors.push('no capture');
        } else entry.errors.push(`no report within ${timeoutMs / 1000} s`);
        if (args.compare) {
            const before = path.join(args.compare, `${pose}.ppm`), after = path.join(args.out, `${pose}.ppm`);
            if (fs.existsSync(before) && fs.existsSync(after)) entry.image = compareImages(readPpm(before), readPpm(after));
            const old = path.join(args.compare, `${pose}.report.json`);
            if (fs.existsSync(old) && entry.framePacing) {
                const p = pick(JSON.parse(fs.readFileSync(old, 'utf8'))).framePacing;
                if (p) entry.framePacingDelta = { p50Ms: +(entry.framePacing.p50Ms - p.p50Ms).toFixed(3), p95Ms: +(entry.framePacing.p95Ms - p.p95Ms).toFixed(3) };
            }
        }
        failed ||= entry.errors.length > 0 || !entry.complete;
        summary.poses[pose] = entry;
        const img = entry.image ? (entry.image.error ? ` image ${entry.image.error}` : ` ${entry.image.psnr === Infinity ? 'identical' : 'PSNR ' + entry.image.psnr.toFixed(1) + ' dB'}, changed ${(entry.image.changedPixels * 100).toFixed(2)}%`) : '';
        const fp = entry.framePacing ? ` p50 ${entry.framePacing.p50Ms} ms p95 ${entry.framePacing.p95Ms} ms` : '';
        console.log(`[regress] ${pose}: ${entry.complete ? 'ok' : 'FAILED'}${fp}${img}${entry.gpuTimingSupported ? '' : ' (GPU timing unavailable)'}${entry.errors.length ? ' errors: ' + entry.errors.length : ''}`);
        await page.close();
    }
    await browser.close();
    fs.writeFileSync(path.join(args.out, 'summary.json'), JSON.stringify(summary, null, 1));
    console.log(`[regress] summary: ${path.join(args.out, 'summary.json')}`);
    process.exit(failed ? 1 : 0);
}
if (process.argv[1] && path.resolve(process.argv[1]) === path.resolve(new URL(import.meta.url).pathname)) main();
