#!/usr/bin/env node
// Web startup smoke test (issue #484, toolchain drift): load a served web build in Chromium, wait until it is
// interactive, and fail with a known fix when the Wasm runtime, heap views, cross-origin isolation, WebGL2 or
// shader linking break. Runs a cold visit and a repeat visit (browser cache kept) and reports both startup times.
//
//   node tools/web/smoke.mjs --url http://127.0.0.1:8000/ [--ready '<regex>'] [--timeout 180] [--settle 2]
//        [--size 1280x720] [--json report.json] [--chromium <path>] [--webgpu]
//
// Ready: the console matches --ready (default: the renderbench line "[init] warm-up: N real frames"), or, for a
// custom host without that line, Module.calledRun is true and a WebGL2 canvas exists. After ready it waits
// --settle seconds for late errors. Exit 0 when both visits are ready without errors, 1 otherwise.
import fs from 'node:fs';
import path from 'node:path';
import { createRequire } from 'node:module';

// Known failures and their fixes. Keep in sync with docs/renderbench-walk-web.md "Toolchain".
export const HINTS = [
    { match: /\bHEAP(8|U8|16|U16|32|U32|F32|F64|64|U64)\b.*(not defined|undefined)|(undefined|null).*\bHEAP(8|U8|16|U16|32|U32|F32|F64)\b/i,
      hint: 'Heap view not exported. Newer Emscripten versions no longer put HEAPF32 / HEAPU8 / ... on Module unless exported: link the host with -sEXPORTED_RUNTIME_METHODS=HEAPF32,HEAPU8 (the views it reads), or read them only after onRuntimeInitialized. Tested Emscripten: platform/web/emscripten-version.txt.' },
    { match: /timeout_high is not defined|_emscripten_run_callback_on_thread/,
      hint: 'Known Emscripten 3.1.x failure. Use the tested version: emsdk install $(cat platform/web/emscripten-version.txt) && emsdk activate <same>.' },
    { match: /SharedArrayBuffer|crossOriginIsolated|Cross-Origin-(Opener|Embedder)-Policy/i,
      hint: 'Threads need cross-origin isolation. Serve with tools/web/serve.py (COOP/COEP headers) or stage for a static host with tools/web/stage_static.py (service-worker isolation).' },
    { match: /(is not a function|is not defined).*\b(ccall|cwrap|FS|UTF8ToString|stringToUTF8|addFunction)\b|\b(ccall|cwrap|FS|UTF8ToString|stringToUTF8|addFunction)\b.*(is not a function|is not defined)/,
      hint: 'Runtime method not exported: add it to -sEXPORTED_RUNTIME_METHODS when linking the host.' },
    { match: /WebAssembly\.(instantiate|compile)|CompileError|LinkError|wasm.*(MIME|application\/wasm)/i,
      hint: 'Wasm failed to load: check that the .wasm is served as application/wasm (tools/web/serve.py does) and that the .js and .wasm come from the same build.' },
    { match: /(shader|program).*(compile|link).*(fail|error)|(compile|link) (status|error).*(shader|program)|ERROR: \d+:\d+/i,
      hint: 'Shader compile or link failed on this browser: the log above names the shader. WebGL2 is GLSL ES 3.00; check precision qualifiers and extensions.' },
    { match: /WebGL2? (is )?not (available|supported)|getContext\('webgl2'\) (returned|is) null|failed to create.*(WebGL|context)/i,
      hint: 'No WebGL2 context: hardware acceleration is off or the GPU is blocklisted. Headless Chromium needs --use-gl=angle --use-angle=swiftshader.' },
    { match: /CONTEXT_LOST_WEBGL|context lost/i,
      hint: 'WebGL context lost: usually GPU memory pressure. Try a lower tier (?tier=0) or a smaller window.' },
    { match: /Aborted\(|RuntimeError: (unreachable|memory access out of bounds)|Out of memory|Cannot enlarge memory/i,
      hint: 'Wasm runtime aborted. Memory: link with -sALLOW_MEMORY_GROWTH=1 or a larger -sINITIAL_MEMORY; otherwise rebuild with -sASSERTIONS=1 for the reason.' },
];

export function hintsFor(lines) {
    const out = [];
    for (const h of HINTS) {
        const line = lines.find(l => h.match.test(l));
        if (line && !out.some(o => o.hint === h.hint)) out.push({ line: line.slice(0, 300), hint: h.hint });
    }
    return out;
}

// Emscripten sends the engine's stderr as console errors too, so the console type says nothing: match the text.
export function isError(text) {
    if (/GL Driver Message .*Performance/.test(text)) return false;   // ANGLE performance notes, not failures
    return /\b(error|errors|failed|exception)\b|WebGL: |GL_INVALID|Aborted\(|is not defined|is not a function/i.test(text) && !/\b0 errors?\b/.test(text);
}

async function visit(browser, args, width, height, context) {
    const page = await context.newPage();
    const lines = [], errors = [];
    const ready = new RegExp(args.ready || '\\[init\\] warm-up: \\d+ real frames');
    let readyAt = 0;
    const started = Date.now();
    page.on('console', m => { const t = m.text(); lines.push(t); if (!readyAt && ready.test(t)) readyAt = Date.now(); if (isError(t)) errors.push(t); });
    page.on('pageerror', e => { const t = 'page error: ' + (e.stack || e); lines.push(t); errors.push(t); });
    page.on('requestfailed', r => {
        const t = `request failed: ${r.url()} (${r.failure()?.errorText})`; lines.push(t);
        // A page that falls back to WebGL2 aborts its WebGPU shader pack download on purpose (GfxWebGPU.cpp).
        if (!(/\/shaders\.wgslpack$/.test(new URL(r.url()).pathname) && r.failure()?.errorText === 'net::ERR_ABORTED')) errors.push(t);
    });
    await page.goto(args.url).catch(e => errors.push('navigation: ' + e.message));
    const deadline = started + Number(args.timeout || 180) * 1000;
    let customReady = false;
    while (!readyAt && Date.now() < deadline && !errors.some(e => e.startsWith('page error'))) {
        await page.waitForTimeout(500);
        if (!args.ready) {
            customReady = await page.evaluate(() => {
                const m = window.Module; const c = document.querySelector('canvas');
                return !!(m && m.calledRun && c && c.getContext('webgl2'));
            }).catch(() => false);
            if (customReady && !lines.some(l => /\[init\]/.test(l))) readyAt = Date.now();
        }
    }
    if (readyAt) await page.waitForTimeout(Number(args.settle ?? 2) * 1000);
    const env = await page.evaluate(() => ({
        crossOriginIsolated: self.crossOriginIsolated === true,
        webgl2: !!document.createElement('canvas').getContext('webgl2'),
        calledRun: !!(window.Module && window.Module.calledRun),
    })).catch(() => ({}));
    await page.close();
    return { readySeconds: readyAt ? (readyAt - started) / 1000 : null, ...env, errors: errors.slice(0, 50), hints: hintsFor(lines) };
}

async function main() {
    const require = createRequire(import.meta.url);
    const args = Object.fromEntries(process.argv.slice(2).reduce((acc, a, i, all) => {
        if (a.startsWith('--')) acc.push([a.slice(2), all[i + 1] && !all[i + 1].startsWith('--') ? all[i + 1] : 'true']);
        return acc;
    }, []));
    if (!args.url) { console.error('usage: smoke.mjs --url <served build> [--ready <regex>] [--timeout s] [--settle s] [--json out.json]'); process.exit(2); }
    const [width, height] = (args.size || '1280x720').split('x').map(Number);
    const { chromium } = require('playwright');
    // --webgpu: Chromium with WebGPU on (SwiftShader/Vulkan, docs/webgpu.md) for builds that start on WebGPU.
    const launch = { args: args.webgpu ? ['--enable-unsafe-webgpu', '--ignore-gpu-blocklist', '--enable-features=Vulkan,WebGPU',
                                          '--disable-features=SkiaGraphite', '--use-gl=angle', '--use-angle=vulkan']
                                       : ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'] };
    if (args.chromium) launch.executablePath = args.chromium;
    const browser = await chromium.launch(launch);
    const context = await browser.newContext({ viewport: { width, height } });   // one context: the repeat visit reuses the cache
    const cold = await visit(browser, args, width, height, context);
    const repeat = await visit(browser, args, width, height, context);
    const report = { url: args.url, browser: browser.version(), cold, repeat };
    await browser.close();
    for (const [name, v] of [['cold', cold], ['repeat', repeat]]) {
        console.log(`[smoke] ${name}: ${v.readySeconds !== null ? `ready in ${v.readySeconds.toFixed(2)} s` : 'NOT READY'}, isolated ${v.crossOriginIsolated}, webgl2 ${v.webgl2}, errors ${v.errors.length}`);
        for (const e of v.errors.slice(0, 5)) console.log(`[smoke]   ${e.slice(0, 200)}`);
        for (const h of v.hints) console.log(`[smoke]   fix: ${h.hint}`);
    }
    if (args.json) fs.writeFileSync(args.json, JSON.stringify(report, null, 1));
    process.exit(cold.readySeconds !== null && repeat.readySeconds !== null && !cold.errors.length && !repeat.errors.length ? 0 : 1);
}
if (process.argv[1] && path.resolve(process.argv[1]) === path.resolve(new URL(import.meta.url).pathname)) main();
