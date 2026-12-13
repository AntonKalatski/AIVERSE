# Stage 44.5f10d4b — GroundFX native benchmark and bounded full-domain preparation

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base 09a815d60f568e2ab64c9c3bd55875432e284e89.

- Explicit AIVERSE_GEOMETRY_GROUNDFX=1 extends geometry+terrain benchmark only. GameView preflights the exact GroundFX candidate from the existing owner lease, checks membership and submits committed rock/companion/overlay geometry after ordinary or deferred primary LENS publication.
- In this unrestricted benchmark GroundFX rescans actual cell memory each frame and uses the remaining existing 16-chunk/128 MiB preparation budget for dirty off-camera rock geometry (visible geometry first). Occupied or stale off-camera chunks not yet prepared refuse VSM. No forced synchronous full-map upload; no new gameplay logic.
- GroundFX owner independently verifies dig and reinforced wall memory, exact colour-only mesh packet order and bounds, and actual overlay textures/uniforms. Private renderer lane admits one known depth-write-disabled GroundFX overlay, separate from the road overlay; unknown callbacks still block VSM colour. Existing conventional overlay lighting retained.
- Source-only regression extension. Native build, CTest, Metal/Vulkan, visual parity, performance, skill catalog and merged-tree Mac gate NOT RUN. Main unchanged.

Next: actual native acceptance, independent actor and FX source proofs, finite forest and NEREID/local terrain receiver. No general gameplay activation or secondary-camera VSM.
