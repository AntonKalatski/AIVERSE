# Stage 44.5f10e2c — signed morph and combined skinning bounds

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base ec66d9e9c8483376df970f140c8b1132550bd658.

- Extend the immutable native skin catalog with base indexed bounds and one delta AABB per actual morph channel. Bounded by 65536 entries and 16M source samples, no retained CPU mesh. Publish after successful morph texture allocation/offset assignment; do not certify a pre-existing texture or aliases. Bind proof to actual Model, geometry revision, buffers, morph texture and width.
- Signed finite current morph weights (including negative and >1) expand a conservative local interval before applying skin palette transforms. Morph-only and combined skin+morph actors reuse the existing native shader ABI. Shared animation bounds are verified under every actual node/instance transform. Refuse out-of-domain intermediates and stale resources.
- CPU tests for signed intervals, released CPU data and stale texture identity added, NOT RUN. VIVID's dedicated predeformed GPU streams are not newly admitted by this ordinary shader-morph route.
- Next: baked atlas bounds, dedicated GPU deformation/VIVID source certificates, native build and GPU parity, remaining source owners. No production activation.

Evidence: GitHub source update only. Native build, CTest, Metal/Vulkan, visual parity, performance, skill catalog and merged-tree Mac gate NOT RUN. Main unchanged.
