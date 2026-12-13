# Virtual sun shadow maps — Stage 12: bounded receiver feedback and split job budget

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Base: `afac8330b505718e5e2b6fb67855b33532fcb407`. Last source/test commit: `defd91122e7542b7faeb1a226267cb7841693891`. Pre-handoff record: `f61246773468e95f345005c078c25fdb3a354ab2`. Branch at entry 65 commits ahead, 0 behind main.

## Implementation and API

- Fixed reference feedback target shrinks from 1920x1080 to 960x540, retaining the existing native RGBA8 + depth attachment ABI, shared VT codec/decoder and asynchronous capture. Estimated target bytes drop from 16,588,800 to 4,147,200; full-target RGBA8 readback from 8,294,400 to 2,073,600 bytes per accepted capture. No synchronous readback or viewport-driven allocation. Smaller views still read the entire fixed target.
- Feedback U0 adds one vec4 grid (actual viewport extent and deterministic sub-cell phase offsets); GLSL/MSL reconstruct an actual nearest source-depth pixel. Use four rotating quarter-cell offsets on decimated axes, zero offset at full-resolution axes. Original source-pixel footprint and level selection stay unchanged. Phase advances only on accepted decimated capture. At exact 2x downsample a stable source's four phases cover each original pixel once; this is not a guarantee of visibility for moving or larger views. Only the latest completed sample is used; phases are not accumulated. Missed small receivers still use the existing complete-filter/coarser/conventional fallback.
- Exact direct and one-page halo requests are deduplicated before the page scheduler in reusable dense scratch (131072 toroidal keys, at most one candidate per key). Decode against immutable captured frame first, require current window containment and matching space revision. Direct duplicates and halo duplicates retain maximum own priority; a halo never overwrites a direct priority. Direct entries take precedence at the bounded output cap; each group is ranked by sampled frequency/derived priority with deterministic signed page tie-break. Final atlas cache still uses its existing priority sort. The output cap remains 65536.
- Keep expanded demand while the current clip windows/revision and completed capture are unchanged. Discard demand older than eight submission fences, without assuming expired/missing feedback means complete coverage. Late captures are decoded against their original snapshot. Telemetry exposes phase, readback bytes, duplicate/omitted demand, age/expiry, rebuild/reuse counts.
- Split caster mode keeps the existing two fixed pools and current-fence pairing. Static first-domain job quota biases 8/16/24 using previous frame misses and current exact dirtiness; dynamic receives total budget minus static jobs actually scheduled, up to 32. This transfers unused static reservations in the same frame and retains the hard total limit. It does not reclaim unused dynamic quota in the same frame, predict exact demand, change allocation size, or constitute QualityGovernor integration. Reset history on refusal, mode switch and suspension. Expose both allocated job quotas in caster stats.
- Combined mode, page invalidation, alpha certificates, shader PCF, conventional fallback and production opt-in remain otherwise unchanged.

## Changed paths

- engine/render/SunShadowFeedbackShaders.h
- engine/render/SunShadowReceiverFeedback.h
- engine/render/SunShadowCasterPages.h
- tests/render/sun_vsm_receiver_feedback.cpp
- tests/render/sun_vsm_caster_roster.cpp
- tests/render/sun_vsm_renderer_casters_gpu.cpp
- tests/render/sun_shadow_slope_glsl_test.cpp
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agent-handoffs/unified-test-runner.md
- skills/visuals/aiverse-lighting/SKILL.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-12.md

## Verification and limitations

- Independent JavaScript arithmetic check in API session: 2,073,600 source coordinates each visited exactly once across four phases at 1920x1080 -> 960x540, and 20,955 quota/scheduled-job cases across total budgets 0..32 and previous miss/dirty combinations, no mismatches. This is arithmetic only, not repository source or native GPU execution.
- CPU regression source covers phase offsets, original source dimensions, invalid grid, signed wrap and duplicate halo union, deterministic rank/cap, frame identity and expiry; caster roster fixture pins budget bias and redistribution. Existing GLSL compile fixture now includes the updated feedback fragment. Native renderer fixture asserts actual configured target/readback bounds and dynamic budget borrowing with no static raster jobs. Native downsample quality, camera-motion coverage and feedback timing have not been accepted.
- No repository checkout/build in API session. **NOT RUN**: C++ compile, `sun_vsm_receiver_feedback`, `sun_vsm_caster_roster`, `sun_shadow_slope_glsl`, `sun_vsm_renderer_casters_metal/vulkan`, MSL compilation, previous regressions, skill catalog/manifest audit, measured CPU/GPU timings, Cooper Camden 4096 A/B and merged-tree Mac quick gate. No production acceptance or main integration.

## Next

Stage 13: reuse the existing QualityGovernor to control bounded VSM page job budgets without introducing a second governor; define explicit request/budget/fallback behavior and diagnostics, then project/renderbench settings and Studio/MCP. Investigate GPU compact feedback and same-frame dynamic overlay only with safe coverage/fence semantics. Complete native and regression gates before main.
