# Asset packs: models to the package catalog

Full reference: `docs/modeling-packages.md`.

1. Make sure every model exists as `models/source/<name>.model.json` (`modeling_list`) and looks right
   (`modeling_describe`, `modeling_preview`). Fix warnings such as floating parts before packing.
2. `modeling_pack_save {pack:{id, title, summary, license, authors, tags, models:[{name, title}]}}`. Write English
   texts and add `title-ru` / `summary-ru` (other languages: zh-CN, ja, ko, es, pt-BR, de, fr). Summary ≤ 240
   characters. Ask the user which licence applies; MIT is only the default. Never use "AIVERSE" as the author.
3. `modeling_pack_export {id}` (in Studio pass `previews` of `modeling_preview` frames). Check the report:
   triangles per LOD, `previewSource`, `warnings`. The pack is in `Builds/packages/models/<id>/`.
4. Publication changes a public repository: call `modeling_pack_publish {id}` WITHOUT `confirm`, show the user the
   summary (repository, `models/<id>`, files, size, licence) and wait for an explicit yes. Then call it again with
   `confirm` = the returned token. `dryRun:true` checks against the catalog without pushing.
5. Report the pull request link; the catalog owner accepts it with the label `accept`.

New version of a published pack: raise `version` in the pack, export and publish again (published versions are
immutable).
