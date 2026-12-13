# Stages 44.5f10e4e–f — Checked multi-view caster replay

2026-12-07; branch feature/virtual-sun-shadow-maps.
Base: fba21121b6260fb502189d45f4c9569a92ccf621.
Plan: 179e3d84c2e37fa98aad843f13f5c86de92033d4.
Exact cohort / renderer / LENS implementation: 1238dae3e49e41a27702f6c41d74cd615ca6ec33.
Independent committed terrain replay: 01e712a094b5ea5d30ff36a33709b3c2c07fdf34.

## e — Exact depth cohort
SunVsmCasterCohort snapshots the admitted primary roster and omission bounds. Exact order-independent identity comparison, not a hash; includes record multiplicity and exclusion bounds. Requires same fence, valid records, no refusal, and fixed-base rather than camera-dependent terrain. Optional STRATA optimization sidecars are stripped from the copy. Host must independently certify completeness of every replay source; comparison cannot prove sources that were omitted from both submissions. Existing externally certified API remains available.

## f — Checked native replay
Renderer3D::requestCheckedBorrowedSunVsmLighting reuses the same-renderer CPU roster after beginScene, runs ordinary model caster capture and shared immediate mesh collection, compares before virtual colour admission. It never schedules GPU page jobs. Changed/extra/missing geometry or omissions refuse sampling while the primary lease remains available for another valid view. Separate checked/matched diagnostics. CameraClientAdapter::renderPreparedWithCheckedSunVsm exposes explicit feedback + checked borrowing; host still must arrange renderer LOD/batching policy and independently certify source submission.
Checked borrowing derives fixed terrain mode from primary cohort, then GameView requires current visual epoch, unrestricted vision and valid terrain owner. TerrainRenderer independently re-enumerates committed fixed-base records rather than reusing the primary receipt, registers terrain receiver through existing checked path. Ordinary secondary terrain is unchanged.
CPU roster fixture covers ordering, exclusions, revision, refusal, fence and fixed terrain identity. Native fixture adds matched and extra-caster rejected cases in combined/split modes; no extra page rendering asserted.

## Verification and limits
GitHub source diffs inspected. Compilation, CTest, Metal/Vulkan, actual committed terrain visual parity, native GameClient benchmark, timings, VRAM, catalog and manifest checker NOT RUN. No visual captures. No main changes or sync from main. Do not equate exact roster equality with full host source-owner certification. Production GameClient automatic checked borrowing remains disabled; the explicit LENS adapter requires opt-in. The previous trusted API is not removed. CPU cohort copies and comparison costs are bounded but unmeasured.

Next: wire the explicit checked path in the already admitted benchmark with finalized model replay and independently certified non-terrain owners; test missing/mutated terrain, custom/omitted sources and multi-camera output parity. Complete production admission only with real GPU validation and workload budget evidence.
