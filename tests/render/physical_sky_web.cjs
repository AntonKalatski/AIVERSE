// Run through tests/site_web_demos.py with AIVERSE_SKY_WEB_DIR pointing at
// the built demo. Read actual WebGL pixels, independent of status labels.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const path = require('node:path');
const { chromium } = require('playwright');

const root = process.env.AIVERSE_SKY_WEB_DIR;
const files = {
  '/': 'text/html',
  '/viewer.js': 'text/javascript',
  '/engine.js': 'text/javascript',
  '/engine.wasm': 'application/wasm'
};
const server = http.createServer((request, response) => {
  const name = request.url;
  if (!Object.hasOwn(files, name)) return response.writeHead(404).end();
  const data = fs.readFileSync(path.join(root, name === '/' ? 'index.html' : name));
  response.writeHead(200, {
    'Content-Type': files[name], 'Cache-Control': 'public,max-age=3600', 'Content-Length': data.length
  });
  response.end(data);
});

async function snapshot(page) {
  return page.evaluate(async () => {
    // Let the scheduled redraw land before reading the preserved framebuffer.
    await new Promise(resolve => requestAnimationFrame(() => requestAnimationFrame(resolve)));
    const canvas = document.querySelector('#sky');
    const gl = canvas.getContext('webgl2');
    if (canvas.dataset.state !== 'ready' || gl.isContextLost() || gl.getError()) throw Error('GPU state');
    const bytes = new Uint8Array(canvas.width * canvas.height * 4);
    gl.readPixels(0, 0, canvas.width, canvas.height, gl.RGBA, gl.UNSIGNED_BYTE, bytes);
    if (gl.getError()) throw Error('WebGL readback');
    let low = 255, high = 0;
    for (let i = 0; i < bytes.length; i += 4) {
      low = Math.min(low, bytes[i]);
      high = Math.max(high, bytes[i]);
    }
    if (high - low < 6) throw Error('Flat sky frame');
    const digest = await crypto.subtle.digest('SHA-256', bytes);
    return Array.from(new Uint8Array(digest), v => v.toString(16).padStart(2, '0')).join('');
  });
}

async function verify(browser, mobile) {
  const context = await browser.newContext({
    locale: mobile ? 'ru-RU' : 'en-US', isMobile: mobile, hasTouch: mobile,
    viewport: mobile ? {width: 390, height: 844} : {width: 1160, height: 800}
  });
  const page = await context.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push(e.message));
  page.on('console', m => { if (m.type() === 'error') errors.push(m.text()); });
  async function load(visit) {
    await page.goto('http://127.0.0.1:' + server.address().port + '/');
    await page.waitForSelector('#sky[data-state="ready"]', {timeout: 45000});
    const result = await page.evaluate(() => {
      const canvas = document.querySelector('#sky');
      canvas.toDataURL(); // wait for the first image
      const entries = [...performance.getEntriesByType('navigation'), ...performance.getEntriesByType('resource')];
      const gl = canvas.getContext('webgl2');
      const ext = gl.getExtension('WEBGL_debug_renderer_info');
      return {
        ms: Math.round(performance.now()), bytes: entries.reduce((sum, e) => sum + e.transferSize, 0),
        renderer: ext && gl.getParameter(ext.UNMASKED_RENDERER_WEBGL),
        overflow: document.documentElement.scrollWidth > innerWidth
      };
    });
    console.log(mobile ? 'touch layout' : 'desktop layout', visit, JSON.stringify(result));
    assert.equal(result.overflow, false);
    return snapshot(page);
  }
  const initial = await load('cold');
  const scenes = new Set();
  for (const [sun, cover] of [[12, 46], [12, 0], [2, 62], [-22, 36]]) {
    for (const [key, value] of [['sun', sun], ['cover', cover]]) {
      await page.locator('#' + key).evaluate((el, val) => {
        el.value = val;
        el.dispatchEvent(new Event('input', {bubbles: true}));
      }, value);
    }
    await page.locator('#quality').selectOption('1');
    await page.locator('#rays').uncheck();
    const ref = await snapshot(page);
    scenes.add(ref);
    for (const q of ['2', '3']) {
      await page.locator('#quality').selectOption(q);
      await page.locator('#rays').check();
      assert.equal(await snapshot(page), ref);
    }
    console.log('sun', sun, 'cover', cover, 'Low off = Medium on = High on', ref);
  }
  assert.equal(scenes.size, 4);
  await page.locator('button[type=reset]').click();
  assert.equal(await snapshot(page), initial);
  assert.equal(await load('repeat'), initial);
  assert.deepEqual(errors, []);
  await context.close();
}

async function main() {
  await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
  const browser = await chromium.launch({
    channel: 'chrome', headless: true, args: process.platform === 'darwin' ? ['--use-angle=metal'] : []
  });
  try {
    console.log('Chrome', browser.version());
    await verify(browser, false);
    await verify(browser, true);
  } finally {
    await browser.close();
  }
}
main().catch(e => { console.error(e.message); process.exitCode = 1; }).finally(() => server.close());
