# ecs-only-migration — stage E1.2 handoff (side economies are components)

Owner: ecs
Branch: `claude/project-thread-pmoarn` (E1.1 landed in main as 22901fff; Mac gate after it: 959/959,
`lua_port_parity` bit-exact with the Linux golden)
Plan: [docs/agents/ecs-only-audit.md](../agents/ecs-only-audit.md), findings 2.3 and 2.4 (per-slot vectors in
`GameState`, players not entities). Target release 5.0.0.

## What changed

- `engine/game/GameState.h`: `GameState::players` (`std::vector<PlayerEconomy>`, index = slot) is gone.
  `PlayerEconomy` is a component on the seat entities (slots 1..N). The neutral side (slot 0) owns no seat; its
  economy is the `NeutralSide` World resource, so no extra entity shifts module entity indices. `SideRoster` (World
  resource) maps slot to entity (null for 0). Access: `sideEconomy(world, slot)`, `sideEconomySlots(world)`,
  `for (auto& eco : sideEconomies(world))` (slot order). They live in namespace `aiverse` (found by ADL on `World`) and
  are re-exported into `aiverse::game`. The names carry "side" because `ComputerPlayer::economy` and
  `FieldOps::economy` already exist.
- `GameCore::setup` adds `PlayerEconomy` to each seat entity and sets `NeutralSide` and `SideRoster`.
- About 320 call sites in engine/game, engine/view, apps/client, apps/editor, examples, games/bunker-wars and tests
  were rewritten from `X.players[i]` / `.size()` / range-for to the accessors (compiler-driven: every remaining use of
  the member is a compile error).
- Save stream unchanged: `ioState(a, w, gs)` writes and reads the same slot-ordered list. `kSidePools` counts the
  new pool in the module's pool check. A load refuses a save whose seat entities are missing, lack `PlayerEconomy`, or
  carry `Transform`/`Unit` (a pre-E1 save puts units there); before this check such a save crashed in `sysEconomy`.
- Checksum: the `game.players` and other per-side hash sections iterate the same values in the same order.
- Editor world tree skips side entities; `tests/tests_editor.cpp` counts the extra pool.

## Compatibility

- `tests/data/projectiles/v4-shot.bin` (a real v4 save) is now refused cleanly; the test checks the refusal and that the
  simulation keeps its own state (README updated). The user accepted breaking older saves for E1-E9.
- Gameplay is unchanged against E1.1: `lua_port_parity` passes on the E1.1 golden without re-recording.

## Tests (Linux x86_64 GCC Release, full build clean)

- `aiverse_tests`: 279890 checks, 0 failed.
- `lua_port_parity`: pass.
- Full CTest: 981/986. Not from this change: `aiverse_net_tests` (no IPv6), `skill_audit` (online-backend skill), GPU tests
  without a device (`terraweave_vulkan_forest`, `terraweave_gles3_forest`, `studio_vulkan_panel`).
- `tools/ecs/check_ecs.py`: pass.
- Not run: Mac, Windows, Android, iOS, HTML5.

## Next

E1.3: the other per-player vectors in `GameState` (vision, visibleCells, fogMemory, territoryCells, autoBuilt, hand,
possessed, playerAbilities) and per-slot stores (Career, Prompts, Commerce, Raid) move to components on the side
entities. Mac quick gate on the merged tree via the coordinator.
