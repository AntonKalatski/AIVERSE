# SPATIUM stage 22F — bounded independent GPU slots

Task #341. Branch feature/aiv341_spatium. Previous handoff 0ebf3a37.

## Delivered
- `engine/render/StrataSpatialPrefilter.h` (c3ed5d13): append explicit storageSlot (default zero) to SpatialDiagnosticInput. Existing Stage21 implementation becomes StrataSpatialPrefilterSlot; wrapper retains three independent slots with separate builder/query/mask/maintenance pipelines, stamps and fences. Reject cross-device use, busy slots, duplicate mutable handles and cross-slot aliases including metadata-to-scratch in either direction. Shared read-only metadata allowed. Retain all borrowed handle identities even after completion until replaced or shutdown. Invalidate slot on binding change or prepare failure, reserve fence before potential partial encode. Global invalidation preserves leases.
- `engine/render/StrataGpuCulling.h` (36d927c8): canPrepareSpatialDiagnostic preflight before caller-owned buffer updates. Admission only, not a reservation or certification. Serialize preflight/upload/dispatch on RHI thread. Confirmed Gfx Device fence/health/frame accessors are const in source.

## Verification and limitations
GitHub contents writes succeeded. No checkout, compilation, tests or native Metal/Vulkan parity executed. Existing default slot zero behavior is intended to remain compatible, but unverified. Caller selects slot and supplies disjoint storage; no owned GPU allocator, automatic selection, aggregate memory budget or upload/lease receipt yet. Up to three sets of pipelines and resources may be retained. Cross-slot alias policy is conservative, retaining completed bindings until replaced or shutdown. Preflight cannot prevent external writes by a caller that violates the contract. No production activation, skill/catalog update or main merge.

## Next
Integrate checked owner uploads and per-slot delta state with explicit storage/scene epochs and GPU fence receipts, select only admitted slots, publish state only after encoding succeeds, invalidate on partial failure. Ensure prepared packet integrity; add aggregate memory budget, fixture coverage for cross-slot aliases/busy slots/failure quarantine, numerical tests and native GPU acceptance. Connect measured routing after parity and update skills/catalog.
