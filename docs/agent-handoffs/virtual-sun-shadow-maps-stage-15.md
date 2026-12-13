# Virtual sun shadow maps — Stage 15: resident source ownership and independent envelope

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Base: `c85fe049283e4ac3d148f75673cd4e4015436aeb`. Last source/test commit: `7759b842355eb17ae734b0c6f02e9f8c5e1a58a6`. Pre-handoff manifest: `40ceffede42fa140c6011439e16cadf6f1b68cbd`. At entry 123 commits ahead, 0 behind main.

## Implementation and API

- Shared `SunVsmEnvelopeBuilder`: conservative transformed AABB union, affine finite matrices, finite-world limit, 65536 instance cap, centimetre rounding margin and sticky failure. Caller must enumerate all actual source owners. A valid envelope alone is not a completeness or lifetime certificate.
- `Renderer3D::setSunVsmSourceBounds(lo,hi)` supplies a view-local envelope before a VSM request, independently of conventional cascade fitting. A successful request snapshots it; feedback and exact roster use the same bounds. Old callers inherit conventional bounds as before. Scene begin/discard and teardown reset the override.
- `wantsSunVsmCasterSources()` and `rejectSunVsmCasterSource()` expose explicit upstream incomplete-source refusal. A refused capture cannot publish a partially valid atlas and does not suppress normal draws. New `ModelDraw::sunVsmStaticCaster` is used only for the VSM roster classification and avoids changing ordinary batching/LOD flags.
- Renderbench extends its immutable native reference route from one model to all resident ordinary additional models/instances and a qualified ordinary GeometryScene. Check authored instance/asset counts, import warnings, finite bounds, residency and independent provider exclusions. Reuse actual normal submission once, before renderer camera culling; mark VSM-only static classification. Report source instance count. Keep direct CPU draw policy, fixed authored job cap and ordinary shadow fitting. Camera-dependent ribbons/detail grids, animated, streamed, STRATA/HLOD/proxy, graph and other previously refused domains stay conventional. Exact renderer caster/material and receiver checks still apply.
- GeometryScene exposes `appendSunVsmResidentBounds` for the complete original rigid non-proxy instance set; its draw refuses incomplete/unqualified captures, including translated/exact-placed sources until those paths have explicit envelope certification. Does not replace STRATA or HLOD selection.
- WorldScene exposes `appendSunVsmResidentBounds` using its existing complete all-manifest-resident rigid source proof (max 1024 primitives). Regional AO proof is insufficient for sun rays; partial residency or optional independent providers (forest, horizon, replacement terrain, buildings, water etc.) refuse. The source transform matches ordinary draw. Host remains responsible for resource/alpha epochs and all other domains. No new loading or streaming system.
- Composite GameView explicitly refuses accidental VSM capture while terrain/actor/FX owners remain uncertified. Existing game visibility/fog semantics are unchanged. This is additional safety and reference-host integration, not general GameClient activation or live Studio support.

## Changed paths

- apps/renderbench/Bench.h
- apps/renderbench/ModelInstances.h
- apps/renderbench/SceneAssets.h
- engine/render/GeometryScene.cpp
- engine/render/GeometryScene.h
- engine/render/Renderer3D.cpp
- engine/render/Renderer3D.h
- engine/render/Renderer3DModels.cpp
- engine/render/SunShadowProjection.h
- engine/view/game/GameView.cpp
- engine/world/WorldScene.cpp
- engine/world/WorldScene.h
- tests/render/sun_vsm_receiver_feedback.cpp
- tests/render/sun_vsm_renderer_casters_gpu.cpp
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agent-handoffs/unified-test-runner.md
- skills/visuals/aiverse-lighting/SKILL.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-15.md

## Verification and limitations

- Reviewed original source submission, resident proof, frame ordering, fallback, model flags and geometry routes in the branch. Source changes committed through GitHub.
- CPU fixture adds transformed envelope/negative scale/invalid transform and capacity checks. Native renderer fixture adds actual prepared resident GeometryScene with near and offscreen instances, original conventional bounds unchanged, complete static roster, upstream refusal and recovery. No execution of these fixtures here.
- **NOT RUN**: C++ compile, `sun_vsm_receiver_feedback`, native Metal/Vulkan renderer tests, multi-model Renderbench A/B, WorldScene streaming regression, previous VSM/lighting suites, skill catalog/manifest audit, Cooper Camden 4096 comparison, merged-tree Mac quick gate. No repository checkout/build in this API session. Main unchanged. No production readiness or performance claim.

## Next

Certify dynamic and nonresident source ownership explicitly: terrain revision and complete receiver/caster envelope, ordinary entity submission without leaking hidden game state, resource epochs and frame-local dynamic geometry. Then wire qualified native game/Studio host and existing QualityGovernor, with explicit denial reasons for unsupported domains. STRATA and deformable caster parity still require separate native implementation and acceptance. Complete CPU/native gates before main.
