# terrain-season-cover — stage 1 handoff

Owner: terraweave (view), physis (snow/ice authority), nereid (map water rise)
Branch/SHA: `claude/taiga-engine-hooks` at `c865ab26` (on top of `d7c23a09`, main `5c16a62`)
Requested by: the AIVERSE-Demo-Bear migration (stage 2: seasons, river ice, spring flood), user decision
2026-12-14: snow and ice belong to PHYSIS, the water level to NEREID.

Architecture/API:
- PHYSIS `SurfaceAuthority` (`engine/physis/Physis.h`): map `physis.snowIce: "external"` -> `install()` sets it; then
  only `physis::writeSnowIce(world, snowpack, ice)` / `writeSnowIce(world, x, z, snowpack, ice)` write
  `Surface.snowpack` / `Surface.ice`; `advanceSurface` keeps wetness. Throws if combined with the snowpack model.
- NEREID `lib::nereid::MapWaterLevel` (`engine/world/nereid/NereidMapWaterLevel.h`): rise of the map's baked water,
  `setMapWaterRise` once per tick by one writer, `mapWaterRise` for readers. Derived, not persistent.
- View: `terrain.cover` (`TerrainLook::Cover`; amount mode, or `"level": "physis"` threshold mode),
  `terrain.water.floodMax`; `SeasonSurface` copied in `sceneFromSim` (`seasonFromSim`, <= 256 cells a side),
  `TerrainRenderer::setSeasonCover` / `setWaterLift`, bytes in `tex3.a`, shader cover in GLSL + MSL.

Changed paths: see `docs/features/terrain-season-cover.json` `changed_paths`.

Tests (Linux Release, local build tree, real runs):
- `aiverse_tests game_season_cover`: 41 checks, 0 failed.
- `aiverse_tests terrain`: 738 checks, 0 failed. `aiverse_tests water`: 98 checks, 0 failed.
- `aiverse_physis_core_test`, `aiverse_physis_environment_test`, `aiverse_physis_climate_test`,
  `aiverse_physis_area_snowpack_test`: PASS.
- GLSL: all 24 terrain shader variants (tier 0-2, detail 0/1, GI 0/1) compile with glslangValidator (the shader
  file is unchanged since that run).
- NOT RUN: MSL compile, the merged-tree Mac quick gate, a real GPU capture of snow/ice, a save round trip.

Risks:
- An uneven PHYSIS grid recomposes the cover bytes (map cells) when its pattern changes; even grids never do.
- Threshold encoding over 2 x range halves the threshold resolution (1/63 of the range).
- `MapWaterLevel` moves only the drawn water; the baked cells (paths, naval layers) keep their extent.

Next: the Bear module writes snow/ice with `writeSnowIce` and the flood with `setMapWaterRise`; real capture from
the Bear web build; Mac quick gate before main.

## Stage 2: kUnitHidden unit flag (2026-12-14)

- Change: `engine/game/Components.h` UnitFlags gains `kUnitHidden = 1024`: the unit stays in the world with all its
  components (and in the checksum) but `sceneFromSim` (engine/view/game/GameView.cpp) leaves it out of the scene. A game
  module sets and clears it; the Taiga salmon are persistent entities hidden by it (cooldown, ice, distance) instead of
  being killed and respawned.
- Evidence: `aiverse_tests view_hidden_unit_flag` (linux Release): 7 checks, 0 failed (drawn, hidden but alive,
  checksum changes, shown again with the original checksum).
- NOT RUN: Mac quick gate, MSL, real GPU capture.
- Next: Bear stage 2 uses the flag for salmon; stage 3's hunt must skip units with kUnitHidden.
