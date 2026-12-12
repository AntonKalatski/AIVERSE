// Live site lists (site/live.js) render exactly what tools/site/render.py bakes, in all 9 languages.
//   python3 tools/site/build.py build --out build/site
//   node tests/site_live_parity.mjs [build/site]
// Requests to raw.githubusercontent.com are answered from docs/devlog/live/ of this checkout, with a
// trailing newline so the page sees "main changed" and re-renders: the re-rendered sections must equal
// the baked ones. Also checked: an unchanged feed is not re-rendered, a new entry in main shows up in the
// devlog and the next-release list, and a failed request leaves the baked page.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import http from 'node:http';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { createRequire } from 'node:module';

// require() also finds a globally installed Playwright (NODE_PATH); ESM import does not.
const { chromium } = createRequire(import.meta.url)('playwright');

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const site = path.resolve(process.argv[2] || path.join(root, 'build/site'));
const live = path.join(root, 'docs/devlog/live');
const RAW = 'https://raw.githubusercontent.com/';
const LANGS = ['en', 'ru', 'zh-CN', 'ja', 'ko', 'es', 'pt-BR', 'de', 'fr'];
const SECTIONS = { 'index.html': '#roadmap', 'roadmap.html': '.live-roadmap', 'releases.html': '.rel-upcoming' };
const TYPES = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.css': 'text/css', '.json': 'application/json', '.svg': 'image/svg+xml' };

const server = http.createServer(async (req, res) => {
  let p = decodeURIComponent(new URL(req.url, 'http://x').pathname);
  if (p.endsWith('/')) p += 'index.html';
  try {
    const body = await fs.readFile(path.join(site, path.normalize(p)));
    res.writeHead(200, { 'Content-Type': TYPES[path.extname(p)] || 'application/octet-stream' });
    res.end(body);
  } catch { res.writeHead(404); res.end(); }
});
await new Promise((r) => server.listen(0, '127.0.0.1', r));
const base = `http://127.0.0.1:${server.address().port}/`;
const browser = await chromium.launch();
const read = async (n) => fs.readFile(path.join(live, n));
const url = (lang, page, q = '') => base + (lang === 'en' ? '' : lang + '/') + page + q;

async function open(files) {
  const ctx = await browser.newContext();
  const seen = [];
  await ctx.route(RAW + '**', (route) => {
    const u = route.request().url();
    if (!u.includes('/docs/devlog/live/')) return route.fulfill({ status: 404, body: '' });
    const name = u.split('/').pop();
    seen.push(name);
    const body = files[name];
    if (body == null) return route.fulfill({ status: 503, body: 'down' });
    return route.fulfill({ status: 200, body, headers: { 'access-control-allow-origin': '*', 'content-type': 'text/plain; charset=utf-8' } });
  });
  await ctx.route('https://fonts.**', (r) => r.fulfill({ status: 200, body: '' }));
  return { ctx, page: await ctx.newPage(), seen };
}

let failures = 0;
async function test(name, fn) {
  try { await fn(); console.log('ok  ', name); } catch (e) { failures++; console.log('FAIL', name, '\n', e.message.slice(0, 2000)); }
}

const changed = { 'site.json': Buffer.concat([await read('site.json'), Buffer.from('\n')]),
                  'entries.json': Buffer.concat([await read('entries.json'), Buffer.from('\n')]) };
for (const lang of LANGS) {
  for (const [page, sel] of Object.entries(SECTIONS)) {
    await test(`re-render equals baked: ${lang}/${page}`, async () => {
      const { ctx, page: p } = await open(changed);
      await p.goto(url(lang, page, '?live=0'));
      const baked = await p.innerHTML(sel);
      await p.goto(url(lang, page));
      await p.waitForSelector(sel + '[data-live]', { timeout: 10000 });
      const fresh = await p.innerHTML(sel);
      if (fresh !== baked) {
        let i = 0; while (fresh[i] === baked[i]) i++;
        assert.fail(`differs at ${i}:\n baked: ${baked.slice(i - 80, i + 160)}\n live:  ${fresh.slice(i - 80, i + 160)}`);
      }
      await ctx.close();
    });
  }
}

for (const lang of LANGS) {
  await test(`devlog from main equals baked devlog: ${lang}`, async () => {
    const { ctx, page: p } = await open(changed);
    await p.goto(url(lang, 'devlog.html', '?live=0'));
    await p.waitForSelector('article.entry');
    const baked = await p.innerHTML('#feed');
    let calls = 0;
    await p.exposeFunction('liveDone', () => { calls++; });
    await p.addInitScript(() => {
      const t = setInterval(() => { if (window.AIV_LIVE_ENTRIES && !window.__wrapped) { window.__wrapped = 1; const f = window.AIV_LIVE_ENTRIES;
        window.AIV_LIVE_ENTRIES = (b) => f(b).then((r) => { setTimeout(() => window.liveDone(), 0); return r; }); clearInterval(t); } }, 0);
    });
    await p.goto(url(lang, 'devlog.html'));
    await p.waitForFunction(() => window.__wrapped);
    for (let i = 0; i < 100 && !calls; i++) await p.waitForTimeout(100);
    assert.ok(calls, 'live entries never loaded');
    assert.equal(await p.innerHTML('#feed'), baked);
    await ctx.close();
  });
}

await test('unchanged feed is not re-rendered', async () => {
  const { ctx, page: p, seen } = await open({ 'site.json': await read('site.json'), 'entries.json': await read('entries.json') });
  await p.goto(url('ru', 'roadmap.html'));
  await p.waitForTimeout(1000);
  assert.ok(seen.includes('site.json'));
  assert.equal(await p.locator('.live-roadmap[data-live]').count(), 0);
  await ctx.close();
});

await test('new entry in main appears; failure keeps the baked page', async () => {
  const s = JSON.parse(await read('site.json'));
  const e = JSON.parse(await read('entries.json'));
  const n = { ...e.entries[0], id: '2099-01-01-studio-live-probe', date: '2099-01-01', system: 'studio',
    title: 'Живая запись', titleEn: 'Live probe entry',
    media: [{ src: 'docs/devlog/media/new/probe.png', caption: 'кадр', captionEn: 'frame' }] };
  s.entries.unshift({ id: n.id, date: n.date, system: 'studio', title: n.title, titleEn: n.titleEn });
  e.entries.unshift(n);
  let { ctx, page: p } = await open({ 'site.json': JSON.stringify(s), 'entries.json': JSON.stringify(e) });
  await p.goto(url('en', 'releases.html'));
  await p.waitForSelector('.rel-upcoming[data-live]');
  assert.ok((await p.innerText('.rel-upcoming')).includes('Live probe entry'));
  await p.goto(url('de', 'devlog.html'));
  await p.waitForSelector('[id="2099-01-01-studio-live-probe"]', { timeout: 10000 });
  assert.equal(await p.getAttribute('[id="2099-01-01-studio-live-probe"] img', 'src'),
    RAW + 'chromealex/AIVERSE/main/docs/devlog/media/new/probe.png');
  assert.equal(await p.innerText('#stat-entries'), String(e.entries.length));
  // an existing entry keeps its published media path
  const firstOld = e.entries[1];
  if (firstOld.media.length) {
    const src = await p.getAttribute(`[id="${firstOld.id}"] img, [id="${firstOld.id}"] video`, 'src');
    assert.ok(src.startsWith('../media/'), src);
  }
  await ctx.close();
  ({ ctx, page: p } = await open({}));
  await p.goto(url('en', 'index.html', '?live=0'));
  const baked = await p.innerHTML('#roadmap');
  await p.goto(url('en', 'index.html'));
  await p.waitForTimeout(1000);
  assert.equal(await p.innerHTML('#roadmap'), baked);
  await p.goto(url('en', 'devlog.html'));
  await p.waitForSelector('article.entry');
  await p.waitForTimeout(500);
  assert.ok(await p.locator('article.entry').count() > 100);
  await ctx.close();
});

await browser.close();
server.close();
console.log(failures ? `${failures} failed` : 'all passed');
process.exit(failures ? 1 : 0);
