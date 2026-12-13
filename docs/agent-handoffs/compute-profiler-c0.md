# compute-profiler — stage C0 handoff (twin catalog and guard)

Branch: claude/project-thread-hippqu. Stage commit: e7d1323a215ab229df1418966f9d2dc308156531 (base main 9803bfd4).
Plan: https://claude.ai/artifact/W9r3rrhPHa6i3wcRfjxXFd (user approved 2026-12-12, including the load-adaptive
CPU/GPU switch as stage C5).

## Done
- `engine/compute/ComputeTwinCatalog.h`: constexpr table `AIVERSE_COMPUTE_TWINS(X)`, one row per algorithm:
  id, area, CPU reference header, twin header, check (`BitExact` / `Tolerance` / `Conservative` / `Exempt`).
  66 rows: SPATIUM 34, NAV 15, noise, grid fields (+ watershed exempt), Voronoi exempt, BC encode + mip, map gen 2,
  bake 2, vision, caverns 2, cloth, SpectraFX particles, VIVID sparse morph, MotionPath exempt.
  `TwinInfo::switchableLive()` = bit-exact with a twin (C5 uses it). static_asserts: unique ids, exempt <=> no GPU.
- `tools/compute/check_twin_catalog.py` (CTest `compute_twin_catalog`) + `tools/compute/gpu_support_headers.json`
  (37 Gpu*.h that are helpers / layouts / render pipeline / lifetime, each with a reason).
- Manifest `docs/features/compute-profiler.json`, roadmap `ecs/compute-profiler` (in-progress, text names 4.1.0;
  roadmap `target` only takes YYYY-MM), feature-policy entry, `docs/compute-gpu.md` "Twin catalog".

## Finding that shapes C1-C5
Almost every twin is called only from its GPU tests. In engine runtime only `GpuRayQuery` (via CompressedWideBvh /
ShapeCast), `bakeLightingWith` (GpuBaker) and SpectraFX (own ExecutionPolicy) reach a GPU path. C4/C5 wire runtime
call sites through a policy; until then a live capture shows CPU paths.

## Tests (real, Linux x64, this commit)
- `python3 tools/compute/check_twin_catalog.py .` -> OK, 66 algorithms, 37 support headers.
- Negative check: an untracked `engine/nav/GpuFake.h` -> rc 1 with the expected message (file removed).
- `g++ -std=c++20 -fsyntax-only` with the header included and `static_assert(computeTwins().size()>60)` -> OK.
- `tools/genre/check_engine_genre_free.py`, `tools/numeric/check_numeric_mode.py`, `tools/agents/check_contracts.py` -> OK.
- NOT RUN: CMake configure/ctest of the new test entry (no build tree yet; C1 builds one), Mac, Android.

## Classification calls to review
Tolerance/conservative assignments for SPATIUM follow each header's own parity comment; rows whose header states
no parity rule and run float math (ray query, mesh SDF, SDF primitive BVH, wide BVH query) are `Tolerance`.
Render-pipeline GPU headers (scene culling, ICB, two-pass occlusion) are support entries, not twins.

## Next
C1: `engine/compute/ComputeProfile.h` — `ComputeScope` (CPU steady_clock + GPU via `GpuScopeTimingRouter`,
transfer bytes), per-thread ring buffers, zero cost when off, owned per device/host (no global singleton).
