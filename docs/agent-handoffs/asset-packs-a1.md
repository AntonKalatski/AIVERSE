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
Next: nature-scenes pack (scenes/prefabs/environments), then flip roadmap asset-packs to done.
