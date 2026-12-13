// Capture of the Studio modeling workbench's "Moving parts and joints" section against the real headless authoring
// CLI (aiverse_modeling, the same Workspace operations as MCP; no mock data for modeling_* ops).
// Usage: node tools/modeling/capture_joints_panel.mjs <aiverse_modeling> <project dir> <model.lua> <out.png>
// The project dir needs game.json and rules.json. Needs the Studio dev server: (cd apps/studio-web && npx vite --port 5199).
// Other Studio methods use src/mock.ts. The preview image is the CPU view render (modeling_view), not the editor's GPU one.
import { spawn } from 'node:child_process';
import { createInterface } from 'node:readline';
import { readFileSync } from 'node:fs';
import { createRequire } from 'node:module';
const { chromium } = createRequire(import.meta.url)('playwright');

const [cli, project, script, out] = process.argv.slice(2);
const child = spawn(cli, [project], { stdio: ['pipe', 'pipe', 'inherit'] });
const lines = createInterface({ input: child.stdout });
const waiting = [];
lines.on('line', line => waiting.shift()?.(JSON.parse(line)));
const call = (op, args) => new Promise(resolve => { waiting.push(resolve); child.stdin.write(JSON.stringify({ op, arguments: args ?? {} }) + '\n'); });

let state = await call('modeling_script', { name: 'chest', source: readFileSync(script, 'utf8') });
if (state.error) throw new Error(state.error);
state = await call('modeling_joint_pose', { name: 'chest', expectedRevision: state.revision, save: true, values: { lid: 70, drawer: 0.22, handleR: 60 } });
if (state.error) throw new Error(state.error);

const browser = await chromium.launch();
const page = await browser.newPage({ viewport: { width: 560, height: 1400 }, deviceScaleFactor: 2 });
// The preview (modeling_preview) needs the running editor; here it is the CPU view render (modeling_view) of the same
// model, orbit and revision.
await page.exposeFunction('__modelingOp', async (op, params) => {
  const r = op === 'modeling_preview'
    ? await call('modeling_view', { name: params.name, view: 'custom', yaw: params.yaw, pitch: params.pitch, width: 512, height: 512 })
    : await call(op, params);
  return r.error ? { error: r.error } : { result: r };
});
await page.addInitScript(() => {
  window.__aiverseLinux = {
    postMessage: async ({ id, method, params }) => {
      if (!id) return;
      const reply = r => window.__aiverseReceive?.(r);
      const op = String(params?.op ?? '');
      if (method === 'studio.op' && (op.startsWith('modeling_') || op === 'animation_preview')) {
        const r = await window.__modelingOp(op, params.params);
        reply(r.error ? { id, error: r.error } : { id, result: { result: r.result } });
        return;
      }
      try { const m = await import('/src/mock.ts'); reply({ id, result: await m.mockInvoke(method, params) }); }
      catch (e) { reply({ id, error: String(e.message ?? e) }); }
    },
  };
});
await page.goto('http://127.0.0.1:5199/?window=wmodeling1&panels=modeling');
await page.getByRole('button', { name: 'Workbench' }).or(page.getByRole('tab', { name: 'Workbench' })).first().click();
await page.getByText('Moving parts and joints').first().waitFor({ timeout: 60000 });
await page.locator('.modeling-workbench__preview img').first().waitFor({ timeout: 60000 });
await page.getByRole('button', { name: 'Check range' }).first().click();
await page.getByText(/free .*°/).first().waitFor({ timeout: 60000 });
const section = page.locator('section', { hasText: 'Moving parts and joints' }).last();
await section.scrollIntoViewIfNeeded();
await page.screenshot({ path: out, fullPage: true });
await section.screenshot({ path: out.replace(/\.png$/, '-section.png') });
await page.locator('.modeling-workbench__preview').first().screenshot({ path: out.replace(/\.png$/, '-preview.png') });
await browser.close();
child.stdin.end();
console.log('captured', out);
