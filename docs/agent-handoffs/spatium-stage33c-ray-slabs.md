# SPATIUM Stage 33C — shared ray/AABB contracts

Task #341. Base b1cfc020. Runtime GI direct slab and offline baker reciprocal slab now call explicit shared predicates. Preserve direct near-parallel epsilon, baker inverse floor and far expansion, near distance, DFS/SAH, alpha and triangle tests. No shader, packed node, triangle or owner lifetime change. Two policies intentionally differ.

Existing GI validator fixture adds frozen source predicates and 8392 generated/boundary cases with hit/refusal populations and signed near-distance parity. Source/manifest inspection only; no C++ compilation, CTest, shader, physical device or catalog runs. Next audit shared Morton shader key/ordinal helpers, then native GI/bake and broader SPATIUM acceptance. No main merge or performance claim.
