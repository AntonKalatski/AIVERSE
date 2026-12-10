# SPATIUM Stage 36B — Spatial region selection

Task #341. Base c2f0075d; grouped 36A/36B increment.

MARKUP polygon containment uses shared even-odd predicate with unchanged scalar promotion and strict crossings. Pixel-region inspection uses shared x-fastest inclusive iterator only on nonempty clamped half-open pixel bounds; work budget, sample centers, owner-token validity, ordering, depth and report behavior stay in MARKUP. Not a new GPU picking route.

`tests/libraries/spatium_grid.cpp` adds frozen slab comparisons (including near/far and refusal outputs), strict polygon boundary samples and pixel traversal order. Updated manifest, skills and ledger. Source inspection/JSON validation only; C++ compilation, CTest, native editor/Studio/MARKUP, GPU, performance and catalog generation/check/list not run. No main merge. Next reconcile latest main and run full native acceptance; inventory remaining specialized owner exclusions before claiming migration complete.
