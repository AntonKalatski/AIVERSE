# modeling-texture-bake — Stage 1 handoff (texture baking in the modeling library, 4.1.0)

Owner: studio. Branch `claude/project-thread-pgamx1` from `main` after the modeling library landing (06ba516f).
Stage commits: `2323a8e87c7be6257d86e6425f2ea2f6e9e99112` (code, tests, docs, example),
`0c0b343989ddb7f65b1c415f3f6d40b87935106d` (GPU fixture source made bumpier so occlusion varies). Roadmap
`studio/modeling-bake` (target 4.1.0) set in-progress; flip to done on landing.

## What changed

- `libraries/include/aiverselib/modeling/TextureBake.h`: CPU reference kernels. `makeBakeSource` (source triangles in
  FloatBoxHierarchy order, cosine direction table, 64 rotations), `bakeTraceTexel` (cage ray from `distance` outside
  back through the target, first source triangle facing the ray by summed vertex normals; tangent-space normal,
  interpolated curvature, signed height, hemisphere occlusion with hash-rotated directions; a miss keeps a flat normal
  and occlusion 1), `bakeWearTexel` (edge wear, dirt, chips with lattice noise), `weldedCurvature` (ratio of sums).
- `GpuTextureBake.h`: GPU twins, same formulas (catalog `modeling.texture_bake_trace`, `modeling.texture_bake_wear`,
  Tolerance; `modeling.texture_bake_setup` exempt).
- `libraries/modeling/TextureBake.cpp`: document key `bake` (source, resolution, maps, distance, aoSamples, aoDistance,
  padding, lods, wear preset/object), UV rasterization, threads, dilation, images and material copies
  `<material>.<node>[_lod<k>]`; `build()` calls `applyTextureBakes` after finalize and reports `textureBakes`.
- MCP `modeling_texture_bake` (thumbnails, set/remove node bake, save with expectedRevision), Studio
  `ModelingBakePanel.tsx` inside the modeling workbench, skill, docs (`docs/modeling.md` Texture baking,
  `docs/compute-gpu.md`), example `examples/modeling/texture-bake.json`.

## Tests (real, Linux GCC Release, container; lavapipe / llvmpipe)

Record `docs/evidence/modeling-texture-bake-0c0b3439.json`: ctest `modeling|model_inspector|surface_proxy|
compute_twin_catalog` 16/16 PASS (new `modeling_texture_bake` 848 checks; `modeling_authoring` 645 checks with the MCP
op), `aiverse_compute_gpu_vulkan` and `aiverse_compute_gpu_gles` PASS (texture bake fixture: 24,000 texels, 25,280
source triangles, error 0 on normals, occlusion, curvature and wear). Studio web: `npm run typecheck`, `npm run build`
pass. MCP registry audit for the manifest: registered. Frames: `aiverse_modelview` on Vulkan (lavapipe, Xvfb):
`docs/devlog/media/2026-12-12-modeling-texture-bake/`.
NOT RUN: Metal (`compute_gpu_metal`), Mac/Windows/Android, Studio WebView screenshot, full suite.

## Found on the way

- The first two-sided trace (outward + inward ray, nearest hit) produced bogus occlusion where the target lay inside
  the source by more than `distance` (inward ray hit back faces): replaced by one front-facing cage ray.
- Mean-of-ratios curvature blew up on tiny marching-tetrahedra edges: switched to ratio of sums.
- `bevelBox` with few `steps` interpolates face positions toward the bevel corners (target inside the source by
  centimetres): the example uses `steps` 4 and `distance` 0.04.

## Next

Landing: squash into main on the user's card, devlog entry with the frames, roadmap `modeling-bake` done, feed, site.
Mac gate (compute_gpu_metal) via the coordinator. Possible follow-ups: GPU path inside Studio host when a device is
available, multiple UV sets, cage meshes.
