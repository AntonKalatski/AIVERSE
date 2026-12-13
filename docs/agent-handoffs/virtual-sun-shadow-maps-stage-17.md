# Virtual sun shadow maps — Stage 17: resident original-source STRATA casters

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Base: `e268971a428a33d30c3254f3bd2ca726839046e2`. Last source/test commit: `ba6c2f0deaeed86e88e4c09fc831ce5ce6ae08ec`. Pre-handoff manifest: `930a895fcb13db21f2fbc3d46ceec052ce36878e`. At entry 168 commits ahead, 0 behind main.

## Implementation and API

- Extend GeometryScene resident envelope preflight to original rigid models used by CPU portable STRATA. Compute conservative original primitive bounds from their actual bind matrices. Require the complete finite authored instance set and resident original VB/IB; reject HLOD, surface proxies, ordinary clustered geometry policy, GPU-indirect/culling or diagnostic routes, translated sources, warnings, skins/morphs and unsupported aliases.
- GeometryScene captures each original ModelDraw once, before selecting a camera frontier, and classifies it static in the VSM roster. Renderer3D retains the existing checked full-resolution primitive raster, resource revisions, alpha certificates and bounds validation. The selected raster draw, including any partial-material legacy submission, goes through a private drawModelImpl entry point without a second automatic VSM capture. Only GeometryScene is granted this internal interface; public drawModel still captures normally. Arbitrary portable aliases outside that certified owner are refused. No second conventional geometry submission or replacement of STRATA's selection and streaming owner.
- Original source buffers and primitive transforms determine persistent page invalidation. Camera movement and compacted alias replacement do not themselves invalidate the original caster set. Existing world/alpha resource certificate requirements remain; the host must advance them on untracked replacement or writes.
- Native reference VSM uses full original triangle ranges, not page-local cluster selection. This is intentionally a correctness-oriented caster reference and may increase raster cost on complex sources. STRATA alias colour receivers still use conventional shadows; no GPU frontier raster parity or receiver parity gate has been enabled.
- Add GeometryScene per-draw original capture attempt count and Renderbench report fields for this count and resident portable source count. Capture attempts and admitted bindings are not pixel coverage or GPU performance measurements.

## Changed paths

- CMakeLists.txt
- engine/render/GeometryScene.h
- engine/render/GeometryScene.cpp
- engine/render/Renderer3D.h
- engine/render/Renderer3DModels.cpp
- apps/renderbench/Bench.h
- tests/render/sun_vsm_renderer_casters_gpu.cpp
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agents/strata.md
- docs/agent-handoffs/unified-test-runner.md
- skills/visuals/aiverse-lighting/SKILL.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-17.md

## Verification and limitations

- Reviewed original resident STRATA upload and portable selection, private renderer capture and normal submission, and existing mixed-scene prestaging fixture. Source changes committed through GitHub.
- Native Metal/Vulkan renderer fixture extended under AIVERSE_BUILD_STRATA: prepare a synthetic rigid quad through real STRATA staging and GeometryScene publication; require actual portable draws, exact original source count including offscreen instance, no duplicate selected caster capture, camera-change roster stability and refusal of GPU-frontier preflight. This small source checks camera independence but does not establish a changing multi-level cluster frontier or STRATA receiver parity.
- **NOT RUN**: C++ compile, native Metal/Vulkan tests, STRATA regression suites, real Renderbench A/B captures, measured triangle/GPU costs, skill catalog/manifest audit, Cooper Camden 4096 comparison or merged-tree Mac quick gate. No local repository checkout/build in this API session. Main unchanged. No production readiness claim.

## Next

Add source-revision-correct dynamic terrain and streamed-domain admission, then page-local STRATA cluster selection and checked receiver support. Implement deformable caster parity and qualified forest/vegetation routes separately. Complete GameClient/Studio source qualification and actual runtime governor integration. Run focused build/CTest and native captures before merging.
