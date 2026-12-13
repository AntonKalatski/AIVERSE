# NAV raycast passes rectangle corners

Base: main at 3204489122. Branch `fix/nav-smooth-path-last-segment` (name kept from the first version of PR #403): `engine/nav/NavMesh.h`, `engine/nav/GpuNavCorridor.h`, `tests/libraries/nav_corridor.cpp`. Depends on #398 for the gcc/clang build.

## Problem

`nav_corridor` fails on Linux x64 clang and Linux arm64 gcc (`nav_corridor.cpp:174`, `hh.reached`) and passes on Linux x64 gcc and MSVC.

1. Test: `nav_corridor.cpp:147` called `at(r.range(4, 156), 0, r.range(4, 156))`. The order of the two draws is unspecified, so clang and arm64 gcc test other scenes than x64 gcc and MSVC. MSVC with the draws forced into clang's order fails the same check.
2. Engine: in that scene a smoothed path has a segment from the last cut (20.0625, 32.875) to the goal (21.75, 29.5) that lies on the input segment mid (17.75, 37.5) to goal, which `raycast` reaches. `raycast(cut, goal)` stops. Step by step: both walks leave rect 116 at the corner (20.5, 32.0), enter rect 104 `[20.0..20.5]x[31.5..32.0]` and leave it through its +x side at the end of the portal `[31.5..32.0]` to rect 103. For `mid -> goal` the exit point is exact. For `cut -> goal` `te` rounds to 16990/65536, the exit point is (20.499985, 32.000046), `along` is 3 raw units past the portal end, and `lo <= along <= hi` stops the walk.

How often (courtyard scene, seeds 1-3, radius 1-2, about 1.7 million random rays): 0.09-0.14 % of rays with endpoints on quarter units (0.3-0.55 % of the rays that reach), 0.001-0.003 % with arbitrary fixed-point endpoints.

## Change

- `NavMesh.h` `Mesh::raycast`: `along` is clamped to the extent of the side the walk leaves through. The true exit point lies on that side (`te <= tx, tz`), so the clamp only undoes rounding.
- `GpuNavCorridor.h` `rayWalk`: the same clamp, so the twin stays bit-identical.
- `nav_corridor.cpp:147`: the two draws go into named locals, one order on every compiler.

## Tests

- Fork CI: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48743032941 (Linux x64 gcc, x64 clang, arm64 gcc, merged with fix/nav-bidirectional-vialink-init: nav_corridor, nav_links, nav_search, nav_gpu_vulkan on lavapipe and nav_gpu_gles on Mesa pass; GPU corridor parity bit-identical, 429 reached of 1500 rays, 200 smoothed paths with 3002 points)
- MSVC 19.44 by hand, all ten NAV CPU tests (`/O2`): pass. Output identical to main except `nav_corridor`: 713 reached, 1665 blocked (main with the fixed draw order fails).
- Random-ray study: every ray the clamp lets through has 65 samples inside the rectangles it visits; no ray that reached before is blocked.
- GLSL: the corridor kernels compile with the vendored glslang to SPIR-V and as GLES 3.1.

## Not run

`nav_gpu_metal`, macOS, MinGW.

## Next step

Author review.
