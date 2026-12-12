# PRISMA — sun shafts off screen (#477)

Branch `claude/project-thread-mm3bcr`. Roadmap `prisma/prisma-sun-shafts-offscreen` (4.1.0).

## Problem

Issue #477: with the sun far off screen, the fallback places the shaft source at radius 1.35 NDC and keeps full
visibility. `kShafts` marches the brightness mask at uniform intervals (32 samples on High), so a long radial path
shows discrete copies of a bright slatted opening over the sill and floor.

## Changes

- `engine/render/PrismaShaders.h` `kShafts`: each pixel starts its march at its own fraction of a step
  (interleaved gradient noise on the target pixel; `px.xy` is the target texel). Uniform steps become fine noise
  instead of discrete copies. Same body for GLSL and MSL (only `floor`, `fract`, `dot`).
- `engine/render/PrismaData.{h,cpp}` `shaftsOffscreenFade(clipX, clipY, clipW)`: 1 within NDC 1.3, falls to 0 at
  NDC 5.2, using |w| so it is continuous through 90 degrees. Top-down cameras (sun above and behind, near the view
  axis) keep full strength.
- `engine/render/Prisma.cpp`: shaft visibility multiplies by the fade.
- `tests/tests_view.cpp` `prisma_sun_shafts_offscreen_fade`.

## Evidence

- `docs/evidence/prisma-sun-shafts-477/`: the old and new `kShafts` bodies compiled and run in WebGL2 (headless
  Chromium, SwiftShader) on a 420×420 mask with a slatted bright opening, source at radius 1.35 NDC, 32 samples,
  length 0.8: `radial-before.png` shows stepped copies, `radial-after.png` smooth streaks; `before-after-x3.png` is
  both at 3× brightness. Harness `radial-harness.{html,mjs}` (bodies.json holds the two shader bodies).
- `prisma_sun_shafts_offscreen_fade` built standalone against `PrismaData.cpp`: PASS. `tests/tests_view.cpp`
  `g++ -fsyntax-only`: OK.
- Not run: the issue's interior scene in the engine, Metal, phones, `aiverse_tests` as a whole, Mac quick gate.

## Next

Capture the #477 scene (slatted window, sun direction from the issue) on WebGL2 HDR and Metal with the fix.
