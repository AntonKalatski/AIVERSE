# SPATIUM Stage 24B — independent diagnostic parity probe

Task #341. Branch feature/aiv341_spatium. Previous handoff 3fafe0f6.

## Delivered
- `engine/render/StrataSpatialParity.h` (b051f814, 45e57940): bounded order-independent selected cluster comparison (seven semantic fields), reject incomplete/invalid/overflowed readback, duplicate records, reserved/nonzero malformed fields; report status, source/view, epochs/revision, frame/fence, instance count, route and examined/selected counts. Historical evidence only.
- `engine/render/StrataSpatialAdaptive.h` (79ebd03b, 056230c6, d20796c1, a3bda45d): explicit isolated same-frame legacy/spatial trial on identical staged source, roster and pass; asynchronous readbacks retain independent shared storage without scene or adapter callback capture. Single pending probe; normal dispatch refuses while pending. Poll checks completed fence, both readbacks and live source identity/revisions/epochs, compares both against captured CPU oracle and each other. Timeout 128 frames; refusal/expiration/mismatch resets timing and acceleration validity without releasing fences. Shutdown clears pending state only after fence admission. No production draw handles or mixed-frame timing samples returned.
- `GeometryScene.h/.cpp` (33338a23, 27de839f): scene-owned explicit begin/poll APIs reuse existing diagnostic staging flags and original instance collection; source disappearance invalidates pending evidence.
- `tests/render/strata_vulkan_kernel.cpp` (63b8a274, ed93b737, 08a88cb6): authored comparison regression cases (reordered, mismatched, invalid/overflowed/failed, duplicate, empty) and strict native probe with 16 original instances, 8 expected selected ranges on each path, fewer examined nodes for the spatial route, and stale source epoch refusal. Existing eight owned-route readbacks remain separate from the two probe readbacks. No measured latency claim.
- Feature manifest/policy, STRATA docs and skill updated (7004d5bf, 5ca0faa3, 834af644, 10060e19).

## Actual verification
GitHub contents operations succeeded. Feature JSON parsed in connector script. No checkout, compilation, CTest, native shader/GPU readback execution, real performance measurement or catalog generate/check/list performed in this increment. Existing native fixture assertions specify expected behavior, not observed PASS results.

## Limitations and next
Probe report is historical and does not authorize future transforms/views, other maintenance routes or production draw submission; independent parity gate remains required by regular adaptive dispatch. No automatic probe scheduling; host explicitly begins and polls. The CPU oracle runs synchronously at poll and is diagnostic only. Need native Metal/Vulkan build and parity including mixed transforms, boundary cases, fail-open mask and partial failures. Next establish exact owner-bound certification policy and production-safe integration with existing exclusive indirect/fallback contracts, only after native evidence. Reconcile main and verify catalog/layer/feature checks. No merge to main.
