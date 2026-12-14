# Asset packs: ready characters and scenes from the catalog

An asset pack is a content package of [AIVERSE-PACKAGES](https://github.com/chromealex/AIVERSE-PACKAGES) in the
category `characters` (VIVID digital humans: looks, built characters, wardrobe) or `scenes` (ready scenes,
prefabs, environments). The catalog format is in the catalog's `docs/manifest.md` ("Asset packs"); this page is
the engine side.

## What installing does

- `aiverse_pkg.py add <pack>` (Studio: Catalog, "Characters" or "Scenes"; MCP `package_add`) copies the pack to
  `content/packs/<id>/`. It is a **read-only library**: nothing is merged into project files, and the lock entry
  (`aiverse.lock`) stores the pack's typed `provides`, so hosts list its items without the package cache.
- Items stay where the pack put them. Paths are project relative (`content/packs/<id>/…`).
- Editing an item makes a **local copy under a free name**; the pack stays as published, so
  `aiverse_pkg.py verify` and updates keep working:

| Item | Copy goes to |
|---|---|
| look | `human-looks/<name>.json` (+ `.png`), the document unchanged |
| character, wardrobe | `content/Characters/<name>/`, `content/Wardrobe/<name>/` + `origin.json` |
| scene | `maps/<name>.json`, a `game.json` `maps` entry, and the prefabs its entities use (into `rules.json` `types`) |
| prefab | `rules.json` `types` (refused if a different type of that name exists) |
| environment | merged into the map given with `--map` (sky, light, fog, post, water keys) |
| model, material | used in place, never copied |

- Project files may contain `//` comments (templates do): a copy keeps a file's leading `//` lines and says in
  `note` when comments inside the JSON were lost on rewrite.
- `remove` refuses while project files still name `content/packs/<id>/`; `remove --force` removes anyway.

## Commands

```sh
python3 tools/pkg/aiverse_pkg.py --json search --category characters
python3 tools/pkg/aiverse_pkg.py --json add vivid-actors --project <project>
python3 tools/pkg/aiverse_pkg.py --json assets --project <project> [--type looks] [--pack vivid-actors]
python3 tools/pkg/aiverse_pkg.py --json copy vivid-actors/looks/ama --project <project> [--name hero]
python3 tools/pkg/aiverse_pkg.py --json copy nature-scenes/environments/dusk --project <project> --map maps/main.json
```

MCP on the open project: `pack_assets {type?, pack?}`, `pack_copy {pack, type, item, name?, map?}`,
`scene_add_from_pack {pack, scene, name?}`; `package_search` reports `counts` per pack and the author.

## Studio

The **Catalog** window has the categories Characters (VIVID) and Scenes. A pack page shows its previews,
version, dependencies and contents; once installed, its items are listed with thumbnails and one button each:
"Make a copy" (looks, characters, wardrobe), "Add to project" (scenes), "Apply to map" (environments, with the
target map), "Add to rules" (prefabs). The Character Creator plugin finds `VividHeads/` and `VividActors/`
libraries inside packs as well as in `content/` (your own copy wins).

## Trust

Packs carry no code. The author shown is the GitHub owner of the archive, verified only if listed in
`tools/studio-plugins/verified-authors.json` and downloaded from that account or from AIVERSE-PACKAGES; the
manifest's `official` / `authors` are never trusted alone (same rule as Studio plugins).

## Published packs

| Pack | Contents | Licence |
|---|---|---|
| `vivid-actors` | 14 people as animated full-body actors, six hairstyles each, one look per person | CC0-1.0 |
| `vivid-heads` | the same 14 people as portrait heads | CC0-1.0 |
| `nature-scenes` | three 96×96 TerraWeave maps (alpine-meadow, pine-forest, rocky-lake), 18 tree/rock prefabs, environments day/dusk/overcast; needs terrain-pbr, terraweave-rocks, terraweave-trees | MIT |

The VIVID packs are built from MakeHuman CC0 assets by `tools/vivid-dna-import/build_head_library.py`, then
`tools/vivid-dna-import/catalog_packs.py <VividActors.zip|VividHeads.zip> <catalog>/characters/<id>` writes the
pack folder (looks checked against the engine's appearance controls). MetaHuman exports cannot go into the
catalog (Epic licence).
