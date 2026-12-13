# Check .rpak zstd sizes before allocating

Fuzzing `Pack::open` found two allocations sized by the pack itself before anything was validated:

- The zstd TOC: `tocRaw` (capped at 2 GiB) was allocated before decompression. A 393-byte pack allocated 1.5 GiB.
- A zstd entry: `Pack::read` allocated `rawSize` (capped at 1 TiB) before decoding. The resulting `std::bad_alloc` escaped the bool-returning `read`.

Both sizes are now checked in `Pack::open` against what the stored zstd bytes can decode to: a zstd block decodes to at most `ZSTD_BLOCKSIZE_MAX` (128 KiB) and takes at least 3 bytes. This is the format's own limit, so real packs keep opening; large packs are not capped further. Bad packs fail with `corrupt TOC size` or `corrupt entry size`.

Implementation paths: engine/pack/Pack.cpp, tests/tests.cpp.

Source revision: 0cdce93861 (based on upstream main 2a0214a9fc).

Test evidence, Windows 11, MSVC 19.44 Debug, Ninja:

- `aiverse_tests pack_rejects_sizes_its_data_cannot_hold`: passes. Forged TOC size and entry size fail open with the size error; 16 MiB of zeros, near zstd's best ratio, still opens and reads.
- With the Pack.cpp change reverted, the same test fails both checks (open fails later with a decompression error after allocating 1.5 GiB, and the 1 TiB entry pack opens).
- `aiverse_tests pack` (all tests with "pack" in the name): 289 checks, 0 failed. `aiverse_volume_test`: passes.

Fork CI (verify workflow, targets aiverse_tests and aiverse_volume_test, ctest `^(aiverse_tests|volume_blocks)$`):

- linux-gcc and linux-clang at c9fb6041a7: passed.
- linux-clang ASan+UBSan at c9fb6041a7: all 22 pack tests passed, then aiverse_tests aborted in `mech_tactics` on the known sysDeath use-after-free on main (fixed by the open PR #363).
- The same ASan+UBSan run with the PR #363 branch merged in: passed.

Not run: macOS, Android, web. On 32-bit targets (wasm32) the check runs on uint64_t values, so it is unchanged there. No pack over 2 GiB was run; the check adds no cap and divides 64-bit values, so large packs are unaffected by construction.

Behavior change: a zstd entry with an impossible raw size now fails the whole pack at open, like the existing stored-entry size check, instead of failing only its read.

Residual: the bound is the format limit, about 43690:1. A pack can still make a reader allocate that multiple of the bytes it really holds: 2 GiB for a 48 KiB zstd TOC, or 1 TiB (the existing read cap) for an entry with 24 MiB of stored bytes, where std::bad_alloc can still leave Pack::read. Only streaming decompression would close that.

Next step: review and merge. This branch and pack-v2-toc-bounds add entries at the same places in tests/tests.cpp, feature-policy.json and systems.json; the second to merge needs a rebase.
