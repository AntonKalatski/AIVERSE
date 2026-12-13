# Stage 44.5f10c1 — native terrain source contract (partial)
 
2026-12-07. Branch feature/virtual-sun-shadow-maps. Base 2c71fad301cdf1856eab0cb97ae196e9a2dec7bf.

- SunShadowTerrainSource.h: exact native TV stride and morph offset, checked triangle index range, finite conservative bounds over both height endpoints (including skirts/apron), primary colour-camera morph reference. No new GPU allocations or depth format.
- TerrainRenderer::upload attaches the proof to the exact uploaded Lod; existing staged swap, publication, eviction and retirement move/clear it with the handles. Invalid finite-world proof does not reject normal rendering. Resident bounds query refuses missing apron, empty/invalid chunk, partial handles or stale device; it is deliberately NOT a complete host envelope certificate (unbuilt optional LODs and off-camera coverage still need independent proof).
- Actual queued terrain colour items retain their exact eye and morph thresholds, including the existing selected-LOD fallback behavior; ordinary uniforms/shaders unchanged.
- camera_sprite_vfx_prepared_api now also checks the native terrain proof API, endpoint bounds, bad index/nonfinite/out-of-domain data and clamped reference morph.

Next (44.5f10c2): shared terrain caster record and exact primary-eye CDLOD GPU page raster for Metal/Vulkan, exact identity/invalidation for changed eye/thresholds/LOD and shared local-page raster; all-chunk selection including off-camera casters, owner/fence receipt with exclusion bounds when coverage is unavailable. Then custom terrain material receiver and actual admission, followed by road/shore/actor/FX and finite forest. Keep fallback closed until complete.

Evidence: source changes prepared via GitHub contents and exact anchor checks. Native compilation, CTest, Metal/Vulkan, runtime rendering, visual parity, performance, skill catalog generation/check and merged-tree Mac gate NOT RUN. No default VSM activation, no main merge.
