# Modeling asset packs: export models to the package catalog (4.1.0)

A set of models made in the modeling library (`docs/modeling.md`) becomes one **asset pack** of the package
catalog [AIVERSE-PACKAGES](https://github.com/chromealex/AIVERSE-PACKAGES): a content package of category
`models` in the catalog's own format (schema 2, `docs/manifest.md` there; the same layout as the official
`models/terraweave-rocks`). Nothing here defines a second package format. Other projects install the pack with
`aiverse_pkg.py add <id>`, Studio's Catalog or the MCP operation `package_add`.

## What a pack contains

`Builds/packages/models/<id>/` of the project after `modeling_pack_export`:

| Path | Content |
|---|---|
| `aiverse.package.json` | `schema` 2, `kind` content, `category` models, English `title`/`summary`/`description` with `-<lang>` translations, `license`, `minEngine` (4.1.0), `authors`, `tags` (+ `modeling`), `provides.models` (the GLB files), `dependencies`, `install.mount` (default `models/<id>`), `previews`, `viewer` (`kind` models, one item per model, so the catalog site gets a 3D preview) |
| `README.md` | what it is, install command, a table of models with triangles per LOD, licence and authors |
| `preview.jpg` | contact sheet of all models, 1280 px wide, under 1 MB (catalog limits 640..2400 px, 1 MB) |
| `files/<name>.glb` | each model, self-contained GLB with nodes, PBR materials, skins and clips; coarser LOD meshes in `extras.aiverseLods` |
| `files/catalog.json` | per model: file, titles, triangles per LOD, LOD thresholds, bounds, materials, clips, size, GLB and document fingerprints, preview source |
| `files/source/<name>.model.json` | the editable modeling document as authored (optional, `includeSources`) |
| `files/thumbnails/<name>.jpg` | 256 px picture of each model (optional, `thumbnails`) |

`files/` is the payload: the catalog's `accept` workflow turns it into the release archive and it never enters the
catalog's main branch.

LOD: a document without its own `lod` chain gets the pack's chain (default two levels, ratio 0.5 at 300 px and
0.2 at 100 px; `"lod": false` exports single meshes). The source documents in `files/source/` stay as authored.

Previews: Studio renders every model with the engine (`modeling_preview`) and passes the frames to the export, so
the catalog shows real engine frames. Headless calls (aiversemcp, CLI, tests) without frames get an offline
thumbnail of the exported model (`renderThumbnail`, flat-lit z-buffer, framed like the editor preview);
`catalog.json` `previewSource` says which (`engine`, `cpu` or `mixed`).

Building a pack is deterministic: the same documents and spec give byte-identical files.

## Pack definition

Saved in the project as `models/packs/<id>.pack.json` (the project's persistence for packs):

```json
{
  "id": "tavern-props", "version": "1.0.0",
  "title": "Tavern props", "title-ru": "Реквизит таверны",
  "summary": "Crate, barrel, chair and lamp with three LODs.", "summary-ru": "Ящик, бочка, стул и лампа с тремя LOD.",
  "description": "Optional longer text.",
  "license": "CC0-1.0", "authors": ["Your Name"], "tags": ["props", "wood"],
  "models": [{"name": "crate", "title": "Crate", "title-ru": "Ящик"}, "barrel", "chair", "lamp"],
  "lod": {"levels": [{"ratio": 0.5, "maxPixels": 300}, {"ratio": 0.2, "maxPixels": 100}]},
  "includeSources": true, "thumbnails": true
}
```

Rules checked before anything is written (the same as the catalog's `tools/catalog.py check`): id 2..63 lowercase
letters, digits or `-`; version and `minEngine` `MAJOR.MINOR.PATCH`; title and summary required, summaries up to
240 characters in every language; translations only for `ru`, `zh-CN`, `ja`, `ko`, `es`, `pt-BR`, `de`, `fr`;
licence one of MIT, BSD-2-Clause, BSD-3-Clause, Apache-2.0, Zlib, CC0-1.0, CC-BY-4.0, OFL-1.1; `mount` relative
inside the project; 1..256 models, each existing in `models/source/`. `"AIVERSE"` as an author and the `official`
flag are reserved for the catalog owner.

## MCP operations

| Operation | What it does |
|---|---|
| `modeling_pack_list {}` | pack definitions of the project, version, title, model count, whether an export exists |
| `modeling_pack_get {id}` | saved definition and the spec with defaults |
| `modeling_pack_save {pack}` | validate and save `models/packs/<id>.pack.json` |
| `modeling_pack_export {id \| pack, previews?}` | build the pack into `Builds/packages/models/<id>/` (replaced atomically); `previews` is `{model: base64 PNG/JPEG}` of engine frames; returns the report (models, triangles, files, bytes, previewSource, warnings from `modeling_describe`), manifest and file list |
| `modeling_pack_publish {id, repo?, confirm?, dryRun?}` | publication, see below |

## Publication needs the user's confirmation

`modeling_pack_publish` without `confirm` changes nothing: it checks the exported folder and returns a summary
(repository, target folder `models/<id>`, branch `pack/<id>-<version>`, files with sizes, licence) and a
confirmation token. The token is a digest of every file of the folder plus the target, so it covers exactly what the
user saw; any change needs a new summary. Only a second call with that token publishes:

1. clone the catalog (`chromealex/AIVERSE-PACKAGES` or `repo`), refuse a version that is already published;
2. copy the pack into `models/<id>/` and run the catalog's own `tools/catalog.py check`;
3. commit on `pack/<id>-<version>`, push (to the catalog when the signed-in GitHub account owns it, else to the
   account's fork) and open a pull request.

The catalog owner then accepts it with the label `accept`; the release `<id>@<version>`, `versions.json` and the
`index.json` entry are created by the catalog's workflows. `dryRun: true` does steps 1–3 without push and pull
request. Agents must show the summary to the user and pass the token only after the user explicitly agreed; Studio
asks in a dialog. Needs git and the gh CLI signed in. The same flow from a shell:

```sh
python3 tools/pkg/publish_package.py --package <project>/Builds/packages/models/<id> --plan
python3 tools/pkg/publish_package.py --package <project>/Builds/packages/models/<id> --confirm <token>
```

## Studio

Modeling panel → **Package catalog** (below the Workbench): pick or create a pack, fill texts, licence, authors and
tags, tick the models, choose the LOD chain and sources, then **Save**, **Export pack** (renders engine previews,
shows the report) and **Publish to catalog…**, which opens a confirmation dialog with the summary before anything is
pushed.

## Native API

`<aiverselib/modeling/AssetPack.h>` (link `AIVERSE::lib_modeling`): `assetPackSpec`, `buildAssetPack(spec, inputs)`
→ `{manifest, catalog, files, report}`, `renderThumbnail`, `encodeJpeg`, `contentHash`. The library writes no
files; the editor operation writes the returned list.

GPU twin: exempt. Pack export is offline I/O run once per pack (GLB, JSON, JPEG); the CPU thumbnail is only a
fallback when no engine frame is supplied. Nothing here runs per frame or feeds the simulation
(`GPU-TWIN: exempt` comment in `libraries/modeling/AssetPack.cpp`).

Tests: `modeling_asset_pack` (spec rules, layout, LOD counts, GLB round trip, previews, determinism, MCP operations,
publish plan and refused token) and `modeling_pack_publish` (`tools/pkg/test_publish_package.py`: plan, token,
catalog check, commit, push to a local catalog, refused published version and official flag).
