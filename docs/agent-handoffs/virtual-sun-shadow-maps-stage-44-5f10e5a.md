# Stage 44.5f10e5a — Separate diagnostic coarse directional receiver

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `82e5fa4e0d54c5203db6f65dc8f4fda24a1cde94`.
Implementation: `5de8c241efd57ca55702f253cec464de04946c8d`.

- `engine/render/SunVsmResidentRasterPolicy.h`, `engine/render/Renderer3D.h/.cpp` (model implementation in `Renderer3DModels.cpp`): explicit per-submission `SunVsmCoarseReceiverMode::DiagnosticDirectional` with Conventional default. Renderer marks only the checked camera alias with a separate coarse receipt pointer. Full original caster/ordinary shadow/auxiliary raster unchanged. Local/combined VSM remains unavailable to aliases. Actual coarse virtual and conventional draw counters are distinct from exact resident stats.
- `engine/render/StrataPortableRender.h/.cpp`: recheck the selected immutable alias identity, view, projection, viewport, clip convention, live original revision and current fence before approximate directional shader admission; initial submission separately checks source identity and instance transform. Requires checked original cohort match, rigid exact selected index range and no caster flag. The existing directional shader and conventional checked fallback remain shared; no new shader ABI or GPU pool.
- `tests/render/strata_portable.cpp`: wrong alias/view/viewport/clip convention and completed-fence refusal checks. `tests/render/sun_vsm_renderer_casters_gpu.cpp`: default conventional, explicit directional, refused cohort fallback, distinct encoded counters and planar RGBA8 comparison against exact primary, zero atlas writes. Planar pixels are not proof for arbitrary coarse surfaces.
- Updated STRATA contract/skill and VSM manifest/roadmap.

Verification: GitHub diff inspected, JSON parsed, non-force expected-ref update. Full compilation, CTest, Metal/Vulkan, actual depth/pixel/atlas reads, catalog and feature checker NOT RUN. No GameClient/GeometryScene automatic coarse route; no measured performance. Main unchanged and not synchronized.

Next: finish auxiliary native fixture robustness and reflection readback; execute native recorder and caster tests on the configured supported builds, repair actual failures before considering a host opt-in. Preserve exact/approximate counters and never use a coarse receipt as exact coverage.
