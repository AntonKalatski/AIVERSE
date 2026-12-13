# Stage 44.5f10d2 — dry terrain benchmark surface admission (partial)

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base 169b8315ac984b448c9d2bf56ae1632763edbf44.

- AIVERSE_GEOMETRY_SURFACES=1 additionally enables the existing road and shore ordinary ModelDraw paths in the explicit geometry+terrain benchmark. Preflight uses the exact road/shore candidates in the matching owner lease, then submits after commit (including deferred primary LENS). Active owner membership is checked before and after draw. No change to ordinary gameplay or default benchmark.
- RoadView records exact decal/verge/wet-film/puddle buffer identity, quad range and texture identity, validates current GPU resources, then registers its existing noncasting colour-only overlay through a private friend-only Renderer3D lane. Unknown custom callbacks still block directional colour admission. The known overlay keeps conventional lighting; no VSM sampling for sprites and no shadow depth emission. Ghost, weather-only pending replacement and unsupported materials still refuse.
- Shore foam remains refused, as does wet terrain/water. Only qualified opaque bank geometry admitted. No general shore/water activation.
- CPU receipt overlay identity regression added, NOT RUN.

Next: validate native build and GPU fixture; complete weather-only candidate receipts, foam and water source policy, independent GroundFX/actor/FX sources, local terrain receiver and finite forest. No default activation.

Evidence: source-only; native build, CTest, Metal/Vulkan, visual parity, performance, skill catalog and merged-tree Mac gate NOT RUN. Main unchanged.
