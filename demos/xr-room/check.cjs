// Run with Playwright against a locally served XR room: replay without a headset (cube picked up and lifted, panel button pressed,
// spectator view drawn), captures for the devlog. Usage: node check.cjs <url> <capture-dir>
const { chromium } = require("playwright");
const assert = require("node:assert/strict");
const { join } = require("node:path");
const zlib = require("node:zlib");
// Minimal PNG reader for Playwright screenshots (8-bit RGB/RGBA, not interlaced): returns {width, height, pixel(x, y)}.
function readPng(buf) {
  let off = 8, width = 0, height = 0, channels = 4;
  const idat = [];
  while (off < buf.length) {
    const len = buf.readUInt32BE(off), type = buf.toString("ascii", off + 4, off + 8), data = buf.subarray(off + 8, off + 8 + len);
    if (type === "IHDR") { width = data.readUInt32BE(0); height = data.readUInt32BE(4); channels = data[9] === 6 ? 4 : 3; }
    if (type === "IDAT") idat.push(data);
    off += 12 + len;
  }
  const raw = zlib.inflateSync(Buffer.concat(idat)), stride = width * channels, out = Buffer.alloc(stride * height);
  for (let y = 0; y < height; y++) {
    const f = raw[y * (stride + 1)], src = raw.subarray(y * (stride + 1) + 1, (y + 1) * (stride + 1));
    for (let x = 0; x < stride; x++) {
      const a = x >= channels ? out[y * stride + x - channels] : 0, b = y > 0 ? out[(y - 1) * stride + x] : 0;
      const c = x >= channels && y > 0 ? out[(y - 1) * stride + x - channels] : 0;
      const p = a + b - c, pa = Math.abs(p - a), pb = Math.abs(p - b), pc = Math.abs(p - c);
      const pred = [0, a, b, (a + b) >> 1, pa <= pb && pa <= pc ? a : pb <= pc ? b : c][f];
      out[y * stride + x] = (src[x] + pred) & 255;
    }
  }
  return { width, height, pixel: (x, y) => [0, 1, 2].map(i => out[y * stride + x * channels + i]) };
}
const [url, output] = process.argv.slice(2);
if (!url || !output) throw Error("Expected demo URL and existing capture directory");
(async () => {
  const browser = await chromium.launch({ headless: true, args: ["--enable-webgl", "--use-gl=angle", "--use-angle=swiftshader", "--enable-unsafe-swiftshader"] });
  try {
    const page = await browser.newPage({ viewport: { width: 1000, height: 760 }, locale: "en-US", deviceScaleFactor: 2 });
    const errors = [];
    page.on("pageerror", e => errors.push(e.message));
    await page.goto(url);
    const frameAt = async n => page.waitForFunction(k => +document.getElementById("status").dataset.frame >= k, n, { timeout: 120000 });
    await page.locator("#status").filter({ hasText: "No headset" }).waitFor({ timeout: 120000 });
    await frameAt(40);
    const canvas = page.locator("canvas");
    const reach = await canvas.screenshot({ path: join(output, "xr-room-reach.png") });
    await frameAt(130);
    assert.equal(await page.evaluate(() => +document.getElementById("status").dataset.held), 1, "the cube is not held");
    const lifted = await canvas.screenshot({ path: join(output, "xr-room-lift.png") });
    assert(!reach.equals(lifted), "no visible change between reach and lift");
    await frameAt(186);
    assert.equal(await page.evaluate(() => +document.getElementById("status").dataset.clicks), 1, "the panel button was not pressed once");
    await canvas.screenshot({ path: join(output, "xr-room-panel.png") });
    await frameAt(245);
    await canvas.screenshot({ path: join(output, "xr-room-teleport-aim.png") });
    assert.equal(await page.locator("#vr").isDisabled(), true, "Enter VR enabled without WebXR");
    assert.deepEqual(errors, []);
    // AR preview: the synthetic phone camera picture (warm upper half, cool lower half) behind the room, drawn by
    // engine/xr/ArCameraBackground.h. Corners show the picture, the table stays in front of it.
    const ar = await browser.newPage({ viewport: { width: 1000, height: 760 }, locale: "en-US", deviceScaleFactor: 1 });
    ar.on("pageerror", e => errors.push(e.message));
    await ar.goto(url + (url.includes("?") ? "&" : "?") + "ar-preview");
    await ar.waitForFunction(() => +document.getElementById("status").dataset.frame >= 40, null, { timeout: 120000 });
    assert.equal(await ar.evaluate(() => document.getElementById("status").dataset.arPreview), "1", "AR preview did not start");
    const shot = readPng(await ar.locator("canvas").screenshot({ path: join(output, "xr-room-ar-preview.png") }));
    const near = (got, want, what) => assert(got.every((v, i) => Math.abs(v - want[i]) <= 12), `${what}: got ${got} want ${want}`);
    near(shot.pixel(6, 6), [200, 70, 40], "top-left camera pixel");
    near(shot.pixel(shot.width - 7, 6), [200, 70, 40], "top-right camera pixel");
    near(shot.pixel(6, shot.height - 7), [40, 90, 200], "bottom-left camera pixel");
    near(shot.pixel(6, shot.height >> 1), [235, 235, 235], "middle stripe");
    assert.deepEqual(errors, []);
    console.log("xr room: replay, held cube, panel press, spectator view, AR camera background, captures passed");
  } finally {
    await browser.close();
  }
})().catch(e => { console.error(e); process.exitCode = 1; });
