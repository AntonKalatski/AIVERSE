# SPATIUM stage 22A — local cluster bounds

Branch: `feature/aiv341_spatium`, task #341. Base stage21 handoff: 5c2a37a8.

## Delivered
- `engine/render/StrataGpuScene.h/.cpp`: `GpuMetadataScene::localClusterBounds` checks exact staged asset, model revision and live pooled binding via `findCasterMetadata`, validates primitive ordinal and every cluster AABB, unions all nodes including nonresident descendants, preserves output on refusal. No shader ABI change or production activation.
- Implementation commit: 61363fd6d5b01af6ee473552dc87f777cb3ff508.

## Verification and limitations
GitHub contents updates succeeded. No checkout, compilation, tests or GPU acceptance performed. The API scans nodes per call and returns local-space bounds only; it is not an owner-certified world/frustum/lease receipt. Assumes the existing immutable asset lifetime contract. No dirty tracking or multi-flight storage yet. Skill catalog not updated in this increment.

## Next
Cache local unions during staging, add owner identity/revision receipts and tests; conservatively transform bounds and derive matching legacy clip frustum with numerical guard; validate actual GPU parity before production integration. Add dirty tracking and bounded multi-flight storage, then measured routing. Preserve fallback and reconcile main before merge.
