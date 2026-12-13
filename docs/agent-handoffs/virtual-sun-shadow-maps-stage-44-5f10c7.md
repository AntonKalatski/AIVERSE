# Stage 44.5f10c7 — primary deferred LENS terrain benchmark (partial)

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base a3109767d3c574f5dd5b1710681d9ab96a8c8d48.

- The existing dry geometry+terrain benchmark optionally admits primary LENS capture. Receipt records whether deferred capture is expected; static-only benchmark admission is unchanged. GameClient retains all other no-FX native spectator prerequisites.
- GameView defers the benchmark terrain opaque submission until the exact existing surface cohort has committed. No candidate handles are submitted to VSM, no extra simulation/update of the view, and no global custom opaque bypass. The ordinary geometry-only terrain draw also works on refusal when the deferred cohort succeeds.
- Exact receipt/owner/scene checks still apply before draw and after commit; a failed LENS submission discards queued renderer state, including failure before animation lease creation. Secondary cameras explicitly refuse primary VSM provenance and keep ordinary per-camera terrain LOD. General deferred game surface path remains unchanged.
- Compile-time host API regression added, NOT RUN.

Limitation: this does not add secondary-camera VSM or general gameplay admission. The existing surface cohort commits before benchmark terrain queueing; if later queue allocation fails, scene submission is discarded but already committed surface resources are not rolled back. Native GPU parity and failure injection remain required.

Next: native build/CTest and GPU fixture, then separate road/shore/ground/actor/FX sources, local terrain receiver and finite forest host. No default activation.

Evidence: GitHub source update only. Native build, CTest, Metal/Vulkan, visual parity, performance, skill catalog and merged-tree Mac gate NOT RUN. Main unchanged.
