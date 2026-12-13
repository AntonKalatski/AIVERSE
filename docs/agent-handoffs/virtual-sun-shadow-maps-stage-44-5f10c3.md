# Stage 44.5f10c3 — prepared terrain all-chunk source receipt (partial)

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base fdb8de0745201b0296aaa2d19954d0956a9abfb6.

- Shared native terrain CDLOD selection and prepared resident fallback used by visible preparation, colour draw and all-chunk VSM collection. Thresholds remain those of the original desired level even when resident fallback chooses another level. No off-camera allocation, additional simulation or colour draw.
- A nonrecycled upload generation moves with exact immutable LOD handles and morph bounds, independent of temporary candidate and handle reuse.
- TerrainRenderer explicit preflight and one-shot submission API for an already committed prepared frame. Checks device, fence, owner revision, complete rectangular chunk grid, each chosen resident mesh, apron, and finite morph state. Preflight appends all resident bounds; submit reconstructs and compares exact per-chunk records before adding to shared roster. Missing fine detail levels use the same prepared fallback as colour; unknown or malformed coverage fails closed. No inferred completeness for other sources.
- CPU LOD selection, fallback and generation regression added to sun_vsm_caster_roster; NOT RUN.

Next: connect the receipt to the actual primary owner transaction (including staged candidates, draw-time colour identity and late mutation refusal), introduce renderer-owned qualified custom opaque lane without weakening arbitrary custom callback refusal, implement native terrain material receiver, add native fixtures. No production host invocation yet; customOpaque remains refused. No default activation.

Evidence: source-only; native build, CTest, Metal/Vulkan, visual parity, performance, skill catalog generation/check, merged-tree Mac gate NOT RUN. Main unchanged.
