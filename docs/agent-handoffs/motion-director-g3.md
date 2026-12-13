# Motion Director — stage G3 handoff (2026-12-12)

Branch `claude/project-thread-jxw6nw`. Evidence on the tree merged with main:
`docs/evidence/motion-director-g3-on-linux.json` (flag ON) and `docs/evidence/motion-director-g3-flag-off-linux.json`
(flag OFF, the default and what CI builds).

## What landed
- `engine/animation/director/ClipBake.h` — sampled poses → Linear clip (changed nodes only, continuous quaternion
  signs), clip → authoring-document clip JSON, key count. The stub provider now uses it.
- `apps/editor/core/MotionDirectorOps.cpp/.h` — compiled and registered only with `-DAIVERSE_MOTION_DIRECTOR=ON`
  (`Workspace.cpp` `#if AIVERSE_MOTION_DIRECTOR`, CMake `target_sources` + compile definition on `aiverse_editor_core`):
  `motion_list`, `motion_create`, `motion_get`, `motion_set`, `motion_undo`, `motion_redo`, `motion_validate`,
  `motion_providers`, `motion_sample`, `motion_generate` (provider on an authoring model's skeleton, per-constraint report,
  `dryRun`, write via `modeling_edit` with `expectedModelRevision`), `motion_retarget` (humanoid via
  `HumanoidRetargeter` or generic via `GenericRetargetMap`, into another model with `expectedRevision`).
- CTest `animation_motion_director_ops` (flag ON only): `tests/animation/motion_director_ops.py` drives the
  `aiverse_modeling` headless CLI (same Workspace registry as Studio and MCP).
- Skill: Motion Director section in `skills/gameplay/aiverse-motionweave/SKILL.md`; area rules updated.

## Tests run (Linux container, Release, GCC)
Flag ON: core + stub tests OK; `motion_director_ops.py` OK (create/get/set with revision conflicts, structural refusal,
validate diagnostics, sample, providers, dry-run constraints met, model-revision conflict, generate into `hero`
(root reaches 1 m at 2 s), `animation_sample` of the new clip, humanoid retarget to a 1.3× rig with prefixed bone names,
generic retarget with aliases, missing clip error, undo/redo, list); `audit_registry.py --feature-manifest`: 11 tools
registered, tools/list == mcp_registry; skills audit strict, numeric and genre guards OK.
Flag OFF: `aiversemcp` builds, `tools/list` has no `motion_*`, registry audit passes.
Mac / Windows / Android, Studio GUI: NOT RUN.

## Readiness

| Subsystem | Status | Remaining |
|---|---|---|
| Curve kernels, root path, sequence document | implemented in source, tested | — |
| MotionProvider interface, registry, stub provider | implemented in source, tested | FullBodyIK option, look-at |
| Clip bake, editor/MCP operations, retarget | implemented in source, tested headless (flag ON) | async jobs for slow/remote providers (G7) |
| Studio sequencer panel | not implemented | G4 |
| Viewport gizmos (InputFlow) | not implemented | G5 |
| GPU twin of the stub frame evaluation | not implemented | G6 |

## Risks
- `motion_generate` runs synchronously; fine for the stub (milliseconds), a learned/remote provider needs the job runner.
- Key budget is the authoring document's 100 000 keys; long sequences on big rigs fail with the document's error.

## Next
G4: Studio panel `motion_director` (tracks, keys, scrub, play, 2D preview with path/targets overlay, generate + report),
shown only when the build has the operations; per-panel op allowlist in `apps/studio-native/StudioTools.h`.
