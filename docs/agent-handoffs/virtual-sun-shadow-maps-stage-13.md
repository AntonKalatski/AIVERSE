# Virtual sun shadow maps — Stage 13: optional QualityGovernor page-work rungs

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Base: `430754a53db40d3b86410386b5f9f8fe63630b45`. Last source/test commit: `44bd868a1666b059dd4bf5dd3c309be3729bad69`. Pre-handoff record: `dd30095aae0be8efc270318695d5946dbd5b1f4e`. Branch at entry 80 commits ahead, 0 behind main.

## Implementation and API

- Extend the existing render::QualityGovernor, not a separate timing controller. Fourth reset argument is the authored VSM page job cap: negative is unmanaged (legacy ladder), 0..32 is explicit opt-in, larger values clamp to 32. Only a host that actually requests certified VSM should opt in. Unmanaged getter returns the existing reference cap without adding quality steps.
- After the High->Medium light step and before High->Medium shadows, reduce VSM work to 16 then 8 jobs/frame where these are below the authored cap. Recover in exact reverse order to the authored cap, not necessarily 32. The original minimum-FPS/relative frame time, warmup, cooldown, slow/fast windows, adaptive disable and manual lock stay in force. No new GPU timing controller. Frame time does not attribute cost specifically to VSM.
- Fourth requestSunVsmCasterPages/requestSunVsmLighting argument snapshots an integer page-job cap before submission; default 32 and bounds 0..32. Native host can pass governor.sunVsmPageJobs(). Combined scheduling obeys this cap; split static quota and dynamic remainder share it, never each get the full cap. Total cap is reported in SunVsmCasterPageStats.totalPageBudget. No resource resize or shader ABI changes.
- Zero cap schedules no new raster jobs and does not initiate a previously unallocated pool. Already allocated pools still process exact caster invalidation, frame rebase, table flush and fence-qualified completion; clean resident pages may remain usable, unavailable/dirty pages fall back as before. Budget changes alone do not invalidate the cache. High->Medium still refuses VSM admission, even with a nonzero authored budget.
- Separate VSM-only quality step count from non-VSM net steps so the existing GameClient PRISMA coupling does not lower post effects for a page-work-only step. Current ordinary game client does not opt into VSM because it does not yet have a complete certified source. Project settings, host opt-in and Studio/MCP integration remain next stage.

## Changed paths

- engine/render/QualityGovernor.h
- engine/render/QualityGovernor.cpp
- engine/render/Renderer3D.h
- engine/render/Renderer3D.cpp
- engine/render/SunShadowCasterPages.h
- apps/client/GameClient.cpp
- tests/tests_view.cpp
- tests/render/sun_vsm_clipmap.cpp
- tests/render/sun_vsm_renderer_casters_gpu.cpp
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agent-handoffs/unified-test-runner.md
- skills/visuals/aiverse-lighting/SKILL.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-13.md

## Verification and limitations

- Independent JavaScript arithmetic: all 33 authored caps 0..32 recover in reverse budget-step order, and 14,036 quota/scheduled-job cases respect the total cap. This is arithmetic only, not execution of repository code.
- Added CPU governor regression for optional down/up order, custom caps, lock and legacy/reset behavior; extended clipmap test for zero-budget invalidation and resumption. Native fixture now passes actual QualityGovernor authored caps 0 and 8 to the explicit combined/split VSM request, verifies no dirty jobs at zero, bounded jobs at 8, and recovery to the default cap.
- **NOT RUN**: repository build, `aiverse_tests lighting_quality_governor_sun_vsm_budget`, existing governor regression, `sun_vsm_clipmap`, Metal/Vulkan renderer and atlas acceptance, skill catalog/manifest audit, Cooper Camden 4096 A/B, measured CPU/GPU timings or merged-tree Mac quick gate. No repository checkout/build in API session. Budget is a page-job count, not a draw/triangle count or guaranteed GPU millisecond limit. Conventional maps, feedback and sampling costs remain. A manually authored cap of 1 in split mode gives the static pool first opportunity, potentially delaying dynamic residency. No performance guarantee, production acceptance or main integration.

## Next

Stage 14: production project/game.json and renderbench authoring, explicit complete caster source admission and safe conventional fallback, Studio/MCP diagnostics/settings. Wire the existing governor only for a qualified VSM host. Native GPU and regression gates before main.
