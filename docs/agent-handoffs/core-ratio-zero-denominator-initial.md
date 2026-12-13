# core.ratio with a zero denominator raises a Lua error instead of crashing the process

Base: main at 466bbd7bf0. Branch `fix/core-ratio-zero-v2`, commits:
- 334a7a1fa3 (`tests/tests_world.cpp`): test `script_core_ratio_zero_denominator`.
- a74ba00e63 (`engine/game/ScriptStd.cpp`): fix.
- 24dda67df5 (`docs/`): feature record and this handoff.
- 9588252377, 57b3cd1a03 (`tests/tests_world.cpp`): test adjusted; the non-integer denominator case was dropped (see Tests).

## Problem

`rRatio` (`engine/game/ScriptStd.cpp:756`) calls `Fixed::fromRatio(intArg(L,1), intArg(L,2))`, and `fromRatio` (`engine/core/Fixed.h:52`) divides by the denominator unchecked. `core.ratio` is a global for game Lua. Integer division by zero is a hardware exception, not a Lua error: `pcall` cannot catch it and the process dies. Trigger: `core.ratio(1, 0)` in a game script.

Found by clang-analyzer `core.DivideZero`.

## Change

`rRatio` raises `luaL_argerror(L, 2, "non-zero integer expected")` when the denominator is 0. The check is at the script boundary, not in `Fixed::fromRatio`: that is constexpr core math, and its other callers pass constants.

## Tests

Test `script_core_ratio_zero_denominator` (`tests/tests_world.cpp`): `core.ratio(1, 2)` must equal `fx("0.5")`, `pcall(core.ratio, 1, 0)` must fail, and the script must log no error.

A non-integer denominator is not tested: game scripts reject float literals, and `tonumber('2.5')` is rejected too ("is a float: use fx('2.5')"), so a script cannot pass a non-integer denominator to `core.ratio`.

- Red, test only without the fix (commit 799a1f3d81 on helper branch `ci/core-ratio-red`): https://github.com/VirtualMaestro/AIVERSE/actions/runs/47949615104 — failure: `aiverse_tests ***Exception: Numerical` (SIGFPE in `core.ratio(1, 0)`).
- Green, with the fix (57b3cd1a03): https://github.com/VirtualMaestro/AIVERSE/actions/runs/47950467108 — success on Linux x64 gcc.

Earlier fork CI runs on this branch had test-setup errors and are not evidence.

## Not run

Windows MSVC, Linux clang, MinGW, Linux arm64, macOS.

## Next step

Review, then PR to upstream.
