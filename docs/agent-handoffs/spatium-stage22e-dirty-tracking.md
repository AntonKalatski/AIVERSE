# SPATIUM stage 22E — exact dirty tracking and stable domain

Task #341. Branch feature/aiv341_spatium. Previous handoff dcf5302f.

## Delivered
- `engine/spatial/MortonSnapshotDelta.h` (6f96d7d6): pure per-storage delta proposal, stable ordinal identity, exact bounds comparison, monotonic topology/geometry revisions with overflow refusal, source/scene/storage epoch separation, padded domain retained until escape. Preserves output on failure. No implicit state publication.
- `engine/render/StrataSpatialSnapshot.h` (2170f0c9): adapter from prepared packet to delta proposal.
- `tests/libraries/spatium_morton_delta.cpp` (56190ecc): standalone fixture for rebuild/reuse/dirty/full, domain escape, reorder, epochs and duplicate rejection.

## Verification and limitations
GitHub contents writes succeeded. No checkout, compilation, test execution, CMake registration or catalog checks performed. Proposal assumes immutable accepted state and externally managed source/scene/storage epochs. After invalidation caller must invalidate prefilter as well or advance storage epoch; never reuse old accepted state after partial failure. Domain padding and 1/8 dirty threshold are heuristics, not measured GPU cost. Prepared packet still mutable and is not a GPU upload/lease certificate. No production dispatch wiring or main merge.

## Next
Build a bounded per-device multi-flight slot policy with explicit submission/complete fence and failure quarantine; ensure exact cross-slot alias rejection and accepted state only on successful encode. Integrate checked uploads and immutable/validated packets, register tests, native GPU parity and measured routing, then update skills/catalog.
