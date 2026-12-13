# Virtual sun shadow maps — Stage 11: split static/dynamic caster cache

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Base: `a626fa47e8faff754377130c014d2ac709b71c68`. Last source/test commit: `cd3547b69bac11ae063f0e870431a9e82f942a34`. Pre-handoff record: `8e33ff0cdeb961c47b257cd855408d9638d211df`. Branch at entry 47 commits ahead, 0 behind main.

## Implementation and API

- Optional third boolean `splitStaticDynamic=false` on Renderer3D::requestSunVsmCasterPages and requestSunVsmLighting. Existing callers retain combined behavior. Split is a diagnostic/native opt-in, not a game setting. Complete world and alpha-resource certificates remain required; `kDrawStatic` selects static domain.
- The existing SunVsmCasterRoster retains independent static/dynamic invalidation streams from the exact multiset difference. Moves/removals/alpha material or texture edits dirty the affected domain; reclassification dirties old and new domains. Overflow in one domain invalidates that domain without discarding the other history. Global light/space revision, refusal, suspension/recovery and mode switches force full invalidation. The primary pool's meaning changes on mode switch; it cannot expose combined depth as static.
- SunVsmCasterPages owns a second SunShadowDepthAtlas only in opt-in mode. Both reuse the shared VT allocator/table, identical projection/windows and layout. Each has 1024 physical pages; fixed total jobs/frame remain 32 (16 static + 16 dynamic). Both consume the same receiver demand. Each page callback encodes only the requested domain; an empty certified page is valid after normal fenced publication. Pending invalidated writes cannot publish stale depth. The secondary pool is retained until idle shutdown once allocated. Allocation failure, unsupported resources or missing layer refuse split sampling.
- SunVsmDepthBinding adds optional paired dynamic depth/table handles. sunVsmPairDepthBindings rejects missing, aliased or mismatched fence/revision/windows/layout/orientation pairs. Both must be ready before paired binding publication; a missing required texel in either layer still rejects the entire level at shader sampling. This is asynchronous residency, not a guarantee of freshly rendered VSM on every moving-object frame.
- Optional split GLSL/MSL receiver variants reuse the Stage 09 filter and cache independent page translations. Compute min(staticDepth,dynamicDepth) per positive-weight tap BEFORE depth comparison and PCF. Never combine averaged visibility, which leaks light with complementary occluders. Missing pages or mismatched packet mode trigger coarse retry/conventional fallback; ordinary cascade path stays enabled. U1 size is unchanged (source.w is split flag); tex27/28 are new dynamic depth/table bindings. Native colour admission requires >=29 fragment texture slots. Combined and split lit/model PSO identities and retirement remain separate.
- Diagnostics: SunVsmCasterPageStats.depth is primary/combined (static in split mode), dynamicDepth is secondary, splitRequested reports mode; encodedStaticCasters/encodedDynamicCasters and domain dirty/full counters distinguish work. Diagnostic depthForReadback remains primary only; binding exposes both. No automatic budget or quality controller yet.
- Resource tradeoff: two 64 MiB D32 depth estimates plus two 512 KiB tables (129 MiB total estimate before clear buffers/allocator overhead). At most 8 table lookups and 32 depth reads for a complete 4x4 split PCF attempt, versus 4/16 combined. No measured GPU, CPU or memory improvement. Both pools remain allocated even if a domain is empty; total allocation is charged by existing budget owner. Fixed half-budgets may waste throughput under uneven demand.

## Changed paths

- engine/render/SunShadowDepthAtlas.h
- engine/render/SunShadowCasterPages.h
- engine/render/SunShadowSampling.h
- engine/render/SunShadowSamplingShaders.h
- engine/render/Renderer3D.h
- engine/render/Renderer3D.cpp
- engine/render/Renderer3DModels.cpp
- tests/render/sun_vsm_caster_roster.cpp
- tests/render/sun_vsm_sampling.cpp
- tests/render/sun_shadow_slope_glsl_test.cpp
- tests/render/sun_vsm_renderer_casters_gpu.cpp
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agent-handoffs/unified-test-runner.md
- skills/visuals/aiverse-lighting/SKILL.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-11.md

## Verification and limitations

- Reviewed existing atlas completion/invalidation, frame pairing, renderer texture budget and shader injection paths. Source writes confirmed on GitHub.
- CPU fixtures added: exact independent dirty/overflow streams, reclassification, complementary occluders (each separate filter 0.5 but per-tap union 0), missing dynamic page refusal, stale/mismatched binding refusal, combined/split injection anchors. GLSL compile fixture extended to both lit/model split variants.
- Native renderer fixture adds split mode entry, convergence, dynamic move without static raster on stable prior demand, removal, incomplete mask refusal, recovery, mode switching and RGBA8 combined/split parity. Devices with fewer than 29 fragment slots explicitly check refusal and report split colour skipped, not accepted. No native test was executed here.
- No local repository build in API session. **NOT RUN**: C++ compile, `sun_vsm_caster_roster`, `sun_vsm_sampling`, `sun_shadow_slope_glsl`, `sun_vsm_renderer_casters_metal/vulkan`, MSL compilation, previous regressions, skill catalog/manifest audit, measured performance, Cooper Camden 4096 A/B and merged-tree Mac quick gate. No production acceptance or main integration.

## Next

Stage 12: bound feedback processing and page demand, with immutable frame snapshots and explicit telemetry; investigate same-frame dynamic overlay/residency and empty-domain elision without ever exposing stale or partial coverage. Optimize the split job budget and receiver sampling only after real GPU timing. Continue QualityGovernor, project settings, Studio/MCP and native GPU routes. Execute native and regression gates before main.
