# Virtual sun shadow maps — Stage 19: explicit missing-source sun-ray coverage

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Base: `b54eca3aec949f8e5487e896df66a48e55bfd84c`. Source/test/manifest commit: `b2ba691ab26f3504487397e7d659ed8b7f04e4a5`.

## Implementation and API

- The existing renderer exposes `excludeSunVsmCasterSource(lo,hi)` during a certified caster collection. The host must enumerate the entire authored source domain: submit resident sources normally and explicitly exclude every omitted source using a conservative world AABB enclosing its possible shadow geometry. Bounds must be inside the stable world envelope; invalid, unknown or excess coverage requires whole-view refusal. This is not a certificate derived from resident cells.
- Roster projects unavailable-source AABBs using the same stable sun basis as the real caster records, including conservative grazing-boundary margin. Cap: 256 exclusions per view. No new GPU allocations or shader ABI changes.
- Both combined and split depth atlases pass the exact exclusions to the existing CPU page cache. Every intersecting page at every level is invalidated before pending fence completions are processed. Even pages not requested this frame lose unsafe mappings. Outstanding writes remain reserved until completion and cannot publish stale results. Filtered requests consume no page jobs; removing an exclusion permits fresh raster, not resurrection.
- Ordinary sampling uses its existing missing-page/coarse-retry/conventional cascade fallback. Coarse pages intersecting any omitted source are also excluded. Separate static and dynamic atlas domains receive identical coverage masks.
- Stats expose excluded source count and raw blocked request count per atlas. Work is bounded by the existing cache/request capacities and 256 boxes; no measured CPU or GPU cost yet.
- Existing fully resident hosts are unchanged. This stage provides the renderer primitive only; neither generic TerraWeave nor WorldScene streaming is automatically qualified. Hosts must integrate authoritative manifests, source bounds and publication barriers before using the API. Conventional shadows are not guaranteed to include unloaded geometry either.

## Changed paths

- engine/render/Renderer3D.h
- engine/render/Renderer3D.cpp
- engine/render/SunShadowClipmap.h
- engine/render/SunShadowDepthAtlas.h
- engine/render/SunShadowCasterPages.h
- tests/render/sun_vsm_caster_roster.cpp
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- skills/visuals/aiverse-lighting/SKILL.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-19.md

## Verification

- GitHub confirmed atomic source commit and non-force branch update. Reviewed committed file list and added lines for private path patterns; no matches.
- Added CPU fixture: all-level projected exclusions, already-ready page removal, stale outstanding write refusal, clean neighbour retention, no excluded jobs, recovery after removing exclusions, outside-envelope and capacity refusal.
- **NOT RUN:** C++ build/CTest, native Metal/Vulkan atlas/table readback or receiver pixel A/B, skill catalog and manifest audit, representative captures/performance, merged-tree Mac quick gate. No local repository checkout or native build available in this API session. Main unchanged. No readiness claim.

## Next

Integrate the explicit omitted-source API at an authoritative streamed owner, starting with the finite TerraWeave authored cell manifest. Validate conservative height/extent bounds, including edits and missing cells; refuse unknown sources. Add native combined/split tests for page-table invalidation and recovery across unload/reload, then continue STRATA page-local raster, deformable/vegetation and composite hosts. Run focused build/CTest and captures before main.
