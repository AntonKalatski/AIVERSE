# Two stable hash and noise checks compare with golden values

Base: main at 466bbd7bf0. Branch `fix/tests-golden-values`, code commit 051316d432 (`tests/terrain_control_map_test.cpp`, `tests/spectrafx_functional_volume_test.cpp`).

## Problem

- `tests/terrain_control_map_test.cpp:261`: `terrainControlDetileHash(-1,2,17)==terrainControlDetileHash(-1,2,17)`.
- `tests/spectrafx_functional_volume_test.cpp:112`: `sheetNoise(-1.25f,2.7f,3.8f)==sheetNoise(-1.25f,2.7f,3.8f)`.

Both compare a pure function call with itself ("stable hash", "stable noise"), so the check can never fail.

Found by clang-tidy `misc-redundant-expression`.

## Change

- `terrainControlDetileHash(-1,2,17) == 0xe9cbfc67u`: integer hash, computed exactly; shaders mirror this hash.
- `|sheetNoise(-1.25f,2.7f,3.8f) - 0.649325f| < 1e-4f`: float noise, computed with float32 emulation.

Test code only.

## Tests

- No red run is possible: the old checks cannot fail.
- Fork CI, Linux gcc, Linux clang and Windows MinGW: https://github.com/VirtualMaestro/AIVERSE/actions/runs/47947772451 — success on all three.

## Not run

Linux arm64 (`spectrafx_functional_volume` already fails on arm64 on main, #340), Windows MSVC, macOS.

## Next step

Review, then PR to upstream.
