# FUR · 2026-12-13

Branch `feature/aiv20261213_fur`, Studio modeling, base `e24d90f47be08c2ac6d701f2fe55a1088773a167`.
Scope in docs/features/modeling-fur.json. Reuse geometry modifiers, face selection, document revisions, material UVs and GLB export. Aim for bounded opaque geometry, a low-cost mobile option and a CPU reference with shared RHI parity. No simulation or VIVID edits.
Tests NOT RUN at planning. Check density, seed, selection, cost ceilings and appearance before integration.

Plan commit cb390eba3be56f8a4a4117a8ca41b21132fee2eb changed docs/devlog/systems.json, docs/devlog/live/site.json, docs/agents/feature-policy.json, docs/features/modeling-fur.json and this handoff. Site feed regenerated. No code or asset changes. CI NOT RUN.
Owner clarification: prefilter the undercoat and draw only sparse physical tufts. Use node.fur, material copies and native mesh LODs, with no transparent shells. Next implement the offline bake and mobile geometry budgets.

## 2026-12-13 · Opaque coat prototype

Implementation 9f3c05e9034467a2e6d3083d34427ea7d0916d36 on `feature/aiv20261213_fur`.
Exact file list in `docs/features/modeling-fur.json`. Core paths are
`libraries/include/aiverselib/modeling/{Fur,GpuFur}.h`, `libraries/modeling/{Document,MeshOps,TextureBake}.cpp`,
`libraries/modeling/FurBuild.h`, `engine/compute/ComputeTwinCatalog.h` and the Modeling workbench.
The optional version 1 node.fur field is consumed by modeling::build and exported to standard opaque GLB
primitives with native LOD metadata. No renderer, simulation, save, input or skinning change.
Four styles, graded growth, one document tile cache, opaque three-triangle tufts and prefix LODs.
No presence of fur means the original path. Tufted nodes replace document decimation by default.
The existing estimatedDraws report counts stored meshes including LODs. Do not treat it as submitted draws.

Verification on Mac is recorded in `docs/evidence/modeling-fur-mac.json` and its log.
- Debug build of aiverse_modeling_texture_bake_tests, aiverse_modeling_mesh_ops_tests, aiversemcp
  and aiverse_modeling_fur_frame. The first frame build missed a newly generated target and then
  its include path. Linking the frame to aiverse_headless_model_frame resolved this. Rebuild passed.
- `./run-tests.sh --no-build --build-dir "$B" --filter "^(modeling_fur|modeling_fur_mcp|modeling_mesh_ops|compute_twin_catalog)$"` passed 4/4.
  The dedicated --fur run passed 16931 assertions. Short example build took 55 ms on this host
  (authoring only, 1024 tufts, two 256² maps, GLB 1145760 bytes). The sphere adds 6144, 1536 or 0
  triangles at successive LODs. Triangle counts do not measure actual overdraw.
- Release `ctest -R "^compute_gpu_metal$" -V` passed. Maximum absolute error 2.96831e-05 on
  69632 texels, tolerance 0.002. The shared compute code was exercised on Metal only.
- Set AIVERSE_MODELING_DUMP_DIR to an external output folder when running the fixture with --fur,
  then run aiverse_modeling_fur_frame on each exported natural, spotted and wavy GLB with a PNG output.
  The three captures use the CPU renderer with a tighter sphere camera and 3×3 supersampling.
  This renderer shows the color map and vertex lighting only. Images are under
  `docs/devlog/media/2026-12-13-studio-fur/`. The user supplied reference images were not imported.
- `python3 tools/skills/catalog.py check`, `python3 tools/skills/audit.py --strict`,
  `python3 tests/skills/audit_test.py`, layer check, compute catalog and site check passed.
  The skill audit now recognizes a range registering modeling_undo and modeling_redo.
  See `docs/handoff/studio-html5/modeling-fur.md` for remaining Studio test failures.
- CI, merged-tree Mac quick, Android, GLES, Vulkan, native Studio and web demo NOT RUN.
  Local prototype only. No publication or merge. Worktree attachment was rejected by the desktop
  app despite Git verifying the linked checkout. Continue on the branch named above.

Next compare undercoat-only and 384 split tufts on a midrange Android device at matched framing,
including GPU time, pixel cost, memory, transitions and grazing angles. Check the LOD extension
in the real runtime. Mask UV convergence, soften the sparse rim and verify normal mapping before
sign-off. The current gradient follows one UV axis. An articulated animal would need skin weights
and a grooming field. No claim of realistic wolf or bear parity.

## 2026-12-13 · Reference review and next iteration

Review of 9f3c05e9034467a2e6d3083d34427ea7d0916d36 identified a converging pole, dark holes, unbroken streaks and a coarse rim. Next revise fiber separation and silhouette without introducing transparent shells. Compare from the same headless camera and repeat parity checks.
After the first handoff a temporary standalone GLES pbuffer benchmark on Adreno 610 rendered the 4960 triangle sphere at 640 pixels in a 768² buffer. Median of 12 batches of 32 glFinish-synchronized draws, clear included. Color only, 3.55 ms for the base and 3.62 ms with 384 tufts. Color plus normals, 3.77 ms for the base and 4.13 ms with 2048 tufts. These measurements cover the first asset only and are not gameplay frame times. Temporary files on the device removed.

The requested acceptance subject is now a full-body brown bear. Author an original rigid walking pose with loft geometry and regional fur. Use exported GLB frames for subsequent visual decisions and keep the sphere for regression coverage.
The assembled loft study exposed seams at the shoulder and hip. Replace the study with a continuous sculpt, carrying ordinary normals, texture coordinates and painted color through mesh document input. This is vertex data import. Keep modeling::build and native GLB as the owners.

## 2026-12-13 · Brown bear

Branch `feature/aiv20261213_fur`, implementation `4d1c9329abeb66d02253aa97cc3ea26453523ddd`.
See `docs/features/modeling-fur.json` for the file list and `docs/modeling.md` for reproduction.
The continuous original sculpt in `examples/modeling/fur-bear.json` is a static pose with nine
painted coat regions. It includes no reference image data. Mesh input in Geometry.cpp now accepts
UVs, normals and linear RGB. Document.cpp and TextureBake.cpp handle pigment and signed fade.
Fur.h and GpuFur.h vary locks and grain together. MeshOps.cpp distributes the three long-coat
triangles independently and faces them outward. See tests/modeling/fur.inc and fur_frame.cpp.
The independent roots trade a higher vertex count for less regular clumping at equal triangle count.

Mac results in `docs/evidence/modeling-fur-bear-mac.json` and its log. Rebuilt focused debug
targets and the release compute fixture. The --fur test passed 16975 assertions. The four tests
from stage one passed again. Metal passed with max absolute error 3.31998e-05 on 69632 texels
against tolerance 0.002. Skill checks, compute catalog and site check passed. The headless camera
uses a projected planar shadow for comparison. The Metal viewer showed 31 draw calls with ground
and shadows after grouping details by material. Its per-node LOD report showed 58841 main triangles.
Use `aiverse_modelview BrownBear.glb --pitch 7 --yaw 0 --distance 3.8 --native --keep-ground --quality high --shadows high --lod-report --lod-fade 0`.
Frames in `docs/devlog/media/2026-12-13-studio-fur/` replace the earlier sphere captures.

Standalone Adreno 610 GLES pbuffer experiment, raw samples in
`docs/evidence/modeling-fur-bear-android.log.txt`. A temporary fixture read the exported triangle
prefixes, position, normal, UV, tangent, pigment and both 512² maps. Depth and backface culling,
15 draws, simple directional lighting, no MSAA or shadows, 768² buffer. For each size and level,
20 warmup draws of the model, then 12 interleaved batches of 32 renders with slight yaw changes.
Samples are milliseconds per render including clear and glFinish. Sizes are nominal pixel spans
for 2.5 model units. Median results follow.

| Level | Triangles | 288 | 640 |
| --- | ---: | ---: | ---: |
| 0 full | 59731 | 6.16 | 7.83 |
| 1 quarter | 42541 | 4.38 | 5.71 |
| 2 undercoat | 36832 | 3.84 | 4.92 |

Device files removed and directory absence checked. These are isolated wall times with synchronization.
They do not measure overdraw or in-game GPU time. The fixture was temporary. To reproduce the mobile
asset set each coat node's tufts to floor(tufts/4) and node lod to false before export.
BrownBearMobile.glb is 3924264 bytes. Its vertex attributes and indices matched level 1 byte for byte.

Next soften the shoulder and face UV transitions, refine the lifted toes, test aliasing in motion
and measure overdraw and memory in the Android engine. No rig, animation or skin support. Vulkan,
native Studio walkthrough, Android engine, browser demo, CI and merged-tree Mac quick NOT RUN.
Local stage only. No publication or main integration. See docs/handoff/studio-html5/modeling-fur-bear.md.

## 2026-12-13 · Reference pass

Following 4d1c9329abeb66d02253aa97cc3ea26453523ddd, revise the static bear example with a heavier muzzle, separate toes, bent wrist and smoother regional grooming. Inspect the surface before fur and compare full, mobile and undercoat exports. No engine feature change planned. New checks pending.
User added a high-detail PC LOD0 for both the sculpt and FUR. Provide a separate native modeling example with denser regional tips and a lighter mobile export. Reuse the current per-node budgets and GLB levels.

## 2026-12-13 · PC LOD0 and revised mobile bear

Branch `feature/aiv20261213_fur`, implementation `ee05947f34c341bd05cf27f697e1c2e01d0bf4b5`.
See `docs/features/modeling-fur.json` for the file list. The sculpt and groom are authored
assets in `examples/modeling/fur-bear.json` and `examples/modeling/fur-bear-pc.json`.
Changes include eyelids, recessed nostrils, pigmented nasal pad, tilted ears, revised folded
wrist, separate toes, repositioned nails and new UV flow across the brow. The high-detail
asset uses 26 patches. It has 97330 surface triangles and 140700 / 35154 / 0 additional tip
triangles with 476364 stored vertices. At a distance each patch drops tips using native
mesh LODs. This does not simplify the PC sculpt or load a different asset. Load the smaller
asset for mobile. No changes to the runtime, Studio, input, materials API or simulation.

Reproduction in `docs/modeling.md`. Build aiverse_modeling_texture_bake_tests and
aiverse_modeling_fur_frame. The --fur export with AIVERSE_MODELING_DUMP_DIR passed 18497
checks. Standalone BrownBearMobile.glb has 42078 triangles, 3809188 bytes and no PC geometry.
BrownBearPC.glb has 49787628 bytes. The preview helper and final exporter agreed on all
binary buffer views. The final exporter also tagged noseDetail with a separate painted
material. The packed Android buffers matched byte for byte. Media in
`docs/devlog/media/2026-12-13-studio-fur/` use final exports. The headless fixture
`tests/modeling/fur_frame.cpp` uses a fixed studio angle, planar shadow, CPU 3×3 filtering
and optional muzzle framing. The native Metal viewer at pitch 6, yaw 0, distance 3.98,
high quality and shadows, ground enabled and LOD fade 0 reported 238030 main and 238030
shadow triangles and displayed 65 draw calls. Fine fibers alias at this resolution.

`docs/evidence/modeling-fur-lod-android.log.txt` records the same temporary GLES protocol
as the preceding stage with the updated model yaw. At nominal size 640 the three levels of
the lighter model took 7.48 / 5.57 / 4.86 ms. At 288 they took 6.06 / 4.23 / 3.65 ms.
No game scene, shadows or MSAA. Removed temporary device files and verified directory absence.
No PC timing claim. Mac checks and commands in `docs/evidence/modeling-fur-lod-mac.json`
and its log. Four focused tests and release compute_gpu_metal passed. The previous Studio
issues remain open. No rig, animation, in-game Android test, CI, merged-tree Mac quick,
publish or merge. Next test motion aliasing with native AA and soften shoulder flow at the
arm boundary. The PC file trades extra draws and memory for a denser outline.

## 2026-12-13 · Subpixel coat review

After ee05947f34c341bd05cf27f697e1c2e01d0bf4b5, address grain on the PC coat, soften the face and compare real Metal captures. The 97330 triangle undercoat is clean. Disabling shadow casting still shows grain on 238030 triangles. Inspect tip orientation, colour and footprint at native size. Use existing opt-in PRISMA integer raster sampling in the model viewer to integrate the subpixel contour. Preserve the lighter asset and default viewer path. Focused checks pending.

### 2026-12-13 · PC response and muzzle

Implementation `634edba7b2411ce1120dffed2dc4385b19c34a9e` on `feature/aiv20261213_fur`.
The PC asset in `examples/modeling/fur-bear-pc.json` has a narrower bridge, raised eye
sockets, revised eyelids, ears, cheeks and nasal pad. Authored growth, pigment and
softness vary by region. The optional unit field `fur.softness` in
`libraries/modeling/{Document,TextureBake,MeshOps}.cpp` changes normals, colour and
the sampling footprint on split blades. It does not change the texture bake,
positions or topology by itself. Default zero. Existing baked tile CPU/GPU contract
unchanged. Studio Web, MCP and modeling skill expose the control. See
`docs/features/modeling-fur.json` for the full file list and `docs/modeling.md`
for reproduction. Viewer handoff in `docs/handoffs/prisma-stage-modelview-fur.md`.

The export run with AIVERSE_MODELING_DUMP_DIR passed 18572 checks. BrownBearPC.glb
is 49788620 bytes with 476369 stored vertices and 97330 + 140700 / 35154 / 0 triangles.
It matches the preview export byte for byte. BrownBearMobile.glb matches the previous
mobile export byte for byte. No Android run in this stage. Headless CPU 3×3 full and
portrait plus native Metal and Metal 4×4 frames are in
`docs/devlog/media/2026-12-13-studio-fur/`. Metal captures used the same 1280×720
viewer, high quality and shadow settings, 10 frames with the camera in docs/modeling.md.
Verified 238030 triangles for both main and shadow passes at each rate.

Diagnostic on RGB8 PPM captures, origin at top left. For each half-open rectangle
(615,181,698,237), (487,241,557,298), (554,316,632,378), (835,431,872,467),
exclude its one-pixel border. Compute Y = .2126R + .7152G + .0722B, subtract the mean
of the four adjacent cardinal pixels and pool residuals. Below are their RMS and
the count with absolute residual above 32. The baseline uses the previous PC
GLB rendered again with the same viewer. Real texture also contributes to the count.

| Frame | RMS | Count |
| --- | ---: | ---: |
| Previous native | 14.25 | 595 |
| Current native | 9.21 | 114 |
| Current HDR 2×2 | 6.98 | 18 |
| Current HDR 4×4 | 6.37 | 4 |

An early test name collision was fixed by renaming the local blade spec. Discarded
two early captures with missing assets and a colour study with clipped reds. Replaced
the obsolete preview helper that rejected softness with the rebuilt helper. Stopped
an unnecessary full release compositor rebuild and used the compatible debug tree.
Focused checks and Metal results in `docs/evidence/modeling-fur-soft-mac.json` and
the sibling log. Studio Web typecheck and Vite build passed with a chunk size warning.
Earlier Studio suite failures remain open. No rig, moving-camera acceptance, native
Studio review, merged-tree Mac quick, main integration or publication. Next check
the shoulder parting and silhouette in motion, then measure frame time on the target PC.

## 2026-12-13 · Shoulder volume and facial anatomy

Starting at efc7e0af19. Preserve the lighter asset and current runtime. Compare the PC
shoulder silhouette, direction across the arm, eyelids and nasal pad under fixed lighting.
Repeat focused export checks and inspect the same model on Metal.

### 2026-12-13 · PC sculpt and grooming outcome

Implementation `28b2fe0fcffa5c021983d00cbd47babf31cd4c01` on `feature/aiv20261213_fur`.
Only the authored PC asset in `examples/modeling/fur-bear-pc.json` changed in the
model pipeline. No runtime, camera defaults, editor, input, mobile asset or shader changes.
Updated `docs/modeling.md`, the feature manifest and the local bilingual development
entry, media and feed. See the manifest for the complete paths.

The sculpt raises and broadens the withers, carries the shoulder into the upper arm,
lifts the rear back, revises the reach of the paws and changes the socket, lids,
cheeks, jaw and nose. Pigment and UV flow were adjusted across the ruff. The upper
surface of the ruff went from Y 1.6595 to 1.7425 model metres. The 1st to 99th
percentile X span across ruff vertices at 1.1 < Y < 1.35 and .01 < Z < .36 grew
from 1.0328 to 1.2154 m. These are local surface measurements, excluding the tips.
All 4360 duplicate coat positions in the source still agree at the seams. Compared
the new triangle cross products dotted with mean normals against the old positives.
No newly nonpositive faces remained after relaxing thin triangles at the ear and lip.
Rejected a twisted UV chart on the upper arm, an excessive cheek warp with a
nonpositive Jacobian and a wider, grainier tip treatment.

Reproduction in `docs/modeling.md`. The --fur export matched the preview GLB exactly at
49788612 bytes and the standalone mobile export still matches the previous asset.
The checked-in frames in `docs/devlog/media/2026-12-13-studio-fur/` show the standard
3×3 CPU studio and actual Metal viewer. Metal reported 238030 main and 238030
shadow triangles, including at yaw -34 and 25 with 4×4 resolved. For local reference
alignment only, a separate temporary CPU comparison used vertical FOV .38 rad,
pitch .006 rad, framing radius 1.178 m, target Y .831 m, two lights and 3×3 sampling.
The supplied reference stayed outside the source tree. No publication.

The fixed four crops from the preceding section cover different portions of the
model after the pose change. They include actual strand contrast. On the new shape
the intermediate heavy tips gave 512 outliers at native size, 32 at 4×4. Final
native gave 159 (RMS 9.66), HDR 4×4 gave 2 (RMS 6.40). The preceding asset gave
114 and 4 respectively. The native silhouette can still alias. Shoulder groups are
more even than in the reference and the muzzle has less fill light.

See `docs/evidence/modeling-fur-shoulder-mac.json` and its log for focused checks.
Previous Studio failures and remaining acceptance checks are unchanged. Static pose,
no new device test or performance claim, no merged-tree Mac quick or merge. Next
check strand self-shadow and shoulder transitions in motion.

## 2026-12-13 · Shoulder locks and muzzle coat

Continue the PC reference study from 28795ed36f on the existing FUR branch. Evaluate shoulder
clumps, short muzzle coverage, the gaze and paw silhouette under fixed cameras. Compare the
same mesh in Metal and verify that the previous mobile export stays byte identical.

The short-style prototype produced a visible transition at the forehead. Proceed with
optional clump in the existing blade layout and exposure in the authoring colour pack.
Keep both defaults zero. Verify native geometry, MCP persistence and Web controls.

### 2026-12-13 · Shoulder locks, muzzle and wrist outcome

Implementation `2ceb7b9abf160181cab26aecb5aa5581343b370d` on `feature/aiv20261213_fur`.
The shared node controls live in `libraries/modeling/{MeshOps,TextureBake,Document}.cpp`
and `apps/studio-web/src/panels/ModelingFur.tsx`. See `docs/modeling.md`,
`docs/compute-gpu.md`, `skills/visuals/aiverse-modeling/SKILL.md`,
`tests/modeling/{fur.inc,fur_mcp.py}` and the manifest for all paths. Clumping
changes blade tip placement and pigment in existing authoring topology.
Exposure rolls off highlights during colour packing. Both default to zero.
Neither adds runtime passes. Shadowing between locks is an artistic approximation.

The PC example `examples/modeling/fur-bear-pc.json` uses one shared pair of
512² maps for 26 patches. Adjusted coat directions, local colour, sockets, gaze,
jaw, lip corners, ears, forelimbs and stance. Rejected a short-style transition
at the brow, clipped highlights with a linear gain and heavy shoulder tips.
The side capture exposed a compressed raised paw on the penultimate shape.
Restored depth from wrist to toes and reviewed both side and three-quarter views.
All 4360 shared coat positions still coincide, with no new nonpositive face
cross products against averaged vertex normals among previously positive faces.

Reproduce with the commands in `docs/modeling.md`. The --fur export passed
22749 checks and matched the 49779868-byte PC preview. The mobile export
matches the previous mobile GLB byte for byte. Metal reported 238030 main
and 238030 shadow triangles. Captures under `docs/devlog/media/2026-12-13-studio-fur/`
show the standard software renderer and Metal at native and HDR 4×4 settings.
Used the previous temporary two-light camera separately for local comparison.
The reference stays out of the repository.

The same fixed crop diagnostic gave native RMS 9.73 and 170 outliers,
HDR 4×4 RMS 6.13 and 5 outliers. The heavier prototype had 428 and 19.
Native still aliases slightly more than the previous committed shape.
The crops include real contrast and the sculpt changed. No claim of a
temporal improvement. The shoulder still needs more irregular lock breakup.
Mouth corners and the eye surround remain stylized. Static pose only.

Focused results in `docs/evidence/modeling-fur-locks-mac.json` and its log.
Without the optional dump there were 22748 checks. Five selected CTests passed.
Metal bake max absolute error was 3.31998e-05 on 69632 texels. The raster test
passed with max byte error 1.
See `docs/handoff/studio-html5/modeling-fur.md` for Web checks. No new device
timings, native Studio walkthrough, merged-tree Mac quick, merge or publication.
Next evaluate root shading and eyelid occlusion under moving light.

## 2026-12-13 · Lock visibility and facial anatomy

Continue from 8aa82ff30f. Measure the horizon of neighbouring locks in the existing FUR bake.
Adjust undercoat light access and normals, protect legacy exports at zero, compare CPU and
GPU results. Check the muzzle and shoulders on the PC asset under two light directions.

### 2026-12-13 · PC v44, horizon occlusion and muzzle

Implementation `ff021a1abd296ab698c6da753f2ad027e63bcec5` on `feature/aiv20261213_fur`.
The CPU bake in `libraries/include/aiverselib/modeling/Fur.h` and compute twin
in `GpuFur.h` use a local height field, two distances in four directions and
a cosine-weighted horizon estimate. The FurTile uniform grew from 32 to 48
bytes, so rebuild consumers. The document defaults to zero. Cache key and field
validation in `libraries/modeling/TextureBake.cpp`, catalog in `Document.cpp`.
See `docs/compute-gpu.md`, `docs/modeling.md`, the modeling skill, the fixture
in `tests/render/compute_gpu_modeling_bake_fixture.h` and `tests/modeling/{fur.inc,fur_mcp.py}`.
The manifest lists the development entry, media, roadmap and other affected files.

The PC example `examples/modeling/fur-bear-pc.json` uses occlusion 0.82 with relief
0.19. Reshaped the shoulder, orbital ridge, nose, jaw and lip crease. Rejected v41
with an excessive squint and eight newly inverted faces under the lip. Corrected
the lip deformation. All 4360 shared coat positions match on v44 and no previously
positive face normal test became nonpositive. Standard --fur export passed 24015
checks with output enabled. The 49756892-byte PC GLB matches the preview, and
the light mobile GLB matches v39 byte for byte. Metal reported 238030 main
and 238030 shadow triangles at all three angles. Same 26 patches and two 512² maps.

Local gallery includes the supplied reference, the previous and current sculpt
under two light setups and a v44 pair differing only in occlusion. Corrected
the projected floor shadow direction for the second light setup in the gallery.
The temporary studio renderer samples colour and vertex lighting. Check normal
map response in the actual Metal viewer. Versioned frames use the standard CPU
and Metal captures from the exported GLB, without the supplied reference.

On the same four fixed crops, native high frequency RMS changed from 9.73 to
9.45 and outliers from 170 to 139. HDR 4×4 changed from 6.13 to 5.58 and
5 outliers to 1. This includes changes in contrast and geometry, not a temporal
measure. The normal map responds to light. The colour attenuation is baked and
does not account for moving hairs or external blockers.

See `docs/evidence/modeling-fur-occlusion-mac.json` and its log for focused checks.
Metal on 90112 texels gave max absolute error 4.20362e-05 against tolerance 0.002.
The nose remains smooth and the shoulder silhouette needs more separate tips.
Next evaluate eyelid and nostril contrast with moving light. No fresh device run,
merged-tree Mac quick, merge or publication. Prior Studio blockers remain open.

## 2026-12-13 · Guard hair and head study

Continue from c08c565e6c. Compare the projected direction of long hairs to the reference.
Review tip separation on the shoulder and paws, nostrils, eyelids and jaw. Retain the
existing mobile asset, verify the geometry budget and compare the two studio lights.

### 2026-12-13 · Guard hairs and PC bear v54

Implementation `f3c1e718585be4d7fdae0dc9a7d5d3d97eb4cacd` on `feature/aiv20261213_fur`.
The optional `guard` control in `libraries/modeling/MeshOps.cpp` uses each long
blade's seeded length rank. It changes elevation and root-to-tip colour on
existing blades while preserving the number of vertices, triangles and maps.
All three tip channels share one scale limited by the brightest channel.
Short coats and the zero default retain the previous export. See
`libraries/modeling/{Document,TextureBake}.cpp`, `docs/modeling.md`,
`docs/compute-gpu.md`, the modeling skill, `tests/modeling/{fur.inc,fur_mcp.py}`
and the feature manifest for the catalog, panel, controls and evidence paths.

Revised `examples/modeling/fur-bear-pc.json` using v44 as the starting point.
Inspected exported blade directions, changed shoulder UVs, length and root
contrast and reshaped the withers, ears, eyelids, nose, jaw, forepaws and stride.
Rejected excessive lift on v45, a leg deformation reaching the jaw on v46
and raised support feet on v47. The v53 dump failed the claw floor check
at -7.09 mm on the swinging paw. Corrected its height and reran the dump.
The lowest swinging claw on v54 is 20.91 mm above ground. The lowest claw
overall is 9.199 mm above ground. Surface seam check matched 4360 shared coat
positions, with no newly nonpositive faces relative to v44.

The --fur export passed 24236 checks with dumps enabled. Preview and PC GLB
matched at 49697464 bytes. The mobile GLB still matches v44 byte for byte.
The Metal viewer reported 238030 main and 238030 shadow triangles. Captures
in `docs/devlog/media/2026-12-13-studio-fur/` show the standard CPU and Metal
views. Kept the user reference outside the repo in the local comparison with
v44 under the same two light setups. Commands in `docs/modeling.md`.

Four fixed crops in the native Metal view gave 84 high-frequency outliers
and RMS 9.18 versus 139 and 9.45 on v44. At 4×4 these were 3 and 5.35 versus
1 and 5.58. These counts include sculpt and contrast changes. Individual
tips still alias and the shoulder groups read more evenly than the reference.
The nose remains smooth at portrait scale and the ears need finer edges.

Focused results in `docs/evidence/modeling-fur-guard-mac.json` and its log.
No fresh device test, merged-tree Mac quick, merge or publication. Native
Studio and the previous acceptance blockers remain open. Next compare the
eye rim and finer shoulder clumps during motion and with close lighting.

## 2026-12-13 · Eye rims, nose texture and shoulder study

Continue from 62d9641359. Refine the PC bear example only. Inspect local relief, eye rims and
shoulder hair under both light setups. Verify the mobile export and LOD budgets.

## 2026-12-13 · PC bear v61

Implementation `3e5b87a012920aa0da9d413e5423d551ab970798` on `feature/aiv20261213_fur`.
Edited `examples/modeling/fur-bear-pc.json` and `docs/modeling.md`. Updated
`docs/devlog/systems.json`, `docs/devlog/entries/2026-12-13-studio-fur.json`,
`docs/devlog/live/{entries,site}.json`, `docs/devlog/media/2026-12-13-studio-fur/bear*.png`,
`docs/features/modeling-fur.json` and this handoff. No change to engine or mobile input.

Sculpted lid rims with tapered corners, iris shading and nose relief. Adjusted
shoulder grooming and undercoat colour. Corrected reversed lid winding in the
first local prototype. The v56 broad shoulder streaks and v57 higher relief
were rejected. Local geometry checks found zero inverted triangles against
averaged normals for 17,000 nose and 2,560 new rim faces, two faces per nose
edge and zero mismatches at 4,360 shared coat vertex occurrences.

Reproduce with the export fixture and frame commands in `docs/modeling.md`.
PC export matches the reviewed GLB byte for byte, 50,337,344 bytes, 484,024
vertices, 112,640 surface triangles and 140,700 / 35,154 / 0 extra triangles.
All 26 coat patches share one pair of maps. The 42,078-triangle mobile export
matches v54 byte for byte. Reviewed CPU close-up and two studio lights plus
Metal modelview at pitch 6, yaw 0 / -34 / 25, distance 3.98, 1280×720,
high shadows, frame 10. Metal reported 253,340 main and shadow triangles.

For the yaw 0 comparison measure absolute luma difference from four axial
neighbours' mean in the interior of crops (615,181,698,237), (487,241,557,298),
(554,316,632,378), (835,431,872,467), with exclusive upper bounds.
Count differences over 32 on the byte scale using weights 0.2126/0.7152/0.0722.
Native v54 to v61 went from 84 to 106, RMS 9.18 to 9.21. HDR 4×4 went from
3 to 0, RMS 5.35 to 5.22. This also measures detail. It does not establish
temporal stability. Chose the latter quality target for PC. Full-scene
supersampling remains expensive. Lock occlusion remains baked in a static pose.

Mac focused tests passed 5/5. Metal compute passed on 90,112 texels with
max absolute error 4.20362e-05. Raster resolve error was at most one byte.
Skill, compute and site checks passed. Focused verification in `docs/evidence/modeling-fur-muzzle-mac.json` and the
associated log. Next check the shoulder to cheek transition, eye reflections
and paw contact in motion. Native Studio and existing feature acceptance
issues remain open. No new Android run, merged-tree Mac quick, merge or publication.

## 2026-12-13 · Directional coat shadows

Continue from adb240932f. Compare fixed views with and without guard hair casters.
Use existing SPATIUM visibility and Renderer3D shadow precision. Check light
reversal, full PC exports, shoulder and cheek transition and mobile stability.

## 2026-12-13 · Guard hair shadows and PC bear v64

Implementation `ab31e0f98b2fc0a94d7f23535ed84b1745a98ccc` on `feature/aiv20261213_fur`.

- `apps/modelview/main.cpp` uses the existing Renderer3D bounds and precision
  for opt-in single static model inspection. Initial tight depth padding clipped
  the floor shadow. Extending far depth to the projected floor fixed the
  left-light view. Use High, --detail-shadows and --lod-report as in
  `docs/modeling.md`. This does not change application-wide defaults.
- `engine/render/HeadlessModelFrame.{h,cpp}` takes optional offline framing
  and per-vertex multipliers. `tests/modeling/fur_frame.cpp` checks the key
  with SPATIUM TriangleBvh and separate fill. CPU fixture only, no new
  runtime solver. A single blade blocked all five receiver rays, then none
  in the surface-only control or after reversing the light.
- `libraries/modeling/{Document,TextureBake,Export}.cpp` reuse the existing
  material receiver radius. `apps/studio-web/src/panels/ModelingFur.tsx`,
  `skills/visuals/aiverse-modeling/SKILL.md`, `tests/modeling/{fur.inc,fur_mcp.py}`
  cover editing, validation, map sharing and LOD persistence. Renamed a
  conflicting fixture local after the first compile. Studio Web mirror
  needed branding and editor type data, then npm run build passed with a
  chunk-size warning. Interactive Studio remains unverified.
- `examples/modeling/fur-bear-pc.json` retains 484,024 vertices and 253,340
  LOD0 triangles. Softened the transition from the shoulder to cheek, changed
  eye shading and adjusted the guard hair lift. Re-export matched the earlier
  mobile file byte for byte. No Android rerun.
- Updated `docs/devlog/{systems.json,entries/2026-12-13-studio-fur.json,live/entries.json,live/site.json}`,
  `docs/devlog/media/2026-12-13-studio-fur/bear*.png`, `docs/features/modeling-fur.json`
  and this handoff. The first uncompressed control exceeded the site size
  limit. The current lossless files pass.

CPU left full vs surface 656,113 vs 411,683 blocked of 1,251,520 rays.
The surface-only control changes just the self-shadow casters. At 1080²,
212,184 pixels darkened by over 5 byte levels in at least one channel, zero
brightened by more than 1. Mean RGB drop over x 420..629, y 230..430 was
6.60 on the byte scale. The full right-light check blocked 792,311 of 1,354,430.
Ground projection remains hard and separate. Vertex tests approximate the
shadow between samples. The shader uses the sun map and receiver diffusion.

Metal 1280×720, frame 10, yaw 0 / -34 / 25, pitch 6, distance 3.98.
The 4096 map reported 0.9831 mm/texel, 0.9314 for the alternative light.
Both main and shadow passes reported 253,340 triangles. Relative to the v61
viewer baseline, the same four native crops went from RMS 9.21 to 8.81
and 106 to 101 outliers. HDR 4×4 went from 5.22 to 4.62 and both had zero
outliers. These are configuration comparisons, not temporal stability tests.
Opposite light HDR 4×4 still had 9 outliers. Next check moving light and
paw contact, runtime budgets and Studio acceptance. No merged-tree Mac quick,
merge, or publication. Focused test details in `docs/evidence/modeling-fur-shadow-mac.json`
and its log.

## 2026-12-13 · Shoulder volume and native hair detail

Continue from 2ec141e5ff. Refine the PC bear example. Check the shoulder
profile and grooming in close-up, native contrast outliers, the directional
shadow control and the unchanged mobile export.

### PC bear v69 · 11d86eeea1e333ee9e11735338792baead6b5c4f

- Adjusted the shoulder silhouette, surface normals, guard width, lengths,
  strand flow and colour in `examples/modeling/fur-bear-pc.json`.
  Unchanged triangle counts (112,640 + 140,700), tuft counts and index
  topology. Local v64/v69 mesh checks found no newly reversed faces against
  vertex normals and zero mismatches among 4,360 repeated fur positions.
  Mobile GLB matched v64 byte for byte. No Android run in this stage.
- Re-export with `AIVERSE_MODELING_DUMP_DIR` set on
  `aiverse_modeling_texture_bake_tests --fur`. Capture BrownBearPC.glb in
  ModelView at 1280×720 using pitch 6, yaw 0, distance 3.98, native,
  keep-ground, quality high, shadows high, detail-shadows, lod-fade 0.
  High map 4096². At yaw -22, pitch 18, distance 2.4 the close view culls
  offscreen geometry (236,340 visible triangles, all 253,340 in shadow).
  Updated six frames in `docs/devlog/media/2026-12-13-studio-fur/`, the
  corresponding entry, roadmap, live data and feature manifest.
- Compare v64 versus v69 using the interiors of half-open pixel rectangles
  (615,181,698,237), (487,241,557,298), (554,316,632,378), (835,431,872,467).
  Count absolute deviations of 8-bit RGB luma (0.2126,0.7152,0.0722)
  from its four-neighbour mean above 32. Native counts 101 → 59 (RMS
  8.81 → 7.20), yaw -1.5° 102 → 72, +1.5° 104 → 72. At sun direction
  (-0.75,0.82,0.56) native 476 → 199, 4×4 9 → 7. Default 4×4 RMS
  4.62 → 4.16, both counts zero. Earlier wide v66 roots raised native
  count to 129. These static proxies include genuine hair contrast.
- In `aiverse_modeling_fur_frame` bear left surface versus full, blocked
  rays went from 400,621 to 605,052 of 1,252,035. 199,355 pixels darkened
  by over 5 levels in at least one channel. None brightened by over 1.
  See `docs/evidence/modeling-fur-shoulder-v69-mac.json` and companion log.
- Next soften the lifted wrist transition and ear fringe, test motion
  under grazing light and measure runtime costs. Studio acceptance, merged
  Mac quick gate, integration and publication remain pending.

## 2026-12-13 · PC portrait and raised paw

Continue from 29eb9a6151. Check the muzzle proportions, eye sockets,
ear fur, foreleg and wrist against the reference. Keep the v69 comparison
under both studio lights and verify the mobile export.

The background clipped the projected floor at a straight line in the full
view. Include the studio floor in the capture range and check visibility
with the same SPATIUM occlusion queries as the offline coat control.
Keep the PC GLB and runtime renderer independent of the test set.

### PC bear v75 · cb230eee2b7cbf20fc8f8e66cecf811753c5f0c5

- `examples/modeling/fur-bear-pc.json` adjusts the orbits and lids together,
  widens the muzzle, defines the lower lip and chin and reshapes the toes.
  Changes to the ear fringe and wrist use the existing FUR options and
  texture coordinates. Kept 112,640 surface and 140,700 additional triangles,
  one texture pair, 4,360 matching shared positions and no newly reversed
  faces against vertex normals. Minimum claw clearance 9.586 mm overall,
  20.91 mm on the lifted paw. The standalone mobile GLB matches v69 exactly.
- `engine/render/HeadlessModelFrame.{h,cpp}` accepts optional nonnegative
  far plane padding, zero by default. In `tests/modeling/fur_frame.cpp`
  the offline floor uses 21 key samples and 10 distance-weighted fill
  samples via SPATIUM. The floor always sees the full model. Nothing
  from that test set ships in the GLB or the Metal viewer. Corrected
  an initial control build using a result vector as the reverse direction.
  Run `aiverse_modeling_fur_frame --check-shadow` for direction, blocker,
  far plane visibility and rejection of negative padding.
- Re-export and capture as in v69. For the studio control use
  `aiverse_modeling_fur_frame BrownBearPC.glb Studio.png bear left full`
  and repeat with a separate output and `surface`. Full blocked 528,392
  of 1,253,010 key rays on the model versus 360,173 in the control.
  162,952 pixels darkened by over 5 levels in at least one channel, no
  brightening above 1. Floor patch x=668..746, y=810..882 identical.
  Recaptured v69 with this same floor for the local A/B. The clipped edge
  at x=705 now softens between y=798 and 813. Six current captures are
  in `docs/devlog/media/2026-12-13-studio-fur/`. The user reference stays local.
- Same Metal configuration and four fixed crop interiors as v69. Native
  outliers 59 → 46, RMS 7.20 → 6.61. Yaw ±1.5° went from 72 each to 46
  and 53. Left key 199 → 175. At 4×4, left key 7 → 3 and default 0 → 0
  with default RMS 4.16 → 4.34. Rejected v73 (102 native, clipped shoulder
  highlights). Counts include real detail and are static samples only.
  No new Android measurements. See `docs/evidence/modeling-fur-portrait-floor-mac.json`
  and companion log for focused tests.
- Next check moving light, far eyelid occlusion, strand definition on the
  shaded cheek and hind leg, and runtime costs. Still pending Studio and
  inspector acceptance, platform checks, merged-tree Mac quick gate and
  publication. No integration into main.

## 2026-12-13 · Curved coat locks at LOD0

Continue from 07910d42e2. Use existing opaque geometry and maps. Preserve
the lower detail tuft prefix, test exports, compare shoulder, lifted paw
and portrait to v75 with identical light and inspect the second direction.

Implementation `519490259b48ff41fe79068ed578085df5594447` on `feature/aiv20261213_fur`.

- `libraries/modeling/{MeshOps,Document,TextureBake}.cpp` add optional
  lockWidth in metres. After the mid-detail prefix, alternate selected
  long tufts with three-face tapered locks. Existing texture and vertex
  format, no extra pass. See `docs/modeling.md`, the modeling skill and
  `apps/studio-web/src/panels/ModelingFur.tsx`.
- `examples/modeling/fur-bear-pc.json` v85 adjusts the eyelids, cheek,
  nostril relief, coat tint, comb and width. The first wide locks in v76
  looked like feathers. The bright-material test in v78 exposed root
  saturation, corrected by capping colour gain. v81 had repeated bands
  on the wrist. Some waves are still visible.
- Reproduce with `AIVERSE_MODELING_DUMP_DIR="$BUILD_ROOT/coat-check" "$B/aiverse_modeling_texture_bake_tests" --fur`
  using an existing output directory. Compare BrownBearPC and BrownBearPCStraight.
  `tests/modeling/fur.inc` checks both fallback meshes on the fixture.
  `tests/modeling/fur_mcp.py` checks the saved control. See the command
  and log in `docs/evidence/modeling-fur-curved-locks-mac.json` and its
  companion log. Seven focused tests passed, 227309 FUR checks, Metal
  max absolute error 4.20362e-05 on 90112 texels. Mobile GLB matched v75
  byte for byte and repeat PC export matched. Static PC LOD0 totals 253340
  triangles including 140700 fur triangles. No additional Android timing.
- Frames in `docs/devlog/media/2026-12-13-studio-fur/` include bear.png,
  bear-straight.png (zero width), bear-control.png (hair receivers visible,
  no hair casting onto the body), portrait, profile, native and AA.
  For 1080 square RGB, luma weights .21/.72/.07, population deviation
  at (466,290) size 142x125 is 10.1 v75, 19.7 straight, 20.0 v85,
  28.5 reference. At (790,739) size 88x99 it is 7.2, 10.0, 10.0, 19.0.
  Most of this change is coat colouring. At fixed colour the new locks
  affected 50589 pixels by over 8 in at least one channel. Enabling hair
  casters darkened 133677 pixels by over 5, none brightened by over 1.
  Native Metal crop outliers 46 to 41, opposite light 175 to 147. At 4x4
  both zero, RMS 4.34 to 4.71. Static detail can count as outliers.
- Next break the overly smooth foreleg and chest outlines, soften the
  shaded cheek and lift the muzzle value. Check moving light and camera.
  Studio acceptance, runtime performance, cross-platform and merged-tree
  Mac gates are pending. No integration into main or publication.

## PC bear coat direction and face

Continue from 67b4977a54. Keep the opaque coat and the existing PC budget.
Review the lifted wrist, chest fringe, muzzle and eyes against v85 at fixed
camera settings. Capture the surface shadow control and verify mobile parity.

### PC bear v94 · 23ca045c2d63919e2d63f4e3cc3dcdcf10ab3093

- Updated `examples/modeling/fur-bear-pc.json` on `feature/aiv20261213_fur`.
  Follow the raised wrist into the toes, share flank and thigh UVs, vary
  strand length and tint by region and reshape the brow, lids, bridge,
  jaw and lifted paw. Preserved triangle connectivity. Matched 4360 shared
  fur positions with zero divergence, no new face reversals and zero
  reversals across the 17000 nose triangles. Counts are 112640 surface
  triangles plus 140700/35154/0 coat triangles, 484024 vertices. No
  changes to mobile data. Compared exported mobile GLBs byte for byte.
- Reproduce from the v69 capture instructions above. For v94 use yaw
  0, ±1.5, 43 and -47 at pitch 6, distance 3.98. Compare the same four
  crop interiors. Native outliers rose from 41 to 62 and RMS 6.12 to
  6.67 vs v85. Yaw minus/plus counts 58/54. With 4x4 both default views
  have zero outliers, RMS 4.71 to 4.73. Reversed sun 181 native and 5
  with 4x4. These are static samples including real detail. Earlier v86
  produced 108 native outliers, v92 showed a sharp thigh boundary, and
  v93 curled into rings near the joints. v94 improved the profile. The
  wrist is still too uniform and the shoulder needs finer separation.
- Studio controls as in v75. Full and surface casters blocked 477803 and
  358505 of 1249290 rays. Full darkened 139220 pixels by more than five
  levels in at least one channel and none brightened by more than one.
  Raised paw luma deviation was 10.8 vs 10.0 in v85 and 19.0 in the
  reference. Shoulder 18.2 vs 20.0 and 28.5. Bridge mean 163.4 vs 158.3
  and 210.9. See v85 for region conventions. Images and controls in
  `docs/devlog/media/2026-12-13-studio-fur/`, including the straight
  version with identical paint. User reference stays local.
- Focused validation and reproduction command in
  `docs/evidence/modeling-fur-flank-mac.json` and companion log.
  Next improve aliasing under side lighting, break the regular forearm
  strands and refine light response around the eyes. No new Android
  run. Studio, performance, platform validation, merged-tree Mac quick
  gate and publication remain pending. No integration into main.

## PC bear shoulder and leg definition

Continue from 5164dd935d. Keep the opaque coat and the existing PC budget.
Compare the shoulders, wrists, head and native Metal grain to v94 at fixed
camera settings. Capture the surface shadow control and verify mobile parity.

### PC shoulder and wrist v101 · 954df8c9e954157325ebfe99088af84db0fc259d

- Adjusted the sculpt and normals in `examples/modeling/fur-bear-pc.json`
  at the shoulders, upper foreleg and lifted wrist. Thinner strands, shared
  512² maps with variation 0.644 and 119 columns by 10 rows, diffusion
  0.0065 m. No new runtime work. Preserved 112640 surface and 140700/35154/0
  additional triangles, 484024 vertices and 4360 shared fur positions.
  The mobile export matches v94 byte for byte.
- Rejected v96 for waves at the lifted wrist, v98 for exaggerated folds,
  and v100 for a break below the ear. Matched the UVs on the near flank
  only. At x < -0.29 the 36 shared cheek and ruff positions differ by
  at most 0.00234 texel modulo the tile. The 62 matching ruff and near
  foreleg positions agree exactly. Far flank retains its earlier layout.
- Reproduce with v69 and v94 Metal settings at 1280×720. The v94 to
  v101 four-region native outlier counts fell from 62 to 42 with RMS
  6.67 to 6.31, from 181 to 122 with RMS 9.38 to 8.81 in side light,
  and from 58/54 to 29/39 at yaw -1.5/+1.5 degrees. In HDR 4×4,
  default counts stayed at zero but RMS rose from 4.73 to 5.56.
  Side light counts rose from 5 to 8 and RMS from 5.62 to 6.52.
  The shoulder close-up uses yaw -14, pitch 15 and distance 2.45
  with side light. Main pass 236340 triangles, shadow pass 253340.
- Cross-check in both native frames using the intersection of interiors
  where R > B+2 and R > G+1 throughout an 11×11 neighbourhood, y >= 130.
  Absolute luma difference from four neighbours' mean above 32 fell
  from 324 to 236 of 115684 and from 996 to 754 of 140737 with side light.
  Static frames include real detail and do not measure motion shimmer.
- Studio controls as in v75 and crops as in v85. Full and surface casters
  blocked 372447 and 266344 of 1251675 rays. 105312 pixels darkened by
  over five levels in one or more channels, none brightened by over one.
  Raised paw luma deviation improved from 10.8 to 14.5 against 19.0,
  near foreleg 17.0 to 20.3 against 22.0. Shoulder mean 61.0 to 54.6
  against 54.5, but deviation fell from 18.2 to 15.4 against 28.5.
  Nose bridge mean 163.5 vs 210.9. Next break up long parallel locks
  under the ear and brighten the bridge, checking both sides and 4×4.
- Captures in `docs/devlog/media/2026-12-13-studio-fur/`, including
  `bear-shoulder.png`, with entry `docs/devlog/entries/2026-12-13-studio-fur.json`.
  Updated `docs/devlog/systems.json`, live feed and `docs/features/modeling-fur.json`.
  See `docs/evidence/modeling-fur-coat-detail-mac.json` and companion
  log for commands, seven focused passes, repeat exports, shadow test,
  Metal (90112 texels, max absolute error 4.20362e-05), UV and site checks.
  No Android rerun. Studio, performance, platform validation, merged-tree
  Mac quick gate and publication remain pending. No main integration.

## PC bear lock separation and bridge

Continue from abdc1fa615. Preserve the surface, LOD budgets and opaque
undercoat. Compare the shoulder and bridge at the v101 camera. Check the
native and 4×4 side light response and mobile export.

### PC bear shoulder locks and muzzle v104 · 866b41e676ff0d79712c5dffbabd2f0e658b0794

- Edited only the PC asset `examples/modeling/fur-bear-pc.json` for the
  look. Adjusted the coat UVs, lock spacing, length and root pigment,
  shorter muzzle fur, colour transition and bridge normals. No new runtime
  code. Same surface, 26 patches, two shared 512² maps, 484024 vertices,
  112640 surface and 140700/35154/0 additional triangles. No new reversed
  faces, 4360 shared positions preserved. Matched the near ruff across 36
  cheek and 62 foreleg vertices to within 0.01 texel. The first study
  v102 broke the cheek seam by scaling a nonzero tile offset. v103
  widened the locks and produced 145 native side outliers. v105 improved
  the wrist but had longer shoulder bands and 133 native side outliers.
- Repeat v101 Metal settings, v69 crops and v85 studio regions. In the
  four native crops v101 to v104 counts were 42 to 34 (RMS 6.31 to 5.87),
  side light 122 to 112 (8.81 to 8.27), yaw -1.5 degrees 29 to 32 and
  +1.5 degrees 39 to 34. With 4×4 both main views had zero outliers
  (5.56 to 5.55), side light 8 to 6 (6.52 to 6.44).
- Broader v101 interior method using the intersection for each pair.
  Native 250 to 187 of 115609, side 770 to 687 of 141337. In 4×4
  default 5 to 7 of 83873 and side 31 to 35 of 134489 despite a drop
  in side RMS from 6.54 to 6.36. Static measurements include glints.
  Do not extrapolate to temporal flicker.
- Studio surface vs full casters blocked 264023 vs 362209 of 1251860
  rays. 94365 pixels darkened by over five levels in at least one channel,
  none brightened by over one. Shoulder luma deviation 15.4 to 19.4
  (reference 28.5), bridge mean 163.5 to 171.4 (210.9). Near foreleg
  deviation fell from 20.3 to 17.7 and lifted paw 14.5 to 13.5. Next
  reduce horizontal bands below the ear, recover leg breakup and inspect
  high contrast at grazing angles in motion.
- Updated `docs/devlog/media/2026-12-13-studio-fur/`, the matching entry
  in `docs/devlog/entries/2026-12-13-studio-fur.json`, live feed, roadmap
  in `docs/devlog/systems.json` and `docs/features/modeling-fur.json`.
  See `docs/evidence/modeling-fur-muzzle-locks-mac.json` and companion
  log for reproduction, seven focused passes, GPU comparison, shadow
  checks, repeat PC and straight GLBs, unchanged mobile GLB and site check.
  No new Android run, performance measurement or main integration.
  Studio acceptance, platform checks, merged-tree Mac quick gate and
  publication remain pending.

## PC bear coat loft and shoulder colour

Continue from 6c502fe2f8. The v104 shoulder reads as dirty and the coat
lost its soft silhouette. Compare restored hair volume against v104 in
matched light, isolate actual hair shadows and keep the mobile model intact.

### PC bear coat loft v108 · 904491d326ac2c8956b5e1a0f8a879a7bc4d5fd7

- Adjusted `examples/modeling/fur-bear-pc.json` after the v104 shoulder
  looked stained and the silhouette too smooth. Blended back the earlier
  smooth surface at the shoulder and upper legs, removed the artificial
  dark bars and softened the pigment with a local neighbourhood average.
  The ruff length setting went from 54 to 88 mm and radius from 0.283 to
  1.27 mm. Adjusted the near-side UV V gradient toward the strand direction
  on the U contours to reduce crossing hairs. No runtime or mobile changes.
  Checked 4360 shared positions, zero divergence or newly reversed faces.
  Same 26 patches, pair of 512² maps and 253340 LOD0 triangles.
- Compare v104 to v108 at the v75 studio camera. For the crest take rows
  [50,210), columns [540,730), RGB luma using v69 weights. Estimate the
  background from the median of the first 45 frame rows and the interior
  from the last 14 crop rows. Normalize the luma drop from background to
  interior, clamp to 0..1 and average each seven adjacent columns. Median
  distance from the first 10% to first 90% row per window was 7 pixels
  in v104, 20 in the bristly v106, 13 in v107, 14 in v108 and 12 in the
  local reference. This is a fixed-camera edge proxy. In the studio test
  full vs surface casters blocked 602359 vs 409057 of 1249890 rays.
  210539 pixels darkened by over 5 levels in one or more channels, none
  brightened by over one. Shoulder crop mean RGB drop 7.41 vs 2.39 in v104.
- Same Metal settings as v101. Four v69 native crop outlier counts rose
  from 34 to 144 (RMS 5.87 to 8.93), side 112 to 404 (8.27 to 13.34),
  yaw -1.5/+1.5 degrees 32/34 to 128/139. Earlier v106 and v107 gave
  935 and 626 in native side light. With HDR 4×4 both default views had
  zero outliers, RMS 5.55 to 5.25. Side 4×4 rose from 6 to 18, RMS 6.44
  to 6.83. Prioritize loft for this PC study. Next inspect tip aliasing
  and ear stiffness in motion without flattening the silhouette.
- Updated `docs/devlog/media/2026-12-13-studio-fur/`, corresponding entry
  in `docs/devlog/entries/2026-12-13-studio-fur.json`, live feed, roadmap
  in `docs/devlog/systems.json` and `docs/features/modeling-fur.json`.
  See `docs/evidence/modeling-fur-coat-loft-mac.json` and companion log
  for the seven focused tests, Metal compute, caster checks, export parity,
  seam and site checks. No new Android run or performance claims. Studio
  acceptance, platform checks, merged-tree Mac quick gate and publication
  remain pending. No main integration.

## PC bear longer locks with separate tips

Continue from eafb8bbf15. Add opt-in splitTips to the existing full-detail
curved lock. Reuse its nine vertex slots and check index budgets, fallback
geometry, shared maps, MCP, Studio Web and side lighting. Keep mobile intact.

### Longer PC locks with three ends v110 · 1d4c74966c88b692e8b74a6755e41f26d29217f7

- `libraries/modeling/{MeshOps.cpp,FurBuild.h,Document.cpp,TextureBake.cpp}`
  add opt-in fur.splitTips. The arched base uses two points at the foot,
  four across the bend and three independently staggered ends. Indexed
  triangles reuse nine vertex slots. Four extra triangles per split lock
  affect only the final detail range. The lower levels count from the
  actual bare index count. The catalog, UI, reports and export agree.
  No new texture work, pass or runtime solver.
- `tests/modeling/{fur.inc,fur_mcp.py}` cover validation, default export,
  winding and ranges, one tuft, short and zero-width cases, deterministic
  export, lower prefixes, save, undo and GLB mesh counts. Initial fixture
  failed at check 24323 because the straight control still required equal
  index counts. Corrected to require exactly 12 additional indices per
  split lock and retained identical vertex, map and fallback checks.
- `examples/modeling/fur-bear-pc.json` keeps the short muzzle. Shoulder
  length 88 to 124 mm and back 71 to 97 mm. The v109 trial had 12.8 mm
  shoulder locks and conspicuous strips on the legs. v110 narrows the
  shoulder to 9.4 mm and the legs to 6.1 mm. At LOD0 the model has 16231
  split locks, 140700 ends vs 116074 in v108, 484024 vertices and 318264
  triangles (112640 surface and 205624 coat). Each split gains two ends
  over a single strip. The net increase over v108 is 24626, since some
  independent back hairs now form locks. Mid and bare coat counts remain
  35154 and 0. Changing length also changes the middle hair positions.
  Mobile GLB matched v108 byte for byte.
- Reproduce v101 Metal cameras and v69 crops. Native main/side counts
  144/404 to 401/1261, yaw -1.5/+1.5 from 128/139 to 394/415. HDR 4×4
  main/side 0/18 to 3/65. Wider v109 main/side 477/1582 and 10/98.
  Fine tips alias, particularly with side light. Static samples do not
  measure shimmer or runtime cost. Studio v75 full vs surface casters
  blocked 633601 vs 372805 of 1248540 rays. 232603 pixels darkened over
  five levels in one channel or more and none brightened by over one.
  Crest width per v108 method went from 14 to 15.5 px.
- Updated `docs/modeling.md`, `skills/visuals/aiverse-modeling/SKILL.md`,
  `apps/studio-web/src/panels/ModelingFur.tsx`, `docs/devlog/systems.json`,
  the 2026-12-13-studio-fur entry, matching media and live feed, and
  `docs/features/modeling-fur.json`. See `docs/handoff/studio-html5/modeling-fur.md`
  and `docs/evidence/modeling-fur-split-tips-mac.json` plus companion log.
  Next check temporal aliasing and GPU cost under side lighting. Native
  inspector, live Studio acceptance, wider platform checks, merged-tree Mac
  quick gate, main integration and publication remain pending.

## PC bear ears

Continue from f72e038c75. Refine the ear silhouette, thickness, recess and
junction with the skull. Retain the v110 body coat. Compare portrait, front
and profile views and verify mobile parity.

### PC bear ear sculpt · 6e9c02576ec37660b868b784e7ef21820f74f7d7

- Changed the PC asset in `examples/modeling/fur-bear-pc.json` and the
  counts in `docs/modeling.md`. Recessed the former ear region on the head,
  shaped two closed shells with offset rims and folds and added short fur
  on the existing pair of maps. Each ear adds 2,976 faces and 660 tufts.
  PC totals are 498,884 vertices and 330,160 LOD0 triangles. The additional
  fur costs 211,568 / 36,144 / 0 triangles across the three levels.
- Compared v110, v111 (ring-like lower rim), v112 (old ear visible through
  the cup) and v119 in matched portraits. Rejected v113 for inverted cheek
  triangles and v114 for the hard arc at the base. The v117 opening was
  wide and v118 left a gap under the far ear. In v119 the root extends
  down into the temple. The lower edge remains regular in side light. Checked the revised
  deformation for new flips and divergence at 4,360 shared vertices.
  Inspected Metal front, profile and side light and the CPU portrait and
  full figure. See `docs/devlog/media/2026-12-13-studio-fur/` and
  `docs/devlog/entries/2026-12-13-studio-fur.json`.
- Evidence in `docs/evidence/modeling-fur-ear-sculpt-mac.json` and
  `docs/evidence/modeling-fur-ear-sculpt-mac.log.txt`. Reran modeling_fur,
  six filtered tests, CPU shadow controls, Metal compute, ear edge and
  winding checks, source comparison with v110, Studio panel counts and
  catalog validation. PC exports repeat and the mobile GLB matches v110
  byte for byte. Site feed generation and site check passed locally.
- The ears are separate meshes embedded in the head in a static pose.
  Check deformation before any rigged use. PC performance, interactive
  Studio QA, platform gates, merged-tree Mac quick and publication remain
  open. No new Android run or main integration.

## PC bear nose fit

Continue from a0c9d1b2ab. Recess the nose and support the lower rim with
the upper lip. Compare contact depths, matched portraits and profile
and low-angle views. Preserve ears, body and mobile export.

### PC bear nose fit · 446811783a1b9d2293f1481d0253ae16aae628bd

- Changed only the mask1 and noseDetail geometry and vertex colour in
  `examples/modeling/fur-bear-pc.json`. Brought the muzzle and upper lip up
  beneath the nose, recessed the base and wings, retained clearance under
  each nostril and softened the pigment change. No topology change.
- Rejected v120 after two patches of light fur appeared inside the nostrils
  from below. Reduced the dark band over the bridge after v123. In v124, at 1 mm spacing along the local forward axis, zero
  of 11,776 sampled nose rays have the entire nose ahead of the muzzle
  (v119 had 1,641 of 12,145). All 646 samples in the inner nostril windows
  have at least 6.1 mm clearance behind the nose surface. This measures a
  static projection. The meshes intersect at the base and remain separate.
- Matched studio portrait and body frames in
  `docs/devlog/media/2026-12-13-studio-fur/` and updated
  `docs/devlog/entries/2026-12-13-studio-fur.json`. Inspected the Metal
  low angle, three-quarter, front and profile views. A bright upper highlight
  remains visible under direct light.
- `docs/evidence/modeling-fur-nose-fit-mac.json` and
  `docs/evidence/modeling-fur-nose-fit-mac.log.txt` record geometry,
  export comparisons, Metal capture counts and the shadow control.
  Ran `aiverse_modeling_texture_bake_tests --fur` and CTest modeling_fur.
  The PC and straight control exports repeated, and the mobile export
  matched v119. Local site feed and site check passed.
- Check animated lip contact when the static bear is rigged. Interactive
  Studio and inspector, platform and performance checks, merged-tree Mac
  quick and publication remain open. No Android run or main integration.

### 2026-12-14 · FUR integration check

- Branch `feature/aiv20261213_fur_integrate`, source `633eabb12ae5f85bec5b47b84cfb65de55ec421a`.
  Combined `feature/aiv20261213_fur` at `bace8138d7aa7c6097d59387762f47c34a220f76`
  with `origin/main` at `85c96949eb39ae3bea110c7ba679cc570953d60e`.
  The complete file list is in `docs/features/modeling-fur.json` under `changed_paths`.
- Kept the Joints and FUR entries together in `libraries/modeling/Document.cpp`,
  `apps/studio-web/src/panels/ModelingWorkbench.tsx` and `docs/agents/feature-policy.json`.
  Kept the base branch's loop audit and tests. Regenerated the daily feed under
  `docs/devlog/live/`. The integration preserves the v124 asset, save format and
  existing MCP operations. Recorded the tolerance entry for `modeling.fur` in
  `docs/features/compute-profiler.json`.
- The first checkout path broke Makefile generation and web source discovery.
  Recreated the same Git tree in a clean build location. Restored npm executable
  symlinks after a copied TypeScript launcher failed. No source workarounds.
- Built Debug targets `aiverse_modeling_texture_bake_tests`, `aiverse_modeling_fur_frame`,
  `aiversemcp`, `aiverse_studio`, `aiverse_modelview` and `aiverse_modeling_mesh_ops_tests`.
  CTest modeling_texture_bake, modeling_fur and compute_twin_catalog passed 3/3.
  The repeat run added modeling_mesh_ops and modeling_fur_mcp to FUR and the catalog
  and passed 4/4. The shadow control blocked 5 of 30 rays and both controls blocked zero.
  The MCP registry audit found every declared modeling tool.
- `docs/evidence/modeling-fur-integration-mac.json` and its log record the commands.
  Set B to the configured build and L to a separate writable build log directory.
  `npm run build` passed with a chunk-size warning. Web suite 504 passed, five
  skipped. Studio Python suite 76 passed, one skipped. Layer, genre, catalog,
  strict skill audit and site checks passed. Site check covered 254 entries.
- Release remains blocked. The initial strict audit on the combined tree found
  170 roadmap entries marked done with open checks, all present on the base.
  The base also has two duplicate mappings and a missing or ambiguous link.
  The required modeling-library manifest has 17 open dimensions. The new
  test report replaces the source-only report for current Git verification.
  Native Studio editing, inspector interaction, platform coverage, runtime
  performance and publication remain pending. No new Android measurements.
  No CI result or site deployment claimed.
- Mac `./run-tests.sh --quick --build-dir "$B" --jobs 24 --ctest-jobs 4` on
  633eabb12a built successfully. CTest had 994 passes, six skips
  (museum_range_assets, material_technique_frame, model_triplanar_frame,
  prisma_compositor_metal, quake3_bsp_frame, lens_metal_frame) and one failure.
  Studio owner: studio_session timed out waiting for the local agent fixture.
  `ctest --test-dir "$B" -C Debug -R '^studio_session$' --output-on-failure`
  then passed 1/1 in isolation in 34.61 s. The combined gate is still red.
  Next integrate 64788d8b69, regenerate the feed and rerun the gate.

### 2026-12-14 · Shared feed refresh and full gate retry

- Branch `feature/aiv20261213_fur_integrate`, source `c00eb7a19816ff954f1516e686b4b72824300643`,
  base `64788d8b6906ab60e0284a97ea9256a820525965`.
  Rebuilt `docs/devlog/live/site.json` and `docs/devlog/live/entries/2026-12-13.json`
  with the WebGPU entry. No FUR API, persistence or panel changes.
- Mac `./run-tests.sh --quick --build-dir "$B" --jobs 24 --ctest-jobs 2` built successfully.
  CTest 994 passed, the same six skipped, one timeout. Studio session passed
  in 41.30 s. Navigation owner: nav_sparse_anyangle timed out in 240.16 s.
  The first gate had passed it in 235.86 s. The unchanged standalone command
  `ctest --test-dir "$B" -C Debug -R '^nav_sparse_anyangle$' --output-on-failure`
  timed out again at 240.18 s. There is no green Mac gate.
- `docs/evidence/modeling-fur-sync-mac.json` and its log record 6/6 focused
  CTests including compute_profile and compute_policy, shadow control, registry,
  site, skills and Studio suites. Updated `docs/features/modeling-fur.json` with
  the new report. No public release or CI acceptance. Both FUR and the existing
  compute-profiler fail strict readiness. Next integrate numeric mode and
  mobile WebGPU policy changes and recheck the daily feed before acceptance.

### 2026-12-14 · Numeric mode and mobile WebGPU integration

- Branch `feature/aiv20261213_fur_integrate`, source `7f9180bec0145a2f5bc7417be9aef4de4b3beccb`.
  Combined the FUR candidate with `30bfe6b85562f7e7b72714619a083a46df143713`.
  `CMakeLists.txt` and `docs/devlog/systems.json` merged directly. Regenerated
  `docs/devlog/live/site.json` and `docs/devlog/live/entries/2026-12-13.json`
  from the merged entries. No changes to FUR data, Studio controls or public API.
- Rebuilt the affected Mac Debug targets including aiversemcp, the mesh, FUR
  and shadow tests, compute_profile and compute_policy. The configured
  simulation mode was deterministic. CTest passed 6/6. MCP registry, shadow
  controls, 332 skills and 255 site entries passed. Studio web 504 passed
  and five skipped. Studio Python 76 passed and one skipped.
  See `docs/evidence/modeling-fur-numeric-mac.json` and its log for commands.
  `docs/features/modeling-fur.json` lists the current report and path scope.
- Rebuilt aiverse_nav_sparse_anyangle_tests and ran
  `ctest --test-dir "$B" -C Debug -R '^nav_sparse_anyangle$' --no-tests=error --output-on-failure`.
  Navigation owner: the test timed out at 240.16 s with the normal 240 s limit.
- Two earlier full runs each had one failure. Full quick on this new base
  is NOT RUN pending resolution of the release blockers. Neither previous
  result covers this tree. The work is staged for integration only.
  No release, CI pass, native UI walkthrough, mobile runtime acceptance or
  publication claimed. Next close the FUR inspector and native Studio checks,
  collect platform and performance evidence, and coordinate the modeling
  and compute dependency reviews before rerunning strict audit and Mac quick.

### 2026-12-14 · Mac gate follow-up

Roadmap modeling-fur stays in progress. Verify the merged tree with the independent
sparse navigation fixture groups exposed to CTest. Preserve every case and the
existing 240 s per-test limit. Keep the executable's default full-suite behavior.

### 2026-12-14 · Navigation and Studio verification

Branch `feature/aiv20261213_fur_integrate`, implementation
`38b435b805d7b6c16fe3cc139efd314033e3c379` on
`892859d90d4e5d63d570f61efc030d5b49f027f4`. [Draft PR 575](https://github.com/chromealex/AIVERSE/pull/575).

- In `CMakeLists.txt` and `tests/libraries/nav_sparse_anyangle.cpp`, the five
  independently seeded fixture groups run separately under the same 240 s
  timeout. No arguments still executes every check. An unknown group exits 2.
  No engine algorithms, seeds, sample counts, save formats or APIs changed.
- CMake on this Mac selected x86_64. The original executable outside CTest
  completed in 383.6 s. CTest with the new groups passed 5/5, max 223.58 s.
  A separate Debug cache configured with `-DCMAKE_OSX_ARCHITECTURES=arm64`
  completed the entire executable in 130.11 s. Compared all ten printed
  summaries after removing timings. Original, grouped and native runs matched.
- See `docs/evidence/modeling-fur-mac-nav-studio.json` and its log for the
  focused 6/6 CTests, MCP audit, WebView run, site, skills and UI checks.
  The recorded command reruns the focused checks and reads the earlier navigation
  and WebView logs. The full arm64 quick gate was launched on this source.
- CI caught a second reader of AIVERSE_MACRO_SSAA in Model Viewer.
  `python3 tools/flags/runtime_flags.py --update` regenerated one row in
  `docs/runtime-flags.md`. The catalog check then passed with 362 flags.
  Terrain native output is identical on the base and candidate but both differ
  from stage 23 at byte 1707. Next test parity on both pinned lighting revisions.
  Feature audit, platform, performance and publication remain open.

### 2026-12-14 · PR 575 shader parity

- Branch `feature/aiv20261213_fur_integrate`, implementation
  `d4384ff8657b40b591f04fc07e6e965bbffedd9a`.
  [Terrain run](https://github.com/chromealex/AIVERSE/actions/runs/49230209606)
  first differed at byte 1707. Compiled base 892859d90d and candidate outputs
  were identical (47,967,864 bytes). The stage 23 snapshot emits 47,532,311 bytes.
  Changing LightShaders.h alone did not reproduce parity. Both Shaders.h
  and LightShaders.h supply embedded code. The comparison needs the same
  inputs on both sides.
- In `.github/workflows/web-terrain-shader-storage.yml` compare the
  original stage 23 build with current factories using stage 23 lighting.
  Separately compare the actual checkout with stage 23 factories using
  the two lighting headers from 495dbfe4dd and their Metal macro header.
  Both references are pinned. The Web opt-out comparison remains intact.
  No shader, runtime or permissions change.
- The first local shell extraction included an unrelated checkout key.
  Repeated from the committed workflow with only its shell blocks and
  bash -e. All seven 270-variant runs and three byte comparisons passed.
  The runtime flag catalog (362), layer guard, six focused tests, shadow
  controls, registry, skills, site and web tests passed. See the command
  and log at `docs/evidence/modeling-fur-mac-ci-parity.json`.
  Next verify the GitHub rerun and full Mac quick. Feature readiness
  remains blocked by unverified runtime and release checks.

### 2026-12-14 · Native Mac gate after main sync

- Branch `feature/aiv20261213_fur_integrate`, implementation
  `a3a91500ef80aaa507a6ee1049f8d38b619af54a` with
  `cd5347f513ba836ddbc76329e6fc328c47b5922c`. Incoming changes included
  `engine/game/Vision.cpp`, `engine/actor/ActorBuildings.cpp`,
  `tests/render/model_parallel_jobs.cpp` and the navigation GPU fixture.
  No overlap with the FUR scope in `docs/features/modeling-fur.json`.
- Both Mac runs passed. Configured a new Debug build with
  `-DCMAKE_OSX_ARCHITECTURES=arm64` because the default CMake produced
  translated x86_64 executables. Ran `./run-tests.sh --quick --build-dir "$A"
  --jobs 20 --ctest-jobs 4` on 38b435b805, then repeated with 14 build jobs
  on a3a91500ef. Each had 1000 passes, zero failures, six skips.
  The second run completed studio_session in 42.71 s and the longest
  navigation group in 92.96 s. The exact skipped names and test summary
  are in `docs/evidence/modeling-fur-mac-quick-arm64.log.txt`.
  The report extracts the completed runner log after checking its commit.
- On e8f4a22772 the PR passed [terrain](https://github.com/chromealex/AIVERSE/actions/runs/49234097188),
  [site](https://github.com/chromealex/AIVERSE/actions/runs/49234097034) and
  [Web model](https://github.com/chromealex/AIVERSE/actions/runs/49234097104).
  [Linux arm64](https://github.com/chromealex/AIVERSE/actions/runs/49234097161/job/151464840394)
  and [Linux x64](https://github.com/chromealex/AIVERSE/actions/runs/49234097161/job/151464840498)
  each passed 948 tests including FUR, MCP and the large sparse fixture.
  The Android and browser jobs passed without dedicated FUR runtime checks.
- [PR 575](https://github.com/chromealex/AIVERSE/pull/575) remains draft.
  No publication or merge. Runtime frame cost and overdraw, Android engine,
  Vulkan and browser FUR checks, and publication remain pending. The strict
  audit also reports pending modeling and compute dependencies and pre-existing
  roadmap conflicts. Keep these separate from the green Mac gate.
