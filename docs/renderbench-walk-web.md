# Walk mode on the web: URL parameters, recipe keys, stills

`aiverse_renderbench --walk` is the first-person host behind the engine museum and external walk-through
demos. This page lists what a scene recipe (`scene.json`) and the page URL can change without patching
`apps/renderbench`, and how to take a fixed-view still for before/after comparisons. Added for 4.1.0
after the external demo reports #484, #485 and #486.

## Toolchain

One Emscripten version: `platform/web/emscripten-version.txt` (CI and releases use the same one).
Configuring with another major version stops with the `emsdk install` command to run; another minor
version only warns. `-DAIVERSE_ALLOW_UNTESTED_EMSCRIPTEN=ON` turns the stop into a warning.

Minimal web configure for a walk scene (content folder holds `scene.json` and its models):

```sh
emcmake cmake -S <engine dir> -B build-web-walk -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DAIVERSE_ENABLE_PHYSICS=ON -DAIVERSE_BUILD_RENDERBENCH=ON -DAIVERSE_BUILD_CLIENT=OFF \
  -DAIVERSE_BUILD_EDITOR=OFF -DAIVERSE_BUILD_TOOLS=OFF -DAIVERSE_BUILD_TESTS=OFF \
  -DAIVERSE_CONTENT_DIR=<content dir>
ninja -C build-web-walk aiverse_renderbench
```

The content folder is preloaded into `index.data` at link time. Every file in it (and in
`engine/assets`) is a link dependency, so editing `scene.json` or a texture and running `ninja` again
relinks; no need to delete `index.html`. Only the link step runs, not the C++ compile.

## URL parameters (web)

`platform/web/shell.html` turns `?key=value` into `--key value`. The walk entry accepts:

| Parameter | Effect |
|---|---|
| `profile=baseline\|hdr\|full\|low` | Render profile. Without it the recipe's `webProfile` is used, else `hdr`. |
| `start=x,y,z[,yaw[,pitch]]` | Spawn position in metres (feet on the ground), yaw and pitch in degrees. Replaces `walk.start`, `walk.yawDegrees`, `walk.pitchDegrees`. |
| `tier=0\|1\|2` | First graphics tier (Low, Medium, High), also on touch devices. |
| `capture[=path]` | Take one still and stop (see below). |
| `capture-frames=N` | Walking frames before the still (default 120). |
| `freeze-time=seconds` | Hold the scene clock (animated lights, water) for comparable stills. |

Any other parameter prints `URL parameter --x ignored` in the console. Native runs take the same
names as command-line options (`--start`, `--tier`, `--capture`, `--capture-frames`).

## Recipe keys

All keys and their ranges: [renderbench-scene-reference.md](renderbench-scene-reference.md). Check a recipe
offline, every problem in one pass: `aiverse_scene_check <scene.json> [--profile full]` (built with
`AIVERSE_BUILD_TOOLS`). renderbench prints the same list as `[recipe] error|warning ...` at load.

Added for walk demos:

| Key | Effect |
|---|---|
| `webProfile` | Default render profile on the web. `volumetricLight` and the screen-space pass need `full`. |
| `walk.graphicsTier` | Default graphics tier 0..2 on every platform. Touch devices stay on Low unless `?tier=` is given. |
| `walk.title` | Subtitle on the loading screen (default "Engine museum"). |
| `autoExposureEnabled` | `true` turns on PRISMA auto exposure for this scene (the switch is otherwise the `AIVERSE_PRISMA_AUTO_EXPOSURE=1` environment variable, which a web page cannot set). The environment variable still wins. |

## Settings that do not apply

A recipe key that the chosen profile or environment switches off is printed as
`[recipe] <key> <reason>; ignored` and listed in the report under `ignoredSettings`. Covered:
`volumetricLight` outside `full`; `postfx`, `planarMirrors`, `virtualTextures`, `probeGI`,
`staticPointShadows`, `staticPointBounce`, `terra` in `low`; a `postfx` `autoExposure` effect without
`autoExposureEnabled` or without HDR.

## Fixed-view stills

`?start=...&capture` (native: `--start ... --capture out.ppm`) spawns at the pose, walks nowhere for
`capture-frames` frames, waits for dynamic GI to converge (at most four times as long), saves the frame
and ends the run. The log says `[capture] walk still after N frames (dynamic GI converged|off|NOT
converged: frame limit)`; the report records `walkCaptureFrames` and `walkCaptureGiConverged`.

On the web the still stays in memory: the page gets `window.aiverseCapture` (PPM bytes), an
`aiverse-capture` event and the console line `[capture] ready`. A browser test can wait for that line
and read the bytes:

```js
await page.goto(url + '?start=0,0.05,3,0&tier=2&capture&capture-frames=60');
await page.waitForEvent('console', m => m.text().startsWith('[capture] ready'));
const ppm = await page.evaluate(() => Array.from(window.aiverseCapture));
```

Software GL (headless Chrome with SwiftShader) runs at a few frames per second: keep `capture-frames`
low there and compare stills from the same GPU only.
