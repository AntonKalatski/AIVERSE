# Breaking changes in 5.0

5.0 breaks compatibility once (plan: [release-5.0-plan.md](release-5.0-plan.md), rules:
[api-versioning.md](api-versioning.md)). This list grows with every 5.0 stage; each line says what to do. Run
`aiversebuild --project <dir> --migrate --dry-run` first: it lists the automatic edits for your project.

| Change | What to do | Automatic | Stage |
|---|---|---|---|
| Project file `"format"` is the API major: 5 (was 1) | run `aiversebuild --migrate` (or MCP `project_migrate`) | yes | P0 |
| Map key `"royale"` (legacy name of the actor last-standing mode) goes away | rename to `"lastStanding"` | yes | P0 (key removed in `legacy-removal-5`) |
| CMake alias `aiverse_fps` goes away | link `aiverse_actor` | yes | P0 (alias removed in `legacy-removal-5`) |
| MCP `serverInfo.version` is the engine version (was a fixed `0.2.0`); `serverInfo.apiVersion` added | read `apiVersion` for compatibility checks | — | P0 |
| 4.x saves and replays do not load | finish or drop them before switching; no converter | no | E1-E9 (save version owned by the ECS migration) |
| Native module gameplay hooks retired (`kHookSpeed`/`unitSpeed`, `kHookSend`/`allowSend`, `kHookDamage`/`damage`, `kHookDeath`/`unitDied`, `kHookAssault`/`assault`, `kHookDefeat`/`allowDefeat`, `kNativeHookGarrison`, `kNativeHookUpgrade`); Lua twins that define `unit_speed`, `allow_send`, `damage`, `unit_died`, `assault`, `allow_defeat`, `garrison_growth`, `upgrade_order` are refused; save version 18 | write the components `SpeedModifier`, `SendGate`, `DamageTaken`, `DefeatGuard`, `GarrisonGrowthMod`, `UpgradeModifier` and read the events `kEvDied` / `kEvRemoved` / `kEvAssault` ([native-modules.md](native-modules.md#gameplay-data-50-replaces-the-gameplay-hooks)); Lua: `game.set_*` | no (`--migrate` lists the files that still use them) | E4.2 (main c9f5d38f) |
| Native modules and Lua work through components and world queries (API v2) | port modules by the 5.0 migration guide | partly | E4 (`ecs/native-lua-api-v2`) |
| Rules `"topDown"`, old input context names, A/B flags, non-InputFlow input fallbacks, `engine/experiments` | renamed / removed by `legacy-removal-5`; `--migrate` gets a step per renamed key | yes (per step) | P4 |
| ImGui editor `apps/editor` removed (HTML5 Studio only) | use Studio | — | `studio/imgui-editor-removal` |
