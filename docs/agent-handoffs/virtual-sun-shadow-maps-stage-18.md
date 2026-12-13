# Virtual sun shadow maps — Stage 18: mutable finite terrain source generations

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Base: `dbf280cf0d5090a0218f9e1b4beb52f314a0688a`. Last source/test commit: `870385071f8cf9e299011106123c43f55288b6b2`. Pre-handoff manifest: `dd083a67bdb6750a8d2fbc85f3e286420ff617ee`. At entry 182 commits ahead, 0 behind main.

## Implementation and API

- Optional ModelDraw::sunVsmSourceGeneration becomes part of the exact by-value caster key, independent of geometry/material revisions, RHI handle IDs and global world epoch. Legacy draws retain zero; a tracked source replacement with recycled handles cannot silently reuse old depth.
- The existing TerraWeave TerrainPatchResident assigns a process-local nonreused VSM generation to each successful actual GPU model publication or visual replacement; failed upload/no-op does not change it. Counter exhaustion refuses VSM without breaking the terrain owner. The normal model submission copies the identity into the VSM record. No additional GPU buffers, duplicate terrain geometry or authoritative state.
- TerrainPatchResident::appendSunVsmBounds validates the actual committed rigid visual model and its exact presentation transform. Missing models, derived/cut surfaces and invalid finite origin/bounds refuse. This is not a collision geometry approximation.
- TerrainMutationCoordinator::appendSunVsmResidentBounds requires the entire sorted authored finite cell set, exact resident membership, no pending/deferred edits, ordinary surface route and no grass owner. Never derive the expected set from the current resident neighbourhood. sunVsmPresentationRevision() reuses the existing presentation revision; drawSunVsmFinite checks that revision and repeats the preflight before submitting normal terrain once. Generic terrain/clipmap/grass paths reject unqualified VSM capture. Refusal preserves conventional rendering.
- Keep a stable host world envelope and stable world/alpha certificates across tracked local replacements. If an edit is fully published before the next certified view, changed tile records invalidate their old/new footprints while unchanged tile records retain identity. Large edit overflow, projection changes or a view refused during partial publication can still require full recovery. No claim of local-only invalidation under every streaming condition.
- The new native API is not wired into the composite GameClient or Studio. General partial streaming, dynamic vegetation, planet and derived/clipmap terrain, STRATA page-local raster, deformable casters and production adaptive host integration remain pending.

## Changed paths

- CMakeLists.txt
- engine/render/Renderer3D.h
- engine/render/Renderer3DModels.cpp
- engine/render/SunShadowCasterPages.h
- engine/render/TerraWeaveTerrainPatchRender.h
- engine/world/TerraWeaveTerrainRuntime.h
- tests/render/sun_vsm_caster_roster.cpp
- tests/render/sun_vsm_renderer_casters_gpu.cpp
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agents/terraweave.md
- docs/agent-handoffs/unified-test-runner.md
- skills/visuals/aiverse-lighting/SKILL.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-18.md

## Verification and limitations

- Reviewed original terrain owner publication, replacement, retirement and dirty scheduling, VSM exact record comparisons and existing native test harness. GitHub source writes confirmed. Inspected changed source patches for private local path patterns; no matches.
- CPU fixture adds changed publication identity with same RHI handles and model revisions, requiring only affected domain invalidation. Native fixture adds real TerrainMutationCoordinator two-cell publication, rejection while one cell is absent, settled finite terrain VSM, excavation and republish of one cell, unchanged neighbour generation, local roster difference and stale-publication refusal/recovery.
- **NOT RUN**: C++ compile, sun_vsm_caster_roster, native Metal/Vulkan renderer tests, existing TerraWeave native tests, STRATA/lighting regressions, skill catalog/manifest audit, real captures/Cooper Camden 4096 comparison and merged-tree Mac quick gate. No local repository checkout/build in this API session. Main unchanged. No production readiness or performance claim.

## Next

Implement complete streamed caster support with explicit sun-ray coverage and no false certification of unloaded terrain. Continue page-local STRATA selection, checked deformable/vegetation caster parity and composite GameClient/Studio qualification. Run focused build/CTest and native captures before main.
