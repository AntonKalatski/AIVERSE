# Numbers outside the Fixed range are rejected

Base: main at 2a0214a9fc. Branch `fix/fixed-parse-overflow`, commit 45e268c0be (code and test).

## Problem

`Fixed::parse` (`engine/core/Fixed.cpp`) accumulated the integer part in `int64_t` without a bound and then computed `ip * kOne + fraction`. A literal with more than 19 digits overflowed the accumulation; an integer part of 2^47 or more (or 2^47 - 1 with a fraction that rounds up to 1) overflowed the multiplication or the sum. Signed overflow is undefined behavior; in practice the value wrapped to garbage and `ok` stayed true. Game data reaches it through `Json::fx()` and through the `Json::integer()` fallback for integer literals that do not fit in int64. Found by fuzzing `Json::parse` with the accessors applied.

## Change

`engine/core/Fixed.cpp`, `Fixed::parse`:
- digits are still consumed, but the integer part stops growing once it exceeds `INT64_MAX >> kFracBits`, so the accumulation cannot overflow and the trailing-character check is unchanged;
- before the final sum, a value whose raw result would exceed `INT64_MAX` sets `*ok = false` and returns `fromRaw(+-INT64_MAX)`.

This is the existing error convention: every caller that passes `ok` already turns `ok == false` into its own error (`Json::fx` throws `JsonError`, the Lua `fx()` reports a script error, royale and building data throw `JsonError`, the Studio runtime edit rejects the value). Values inside the range use the same expression as before and parse to the same raw bits, so simulation data and checksums do not change.

Behavior change at the edge: `-140737488355328` (-2^47) is now rejected, although `INT64_MIN` could hold it; before it reached the right value only through the overflow. The `Json::fx` error text still mentions exponents for an out-of-range number.

## Tests

New `aiverse_tests` case `fixed_parse_range` (`tests/tests.cpp`):
- in range, exact raw values: `140737488355327`, `-140737488355327`, `140737488355327.99999` (= `INT64_MAX`), `0.0000001`, `1.99999999999`, `-3.0000076`;
- rejected with a saturated result: `12345678901234567890`, `140737488355328`, `140737488355328.`, `-140737488355328`, `140737488355327.9999924`, `99999999999999999999999999999.5`;
- `Json::integer()` on `[12345678901234567890]` and `Json::fx()` on `{"": 140737488355328}` throw `JsonError`.

Evidence:
- Windows MSVC Release, Ninja, local. Before the fix: `aiverse_tests fixed_` 46 checks, 8 failed, all in `fixed_parse_range` (the six rejected values parsed with `ok == true`, and neither `Json` accessor threw); the in-range checks already passed, so their raw values are unchanged by the fix. After the fix: 46 checks, 0 failed; full `aiverse_tests` 279213 checks, 0 failed (existing Fixed, data and match checksum tests included).
- Fork CI, Linux x64 gcc and clang, CTest `^aiverse_tests$`, both pass: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48418010473
- Fork CI, Linux x64 clang ASan+UBSan (`-fno-sanitize-recover=undefined`, so any signed overflow aborts), CTest `^aiverse_tests$`, pass: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48422407562 (with PR #363 merged in; without it the run aborts later in `mech_tactics` on the known `GameCore::sysDeath` use-after-free that #363 fixes, after `fixed_parse_range` passed: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48418028871)

## Not run

macOS (needs the merged-tree Mac quick gate), Android, web. Headless bot matches were not rerun separately.

## Next step

Review, then PR to upstream. Possible follow-up: `Fixed::toInt()` negates `raw` and is undefined for `INT64_MIN`, which `operator/` can still return when dividing a negative value by zero.
