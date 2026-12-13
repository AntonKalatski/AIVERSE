# Stage 44.5f10e4z — Checked split raster encoding and per-pass accounting

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `ca6c0ca59f5d489d7a3603f6352bb76de8f82a26`.
Implementation: `3e9c04ed2e29188bcb9cdc34267d1de0eee63b41`.

- `engine/render/SunVsmResidentRasterPolicy.h`, `engine/render/Renderer3D.h`: bounded per-view encoded triangle and failure counters, separate buckets for near/far/spot/probe shadow, water/mirror/probe colour and main/material/surface receiver.
- `engine/render/Renderer3DModels.cpp`: direct-only split role validation at the final batch boundary, checked indexed RHI command (no coarse Metal mesh shader shortcut); no counters for failed conventional split command. Ordinary path unchanged.
- `tests/render/strata_portable.cpp`: pass classifier and accounting assertions.
- `tests/render/sun_vsm_renderer_casters_gpu.cpp`: add split main-only/near-shadow checks, auxiliary far/spot/water-reflection native fixture with model culling both on and off.
- Updated STRATA contract/skill and VSM manifest/roadmap.

Verification: GitHub diff reviewed, JSON parsed, branch updated without force. Compilation, CTest, Metal/Vulkan, actual auxiliary submissions, feature/catalog checks NOT RUN. Counters represent accepted RHI encoding, not completed GPU work. Probe/mirror buckets are classified but native probe/mirror execution and reflection RTT parity remain pending; no performance measurement. Main unchanged and not synchronized.

Next: keep a separate explicit diagnostic coarse directional receiver opt-in; use checked original cohort, same fence and current exact selected index range, never promote the coarse receipt to exact parity. Preserve conventional fallback and local surface exclusion; no automatic host route. Native validation remains a mandatory gate before host activation.
