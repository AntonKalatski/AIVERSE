# SPATIUM Stage 31C — exhaustive reservation and mixed instancing acceptance

Task #341. Code commit 82f59a973062e4e18d213dc00d96b8d635142a71; previous f3be2092.

`tests/libraries/spatium_metal_icb_reservations.cpp` enumerates all 65,536 reservation masks and all item pairs, invalid/duplicate indices and exact once-only group coverage for permuted order under four instance limits. Registered in ordinary CTest. `tests/render/strata_metal_raster_parity.cpp` adds five-original native mode: probe ordinals 2 and 4; 0/1 can instance together, 3 ordinary; exact original count, actual instancedDraws, independent selected/original-fallback statuses, duplicate rejection and pixel equality. CMake registers strata_metal_spatium_pbr_batched under existing opt-in. Existing native fixture modes preserved. Manifest and migration ledger updated.

Actual evidence: standalone GCC and Clang -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. compile and run PASS; Clang -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -I. PASS. Exact local Git blob hashes for header 7e6e97647a8b864b4c415fad87b23abb8dc33f19 and test 7aa9f3ec3e05e1e521215428e30b5ffec9ac66a1 matched committed blobs before branch update. 3/3 isolated CPU runs, no sanitizer reports. Linux without xcrun; full checkout blocked by git DNS error exit128. Full renderer build, CTest, native pixels, GPU status/timing and catalog checks NOT RUN.

Next: physical Metal acceptance of single/multi/batched cases, scene-owned integration fixture and native distinct-primitive MDI acceptance, then comparable full-path CPU/GPU cost calibration. Generic GPU grouping is still bypassed for the frame when explicit probe preparation succeeds. No automatic production routing or main merge.
