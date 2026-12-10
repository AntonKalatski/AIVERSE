# SPATIUM Stage 25B — verified Vulkan indirect diagnostic receipt

Task #341. Branch feature/aiv341_spatium. Previous handoff d30365ad.

## Delivered
- `StrataGpuCulling.h/.cpp` (f2d7bb32, 20d682db): explicit single-instance Vulkan verified spatial indirect diagnostic entry with original fallback configured by caller. Successful verified single-instance encodes retain private slot capacity/route receipt. `requestVerifiedSpatialIndirectReadback` validates exact current frame/device/fence/slot/range/counter identity, capacity and route and delivers bounded bytes with exactly-once callback guard. No indirect buffer exposed in submission. Filtered path cannot publish ordinary bounded-raster receipt. Existing production validator still rejects spatial diagnostic receipts.
- `StrataSpatialIndirectProbe.h` (7a4947d5): wrapper reuses existing rigid pooled primitive contract and staged metadata binding, obtains guarded view and calls explicit diagnostic entry. `validateSpatialIndirectBytes` checks actual selected range/command correspondence, successful unused zero slots, and original fallback on invalid/overflowed counters with disabled tail. This is diagnostic validation, not a new draw owner or production authority.
- `tests/render/strata_vulkan_kernel.cpp` (9ef9e78c, bcf45d35): native false/true-negative probe now uses strict pooled preflight, private command-byte readback and comparison; forged capacity receipt refusal. Synthetic validator fixtures cover valid command, wrong base vertex, enabled tail, fallback, incorrect fallback offset and failed readback. CMake target links existing rendering contract (327572c8).
- Feature manifest, feature policy, STRATA documentation/skill updated (55c34894, ac2b2cc7, 87cfbbf8, 75acd899).

## Actual verification
GitHub contents operations succeeded. Inspected existing selection shader, receipt and indirect contract APIs and CMake linkage. No checkout, compilation, CTest, GLSL/SPIR-V compilation, native Vulkan readback or measured timing performed this increment. All new fixture assertions are expected outcomes, not observed passes. Catalog generate/check/list not run.

## Remaining limits / next
Native overflow/invalid-selection injection through the new guarded spatial entry remains pending; synthetic fallback byte checks do not prove GPU fallback execution. Add hierarchical and overflow fixture and Metal guarded negative variant. Production stays closed; current receipt is explicitly diagnostic only, and the original source/fallback contract does not certify raster/image parity. Need native build and strict Vulkan acceptance, actual image parity and measured cost, then production integration using existing exclusive owner and fallback. No merge to main.
