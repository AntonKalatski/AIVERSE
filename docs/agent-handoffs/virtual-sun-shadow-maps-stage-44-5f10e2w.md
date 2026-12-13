# Stage 44.5f10e2w — Horizon ownership sampling

Base 5ebe6307d328bb45e7c80a91f96a405a941b9baf.
Opt-in immutable ownership catalog in HorizonSurfaceSources, filter each canopy sample before biome/height evaluation, retain ordinary exclusion mask. Bypass legacy disk archives and incremental bake reuse when catalog present; ownership changes force full source publication and suppress stale proxy until current generation (including terrain proxy, a temporary visual limitation). CPU tests for all-Forest/all-Horizon catalog, terrain sample count and atlas parity added. No automatic WorldScene wiring, proof of full caster coverage or production activation. Native compilation, CTest, GPU and skill catalog not run. Main unchanged.
