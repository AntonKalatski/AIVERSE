# Virtual sun shadow maps — Stage 08: opt-in native opaque colour consumer

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Source commits: `125af5975b266062d11646b84237a1ee4366adbc`, `76b481411dccc7e5f8ddd59946f366183e07eebc`. Previous handoff: stage 07.

## Implemented source (unverified)

- New explicit per-primary-view `Renderer3D::requestSunVsmLighting(certifiedWorldEpoch)`. This calls the existing certified finite-world caster request, then requests virtual sampling. Call after beginScene and setting complete world bounds, before ANY geometry submission. High, native Metal/desktop Vulkan, persistent depth atlas support, 27 fragment texture slots, sufficient U1 budget, ordinary raw depth sampling and explicit host-disabled GPU-authored draws/CPU MDI required. This is a development reference, not a game.json setting. Old requestSunVsmCasterPages remains depth/feedback diagnostic-only.
- Before the primary opaque encoder, require a valid current-fence atlas/table, matching stable light-space revision and actual single-sample stored scene depth/colour metadata. Use the existing PRISMA scene target. Reject capture/replay/MRT/temporal/RT/complex extension routes, mobile, custom passes, selected opaque replay, non-High quality, shadow sampling disabled and unready or incomplete sources. No VSM sampling during probe, mirror, water reflection, auxiliary, shadow, motion or transparent passes. Scope closes after ordinary main opaque models; beginScene, discardSceneSubmission, resolvePrisma and shutdown also clear the admission.
- Append the 224-byte sampling record to the exact existing U1 host prefix (including 25 reflection-probe rows), only in the admitted colour encoder. Compile-time offset/size guards. Existing uniform upload and CustomSunFrame snapshot remain the baseline ABI when VSM is inactive; no shader-global frame ABI modification.
- Bind current-frame borrowed depth atlas at slot 25 and page table at slot 26, with no new sampler allocations. Atlas ownership/retirement remain unchanged. Preserve conventional near/far maps and all ordinary material/light/trace bindings.
- Optional lit Mesh program uses stage 07 transactional injector and the same original vertex layout. Only ordinary opaque lit receivers can select it. No-cast flag does not prevent receiving shadows; no-receive, water and unlit retain the conventional path. Native checked pipeline selection and indexed draw. If the optional pipeline or draw refuses on a healthy device, restore the ordinary PSO; device loss is not retried.
- Plain opaque rigid direct ModelDraw (including ordinary homogeneous direct instancing where compatible) selects an optional model PSO via the existing cache, with a distinct key, source injection, sampler count and fenced model-program lifecycle. Acquire the ordinary pipeline first. Reject incompatible source permutations (GPU/mesh/indirect, graph, VT, skin/morph, GI, environment, palette, LOD fade, analytic MACRO, subsurface and other unsupported variants) and preserve ordinary drawing. Optional shader creation failure does not replace the ordinary model error status. Checked draws can restore the conventional pipeline if the optional encode refuses. No arbitrary changes to user material configuration, GPU route switches or quality tier.
- `sunVsmLightingStats()` exposes requested/admitted, binding fence, actual checked virtual mesh/model draw counts, conventional draw counts and optional pipeline/draw refusal count. These are draw-level counters, not per-pixel hit/miss coverage or GPU timings. An admitted view can still use conventional per-pixel fallback. No Studio/MCP publication yet.
- Existing near/far sun shadow passes still run, and the reference shader computes the conventional shadow before testing virtual pages, so it has additional cost. No frame-rate or image-quality acceptance claim, no automatic quality governor integration, no shadow map elimination.

## Fixtures

Extend `sun_vsm_renderer_casters_metal/vulkan` with actual optional colour admission and checked lit/model draws after cache convergence, deterministic presentation time and fixed PRISMA sampling. Use a deliberately small 512 conventional shadow map and angled sun to make a local A/B observable (not the required campus 4096 baseline). Read actual output RGBA8 via portable asynchronous texture readback; require some colour differences and opaque coverage. On unsupported alpha-mask source, require no virtual admission/virtual draws and byte-identical ordinary-vs-requested fallback images. Retain movement, deletion, stable atlas memory and recovery assertions. Earlier native atlas probe tests exact virtual PCF boundary pixels separately. No native fixture has executed in this session.

## Changed paths

- engine/render/Renderer3D.h
- engine/render/Renderer3D.cpp
- engine/render/Renderer3DModels.cpp
- tests/render/sun_vsm_renderer_casters_gpu.cpp
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agent-handoffs/unified-test-runner.md
- skills/visuals/aiverse-lighting/SKILL.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-08.md

## Verification and limitations

GitHub commits/ref updates confirmed; **NOT RUN**: C++ build, GLSL/MSL compilation, CPU and mock tests, actual native draw/readback tests, skill catalog audit, existing regressions, Cooper Camden export/1920x1080 A/B, measured GPU timing/VRAM, merged-tree Mac quick suite. No repository checkout in the command environment. The actual renderer integration is source-only and still experimental. The existing diagnostic source certificate excludes alpha/deformed/STRATA/custom/uncertified streamed geometry and the finite-world reference is not planetary support. VSM colour is not enabled by default; it requires explicit direct-render policy and resolved PRISMA primary view. Dynamic casters still dirty whole combined pages. Missing pages use existing cascades. No guaranteed coarser parent residency and no full PCSS parity yet. No main integration.

## Next

Extend supported caster coverage (especially alpha mask, streaming, evaluated deformation and checked custom terrain); integrate a bounded dynamic caster overlay or equivalent safe current-frame update. Optimize feedback and virtual/ordinary filter work without dropping derivative or fallback correctness. Integrate QualityGovernor page budget first, production project/game.json and renderbench settings with explicit native capability fallback, Studio/MCP diagnostics, GPU-native pipeline paths and required Cooper Camden A/B at 4096 baseline. Complete native and regression gates before merging. Status in-progress.
