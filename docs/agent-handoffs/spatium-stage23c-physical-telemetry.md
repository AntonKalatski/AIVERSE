# SPATIUM stage 23C — physical GPU telemetry provenance

Task #341. Branch feature/aiv341_spatium. Previous handoff 85358d3c.

## Delivered
- `engine/gfx/Gfx.h` (89928d23): append default-Unknown `GpuExecutionKind` to DeviceInfo, independent of hardware ray tracing. Vulkan (b1894d73) classifies native discrete/integrated device types as Physical, CPU as Software, virtual as Virtual; unknown refuses. Metal (1aa4f8db) classifies native non-simulator MTLDevice as Physical. Driver reporting is not hardware attestation. Other backends remain Unknown.
- `engine/spatial/SpatialPerformanceRouter.h` (8cc74887) shares explicit measurement provenance and relative improvement predicates. `MortonMeasuredRoute.h` (c6b9c742) uses them and requires explicit PhysicalGpuCompleted source for records. Keeps CPU/GPU intervals separate; sum remains a diagnostic comparison proxy, never recorded as generic nonoverlapping critical-path phase costs. Generic backend selection and maintenance-route selection retain distinct semantics.
- `engine/render/StrataSpatialRouteTiming.h` (21916b5d) refuses nonphysical/unknown classes before requesting or collecting scoped timings and requires completed fence and valid sample. Adaptive adapter defaults to legacy if timing admission fails. No change to production rendering or generic deterministic queries.
- `tests/libraries/spatium_morton_measured_route.cpp` (00f73bff) supplies explicit synthetic physical evidence for pure-policy tests and checks software/CPU rejection. Not executed in this stage.
- Both spatial skills and STRATA skill updated (4fc829c2, f4532dad, c5312205); feature manifest, feature-policy API paths and migration ledger reconciled (44e2a446, e9561fc3, d5fbac07).

## Verification and limitations
GitHub contents updates succeeded; updated policy and timing bridge read back, JSON manifest and policy parsed. No new checkout, compilation, test execution, actual GPU measurements or native acceptance in this stage. Stage 23A's CPU results are historical report only, not rerun here. Generated skill catalog metadata was not changed; catalog generate/check/list not executed. Driver classification is necessary but not sufficient for valid physical performance measurement or parity. No automatic production integration, no full generic backend chooser replacement, no measured speedup and no main merge.

## Next
Build native targets, execute CPU tests and strict Metal/Vulkan owner fixtures, validate scoped timing against actual readback parity and inject failure/timeout cases. Establish exact owner-backed certification and a production-safe renderer entry point without duplicate draw authority. Reconcile main and run full catalog/layer/feature checks before merge.
