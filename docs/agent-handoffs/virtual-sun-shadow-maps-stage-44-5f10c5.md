# Stage 44.5f10c5 — native dry terrain benchmark host admission (partial)

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base c0fc53fe1018196b24a143e55503e30f2e903897.

- Explicit AIVERSE_GEOMETRY_TERRAIN=1 extension of AIVERSE_GEOMETRY_ONLY=1 / AIVERSE_GEOMETRY_SHADOWS=1, existing no-FX native spectator benchmark guard and lighting.sunVsm opt-in. The existing surface-owner cohort commits before the benchmark terrain draw. Other suppressed surface passes stay suppressed; ordinary game path unchanged.
- Dry fully resident non-detail terrain preflight before frame publication, exact same fence and exactly one ordinary owner-frame revision advance, all-chunk upload/morph identity reconstructed at submission. Reject topology prewarm, changed map generation/signature, stale camera, water, detail, LENS capture and other uncertified sources. No enabling partial page data on failure. Existing static benchmark remains unchanged unless new flag set.
- Added compile-time API check. Source only, NOT RUN.

Next: actual native build and GPU fixture for this benchmark, then staged topology/detail LENS owner receipt and ordinary GameView independent road/shore/ground/actor/FX admission, local terrain receiver and finite forest. This is not a general gameplay activation.

Evidence: GitHub source update only. Native build, CTest, Metal/Vulkan, visual parity, performance, skill catalog and merged-tree Mac gate NOT RUN. Main unchanged.
