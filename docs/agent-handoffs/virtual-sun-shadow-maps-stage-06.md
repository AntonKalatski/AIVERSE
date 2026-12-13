# Virtual sun shadow maps — Stage 06: certified rigid caster pages

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Source commits: `0e97333b795338fc7574b770a88dce731cc585e1`, `d28c818fccfa996df4b339749544e7263bfa8332`. Previous handoff: stage 05.

## Implemented source (unverified)

- `engine/render/SunShadowCasterPages.h`: bounded, by-value exact multiset of caster records. No persistent Model/material/pose pointers and no hash-only equality. Keys include GPU buffer handles/ranges, model geometry and material revision, instance/node/primitive identity, affine world transform, culling state and conservative world bounds. Static and dynamic casters are distinguished; identical stationary geometry retains its pages regardless of submission order or camera pan.
- Added/removed/moved/revised casters invalidate both previous and current projected coverage. Removal and addition are represented as separate bounds (no invalidation of the gap between a moved caster's endpoints). Maximum 65,536 casters and 256 local invalidations; overflow of local changes requests full invalidation; overflow of source count refuses the view. New light-space revision or uncertain previous coverage forces full invalidation.
- `Renderer3D::requestSunVsmCasterPages(certifiedWorldEpoch)`: diagnostic opt-in, after beginScene and complete finite world bounds, before ANY geometry submission. Requires High, native persistent depth support and an active PRISMA depth feedback path at render. The caller certifies every relevant offscreen caster is submitted, buffer contents/ranges/bounds are accurate, immediate-mesh contents are immutable within the epoch and resource replacement/untracked writes advance the epoch. Ordinary model revisions use Model::markGeometryChanged() / material revision. No auto-certification of streamed or host-culled worlds from the draw list.
- Capture original rigid opaque ModelDraw primitives before camera/shadow culling, automatic LOD selection, wind resubmission and packet-cache reuse. Preserve base LOD0 geometry, actual world/node transforms, ordinary material routing (including compatible overrides, variant, material/node filters), indexed ranges, and two-sided culling. Seal capture before auxiliary passes. Opaque immediate Mesh casters use their submitted bounds and buffers. All records must fit the declared caster envelope and existing GPU ranges.
- Reuse the production opaque sun-shadow VS and its depth bias, ordinary Mesh pipeline and matching ModelVertex single-/double-sided pipelines. For each requested page, select all overlapping projected caster bounds, bind its stable light matrix and actual geometry, and issue checked indexed draws. No changes to the conventional near/far matrices, model queue or point/spot/area/RT shadows. The fixed reference atlas is 1024 physical 128x128 pages (4096² D32, estimated 64 MiB + 512 KiB table); at most 32 new page jobs per frame. Internal diagnostic policy, NOT final production capacity and NOT a user knob.
- Incomplete source refuses the entire virtual view. Alpha mask, shader graphs, deformed/skinned/morph geometry, unsupported STRATA/GPU selections, arbitrary custom shadow/opaque callbacks, invalid range, out-of-envelope caster or uncertified world do not publish partial depth. Recovery resets history. If any page raster fails, the existing atlas owner withholds that page's mapping. A valid diagnostic binding is not used by lighting yet.
- Dynamic caster motion invalidates affected complete pages, which are re-rendered with both static and dynamic geometry; there is not yet a separate dynamic depth overlay. Continuously moving casters may cause pending writes to be discarded and require the conventional fallback. Static/dynamic classification is not a claim of realtime dynamic-caster performance.
- Diagnostics `sunVsmCasterPages()->stats()` include actual source count, static/dynamic split, exact snapshot differences, dirty regions, tested/encoded casters, encoded triangle count, atlas stats and refusal reason. These are native diagnostics; Studio/MCP integration remains open. Existing GPU timing router provides atlas timing, not whole-frame acceptance.

## Fixtures

- `sun_vsm_caster_roster`: CPU exact multiset reorder/reuse, moves, deletion, revisions, old/new bounds, duplicate anonymous draw removal, bounded dirty overflow, coverage refusal and recovery.
- `sun_vsm_renderer_casters_metal` / `sun_vsm_renderer_casters_vulkan`: production Renderer3D + PRISMA resolved depth + VT feedback + atlas with a floor receiver and two opaque box model instances. Check static convergence, movement/deletion invalidation, stable allocation, fail-closed alpha mask and recovery. Vulkan may skip only if device creation is unavailable. These fixtures assert actual GPU-encoded work and residency; they do not prove VSM lighting pixels or Cooper performance. Stage 04 separately checks native depth atlas tile preservation.

## Changed paths

- engine/render/SunShadowCasterPages.h
- engine/render/Renderer3D.h
- engine/render/Renderer3D.cpp
- engine/render/Renderer3DModels.cpp
- tests/render/sun_vsm_caster_roster.cpp
- tests/render/sun_vsm_renderer_casters_gpu.cpp
- CMakeLists.txt
- docs/agents/feature-policy.json
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agent-handoffs/unified-test-runner.md
- skills/visuals/aiverse-lighting/SKILL.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-06.md

## Verification and limitations

GitHub source commits and branch updates confirmed. **NOT RUN**: compilation, CPU/mock fixtures, native GPU CTests, shader compiler checks, skill catalog generation/check, all required regressions, merged-tree quick test, Cooper Camden export/captures, frame time and actual GPU memory. Repository is edited through GitHub API; local development handoff was declined. No working local Mac/Metal build session was available. No production shader consumes the diagnostic atlas and no new game.json VSM switch is exposed. Source changes are not a validation or performance claim. Do not merge or publish as a completed feature.

## Next

Implement shared GLSL/MSL virtual addressing and per-tap cross-page PCF with the receiver-plane slope bound and valid complete near/coarse fallback. Extend caster support for actual alpha/deformed/streamed sources and certification, solve dynamic caster overlay/fenced latency, make feedback compact and profile actual cost. Then High activation, existing QualityGovernor page budget first, project/player setting, Studio/MCP stats, Cooper Camden 1920x1080 A/B and merged-tree gates. Feature remains in-progress.
