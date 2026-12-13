# Stage 44.5f10c2 — native terrain page raster primitives (partial)

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base 067bec6576fb05280b6001b092d67ae3e8c7a361.

- SunVsmCasterDraw: native Terrain layout with exact primary eye and morph thresholds, vertex count and geometry/source identity. Always dynamic; frame fence validated but excluded from depth identity. No mesh/Model layout reinterpretation, alpha, STRATA, animation, base offset or transformed terrain.
- Renderer3D explicit terrain source submission validates current camera and fence; pre-raster validates buffer ranges and lazily creates dedicated Metal/GLSL depth-only pipeline. Uses the actual native 36-byte vertex stream and next-height attribute, primary-eye CDLOD formula and the page matrix. Shared checked draw callback covers directional and local pages; pipeline failure refuses roster. Resource release follows renderer shutdown. Existing unqualified customOpaque/customShadow refusal remains in place.
- CPU roster regression covers terrain identity, fence stability, dynamic invalidation and invalid records. Tests added NOT RUN.

Next: native owner complete all-chunk selection/immutable generation and fence receipt, off-camera bounds/exclusions, explicit qualified custom opaque lane rather than bypassing arbitrary callbacks, custom terrain receiver permutation and native GPU pixel fixtures. No production host calls the new source entry yet. No activation or performance claim.

Evidence: source-only GitHub commit; native build, CTest, Metal/Vulkan, visual parity, skill generation/check and merged-tree Mac gate NOT RUN. Main unchanged.
