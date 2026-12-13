# NAV stage 3c handoff: any-angle paths in large sparse 3D volumes

Branch `nav-3c`. Code commit tested: `abb49a0c` (this handoff is a separate commit on top). Not merged; the
integrator squashes into `main` and updates `docs/nav.md`, `docs/devlog/systems.json` and `docs/features/*.json`
(not touched here).

## Files

- `engine/nav/SparseVolumeAnyAngle.h` (new, header-only): sparse line of sight, Theta*, Lazy Theta*, links on
  sparse volumes, string pulling.
- `engine/nav/GpuSparseVolumeAnyAngle.h` (new): GPU twin (Vulkan / GLES 3.1 / Metal from one shader body).
- `tests/libraries/nav_sparse_anyangle.cpp` (new) + `CMakeLists.txt` entry `aiverse_nav_sparse_anyangle_tests`,
  ctest `nav_sparse_anyangle`, LABELS `NAV`, next to `aiverse_nav_volume_tests`.
- `tests/render/nav_gpu_sparse_anyangle_fixture.h` (new), included and called from `tests/render/nav_gpu_fixture.h`
  (one `#include`, one `runSparseAnyAngle(d);` line). The Vulkan, GLES and Metal runners
  (`tests/render/nav_gpu_{vulkan,gles}.cpp`, `nav_gpu_metal.mm`) all call `nav::test::run`, so Metal runs the same
  fixture.
- `skills/core/aiverse-nav/SKILL.md`: one bullet for the new API.
- `engine/nav/SparseNavVolume.h` and `engine/spatial/*` are unchanged (read only).

## API (namespace `aiverse::nav`)

- `sparseLineWalk(vol, a, b, skipBricks = true[, visit])` -> `SparseLineResult {clear, stop, crossings, steps,
  skips}`; `sparseLineOfSight(vol, a, b)`; `voxelLineWalk(solid, a, b[, visit])` (same plain walk on any space, e.g.
  a dense `VolumeGrid`); `sparseStepLegal(solid, c, dx, dy, dz)` (VolumeNavigation's step rule).
- `makeSparseVolumeLinks(vol, endpoints, links)` -> `SparseVolumeLinks` (GridLinks over endpoint indices,
  `endpoints[i]` is node i's voxel; distinct, inside the bounds, else `std::invalid_argument`).
- `sparseAnyAngleSearch(vol, start, goal, SparseAnyAngleOptions{mode, maxExpanded, links, skipBricks})`,
  `sparseThetaStar(...)`, `sparseLazyThetaStar(...)` -> `SparseAnyPath {vertices, viaLink, cost, expanded,
  lineTests, reached, partial}`; `sparseAnyPathCost`, `sparsePathPoints` (voxel centres).
- `sparseStringPull(vol, path, viaLink = {}, window = all, outViaLink = nullptr)`.
- Helpers: `sparseVoxelKey` / `sparseVoxelOfKey`, `sparseEuclid`, `sparseIsqrt64`, `kSparseAnyAngleMaxSide`
  (2^20 per axis), `SparseAnyHeuristic`.
- GPU: `GpuSparseVolumeAnyAngle` (`encodeLines`, `encodeSearch`), `gpuSparseAnyWords(vol, links, &linkOffset)`,
  `gpuSparseAnyParams(...)`, `gpuSparseAnyScratchStride(table, edges)`, status bits `kGpuSparse*`.

## Rules and guarantees

- **Line rule.** Segment between voxel centres a -> b as an exact integer 3D DDA: the n-th crossing on axis k is at
  t = (2n - 1) / (2|d_k|), compared by 64-bit cross-multiplication. Each step crosses all axes that tie for the
  earliest crossing, so it is one 26-neighbour move, and it must satisfy VolumeNavigation.h's step rule (target free;
  for 2 / 3 moving axes, the face neighbour on every moving axis free). Consequences: every graph step is exactly a
  clear one-step segment (tested); like the graph, a corner crossing leaves the other three voxels around that corner
  unchecked; the test is directed (for corner crossings a -> b and b -> a check different face neighbours). Searches
  always test parent -> successor in path direction.
- **Brick skipping.** In a Free brick (or absent brick on a free background), clipped to the bounds, the walk jumps
  in closed form to the last crossing before the box exit (formula in the header); the exit step is a plain step;
  a step into a Solid brick fails at the first lookup. The result (clear, stop voxel, crossings) equals the plain
  walk; tested on 9600 random walks over two representations, with landings checked to be a subsequence of the
  plain walk and every jumped voxel in one free brick.
- **Costs.** `euclid = floor(sqrt(100 * (dx^2 + dy^2 + dz^2)))` in 64-bit integers: 26-neighbour steps cost
  10 / 14 / 17 exactly as VolumeNavigation.h; any-angle edges the same formula; link edges their own cost; uint32
  saturating sums. Floor rounding per segment means a path may cost up to one unit per segment more than a
  26-neighbour path on the same line (the GridAnyAngle.h convention); the test checks `cost <= A* + vertices`.
- **Search.** Keys (f, h, key) with key = lexicographic voxel order (60 bits), strict total order on CPU and GPU.
  Theta* takes u's parent when parent -> v is clear; Lazy Theta* assumes it and checks at pop, falling back to the
  best closed predecessor (26 steps in fixed order, then enabled link edges entering the voxel). Budget: at most
  `maxExpanded` expansions (goal pop not counted); budget hit or unreachable goal -> path to the expanded voxel
  nearest to the goal (smallest h, then key), `partial = true` (VolumeNavigation.h behaviour).
- **Links.** Enabled link edges after the 26 steps, h = LinkHeuristic over euclid (shared GridLinks.h code). A voxel
  reached over a link keeps the link source as parent; its successors never take a line-of-sight shortcut across the
  link; string pulling never spans a vertex entered over a link. So a link edge is never replaced by a line of sight
  (tested with a cheap teleport across open space: both endpoints stay vertices).
- **Determinism / GPU.** No float anywhere. GPU labels live in a per-thread open-addressing table whose layout never
  changes a result (only overflow, reported as status 8). Results, path keys, via-link flags, costs, expansion
  counts and line-walk counters (clear, crossings, steps, jumps) are compared bit for bit.

## Tests run (at `abb49a0c`, from the worktree root)

CPU (no full engine build):

```
g++ -std=c++20 -O2 -Wall -Wextra -I. tests/libraries/nav_sparse_anyangle.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp -o $TMPDIR/nav3c && $TMPDIR/nav3c
lines: 9600 walks (2070 clear) skip == plain == dense; 11727 brick jumps, 120758 plain steps vs 47357 with skipping
searches: 300 queries x 3 representations identical, 299 reached; shorter than 26-neighbour A*: Theta* 291, Lazy 288; line tests Theta* 296847, Lazy 22141
links: 304 routes reachability == A* with links, 146 link steps, teleport kept
budget: 154 partial paths; string pulling: 120 A* paths (120 shortened)
big: 4096^3 bounds, 51 bricks stored
big line (11620 crossings): skipping 0.090 ms (1257 jumps, 1452 steps), plain 0.269 ms (11610 steps)
big Theta* around the slab: 4 vertices, cost 1031, 15976 expanded, 220574 line tests: 128.1 ms skipping, 314.5 ms plain
big Lazy Theta* around the slab: 4 vertices, cost 1031, 16137 expanded, 16137 line tests: 49.3 ms skipping, 63.9 ms plain
big Theta* straight shot (1000 crossings): 18912 expanded, 343585 line tests, 1613.5 ms skipping, 5323.5 ms plain
big Lazy Theta* straight shot (1000 crossings): 18912 expanded, 18912 line tests, 178.5 ms skipping, 412.5 ms plain
nav sparse any-angle PASS
```
(exit 0, about 11 s on the Linux container; the ctest target was not built through CMake here.)

GPU (NAV GPU runner rebuilt with this worktree's headers against a prebuilt engine, Linux, software drivers; the
whole NAV fixture suite runs, 19 PASS lines, exit 0 for both):

```
Vulkan (lavapipe):  NAV GPU sparse any-angle parity PASS (200 Theta* / Lazy Theta* searches, 189 reached, 10 partial, 11 link steps; 2464 line walks, 1018 clear, 13608 brick jumps)
GLES (llvmpipe):    NAV GPU sparse any-angle parity PASS (200 Theta* / Lazy Theta* searches, 189 reached, 10 partial, 11 link steps; 2464 line walks, 1018 clear, 13608 brick jumps)
```

Not run: Metal (no Mac here; the shader uses only the shared GLSL/MSL subset and the same macros as
GpuVolumeNavigation.h, but it has not been compiled by a Metal compiler), the merged-tree Mac quick gate, the CMake
ctest target. `python3 tools/genre/check_engine_genre_free.py`: unchanged pre-existing debt (1 file, word 5), none in
the new files.

## Limits

- Bounds side at most 2^20 voxels per axis (throws otherwise).
- Brick skipping works per 8^3 brick: in open space a jump plus one exit step per brick, about 8x fewer steps than the
  plain walk, 3x less wall time on a 11620-crossing line (per-brick lookup cost dominates). Runs of absent bricks are
  not skipped in one jump (no coarser occupancy level).
- Floor-rounded integer costs make many voxels near a long straight line tie on f, so Theta* / Lazy Theta* expand a
  thin tube around it (18912 expansions for a 1000-crossing shot in empty space). Lazy Theta* runs one line test per
  expansion and is ~9x faster than Theta* there. A finer cost unit would change the 10 / 14 / 17 step costs, which the
  stage kept equal to VolumeNavigation.h.
- CPU labels use `std::unordered_map` (only looked up, never iterated); GPU needs a table and heap sized per query
  (fixture: table 2N + 64, heap 16N + 64 for N voxels in the bounds; 2^16 / 2^19 for the 4096^3 scene's short
  searches). Long searches on huge volumes need large per-thread buffers.
- Links live in `SparseVolumeLinks` (endpoint table) in this header, not in SparseNavVolume.h; if sibling stages
  (hierarchical volume search, 3D flow fields) need sparse links too, consolidate on one type.
- No MCP / Studio / Lua exposure yet (library + skill bullet only).

## Next steps

- Integrator: merge with siblings 3a / 3b (trivial conflict in `tests/render/nav_gpu_fixture.h`), document in
  `docs/nav.md`, run the Mac quick gate and the Metal NAV GPU runner.
- Optional: a coarse occupancy level (e.g. 64^3) to jump runs of absent bricks; consolidate sparse link endpoints
  with stage 3a/3b; route the hierarchical sparse search's refinement through `sparseStringPull`.
