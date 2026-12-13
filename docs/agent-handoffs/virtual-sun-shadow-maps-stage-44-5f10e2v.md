# Stage 44.5f10e2v — Forest ownership filtering

Base 3dbee01e89c83790f801e4f0e6a15c9bf2150513.
Opt-in immutable VegetationOwnershipCatalog for Forest. Filter canonical scatter before height callbacks in synchronous and worker paths (finite catalog uses worker preparePatch). Existing generation invalidation cancels stale workers and clears finite catalog; host refreshes finite domain before VSM. Reject out-of-owner recruits on publication or catalog replacement rather than silently hide them. Default null preserves legacy behavior. Added ownership predicate regression; dedicated Forest sync/async integration tests, Horizon wiring, domain completeness proof and GameClient activation pending. Native compilation, CTest, GPU and skill catalog not run. Main unchanged.
