# Handoff — SPATIUM stage 49: spherical cell topology and the geodesic grid

Asked 2026-12-12 ("Давай добавим", after the cube-sphere vs icosphere discussion): a common interface for sphere
grids, cube-sphere as the default, a geodesic icosphere as the second option, GPU twin. World, rendering and
editors stay on the cube-sphere. Path search on these grids (A*, HPA*, flow fields) is NAV's.

## Inventory first
- No icosphere/geodesic grid existed in the engine; the cube-sphere is `engine/spatial/CubeSphere.h` (stage 48).

## Added
- `engine/spatial/SphereTopology.h`: `SphereCellTopology` (cellCount, maxNeighbors, cellFromDir, cellCentre,
  neighbors, cellArea Q32 sr, stepChord), `CubeSphereTopology` (wraps CubeSphere unchanged), `GeodesicSphere(n)`
  (n <= 2048, exact lattice, neighbour CSR ascending, greedy cellFromDir), `bakeSphereSteps`.
- `engine/spatial/GpuGeodesicSphere.h`: GPU twin of GeodesicSphere::cellFromDir (same reduction, exact 64-bit
  dots, face pick + greedy walk with lowest-id ties).

## Evidence (Linux x64, this container)
- `spatium_topology49`: PASS with GCC -O2, Clang -O2 (-Wall -Wextra -Werror) and GCC ASan/UBSan: counts 10n²+2,
  12 pentagons, symmetric sorted neighbours, positive areas (sum <= 4 pi, > 0.99 for n >= 8), cellFromDir equals
  brute-force argmax for n 1..40 (incl. directions far above 2^24), CubeSphereTopology equals CubeSphere.
- `AIVERSE_SPATIUM_GPU_ONLY=49` on lavapipe (Vulkan) and llvmpipe (GLES): 57742 directions PASS bit-identical.

## Not run
- Metal (`spatium_gpu_metal`), Android, Mac quick gate. Merged first per the user's rule.

## Next
- NAV thread: cell searches on `bakeSphereSteps` output (any topology); HPA*/flow fields on arbitrary clusters.
