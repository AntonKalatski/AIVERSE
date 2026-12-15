# shatter-gcc-werror — initial handoff

Branch `fix/shatter-gcc-werror`, base `main` at 55040a191a, main bba57e9487 merged in. Code commits: 1ec9449cfa (SHATTER),
then the LIQUA one after the merge.

## Problem

Linux CI with gcc and `-Werror` stops on main:

```
examples/destruction/building_demo.cpp:342:18: error: unused variable 'top' [-Werror=unused-variable]
tests/render/compute_gpu_destruction_fixture.h:288:21: error: loop variable '<structured bindings>' creates a copy from type 'const std::pair<unsigned int, unsigned int>' [-Werror=range-loop-construct]
```

The first stops `aiverse_shatter_building_demo`, the second `aiverse_compute_gpu_vulkan` and `aiverse_compute_gpu_gles`.
Clang (`-Werror`) also stops on the first, and on LIQUA F12:

```
engine/fluid/LiquaZone.h:57:20: error: unused variable 'w' [-Werror,-Wunused-variable]
```

which stops `aiverse_game`, `aiverse_game_view`, `aiverse_editor_core` and the `liqua_*` tests.

## Change

- `buildFrameBuilding()` no longer declares `top` (nothing reads it there; `floorBase` has no side effects).
- The seed loop in the destruction GPU fixture binds `const auto& [n, seed]`.
- `liquaZoneWater()` no longer declares the unused `LiquaZoneWater w` (both paths return `liquaZoneWaterAt(...)`).

## Test

The build itself, then the `compute_gpu_vulkan` and `compute_gpu_gles` ctests on lavapipe / Mesa and the `liqua_*` ctests.

Linux CI (gcc and clang, GPU tests): pending.

## Not run

- Windows, macOS, iOS, Android, web; the Mac quick gate.

## Next step

Linux CI result; review; squash into main.
