# Stage 44.4b — Luma direct ownership and directional VSM coexistence

2026-12-07. Branch feature/virtual-sun-shadow-maps. Base bca46b11a282a358d2f17dc53f90e88a7bccca8b; implementation 3a8559d3b240ef83b73521bcd73ba23469372f8a.

Renderer3D.h/.cpp: explicit PostProcess ownership queries for legacy local virtual direct and material-only auxiliary compatibility with sun VSM. Active Luma direct owner refuses legacy ground/surface VSM, not ordinary fallback. Luma sidecar refuses legacy dynamic lights even if added after the initial request. Exact repeated finite caster bounds accepted only while collecting before any draws; no mutation, epoch/alpha/job matching remains enforced. Directional colour can coexist with a separately certified material-only auxiliary owner, with existing MRT/temporal/opaque-indirect/advanced-path exclusions.

LumaWeavePostProcess.h: active direct owner refuses legacy VSM; checked receiver/AO/advanced paths do not certify directional colour. Off or legacy-conflicting frames revoke local sidecar and do not forward Luma lights into RT reflections. No VSM sampling introduced into indirect transport or offscreen rays; existing Luma direct hybrid compute retains ray fallback.

LumaHost.h: ownership conflict diagnostic, optional explicitly shared page-job cap. apps/renderbench/Bench.h: narrow previously certified immutable single-model Luma domain can now also request directional VSM first; both share the minimum of authored job caps and opaque alpha epoch zero. Existing wider geometry/streaming/animated/region restrictions are not lifted. No new automatic Studio activation.

tests/render/sun_vsm_renderer_casters_gpu.cpp: extended joint caster fixture for exact repeat bounds, changed bounds/epoch refusal, mutually exclusive legacy local receiver, shared quota and sidecar provenance. This exercises joint source routing with PRISMA, not Luma composite pixel parity. Updated feature manifest and plan; roadmap remains in-progress.

Evidence: source inspection and exact replacement anchor checks, branch-head lease verified, implementation committed. No local checkout, main sync, C++ compile, shader compile, CTest, Metal/Vulkan, Mac quick gate, pixel comparison or skill catalog generation/check: NOT RUN. Main unchanged. Host route and ownership changes are source implementation, not GPU acceptance.

Next: actual Luma composited native pixel A/B and conflict transition tests (sun-only, Luma ray-only, hybrid, joint, legacy conflict, Off), then qualified STRATA and deformable caster/receiver stages. Retain all existing source and geometry ownership guards; no merge into main before required acceptance.
