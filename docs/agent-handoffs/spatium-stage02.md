# SPATIUM — stage 2 sparse bounds updates
Date: 2026-12-07. Task #341. Branch: `feature/aiv341_spatium`.
Previous stage: 7bc9849b7790c0ba4458d77916db113856975858.
Code/test tip: d5820e4988ffb6658b68f5924f206a3a64d20420.
Manifest/package/skill tip: 51a8e0dd1f079bbbaf53841f57bfaa95f73d6d4c.

- Bvh.h: stable ID-to-position and leaf mappings, parent links, sparse refitChanged with bottom-up unique dirty-node refresh and work counters; original full refit preserved. Extra per-entry metadata increases memory.
- Spatial.h: contains and updateExisting; no bucket churn for identical cell ranges or oversized-to-oversized movement.
- AdaptiveSpatial.h: validated update(span<Entry>) across CPU backends; explicit conversion between distinct ordered-grid and hashed-grid Bounds types fixes a stage 1 compile-time mismatch. Sorted, unique query results unchanged. Existing IDs only; structural edits rebuild. Auto remains on selected backend until build. Exclusive publication barrier required; grid allocation failure is not atomic.
- tests/libraries/spatium.cpp: parity vs fresh flat rebuild, no-op work counters, boundary movement, duplicate/unknown/malformed batch rejection.
- libraries/catalog.json (spatial 0.4.0), both spatial skills and feature manifest updated.

Verification: git ls-remote failed DNS in this environment; full checkout unavailable. C++ compilation, CTest, catalog, layer, native consumer, Mac quick gate and performance tests NOT RUN. No runtime or speedup claims. No engine callers migrated.
Next: user requested actual GPU algorithms; implement reusable RHI compute queries with resident output, conservative float AABB/frustum semantics, portable fallback, then wide BVH and grid GPU traversal. Keep deterministic authority on CPU, and migrate all existing spatial call sites only after typed parity gates. Do not fork renderer ownership.
