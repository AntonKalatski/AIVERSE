# Virtual sun shadow maps — Stage 07: shared virtual receiver sampling

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Source commits: `83e5dcf2ad6d4d7916532d453c51de609795c57a`, `5113b099a7d0bf19b819eb3015101130d7ec5b44`. Previous handoff: stage 06.

## Implemented source (unverified)

- `SunShadowSelectionShaders.h`: shared GLSL/MSL light-space receiver reconstruction, quality limit and covered clip-level selection, used by both the resolved scene-depth feedback producer and the virtual receiver sampler. The receiver footprint uses equal-depth adjacent screen positions reconstructed with the existing view/inverse view projection matrices; no derivative-based level choice across silhouettes.
- `SunShadowSampling.h`: CPU reference filter, signed virtual texel floor division, exact RGBA8 VT page-table byte decode, physical atlas row/column and backend Y convention, receiver-plane gradient bounded to 2 metres of depth per metre in light-plane space. Frame-qualified pack of 224 bytes from the actual atlas binding and matching stable projection. Reject stale fence/revision, invalid ranges, or unsupported dimensions/bias. Native receiver slots 25 (depth) and 26 (array page table) are proposed; check actual binding budget and collisions before activation. `SunVsmCasterPages::bindingForFrame` provides a borrowed current-frame-only binding, not ownership.
- `SunShadowSamplingShaders.h`: one common 4x4 separable tent PCF body with exact per-tap page lookup and normalized depth comparison. Each nonzero-weight tap must be mapped and in coverage; never treat an unmapped tap as lit and never mix different virtual levels inside one filter. Try selected level and at most two coarser levels, then return an explicit negative miss. The sampler uses the existing 128x128 tile and eight-layer toroidal page table, actual slot bounds, and the same slope bound as near shadow receiver math. Fixed tent footprint, not yet full PCSS or authored softness/diffusion parity.
- Opt-in `injectReceiverVariant` prepares existing lit/model shader sources in place (transactional exact anchors), extending U1 after the existing reflection-probe rows, and wrapping the existing near/far cascade call. The base shader constants and default renderer pipelines are untouched. Metal injected source is direct-only and refuses ICB/mesh-stage permutations; GLSL intended for native Vulkan only. Existing cascade fallback is evaluated before per-pixel virtual page branching so no new divergent derivative fallback is introduced. This is a correctness reference with additional conventional shadow cost; no performance claim. Thin-sheet, displaced and diffusion receivers retain conventional shadows.
- The current renderer does **not** call the injector or pack/bind its sampling tail yet. Shader receiver variant source and native PCF test are implemented; production frame activation, optional pipeline cache, sampler slot negotiation, GPU ICB/mesh compatibility and lifetime remain next. Do not expose game settings or claim visual changes.

## Fixtures

- `sun_vsm_sampling`: CPU signed texel addressing, Metal/Vulkan atlas Y layout, invalid page-table entries, slope clamp, lit/shadow/half-weight cross-page values, whole-level fallback, frame fence rejection and opt-in lit/model source injection.
- Existing `sun_shadow_slope_glsl` fixture additionally attempts both injected native receiver GLSL 450 fragment shaders. Original shader/cascade regression assertions preserved. MSL full receiver compile still needs native validation.
- Extend existing `sun_vsm_depth_atlas_metal/vulkan` actual GPU fixture: compile the shared PCF helper in a small native probe, sample its real page-table and depth atlas after fence publication, asynchronously read RGBA8 using the portable texture readback. Expected visibility pixels 0, 1, 0.5 at the virtual tile boundary, and explicit fallback 0.125 for a missing tile; preserve existing two-page native depth checks. The probe tests the sampling core, not the full PBR receiver shader.

## Changed paths

- engine/render/SunShadowSelectionShaders.h
- engine/render/SunShadowFeedbackShaders.h
- engine/render/SunShadowSampling.h
- engine/render/SunShadowSamplingShaders.h
- engine/render/SunShadowCasterPages.h
- tests/render/sun_vsm_sampling.cpp
- tests/render/sun_shadow_slope_glsl_test.cpp
- tests/render/sun_vsm_depth_atlas_gpu.cpp
- CMakeLists.txt
- docs/agents/feature-policy.json
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agent-handoffs/unified-test-runner.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-07.md

## Verification and limits

GitHub source commits and branch updates confirmed. Compilation, shader linking and native MSL checks, CPU/mock fixtures, native GPU readbacks, skill catalog audit, existing render regressions, Cooper Camden export/captures, frame time and actual memory, merged-tree Mac quick suite: **NOT RUN**. API-only repository access; no working local build/runtime. No user-visible VSM lighting yet. Coarse levels are opportunistic when resident; feedback currently requests the selected level and halo, not guaranteed ancestor residency. The fallback correctness is source intent, not established GPU evidence. Continuous motion, alpha/deformed/streamed caster certification, dynamic caster overlay, bounded production feedback, governor and game settings remain open. No main merge.

## Next

Wire the optional direct receiver variant into Renderer3D's current-frame colour pipeline admission and uniform/texture binding, preserving the conventional route when optional PSOs fail, excluding incompatible native ICB/mesh/auxiliary capture paths until explicitly validated. Add full native lit/model shader validation and end-to-end shadow pixel A/B. Extend supported caster domains, dynamic invalidation, feedback budgeting and production fallback performance; integrate existing QualityGovernor, project setting and Studio/MCP stats. Complete Cooper Camden and all required acceptance. Status in-progress.
