# MACRO Stage 18B2a — Metal multi-view motion and scoped timing

Branch: `feature/macro-microgeometry-20261130`; observed parent: `82804c9c000b12cfee2bdbd5af48ffd37115f382`.
Stage 18B1a user-reported production scene PASS remains historical evidence.

## Delivered
- Separate macro_renderer_multiview_metal test links the actual runtime.
  Extract the passing metric PBR scene construction to a test-only header;
  original 18B1 pixel/depth assertions remain unchanged.
- Three stable PRISMA views share one Renderer3D and eight-slot scratch
  pool, separate output targets, fixed host render order. Three phases:
  MACRO material off, native analytical, automatic local replay.
- Identical 192x192 continuous approach/pan/retreat, 10x zoom.
  Each phase: 24 warmup + 60 measured submissions, three views each
  (252 submissions / 756 requested scoped queries total, 540 measured).
- Actual Metal scoped GPU timing around each rendered view + PRISMA,
  no diagnostic texture/buffer readback or explicit GPU idle wait inside
  the measured sequence. Collect unique completed tags and feed latest
  valid local timing per view into PRISMA's existing governor API.
- Verify bounded complete eligible replay, at most two encoded tiles
  per submission, rotating three-camera roster and at most one job per
  view after discovery. Every view must encode work and observe fresh
  timing; at least 54/60 measured timestamps must be valid for each
  phase/view. Report invalid/missing counts and measured p50/p95/mean/max,
  grant gaps, tiers, scratch reuse and known owner memory peaks.
- Add independent build/CTest stage in Metal focused acceptance.

## Changed paths
- `CMakeLists.txt`
- `tests/render/macro_renderer_metal.cpp`
- `tools/macro/acceptance.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `tests/render/MacroRendererTestScene.h`
- `tests/render/macro_renderer_multiview_metal.cpp`
- `docs/handoffs/macro-stage18b2a-multiview-timing-metal-2026-12-01.md`

## Targeted Mac run
```sh
cd $BUILD_VOLUME/AIVERSE-macro-stage18
git pull --ff-only origin feature/macro-microgeometry-20261130
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/macro-stage18 -DAIVERSE_MACRO_GPU_TESTS=ON
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro-stage18 --config Release --parallel 8 --target aiverse_macro_renderer_metal aiverse_macro_renderer_multiview_metal
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro-stage18 -C Release -R '^macro_renderer_(multiview_)?metal$' -V --output-on-failure --no-tests=error
```

## Verification and limitations
New source and build integration authored; native compilation, execution,
visual inspection and catalog check NOT RUN in this continuation.
Thresholds and dimensions are initial fixture design choices, not
calibrated performance targets. Actual timing scopes must be supported
and valid; no fake CPU/FPS or whole-frame measurements. This test
does not measure isolated MACRO GPU time, exact physical VRAM, or
guarantee equal GPU time. Measured phases run sequentially after
warmup; compare like trajectories, account for thermal/cache effects.
Only direct rigid LOD0 granular material, no new tier transitions,
normal-derived relief, STRATA, ICB, Vulkan, camera-cut/resize or visual
quality claim. Stage 18B2b adds remaining material/LOD coverage;
release_ready=false, no main merge or terrain changes.

## Targeted Mac rerun — user-reported PASS (2026-12-01)

The user supplied the terminal tail following the targeted rerun for
7a77fc17. Both macro_renderer_metal and macro_renderer_multiview_metal
passed, 2/2 CTests, zero failures, total wall time 2.96 s. Multi-view
CTest elapsed 1.50 s. The excerpt does not independently print the
checkout SHA; attribute it to the requested revision, not this later
record-only commit. The earlier device evidence identifies Apple M3 Ultra.

### Native measured local replay scopes (ms, entire view + PRISMA)

| View | Valid | Mean | P50 | P95 | Max |
|---|---:|---:|---:|---:|---:|
| 101 | 60/60 | 0.135271 | 0.115667 | 0.398875 | 0.558625 |
| 202 | 60/60 | 0.123601 | 0.095083 | 0.349500 | 0.799750 |
| 303 | 60/60 | 0.093718 | 0.043625 | 0.346417 | 0.994709 |

Native analytical view 303: 60/60 valid, mean 0.034815 ms,
P50 0.011375, P95 0.109417, max 0.272125 ms. Other reference timing
rows were not included in the pasted tail. Final PASS entails at least
54/60 valid measured scopes per phase/view, not necessarily 60/60 in
omitted rows.

All three local views: 40/60 granted frames, maxGap=1, fresh=60,
40 encoded tiles, 655360 encoded samples, reused=400, created=0,
tiers=0,0,2,58, deferred=60. Deferral counts include partial grants:
a view requesting two jobs receives at most one with a three-view
roster, so deferred=60 does not mean zero progress. The combined 120
tiles fill the shared two-job budget across 60 measured submissions.
Each view received exactly one third of the encoded work; this is not
an equal GPU-time guarantee. The 1200 reuse events and zero new scratch
allocations apply to the measured local phase, not initialization.

Known renderer direct owner peak: analytical 2967744 bytes, local
18229440 bytes (difference 15261696 bytes, approximately 14.55 MiB).
PRISMA peak 589828 bytes in both reported phases. Both reported unknown
resource counts are zero. These counters cover the reported owner
allocations, not total physical VRAM or all driver allocations.

Native GPU timing/admission and the previous pixel/depth regression
passed. No independent execution or PNG inspection by the agent.
Do not extrapolate 192x192 fixture timings to a production game.
Stage 18B2b (material tiers, derived relief, STRATA and further view
lifecycle), native Vulkan, visual inspection, current unified acceptance
and merge audit remain open; release_ready=false.
