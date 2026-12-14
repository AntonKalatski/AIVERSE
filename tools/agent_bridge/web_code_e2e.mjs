// livepatch-web-code end-to-end check (docs/livepatch.md "Web: code:<id> through side modules"): a web Debug build of
// the dynamic flavour (AIVERSE_NATIVE_HOT_RELOAD=ON on Emscripten) runs in headless Chromium against a running
// Agent Bridge; the MARKUP acceptance driver pauses, marks and sends; the scripted agent (e2e_agent.py --module)
// uploads the rebuilt side module and proposes code:<id>; the device fetches the module by hash, previews, accepts and
// resumes. Prints the driver's [markup-e2e] lines and exits 0 only when the receipt was accepted.
//
//   node tools/agent_bridge/web_code_e2e.mjs --dir $WEB_BUILD --home $BRIDGE_HOME --target code:income \
//        --module $WEB_BUILD/livepatch-modules/income.wasm [--port 8444] [--query 'map=0'] [--out DIR] [--comment TEXT]
//
// The bridge must run with the page origin allowed:
//   run_bridge.py start --host 127.0.0.1 --project $PROJECT --web-origin https://127.0.0.1:8444
// The page is served over HTTPS with the bridge's own server certificate (secure context for fetch); Chromium is
// started with --ignore-certificate-errors, the local stand-in for trusting ca.pem once. The build must be linked with
// -sEXPORTED_RUNTIME_METHODS=ENV so the harness can hand the driver its environment (pairing code, E2E switches).
import { createRequire } from 'node:module';
import https from 'node:https';
import fs from 'node:fs';
import path from 'node:path';
import { spawn, execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

// require() also finds a globally installed playwright (NODE_PATH), which an ES import does not.
const { chromium } = createRequire(import.meta.url)('playwright');
const args = Object.fromEntries(process.argv.slice(2).reduce((acc, a, i, all) => {
  if (a.startsWith('--')) acc.push([a.slice(2), all[i + 1] && !all[i + 1].startsWith('--') ? all[i + 1] : '1']);
  return acc;
}, []));
const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(args.dir ?? 'build/web');
const home = path.resolve(args.home ?? path.join(process.env.HOME ?? '.', '.aiverse', 'agent-bridge'));
const port = Number(args.port ?? 8444);
const out = path.resolve(args.out ?? 'web-code-e2e');
const target = args.target ?? 'code:income';
const query = args.query ?? 'map=0';
fs.mkdirSync(out, { recursive: true });
if (!args.module || !fs.existsSync(args.module)) { console.error('web_code_e2e: --module <side module .wasm> needed'); process.exit(2); }

const env = {
  AIVERSE_MARKUP_E2E: '1',
  AIVERSE_MARKUP_E2E_RESUME: '1',
  AIVERSE_MARKUP_E2E_DELAY_FRAMES: args.delay ?? '300',
  AIVERSE_MARKUP_E2E_COMMENT: args.comment ?? `Gold comes in too slowly. Change the module's code (${target}).`,
  AIVERSE_BRIDGE_PAIR_CODE: execFileSync('python3', [path.join(here, 'run_bridge.py'), '--home', home, 'pair', '--code-file',
    path.join(out, 'pair-code')], { encoding: 'utf8' }) && fs.readFileSync(path.join(out, 'pair-code'), 'utf8').trim().split('\n')[0],
};
fs.rmSync(path.join(out, 'pair-code'), { force: true });

// index.html with the driver's environment handed to Emscripten's ENV before main() runs.
const shell = fs.readFileSync(path.join(root, 'index.html'), 'utf8');
const inject = `<script>window.__aiverseE2eEnv=${JSON.stringify(env)};</script>`;
const page0 = shell.replace(/var Module = \{/, (m) => `${m}\n    preRun: [function (m) { Object.assign((m && m.ENV) || Module.ENV, window.__aiverseE2eEnv); }],`);
if (page0 === shell) { console.error('web_code_e2e: shell has no "var Module = {"'); process.exit(2); }
const html = page0.replace('<head>', `<head>${inject}`);
const types = { '.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm', '.data': 'application/octet-stream' };
const server = https.createServer({ cert: fs.readFileSync(path.join(home, 'server.pem')), key: fs.readFileSync(path.join(home, 'server.key')) },
  (req, res) => {
    const name = decodeURIComponent(new URL(req.url, 'https://x').pathname);
    if (name === '/' || name === '/index.html') { res.writeHead(200, { 'Content-Type': 'text/html' }); res.end(html); return; }
    const file = path.join(root, name);
    if (!file.startsWith(root) || !fs.existsSync(file) || fs.statSync(file).isDirectory()) { res.writeHead(404); res.end(); return; }
    res.writeHead(200, { 'Content-Type': types[path.extname(file)] ?? 'application/octet-stream' });
    fs.createReadStream(file).pipe(res);
  });
await new Promise((r) => server.listen(port, '127.0.0.1', r));

const lines = [];
let agent = null, agentExit = null, accepted = false, failed = '';
const browser = await chromium.launch({
  args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist',
         '--ignore-certificate-errors'],
});
try {
  const page = await browser.newPage({ viewport: { width: 1280, height: 760 }, ignoreHTTPSErrors: true });
  page.on('console', (m) => {
    const t = m.text();
    lines.push(t);
    if (t.includes('[markup-e2e]') || t.includes('[livepatch]')) console.log(t);
    if (t.includes('[markup-e2e]') && t.includes('FAIL')) failed = t;
    if (t.includes('feedback accepted by the bridge') && !agent) {
      // The agent side, exactly as a developer's agent: MCP over stdio, upload the module, propose its hash.
      agent = spawn('python3', [path.join(here, 'e2e_agent.py'), '--home', home, '--kind', 'Logic', '--target', target,
        '--module', path.resolve(args.module), '--wait', '60', '--wait-receipt', '240', '--save-dir', out],
      { stdio: ['ignore', 'pipe', 'inherit'] });
      agent.stdout.on('data', (d) => process.stdout.write(d));
      agent.on('exit', (code) => { agentExit = code; });
    }
    if (t.includes('accepted; receipt recorded on the bridge')) accepted = true;
  });
  page.on('pageerror', (e) => { lines.push(`pageerror: ${e.message}`); failed ||= `pageerror: ${e.message}`; });
  await page.goto(`https://127.0.0.1:${port}/index.html?${query}`);
  const limit = Date.now() + Number(args.seconds ?? 900) * 1000;
  let shotBefore = false;
  while (Date.now() < limit && !failed) {
    await page.waitForTimeout(1000);
    if (!shotBefore && lines.some((l) => l.includes('agent proposal received'))) {
      await page.screenshot({ path: path.join(out, '1-proposal.png') }); shotBefore = true;
    }
    if (accepted && agentExit !== null && lines.some((l) => l.includes('Resume pressed after accept'))) break;
  }
  if (accepted) {
    await page.waitForTimeout(Number(args.after ?? 20) * 1000);   // the resumed match runs the new code
    await page.screenshot({ path: path.join(out, '2-after-resume.png') });
  }
} finally {
  fs.writeFileSync(path.join(out, 'console.log'), lines.join('\n'));
  await browser.close();
  server.close();
  if (agent && agentExit === null) agent.kill();
}
const ok = accepted && agentExit === 0 && !failed;
console.log(ok ? 'WEB CODE E2E: accepted' : `WEB CODE E2E: FAILED ${failed || (accepted ? 'agent exit ' + agentExit : 'not accepted')}`);
process.exit(ok ? 0 : 1);
