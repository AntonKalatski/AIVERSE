# Virtual sun shadow maps — Stage 14: authored settings and certified reference host

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Base: `228ade5bedb4994576dc6f05601a775390d775c7`. Last source/test commit: `33493ab7eceeb86dc68c83858cc3807089165c1f`. Pre-handoff record: `0c473c6e21ea06991427e738e5f1e57ea8fb1c53`. Branch at entry 98 commits ahead, 0 behind main.

## Implementation and authoring

- Shared `parseSunVsmSettings(projectLighting,mapLighting)` validates `sunVsmMode` (off/auto/combined/split; default off) and integer `sunVsmPageJobs` (0..32; default 32). Per-key inheritance matches the existing cascade authoring. Explicit off and zero remain meaningful. Auto is a conservative combined-mode preference, not a performance classification or caster certificate.
- Example project or map JSON: `{"lighting":{"sunVsmMode":"auto","sunVsmPageJobs":16}}`. GameClient validates the authored values at match setup but deliberately reports conventional fallback; it cannot yet certify complete world caster submission across all game view sources. No implicit production activation or governor opt-in on an incomplete game source.
- Renderbench accepts the same keys at recipe root or in look (look wins per key). Only the complete immutable resident primary model route is eligible. Additional models, streaming, GeometryScene, TerraWeave, VIVID, water, walk/range, wind, animated/custom sources, virtual textures, MACRO, graphs, mirrors/probes, LOD exhibit, unsupported profiles, nonfinite/out-of-envelope model bounds or portable image aliases conservatively refuse. Desktop Metal/Vulkan, nonmobile and adequate texture slots are required. The exact renderer roster and per-view qualification remain authoritative. This host uses immutable world/alpha generation 1 for its qualified model, submits the model before culling and marks it static. Eligible explicit opt-in disables model LOD/MDI/GPU-authored draw path; compare with matching ordinary direct draw settings for a fair A/B. The fixed benchmark uses the authored cap, not adaptive timing.
- Per-frame and latest Renderbench JSON `sunVsm` report distinguishes requested mode/split, job cap, submitted, admitted, actual mesh/model VSM receiver draw counts, fallback reason/counters, roster refusal, residency, misses, jobs, depth estimate and feedback bytes. Binding admitted alone is not proof of actual VSM receiver draws.
- Existing MCP `lighting_set` and `light_list` expose map intent. Validate candidate lighting block before mutation/history; world-space documents use the existing validated actor_set route. Studio HTML5 Lighting exposes mode and integer cap through existing typed `studio.lighting` and `studio.lightingSet` native bridge. Studio explicitly labels authoring only; preview remains conventional. Project-level values can be authored through existing game.json/set_manifest. Removing the whole map lighting block restores project inheritance; no new per-key reset UI.
- No new shader, GPU resource owner, second governor or genre-specific rendering logic. Existing conventional fallback is retained.

## Changed paths

- engine/render/SunShadowCascadeSettings.h
- apps/client/GameClientMatch.cpp
- apps/renderbench/Bench.h
- apps/editor/core/LightOps.cpp
- apps/studio-native/StudioFpsLightingDocument.h
- apps/studio-native/StudioLightingValidation.h
- apps/studio-native/tests/StudioFpsLightingDocumentTests.cpp
- apps/studio-native/tests/StudioLightingValidationTests.cpp
- apps/studio-web/src/panels/lightingSchema.ts
- apps/studio-web/src/panels/LightingPanel.tsx
- apps/studio-web/src/types.ts
- apps/studio-web/tests/lightingSchema.test.mjs
- tests/render/sun_shadow_cascade_settings.cpp
- tests/editor/scene_entity_mcp.py
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agent-handoffs/unified-test-runner.md
- skills/visuals/aiverse-lighting/SKILL.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-14.md

## Verification and limitations

- Reviewed shared settings, existing Studio map lighting bridge and world-space serialization, Workspace MCP schema, Renderbench source submission and renderer admission. Source changes committed through GitHub.
- Added parser regression for default, per-key inheritance, explicit off/zero and invalid values. Native Studio tests cover serialization/invalid values; web schema tests cover integer bounds. MCP fixture exercises invalid-edit atomicity, undo/redo/save/reopen for authored settings on both flat and world-space map documents.
- **NOT RUN**: repository build, `sun_shadow_cascade_settings`, Studio native/web test suite, MCP stdio fixture, Renderbench native scene A/B, previous CPU/GLSL/MSL/Metal/Vulkan acceptance, skill catalog/manifest audit, measured GPU timing and merged-tree Mac quick gate. No repository checkout/build in API session. No live Studio diagnostics or game VSM acceptance. General source certification, adaptive runtime host activation, dynamic overlay improvements and production defaults remain pending. The main branch was not changed.

## Next

Finish general source certification on the game/editor view route (terrain, streamed/static sources, dynamic model domains, custom/STRATA), actual runtime QualityGovernor opt-in only after qualification, and live Studio diagnostics. Run full source/build gates and native A/B on a qualified Renderbench scene, then Cooper Camden 4096 baseline comparison. Do not mark the feature ready or merge before verified native evidence.
