# Museum SSR — stage 3: terrace "sunlit band" (2026-11-29)

Code commit **9d4e14a52**, then merge of `feature/material-showcase-20261129` c83794ed3 (VIVID round 4,
no conflicts). Report: `/tmp/user-shots/floor-light-shadow-metal.png`, a white band with checkerboard
edges at the foot of the curved parapet.

Root cause (reproduced on GL llvmpipe, camera 6 `Terrace`): the forward model SSR (`ssrTrace`)
reflects the parapet's HDR LED rail in the polished floor/parapet cap. The band stays with the sun at
intensity 0 and with the PRISMA SSR pass off, and disappears with model SSR off; a debug build that
outputs the hit position shows bright hits on the rail at under 1 m ray distance. Not the sun
shadow (`shadowAtSurface` slope bound 9fca01a02) and not the temporal resolve. Two defects:
(1) the static per-pixel ray offset turned the probabilistic detection of the thin rail into a fixed
checkerboard dither that the temporal resolve cannot average; (2) a ray that passes behind the thin
rail was accepted at full weight up to the authored thickness + step slack, so the rail became a
wide hard-edged band.

Fix: per-frame ray offset only while the canonical temporal resolve runs
(`PostProcess::temporalColorResolve`; Renderer3D puts the seed in `fract(trace3.z)`; PRISMA `p2.w`),
static otherwise; hit confidence fades from the bisection residual over 85 % of the thickness
(GLSL, MSL, PRISMA). Tried and dropped: stopping the ray at contact crossings (no effect on the band).

Evidence: `docs/evidence/museum-ssr-20261129/terrace-band-before-after.jpg` (1080p, 16 warmup frames:
top before = merged feature 5cfe310d3, bottom after). Frames: `/tmp/ssr-work/m7w/c6.ppm` (before),
`/tmp/ssr-work/m11w/c6.ppm` (after, merged tree).

Flicker metric (mean |a-2b+c|, 960x540, 16 frames), before -> after: cam 0 still 0.735 -> 0.764,
cam 0 move 0.897 -> 0.920, cam 6 still 0.667 -> 0.798 (the per-frame offset now varies on the band
and the TAA averages it instead of freezing a checkerboard). Cam 6 move was not measured (the session
restart stopped the batch).

Tests: `ctest -R "prisma|ssr|camera_temporal|camera_hdr"` 9/9 passed on the merged tree
(`ssr_shader_compile` 48 PASS lines incl. new contracts). Not run: Metal/MSL compile, Mac quick gate.

---

# Museum SSR + strobing fix — handoff 2026-11-29 (stage 2)

Branch `museum/ssr` (worktree `/home/claude/wt-ssr`, build `/home/claude/build-ssr`, Linux x86_64,
Release, `-DAIVERSE_BUILD_RENDERBENCH=ON -DAIVERSE_BUILD_TESTS=ON -DAIVERSE_SPIRV_OPT=OFF`).
Code commits **bd269e43a** (SSR fireflies, temporal default, no legacy scene jitter) and
**44cde313d** (resolve before bloom, jitter-aware history, SSR tap floor); then merge of
`origin/feature/material-showcase-20261129` (e2d597342, run.command/VIVID); this handoff follows.

## 1. Pixelated / speckled floor reflections (LED strips, sphere contacts)
Both SSR paths draw the museum floors: forward model SSR (`Shaders.h` `ssrTrace`, every PBR model
with rough < 0.8 in `--profile full`) and, on top and much stronger, the PRISMA
`screenSpaceReflections` pass (`kSsr`, recipe roughness 0.25, reflectance 0.9 x fresnel).
Root causes: (a) the glossy cone took 5 taps rotated per pixel; one tap on an HDR strip (luma up
to the 32 clamp) outweighed the rest -> white fireflies and the "dust" cloud around streaks;
(b) PRISMA ray jitter was white noise (`pxHash`), both paths re-seeded it per frame although
temporal resolve was off -> shimmer; (c) binary accept/reject at the thickness limit and at the
receiver plane (sphere contacts) -> sparkle; (d) forward rays used the normal-mapped normal ->
neighbouring pixels scattered.
Fix (GLSL + MSL forward, PRISMA single source): 2x2 energy-preserving colour footprint;
8-tap golden-angle cone with each tap limited to max(2 x centre luma, 0.3); soft hit confidence;
static interleaved-gradient jitter; models trace along mix(geometric, mapped, 0.35) with the
removed detail added to the cone roughness. A Karis 1/(1+luma) weighting was tried first and
removed the strip reflections entirely (thin strip always shares the footprint with dark texels).

Cyan blob at the left edge of camera 0 (f_hall1.png): the `NeonCube` exhibit (`NeonCyan`,
emissive strength 14, with cyan point light materials-3 at (13.0, 0.45, 0.2)) cut by the frame
edge plus its bloom. Intended exhibit, not a bug; not changed (reframe camera 0 if unwanted).

## 2. Whole-frame strobing (coordinator request)
- `PrismaScreenLighting::jittered()` no longer applies Halton jitter to the scene camera (legacy
  history kept only for lighting noise).
- `AIVERSE_PRISMA_TEMPORAL` is now a kill switch (`prismaOptIn`, like DoF/motion blur): an
  authored `temporalResolve` runs by default on HDR High. Jitter/upscale remain opt-in.
- Why T1+J1 was worse than T1: bloom, lens flare, streaks, halation, tilt-shift and sun shafts
  read the UNRESOLVED jittered frame (they ran before the resolve) -> strobing halos. The resolve
  block moved before them (after shutter blur and DoF). History is not sampled by later passes.
- `kTemporalResolve` with jitter: history inside the current 3x3 depth range kept; depth-edge
  distrust only under real motion; colour confidence only for big outliers.
- PRISMA SSR jitter static (`p2.w = 0`).

Flicker (coordinator metric, `/tmp/ssr-tools/flicker.py`: mean |a-2b+c| over 16 frames; GL
llvmpipe under xvfb, 960x540, `--motion-yaw 0.0004` for move):

| | cam 0 still | cam 0 move | cam 12 still | cam 12 move |
|---|---|---|---|---|
| before, default (legacy jitter) | 1.636 | 1.694 | 1.876 | 1.917 |
| before, TEMPORAL=1 JITTER=1 | 1.941 | 1.950 | 1.628 | 1.649 |
| after, default (temporal, no jitter) | **0.720** | **0.885** | **0.791** | 1.137 |
| after, JITTER=1 | 0.876 | 1.048 | 0.978 | **1.105** |

Flicker-pixel share (d2>12 and >1.5|c-a|), cam 0 still: 0.0095 -> 0.0001 (default).
After the bloom reorder the T1+J1 residual is at geometric edges (sphere silhouettes, strip
edges), not in halos; temporal without jitter stays the best default on this metric, so jitter
remains opt-in. temporal_noise.py style mean frame difference, cam 0 1080p still+yaw (SSR change
only, before the temporal work): full 0.944 -> 0.850.

## Evidence
- `docs/evidence/museum-ssr-20261129/`: `gl-before-after-c0.jpg` (final), `gl-before-after-c15.jpg`
  and `gl-before-after-c0_right.jpg` (SSR stage 1 of this session, tap floor 1.0),
  `vulkan-after-c15.jpg` (lavapipe, final), `gl-after-c0-full.jpg`.
- Full frames: `/tmp/ssr-work/before/c0.png`, `c15.png`; `/tmp/ssr-work/after2/`, `final2/c0.ppm`,
  `vk2/c15.ppm`; sequences `/tmp/ssr-work/f/*` (before_*, after_*, final_*).
- Scene for tests: `/tmp/ssr-work/scene` (museum_showcase.py, strata.json disabled,
  geometryScene/streaming/terra placeholders removed; Vulkan run also without `vivid`).

## Tests really run
- `ctest -R "prisma|ssr|camera_temporal|camera_hdr"`: 9/9 passed (ssr_shader_compile now also
  compiles the PRISMA temporal resolve and checks GLSL/MSL source contracts, 48 PASS lines).
- GL llvmpipe and Vulkan lavapipe 1080p stills cam 0/15 (`--profile full`, `AIVERSE_POSTFX=high`),
  looked at. Vulkan with VIVID fails at load ("VIVID CPU actor: invalid vertex stream") with the
  OLD binary too: pre-existing, not from this branch.

## Not run
- **Metal / MSL not compiled** (no Metal toolchain here). Check the renderbench log on the Mac for
  model/lit/PRISMA SSR or temporal shader errors.
- GPU HdrScene tests (`tests/render/HdrScene.h` legacy/temporal probes), merged-tree Mac quick
  gate, Windows, Web, mobile. Default temporal now changes every HDR-High project that authors
  `temporalResolve`: watch the Mac quick gate for expectations of the old opt-in.

## Next
Mac: `demos/museum/run.command stills` + walk, check reflections in halls 1/6, the strobing metric
for cams 0/12 with and without `AIVERSE_PRISMA_JITTER=1`; if jitter is wanted by default, look at
the edge residual (SMAA after TAA, history clamp at silhouettes).

---

# Museum SSR fix — handoff 2026-11-29

Branch `museum/ssr` (worktree `/home/claude/wt-ssr`), based on `feature/material-showcase-20261129`
37ca4e6d0. Code commit **0df91dd17**; this handoff is the next commit on the branch.

## Problem (owner screenshots, Metal)
Reflections looked like stacked slices/"cubes", chrome and gold spheres had black holes, glossy
spheres left banded rings on the floor, LED strips broke into chunks, a gold sculpture left stretched
columns in a marble floor, a ramp near a pillar showed white specks, glass boxes were not reflected.

Two SSR paths run in the museum (`--profile full`):
1. Forward SSR of the trace tier (`Renderer3D`, `Shaders.h` `AIVERSE_GLSL_SSR_AT`/`AIVERSE_MSL_SSR`):
   water and, with `setModelReflectionsEnabled`, every opaque PBR model with roughness < 0.8 (the
   floors are models too). It ignored the recipe (`trace3` hard-coded 48 m / 0.6 / 16 steps), had a
   24-step cap and x1.12 geometric world steps starting at ~1 m, no jitter, 4 bisections and a
   hard thickness `break`. Causes: slices/rings (coarse un-jittered steps), black holes (the first
   1 m step lands behind the sphere; the "hit" sampled the sphere's own dark captured pixels —
   the environment fallback on a real miss was fine), chunked LED strips.
2. PRISMA `screenSpaceReflections` (post, surfaces with normal.y >= minNormalY): quadratic steps and
   thickness `max(thickness, 1.5 x world step)` accepted rays passing far behind objects (stretched
   columns, specks).

## Changes (0df91dd17)
- `engine/render/Shaders.h`: new `ssrTrace(wpos, n, V, rough, hit)` (GLSL + MSL, kept in sync);
  `ssrWater` is a wrapper (rough 0). Ray clipped in front of the camera and to the viewport,
  equal SCREEN steps (perspective-correct depth; `ceil(span px / 2)` clamped 4..`trace3.z`, loop cap
  64), per-pixel interleaved-gradient jitter varying per frame (`camPos.w` time) for
  temporalResolve. Hit = crossing front→behind, 6 bisections, accepted if within `trace3.y`
  thickness (+ residual step slack) and in front of the start's tangent plane (no self hits);
  otherwise the ray keeps marching. Rough: 5-tap cone footprint rotated per pixel; HDR clamp at
  luma 32. Edge fade 8 % of the screen, distance fade over the last 30 %. Miss: `hit = 0`.
- `engine/render/ModelShaders.h` (GLSL + MSL): models call `ssrTrace(..., rough, hit)` and blend
  `(reflected * (F0*AB.x + AB.y) - ambSpec) * ao * hit`, `hit *= 1 - smoothstep(0.45, 0.8, rough)`
  (was Schlick weight times `(1-rough)^2`). A miss keeps `ambSpec` (environment / HDR probe /
  hemisphere) — never black.
- `engine/render/PrismaShadersExtra.h`: `kSsr` rewritten with the same algorithm (`kSsrHelpers`:
  HDR clamp, perspective-correct distance); `Prisma.cpp` registers the helpers.
- One recipe for both paths: `PostProcess::screenReflectionRay` (new virtual, `Renderer3D.h`),
  implemented by `Prisma` (active `screenSpaceReflections` effect with intensity > 0), forwarded by
  `PrismaScreenLighting` and `LumaWeavePostProcess`. `Renderer3D::render` copies it into `trace3`
  each frame; without the effect `Renderer3D::setScreenReflections(distance, thickness, steps)`
  applies (defaults 48 m, 0.6 m, 32 steps; getters `screenReflection*`).
- Glass: the PRISMA pass samples the colour after transparents and the PRISMA depth, into which
  `kDrawTransparent` objects write their depth after blending (`renderModels(4)`), so alpha-blended
  glass is reflected on floors at its own depth. The forward model path cannot see glass (it shades
  opaque models before transparents, from the opaque capture — kept that way to avoid feedback).
- `tools/renderbench/museum_showcase.py` (generates `demos/museum/scene/scene.json`): SSR
  `steps` 48→64, `roughness` 0.4→0.25, `edgeFade` 0.12→0.1; `groundColor` 0.08→0.14 (the
  hemisphere fallback that downward rays of chrome show on a miss). Regenerate the scene.
- `tests/render/ssr_shader_compile.cpp` + `CMakeLists.txt` (`ssr_shader_compile`, under
  `AIVERSE_VULKAN` + `AIVERSE_BUILD_TESTS`): compiles the lit shader, 5 model permutations and the
  PRISMA SSR pass for GLSL ES 3.00, GLSL 3.30 core and Vulkan SPIR-V (vendored glslang, CPU only),
  plus source contracts (64-step loop, no geometric steps, roughness passed in GLSL and MSL).
- `docs/prisma.md`: Stage 99.1 note; Stage 99 table row updated.

## Tests really run (Linux x86_64, clang, `/tmp/build-ssr`, Release, `-DAIVERSE_SPIRV_OPT=OFF
-DAIVERSE_BUILD_TESTS=ON -DAIVERSE_BUILD_RENDERBENCH=ON`)
- `ctest -R "prisma_new_effects|ssr_shader_compile"`: 2/2 passed (`ssr_shader_compile` 43 PASS
  lines: GLSL ES 3.00 / GLSL 3.30 / SPIR-V, LDR + HDR).
- Compiled without errors or warnings: `Renderer3D.cpp`, `Renderer3DModels.cpp`, `Renderer3DTrace.cpp`,
  `Prisma.cpp`, `PrismaScreenLighting.cpp` (aiverse_runtime objects), `apps/renderbench/main.cpp`
  (Bench.h, includes `LumaWeavePostProcess.h`).

## Not run
- **MSL is not compiled here** (no Metal toolchain on Linux): the Metal model, lit and PRISMA SSR
  shaders compile only at run time on the Mac. Any Metal compile error shows as a model pipeline or
  "[postfx] prisma screen-space reflections" error in the renderbench log.
- No GPU run, no capture, full `aiverse_renderbench` link, merged-tree Mac quick gate
  (`run-tests.sh --quick`), Windows/Vulkan, Web, mobile.

## Check on the Mac (coordinator)
1. Build `aiverse_renderbench` (BUILD_VOLUME tree from the museum handoff) and regenerate the scene
   (`demos/museum/run.command stills`, which re-runs `museum_showcase.py`).
2. Log: no shader errors; report `settings.ssr` true.
3. Stills, compare with `docs/evidence/museum-20261129/`:
   - `Hall1-Materials`: chrome and gold spheres without black holes (lower part shows the floor or
     the dim hemisphere fallback), floor reflections of the spheres without slices or rings.
   - `Hall4-Glass`: tinted glass boxes now appear in the floor reflection; mirror floor/wall sharp,
     LED strips continuous lines in the reflection.
   - `Hall5-STRATA`: bronze knot reflected in the marble floor without stretched columns.
   - `Ramp` and `Atrium`: no white specks or black band next to the pillar / handrail kerb.
   - `Hall2-Luma`: neon strip reflections continuous.
4. Motion (walk or `diag`): reflections stable, no crawling slices; temporal noise of hall 1 not
   worse than the previous 0.61 mean RGB8 (`diag`). Jitter noise must be resolved by
   temporalResolve; if visible at the walk frame rate, raise `historyWeight` or lower the jitter.
5. Performance: forward SSR now marches up to 64 screen steps + 6 bisections + 5 taps for every
   glossy pixel (was ≤ 24 + 4); compare frame time with the previous run.

## Next step
Mac verification above; if clean, include in the museum branch's squash to main. Possible follow-up:
a reflection probe / environment for the museum (renderbench has no `setModelEnvironment` recipe
key) so SSR misses fall back to a captured interior instead of the hemisphere colour.
