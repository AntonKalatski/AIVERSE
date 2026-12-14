# Modeling: moving parts and joints (4.1.0, roadmap studio/modeling-joints)

Branch `claude/project-thread-uwgpyk`. Stage 1 commit `f090bb74` (code, docs, frames), evidence commit `34d52801`, merged with main and retested at `c19fbbc8` (32/32, `docs/evidence/modeling-joints-s1-merged-c19fbbc8.json`).

## What
- `libraries/include/aiverselib/modeling/Joints.h`, `libraries/modeling/Joints.cpp`: node key `joint {type hinge|slider|ball|fixed,
  axis, pivot (parent space), limits, cone, value, physics}`; `applyJoints` runs in `build()` after parameters resolve and bakes
  joint(value)·TRS into the node; clip channels `path:"joint"` expand into rotation/translation keys (hinge/ball subdivided to
  5 degrees, step kept). `jointList`, `setJoint` (pivotWorld/axisWorld converted to parent space), `setJointValues` (clamps,
  writes a bound parameter), `jointClip`, `jointPhysics` (World bodies per rigid group + joints, radians/metres), `jointSweep`.
- `JointSweep.h` (CPU reference, header only) + `GpuJointSweep.h` (twin, catalog `modeling.joint_sweep`, Tolerance);
  `modeling.joints` Exempt (control code). Fixture `tests/render/compute_gpu_modeling_joints_fixture.h`.
- `engine/physics/JointJson.h`: one joint parser for `World` and `Scene` (distance, hinge, slider, ball, fixed; pivot, world
  axis, value, limits, motor, spring, cone, twist, collide). `World::joints()`, `World::jointValue(i)` (from body poses, valid
  after restore). Old scenes unchanged (no axis = body-local Z; hinge limits accept ±3.1416 as before).
- MCP (`apps/editor/core/ModelingOps.cpp`, allowlisted in `apps/studio-native/StudioTools.h`): `modeling_joints`,
  `modeling_joint_set`, `modeling_joint_pose`, `modeling_joint_clip`, `modeling_joint_physics`, `modeling_joint_sweep`.
- Studio: `apps/studio-web/src/panels/ModelingJointsPanel.tsx` in the Workbench (sliders save one revision on release; range
  slider is widget editing, not an InputFlow action). Pick now keeps `position` for Pivot at picked point.
- Example `examples/modeling/scripts/chest.lua`; docs `docs/modeling.md` (Moving parts and joints), `docs/physics.md`,
  `docs/compute-gpu.md`; skill `skills/visuals/aiverse-modeling/SKILL.md`.
- Capture harness `tools/modeling/capture_joints_panel.mjs` (Chromium + real `aiverse_modeling` CLI; preview mapped to
  `modeling_view` CPU render because `modeling_preview` needs the editor).

## Tests (real runs)
- `docs/evidence/modeling-joints-s1-merged-c19fbbc8.json`: ctest 32/32 PASS (modeling_*, model_inspector, surface_proxy,
  physics_runtime, physics_scene, compute_twin_catalog, numeric_mode*, compute_gpu_vulkan, compute_gpu_gles), Linux, built with
  `-DAIVERSE_ENABLE_PHYSICS=ON -DAIVERSE_BUILD_TESTS=ON`.
- `docs/evidence/modeling-joints-s1-web-a7c0992f.json`: studio-web typecheck PASS.
- Not run: Mac quick gate, Metal twin, Mac Studio WebView, Windows.

## Gotchas
- Sweep tests surface grid points (spacing default diagonal/32), not only vertices: flush box faces have no vertex inside
  the other part. Touching (distance <= tolerance) is not penetration; the hinge line always touches.
- Box3D revolute angle 0 = joint value 0: frame B is turned by the scene `value`, slider anchor A moved by it.
- Prismatic axis in Box3D is frame X (the header comment says z).

## Next
Mac quick gate + Metal fixture via coordinator; optional: sphere/capsule fits per group, sweep for ball joints, runtime
helper that writes World::jointValue back into a posed model each tick.

## Mac follow-up (2026-12-14)

Mac live check of the joints panel on `3d7b0f36` passed (chest: 4 joints, Check range, slider, clip `lid_open`).
Two Studio fixes from that check: the package catalog Models list now refreshes when a modeling op adds models or
packs (`studio:modeling-changed` from `bridge.ts`, plus window focus), and the Graph/Workbench switch marks the active
mode as primary with `aria-pressed` instead of disabling it. Evidence: studio-web typecheck, `npm run test:bridge`
(20/20), `vite build` pass on Linux. Next: Mac recheck of both.
