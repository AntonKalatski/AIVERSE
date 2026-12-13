# MACRO Stage 17B2 — rotating view admission and scratch reuse

Branch: `feature/macro-microgeometry-20261130`; observed parent: `e59c410cc2aeb8003df60d6f02e9f1ea9a3d63bf`.
Stage 17A/B1 are retained. TerraWeave remains delegated.

## Delivered
- Renderer-owned bounded 32-participant rotating admission, using stable
  generation identities on the existing per-view CPU histories. Distinct
  PRISMA owners with the same numeric view ID remain distinct.
- Current eligible demand is recorded even with no free scratch. For
  multiple previous consecutive contenders, rotate available stable
  one-job reservations; earlier views cannot consume a later reservation.
  No repeated claim by the same view in a submission. Single-view burst
  remains available. New/absent/gapped views have conservative transition
  behavior; no persistent visibility or GPU completion inference.
- Existing eight-slot scratch pool reuses independently matching exact
  texture groups and sufficient storage buffer capacity. Prefer exact
  ready/partial shapes before eviction. Grow a buffer before freeing
  the completed old handle. Failed attempts retain all surviving handles
  and stay quarantined until actual completion. No same-fence aliasing.
- Per-view grant and scratch reuse/create/release/failure diagnostics.
  Focused CPU and recording-RHI assertions added.

## Changed paths
- `engine/render/MacroScreenTiles.h`
- `engine/render/MacroTileScratchPool.h`
- `engine/render/Renderer3D.h`
- `engine/render/Renderer3D.cpp`
- `tests/render/macro_screen.cpp`
- `tests/render/macro_gpu_screen.cpp`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `engine/render/MacroReplayFairness.h`
- `docs/handoffs/macro-stage17b2-view-fairness-scratch-reuse-2026-12-01.md`

## Actual isolated verification

Copied exact committed headers into a local C++20 harness, verified Git blob
SHA-1 before compilation:
- MacroAdaptiveReplay.h: `42107d912e6016923aec25cedc81bc5ecd96f31c`.
- MacroReplayFairness.h: `0974fa3d38de4fb6b322febf8e6c39c3d36dee4d`.
- MacroTileScratchPool.h: `00b3d00a465d3e43a361c4f00033b409ac717f08`.

Compiled with clang++ -std=c++20 -Wall -Wextra -Werror -O2.
- PASS: 1,280 stable-roster scenarios (1..32 views, 1..2 available jobs,
  20 shuffled-order trials per combination), 2,309,120 claims with matching
  duplicate refusals, equal cyclic grants, transition/cap/identity cases.
  This executes the actual CPU fairness header.
- PASS: 44,892 randomized acquire attempts in the actual pool header
  (29,248 successful, 15,644 refused including 3,178 allocation failures);
  802 texture and 97,278 buffer reuse events. Checked deterministic full
  4x4 to 2x2 reuse (two native textures and three buffers), partial retry,
  exact dimensions and capacities, distinct per-submission handles,
  fence-safe destruction, eight-slot resource enumeration and idle failure.
  Uses minimal recording RHI/evaluator/tile/record scaffolding with simulated
  Metal/Vulkan backend tags and fences, NOT native device execution or
  the repository recording-RHI fixture. Record sizes in this harness are
  scaffolding, not production ABI verification.

## Verification limitations
Source changes and repository fixtures authored; full checkout, native compile,
CTest, catalog check/generate, feature audit, live host timing coverage,
real GPU multi-view fairness, throughput and visual tests NOT RUN.
Catalog metadata unchanged. This is per-renderer best-effort scratch
fairness, not equal GPU-time fairness. Current roster is predicted from
the preceding consecutive submission; a missing view may waste a slot
for one submission. Anonymous histories share one identity, registry
overflow defers, multi-view stable work is at most two jobs, and actual
free resources can still prevent an admitted view from encoding.
Buffer reuse retains bounded high-water memory, not lower VRAM.
No terrain files, separate MACRO mesh, ECS gameplay changes or main merge.

## Remaining
Stage 18: full native acceptance and fix failures (Metal/Vulkan, Studio,
fallback, visual stability and performance), including actual host scoped
timing availability and calibration. Local replay stays experimental
opt-in. Do not enable by default or merge on source-only evidence.

```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_screen_tests aiverse_macro_gpu_screen_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(screen|gpu_screen)$' --output-on-failure
python3 tools/skills/catalog.py check
```
