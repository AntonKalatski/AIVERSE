#!/usr/bin/env node
// Browser verdict for the WGSL corpus (WebGPU web backend, stage W0; see tools/webgpu/wgsl_corpus.py).
// Loads every <name>.wgsl from --dir into headless Chromium with WebGPU, compiles it with
// createShaderModule + getCompilationInfo, and for compute modules also builds a compute pipeline
// with layout 'auto' on a device that requests the adapter's maximum limits (catches binding-limit
// failures such as too many storage buffers per stage). Results are merged into <dir>/report.json.
//
//   node tools/webgpu/validate_wgsl.mjs --dir $OUT [--resume] [--timeout <s per module>] [--module-only] [--chromium <path>]
//
// --module-only skips compute pipeline creation: WGSL validation only, for modules too large for the
// software adapter's code generator (SwiftShader runs out of time or memory on a few big kernels).
//
// Cloud containers: WebGPU runs on SwiftShader; the page is served from localhost (secure context).
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import { createRequire } from 'node:module';

const args = Object.fromEntries(process.argv.slice(2).reduce((acc, v, i, a) => {
    if (v.startsWith('--')) acc.push([v.slice(2), a[i + 1] && !a[i + 1].startsWith('--') ? a[i + 1] : true]);
    return acc;
}, []));
const dir = args.dir;
if (!dir) { console.error('--dir required'); process.exit(2); }
const reportPath = path.join(dir, 'report.json');
const report = fs.existsSync(reportPath) ? JSON.parse(fs.readFileSync(reportPath, 'utf8')) : { shaders: {}, summary: {} };
const files = fs.readdirSync(dir).filter(f => f.endsWith('.wgsl') && !f.endsWith('.min.wgsl')).sort();

const server = http.createServer((req, res) => {
    if (req.url === '/') { res.writeHead(200, { 'content-type': 'text/html' }); res.end('<!doctype html><p>wgsl</p>'); return; }
    const f = path.join(dir, path.basename(decodeURIComponent(req.url)));
    if (!f.endsWith('.wgsl') || !fs.existsSync(f)) { res.writeHead(404); res.end(); return; }
    res.writeHead(200, { 'content-type': 'text/plain' }); res.end(fs.readFileSync(f));
});
await new Promise(r => server.listen(0, '127.0.0.1', r));
const port = server.address().port;

const require = createRequire(import.meta.url);
const { chromium } = require('playwright');
const launch = () => chromium.launch({
    executablePath: args.chromium || undefined,
    args: ['--headless=new', '--enable-unsafe-webgpu', '--ignore-gpu-blocklist', '--enable-features=Vulkan,WebGPU',
           '--disable-gpu-watchdog'],
});
let browser = null, page = null;
// A shader that kills the GPU process loses the device for the whole page (and sometimes the browser):
// start a fresh browser so later modules are judged on a healthy device.
async function openDevice() {
    if (browser) await browser.close().catch(() => {});
    browser = await launch();
    page = await browser.newPage();
    await page.goto(`http://localhost:${port}/`);
    return page.evaluate(async () => {
    if (!navigator.gpu) return { error: 'navigator.gpu missing' };
    const adapter = await navigator.gpu.requestAdapter();
    if (!adapter) return { error: 'no adapter' };
    const limits = {};
    for (const k of ['maxStorageBuffersPerShaderStage', 'maxSampledTexturesPerShaderStage', 'maxSamplersPerShaderStage',
                     'maxStorageTexturesPerShaderStage', 'maxUniformBuffersPerShaderStage', 'maxBindingsPerBindGroup',
                     'maxComputeWorkgroupStorageSize', 'maxComputeInvocationsPerWorkgroup', 'maxBindGroups'])
        limits[k] = adapter.limits[k];
    const features = [...adapter.features].filter(f => !f.startsWith('chromium-'));
    window.__newDevice = async () => {
        const a = await navigator.gpu.requestAdapter();
        window.__dev = await a.requestDevice({ requiredLimits: limits, requiredFeatures: features });
        window.__lost = false;
        window.__dev.lost.then(() => { window.__lost = true; });
    };
    await window.__newDevice();
    return { limits, features };
});
}
const info = await openDevice();
if (info.error) { console.error(info.error); await browser.close(); server.close(); process.exit(1); }

const counts = { ok: 0, fail: 0 };
const byStage = {};
const writeReport = () => fs.writeFileSync(reportPath, JSON.stringify(report, null, 1));
let done = 0;
for (const f of files) {
    const name = f.slice(0, -5);
    const stage = name.split('.').pop();
    done++;
    if (args.resume && report.shaders[name] && report.shaders[name].browser !== undefined) {
        const s = byStage[stage] || (byStage[stage] = { ok: 0, total: 0 });
        s.total++; s.ok += report.shaders[name].browser ? 1 : 0;
        counts[report.shaders[name].browser ? 'ok' : 'fail']++;
        continue;
    }
    // SwiftShader can take minutes on very large compute modules; a stuck module is judged
    // 'timeout' (not a WGSL error) and the browser is restarted.
    const timeoutMs = Number(args.timeout || 90) * 1000;
    const verdict = await Promise.race([page.evaluate(async ({ url, compute }) => {
      try {
        const dev = window.__dev;
        const code = await (await fetch(url)).text();
        dev.pushErrorScope('validation');
        const mod = dev.createShaderModule({ code });
        const ci = await mod.getCompilationInfo();
        const errs = ci.messages.filter(m => m.type === 'error').map(m => `${m.lineNum}:${m.linePos} ${m.message}`);
        let scope = await dev.popErrorScope();
        if (errs.length || scope) return { ok: false, error: errs[0] || scope.message };
        if (compute) {
            const entry = (code.match(/@compute[^\n]*\n?\s*fn\s+(\w+)/) || [])[1] || 'main';
            dev.pushErrorScope('validation');
            dev.createComputePipeline({ layout: 'auto', compute: { module: mod, entryPoint: entry } });
            scope = await dev.popErrorScope();
            if (scope) return { ok: false, error: 'pipeline: ' + scope.message.replace(/\s*\n\s*/g, ' | ') };
        }
        return { ok: true };
      } catch (e) {
        window.__lost = true;
        return { ok: false, error: 'device lost / exception: ' + String(e && e.message || e) };
      }
    }, { url: `/${encodeURIComponent(f)}`, compute: stage === 'comp' && !args['module-only'] }),
        new Promise(r => setTimeout(() => r({ ok: false, error: 'device lost / timeout (software adapter)' }), timeoutMs))]);
    if (!verdict.ok && /device lost/.test(verdict.error)) await openDevice();
    const e = report.shaders[name] || (report.shaders[name] = { stage, tint: true });
    e.browser = verdict.ok;
    if (!verdict.ok) e.browser_error = String(verdict.error).slice(0, 400);
    counts[verdict.ok ? 'ok' : 'fail']++;
    const s = byStage[stage] || (byStage[stage] = { ok: 0, total: 0 });
    s.total++; s.ok += verdict.ok ? 1 : 0;
    if (done % 20 === 0) { writeReport(); console.error(`[wgsl] ${done}/${files.length} ok=${counts.ok} fail=${counts.fail}`); }
}
const all = Object.values(report.shaders).filter(e => e.stage !== 'rq');
const passed = all.filter(e => e.tint && e.browser).length;
report.summary.browser = { adapter_limits: info.limits, features: info.features, by_stage: byStage, ...counts };
report.summary.end_to_end_ok = passed;
report.summary.end_to_end_total = all.length;
report.summary.end_to_end_pct = all.length ? Math.round(1000 * passed / all.length) / 10 : 0;
fs.writeFileSync(reportPath, JSON.stringify(report, null, 1));
console.log(JSON.stringify({ browser: counts, byStage, end_to_end: `${passed}/${all.length} (${report.summary.end_to_end_pct}%)` }, null, 1));
await browser.close();
server.close();
