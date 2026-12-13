# Stage 44.5f10e2z — automatic potential Horizon coverage bounds

Base e2961fb092bc3b1b2240e66bc753c1967a931358.
Derive candidate coverage from immutable ownership groups, authored terrain vertex extrema and bounded procedural noise fallback. Pad each group by full maximum card tile width, canopy height, wind and rounding slack. WorldScene requires coherent ownership, fully resident authored landscape and no mutable soil. Candidate deliberately leaves completeness/disjoint attestation unset: current camera bake membership and omitted groups are not yet certified. No GameClient activation. CPU tests for bounds and invalid interval added. Native compilation, CTest, GPU and skill catalog not run. Main unchanged.
