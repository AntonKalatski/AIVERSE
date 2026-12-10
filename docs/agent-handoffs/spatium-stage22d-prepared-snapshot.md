# SPATIUM stage 22D — owner-backed prepared snapshot

Task #341. Branch feature/aiv341_spatium. Previous handoff 4ff5f18d.

## Delivered
- `engine/render/StrataSpatialSnapshot.h` (fcce6bfa3dbd861783a8c87581a0a3ed4bbb0ebd): CPU packet with owner/model/asset identity, source revision, exact instance order and transforms, frame and view projection, world AABBs, union domain, widened legacy frustum. Refuses unsupported selector modes, duplicate/zero tokens and invalid bounds/transforms. Preserves disabled ordinals and output on preparation refusal. `matchesSpatialSnapshot` rechecks owner identity, live metadata, revision, frame, instance values and VP before upload.

## Verification and limitations
GitHub contents write succeeded. No checkout, compilation, tests or native parity run. Packet is mutable and not an upload/lease certificate, does not extend borrowed owner lifetimes, and must not set certified by itself. Matching checks source inputs, not integrity of derived mutable bounds/query. Domain is tight per snapshot, which will trigger rebuild on domain changes unless a stable owner domain is introduced. No GPU dispatch wiring, dirty tracking, multi-flight storage, adaptive router or skill catalog update. Main untouched.

## Next
Implement stable domain and exact ordinal dirty tracking with per-storage accepted revision; make prepared packet immutable or revalidate derived values at consumption; bind checked uploads and fences to packet, retain fallback. Add numerical tests and native GPU parity before production activation. Update skills and catalog.
