# SPATIUM Stage 30B — native multi-item mixed-route acceptance

Task #341. Code commit 1d8330b39d6a6c82a5bab575f1726eaed8b8631f; previous 25d09def.

`tests/render/strata_metal_raster_parity.cpp` adds a separate multi-mode with three distinct source transforms, two probe owners borrowing one batch mask and the third ordinary. Both selected and overflow frames require two actual successful prepares/submissions and no host fallback, independent GPU status readbacks, duplicate queue/readback refusal, exactly three original opaque instances relative to empty baseline, exact legacy pixel parity. Existing single-item and ordinary raster modes preserved. `CMakeLists.txt` registers strata_metal_spatium_pbr_multi under existing AIVERSE_SPATIUM_METAL_PBR_PROBE_TESTS opt-in with separate capture prefix. Manifest and migration ledger updated.

Actual checks: source inspection of selector per-submission slots and renderer instance accounting; GitHub writes succeeded. Linux, no xcrun, checkout DNS failure exit 128 (observed this turn). Native compilation, CTest, actual pixels/status/timings and catalog checks NOT RUN. On Mac run both strata_metal_spatium_pbr_probe and strata_metal_spatium_pbr_multi. No automatic production or main merge.
