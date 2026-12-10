# SPATIUM — stage 21 persistent STRATA diagnostic Morton snapshots

Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: 1d44597b2d08695fdfb6ce9b12d5ff4f9fd02b81.
Persistent implementation: 7e740481f3859464e27f5c6fe4666022006a05e0.
Six-step native Metal fixture: f4f7236e640345896018bf81ac26a1b983a6d8a8.
Code, fixtures, skills and manifest tip before this handoff: 55742b4863c4f62526a4a0668ff6b199123ba2a7.

## Delivered
- engine/spatial/MortonSnapshotPolicy.h: RHI-independent stamp and route policy, scene/storage/topology/geometry/previous-geometry/count identity, Rebuild / FullRefit / DirtyRefit / Reuse / Refused. Cold or mismatched topology/storage/domain/retained handles, forced rebuild and lower geometry revision rebuild. Equal geometry reuses only without dirty claims; a certified empty complete delta from the cached revision also reuses. Complete delta of at most count/8 uses dirty refit; gap, incomplete delta or larger delta uses full refit. This is a fixed heuristic, not calibrated timing. Completed-fence predicate rejects unknown or incomplete fence.
- engine/render/StrataSpatialPrefilter.h: optional persistent fields on SpatialDiagnosticInput, caller-owned inverse/dirty ordinal/flag storage, retained permutation and binding, route-specific work and logical byte admission. All buffer capacities and distinctness checked. Reuse skips maintenance; full/dirty refit compose existing GPU kernels; rebuild prepares inverse index. Query and mask run every time. Device identity pinned even on partial pipeline initialization. Warm state invalidated before encoding, only restored after successful prefilter encoding. Prior fence retained on partial failure. Single outstanding diagnostic submission including one-shot mode; no implicit wait. Caller must retain resources through last consumer and must not overwrite any prior leased buffer before completion.
- engine/render/StrataGpuCulling.h/.cpp: append spatialMaintenance encode receipt, optional input buffers included in alias check, public invalidateSpatialDiagnostic() and observed GPU failure invalidation. Invalidation does not retire fence. Ordinary STRATA selector, diagnostic-only restriction, geometry/frustum certification, and production indirect ownership unchanged. No shader ABI change. Caller must advance storage epoch on handle recycling, acceleration overwrite, device recovery or reused revisions after rollback/replay; source changes require accurate geometry revision and complete dirty list if claiming one. A false certificate remains unsafe. This stage does not generate owner-certified bounds or dirty ordinals automatically.
- tests/libraries/spatium_morton_snapshot.cpp and CMake target aiverse_spatium_morton_snapshot_tests / spatium_morton_snapshot_policy: exact route policy across six sizes and every dirty count, revision gap, rollback, forced rebuild, epoch changes, invalid stamps and fence boundaries.
- tests/render/strata_metal_parity.cpp: existing two-instance one-shot case retained; adds six persistent cases over 16 instances, completed-fence admission between frames, rebuild/reuse/one dirty ordinal/full refit after revision gap/storage epoch rebuild/camera motion reuse. Compares receipt, CPU-selected ranges, examined node count and GPU mask; native fixture authored but NOT COMPILED or RUN.
- Feature policy, both spatial skills, STRATA skill, migration ledger and feature manifest updated. CPU spatial package remains 0.15.0.

## Actual verification
Reconstructed two exact files and verified git hash-object equality:
- engine/spatial/MortonSnapshotPolicy.h f7bdcb5b07620052240ee885fa9f8f8affcc3e55
- tests/libraries/spatium_morton_snapshot.cpp 85ef216469c32a1c6dd3025e77c7b01ba9e68f99

Compiled and ran g++ and clang++ -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. tests/libraries/spatium_morton_snapshot.cpp; clang++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -I. on the same fixture. All three returned zero:
`SPATIUM Morton snapshot policy PASS cases=5297 fenceChecks=7`.
No sanitizer report. Tests cover pure CPU routing/fence predicates, not actual GPU maintenance, buffer leases or selector execution. No new GPU tests executed this stage. At 4096 instances maintenance dispatch counts derived from existing kernels: rebuild 1 keys + 12 merge + 3 materialization + 1 inverse =17; full refit 3; dirty refit 4; reuse 0. Every route still dispatches query/reset, mask and STRATA selection; Vulkan adds its existing internal indirect/safety passes. Not measured performance.

## Blockers / limitations
Actual git ls-remote failed DNS resolution of github.com in build environment. Full repository checkout, native STRATA compilation, Metal persistent end-to-end fixture, Vulkan shader acceptance, full CTest, catalog/layer/feature checks and merged-tree Mac quick gate NOT RUN. Main diverged independently: 283 ahead / 40 behind at manifest tip. No merge or force push. The retained cache serializes diagnostic requests until completed fence, may refuse consecutive frames while GPU work is in flight, and retains only one snapshot; no multi-flight ring or per-view query cache. Dirty refit still scans flags and budgets worst-case full refresh. Actual owner-certified bounds/dirty source, physical GPU telemetry and Adaptive Performance Router integration remain pending. No production activation, no measured performance claim.

## Next
1. Establish real owner-certified conservative instance bounds and matching legacy clip frustum, with revision/lease receipts; validate transforms and all selectable cluster bounds, preserve ordinary route on refusal. Add bounded multi-flight acceleration storage and actual completed-device acceptance before production use.
2. Connect measured routing after calibrating complete legacy-vs-spatial costs, not just maintenance dispatch counts. Maintain fallback, avoid duplicate authority. Continue LumaWeave, VFX, AI/network/picking and remaining query inventory in parallel where owner boundaries allow.
3. Reconcile main and execute native gates before merge.
