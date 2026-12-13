# gamecore-view-modules — initial handoff (#330)

Base a3d955776f. Code commit b3f358e6387a8e3e5075e14c9fa59bf279a350cb on `feature/issue-330-more-modules`;
follow-up commit after it (see `git log`): stub shadow-source equivalence, generated maps keep roads, CI smoke form.

## Scope (issue #330 follow-up: roads, vehicles, TopDown, Rts2DView)

- `roads`: new module `AIVERSE_GAME_WITH_ROADS`. Gates `engine/roads/RoadView.cpp` (spline road presentation) in
  `aiverse_roads_view`. `RoadKit.cpp` stays because `GameShoreView` builds water shores with the road kit. The road
  data library `aiverse_roads` stays because traffic and driving parse `roadNetwork` themselves; those objects are
  already left out by the linker when `traffic` and `driving` are off. Stub: `engine/game/disabled/RoadView.cpp`.
  Data: map `roadNetwork` (rules `roadNetwork` is the unrelated grid road of building games), and generated maps
  conservatively, like the raid, driving and actor predicates.
- `2d-view`: new module `AIVERSE_GAME_WITH_2D_VIEW`. Gates `GameSprites.cpp` and `GameTileView.cpp` (`Rts2DView`) in
  `aiverse_game_view`; `GameSpriteShadow.cpp` stays. Stub: `engine/game/disabled/Rts2DView.cpp`. Data: rules `types`
  with a `sprite` block (top level or in `view`), map `tiles`, and generated maps (the city generator writes tiles).
- vehicles: no new module. Stage 9 of #351 split `engine/vehicles` into objects; outside `VehiclePersistence.cpp`
  (save pools in `Save.cpp`) every caller is in an already gated system (driving, traffic, actor systems, city
  client). The static linker already leaves the rest out when those are off. Measure, do not gate.
- TopDown: already gated as `direct-control` (#351, renamed in #407). No change.

## Changes

- `aiverse_game_module()` accepts an optional `TARGET <library>`; existing calls are unchanged.
- `tools/aiversebuild`: `kSimModules` rows, `keepUnknown()` and the older-explicit-list rule include both modules.
  Scene clients turn them off through the existing loop.
- Stubs never throw: both are presentation only, so a client built without them still plays the same simulation
  and prints `[roads] ...` / `[2d-view] ...` with the module name to add (build-testing contract: readable error or
  safe fallback). A throw would be uncaught: `setTiles` and `setTerrainDetail` run after the match-start `catch` in
  `GameClientMatch.cpp`. Each stub matches the real view with no data, including the sun VSM caster-source
  rejection of an inactive road view in `drawPrepared`. Sprite types without the module use their 3D look.
- Tests: `tests/build/progression_module_evidence.cpp` covers `roadsMapModuleUsed`, `view2DModuleUsed`,
  `view2DMapModuleUsed`.
- CI: `gamecore-progression-module.yml` adds roads-off and 2d-view-off link, size and smoke steps;
  `tools/gamecore_wasm_size.py` knows both stages.
- Docs: `docs/overview.md` packaging section.

## Verification

Windows, MSVC 2022 (Debug), at aeb2a0399f; no fix was needed:

- Evidence test: `cl /std:c++20 /EHsc /W4 /WX` of `tests/build/progression_module_evidence.cpp engine/data/Json.cpp
  engine/core/Fixed.cpp`: PASS (`... driving, roads and 2d-view module evidence`).
- Preset `windows-msvc` (tests ON, both modules ON): targets `aiversebuild aiverse_game_view aiverse_client
  aiverse_tests` built; `ctest -R ^aiverse_tests$`: passed (606 s).
- Packaged client tree (editor, tests, headless, server, HTML5 Studio, tools OFF; actor systems ON, so
  `apps/actor/client.cpp` is compiled), target `aiverse_client`: roads OFF, 2d-view OFF, both OFF and both ON all link.
- `aiversebuild --target web --check-engine-modules` with `["auto"]`: road_race template selects `roads` (not
  `2d-view`), tiles2d template selects `2d-view` (not `roads`), skirmish selects neither; road_race with an older
  explicit list without `roads` keeps `roads`.
- Also run: `tools/agents/check_feature.py` (0 errors), `tools/layers/check_layers.py` (OK),
  `tools/view/check_view_dependencies.py` (OK), `tools/genre/check_engine_genre_free.py` (no hit in changed files;
  two existing render header hits are on the base too).

Web, after merging main 45c8b39ecd (Emscripten 6.0.13, skirmish package, `aiversebuild --target web`):

- `--check-engine-modules`: `["auto"]` gives `AIVERSE_GAME_WITH_ROADS=OFF`, `AIVERSE_GAME_WITH_2D_VIEW=OFF`;
  `["auto","roads","2d-view"]` gives both ON.
- `index.wasm`, auto vs auto+roads+2d-view: raw 10,797,734 vs 11,066,226 (-268,492, -2.4%), gzip -9
  4,281,856 vs 4,403,107 (-121,251, -2.8%), brotli -q 11 3,154,195 vs 3,247,087 (-92,892, -2.9%).
- The auto build runs on a Galaxy J5 (Chrome, skirmish valley, 45 s bench): 14.0 and 14.5 FPS, first map frame
  about 4.9 s on a warm cache; no `[roads]` or `[2d-view]` stub line.

Not run: a packaged client started on a map with roads or sprites without the module, macOS.

## Next step

PR with these measurements.
