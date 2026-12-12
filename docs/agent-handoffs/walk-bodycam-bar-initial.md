# walk-bodycam-bar — stage 1 handoff

Owner: build (renderbench walk host). Issues: #485 item 4, #486 items 4-5. Roadmap: build/walk-bodycam-bar, target 4.1.0.
Branch: claude/project-thread-mm3bcr-walk. Stage commit: b0f008a6c4.

## What changed

- `apps/renderbench/WalkBodyCam.h`: worn-camera motion upstreamed from the external walk demo's patch
  (look lag, footfall dip, stride sway/roll, landing spring, lean, breathing, tremor); recipe `walk.bodyCam`
  (old spelling `bodycam` accepted). `WalkHost` applies it after the fixed-step eye interpolation; off for
  `--still` / `?still`, `--capture`, the autopilot and `AIVERSE_BODYCAM=0`.
- `WalkBar.h` / `Bench.h`: `walk.help`, `walk.controlBar`, `walk.hideBarWhenLocked`, `walk.crosshair`.
- Web entry accepts `?still`. RecipeCheck rules and the generated reference; docs in `docs/renderbench-walk-web.md`.
- No input path changed: WalkHost's existing key handling (an InputFlow bypass listed for migration) is untouched.

## Test evidence

- `tests/render/WalkBodyCam.cpp` built against the Linux tools libraries: `walk body cam passed` (off by
  default, standing still within the 4 mm breathing lift, walking dip 1-5 cm, flying damps the gait).
- Web renderbench in headless Chromium SwiftShader: `walk.help` text shown in the bar; `controlBar: false`
  hides it (`docs/evidence/web-walk-iteration/walk-no-bar-still.png`); `[walk] bodyCam off (still / capture)`.
- `scene_check_test.py` passes. Not checked: body-cam motion while walking in a browser (needs input),
  `hideBarWhenLocked` (pointer lock), Mac quick gate.

## Next

Stage 7: external web project template and static hosting (COOP/COEP service worker, chunked data).
