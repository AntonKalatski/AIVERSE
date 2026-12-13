# Stage 44.5f10e2n — finite Horizon coverage planner

2026-12-07. Base 288e609d0bc51757c4c0313df0238821e06e5cba.

Add bounded host-authored coverage groups with signed 64-bit centimetre bounds, exact subtract-before-float rebase and outward rounding. Require explicit completeness/disjoint near-forest ownership, exact source revision, sorted unique group IDs, and represented membership; generate omitted bounds transactionally. Refuse out-of-range rather than clip the existing finite VSM projection. Expose Horizon source revision. Host still must prove actual resident representation against groups and submit exclusions; no automatic renderer activation, region catalog generation or large-world VSM projection expansion. CPU test covers large origin, omitted bounds, stale revision, foreign ID and out-of-range refusal. Native build, CTest, GPU parity, performance and skill catalog NOT RUN. Main unchanged.
