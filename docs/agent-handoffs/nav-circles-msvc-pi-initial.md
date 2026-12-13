# NAV circles test builds with MSVC

Base: main at 0b9334cf87. Branch `fix/nav-circles-msvc-pi`, code commit 25d682f124 (`tests/libraries/nav_circles.cpp`).

## Problem

`tests/libraries/nav_circles.cpp` (added in bf5793bce3) uses `M_PI` at lines 39 and 56. MSVC defines `M_PI` only when `_USE_MATH_DEFINES` is set before `<cmath>`, so the Windows MSVC build fails:

```
nav_circles.cpp(39): error C2065: 'M_PI': undeclared identifier
nav_circles.cpp(56): error C2065: 'M_PI': undeclared identifier
nav_circles.cpp(56): error C2737: 'arc': const object must be initialized
```

The CI job Windows MSVC builds all targets, so it stops here. Engine code is not affected.

## Change

`#include <numbers>` and `std::numbers::pi` in the two places. The target already builds with `cxx_std_20`.

## Tests

MSVC 19.44, `cl /std:c++20 /EHsc` with the target's sources (`tests/libraries/nav_circles.cpp`, `engine/core/Fixed.cpp`, `engine/core/FixedMath.cpp`):

| Source | Config | Compile | Run |
|---|---|---|---|
| main 0b9334cf87 | Debug `/MDd /Od` | C2065 (above) | - |
| this branch | Debug `/MDd /Od` | ok | `nav_circles PASS` |
| this branch | Release `/MD /O2` | ok | `nav_circles PASS` |

The run printed `circles basics PASS (cost 13.0664 analytic 13.0576)`, `circles random scenes PASS (172 routes, 113 arcs, 68 blocked ends)`, `circles off-mesh links PASS (link 2868, around 12134)`.

## Not run

The test through CMake/CTest on Windows (compiled by hand with the same sources), Linux and macOS (no change in behaviour: same value of pi).

## Next step

Review, then PR to upstream.
