# SPATIUM Stage 30C — CPU-tested Metal roster admission

Task #341. Code commit 24bc2f37e7e3b3b2c27a8a8658aba561ee043173; previous 8838781a.

`engine/render/StrataMetalIcbRoster.h` provides bounded exact source and finite transform matching, rejects ambiguous coincident objects, and enforces unique item/probe/token with valid roster bounds. Renderer3DModels.cpp consumes both predicates. `tests/libraries/spatium_metal_icb_roster.cpp` exercises valid capacity 1–16 and zero/overflow, duplicate identities, null and nonfinite transforms, and unmatched source/transform. CMake registers ordinary spatium_metal_icb_roster test. Manifest and migration ledger updated.

Actual evidence: standalone GCC and Clang -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I. compile and run PASS; Clang -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -I. compile and run PASS. Exact tested header Git blob 5cffa1505f22696a31a518d69ebdedfdc1697b72 and fixture e0e3cc5e287b02dab462c979404d98446c9ddc1e matched committed blobs prior to ref update. 3/3 isolated CPU runs, no sanitizer reports. Full checkout blocked by DNS exit128, Linux no xcrun. Renderer/CMake/native Metal, CTest, catalog checks and performance NOT RUN.

Next: run both strict native PBR fixtures and ordinary regression on Mac; then design scene-owned multi-item packets, remove explicit batching restriction by preventing ordinary batches from swallowing reserved items, and calibrate total GPU/CPU cost before automatic routing. Default production unchanged. No main merge.
