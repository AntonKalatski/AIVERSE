# SPATIUM Stage 33B — SpectraFX normalized cell addressing

Task #341. Base 40e496bb. Migrate SpectraFX functional packed-cell insertion to shared FloatCellRange.h; preserve double normalized arithmetic, cell-unit padding, clamp, XYZ traversal, 64-bit masks, 66 float4 rows and shader/point query ABI. Invalid input clears owner output; helper itself is transactional. DDGI signed range behavior unchanged.

Changed shared header, SpectraFX builder, existing functional spatial test header, migration ledger, feature manifest and both skills. Frozen former builder compares exact masks, domain and all packed rows over existing generated fire/sparse programs and invalid cases. Added direct boundary/refusal checks.

Evidence: source inspection and manifest JSON parse only; no C++ build, CTest, shader/GPU run or catalog generation/check/list performed in this connector-only session. No performance claim, production enablement or main merge. Next run functional volume and SPATIUM DDGI tests, native GPU parity, audit GI ray/Morton structures without changing owner semantics; then physical Metal gates.
