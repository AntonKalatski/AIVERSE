# prisma-bright-sun-defaults — stage 1 handoff

Owner: prisma. Issues: #486 item 8, #485 (seams). Roadmap: prisma/prisma-bright-sun-defaults, target 4.1.0.
Branch: claude/project-thread-mm3bcr-post (on top of the dynamic GI branch). Stage commit: fa0a6f4531.

## What changed

- `lensDistortion.autoScale` (flag, default off): `prismaLensAutoScale(k)` solves s^3 - s^2 - k = 0 so the
  corner sample of `pfLensDistort` lands on the image edge; Prisma.cpp uses max(scale, fit) clamped 0.5..2.
  Shader bodies unchanged (scale uniform only), so GLSL/MSL/web stay in sync.
- Engine defaults of `lensFlare` and `autoExposure` are NOT changed (other projects rely on them). Instead:
  `aiverse_scene_check` / renderbench warn about lensFlare threshold < 4 in HDR and barrel distortion with
  black corners; `skills/visuals/aiverse-prisma/references/bright-sun-and-interiors.md` gives starting values
  (flare, distortion, auto exposure next to windows, GI balance, geometry seams); linked from the PRISMA
  skill and the post-effects / hdr-browser intents; `docs/prisma.md` row updated.

## Test evidence

- `tests/render/prisma_new_effects.cpp` built against the Linux tools libraries: PASS (fit equation within
  1e-4 for k = 0.05..1, parse of autoScale).
- Web renderbench, headless Chromium SwiftShader, test room with `lensDistortion` 0.4: corner pixels
  (0,0,0) x4 without autoScale; (72,91,132), (73,91,132), (103,133,179), (104,133,179) with autoScale.
- `scene_check_test.py`, `catalog.py check`, `catalog_test.py` pass.
- Not run: native GPU backends, Mac quick gate.

## Next

Stage 6: walk camera motion (body-cam) and a configurable control bar and help text.
