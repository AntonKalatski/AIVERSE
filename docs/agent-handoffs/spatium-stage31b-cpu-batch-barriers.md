# SPATIUM Stage 31B — ordinary CPU batching around Metal probes

Task #341. Code commit ca69356f68fcf2ab2476d4070136a467ecda09ea; previous 2236a239.

Renderer3DModels.cpp / StrataMetalIcbRoster.h: main opaque per-pass reserved item mask; ordinary direct instancing stops at reserved originals and isolates a declined reserved item; CPU MDI first/compatibility predicates reject reserved items; mixed passes do not train CPU AUTO comparison. Remove earlier forced disable of instancing/multidraw/generic GPU flag; generic GPU preparation is still bypassed for the entire frame on any successful explicit probe preparation. Clear pipeline/material cache after native ICB success before ordinary draw. Auxiliary grouping unchanged. No default automatic routing.

Actual checks: source inspection of direct/MDI scans and GPU preparation ordering; GitHub writes succeeded. No complete checkout (DNS failure), Linux without xcrun. No native compile, CTest, GPU parity or cost evidence. Next verify reservation contract in isolated CPU fixture and add native mixed instancing acceptance. MDI mixed hardware proof still required. No main merge.
