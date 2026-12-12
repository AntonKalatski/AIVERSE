# Handoff: models from a picture, 3D text and logos (4.1.0)

Owner: studio (modeling library). Branch `claude/project-thread-ebcy3f` on main `206c8aff`. Target 4.1.0.
Roadmap `studio/modeling-from-image`, `studio/modeling-text-logos` (done with this landing).

## Stage commit

`45ac2f65` — code, tests, skill, examples, docs.

- `libraries/modeling/Outline.cpp`, `<aiverselib/modeling/Outline.h>`: geometry kinds `text`, `svg`, `outline`;
  extrusion with chamfer/round bevel; `<aiverselib/modeling/GpuOutline.h>` ring twin (`modeling.outline_extrude`,
  Tolerance); parsing/triangulation exempt (`modeling.outline_triangulate`). Fonts embedded by
  `cmake/ModelingEmbedFonts.cmake` (Inter Regular/SemiBold from `third_party/fonts/inter`).
- `libraries/modeling/ImageMatch.cpp`, `<aiverselib/modeling/ImageMatch.h>`: CPU view renderer, silhouettes,
  comparison with hints and overlay, contours, lathe profile; `<aiverselib/modeling/GpuImageMatch.h>` twins
  (`modeling.view_raster` Tolerance, `modeling.silhouette_match` BitExact); contours exempt (`modeling.image_contour`).
- MCP `modeling_view`, `modeling_reference`, `modeling_outline` (`apps/editor/core/ModelingImageOps.cpp`), Studio
  allowlist, Workbench section `apps/studio-web/src/panels/ModelingReferencePanel.tsx`.
- Shared files touched minimally: `Geometry.cpp` (one dispatch line), `Document.cpp` (catalog kinds),
  `ModelingOps.cpp` (project root for font/SVG paths), `Workspace.cpp` (op registration).
- Skill references `image-to-model.md`, `text-and-logos.md`; examples `shop_sign.lua`, `logo_badge.lua`, `vase_from_picture.lua`
  + `examples/modeling/reference/vase.png`; `docs/modeling.md` sections.

## Evidence (Linux GCC Release container)

- `docs/evidence/modeling-image-text.json`: ctest `modeling|model_inspector|surface_proxy` 18/18 pass
  (incl. `modeling_image_text` 62 checks, `modeling_image_text_mcp` 10, `modeling_examples`, `modeling_asset_pack`).
- `docs/evidence/modeling-image-text-gpu.json`: `aiverse_compute_gpu_vulkan` (lavapipe) and
  `aiverse_compute_gpu_gles` (llvmpipe, `EGL_PLATFORM=surfaceless`): view raster 0 ids differ / depth error 0,
  silhouette classify+compare bit-identical, outline rings error 0; "COMPUTE GPU twins PASS" on both.
- Studio web `tsc --noEmit` passes; Chromium capture of the section with `studio.op` forwarded to the real
  `aiverse_modeling` CLI (devlog frame `studio-panel.jpg`).
- `compute_twin_catalog` fails on main itself (AssetPack.h/.cpp exempt markers not in the catalog, from the
  modeling packages landing); the five new rows of this branch pass.

## NOT RUN

Mac / Metal twins, Windows, native Studio window, full aiverse_tests suite.

## Next

Mac quick gate on the merged tree. Possible follow-ups: SVG strokes (offset to fill), picture colours to materials,
several pictures at once in one comparison call.
