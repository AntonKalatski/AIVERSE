# Stage 44.5f10e4n — Revision-current rigid transform reuse

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `462ce25aaf560eff514b5b52970ca5ff6943f4e7`.
Implementation: `eda4f39a2133e1ac11a1d9c3a6faa2784ab1ac88`.

## Changes
- `engine/render/GeometryScene.h`, `engine/render/GeometryScene.cpp`: record geometry and material revision at owner cache preparation. In checked secondary replay, capture the complete original caster first; then pass the already prepared rigid CPU transform cache to the original colour draw only if owner caching is enabled and both nonzero revisions match. Renderer3D retains its existing compatibility, live material, displacement and per-camera culling checks. No new GPU allocation, portable alias or streaming change. Public signatures and save format unchanged.
- `tests/render/sun_vsm_renderer_casters_gpu.cpp`: native fixture checks cache pointers and actual cachedModels counter for ordinary and in-memory STRATA with caching enabled and disk archive control with cache disabled, retaining exact cohort and zero extra page writes assertions. Stale revision negative case still needs a dedicated fixture.
- `apps/client/GameClient.cpp`: existing opt-in LENS log reports cached_models, including other models in the same camera. This is not a measured timing or exclusive STRATA count.
- `docs/devlog/systems.json`, `docs/features/virtual-sun-shadow-maps.json`: update in-progress roadmap and evidence notes.

## Evidence and limits
Inspected source and exact replacement anchors, parsed both JSON documents, reviewed GitHub diff and verified branch update. Initial tree creation returned 422 due to invalid base tree identifier; retried with exact tree SHA fetched from the commit and succeeded. C++ compilation, CTest, Metal/Vulkan, actual GameClient runtime, captures, performance, catalog and feature checker NOT RUN. No measured speedup or triangle reduction claimed. Main not modified or synchronized. Production guard unchanged.

## Next
Run focused CPU and native Metal fixtures from the previous handoff, including actual GameClient build. Add stale geometry/material revision tests. Compare checked versus conventional model triangles, CPU submission time, GPU frame time and pixels. A separately owned immutable per-secondary STRATA frontier with actual resource lifetime proof is still required for reduced triangle counts; do not mutate the primary compact alias or remove production guards without measured acceptance.
