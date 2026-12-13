# Stage 44.5f10e2e — strict VIVID compute-stream owner integration

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base e23d528600351fd4fb35ac07e0f740600c419ba6.

- Existing Stage 44.5e3 already implemented sparse CSR stream content revisions, conservative pre-skin and current palette bounds and native depth/colour parity fixture. This stage reuses them; no second compute or skeleton pipeline.
- ModelDraw adds optional current-frame/fence provenance independent of cached content identity. VIVID publishes it only after successful current compute submission. Renderer checks any explicitly supplied frame/fence; older manually certified streams retain their existing contract.
- Generic actor proof admits only current owner-certified dedicated compute streams, actual indexed ranges, supported opaque material/geometry, exact current palette and world bounds. Unskinned primitives use the existing local-offset envelope; skinned ones use the owner's final model-space envelope. No second application of legacy morphs. GameView's final packet validator preserves the stream owner's generation rather than overwriting it.
- GpuActorStream::attachSunVsm exposes a transactional strict host API that returns exact conservative world bounds or leaves the draw unchanged. Existing ordinary attach remains compatible. Real VIVID combined native fixture now calls this API and checks the actor roster; retirement regression checks fresh frame provenance with stable content revision. Tests NOT RUN.
- Not a new GameClient producer or Studio human scene request. Current GameView does not manufacture a VIVID stream; specialized VIVID hosts can use this API. Opaque-only actor envelope; hair/alpha graphs, other host producers and whole-scene admission still require independent coverage.
- Next: actual native build and GPU parity, Studio/host source admission, baked+morph, remaining FX/NEREID/local terrain/forest owners. No production activation.

Evidence: GitHub source update only. Native build, CTest, Metal/Vulkan, visual parity, performance, skill catalog and merged-tree Mac gate NOT RUN. Main unchanged.
