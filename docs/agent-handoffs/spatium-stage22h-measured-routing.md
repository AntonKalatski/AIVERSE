# SPATIUM stage 22H — measured diagnostic routing policy

Task #341. Branch feature/aiv341_spatium. Previous handoff a078477c.

## Delivered
- `engine/spatial/MortonMeasuredRoute.h` (0ee83cd4): separate bounded CPU/GPU estimates for legacy and four maintenance routes, exact workload key, stale/invalid/duplicate sample rejection, three-sample minimum, 128-frame freshness, 15% entry / 5% exit hysteresis, per-side regression cap, parity and admission gates. CPU+GPU is a cost proxy only, not wall-clock frame time.
- `engine/render/StrataSpatialRouteTiming.h` (284c5df4): opt-in host benchmark bridge through existing per-Device GpuScopeTimingRouter, at most eight pending tickets; CPU steady-clock duration, completed-fence GPU evidence, actual spatial maintenance receipt rather than predicted route. Invalid/failed dispatches excluded. Explicit reset/teardown.
- `tests/libraries/spatium_morton_measured_route.cpp` (b80ff285): pure policy regression fixture, authored but not executed or registered in CMake.

## Verification and limitations
GitHub contents writes succeeded. Reviewed existing Device/GpuTimingRouter scope API. No checkout, compilation, tests, real GPU timing or parity executed. Existing global adaptive chooser not found by exact name; the implementation reuses the shared scoped timing collector and adds only a SPATIUM consumer policy. Host must supply equivalent isolated workload key/epoch, benchmark scopes and actual parity. No automatic production switch, no measured performance claim. Scope may be refused or backend may not support it; use legacy. Thresholds are uncalibrated. Skills/catalog and manifest still pending. Main untouched.

## Next
Integrate explicit diagnostic benchmark harness with comparable legacy and spatial calls, per-route maintenance receipts and complete CPU prep cost; connect decision to preflight with predicted vs actual route validation, default legacy on uncertainty and periodic controlled trials. Register and run CPU fixtures, native Metal/Vulkan three-flight parity, failure quarantine, budget and timing tests. Update skills/catalog and reconcile main before merge.
