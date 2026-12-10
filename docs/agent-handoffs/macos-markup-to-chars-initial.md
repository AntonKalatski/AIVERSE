# macOS CI: editDecimal without std::to_chars for double

Base: main at 27dae8195f. Code commits dda4e50837 (first version, integer scaling) and 721ac7a0a8 (snprintf, the final code).

## Problem

The macOS job of the CI on main stops at:

```
engine/markup/MarkupEdits.h:61:14: error: 'to_chars' is unavailable: introduced in macOS 13.3
```

`std::to_chars` for `double` exists in Apple libc++ only from macOS 13.3 / iOS 16.3. The `macos` preset sets `CMAKE_OSX_DEPLOYMENT_TARGET` 11.0 and the `ios` preset 15.0. A build with a newer deployment target (a local build without the preset) does not see the error.

## Change

`engine/markup/MarkupEdits.h` `editDecimal`:
- integer values: `std::to_string` of the `int64_t` (same text as the integer `to_chars`);
- other values: `snprintf("%.4f")`; the integer part is taken up to the decimal point, whatever character the C locale uses for it, and `.` is written. Trailing zeros and `-0` are handled as before.

`<charconv>` is replaced by `<cstdio>`. No other file of `engine/markup`, `apps/client/MarkupDebugHost.h` or `tests/markup` uses `<charconv>` functions.

The first version (dda4e50837) scaled by 10000 and rounded to an integer. It gives other digits than `to_chars` for large values (the multiplication rounds), so it was replaced.

## Tests

- `tests/markup/markup_edits.cpp`: six more `editDecimal` cases (negative integer, negative decimal, rounding to four digits, leading fraction zero, a value that rounds to zero, the largest magnitude).
- ✅ Windows MSVC 2022 (cl, C++20, /W4): `markup_edits` passes with the new header; the new cases also pass with the old header (same output).
- ✅ Old and new `editDecimal` compared on MSVC: 13.2 million values (random in ±1e9, ±10, ±0.01, and fifth-digit ties), 0 differences; 0.9 million more under the `de-DE` locale (decimal comma), 0 differences.
- Fork CI, macOS (`cmake --preset macos`, Xcode 16.4, macOS 15 runner), targets `aiverse_markup_edits_tests` and `aiverse_markup_repro_tests`:
  - ❌ main 27dae8195f (run 47645536334): the error above.
  - ✅ this branch at 137d7f3b82 (run 47645741906): both targets build; `markup_edits` and `markup_repro` pass. (The other `markup_*` tests matched the filter but were not built in this targeted run: "Not Run".)

## Not run

iOS; a full macOS build and its tests; the client (`MarkupDebugHost.h`) on macOS.

## Next step

Mac quick gate on the merged tree.
