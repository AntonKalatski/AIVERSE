# A JSON error instead of a crash on a bad \u escape

Base: main at 2a0214a9fc. Branch `fix/json-bad-unicode-escape`, commit 657902868b (code and test).

## Problem

`engine/data/Json.cpp` read the four characters after `\u` with `std::stoul(..., 16)`. Input such as `"\u;000"` made `stoul` throw `std::invalid_argument` (and a long run of hex digits could throw `std::out_of_range`) out of `Json::parse`, instead of the parser's own `JsonError`. Callers that catch only `JsonError` end the process on such input; for example `readAiLlmHostReply` (`libraries/include/aiverselib/BehaviorLlmHost.h`) parses a reply from an external LLM provider. Found by fuzzing `Json::parse`.

`stoul` also accepted forms that are not valid JSON and decoded them silently: a sign (`\u+041`), leading spaces (`\u 041`), a `0x` prefix (`\u0x41`) and trailing characters inside the four (`\u1;00` read as `\u0001` plus garbage skipped).

## Change

`engine/data/Json.cpp`: the `\u` branch reads exactly four hex digits with `std::from_chars` (already used in the same file for `Json::integer`) and reports anything else through the parser's `fail("bad \\u escape")`, which throws `JsonError` with the position. Valid escapes decode to the same bytes as before. Surrogate pairs are still not combined, as before.

## Tests

New `aiverse_tests` case `json_unicode_escape` (`tests/tests.cpp`): valid escapes (`A`, `é`, `€`, `€`) decode to the expected UTF-8; `"\u;000` (unterminated), `"\u;000"`, `"\u1;00"`, `"\u 041"`, `"\u+041"`, `"\u0x41"` and `"\u12"` each throw `JsonError`.

- Windows MSVC Release, Ninja, local. Before the fix: `aiverse_tests json_` fails with `[EXCEPTION] json_unicode_escape: invalid stoul argument`. After the fix: `aiverse_tests json` 46 checks, 0 failed; full `aiverse_tests` 279207 checks, 0 failed.
- Fork CI, Linux x64 gcc and clang, CTest `^aiverse_tests$`, both pass: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48415045974
- Fork CI, Linux x64 clang ASan+UBSan (`-fno-sanitize-recover=undefined`), CTest `^aiverse_tests$`, pass: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48422398433 (with PR #363 merged in; without it the run aborts later in `mech_tactics` on the known `GameCore::sysDeath` use-after-free that #363 fixes, after `json_unicode_escape` passed: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48415062954)

## Not run

macOS (needs the merged-tree Mac quick gate), Android, web.

## Next step

Review, then PR to upstream.
