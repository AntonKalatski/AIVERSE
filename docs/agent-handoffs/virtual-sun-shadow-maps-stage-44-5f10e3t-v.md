# Stages 44.5f10e3t–v — Multi-view demand union

2026-12-07; branch feature/virtual-sun-shadow-maps.
Base: 9d8d4fa549bff80fbf6e8c98795eeb2fe5ad290e.
Plan/roadmap: 885dda38bfec71b131afebf1e8fc6f28793c1fef.
Implementation: 311475d33d8b58c16aaeee8898c1e174559e34ab.
Cache regression: b48626d04d39741059ec56485a4b3d3e24d234b0.

## t — Explicit feedback snapshots
SunShadowReceiverFeedback::snapshotDemand copies prepared, fresh absolute page demand with its own projection/frame/fence. SunVsmSecondaryDemand bounds the host to seven secondary views, each at most kSunVsmMaxRequests. No snapshot certifies caster completeness. Compare exact audience policy, world epoch, light-space basis and depth interval; tracker-local space revisions are not compared across views. Reject duplicates, same view, current/future/stale captures and pages outside either source or primary window.

## u — Shared page scheduling
sunVsmMergeViewDemand interleaves one new page per accepted view per round (primary first, stable view ID order), retaining per-view request order and assigning explicit decreasing priorities for the existing cache. Deduplicate after absolute coordinate checks; preserve existing cache, physical pool and combined directional/local/static/dynamic page-job quotas. Cap merged requests at 65536. No GPU allocations or secondary atlas introduced. One primary clip window remains the limit; off-window receivers still use conventional fallback. Optional CPU copies/scratch allocations are bounded but not yet benchmarked.

## v — Renderer integration and regressions
Renderer3D::setSunVsmSecondaryDemand copies a bounded packet after primary caster request and before draws. Reset on beginScene, discard and shutdown. renderSunVsmCasterPages consumes the union on the existing primary path; counters expose accepted/rejected views, outside/duplicate/omitted pages. No secondary demand is attached by default. tests/render/sun_vsm_receiver_feedback.cpp extends the existing CPU fixture with deterministic ordering, different tracker revisions, stale/duplicate view IDs, policy/depth mismatch, wrapped-key alias, view capacity and actual existing CPU cache scheduling with job budgets 2, 1, 0. Feature manifest and in-progress roadmap updated.

## Verification and remaining work
Source anchors and GitHub diff inspected. CPU fixture, native compilation, CTest, Metal/Vulkan, visual parity, timing, skill catalog and manifest checker NOT RUN. No visual captures. Main unchanged; not synced into branch in this batch.
Host still must own independent secondary feedback producers and their GPU lifetimes, collect fresh snapshots on the same device, and feed the primary on the next frame. Automatic LENS depth capture/scheduling and GameClient activation remain pending. Do not equate advisory demand with exact caster-cohort proof. Next: per-view feedback ownership and same-device fence validation, native renderer union tests, LENS output readback, LOD equivalence gate and workload benchmark.
