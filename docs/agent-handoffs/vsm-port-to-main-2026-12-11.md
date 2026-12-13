# Virtual sun shadow maps: port onto main (2026-12-11)

Branch `claude/project-thread-xccao3`. Source: `feature/virtual-sun-shadow-maps`
at c62f29e88, whose history is unrelated to the current main snapshot. Ported as
the tree diff 308fa3748..c62f29e88 (VSM design commit to branch head), not by merge.

## Conflict resolution

- Code: `Renderer3D.{h,cpp}`, `Renderer3DModels.cpp`, `GeometryScene.cpp` keep main's
  STRATA/SPATIUM/markup owners and add the VSM state, resets and fence checks;
  `discardSceneSubmission` keeps main's STRATA lines before the branch's VSM resets
  and its new `discardSceneCpuSubmission` split.
- `GameClient.cpp`: main's debug markup capture plus the branch's VSM revision
  rejection and LENS publication around the same `render` call.
- `TerraWeaveForestScene.h`: main's `visitCellRange` loops plus the branch's
  finite-domain filter.
- `apps/renderbench/Bench.h`: branch `parseSunShadowCascadeSettings` plus the
  MACRO fallback cascade from the previous commit.
- Studio: branch edits to `StudioFpsLightingDocument*` applied to main's renamed
  `StudioActorLightingDocument*`.
- Docs/skills: both sides kept; `feature-policy.json` and `devlog/systems.json`
  merged by key.
- Fixes needed on main: `VirtualShadowHostSettings.h` int narrowing from
  `Json::getInt`; `sun_vsm_caster_roster.cpp` missing `aiverse::` on `gfx`.

## Evidence (Linux, clang)

- Built and ran: sun_vsm_clipmap, sun_vsm_receiver_feedback, sun_vsm_caster_roster,
  sun_vsm_sampling, sun_vsm_depth_atlas: PASS.
- Compiled objects: Renderer3D.cpp, Renderer3DModels.cpp, GeometryScene.cpp.
- Syntax-only: GameClient.cpp, renderbench main.cpp, StudioScene.cpp, Studio lighting
  tests, terraweave_forest_scene_test, sun_vsm_renderer_casters_gpu,
  sun_shadow_cascade_settings.
- NOT RUN: link (container lacks EGL/GLES headers), Metal/Vulkan GPU fixtures,
  Mac quick gate, any image comparison. The branch's own native acceptance was
  also never run.

## Known limits

VSM still refuses MACRO scenes: renderbench `sunVsmSourceEligible` rejects
`macroMode`, `modelWindRig` and others, and model receivers exclude MACRO tile,
checked, surface-ray and applied MACRO materials. The soil/grass scene therefore
keeps the conventional near map + fallback cascade until a MACRO receiver stage lands.
