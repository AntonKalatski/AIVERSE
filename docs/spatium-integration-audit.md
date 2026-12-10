# SPATIUM integration audit — Stage 37A/B

Snapshot: feature base `ac25f9f9549adbd5178c2a53a809394fd38f4161`, main `466bbd7bf0fe588d9d35eb63d0cc07d2167d19e2`. GitHub comparison reported 564 feature-only and 43 main-only commits, merge base `27dae8195f409c3747f4b013b44a7ebf23071472`. Feature-side changed-file response contains 250 entries and may be truncated; do not treat it as a complete conflict list. Known overlapping paths:

- CMakeLists.txt
- docs/agents/feature-policy.json
- docs/devlog/systems.json
- engine/gfx/Gfx.h
- engine/render/Renderer3D.cpp
- engine/render/Renderer3DModels.cpp
- engine/render/StrataGpuCulling.cpp
- engine/render/StrataVulkanCullingShaders.h
- tests/tests_world.cpp

An overlapping path is not a proven conflict. Preserve #332 Web shader payload compaction and other main-only corrections. No merge was attempted from the connector, and main remains unchanged.

## Reviewed boundaries and outstanding audit

| Area | Shared scope | Owner-specific or outstanding |
|---|---|---|
| DDGI/GI/AO | cell conversion, ray slabs, Morton bit/order helpers | surfel validity, hash ABI, GPU traversal and resource lifetime, native parity |
| SpectraFX | bounded normalized cell insertion | packed part masks, transport and shader ABI |
| AI/Senses | ordered immutable BVH and stable ranking | exact fixed arithmetic, LOS callbacks, budgets, alert ordering, replay |
| NavMesh | finite-grid address and dirty tiles | stacked spans, portals, A*, funnel, graph caches |
| Replica/streaming | dense traversal and chunk cube iteration | sparse network scan, hysteresis, wire format, residency, other network and streaming consumers |
| Studio/MARKUP | ray intervals, polygon predicate, pixel enumeration | alpha, transformed geometry, GPU ownership, deformation/terrain policies, other editor consumers |
| Physics | earlier shared broad phase | solver-owned internal BVH and narrow-phase, no second authority |
| Rendering | earlier STRATA diagnostic presentation route | native hardware, device-specific timing, no production routing |

This is a reviewed-path ledger, not exhaustive inventory. Run `tools/spatial/audit_queries.py --json` on a complete checkout and classify additional matches; lexical matches are not proof of semantic equivalence. Hardware BLAS/TLAS, graph/pathfinding, exact narrow phase and pixel ownership remain distinct.

## Integration workflow

1. Fetch both branch and current main into a complete local clone.
2. Run `git merge-tree --write-tree HEAD origin/main` in the feature worktree to obtain a non-mutating conflict probe (Git writes objects, not a merge commit or checkout).
3. Reconcile all actual conflicts in a separate integration worktree; preserve the feature branch history and main's corrections.
4. Regenerate/check/list skill catalog on the reconciled tree; commit any required generated output.
5. Run the focused acceptance script, then the mandatory `./run-tests.sh --quick --build-dir <external-build>/all-tests` on the exact candidate tree. Verify actual GPU evidence, skip handling, replay/checksum and visual checks as applicable.
6. Only after owner review and all gates, squash the final feature into main according to AGENTS.md. Do not fast-forward or regular-merge feature history.

No tests or merge-tree probe were executed by this connector session.

## Stage 38A — exact tree integration

Complete tree comparison supersedes the earlier capped feature file list. At feature `7d050cb61b95907b838d1fe6edc1f65e9b1c1ccc` and the same main snapshot: 249 feature-only paths, 147 main-only paths, nine distinct overlaps. Main-only paths transferred by exact Git object identity; five textual patches validated against common ancestor and applied by unique complete context. JSON policies and devlog merged structurally. STRATA Web shader payload changes reconciled with SPATIUM's dynamic shader variants by Web-only stubs while retaining native bodies. Candidate lives on a separate integration branch with both parents; original feature and main remain unchanged. No native test or merged-tree quick-gate evidence yet.
