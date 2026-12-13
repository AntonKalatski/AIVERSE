# Stage 44.5f10e2f — strict stream pose provenance

2026-12-07. Base 1ca8b0d35fb1a310ec639cf25d2c93d35aa34df6.

Owner-issued VIVID stream certificates now bind the geometry revision and an immutable exact copy of the skin pose used for bounds. Both actor admission and renderer raster/receiver validation share the provenance check. Legacy certificates without frame/fence retain compatibility. Strict attach refuses already populated certificates instead of reusing them. Allocation failure preserves ordinary attachment without VSM certification. Native fixture adds changed-pose and stale-certificate refusal checks. Pose copy and comparison costs remain unmeasured; no production activation. Studio admission, baked+morph, FX/NEREID and terrain/forest owners remain pending.

Source inspection only; native build, CTest, GPU parity, performance and skill catalog NOT RUN. Main unchanged.
