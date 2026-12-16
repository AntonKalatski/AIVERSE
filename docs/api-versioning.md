# API versions and deprecation (5.0)

From 5.0 every surface that games, plugins and agents program against reports **one API version**, defined in
[`engine/core/ApiVersion.h`](../engine/core/ApiVersion.h): `kApiVersionMajor.kApiVersionMinor` (`5.0` now).
Roadmap items: `build/api-version-policy`, `build/project-migrate-5` (plan: [release-5.0-plan.md](release-5.0-plan.md)).

## Rules

- **Major** = engine major. It changes only in a major release (5.0, 6.0). Only a major may remove or change
  something in a way that breaks existing projects, native modules, Lua scripts, MCP clients or Studio plugins.
- **Minor** grows when a minor release adds API (5.1 -> `5.1`). Code written for `5.x` runs on any engine
  `5.y` with `y >= x` (`aiverse::apiCompatible(major, minor)`).
- **Deprecation**: a name or operation that will go away is marked in a minor release and keeps working until the
  next major:
  - C++: `[[deprecated("use X; removed in 6.0")]]`;
  - Lua: the old name logs one warning per session with the replacement;
  - MCP: the tool description starts with `Deprecated: use <tool>; removed in 6.0.` and the result carries
    `"deprecated": "<replacement>"`;
  - Studio plugins: the member keeps working and `studio.deprecated` (added with the first deprecation) lists it;
  - project data (game.json, rules, maps): the old key still loads; `aiversebuild --migrate` renames it.
  Every deprecation is listed in [breaking-changes-5.0.md](breaking-changes-5.0.md) (for 6.0: its own file) with the
  replacement. Nothing is removed without a migration step or a written replacement.
- A surface never carries its own version number next to this one. Where a surface had its own number before 5.0,
  it moves to the shared one in 5.0 (table below).

## Surfaces

| Surface | Where the version is reported | State |
|---|---|---|
| Project format | project file `<Title>.aiverse`: `"format": 5` (`kProjectFormat` in `apps/editor/core/ProjectFile.h`); 4.x files carry `1` | shared version from 5.0; `aiversebuild --migrate` writes it |
| `aiversebuild` | `aiversebuild --version [--json]`: engine version, API version, project format | shared |
| MCP | `initialize` result: `serverInfo.version` (engine version) and `serverInfo.apiVersion` | shared |
| Native modules | `engine/game/NativeAbi.h`: `kNativeModuleAbi`, entry `aiverse_native_module_abi_v1` | own number until E4 (`ecs/native-lua-api-v2`) moves modules to components; then the shared version |
| Lua | no version reported yet | E4 adds it (shared version) |
| Studio plugins | `studio.apiVersion` = 1 (`apps/studio-web/src/pluginHost.ts`) | moves to the shared version in 5.0, with a manifest field for the minimum API |
| Saves | `kSaveVersion` (17 in 4.2) in `engine/sim/Simulation.cpp` | data format, not API: 5.0 refuses 4.x saves (no converter) |
| Replays | replay header version | data format: 5.0 refuses 4.x replays |

## Project migration

`aiversebuild --project <dir> --migrate [--dry-run] [--json]` and the MCP operation `project_migrate {dryRun}`
(default dry run) run the same steps ([`tools/migrate/ProjectMigrate.h`](../tools/migrate/ProjectMigrate.h)):

| Step | What it changes |
|---|---|
| `map-royale` | top-level map key `"royale"` -> `"lastStanding"` (actor last-standing mode) |
| `native-target` | CMake target `aiverse_fps` -> `aiverse_actor` in the project's `CMakeLists.txt` / `*.cmake` |
| `project-file` | project file `"format"` -> 5 and `"engine"` -> the engine version; creates `<name>.aiverse` when missing |

Steps edit files as text, so comments and formatting stay; build outputs (`Builds/`, `build/`), hidden folders and
`node_modules` are never touched. A conflict (for example both `"royale"` and `"lastStanding"` in one map) is
reported as an error and nothing is written. The report also lists notices: 4.x saves and replays do not load in
5.0, and files that still use the gameplay hooks retired in E4.2 (native `kHook*`, Lua twin `unit_speed`, `allow_send`, ...)
need a hand port to the components in [native-modules.md](native-modules.md#gameplay-data-50-replaces-the-gameplay-hooks). Later 5.0 stages add their own steps here (renamed rules and input contexts) as they remove the old names.
