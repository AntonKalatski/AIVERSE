# rt/denoise — RT reflections: multi-bounce paths (stage 1) and the denoiser (stage 5 of the plan)

Branch `rt/denoise` from `origin/rt/reflections` 36d05436c (`origin/main` aaf62b0c3 and `origin/rt/reflections`
re-merged before each stage: no new commits). Not merged into main (MAIN agent). demos/museum and
`tools/renderbench/museum_showcase.py` untouched. Feature manifest `docs/features/rt-denoise.json`, roadmap
`render/rt-denoise` (in progress), feature policy entry `rt-denoise` (requires `rt-reflections`).

| Commit | What |
|---|---|
| `639524557` | stage 1: `bounces` 1..4 (GLSL + MSL kernel), quality cap, measured path length, roadmap / policy, renderbench JSON fix |
| `8ca9781f8` | stage 2: denoiser (temporal + a-trous + upsample compute, GLSL + MSL), parameters, tests, renderbench sweeps; **tested SHA** of `docs/evidence/rt-denoise-linux-vulkan-20261129.*` |
| this commit | evidence captures, handoff, manifest, docs/prisma.md, skill |

## 1. Bounces (`bounces`, `bounceMaxRoughness`)

- PRISMA catalog (`PrismaData.cpp`; Studio Post effects window and MCP `postfx_*` are catalog-driven):
  `bounces` 1..4 (default 1), `bounceMaxRoughness` (default 0 = `maxRoughness`).
  `RtReflectionPlan` (`rtReflectionPlan(e, w, h, tier)`): effective bounces = authored, capped by the PRISMA tier
  (High 4, Medium 2, Low 1 — `QualityGovernor` lowers the tier under load). Cost model scales the ray part by
  `1 + 0.6 (bounces - 1)` (continuations start only from smooth hits).
- Kernel (`RtReflectionShaders.h` GLSL, `RtReflectionShadersMetal.h` MSL, same code): `rtrShadeHitParts` = the
  stage-4 `rtrShadeHit` split into "rest" (sun diffuse + GGX sun lobe, diffuse ambient, rim, emissive) and the
  split-sum environment specular `envSpec = env * Ws`, `Ws = (F0 A + B) * occlusion`. `rtrPath`: at every hit
  `radiance += thr * rest`; if segments are left, the hit material is lit (not unlit) and roughness <= bmr:
  `wc = 1 - smoothstep(0.75 bmr, bmr, rough)`, the environment keeps `thr * envSpec * (1 - wc)`, a new ray (mirror
  below roughness 0.05, else GGX VNDF with the same jitter and another noise dimension `sample + 4 * bounce`,
  origin offset along the facing normal scaled by view distance + path length) replaces the rest;
  `thr *= Ws * wc` (<= 1: energy cannot grow); early exit when `max(thr) < 0.02` (deterministic, no stochastic
  roulette: no extra noise); a miss / last segment / unlit hit ends with `thr * envSpec`, i.e. exactly what
  bounces = 1 shows at that surface.
- **bounces = 1** calls the unchanged `rtrShadeHit`: renderbench frames (hybrid and full) are byte-identical to
  the `rt/reflections` binary (65371aea8), and `bounces:1` == no parameter in the test.
- Budget / report: `aux.w` = ray segments per sample (1 with one bounce). `PrismaStats::rtBounces`,
  `rtBouncesRequested`, `rtSamplesPerPixel`, measured `rtMeanPathLength`, `rtRaysPerTracedPixel` (x spp, x2 with
  shadow rays), `rtTracedShare` from an async readback of the aux image every 30 frames (never waits on the GPU);
  renderbench report `rtReflections.{bounces, bouncesRequested, samplesPerPixel, meanPathLength,
  raysPerTracedPixel, tracedShare}`.

## 2. Denoiser (`denoise`, `denoiseIterations`, `historyFrames`, `fireflyClamp`)

`RtDenoise.h/.cpp`, kernels `RtDenoiseShaders.h`. Compute on Vulkan and Metal, no ML. Each kernel body is written
ONCE (GLSL type names; MSL gets `#define vec4 float4`..., `LOAD/LOADD/STORE` macros, `DN_FN = static`), wrapped
by `dnGlsl` / `dnMsl`. Metal binds sampled input k at `texture(4 + k)` (one index space with the storage
outputs 0..3), Vulkan at binding 4 + k; uniforms (`rtdn::Uniforms`, 304 bytes) Vulkan binding 16 / Metal
`buffer(8)`. Runs in `Prisma::resolve` right after `RtReflectionPass::dispatch`, replaces `kRtTemporal` (kept for
`denoise: false`), output goes to `kRtComposite`.

1. **Temporal** (reflection size): firefly clamp of the current sample (`fireflyClamp` x mean luminance of the 8
   neighbours; mirrors exempt); history by the **virtual point** `P + viewRay * hitDistance` (hit distance = 3x3
   mean of traced hits, so one noisy ray does not scatter the reprojection) and by the surface, mixed
   `1 - smoothstep(0.5, 0.7, roughness)` (surface only on very rough pixels or when no hit distance — SSR-only
   texels, misses); 2x2 bilinear taps rejected individually by reflector-plane distance (disocclusion, moved
   objects), normal (cos < 0.9), roughness (|delta| > 0.1, the material "ID" proxy: the G-buffer has no object
   id), off screen, and for the surface path the reconstructed position; **YCoCg variance clipping** of the
   history to mean +- 1.25 sigma of the 3x3 neighbourhood (confidence clamped to its min/max); history length
   per pixel (`moments.z`), blend `1/len` up to `historyFrames` (mirrors below roughness 0.05 keep no history:
   their rays have no noise, a history would only lag; near-mirrors ramp from 4); luminance moments ->
   variance, spatial 3x3 variance while the history is shorter than 4. Colours are premultiplied by the
   confidence (misses = 0, the composite keeps the raster environment there).
2. **A-trous** (`denoiseIterations`, steps 1, 2, 4, ...; tier cap High 5 / Medium 3 / Low 2): SVGF-like 5x5 B3
   kernel, weights: reflector plane distance, normal^64, roughness, luminance / (4 sqrt(3x3 gaussian variance)),
   and a spatial gaussian of radius = **GGX lobe footprint on screen**: `hitDistance * alpha / sqrt(1 - alpha^2) /
   (viewDistance * pixelAngle)` (alpha = roughness^2), at least 3 px while the history is short, capped
   (~16 px at 320 wide, ~32 at 960); iterations whose step exceeds the radius pass through; mirrors pass through.
3. **Upsample** (`resolutionScale < 1`): scene-size, 2x2 bilinear x plane x normal^16 x roughness similarity, 4x4
   best-match fallback at silhouettes. With scale 1 the last a-trous image is used directly. `kRtComposite`
   reads it with `p1.z = 1` (premultiplied, no second upsample); the stage-4 upsample path is unchanged.

History and images per view: `Prisma::RtView::denoise` (colour / moments / geometry ping-pong + a-trous scratch +
variance + scene-size output), allocated only while the denoiser runs, released with the view
(`retireView`, `retireUnregisteredViews`, shutdown). `CameraPostFxPool` gives every camera its own Prisma, so the
history is per camera. **Reset**: first traced frame, camera cut (> 12 units, as before) or a forward turn above
45° in one frame, another view id, resize (images re-created), failed frame, denoiser off.
Stats `rtDenoise`, `rtDenoiseIterations`, `rtDenoisePasses`, `rtHistoryReset`, `rtDenoiseReason`
(`[postfx] rayTracedReflections denoiser inactive: <reason>` once per reason); renderbench report
`rtReflections.{denoise, denoiseIterations, denoisePasses, historyReset, denoiseReason}`.

## Parameters and JSON for the owner (any scene / museum hall `postfx.effects`)

| Parameter | Default | Range | Meaning |
|---|---|---|---|
| `bounces` | 1 | 1..4 | ray segments per path (tier cap High 4 / Medium 2 / Low 1) |
| `bounceMaxRoughness` | 0 | 0..1 | continue only from hits at most this rough (0 = `maxRoughness`) |
| `denoise` | true | bool | denoiser; false = stage-4 minimal temporal clamp (`temporal`) |
| `denoiseIterations` | 3 | 0..5 | a-trous passes (0 = temporal only; tier cap 5 / 3 / 2) |
| `historyFrames` | 32 | 1..128 | max accumulated frames (longer = smoother on rough, slower to react) |
| `fireflyClamp` | 4 | 0..64 | x neighbours' mean luminance; 0 = off |
| `temporal` | true | bool | with the denoiser: false = spatial only |

Museum (a separate mode = one PRISMA block, nothing else changes):
```json
{"type": "rayTracedReflections", "mode": "hybrid", "bounces": 2, "denoise": true}
```
Mirror-heavy hall (mirror walls / glossy floor, reflections of reflections, at most 2 continuations from
surfaces up to roughness 0.2):
```json
{"type": "rayTracedReflections", "mode": "full", "bounces": 3, "bounceMaxRoughness": 0.2, "denoise": true,
 "resolutionScale": 0.5, "maxRoughness": 0.5}
```
Rough floors (0.3-0.5), more samples, smoother: `"samplesPerPixel": 2, "denoiseIterations": 4, "historyFrames": 48`.
Native: same keys through `PrismaSettings` / `parsePrismaEffect`; Renderbench `--rt-reflections full
--rt-reflections-json '{"bounces":2,"denoise":true}'`.

## Real runs (Linux x86_64, clang 18, Release, Ninja, Mesa 25.2.8 lavapipe / llvmpipe LLVM 20, Vulkan 1.4.318, software ray query)

Recorded with `tools/agents/evidence.py` on `8ca9781f8`: `docs/evidence/rt-denoise-linux-vulkan-20261129.json`
(exit 0) + `.log.txt`:
- `rt_scene_contract` 104/104, `rt_shader_compile` 0 failures, `rt_vulkan_accel` 73/73, `rt_renderer_vulkan`
  25/25, `rt_material_tables`, `vulkan_texture_table`, `rt_gbuffer_shader_compile`, `rt_gbuffer_vulkan`,
  `prisma_new_effects` exit 0; `rt_reflections_params` 61/61 (catalog incl. the 6 new keys, JSON, clamping, tier
  caps, cost model, reflection kernel + **three denoiser kernels -> SPIR-V**, MSL structure of all kernels incl.
  `depth2d` input and slot layout); `rt_reflections_vulkan` 77/77 (unchanged figures: red 6144/6144, energy 1.018);
  new **`rt_denoise_vulkan` 92/92**; `ctest -R '_vulkan$' -E strata` 23 tests exit 0;
  `AIVERSE_VK_RAYTRACING=0` / `AIVERSE_VK_NO_BINDLESS=1`: `rt_denoise_vulkan` SKIP 77;
  renderbench hybrid / full with `{"bounces":1,"denoise":false}` vs the rt/reflections binary: **IDENTICAL** md5.
- `rt_denoise_vulkan` figures:
  - E corridor (mirror floor + mirror ceiling, red wall reached on the 3rd segment): centre pixel bounces 1
    (98 91 87), 2 (145 166 192) = environment, 3 and 4 (231 74 73) = wall; red pixels 0 / 804 / 1438 / 1782;
    measured mean path 1.000 / 2.000 / 2.869 / 3.635; furnace mean luminance 0.4454 / 0.4383 / 0.4313 / 0.4243
    (never above bounces 1).
  - F1 rough floor 0.4, 1 spp, static: temporal variance x3438 lower (scale 0.5: x2984), spatial noise x136
    (x148), mean vs 32-frame raw average -3.2 % (-2.9 %), RMSE vs that average 0.032 (raw frame 0.161; the
    average's own noise ~0.028).
  - F2 mirror: denoised vs raw PSNR 83 dB, edge energy ratio 1.000.
  - F3 red object moved on a 0.25 floor: of 368 pixels red only at the old place, 1 stays red on frames +0/+1/+2.
  - F5 moving camera (dolly + pan): 79 "trail" pixels vs 1116 red in the converged static reference (< 10 %),
    mirror moving vs raw PSNR 52.6 dB.
  - F4 resets: first traced frame, teleport, teleport back, 55° turn, view id 7, resize -> reset; steady frames,
    returning to view 0 with the same pose -> no reset.
- Captures `docs/evidence/rt-denoise-20261129/`:
  `lavapipe-bench-rough-0.35-raw-temporal-denoised.png` (built-in scene, floor 0.35: raw / stage-4 temporal /
  denoiser), `lavapipe-bench-mirror-wall-bounces-1-2-3.png` (mirror wall + metal floor: the sphere and the panel
  reflected in the wall's reflection appear from bounces 2), reports `lavapipe-bench-*.json` (bounces 2/3 mean path
  1.314 / 1.343, traced share 0.897); test frames `lavapipe-test-*.png` (corridor 1/2/3, rough noise
  raw / 32-frame average / denoised / denoised half, mirror, object move, camera move).
- `tools/renderbench/rt_reflections.command "" denoise`, `"" bounces`, `RT_BOUNCES=2 RT_DENOISE=0 ... "" full`:
  run end to end on Linux (exit 0).

## NOT verified

- **Metal**: the multi-bounce MSL (`rtrShadeHitParts`, `rtrPath` with `thread float3&` outputs) and the three
  denoiser MSL kernels (`RtDenoiseShaders.h` via `dnMsl`: `depth2d<float>` upsample input, `texture(4 + k)`
  sampled slots, `constant DnU& [[buffer(8)]]`) are not compiled here (structure checks only).
- GPU timings (lavapipe = CPU), hardware Vulkan RT, Windows / Android, Studio / MCP editing (catalog-driven, not
  opened), `aiverse_tests` recording-device suite, museum mode, merged-tree Mac quick gate.
- Orthographic cameras: the denoiser reconstructs positions from view rays through the eye (perspective).

## How to check on the Mac Studio M3

1. `git fetch && git checkout rt/denoise`, BUILD_VOLUME mounted.
2. `tools/renderbench/rt_reflections.command "" denoise` — builds into
   `$BUILD_VOLUME/AIVERSE-builds/rt-reflections/renderbench-release`, renders the built-in scene with a rough
   floor as raw / temporal-only / denoised; expect per run `traced: True` and for the third
   `denoise: True iterations: 3 passes: 5 reason: ''`; grid
   `captures/rt-reflections-grid-full-raw-full-temporal-full-denoised.png` — compare with
   `docs/evidence/rt-denoise-20261129/lavapipe-bench-rough-0.35-raw-temporal-denoised.png`.
3. `tools/renderbench/rt_reflections.command "" bounces` — mirror wall, bounces 1 / 2 / 3; expect `bounces: N/N`,
   mean path > 1 for 2 and 3; compare with `lavapipe-bench-mirror-wall-bounces-1-2-3.png`.
4. Any scene / toggles: `RT_BOUNCES=2 RT_DENOISE=1 tools/renderbench/rt_reflections.command <scene.json> hybrid`,
   `RT_JSON='{"denoiseIterations":4,"historyFrames":48}' ...`, live window
   `RT_PREVIEW=30 RT_BOUNCES=2 tools/renderbench/rt_reflections.command <scene.json> full` (move the camera: no
   trails, no smearing on mirrors).
5. Errors to send if any: `[postfx] rayTracedReflections denoiser inactive: denoiser unavailable (RT denoise
   temporal|a-trous|upsample): <Metal error>` (MSL kernels; the effect still runs without the denoiser),
   `[postfx] rayTracedReflections inactive: kernel unavailable: <Metal error>` (ray kernel incl. multi-bounce).
6. `ctest -R "rt_|prisma_new_effects"` in that tree (`rt_denoise_vulkan` / `rt_reflections_vulkan` SKIP on Metal:
   Vulkan-only), then the merged-tree quick gate before main.

## Limits

- Paths: no point / spot lights, shadow maps, baked GI or fog at any hit (stage-4 hit model); transparent hits not
  traced; continuation only from lit surfaces <= `bounceMaxRoughness`; deterministic early exit (throughput < 0.02).
- Denoiser: no per-object id in the G-buffer (roughness + plane + normal act as the id); no object motion vectors in
  the reprojection (moved objects are rejected / clipped, not reprojected); reflections on curved or very rough
  surfaces keep slight lag under fast camera motion (variance clipping bounds it, F5 < 10 % trail); a very bright
  rare sample that survives the firefly clamp can stay as a dot on curved metal (luminance edge-stopping keeps it);
  perspective cameras only; history is not filtered (SVGF feeds the first a-trous output back, here the temporal
  output is stored: sharper, slightly slower convergence).
- Memory per view at 1920x1080, scale 0.5: 10 x RGBA16F at 960x540 (~41 MiB) + scene-size output RGBA16F
  (~16 MiB) while the denoiser runs, on top of stage 4 (the stage-4 history render targets stay allocated: ~8 MiB).

## Cost

Measured on lavapipe only (CPU: not representative). Per reflection pixel: temporal ~9 neighbour + up to 8 history
tap groups x 3 images; a-trous 25 taps x 3 images + 9 per iteration; upsample 16 taps x 2 per scene pixel.
Cost model (`prismaEffectWork`, texture-read units per scene pixel): denoiser `s^2 (12 + 20 iterations) + 6`
(scale < 1), e.g. scale 0.5, 3 iterations: +24 units (rays alone 6-12); bounces scale the ray part by
`1 + 0.6 (bounces - 1)`; measured path length in the report (built-in mirror-wall scene: 1.31 at bounces 2, 1.34 at
3 — continuations happen only on smooth hits). Real GPU timings: run step 2-3 on the M3 and read the frame times.

## Next

- Mac: steps 2-5, fix MSL compile errors with the logs above; GPU timings.
- Object motion vectors (`PrismaMotionTextureInput`) in the surface reprojection; feed the first a-trous output
  back into the history if convergence on rough surfaces needs it; R16F variance / RG16F moments to save memory;
  drop the stage-4 history targets while the denoiser runs.
