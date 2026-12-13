# Pack files over 2 GiB are read on Windows

Base: main at 466bbd7bf0. Branch `fix/pack-large-files-windows`, commits:
- 1b06715d01 (`tests/tests_content.cpp`): test `pack_file_source_over_2gib`.
- 76de247229 (`engine/pack/Pack.cpp`): fix.

## Problem

`FileSource` in `engine/pack/Pack.cpp` took the file size and seek positions through `fseek`/`ftell` with `long`. `long` is 32-bit on Windows (MSVC and MinGW), so a pack file of 2 GiB or more got size 0 and every read failed. Splitting a pack into chunks is optional (downloadable chunks), not a size cap, so a single pack over 2 GiB is possible.

Found while triaging static-analysis output; this is a side note, not an analyzer rule.

## Change

On Windows `FileSource` uses `_fseeki64`/`_ftelli64`. Other hosts keep `fseek`/`ftell`; hosts with a 32-bit `long` other than Windows stay limited to 2 GiB.

## Tests

New `pack_file_source_over_2gib` in `tests/tests_content.cpp`: the file is extended to 2 GiB + 4 KiB with `std::filesystem::resize_file` (no data written), then `openFileSource` must report the full size and a read at the end must succeed. The test skips if the file cannot be created.
- Red, test commit only: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48004052801 (MinGW under Wine: both checks fail, `tests_content.cpp:767` size and `:769` read; Linux gcc passes, `long` is 64-bit there).
- Green, with the fix: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48004058372 (success on Linux gcc and MinGW).

## Not run

Windows MSVC, macOS, Android and web (32-bit `long` there too, out of scope).

## Next step

Review, then PR to upstream.
