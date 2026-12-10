# Sediment stochastic tiling, stage 3: WebGL2 / GLES / Vulkan terrain shader fix (2026-12-05)

Branch `fix/webgl-terrain-shader-dec05` (from `main` c8734cf98). Code commit **9797aa0b2**.

## What was wrong

C++ web demos built from `main` aborted right after "map assets ready" with
`TerrainRenderer: no usable staged pipeline` (engine/view/game/GameTerrainRender.cpp); the
Galaxy A05s APKs (GLES and Vulkan) aborted the same way. Root cause: the shared stochastic
tiling kernel from 57ca28e17a (`engine/render/StochasticTileSampling.h`) declared
`ivec2 avStochasticPatchOrigin(ivec2 patch)`. `patch` is a reserved word in GLSL ES 3.00 and a
keyword in GLSL 4.50 (the Vulkan translator target). `AIVERSE_STOCHASTIC_TILE_GLSL` is pasted
unconditionally into `kTerrainFS`, so **every** terrain tier (0..2, detail, dynamic / compact GI,
single compare) failed on WebGL2, Android GLES and Vulkan; the TerraWeave clipmap
virtual-texture fragments too. Desktop GL 3.30 and Metal accept it, so Mac runs looked green.
`stochastic_tile_glsl` would have caught it, but it needs the vendored glslang, which is built
only with `AIVERSE_VULKAN` (not on macOS), so it never ran in the Mac gate.
827c558e2 (MSL raw-string split) changes Metal text only; no GLSL effect.
The browser console showed nothing because eager `requireLinkedProgram` builds in GfxGL set
`lastError()` without printing it, and the staged terrain path did not print it either.

## Changes

- `engine/render/StochasticTileSampling.h`: parameter renamed `patchCell` in the GLSL and the
  MSL twin (pure rename; the twin-text check in `tests/render/stochastic_tile_test.cpp` updated).
- `engine/gfx/gl/GfxGL.cpp`: `logBuildFailure` prints every failed program build once
  (`[gfx] shader '<label>' failed: vertex|fragment shader|link: <info log>`), eager and deferred;
  info-log buffers 2 KB -> 8 KB. stderr is the browser console on the web.
- `engine/view/game/GameTerrainRender.cpp`: staged pipeline prints
  `[terrain] staged tier N shader: <backend error>` for every failed variant (all backends).
- Tests (CMake, `AIVERSE_BUILD_TESTS AND NOT EMSCRIPTEN` block next to `stochastic_tile_glsl`):
  - `tests/render/TerrainGlslVariants.h`: every terrain variant body the owner can request
    (host preludes from GameClient.cpp x tiers x detail x GI x single compare x atlas x HDR).
  - `terrain_webgl_glsl_reserved` (`tests/render/terrain_webgl_glsl.cpp`, every platform, no
    compiler): GLSL ES 3.00 reserved words / `__` identifiers in the exact GfxGL sources
    (148 programs incl. clipmap fragments).
  - `terrain_webgl_glsl` (`tests/render/check_terrain_webgl_glsl.py`, registered when
    `glslangValidator` is installed, also on macOS): compile + link (`-l`) of every pair as
    ES 300, GL 330 and ES 310 (238 programs).
  - `terrain_vulkan_glsl` (`tests/render/terrain_vulkan_glsl.cpp`, where `aiverse_gfx_vulkan`
    exists): `vk::compileProgram` for 52 variants (real translator + SPIR-V link).

## Evidence (Linux container, gcc, Release, focused tree with AIVERSE_VULKAN=ON, AIVERSE_SPIRV_OPT=OFF)

Built: `aiverse_terrain_webgl_glsl_test aiverse_terrain_vulkan_glsl_test aiverse_stochastic_tile_glsl_test
aiverse_stochastic_tile_tests`, plus the `GfxGL.cpp` and `GameTerrainRender.cpp` objects (no warnings).
glslangValidator 15.1.0 (Debian glslang-tools).

| Check | unfixed kernel (main c8734cf98) | 9797aa0b2 |
|---|---|---|
| `terrain_webgl_glsl_reserved` | FAIL (`patch` in every ES variant) | PASS, 148 variants |
| `terrain_webgl_glsl` | 58/238 (all ES 300 / ES 310 terrain tiers fail: `'patch' : Reserved word`) | PASS 238/238 |
| `terrain_vulkan_glsl` | 0/52 | PASS 52/52 |
| `stochastic_tile_glsl` (existing) | 14 FAILED | PASS |
| `stochastic_tile` (existing) | PASS | PASS (token updated) |

`ctest -R "terrain_webgl_glsl|terrain_vulkan_glsl|stochastic_tile"`: 5/5 passed on 9797aa0b2.

NOT RUN here: Metal compile (identifier rename only), any browser or device run, the Mac quick
gate, `./run-tests.sh`. Queued: Mac job `94-webgl-terrain-*.sh` (web demo build of this branch for
the site agent's browser check) and phone job `09-terrain-gles-a05s.sh` (A05s 01 + 04).

## Next step

MAIN: run the Mac jobs, browser-check the demos (terrain visible, no `[gfx] shader ... failed`
line), A05s 04 without abort, Mac quick gate on the merged tree, then squash.
