# ecs-only-migration — stage E1.1 handoff (player seats are entities)

Owner: ecs
Branch: `claude/project-thread-pmoarn` (E0 landed in main as bc306be5)
Plan: [docs/agents/ecs-only-audit.md](../agents/ecs-only-audit.md), finding 1.2 (players held beside the World).

## Commits

| Stage | SHA | What |
|---|---|---|
| E1.1 | 416af198 | Seats as entities in `Simulation`. |
| E1.1 | (this commit) | Editor world tree skips seat entities; metaltide bot test samples radar contacts every second; handoff. |

## What changed

- `engine/sim/Simulation.h/.cpp`: no `std::vector<PlayerInfo>` member. `setup` creates one entity per map seat with a
  `PlayerInfo` component **before** `GameModule::setup`, and the `PlayerRoster` resource (slot -> entity).
  `players()` returns a non-copyable view (`PlayerList` / `ConstPlayerList`): index, iterate, `size`, `toVector()`, and
  conversion to `std::vector<PlayerInfo>`. New `playerEntity(slot)`. `player(slot)` returns the component.
- Saves: the stream still writes the seat list in the same place (format unchanged, no version bump). A load writes the
  archived seats back into the seat entities after the allocator state is restored; a save whose seat entities do not
  match fails with "player entities differ from the save state".
- Snapshots: the seats travel with `SimSnapshot::world`; `SimSnapshot::players` is now only an override used when a
  staged World is rebuilt from region data (`NativeRestartState`). `saveState` leaves it empty.
- Checksum: `sim.players` / `sim.controllers` sections hash the same values as before.
- `Simulation::kCorePools` (1): `engine/game/Save.cpp` counts the seat pool as known; `tests/tests_editor.cpp` too.
- `engine/actor/ActorPersistentSession.h`: region checkpoint coverage accepts `PlayerInfo` / `PlayerRoster` and the
  seat entities beside the ledger; the recovery worker copies seats as a vector, not the view.
- Live edit refuses `Remove` of a seat entity. `apps/editor/core/WorldInspect.cpp`: the world tree does not list seats
  as world objects (they have their own players list).

## Compatibility

- Entity indices of everything a module creates move up by the number of seats. Saves and replays made before this
  change load only by chance (the user accepted breaking old saves for E0-E9). No saves or replays are checked into
  the repository.
- Matches diverge from older builds where code orders by entity index. `fieldops_metaltide_bots_use_the_mechanics`
  sampled radar contacts every 200 ticks and missed every contact in the new match (contacts at 6240-6380 and
  6560-6580); it now samples every 20 ticks.
- `tests/lua_port/baseline.txt` was the Lua outcome golden from before the gameplay port. Gameplay staggers work by
  entity index (`(tick + e.index) % N` in avoidance and combat), so the sample matches play out differently (for
  example moba seed 1 ends at tick 1051 instead of 971). The lines were re-recorded from the C++ modules; the file
  header says so.

## Tests (Linux x86_64 GCC Release)

- New CTest `ecs_player_entities_test`: pass (setup, view, snapshot round trip, save round trip into the same entities,
  checksum, live-edit refusal).
- `aiverse_tests`: 279892 checks, 0 failed (before the two fixes: 6 failed checks in world tree tests and the metaltide
  bot test).
- CTest `-R "ecs_|world_processes|gamecore|game_|headless|timed|persistence|replay|rollback|checksum|save|authority|actor|region|vivid|markup_object|race_region|terraweave_caverns_planet_authority|terraweave_planet_snow_region"`:
  131/138 pass; the 7 others are GPU tests that need a GL/Vulkan device or were not built (`vivid_gles_sculpt_id`,
  `vivid_vulkan_vertex_override*`, `vivid_vulkan_sculpt_id` skipped, `game_orca_gpu_*`, `liqua_game_view`).
  `world_persistence_mcp_stdio` passes once `aiversemcp` is built.
- `tools/ecs/check_ecs.py`: pass, no new debt.
- Full CTest (with EGL/GLES headers installed, full build clean): 971/984 before the last fixes. Fixed in this stage:
  `world_processes_gamecore_native_test` (seat override now set explicitly), `livepatch_component` (hard-coded entity
  indices shifted by the seat), `building_native_world_replica` / `_lockstep` (the packed-zero handle is now the first
  seat), `lua_port_parity` (baseline re-recorded, see Compatibility). Not from this change: `aiverse_net_tests` (no IPv6),
  `skill_audit` (online-backend skill), `compute_twin_catalog`, `msvc_string_limits` (engine/view/game/GameTerrainShaders.h
  literal), GPU tests without a device (`terraweave_vulkan_forest`, `terraweave_gles3_forest`, `studio_vulkan_panel`,
  `subsurface` timeout).
- Not run: Mac, Windows, Android, iOS, HTML5.

## Next

E1.2: `GameState::players` (`PlayerEconomy`, index = slot, 0 = neutral) and the per-player vectors next to it
(vision, visibleCells, fogMemory, territoryCells, autoBuilt; Career/Prompts/Raid per-slot stores) move to components on
the seat entities (neutral side gets its own entity). Mac quick gate on the merged tree via the coordinator.
