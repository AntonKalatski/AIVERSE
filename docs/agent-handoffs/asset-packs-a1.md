# asset-packs — A1/A2 handoff (engine install + Studio Catalog + VIVID packs)

Owner: build. Branch `claude/project-thread-xetwr6` (AIVERSE). SHA: see the commit that adds this file.

Catalog side (AIVERSE-PACKAGES): A0 format landed in #15 (f7d98d5: categories `characters`, `scenes`, typed
`provides`, `catalog.py check_pack`, counts in index). First packs `vivid-actors` 1.0.0 and `vivid-heads` 1.0.0
(CC0, 14 MakeHuman people × 6 hairstyles + clay, one look per person) accepted in #16 (7b3ac05).

Engine side:
- `tools/pkg/asset_packs.py`: lock fields, `assets`, copy rules (looks → human-looks unchanged; characters/wardrobe →
  content/Characters|Wardrobe + origin.json; scenes → maps + game.json + prefabs; prefabs → rules types;
  environments → --map), reference scan for remove, author/verified rule (reads tools/studio-plugins/verified-authors.json).
- `tools/pkg/aiverse_pkg.py`: `assets`, `copy`, `remove --force`, counts/author in search/info.
- `apps/editor/core/PackageOps.cpp`: MCP/Workspace ops `pack_assets`, `pack_copy`, `scene_add_from_pack`.
- Studio Catalog window (`CatalogPanel.tsx`, `assetPacks.ts`), RU block in locale.ts, demo data in mock.ts.
- `tools/vivid-dna-import/catalog_packs.py`: builds the VIVID pack folders from build_head_library.py zips.
- Docs `docs/asset-packs.md`, `docs/packages.md`, skill `aiverse-packages`.

Tests (Linux, this branch):
- `python3 tools/pkg/test_asset_packs.py` → asset packs test: ok; `python3 tools/pkg/test_aiverse_pkg.py` → ok.
- `apps/studio-web`: `npx tsc --noEmit` clean, `node --test tests/assetPacks.test.mjs` 4/4, `npm run test:mock` 15/15, `npm run build` ok.
- aiversemcp (Release, Linux): tools/list has the three ops; `open_game` + `pack_copy vivid-heads/looks/ama` +
  `human_look_get ama` returned the look (engine parser accepts pack looks; found and fixed: copies must not add keys).
- Catalog: `python3 tools/catalog.py check` 45 packages 0 errors, `tools/test_catalog.py` ok.
- Mac quick gate (branch + origin/main 55818b05 merged locally, Release): test_asset_packs ok, test_aiverse_pkg ok;
  studio-web tsc ok, test:assets 25/25, test:mock 15/15, build ok; aiversemcp + aiverse_studio built; ctest -R
  "aiverse_pkg|asset_packs" 2/2. Real `add vivid-heads` from the catalog into a temp project (fps-arena template):
  175 files, `assets --type looks` 14, `copy .../looks/ama` ok, `verify` exit 0; `remove` removed it (no references).
  aiversemcp: open_game, pack_assets 14 looks, pack_copy iris (free name), human_look_get iris ok (147 values).
  Studio launched with the project (no focus steal); the Catalog window itself was not clicked on the Mac.
  Warning seen: the pack wants engine 4.1.0+, the checkout reports 4.0.0 (goes away when the version is raised).
- NOT RUN: Windows.

Risks: `nature-scenes` pack not built yet (scene/prefab/environment copy paths are covered by tests only).
Next: done (see A3 below).

## A3 — nature-scenes (2026-12-13)
AIVERSE-PACKAGES #17 accepted (490e611): nature-scenes 1.0.0, MIT, 3 scenes / 18 prefabs / 3 environments, built on
the Mac with aiversemcp (map_new, terraweave_generate, terrain_sculpt/paint, terrain_scatter). Mac check in a clean
Wildfire project: pack_assets 3/18/3, scene_add_from_pack pine-forest (map + game.json + 12 prefabs), environments/dusk
onto maps/forest.json, map_validate 0 errors in a new process, client frames with real models
(docs/devlog/media/2026-12-13-nature-scenes/). Fix: copied environments/prefabs drop every title-*/description-* key
(test_asset_packs ok on Linux). Known: map_validate in the same aiversemcp session after scene_add_from_pack does not
reread rules.json (engine Workspace, not fixed here). Roadmap asset-packs → done.
Mac catalog install of nature-scenes into a Wildfire template project: add (with terrain-pbr, terraweave-*,
vegetation-pbr), assets 3/18/3, environments/day onto maps/forest.json (no title* keys), verify exit 0 — PASS;
copy scenes/rocky-lake FAILED: template rules.json starts with // comments. Fixed: asset_packs reads project JSON
with comments (same rules as the engine), keeps the leading // lines on rewrite and reports in `note` when comments
inside the JSON were lost; test_asset_packs covers it. Mac re-check on 1de3363c: tests ok; copy rocky-lake into the
commented Wildfire project ok (header kept, verify 0), scene_add_from_pack pine-forest ok, map_validate 0 errors in a
new process; an inner comment produced the note as designed.
