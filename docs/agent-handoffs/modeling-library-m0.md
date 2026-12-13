# modeling-library — Stage M0 handoff (core moved to the libraries layer)

Owner: studio. Branch `claude/project-thread-c1zkqs`. Stage commit `62cffcd5198659f62f998da4af68de41bd41d0f6`.
Target release 4.1.0; scope decided by the user: all stages M0–M8 (plan in `docs/modeling.md`).
Landing: hold the squash into `main` until 4.0.0 is tagged (4.1.0 work rule).

## What changed

- `tools/modeling/{Modeling,Inspector}.h` → `libraries/include/aiverselib/modeling/`; the ten core `.cpp` files →
  `libraries/modeling/`. Target `aiverse_modeling` (alias `AIVERSE::lib_modeling`) now also exports
  `libraries/include`. All includes switched to `<aiverselib/modeling/...>` (apps, tests, tools, one evidence copy).
- `Export.cpp` no longer includes `tools/branding/BrandImage.h`: it calls `stbi_write_png_to_func` from a static
  stb_image_write copy, the same encoder and default compression level `branding::encodePng` used, so GLB bytes
  are unchanged by construction (not byte-compared against main in a separate run).
- Surface proxies (`tools/modeling/SurfaceProxy.*`) stay a host tool in new target `aiverse_surface_proxy`
  (links `aiverse_modeling` + `aiverse_branding`); editor core, `aiverse_surface_proxy_preview` and
  `aiverse_geometry_bench` link it. `aiverse_vivid_human_wardrobe_tests` now links `aiverse_branding` itself
  (it used to get it transitively through the modeling library).
- Roadmap `studio/modeling-library` (in-progress, target 4.1.0), manifest `docs/features/modeling-library.json`,
  feature-policy entry; policy `api_paths` of measure/section/xray/annotate/modeling-volume-csg point to the new
  header paths. Docs: `docs/modeling.md` (location + plan), `docs/model-inspector.md`, skill `aiverse-modeling`,
  ownership row in `docs/agents/contracts/workflow-parallel.md`.

## Tests (real, Linux GCC Release, container, CPU only)

Record: `docs/evidence/modeling-library-m0-62cffcd5.json`. ctest `modeling|model_inspector|surface_proxy|
vivid_human_wardrobe|vivid_face_shape`: 8/8 PASS (modeling_authoring 630 checks, model_inspector,
model_inspector_mcp, modeling_volume_csg, modeling_forma, surface_proxy, vivid_human_wardrobe, vivid_face_shape).
Static: `tools/layers/check_layers.py` OK, `tools/libraries/catalog.py check`, `tools/skills/catalog.py check`,
`tools/agents/check_contracts.py`, genre and numeric-mode guards unchanged, `check_feature.py` 0 errors.
NOT RUN: full engine suite, `aiverse_tests`, Studio native/HTML5 builds, macOS/Windows/Android (Mac and Android go
through the coordinator), MCP registry audit (no new tools in M0).

## Next

M1: SDF volumes — sparse bricks up to 512³, smooth booleans with radius `k`, new field primitives and domain
operations, shell, mesh → field via `engine/bake/MeshDistanceGrid.h`; GPU twins for field evaluation and surface
extraction (generalising the Caverns marching tetrahedra), tolerance-checked against the CPU reference.
