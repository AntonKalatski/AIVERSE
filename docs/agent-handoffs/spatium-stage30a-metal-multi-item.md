# SPATIUM Stage 30A — bounded per-item Metal PBR requests

Task #341. Code commit 79f430b5be32710bb9f3c504c80ae9f9b12cdb25; previous 6fa21bad.

Renderer3D.h/.cpp/Models.cpp: explicit diagnostic request vector capped at 16, exact unique original model/world match and fixed roster size, distinct probe/item/token. Existing strict eligibility remains, with native receiver MRT excluded. Multiple original items require instancing, multidraw and generic GPU-authored draw switches off, so later requests cannot be swallowed by a CPU batch. Each accepted request prepares and executes independently; ordinary item remains on recoverable refusal. Requests clear at prior lifetime boundaries. Existing queue signature preserved. Feature manifest and migration ledger updated.

Actual checks: fetched exact branch source; inspected ordinary grouping and Metal native per-frame token pool; git ls-remote exit 128 (DNS failure), Linux, no xcrun. No native compile, CTest, Metal GPU/raster/cost or catalog check. Next add native multi-object A/B and mixed fallback tests before extending owner integration. No production enablement or main merge.
