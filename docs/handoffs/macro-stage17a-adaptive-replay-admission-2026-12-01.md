# MACRO Stage 17A — adaptive replay admission

Branch: `feature/macro-microgeometry-20261130`; observed parent: `a09fd2606f492bc00dd851ceb87d46ff33559e6d`.
Stage 16B2 resident relief is retained. TerraWeave remains delegated.

## Delivered
- CoverageFirst admits ranked complete 2x2 tiles first, then promotes selected
  4x4 requests with remaining budget. Material priority and centre retention
  choose order; previous encoded low-rate promotion delays remain enforced.
  Explicit callers retain the old QualityFirst default.
- Precompute rank/history lookup once per unique demand rather than inside the
  sort comparator. Bound all work by the existing sparse demand and job caps.
- Preflight the complete sealed exact selected command inventory before closing
  the native opaque pass. Bound automatic jobs by scratch capacity and the
  existing worst-case three-pass draw budget (65536). Keep runtime resource,
  draw, raster, compute, depth and ownership guards; no partial occluder replay.
- Add planned/encoded sample and native footprint counters, demand/skipped/
  downgraded counters and draw-limited job diagnostics. Encoded is not GPU
  completion or proof every native pixel was refined.

## Changed paths
- `engine/render/MacroScreenTiles.h`
- `engine/render/MacroScreenDemand.h`
- `engine/render/MacroSelectedCommands.h`
- `engine/render/Renderer3D.h`
- `engine/render/Renderer3D.cpp`
- `tests/render/macro_screen.cpp`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `docs/handoffs/macro-stage17a-adaptive-replay-admission-2026-12-01.md`

## Verification
Source changes and focused repository assertions authored. Full checkout,
C++ compile, macro_screen execution, native GPU visual/timing tests, catalog
check/generate and feature audit NOT RUN in this continuation. Catalog metadata
is unchanged; its skill documentation was updated.

## Remaining
Stage 17B: scratch throughput/multi-view fairness and real per-view GPU
timing-driven budget feedback; validate without weakening fence ownership.
Stage 18: full native acceptance (Metal/Vulkan, Studio, fallback, quality and
performance), catalog/feature gate and explicit merge. Automatic local replay
remains experimental opt-in. No terrain files, separate MACRO mesh, ECS
gameplay changes or main merge.

Focused configured Mac build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_screen_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_screen$' --output-on-failure
python3 tools/skills/catalog.py check
```
