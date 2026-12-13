# Stage 44.5f10c6 — dry detail and topology candidate admission (partial)

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base 976883d8aea77f595d649f43b444fb504ccc5bda.

- Terrain VSM preflight can inspect the exact PreparedFrame overlay of at most 16 new fine LOD uploads without mutating live chunks. All-chunk colour-equivalent selection and conservative envelope include private candidate mesh bounds. Duplicate/stale/invalid candidates fail closed; upload generation and morph state must exactly match the actual post-commit draw.
- PreparedMap proof uses its private staged terrain and frame, with exact expected two-step live owner revision. Ordinary PreparedFrame requires one step. No ownership or GPU resource lifetime is transferred by preflight.
- GameView benchmark preflight reuses the actual matching surface-owner prewarm (or prepares the existing ordinary lease once), checks scene/map/camera/fence provenance and allows dry detail/topology only after that cohort commits. GameClient passes exact frame time. Deferred LENS capture and secondary cameras remain excluded, as do water and other providers.
- Compile-time candidate API regression added; NOT RUN.

Next: native build and GPU fixture, then LENS deferred owner commit integration (avoid exposing candidate shadow pages before transaction success), independent road/shore/ground/actor/FX admission and local terrain receiver. No general gameplay activation.

Evidence: GitHub source update only. Native build, CTest, Metal/Vulkan, visual parity, performance, skill catalog and merged-tree Mac gate NOT RUN. Main unchanged.
