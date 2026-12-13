# Unpacker: extract stays inside the output folder

Base: main at 2a0214a9fc. Branch `fix/unpack-path-traversal`, code commit c7c0431d7e.

## Problem

`UnpackerRegistry::extract` (`engine/pack/Unpacker.cpp`, used by `assetpipe extract <pack> <dir>`) wrote each entry of a built-in `.rpak` to `outDir / entry.path` without a check. Entry paths come from the pack, so a third-party pack is untrusted input:

- `../x` or `a/../../x` is written next to or above the output folder (path traversal); `normalizePath` keeps `..` segments, and `PackWriter` writes such names unchanged.
- On Windows a drive-absolute path (`C:/x`) replaces the base entirely; a UNC path (`\\server\x`) likewise.

`Pack::open` already rejects `..`, `/`, `\` and `:` in chunk file names, but not in entry paths. There is no shared path validation helper in `engine/pack`; other subsystems check paths inline.

## Change

`extract` first checks every entry path and fails with `unsafe entry path in pack: <path>` if a path is empty, has a root or a drive (`has_root_path`), or has a `..` segment. The check runs before anything is written, so a hostile pack writes nothing. Names that merely contain two dots (`b..c.txt`) stay valid.

`Pack::open` still accepts such entry names: inside a pack they are only lookup keys, and refusing them there would also refuse packs that are never extracted. Rejecting them in `Pack::open` (as for chunk names) is the stricter alternative if the owner prefers it.

## Other write sites checked

- Plugin unpackers (`tools/unpackers/*`): the shared `aiverseunpack` extract applies `safe_path`, which drops `..`, empty and drive parts; `importArchive` then rescans the output folder itself and skips symlinks. Plugins that extract on their own (`dmg`) were not reviewed in depth. Not changed.
- `importArchive` with a built-in `.rpak`: copies entry paths into a new pack (keys only, no file writes). A `..` name survives into the new pack; extracting that pack is now refused.
- `engine/pack/Chunks.cpp` writes chunk files whose names `Pack::open` already validates. `engine/platform/ContentReader.cpp` validates its paths. `tools/assetpipe` atlas output and `tools/i18n` write paths that do not come from pack entries.

## Tests

New test `unpacker_extract_refuses_paths_outside_the_output` in `aiverse_tests`: builds packs with `PackWriter` holding `ok.txt` plus `../escape1.txt`, `sub/../../escape2.txt` and, on Windows, a drive-absolute path; extract must fail with the message, the escape file must not exist and `out/ok.txt` must not be written. A clean pack with `a/b..c.txt` still extracts.

- Windows MSVC (Ninja, Release), `aiverse_tests pack` (25 tests, includes all unpacker tests): 302 checks, 0 failed. With the old `Unpacker.cpp`: the new test fails 12 of 22 checks; every escape file, the drive-absolute one included, was written outside the output folder.
- Fork CI on this branch, run 48416011796: `aiverse_tests` passes on Linux x64 gcc and Linux x64 clang.
- Fork CI on this branch with ASan+UBSan, run 48416022755: on Linux x64 clang all five unpacker tests, the new one included, pass; the binary later aborts on a heap-use-after-free in `GameCore::sysDeath` (`engine/game/Combat.cpp:834`), code this branch does not touch. Linux x64 gcc does not build with sanitizer flags (`-Werror=maybe-uninitialized` in `engine/net/server/BattleControl.cpp:219` and in `std::function` inside `std::regex` users), also outside this change.

The `..` cases are the same on Linux; the drive-absolute case runs only on Windows. A rooted `/x` cannot be produced with `PackWriter` (`normalizePath` drops leading separators), so that branch of the check is covered by the Windows drive case only.

## Not run

macOS (owner's Mac gate), Android.

## Next step

Mac quick gate on the merged tree.
