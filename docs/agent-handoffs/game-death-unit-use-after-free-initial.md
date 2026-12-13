# Unit death handling no longer reads freed memory

Base: main at 466bbd7bf0. Branch `fix/death-unit-dangling`, commits:
- ed69dd14ca, e9d15ef149 (`engine/game/Combat.cpp`): fix in `GameCore::sysDeath`.

## Problem

The death loop in `GameCore::sysDeath` kept `Unit& u = w.get<Unit>(e)` across the death handlers. `mechOnDeath` can spawn a unit (`mechVeteranKill` -> `mechTacticsDeath` -> `GameCore::spawn`, seen in the ASan report). Adding a unit grows the Unit pool (`std::vector<Unit>` reallocation) and frees the memory `u` points to. The loop then read `u.type` (`Combat.cpp:834`, `typeCountAll`), `u.lastAttacker` (kill credit) and `u.lastHitBy` / `u.type` (the `kEvDied` event) from freed memory. Effects: wrong unit counts, kill credit or death event (a determinism risk), or a crash.

Found by AddressSanitizer in the full linux-clang suite: heap-use-after-free at `Combat.cpp:834` in test `mech_tactics` (`aiverse_tests`).

## Change

No `Unit&` is held across the handlers: `type`, `lastAttacker` and `lastHitBy` are read from the world at the same points where the old code read them, so behaviour is unchanged.

## Tests

No new test. `mech_tactics` under AddressSanitizer is the regression check. Without a sanitizer the freed read usually returns stale data, so a plain test cannot assert it reliably.

- Red, ASan full suite on main: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48007720432 — failure: `aiverse_tests` aborts with heap-use-after-free in `GameCore::sysDeath`, `Combat.cpp:834`.
- Green, ASan `aiverse_tests` with the first version (ed69dd14ca): https://github.com/VirtualMaestro/AIVERSE/actions/runs/48011386384 — success; full Linux x64 gcc CTest and bot matches: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48011390781 — success.
- Final version (e9d15ef149): ASan `aiverse_tests` https://github.com/VirtualMaestro/AIVERSE/actions/runs/48014703187 and full Linux x64 gcc CTest + bot matches https://github.com/VirtualMaestro/AIVERSE/actions/runs/48014707357 — both success.

## Not run

Windows MSVC, macOS.

## Next step

Review, then PR to upstream.
