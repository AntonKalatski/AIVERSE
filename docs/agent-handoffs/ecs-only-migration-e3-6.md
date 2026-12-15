# ECS-only migration E3.6 — GameCore keeps no world data; the strategic campaign runs on entities (2026-12-15)

Branch `claude/project-thread-pmoarn`. Plan: `docs/agents/ecs-only-audit.md` (stage E3: split GameCore).

## What changed
- Authored routes / multiscreen (`Routes.cpp`): the former GameCore members `routeDefs_`, `routeLines_`,
  `routeAnchors_`, `routeBlockers_` (entity handles), `routeCoverage_` (entity handles), `screen_` are the read-only
  `RoutesData` behind the world resource `RoutesConfig` (set only when the map has routes or a screen);
  `routesData(w)` returns an empty one otherwise. `GameCore::routesAuthored()`, `routeDefs()`, `screen()` are gone:
  read `routesData(w).defs` / `.screen`.
- Map placement: `GameCore::mapPlaced()` (a member vector of entities) is the world resource `MapPlacement`;
  read it with `game::mapPlaced(world)` (Studio, headless, native examples, world-process pipelines, tests follow).
- Working buffers (`slotClaims_`, `deathSpawns_`, `areaDeaths_`, `gatherCount_`, `gatherCountTick_`) are the world
  resource `CoreScratch` (`coreScratch(w)`), never hashed or saved; snapshots now carry them consistently.
- Rules: GameCore's `Rules rules_` is a `shared_ptr<Rules>` whose object is also the world resource `RulesConfig`
  (`gameRules(w)`), so free functions and systems read the match rules from the world. Setup and live rules tuning
  edit it; tuning writes in place (references into `rules().types` stay valid, `livepatch_logic` checks this) and a
  restore reinstalls the saved tuning state, so snapshots need no copy of the rules.
- Strategic campaign (`Strategic.h/.cpp`): `StrategicGame` was a class holding vectors of provinces, armies and a
  treasury table. It is now `struct StrategicGame { World world; }`: provinces (`CampaignProvince`, neighbours as
  Entity handles), armies (`CampaignArmy`, `at` = province entity, `seq` = creation order) and factions
  (`CampaignFaction`, treasury) are entities; campaign-wide data is the `CampaignState` resource. Methods became
  free functions `campaignCreate / campaignFromJson / campaignToJson / campaignChecksum / campaignMove /
  campaignRecruit / campaignEndTurn / campaignBotTurn / campaignDiplomaticOrder / campaignProvinces /
  campaignArmies / ...`; `campaignProvinces` / `campaignArmies` return value views with province indices.
  Visiting order (provinces by index, armies by creation) keeps the campaign JSON and checksum as before.
  Editor `StrategicOps.cpp` and tests follow.
- Save layout and state hash unchanged.

## Still on GameCore (next)
Derived Vision cache (`vcache_`), triggers / modes / per-slot AI rules (read-only match config), GPU / compute
host handles (not world state), the Lua VM handle (its state is the ScriptStore resource), `sys*` methods as free
systems with declared access.

## Evidence (Linux container, build-rel)
- Full build, `aiverse_tests`, CTest and `check_ecs --lower`: see the landing commit message.
