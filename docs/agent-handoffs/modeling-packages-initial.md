# modeling-packages — stage 1 handoff (export model sets to the package catalog)

Owner: studio. Branch `claude/project-thread-5j3j9z` on main `06ba516f` (modeling library M0–M8). Target 4.1.0.
Stage commit `43ed69ac` (code), evidence commit `8c04ba67`.

## What changed

- `libraries/modeling/AssetPack.cpp`, `<aiverselib/modeling/AssetPack.h>`: `assetPackSpec` (catalog rules: id, SPDX
  licence list, 240-character summaries per language, allowed translation languages, relative mount, 1..256 models,
  "AIVERSE"/official reserved), `buildAssetPack` → files of a `models` package of AIVERSE-PACKAGES in the catalog's
  own schema 2 layout (as `models/terraweave-rocks`): `files/<name>.glb` with the pack LOD chain for documents
  without one (`extras.aiverseLods`), `files/catalog.json`, `files/source/*.model.json`, `files/thumbnails/*.jpg`,
  `preview.jpg` (1280 px contact sheet, ≤ 1 MB), `README.md`, `aiverse.package.json` (provides.models, viewer).
  Deterministic. `renderThumbnail` CPU fallback, GPU-TWIN exempt (offline I/O once per pack).
- `apps/editor/core/ModelingPackOps.cpp`: MCP `modeling_pack_list/get/save/export/publish`; packs persist in
  `models/packs/<id>.pack.json`, exports go atomically to `Builds/packages/models/<id>/`. Registered from
  `registerModelingOps` (one line).
- `tools/pkg/publish_package.py`: `--plan` (summary + 16-hex token over every file and the target) and
  `--confirm <token>` (clone catalog, refuse published version, copy, run the catalog's own `tools/catalog.py check`,
  commit on `pack/<id>-<version>`, push to the catalog if the gh user owns it else to a fork, PR via `gh api`).
  `--dry-run` stops before push.
- Studio: `ModelingPackExport.tsx/.css`, rendered under the Workbench in the Modeling panel (`ToolPanel.tsx`, one
  line); Export collects `modeling_preview` frames, Publish shows a confirmation dialog.
- Docs `docs/modeling-packages.md` (+ link in `docs/modeling.md`), skill reference
  `skills/visuals/aiverse-modeling/references/asset-packs.md`, example `examples/modeling/packs/tavern-props.pack.json`.
- Roadmap `studio/modeling-packages` in-progress (flip to done on landing); feature policy entry; devlog entry.

## Tests (real, Linux GCC Release, container)

- `docs/evidence/modeling-packages-43ed69ac.json`: ctest `modeling|model_inspector` 15/15 PASS, including new
  `modeling_asset_pack` (137 checks) and `modeling_pack_publish` (6 unittest cases).
- `docs/evidence/modeling-packages-mcp-8c04ba67.json`: `tools/mcp/audit_registry.py` on the built aiversemcp, the
  five tools registered.
- Manual: the tavern-props pack passed AIVERSE-PACKAGES `tools/catalog.py check` (44 packages, 0 errors) through
  `publish_package.py --dry-run`, and `catalog.py accept --dry-run` built its 825 KB archive.
- Studio web: `tsc --noEmit` and `vite build` pass; Chromium capture of the panel with the bridge forwarding
  `studio.op` to the real `aiverse_modeling` CLI (export + publish dialog). In that harness `modeling_preview` is
  unavailable, so previews were offline thumbnails.

NOT RUN: Mac quick gate, native Studio WebView (engine-frame previews), Windows, a real push/PR to the catalog
(needs the user's confirmation and gh on their machine).

## Next

Land into main by squash after the user's go; flip roadmap to done and regenerate the feed. Later: install a pack's
sources back into a project's `models/source/` from Studio, multiple preview images per pack.
