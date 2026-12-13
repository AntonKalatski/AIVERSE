// Capture of the Studio "Neural Models" panel against a real aiversemcp (no mock data for neural_* ops).
// Usage: node tools/neural/capture_studio_panel.mjs <aiversemcp> <engine root> <game dir> <out.png>
// Needs the Studio dev server: (cd apps/studio-web && npx vite --port 5199). Other Studio methods use src/mock.ts.
import { spawnSync } from 'node:child_process';
import { createRequire } from 'node:module';
const { chromium } = createRequire(import.meta.url)('playwright');

const [server, engine, game, out] = process.argv.slice(2);

function mcp(op, params) {
  const lines = [
    { jsonrpc: '2.0', id: 0, method: 'initialize', params: { protocolVersion: '2024-11-05', capabilities: {}, clientInfo: { name: 'capture', version: '1' } } },
    { jsonrpc: '2.0', id: 1, method: 'tools/call', params: { name: op, arguments: params ?? {} } },
  ].map(x => JSON.stringify(x)).join('\n') + '\n';
  const p = spawnSync(server, ['--no-editor', '--engine', engine, '--port', '0', '--game', game], { input: lines, encoding: 'utf8', timeout: 120000 });
  const reply = p.stdout.split('\n').filter(Boolean).map(l => JSON.parse(l)).find(r => r.id === 1);
  if (!reply || reply.result?.isError) throw new Error(reply?.result?.content?.[0]?.text ?? 'no reply');
  return JSON.parse(reply.result.content[0].text);
}

const browser = await chromium.launch();
const page = await browser.newPage({ viewport: { width: 560, height: 900 }, deviceScaleFactor: 2 });
await page.exposeFunction('__neuralOp', (op, params) => {
  try { return { result: mcp(op, params) }; } catch (e) { return { error: String(e.message ?? e) }; }
});
await page.addInitScript(() => {
  window.__aiverseLinux = {
    postMessage: async ({ id, method, params }) => {
      if (!id) return;
      const reply = r => window.__aiverseReceive?.(r);
      if (method === 'studio.op' && String(params?.op ?? '').startsWith('neural_')) {
        const r = await window.__neuralOp(params.op, params.params);
        reply(r.error ? { id, error: r.error } : { id, result: { result: r.result } });
        return;
      }
      try { const m = await import('/src/mock.ts'); reply({ id, result: await m.mockInvoke(method, params) }); }
      catch (e) { reply({ id, error: String(e.message ?? e) }); }
    },
  };
});
await page.goto('http://127.0.0.1:5199/?window=wneural1&panels=neural_models');
await page.getByText('Neural Models').first().waitFor();
await page.getByText('deterministic-ready (integer)').or(page.getByText('float model')).first().waitFor({ timeout: 60000 });
const select = page.locator('select').first();
await select.selectOption({ label: /seek_policy_q/ }).catch(async () => {
  const opts = await select.locator('option').allTextContents();
  const q = opts.find(o => o.includes('seek_policy_q'));
  if (q) await select.selectOption({ label: q });
});
await page.getByText('deterministic-ready (integer)').first().waitFor({ timeout: 60000 });
await page.getByRole('button', { name: /Run on random input/ }).click();
await page.getByText('CPU reference run').waitFor({ timeout: 60000 });
await page.getByRole('button', { name: /Benchmark/ }).click();
await page.getByText(/ms per CPU run/).waitFor({ timeout: 60000 });
await page.getByText(/rows, observation/).waitFor({ timeout: 60000 });
await page.screenshot({ path: out, fullPage: true });
await browser.close();
console.log('captured', out);
