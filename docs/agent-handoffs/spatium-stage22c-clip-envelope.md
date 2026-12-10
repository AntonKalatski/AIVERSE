# SPATIUM stage 22C — guarded legacy clip envelope

Task #341. Branch feature/aiv341_spatium. Previous handoff 3c5d0d13.

## Delivered
- `engine/spatial/LegacyClipEnvelope.h` (f8c70043): diagnostic six inward planes for legacy symmetric clip depth, pass-wide magnitude-based padding for two matrix products and float plane coefficient conversion. Rejects invalid affine transforms, degenerate planes and excessive magnitude. Output unchanged on refusal.
- `engine/render/StrataGpuScene.h/.cpp` (a40b58c1, 49f624be): worldClusterBounds uses the staged owner cache and checked affine transform; still returns a geometric envelope, not a dispatch or lease certificate.

## Verification and limitations
GitHub contents writes succeeded. No checkout, compilation, CPU numerical tests, Metal/Vulkan shader parity or skill catalog validation executed. Numerical guard assumes ordinary IEEE float products/additions; no native backend proof, no production activation. Guard can over-expand for cancellation or large scales. Query planes are not normalized and degenerate cases refuse. The legacy envelope helper is not yet wired to dispatch. No dirty tracking, bounded multi-flight, or adaptive timing policy. Main untouched.

## Next
Add numerical property tests comparing exact/staged envelope with legacy clip evaluation, including boundary, cancellation, denormals, large/singular transforms and invalid inputs. Bind the query to exact owner metadata, instance ordering and frame/lease receipts; validate actual GPU parity before activating. Then implement dirty tracking and bounded multi-flight storage. Update skills and catalog.
