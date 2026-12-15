# game-unused-gamestate-refs — initial handoff

Branch `fix/game-unused-gamestate-refs`, base `main` at 9d23c4e3f2, main fc5d7d187c merged in. Code commits: 8149918a13, then
the `.inc` tests and `showType`, then a26666e1cf (headless format), then main cf491b0ead
merged and f62180841d (E2.1-E2.3 leftovers).

## Problem

11f2947310 (E1.3) and 81faf20f60 (E1.2) moved side economies and per-side match data from `GameState` into
components. 67 functions still start with a local `GameState` reference that no statement reads any more, for example
`engine/game/Traffic.cpp`:

```cpp
GameState& gs = m.state(sim);
```

Clang reports each one as `-Wunused-variable`; with `-Werror` the build stops:

```
engine/game/Traffic.cpp:136:16: error: unused variable 'gs' [-Werror,-Wunused-variable]
```

Seen in Linux CI with clang (address sanitizer build, 58 errors in `aiverse_game` and `aiverse_editor_core` before
ninja stopped). A scan of the whole tree finds 69 such declarations: `engine/game` (58 in 20 files),
`apps/editor/core/Workspace.cpp`, `apps/client/ClientActions.cpp`, `apps/client/ClientGamepadHost.cpp`,
`apps/headless/main.cpp`, `games/bunker-wars/native/bw-ai/BwAISkills.cpp`, `tests/tests.cpp` (4), `tests/tests_view.cpp`,
`tests/tests_modes.inc` and `tests/tests_skillobjects.inc`.

## Change

- The 69 declarations are deleted. One of them was the init-statement of an `if`
  (`engine/game/GameCore.cpp`): `if (auto* gs = w.resource<GameState>(); owner < sideEconomySlots(w))` becomes
  `if (owner < sideEconomySlots(w))`.
- `showType` in `engine/game/Traffic.cpp` used its `GameHost& m` parameter only for the deleted line; the parameter is
  removed (one caller, same file), otherwise clang stops on `-Wunused-parameter`.
- `apps/headless/main.cpp`: E1.2 also changed the printed stock to `int64_t` with `%lld`, which fails `-Wformat` on Linux
  (`int64_t` is `long` there); the value is cast to `long long`.

`World::resource<T>()` is not a pure accessor: it notes the resource in the access audit and makes a copy-on-write copy
when the resource is shared. These functions therefore no longer note `GameState` in the access audit and no longer force
a copy of it. Simulation state and results do not change: nothing read the reference.

- E2.1-E2.3 (8ea25801cb, fc5d7d187c, cf491b0ead) left the same kind of leftovers with the raid, progression, direct-control
  and encounter stores. gcc stops on them:

  ```
  engine/game/Raid.cpp:125:16: error: unused variable 'st' [-Werror=unused-variable]
  engine/game/ServiceCustody.h:32:55: error: unused variable 'st' [-Werror=unused-variable]
  ```

  Locals that nothing reads (`RaidStore& st = *store(sim);` four times in `Raid.cpp`, one in `ProgressionApi.cpp`) are
  deleted. Where the declaration is a guard, `if (auto* st = t->store(s))`, the guard stays and only the name goes:
  `if (t->store(s))` (`ServiceCustody.h` three times, `ServiceCustody.inc`, `engine/view/game/GameView.cpp`). Unused
  parameters lose their names (`DirectControl::respawnAndAdopt`, `DirectControl::adoptSquad`, `Encounters::discover`,
  `playerArg` in `RaidApi.cpp`), so no signature or caller changes.
- `engine/game/Modes.cpp` (E1.6): `if (!sideCount<SideMatch>(w) == 0 && ...)` reads as `(!count) == 0`, which is the
  intended `count != 0` but clang stops on `-Wlogical-not-parentheses`; it is now `sideCount<SideMatch>(w) != 0`. Same
  behaviour.
- A local clang-cl `-fsyntax-only` pass over the 327 game, view, client, headless, editor core, games and test units with
  `-Wall -Wextra` reports none of these after the change.

## Test

The build itself (clang, `-Werror`), plus `aiverse_tests` and the ECS guarded, wave, replay and parallel tests on the
change.

Linux CI on the fork (full build, x64 clang and x64 gcc, `-Werror`): builds; `aiverse_tests` and the nine ECS guarded,
wave, replay, parallel, bridge and experiments tests pass on both (10/10 each).

## Not run

- Windows, macOS, iOS, Android, web; the Mac quick gate.

## Next step

Review; squash into main. Later ECS-only migration commits may leave new unused locals: the same fix applies.
