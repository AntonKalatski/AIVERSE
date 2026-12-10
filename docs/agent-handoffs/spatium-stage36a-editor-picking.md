# SPATIUM Stage 36A — Visual and editor ray picking

Task #341. Base c2f0075d; grouped 36A/36B increment.

Model primitive broad phase now uses shared direct ray/AABB predicate at its existing epsilon. Studio rotated-proxy and editor AABB picking share validated interval calculation with explicit divide versus multiply-inverse modes; the original local transform, inside exit versus near-zero selection, strict tie order and no geometry fallback are preserved. Triangle, alpha, terrain and rendered-ID owners unchanged.

`tests/libraries/spatium_grid.cpp` adds frozen slab comparisons (including near/far and refusal outputs), strict polygon boundary samples and pixel traversal order. Updated manifest, skills and ledger. Source inspection/JSON validation only; C++ compilation, CTest, native editor/Studio/MARKUP, GPU, performance and catalog generation/check/list not run. No main merge. Next reconcile latest main and run full native acceptance; inventory remaining specialized owner exclusions before claiming migration complete.
