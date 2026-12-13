# MACRO Sand & Grass — live diagnostic HUD

2026-12-01; destination demo/macro-sand-grass-20261201; parent b548ab81f40f0502804c5a571046b77f3d79f6e8.

## Scope

User asked how many grains are in the camera and accepted a live HUD. The
previous area-based answer was an estimate, not GPU evidence. This stage
implements live review diagnostics without changing MACRO material rendering,
scene assets, quality or feature flags.

- engine/render/MacroFrustumEstimate.h: reusable CPU diagnostic for clipping
  static chart triangles against all six perspective frustum planes in
  camera-relative double precision. Barycentric polygon area gives the
  surviving fraction; count = metric UV area * density / cellMetres^2.
  Computes world surface area and summed projected pixel footprint; one-sided
  backfaces are excluded. No grain enumeration, GPU readback or occlusion.
- apps/renderbench/MacroReviewHud.h: snapshots imported granular triangles
  before upload/off-mode profile removal (100k triangle cap). Updates current
  frustum estimate at 4 Hz and on camera cuts; supports the demo's static,
  ordinary perspective chart, not arbitrary deformed/streamed/overlapping
  model geometry. Shows actual MACRO family tier counters, draw calls,
  model triangles, post/GI/sky state, camera speed/near clip and shadow texel.
  Separate GpuTimingRouter subscriber, at most one outstanding query, 250 ms
  request cadence, two-second stale/cancel guard. FPS is successful render
  callback interval, GPU ms is completed whole-frame time (not MACRO-only).
- apps/renderbench/Bench.h/main.cpp: integrate into --macro-review only,
  F2 visibility toggle; no input interception, post-PRISMA rendering, JSON
  last diagnostics on review exit. No HUD in benchmark/tour/still paths.
- CMakeLists.txt, tests/render/macro_frustum_estimate.cpp: CPU regression target
  macro_frustum_estimate, checks full and partial clip, projected footprint,
  zoom, near/far, backface, two-sided and micrometre near-plane inputs.
- README: diagnostics semantics, limits and controls.

## Executed

Standalone C++20 compile of the exact new helper and regression fixture
with -O2 -Wall -Wextra -Werror in a Linux container and execution: PASS.
First draft's near-clip fixture had a triangle plane passing through the
camera; corrected the fixture and reran. The final regression passes.
No native renderbench build, shader compilation, physical Metal run, HUD
screenshot, FPS or performance acceptance on Mac executed here. The reported
grain count is not actual visible unique grain IDs. Whole-frame timestamps
may be unsupported or delayed on a device.

## Mac

    cd "$HOME"
    K="$BUILD_VOLUME"
    [ -d "$K" ] || K="$BUILD_VOLUME"
    cd "$K/AIVERSE-macro-sand-grass"
    git fetch origin demo/macro-sand-grass-20261201
    git checkout --detach FETCH_HEAD
    bash demos/macro-sand-grass/run.command review

F2 toggle. Review exit report at $BUILD_VOLUME/AIVERSE-builds/macro-sand-grass/review.json.
For source CPU target when tests enabled:
    cmake --build <build> --target aiverse_macro_frustum_estimate_tests
    ctest --test-dir <build> -R '^macro_frustum_estimate$' --output-on-failure

Next: compile native renderbench, check overlay, verify live counts and actual
GPU timestamp delivery on Metal; optional future unique-grain visibility
telemetry would require bounded per-fragment GPU provenance and its own
acceptance, not this CPU estimate. Main and upstream feature branch unchanged.
