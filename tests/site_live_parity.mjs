// Live site lists (site/live.js) render exactly what tools/site/render.py bakes, in all 9 languages.
//   python3 tools/site/build.py build --out build/site
//   node tests/site_live_parity.mjs [build/site]
// Requests to raw.githubusercontent.com are answered from docs/devlog/live/ of this checkout, with a
// trailing newline so the page sees "main changed" and re-renders: the re-rendered sections must equal
// the baked ones. Also checked: an unchanged feed is not re-rendered, a new entry in main shows up in the
// devlog and the next-release list, and a failed request leaves the baked page. The devlog shows 20
// entries and loads more by day files ("Show more", scrolling, search, #entry links).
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
const browser = await chromium.launch({ executablePath: process.env.PLAYWRIGHT_CHROMIUM_EXECUTABLE_PATH });
const read = async (n) => fs.readFile(path.join(live, n));
const url = (lang, page, q = '') => base + (lang === 'en' ? '' : lang + '/') + page + q;

async function open(files) {
  const ctx = await browser.newContext();
  const seen = [];
  await ctx.route(RAW + '**', (route) => {
    const u = route.request().url();
    if (!u.includes('/docs/devlog/live/')) return route.fulfill({ status: 404, body: '' });
    const name = u.split('/docs/devlog/live/').pop();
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
  if (process.env.ONLY && !name.includes(process.env.ONLY)) return;
  try { await fn(); console.log('ok  ', name); } catch (e) { failures++; console.log('FAIL', name, '\n', e.message.slice(0, 2000)); }
}

const DAYS = (await fs.readdir(path.join(live, 'entries'))).filter((n) => n.endsWith('.json'));
const dayFiles = {};
for (const n of DAYS) dayFiles['entries/' + n] = await read('entries/' + n);
const PAGE = 20;
// main "changed": a new site.json whose day hashes all differ, so every day loads from main too
const changedSite = JSON.parse(await read('site.json'));
for (const k of Object.keys(changedSite.chunks)) changedSite.chunks[k] = 'changed-' + k;
const changed = { 'site.json': JSON.stringify(changedSite), ...dayFiles };
// Clicks "Show more" until the whole list is on the page.
async function showAll(p) {
  for (let i = 0; i < 200; i++) {
    const r = await p.evaluate(() => {
      const b = document.getElementById('more');
      if (!b) return null;
      const n = document.getElementById('feed').dataset.ready;
      if (!b.disabled) b.click();
      return n;
    });
    if (r == null) return;
    await p.waitForFunction((n) => document.getElementById('feed').dataset.ready !== n, r);
  }
  throw new Error('"Show more" never ended');
}
await test('related posts in the directory, diary and live filter', async () => {
  const { ctx, page: p } = await open(changed);
  try {
    const system = changedSite.systems.find((s) => s.id === 'liqua');
    const entries = changedSite.entries.filter((e) => e.system === system.id || system.relatedEntries.includes(e.id));
    await p.goto(url('ru', 'index.html', '?live=0#systems'));
    await p.locator('.catalog-jumps a[href="#group-world"]').click();
    await p.locator('#sys-liqua').click();
    assert.equal(await p.textContent('.sp-title h1'), 'LIQUA');
    await p.locator('.sp-hero a[href="devblog-liqua.html"]').click();
    await p.waitForSelector('li.blog-post');
    assert.equal(await p.locator('li.blog-post').count(), entries.length);
    await p.goto(url('ru', 'devlog.html', '#system=liqua'));
    await p.waitForSelector('#feed[data-live]');
    assert.equal(await p.locator('article.entry').count(), entries.length);
  } finally { await ctx.close(); }
});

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
      if (page === 'roadmap.html') {
        for (const [column, status] of [['nn-cur', 'in-progress'], ['nn-plan', 'planned']]) {
          const expected = changedSite.systems.map(s => (s.roadmap || []).filter(r => r.status === status).length);
          const cells = p.locator('.nn-col:has(ul.' + column + ')');
          const groups = cells.locator('details.nn-more');
          assert.equal(await groups.count(), expected.filter(n => n > 2).length);
          assert.equal(await cells.locator('li').count(), expected.reduce((sum, n) => sum + n, 0));
          if (!await groups.count()) continue;
          const group = groups.first();
          const summary = group.locator('summary');
          const rows = group.locator('li');
          assert.equal(await rows.first().isVisible(), false);
          await summary.press('Enter');
          assert.ok(await rows.last().isVisible());
          await summary.press('Space');
          assert.equal(await rows.first().isVisible(), false);
        }
      }
      await ctx.close();
    });
  }
}

for (const lang of LANGS) {
  await test(`devlog from main equals baked devlog: ${lang}`, async () => {
    const { ctx, page: p, seen } = await open(changed);
    await p.goto(url(lang, 'devlog.html', '?live=0'));
    await p.waitForSelector('#feed[data-ready]');
    assert.equal(await p.locator('article.entry').count(), PAGE);
    const bakedFirst = await p.innerHTML('#feed');
    await showAll(p);
    const baked = await p.innerHTML('#feed');
    await p.goto(url(lang, 'devlog.html'));
    await p.waitForSelector('#feed[data-live]', { timeout: 10000 });
    assert.equal(await p.innerHTML('#feed'), bakedFirst);
    await showAll(p);
    assert.equal(await p.innerHTML('#feed'), baked);
    assert.ok(seen.filter((n) => n.startsWith('entries/')).length >= DAYS.length, 'days not read from main');
    await ctx.close();
  });
}

await test('devlog loads by pages: first page, show more, scroll, search, entry link', async () => {
  const site = JSON.parse(await read('site.json'));
  const total = site.entries.length, oldest = site.entries[total - 1];
  const { ctx, page: p, seen } = await open({ 'site.json': await read('site.json'), ...dayFiles });
  await p.goto(url('en', 'devlog.html'));
  await p.waitForSelector('#feed[data-ready]');
  await p.waitForTimeout(300);
  assert.equal(await p.locator('article.entry').count(), PAGE);
  assert.equal(await p.innerText('#stat-entries'), String(total));
  assert.equal(seen.filter((n) => n.startsWith('entries/')).length, 0, 'unchanged main: no day files from main');
  await p.click('#more');
  await p.waitForFunction((n) => document.querySelectorAll('article.entry').length >= n, 2 * PAGE);
  // scrolling to the end loads the next page by itself (frames load meanwhile and move the end)
  for (let i = 0; i < 50 && await p.locator('article.entry').count() < 3 * PAGE; i++) {
    await p.evaluate(() => { const b = document.getElementById('more'); if (b) b.scrollIntoView(); });
    await p.waitForTimeout(200);
  }
  assert.ok(await p.locator('article.entry').count() >= 3 * PAGE, 'scrolling did not load more');
  await p.fill('#q', (oldest.titleEn || oldest.title).toLowerCase());
  await p.waitForSelector(`[id="${oldest.id}"]`, { timeout: 10000 });
  await p.fill('#q', '');
  await p.goto(url('ru', 'devlog.html#' + oldest.id));
  await p.waitForSelector(`[id="${oldest.id}"]`, { timeout: 10000 });
  await p.click('.sys >> nth=1');
  await p.waitForFunction(() => document.getElementById('feed').dataset.ready);
  await ctx.close();
});

await test('unchanged feed is not re-rendered', async () => {
  const { ctx, page: p, seen } = await open({ 'site.json': await read('site.json'), ...dayFiles });
  await p.goto(url('ru', 'roadmap.html'));
  await p.waitForTimeout(1000);
  assert.ok(seen.includes('site.json'));
  assert.equal(await p.locator('.live-roadmap[data-live]').count(), 0);
  await ctx.close();
});

await test('new entry in main appears; failure keeps the baked page', async () => {
  const s = JSON.parse(await read('site.json'));
  const firstDay = JSON.parse(dayFiles['entries/' + DAYS.sort().reverse()[0]]);
  const n = { ...firstDay.entries[0], id: '2099-01-01-studio-live-probe', date: '2099-01-01', system: 'studio',
    title: 'Живая запись', titleEn: 'Live probe entry',
    media: [{ src: 'docs/devlog/media/new/probe.png', caption: 'кадр', captionEn: 'frame' }] };
  s.entries.unshift({ id: n.id, date: n.date, system: 'studio', status: n.status, title: n.title, titleEn: n.titleEn });
  s.chunks['2099-01-01'] = 'new';
  const probeDay = JSON.stringify({ version: 1, date: n.date, entries: [n] });
  let { ctx, page: p } = await open({ 'site.json': JSON.stringify(s), ...dayFiles, 'entries/2099-01-01.json': probeDay });
  await p.goto(url('en', 'releases.html'));
  await p.waitForSelector('.rel-upcoming[data-live]');
  assert.ok((await p.innerText('.rel-upcoming')).includes('Live probe entry'));
  await p.goto(url('de', 'devlog.html'));
  await p.waitForSelector('[id="2099-01-01-studio-live-probe"]', { timeout: 10000 });
  assert.equal(await p.getAttribute('[id="2099-01-01-studio-live-probe"] img', 'src'),
    RAW + 'chromealex/AIVERSE/main/docs/devlog/media/new/probe.png');
  assert.equal(await p.innerText('#stat-entries'), String(s.entries.length));
  // an existing entry keeps its published media path
  const firstOld = firstDay.entries[0];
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
  assert.equal(await p.locator('article.entry').count(), PAGE);
  assert.equal(await p.locator('#more').count(), 1);
  await ctx.close();
});

await test('theme follows the system until overridden, including across languages and tabs', async () => {
  const { ctx, page } = await open({});
  try {
    const picker = page.locator('#site-theme');
    const expectTheme = async (target, theme) => {
      await target.waitForSelector('html[data-theme="' + theme + '"]', { timeout: 3000 });
      assert.equal(await target.locator('body').evaluate(el => getComputedStyle(el).colorScheme), theme);
      const color = theme === 'dark' ? '#191715' : '#F3EFE8';
      assert.equal(await target.getAttribute('meta[name=theme-color]', 'content'), color);
    };
    await page.emulateMedia({ colorScheme: 'dark' });
    await page.goto(url('ru', 'index.html'));
    assert.equal(await picker.inputValue(), 'system');
    await expectTheme(page, 'dark');
    await page.emulateMedia({ colorScheme: 'light' });
    await expectTheme(page, 'light');
    await picker.selectOption('dark');
    await page.goto(url('en', 'docs.html'));
    await expectTheme(page, 'dark');
    assert.equal(await picker.inputValue(), 'dark');
    const other = await ctx.newPage();
    await other.goto(url('de', 'devlog.html'));
    await expectTheme(other, 'dark');
    await picker.selectOption('light');
    await expectTheme(other, 'light');
    await page.emulateMedia({ colorScheme: 'dark' });
    await page.reload();
    await expectTheme(page, 'light');
    await picker.selectOption('system');
    await expectTheme(page, 'dark');
    await page.reload();
    assert.equal(await picker.inputValue(), 'system');
  } finally { await ctx.close(); }
});

await test('theme works without storage at mobile width', async () => {
  const { ctx, page } = await open({});
  try {
    await page.addInitScript(() => Object.defineProperty(window, 'localStorage', {
      get() { throw new Error('Storage disabled'); }
    }));
    await page.setViewportSize({ width: 320, height: 640 });
    await page.emulateMedia({ colorScheme: 'light' });
    await page.goto(url('ru', 'devlog.html'));
    await page.getByLabel('Тема', { exact: true }).selectOption('dark');
    assert.equal(await page.locator('body').evaluate(el => getComputedStyle(el).backgroundColor), 'rgb(25, 23, 21)');
    const brand = await page.locator('.top .brand').boundingBox();
    const tools = await page.locator('.top-tools').boundingBox();
    assert.ok(tools.x >= brand.x + brand.width && tools.x + tools.width <= 320);
  } finally { await ctx.close(); }
});

await browser.close();
server.close();
console.log(failures ? `${failures} failed` : 'all passed');
process.exit(failures ? 1 : 0);
