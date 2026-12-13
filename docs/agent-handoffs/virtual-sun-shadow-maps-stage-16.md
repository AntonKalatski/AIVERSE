# Virtual sun shadow maps — Stage 16: rigid motion and finite Earthworks tile sources

Date: 2026-12-06. Branch: `feature/virtual-sun-shadow-maps`. Base: `6a577b0a72662e0561df20c9624098aee7ecb2d4`. Last source/test commit: `b4297e7d4ea522d19bb7187e797718506cf59e0e`. Pre-handoff manifest: `712cf8df79d576987f702acf7576d3a2df932d3f`. At entry 154 commits ahead, 0 behind main.

## Implementation and API

- New shared `SunShadowRigidPose.h` computes exact conservative world bounds of the actual rigid model-node primitive set using the supplied pose matrices and the existing finite envelope builder. Reject wrong pose shape, nonfinite/out-of-domain transforms, skin/morph/deformable geometry, geometry substitution/BSP/portable aliases and invalid model revisions. No duplicate animation evaluator, GPU resources or ECS state.
- Resident additional animated Renderbench models may author `sunVsmMotionBounds: {"min":[x,y,z],"max":[x,y,z]}` (world coordinates in metres). Strictly parse finite ordered bounds. Require non-instanced rigid animation, no detail grids/ribbons/node overrides and current actual pose completely contained in the authored envelope. Use the existing animation evaluator before the VSM request, then the same current matrices in ordinary draw. Keep immutable model resource/world/alpha generations as in the previous reference host. Animated casters are dynamic; static casters retain their VSM-only static classification. Stable envelope avoids projection changes caused solely by motion within it. Existing roster compares exact old/new node transforms and invalidates affected pages. Out-of-envelope pose refuses the view, not the ordinary draw. No animated GI-caster route (e.g. use bake:false for a rigid animated benchmark model).
- Extend the existing TerraWeave BenchTerra owner: track expected finite Earthworks tile square count from its authored extent/cell settings. Admit only complete published/uploaded ordinary rigid tiles, no missing bake results, no outstanding tile job, no forest, Horizon or graph ground material owner, and actual landscape visibility. Use exact tile source transforms and model bounds; static classification applies only to VSM. Recheck at actual draw, reject incomplete captures; no extra terrain generation or rendering submission. This is finite tile-only reference support, not general terrain streaming, mutable terrain, planets, forest or Horizon.
- Scope the existing direct model policy (LOD/MDI/GPU-authored off) to each eligible benchmark view, restoring prior settings on exit or early request refusal. This allows asynchronously published tile sets to qualify after startup. Ordinary terrain visibility remains evaluated at submission. Reports add static/dynamic caster and dirty-region counters. Existing finite bounds, page budgets, conventional fallback and frame fences remain unchanged.
- Production composite game/Studio certification, skinned/morph/STRATA caster rasterization and live adaptive game activation remain unfinished.

## Changed paths

- engine/render/SunShadowRigidPose.h
- apps/renderbench/SceneAssets.h
- apps/renderbench/Bench.h
- apps/renderbench/BenchTerra.h
- tests/render/sun_vsm_caster_roster.cpp
- tests/render/sun_vsm_renderer_casters_gpu.cpp
- docs/features/virtual-sun-shadow-maps.json
- docs/agents/lighting.md
- docs/agent-handoffs/unified-test-runner.md
- skills/visuals/aiverse-lighting/SKILL.md
- docs/agent-handoffs/virtual-sun-shadow-maps-stage-16.md

## Verification and limitations

- Reviewed existing ModelDraw rigid node capture, shared animation evaluation, Earthworks tile bake/upload/draw ownership, exact caster invalidation and reference host policy. Source commits confirmed through GitHub.
- CPU regression source covers multi-node rigid pose bounds, motion outside the authored envelope, wrong pose shape and skin/morph refusal. Native fixture adds equivalent world/node transform replay followed by dynamic node movement, split-domain invalidation and static reuse.
- **NOT RUN**: C++ compile, `sun_vsm_caster_roster`, Metal/Vulkan renderer tests, finite Earthworks benchmark/partial upload recovery, real rigid animation A/B, previous VSM/lighting tests, skill catalog/manifest audit, Cooper Camden 4096 comparison or merged-tree Mac quick gate. No local repository checkout/build in this API session. No claim of production readiness or measured performance. Main unchanged.

## Next

Extend exact owner contracts to dynamic terrain edits and bounded streamed terrain source coverage; add native STRATA and deformable caster parity rather than inferring geometry from camera-selected packets. Wire qualified GameClient and Studio views and existing QualityGovernor only after complete source proof. Execute CPU/GPU gates and captures before main.
