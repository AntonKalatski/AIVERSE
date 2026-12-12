# modeling-library — Stage M4 handoff (UVs, materials, LOD)

Owner: studio. Branch `claude/project-thread-c1zkqs`. Stage commit `4878861d3318d760a04ffe912771197376eb6506`. Target 4.1.0; landing held until 4.0.0
is tagged.

## What changed

- `MeshOps.cpp`: `unwrap` modifier (xatlas on the welded surface, packed into [0,1]², corners keep normals and other
  attributes, deduplicated by atlas vertex + normal). Linked with `aiverse_xatlas` when built (host builds);
  GPU-TWIN exempt note covers it (third-party import-time, like decimate).
- `Document.cpp`: material `preset` (13 presets, explicit keys win; catalog `materialPresets`); document `lod` chain
  (1–4 levels, decreasing `maxPixels`, per-node `"lod":false`, skinned nodes skipped) building `MeshDef` LOD meshes.
- `Parts.cpp`: instance `materials` slot map (part material name → document material), then `material` default.
- `Export.cpp`: LOD levels written as `extras.aiverseLods` (the loader's preferred, genre-free key) instead of the
  legacy `rtsLods`, which the loader still reads.
- Docs: `docs/modeling.md` "Surface: UVs, materials and LOD"; skill.

## Tests (real, Linux GCC Release, container, CPU)

Record `docs/evidence/modeling-library-m4-4878861d.json`: ctest `modeling|model_inspector|surface_proxy|
compute_twin_catalog` 11/11 PASS, including new `modeling_surface` (269 checks: unwrap UVs in [0,1], packed area ≤ 1,
islands ≪ triangles, hard normals kept, tiny atlas rejected; presets + override + glass transmission, unknown preset
rejected, catalog; part material slots; LOD triangle counts decrease, thresholds kept, opt-out, GLB carries and reloads
the levels, increasing maxPixels rejected). GPU code unchanged since M2. NOT RUN: Mac/Windows/Android, full suite.

## Next

M5: live editing on pause — LivePatch kind for model documents (rebuild on the host, swap the model in the running
game), and Lua access to the modeling API for agents.
