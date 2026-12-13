# MACRO Stage 17B1 — completed-view GPU pressure and scratch burst

Branch: `feature/macro-microgeometry-20261130`; observed parent: `9beeea3325a4124ba1f3944b515e801049f0e10c`.
Stage 17A adaptive admission is retained. TerraWeave remains delegated.

## Delivered
- Independent per-view four-tier MACRO work governor in the existing bounded
  ScreenTileHistory owner; PRISMA feeds accepted completed scoped view GPU
  queries, not whole-frame or CPU/FPS approximations. The time covers the
  view, not isolated MACRO cost. A new history ignores the prior sequence.
- Default 60 Hz target, 4 slow / 24 fast query hysteresis, 6-query cooldown;
  stale/missing data removes burst and holds reductions. Separate CPU
  freshness and real completion-fence checks. No waits or nested timing.
- Automatic renderer clamps caller jobs and sample budget to the view tier,
  current scratch availability and existing three-pass draw cap.
- Keep eight scratch slots; third-job burst requires two remaining free/
  completed slots, preserving original stable allowance. Failed allocation
  slots remain occupied through actual fence. Explicit callback unchanged.
- Add adaptive tier/timing/effective sample budget diagnostics. Tests authored
  for transitions, duplicates, freshness, independence, reserve and caps.

## Changed paths
- `engine/render/MacroScreenTiles.h`
- `engine/render/MacroTileScratchPool.h`
- `engine/render/Prisma.cpp`
- `engine/render/Renderer3D.h`
- `engine/render/Renderer3D.cpp`
- `tests/render/macro_screen.cpp`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `engine/render/MacroAdaptiveReplay.h`
- `docs/handoffs/macro-stage17b1-view-gpu-pressure-2026-12-01.md`

## Verification
Source changes and focused repository assertions authored. Full checkout,
C++ compile, macro_screen execution, native GPU visual/timing tests, catalog
check/generate and feature audit NOT RUN in this continuation. Catalog metadata
unchanged. The chosen default target/thresholds are conservative initial
policy values, not hardware-calibrated. Timing comes only from hosts that
already report per-view scoped results; an untimed view keeps baseline.
Late host query readout is not independently camera-cut stamped by this
stage. No guaranteed fairness across views or renderer instances.

## Remaining
Stage 17B2: validate live host timing coverage, improve multi-view fair
admission and profile repeated scratch allocation/cost; retain actual
fence ownership. Stage 18: full Metal/Vulkan, Studio, fallback, visual
quality, measured performance and merge gates. Local replay stays opt-in.
No terrain files, separate MACRO mesh, gameplay changes or main merge.

```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_screen_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_screen$' --output-on-failure
python3 tools/skills/catalog.py check
```
