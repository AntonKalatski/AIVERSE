// Run with Playwright against a locally served XR room: replay without a headset (cube picked up and lifted, panel button pressed,
// spectator view drawn), captures for the devlog. Usage: node check.cjs <url> <capture-dir>
const { chromium } = require("playwright");
const assert = require("node:assert/strict");
const { join } = require("node:path");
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
    console.log("xr room: replay, held cube, panel press, spectator view, captures passed");
  } finally {
    await browser.close();
  }
})().catch(e => { console.error(e); process.exitCode = 1; });
