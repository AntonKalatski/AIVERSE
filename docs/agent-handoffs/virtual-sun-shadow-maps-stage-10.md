# Virtual sun shadow maps — Stage 10: certified rigid alpha-mask casters

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Base: `2bb340ea82b44fb7ae5cc388dcd491ecd67672e8`. Last source/test commit: `c51d99acb0c206a7cda6665ccad08ac349ac94b6`. Pre-handoff record: `d9318b10df629be3cbb4a0db5e72acf444bf273d`. Branch at entry 31 commits ahead, 0 behind main.

## Implementation and API

- Optional second `certifiedAlphaEpoch` argument on Renderer3D::requestSunVsmCasterPages and requestSunVsmLighting. Zero preserves the existing whole-view refusal for masked casters. Nonzero explicitly certifies complete finite-world caster submissions and the current immutable contents, sampler state and lifetime of all resolved alpha resources through submission. Advance this generation on in-place/untracked texture or sampler writes; changing it invalidates masked records, not all opaque records. Existing geometry/world certificate still applies.
- Before camera culling, capture rigid AlphaMode::Mask model caster with the existing ordinary phase-0 modelPipeline, ordinary ModelShadow GLSL/MSL, exact packModelMaterialU2, tex1 base texture and tex15 R8 coverage if selected by modelSamplingPlan. Reject unsupported sampler budget, missing authored resources, invalid alpha factor/cutoff and missing/failed pipeline. No new shadow shader or graph path. Capture resolved handles and U2 by value, no retained Model or Material pointers. Check current resource metadata before publication even on resident-only frames. Per-page checked pipeline/indexed draw with existing depth bias and page matrix. Rejected page write remains pending until its fence and cannot publish partial depth.
- Roster multiset comparison includes alpha epoch, resolved base/coverage handle identity and exact U2 values. Changes to live material (including cutoff/UV), texture replacement or alpha generation dirty old/new bounds. Pipeline handle alone is not part of shadow identity. Full 40-float packet is deliberately conservative, so some RGB-only edits may also dirty masked depth. Opaque comparisons skip its contents; current/previous records retain bounded additional memory even for opaque entries. No measured memory/CPU/GPU overhead.
- Only certified rigid models. No masked Mesh API, graph, vertex deformation, custom, STRATA or uncertified streamed domain support. Masked colour receivers still use ordinary shading. No production settings or default activation. R8 branch uses existing sampler policy but has no native R8-specific fixture in this stage. In-place texture/sampler changes without advancing the certificate remain a host contract violation.

## Changed paths

- engine/render/SunShadowCasterPages.h
- engine/render/Renderer3D.h
- engine/render/Renderer3D.cpp
- engine/render/Renderer3DModels.cpp
- tests/render/sun_vsm_caster_roster.cpp
- tests/render/sun_vsm_renderer_casters_gpu.cpp
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agent-handoffs/unified-test-runner.md
- skills/visuals/aiverse-lighting/SKILL.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-10.md

## Verification and limitations

- Reviewed original ModelShadow VS/FS/MSL, modelSamplingPlan, U2 pack, native depth/table readback APIs, caster roster and prior native fixture. GitHub source commits confirmed.
- CPU roster regression covers cutoff, UV, texture replacement, coverage replacement, epoch change, PSO-only change, missing certificate and local invalidation.
- Native renderer fixture uses a UV-mapped rigid horizontal card, nearest RGBA8 alpha mask, full solid baseline, in-place half-cut texture update with advanced epoch, and zero-alpha factor override at the same epoch. Reads actual D32 atlas and all RGBA8 indirection layers; compares occupied depth counts on common resident virtual pages after convergence. Unqualified-mask fallback and opaque recovery remain checked. Full 4096 atlas readback is diagnostic-only.
- No local build/run in API session. **NOT RUN**: C++ compile, `sun_vsm_caster_roster`, `sun_vsm_renderer_casters_metal/vulkan`, GLSL/MSL compilation, skill catalog/manifest audit, all prior regressions, measured performance, Cooper Camden 4096 A/B, merged-tree Mac quick gate. No production acceptance or main integration.

## Next

Separate bounded static/dynamic caster residency or equivalent overlay with safe current-frame invalidation, preserving mask coverage and conventional fallback. Extend general certified source coverage and reduce feedback/ordinary fallback cost. Integrate QualityGovernor, project settings, Studio/MCP and native GPU routes. Execute native and regression gates before main.
