# SPATIUM stage 22I — adaptive diagnostic dispatch

Task #341. Branch feature/aiv341_spatium. Previous handoff e6fcd24d.

## Delivered
- `engine/render/StrataSpatialSnapshotGpu.h` (722c9d4a, b5ba9cc2): optional route admission gate evaluates predicted maintenance before allocation/upload. Check actual encode receipt; mismatch refuses and invalidates accepted acceleration state while preserving fences. Fixed proposal-before-input declaration during source review.
- `engine/render/StrataSpatialAdaptive.h` (b2876b14): explicit diagnostic-only adaptive host adapter, one request per frame, separate legacy selector and per-frame-slot fences, minimum baseline warmup and eight-frame baseline refresh/trial cadence, opt-in independently certified spatial trials, measured per-route admission, isolated fallback and timing sample exclusion after failed spatial attempts. Legacy indirect handle is not exposed. Shared scope timing collector and readback routing reused; reset and settled-device shutdown explicit.

## Verification and limitations
GitHub contents writes and source readback review only. No checkout, compilation, CTest, native Metal/Vulkan parity, performance measurement or catalog validation. Host must supply equivalent workload key/epoch, source lifetime epochs, independent parity certification and metadata leases. Adapter not installed in Renderer3D; diagnostic-only, max 2048 output records and one request per frame. Trial cadence/thresholds uncalibrated. A refused spatial attempt can add overhead before fallback; intentionally not recorded as clean legacy timing. Scope timing is encode/fence-based, not proof of valid readback. No production activation, no main merge. Skills and manifest pending.

## Next
Prioritize build and test gate: register pure fixtures; add numerical envelope, owner preparation, multi-flight failure/budget and adaptive timing fixtures. Run real Metal/Vulkan parity and scoped timings. Fix compile/runtime issues, establish owner-backed parity certification and production integration only after evidence. Update skills/catalog/manifest and reconcile main.
