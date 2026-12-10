# SPATIUM stage 22G — owned diagnostic snapshot GPU manager

Task #341. Branch feature/aiv341_spatium. Previous handoff 08ad39cf.

## Delivered
- `engine/render/StrataSpatialSnapshotGpu.h` (67af9a2f056b056d1a1e478bb63a0b549f12232a): dedicated diagnostic selector and up to three lazily allocated independent acceleration slots. Fixed configurable capacity (<=4096), aggregate logical acceleration-buffer budget, checked upload of complete bounds and dirty ordinal prefix, per-slot accepted delta state, round-robin fence admission and explicit independent certification opt-in. Failed uploads/dispatch clear accepted state while retaining submission fence; next proposal forces rebuild. Explicit settled-device shutdown; metadata stays borrowed. Readback forwarding is diagnostic only.

## Verification and limitations
GitHub contents write succeeded. No checkout, compilation, tests or native Metal/Vulkan parity performed. Budget accounts for 12 acceleration buffers per slot, not selector output buffers, CPU state, backend allocation overhead or pipelines. Caller sets maxMaintenanceWork (default zero intentionally denies nonzero maintenance), scene/source epochs, independently certifies exact resident metadata and backend arithmetic, retains metadata through consumers, and handles ordinary STRATA fallback on refusal. No production activation. No automatic measured routing. No skill/catalog update or main merge. Source upload is complete even for reuse; optimize only after measured cost and parity. Explicit shutdown is required; no implicit destruction or wait.

## Next
Compile and exercise owner manager on real devices, add native fixtures for three flights, refusal, partial upload/dispatch failure, aggregate budget and shutdown. Establish backend numerical parity and actual owner certification; measure full legacy vs spatial path including CPU prep and upload, then connect Adaptive Performance Router with conservative fallback. Update skills, catalog and feature manifest before merge.
