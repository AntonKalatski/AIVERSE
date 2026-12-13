# v2 chunk table offset check cannot wrap

Fuzzing `Pack::open` found that the v2 chunk table offset from the header was checked with `ct + 4 > n`. For an offset of 2^64-4 or more the sum wrapped, so the check passed and `rd32(t + ct)` read the chunk count from 1-4 bytes before the TOC buffer. The parser then went on from offset 0-3, where later reads are bounds-checked. The offset is covered by the TOC hash, but anyone can compute that hash, so a crafted pack reaches it.

The check is now `ct > n || n - ct < 4`; such packs fail with `corrupt chunk table`.

Implementation paths: engine/pack/Pack.cpp, tests/tests.cpp.

Source revision: b78c865248 (based on upstream main 2a0214a9fc).

Test evidence, Windows 11, MSVC 19.44 Debug, Ninja:

- `aiverse_tests pack_v2_chunk_table_offset_cannot_wrap`: passes. The TOC holds no entries, 3 zero bytes and 255 valid chunk records, so the wrapped read accepts the pack whatever the stray byte is.
- With the Pack.cpp change reverted, the same test fails: the pack opens.
- `aiverse_tests pack` (all tests with "pack" in the name): 281 checks, 0 failed. `aiverse_volume_test`: passes.

Fork CI (verify workflow, targets aiverse_tests and aiverse_volume_test, ctest `^(aiverse_tests|volume_blocks)$`):

- linux-gcc and linux-clang at b78c865248: passed.
- linux-clang ASan+UBSan at b78c865248 with the open sysDeath use-after-free fix (PR #363) merged in, because without it `mech_tactics` aborts aiverse_tests under ASan on main: passed.
- linux-clang ASan+UBSan with only the new test on upstream main (no fix): aiverse_tests aborts in `pack_v2_chunk_table_offset_cannot_wrap` with `Pack.cpp:145:30: runtime error: addition of unsigned offset ... overflowed`, the read before the TOC buffer.

Not run: macOS, Android, web.

Next step: review and merge. This branch and pack-untrusted-sizes add entries at the same places in tests/tests.cpp, feature-policy.json and systems.json; the second to merge needs a rebase.
