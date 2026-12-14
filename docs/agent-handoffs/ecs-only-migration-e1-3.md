# ecs-only-migration — stage E1.3 handoff (per-side match data are components)

Owner: ecs
Branch: `claude/project-thread-pmoarn` (E1.2 landed in main as 81faf20f). Target release 5.0.0.
Plan: [docs/agents/ecs-only-audit.md](../agents/ecs-only-audit.md), findings 2.3 / 2.4.

## What changed

- `engine/game/GameState.h`: `vision`, `visibleCells`, `fogMemory`, `autoBuilt`, `territoryCells`, `roomCells`, `hand`,
  `possessed`, `playerAbilities` left `GameState`. Each is a component on the seat entities: `SideVision`,
  `SideVisibleCells`, `SideFogMemory`, `SideAutoBuilt`, `SideTerritory`, `SideRoomCells`, `SideHand`, `SidePossessed`,
  `SideAbilities`. The neutral slot's value is the `NeutralSideOf<T>` resource.
- Generic per-side access (namespace `aiverse`, re-exported in `aiverse::game`): `sideOf<T>(w, slot)`,
  `sideCount<T>(w)` (side slots while active, 0 when off), `assignSides<T>(w, value)`, `clearSides<T>(w)`,
  `gatherSides(w, &T::member)` / `scatterSides(w, values, &T::member)` for save streams and hashes.
- About 215 call sites rewritten (compiler-driven), plus the setup/hash/save code by hand: GameCore setup and fog
  memory, Vision (visible list reset, debug fast-vs-reference check), Dungeon setup and hash, Effects hash, Lua
  `autoBuilt` / `resetCooldowns`, client HUD/actions, bunker-wars AI.
- Save stream unchanged: `ioState` gathers the nine lists in the old order and scatters them on load (a list of the
  wrong size fails the load). `Save.cpp` touches the side pools (`kSideComponentCount` = 10 with `PlayerEconomy`).
- Hashes iterate the same values in the same order.

## Tests (Linux x86_64 GCC Release, full build clean with -j3; higher -j runs out of memory here)

- `aiverse_tests`: 279895 checks, 0 failed (one rewrite took the wrong simulation in
  `terrain_line_of_sight_behind_ridge`, fixed).
- Full CTest: 981/987 before that fix; the other failures are not from this change: `aiverse_net_tests` (no IPv6),
  `skill_audit`, GPU tests without a device (`terraweave_vulkan_forest`, `terraweave_gles3_forest`,
  `studio_vulkan_panel`).
- `lua_port_parity` (same golden as E1.1), `ecs_player_entities_test`, `region_gamecore_integration_test`,
  `world_processes_gamecore_native_test`: pass. `tools/ecs/check_ecs.py`: pass.
- Not run: Mac, Windows, Android, iOS, HTML5.

## Next

E1.4: per-slot stores outside `GameState` (Career, Prompts, Commerce, Raid, Arsenal per player) move to Side*
components. Mac quick gate on the merged tree via the coordinator.
