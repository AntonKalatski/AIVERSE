# SPATIUM Stage 25C — Metal negative guard and Vulkan overflow fixture

Task #341. Branch feature/aiv341_spatium. Previous handoff 80fd042a.

## Delivered
- `engine/render/StrataGpuCulling.cpp` (e0ce9722): separate Metal verified-negative shader, using the native legacy projected-error/refinement condition and homogeneous clip predicate over a bounded list of resident, finite and ordered roots. Uncertain/refining/visible/invalid cases fall through to ordinary traversal. Negative-mask verification now admitted on Metal and Vulkan; the Vulkan-only private indirect probe remains separate. Existing shader default and production submission are unchanged.
- `tests/render/strata_metal_parity.cpp` (f02e063f): three new negative-mask probes with explicit test-only false-negative bounds: visible fine geometry recovers two leaves; outside refining geometry still visits the hierarchy; outside coarse geometry may skip the terminal root. Each compares selected ranges against the CPU oracle and checks GPU mask readback. Expected aggregate readbacks increased from 23 to 29.
- `tests/render/strata_vulkan_kernel.cpp` (56e9425c): native guarded indirect overflow fixture using one rigid pooled source, three visible leaves and two command slots. Requires a negative mask, actual overflow with three produced ranges and four visited nodes, original nine-index primitive fallback, and disabled tail commands via private byte validation. This is native test code, not an observed successful run.
- Clarified API comments for both backends (8d457af9, 7c6c69cf). Feature manifest, STRATA docs and skill updated (35d7f855, 75a92b4b, f31539d1).

## Actual verification
GitHub contents operations succeeded; inspected native shader and staging/preflight contracts. No checkout, compilation, CTest, Metal/Vulkan shader execution, GPU timing or catalog generation/check was performed in this increment. Expected fixture outcomes are not observed PASS results.

## Limitations and next
Verified negative guard deliberately falls through for refining roots, so it may not accelerate fine-LOD scenes. Root verification cost is not included in legacy examined-node counter. No production indirect authorization or dynamic-object production integration yet. Native acceptance, actual image parity and measured cost remain mandatory before enabling production. Next run the strict native fixtures and fix failures; then implement owner-bound guarded dynamic routing and benchmark against ordinary STRATA. No merge to main.
