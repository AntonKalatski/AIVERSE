# Stage 44.5f10c4 — committed terrain custom opaque and sun receiver (partial)

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base d61460bf1efd4340670d936b3f366ecb1f5cee21.

- Native TerrainRenderer consumes its all-chunk receipt only on an already committed prepared primary draw, unculled source domain, no vision/trace/baked/GI/RT conflicts. Private friend-only Renderer3D lane admits precisely one native terrain callback after successful terrain caster collection. All unrelated/duplicate custom opaque and arbitrary shadow callbacks still refuse VSM. Ordinary colour draw remains queued on refusal.
- Shared VSM sampling injection for terrain GLSL/MSL, combined and split directional atlas, exact extended U1, existing near-map fallback, existing traced terrain/cloud/material composition intact. Dedicated variants use the exact ordinary detail/tier, lazily prepared outside colour encoder and retired with terrain owner. Current-fence binding and checked draw route with ordinary fallback and encoded terrain counters.
- Shader source regression added for both modes, preserved conventional fallback, and transactional injection refusal. NOT RUN.

Scope: only committed prepared primary path; existing GameView staged map/frame candidate transaction and host activation remain pending. Local VSM terrain colour not implemented; ordinary local map remains. No default activation. Next connect receipt to staged owner transaction and GameClient host, test actual native depth and colour pixels, source refusal and parity. Audit fallback lifetime and GPU pipelines before broadening.

Evidence: source-only; native build, CTest, Metal/Vulkan, visual parity, performance, skill catalog generation/check and merged-tree Mac gate NOT RUN. Main unchanged.
