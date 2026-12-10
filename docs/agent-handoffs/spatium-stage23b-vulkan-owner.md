# SPATIUM stage 23B — strict Vulkan owner acceptance

Task #341. Branch feature/aiv341_spatium. Previous handoff 7d2d8f65.

## Delivered
- `tests/render/strata_vulkan_kernel.cpp` (c78a83a1, 34aff713): real headless Vulkan owner-backed pooled triangle fixture, 16 instances, 8 visible. Three cold acceleration slots in one frame, refusal of fourth, early shutdown refusal and logical budget denial, then Reuse, DirtyRefit, FullRefit and source epoch Rebuild. Compare eight readbacks (including uncertified adaptive Legacy fallback) against CPU selection and expected count. Explicit fixture-only certification; no production activation. `--require-spatium` runs the owned fixture and fails if required caps/device unavailable. Existing ordinary runner may skip unsupported owned fixture, printing explicit SKIP.
- `CMakeLists.txt` (e469a08d): opt-in `AIVERSE_SPATIUM_VULKAN_OWNER_TESTS=ON` registers strict `strata_vulkan_spatium_owner` using existing Vulkan kernel target, no new selector or backend.

## Verification
GitHub contents updates succeeded. Source contracts inspected: existing Vulkan pooled geometry fixture, shared selection receipt, Device fence/wait APIs. No local checkout, native compilation, shader compilation, CTest, actual GPU execution or measured timings performed in this increment. Stage23A reported isolated CPU evidence is historical and not rerun here. Native fixture assertions describe expected outcomes, not observed PASS results.

## Remaining issues and next
- Build existing Vulkan target and execute strict test, and run Stage23A Metal fixture on Apple hardware. Strict Vulkan device admission does not distinguish a physical GPU from a software implementation; do not treat software timing as physical calibration.
- Test real completed scoped timing, adaptive exploration and actual measured selection, invalid/partial upload and dispatch failures, mixed-instance numerical envelopes and stale evidence. Existing generic `engine/spatial/SpatialPerformanceRouter.h` was located; it handles CPU/GPU spatial backend choice and rejects software GPU calibration. STRATA maintenance-route policy is currently separate and uses CPU+GPU cost proxy, not the generic critical-path contract. Unify or explicitly define the boundary before production and require physical device evidence.
- Skills/catalog/manifest reconciliation and Renderer3D production integration remain pending. No merge to main.
