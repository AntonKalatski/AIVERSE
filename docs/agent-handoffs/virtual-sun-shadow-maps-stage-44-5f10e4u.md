# Stage 44.5f10e4u — Scene-owned exact resident packet replay

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `078ea70e479def19151717e9214b233e91de879e`.
Implementation: `eb889d25e716211e59d63e6d9fea23a8fff3d444`.

- `engine/render/GeometryScene.h/.cpp`: add an explicit native checked resident replay API with a scene-owned bounded packet pool and tracked renderer identity/tickets. Preflight complete owner and policy; attempt exact resident alias per instance only, otherwise capture and submit full original once. Pool exhaustion and missing/streaming/compacted/unqualified sources preserve the original route. Register ownership before renderer submission. Explicit finish after all CPU/post/replay consumers invalidates renderer cache pointers and detaches tickets; collect only at completed GPU fences. Reject source reload/retirement while tickets remain attached or fences are not complete. Existing original-only replay unchanged. The broad existing detach method revokes VSM publication; do NOT call it between cameras or automatically each GameClient frame. Narrow CPU detachment preserving the atlas is still required.
- `engine/render/StrataPortableRender.h/.cpp`: expose retained Model identity for detachment only, not for rendering or reacquiring expired tickets.
- `tests/render/sun_vsm_renderer_casters_gpu.cpp`: extend mixed resident fixture with explicit exact packet submission, actual receiver draw counter, matched cohort, no page writes and explicit completion/drain. Run after existing camera-motion unchanged-roster check because final detachment revokes publication.
- `docs/agents/strata.md`, `skills/visuals/aiverse-strata/SKILL.md`, `docs/devlog/systems.json`, `docs/features/virtual-sun-shadow-maps.json`: update contracts and evidence.

Verification: fetched base source, checked exact replacement anchors, parsed both JSON documents, reviewed commit diff and pushed without force. Compilation, CTest, Metal/Vulkan runtime, performance and catalog/feature checker NOT RUN. The explicit test route is not activated by GameClient/LENS. No triangle reduction yet; exact finest receipt only. Main unchanged and not synchronized.

Next: introduce narrow end-of-view CPU/cache detachment that preserves primary page publication and is invoked after post resolution, integrate explicit opt-in into GameClient/LENS, and validate both cameras plus source reload. Build focused strata_portable and native VSM acceptance targets first. Coarse and streaming receiver policies remain gated.
