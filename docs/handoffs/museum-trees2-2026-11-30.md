# Museum trees 2: continuous growth, natural snag, age-dependent bark/leaves — handoff 2026-11-30

Branch `museum/trees2` (base `origin/museum/windows-assets` ffbbe8d99), worktree `/home/claude/wt-trees2`.

## Owner report (Windows/Vulkan museum, atrium oak, bottom growth bar)
1. Growth must be smooth: the bar switched between 28 separately generated trees.
2. Сухостой looked like the letter "Г" (trunk + one horizontal limb).
3. Bark/leaf texture never changed with age.
Plus: colliders must follow the current age.

## Cause
- `WalkTree` generated each age with `treeProfileAtGrowth` (different primary/secondary/tertiary counts
  and heights per age -> different skeletons) and swapped the nearest one: topology changed between steps.
- `senescentTree` removed every limb within 300 permille after its loss time and all depth >= 2 wood,
  so at deadwood 1000 almost only the trunk and a stub remained.
- Only one material tint per step; no per-branch/per-leaf variation, no bark surface change.

## Changes (engine, every project — NO GENRE SPLIT)
Commits: 760dccbfd (engine + test), 78ac0858a (walk tree, docs), this handoff (see `git log`).
- `engine/world/TerraWeaveArborLife.h` (new): `ArborLifeState`, `arborLifeStateAt(preset, env)` (same ecology
  clock: plantAppearance / treeCanopyAtGrowth / treeDeadwoodAtAge), `planArborLife(profile, seed)` (mature
  skeleton = topology for the whole life; birth/growth/shed schedules per branch), `arborGrowthView(plan,
  state)`, `arborBarkSurface(state)`, `arborLifeKeyAges(env, maxAge, count)`, tint headroom constants.
- `engine/world/TerraWeaveArborMesh.h`: `ArborGrowthView`, `buildArborGrowthMesh` (fixed layout: nothing
  skipped by age; visible part of each mature curve; explicit radii; leaf position/scale; bark tints + moss on
  upward bark; leaf tints; snapped ends close into jagged splinters). `ArborVertex::color` (white default).
  `buildArborMesh` is unchanged in output (same impl, no view).
- `engine/world/TerraWeaveTreeLimbColliders.h`: `treeLimbCapsules(const ArborGrowthView&, mesh, settings)`.
- `engine/render/TerraWeaveModelAdapter.h`: `arbor_model_detail::{addArborMaterials, arborTierSettings,
  appendArborTier, finishArborModel}` extracted from `makeArborModel` (same output) and reused.
- `engine/render/TerraWeaveArborLifeModel.h` (new): `makeArborLifeKeys` (3 LOD tiers, 32-byte packed keys,
  union bounds, throws if any key's topology differs), `blendArborLifeKeys` (piecewise linear: position,
  normal, tangent, uv, tint), `ArborLifeResident` (upload once, Dynamic + discardOnUpdate VB, rewrite only
  when the age changes; checks no geometry pool / material-batch remap).
- `apps/renderbench/WalkTree.h`: life model instead of 28 swapped meshes; borrowed exported bark/leaf
  textures with tint headroom and vertexColors; per-frame blend; bark normalScale/roughness/AO and leaf
  roughness per age; Box3D capsules from the exact current pose (<= 5 rebuilds/s while playing/dragging,
  exact when at rest). Same keys (T, [ ]) and bar API; JSON `walk.tree.keys` (default 44).
- `tools/renderbench/museum_terra.py`: `"keys": 44` instead of `"steps": 28`.
- Docs: `docs/agents/terraweave.md` stage log, `skills/world/aiverse-terra-vegetation/SKILL.md`.

## Life model (oak, museum clock: mature 100, lifespan 400, max 500 ticks)
- Growth: the seedling is the lowest part of the mature trunk; the leader extends past every later limb;
  a branch is born when its parent's tip passes the attachment point and extends its tip along its own
  mature curve (limbs ~0.85 of the raw growth span, twigs faster); girth grows; leaves sprout with their twig.
  Maturity 1000 gives exactly the mature tree (test: growth mesh == buildArborMesh, 0.0000 cm).
- Aging (75-100% lifespan): every leaf turns yellow -> brown at its own time and the first to turn drop first.
- Death (deadwood 0..1000 = 85..125% lifespan): fine twigs, then shoots (55% shed, others short stubs), then
  scaffold limbs snap (low shaded ones self-prune, ~28% short stubs, the rest keep 45-85%), trunk top breaks
  last at 70-84% of its height; nothing ever hangs beyond a parent's break. Bark per branch: young olive-grey,
  brown, darker when old, silver-grey when dead, moss on upward bark of old trees.

## Tests really run
Linux cloud (clang 18, Release, `/home/claude/build-trees2`), before the build rule changed:
- `aiverse_terraweave_tree_life_test` exit 0 (commit 760dccbfd + later tuning in 78ac0858a):
  mature growth view vs mature mesh 19707 vertices, max difference 0.0000 cm; 44 keys x 33840 vertices,
  84222 indices, one topology, 45.4 MB keys; deterministic (same seed -> identical keys);
  max vertex move per 0.25-tick sub-step 0.089 m (adjacent keys up to 3.9 m apart in the trunk-break window,
  blended linearly), exact pose max branch-tip move 0.465 m per tick; growth monotonic (age 6: 8/221
  branches started, 100: 221/221); snag: trunk 76%, 12 scaffold limbs remain, 12 longer than 1.5 m in 7 of 8
  directions; leaf tints at age 350: 228 yellow/brown, 55 still green of 440; trunk bark blue multiplier young
  0.86, mature 1.00, dead 1.62 (before the dead tint was made greyer); colliders 9/71/181/178/141/118 capsules
  at ages 3/30/100/380/450/500, all on visible wood.
- CPU preview of LOD0 (python rasterizer over dumped meshes; not a renderer):
  `docs/evidence/museum-trees2-20261130/cpu-preview-life.png`.
- Mac build queue job `trees-1` (renderbench + tests + Metal captures): see "Mac results" below.

## Not done / limits
- Growth views are natural broadleaf only (conifer sprays not wired).
- Linear key blending between keys ~10 ticks apart during the trunk break: continuous but the break reads as
  a quick shrink, not a falling piece (no fallen-limb physics).
- Wind on the walk tree: still static. Feature manifest/roadmap not created (museum branch, coordinator).

## Stage 2 (2026-11-30, second agent): review, AO-flag fix, pushes, Mac job prepared
- Reviewed 760dccbfd / 78ac0858a against the owner's three complaints: one topology for the whole
  life (keys throw on any layout difference), per-frame blend into one Dynamic VB, snag with 12 scaffold
  stubs in 7 of 8 directions (no "Г"), per-branch/per-leaf tints + `arborBarkSurface` per age.
- Fix (commit after fc65d210f, see `git log`): `WalkTree` enabled vertexColors on the borrowed exported
  materials but left `vertexOcclusion`/`backOcclusion` from the asset's MeshOcclusion bake, so the shader
  would have read the age tint as AO (back faces: tint red as AO). Cleared for the life model.
- `WalkHost`: optional `walk.pitchDegrees` (initial look pitch; default 0 = unchanged) for tree captures.
- Branch was never pushed before (the earlier "Mac job trees-1" could not have built it). Now pushed to
  `museum/trees2` and `museum/windows-trees` (Windows CI compile check).
- Evidence (cloud, no new build): re-ran the previous agent's `/home/claude/build-trees2/aiverse_terraweave_tree_life_test`
  binary (built 10:12 MSK, i.e. before the 78ac0858a tint tweak): exit 0, same numbers as above, dead trunk
  bark blue multiplier 1.98. clang++ -fsyntax-only of apps/renderbench/main.cpp (walk + physics defines) and
  tests/terraweave_tree_life_test.cpp: no errors.
- Mac job `trees2-1.job` (in /mnt/user-data/outputs): builds renderbench + 3 tree tests, runs them, renders
  8 stage stills (ages 6/25/55/100/320/380/440/500) from the walk start with pitch 17, two smooth sequences
  (growth 30..35 step 0.5, death 455..465 step 1) with a per-step pixel-change metric, walk autopilot to hall 2
  and a probe walking into the trunk at ages 100 and 500. Not yet submitted: the Mac was not connected.
- Open: sprout stage is large (size floor 25% from shared `plantAppearance`; age 6 ≈ 2.3 m at museum
  scale 0.58); no bark-peel geometry (dead bark = silver-grey tint + rough/deep normal); trunk-top break
  blends linearly over ~10 ticks (reads as a fast shrink).
- Windows CI: run 46380156590 on `museum/windows-trees` at aa1fcc1bb — completed success
  (`aiverse_renderbench.exe` built with MSVC; only C4456/C4244 shadowing/conversion warnings in
  TerraWeaveArborMesh.h:398/516/527 and TerraWeaveModelAdapter.h:235). Compile check only, nothing run.
- Next: when `get_device_info` shows mac-studio-local, copy `/mnt/user-data/outputs/trees2-1.job` to
  `$BUILD_VOLUME/aiverse-buildq/req/trees2-1.job`, read `done/trees2-1.{status,log}`, stage and inspect
  `<BD>-run/strip-stages.png`, `strip-grow.png`, `strip-die.png`, `shots/probe-*.png`.
