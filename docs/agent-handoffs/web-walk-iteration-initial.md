# web-walk-iteration — stage 1 handoff

Owner: build (renderbench walk host, web packaging)
Issues: #484, #485, #486 (external WebGL2 walk demos). Roadmap: build/web-walk-iteration, target 4.1.0.
Branch: claude/project-thread-mm3bcr-web. Stage commit: b839131236.

## What changed

- `platform/web/emscripten-version.txt` (6.0.13, the CI version) and `platform/cmake/WebToolchain.cmake`:
  configure stops on another Emscripten major version with the install command; other minor versions
  warn; `AIVERSE_ALLOW_UNTESTED_EMSCRIPTEN=ON` downgrades the stop. Build contract line about 3.1.50 replaced.
- `CMakeLists.txt`: loose web content (`AIVERSE_CONTENT_DIR`, `engine/assets`) is a `LINK_DEPENDS` glob
  with `CONFIGURE_DEPENDS`; a `scene.json` edit now relinks only. New CTest `walk_start`.
- `apps/renderbench/main.cpp` (web): URL `profile`, `start`, `tier`, `capture`, `capture-frames`,
  `freeze-time`; other keys warn. Recipe `webProfile` picks the profile when the URL does not.
  A walk still is handed to the page as `window.aiverseCapture`, an `aiverse-capture` event and a console line.
- `apps/renderbench/Bench.h`: `--start` (WalkStart.h), `--tier`, `--capture-frames`; `walk.graphicsTier`;
  `autoExposureEnabled`; `warnIgnoredSettings()` prints `[recipe] ... ignored` and fills `ignoredSettings`;
  walk capture after N frames, after the loading screen and dynamic GI convergence (cap 4N).
- `BenchSplash.h`: tells Bench while the loading screen covers the frame.
- Docs: `docs/renderbench-walk-web.md` (linked from `docs/render-benchmarks.md`); release-build skill line.

## Test evidence (real runs)

- `tests/render/WalkStart.cpp` compiled directly with the system C++ compiler: `walk start parsing passed`.
- Web: `aiverse_renderbench` Release with Emscripten 6.0.13 (physics ON, client OFF) on a generated test room
  (one glTF, `volumetricLight`, `postfx` with `autoExposure`). Headless Chromium, SwiftShader WebGL2, COOP/COEP:
  - `?start=1,0.05,2,30&tier=2&capture&capture-frames=10&foo=1`: `URL parameter --foo ignored`, `[walk] start
    override`, warnings for `volumetricLight` (profile hdr) and `postfx autoExposure`, graphics tier 2,
    `[capture] ready`, 691215-byte PPM (640x360).
  - After setting `webProfile: full` and `autoExposureEnabled: true` in `scene.json`, `ninja` ran only the
    link step; the page used profile full, no volumetric warning, `autoExposureEnabled: PRISMA auto exposure
    on`, tier 1 from `walk.graphicsTier`.
  - Two runs of `?start=0,0.05,0,180,-25&capture&capture-frames=10&tier=2&freeze-time=1` gave pixel-identical
    stills (max difference 0): `docs/evidence/web-walk-iteration/fixed-pose-still.png`.
  - First capture attempt caught the loading-screen fade; fixed by `splashShowing` before the rerun above.
- Native Linux configure (tools tree) still succeeds. Not built here: native renderbench, Windows
  (`_putenv_s` branch), macOS, iOS. Mac quick gate not run.

## Risks

- `CONFIGURE_DEPENDS` re-globs content on every build: cheap for small scenes, a few ms for the museum folder.
- `autoExposureEnabled` sets a process environment variable (PRISMA reads it per frame); the explicit
  environment value still wins.

## Next

Stage 3: `scene.json` key reference and an offline validator that reports every error in one pass.
