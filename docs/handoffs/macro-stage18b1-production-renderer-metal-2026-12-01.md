# MACRO Stage 18B1 — production Renderer3D Metal scene

Branch: `feature/macro-microgeometry-20261130`; observed parent: `0da86b40e2ef5af9d21291509408fbcd93becf2c`.
Stage 18A unified focused acceptance PASS on 67f022c8 is recorded in its
handoff. This stage adds a new native gate, not evidence that it passed.

## Delivered
- Opt-in macro_renderer_metal target links the existing production
  runtime archive and uses its macOS aiverseMain entry point. Real
  offscreen Metal, actual PBR Model upload, normal texture, 4cm metric
  granular chart and ordinary opaque foreground. Renderer3D automatic
  replay, production PRISMA HDR storage and ordinary resolve.
- Eight 96x96 captures: material off, native analytical, local 2x2,
  local 4x4, stationary repeat, custom opaque blocked fallback, 10x
  closer native/local. Request a single central 32x32 tile per submission.
- Require actual encoded replay and actual HDR pixel changes; compare
  full native depth bytes, outside pixels and interior foreground,
  deterministic repeat and exact native fallback. Read only after
  writer pass ends; no production readback or fake attachment content.
- Save actual presentation PNGs under macro-renderer-metal-captures.
  Print direct renderer and PRISMA known allocation byte counts.
- Metal focused runner builds and executes the new CTest independently
  of the uploaded-attachment native compute fixture.

## Changed paths
- `CMakeLists.txt`
- `tools/macro/acceptance.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `tests/render/macro_renderer_metal.cpp`
- `docs/handoffs/macro-stage18b1-production-renderer-metal-2026-12-01.md`

## Targeted Mac run
```sh
cd $BUILD_VOLUME/AIVERSE-macro-stage18
git pull --ff-only origin feature/macro-microgeometry-20261130
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/macro-stage18 -DAIVERSE_MACRO_GPU_TESTS=ON
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro-stage18 --config Release --parallel 8 --target aiverse_macro_renderer_metal
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro-stage18 -C Release -R '^macro_renderer_metal$' -V --output-on-failure --no-tests=error
```

## Verification and limitations
New C++ fixture and CMake/runner integration authored; no local full
checkout, native compile, CTest, GPU execution, visual image inspection,
catalog check or merge audit in this continuation. Thresholds, metric
chart and comparisons are test design choices, not calibrated GPU
results. Fail closed if actual renderer silently falls back or produces
no changed pixels. Test isolates direct rigid LOD0 draws with shadows,
SSR/trace, instancing, MDI, ICB, auto LOD disabled. This does not prove
STRATA/LOD transitions, normal-derived height mode, multi-camera fairness,
extreme zoom at arbitrary scales, Vulkan production scene parity or
real performance. Stage 18B2 must add further scenes, live camera
transitions, timings without fixture readback, and multi-view stress.
Local replay remains opt-in; release_ready=false. No main/terrain changes.
