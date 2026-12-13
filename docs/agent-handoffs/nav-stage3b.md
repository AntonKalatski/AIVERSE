# Handoff — NAV stage 3b (sparse 3D flow fields for groups)

Owner: NAV library (engine/nav). Branch: nav-3b (not pushed, not merged; the integrator squashes it into main).
Foundation: engine/nav/SparseNavVolume.h (stage 3, unchanged here). engine/spatial untouched.
Tested commit: `bd901df8` (code + tests); this handoff is the following commit.

## Changed paths
- `engine/nav/SparseVolumeFlowField.h` (new): CPU field.
- `engine/nav/GpuSparseVolumeFlowField.h` (new): GPU twin.
- `tests/libraries/nav_sparse_flow.cpp` (new) + `CMakeLists.txt` entry `aiverse_nav_sparse_flow_tests` / test
  `nav_sparse_flow` (LABELS "NAV"), next to `aiverse_nav_volume_tests`.
- `tests/render/nav_gpu_sparse_flow_fixture.h` (new), one include + one call (`runSparseFlow(d)`) in
  `tests/render/nav_gpu_fixture.h`. The Vulkan, GLES and Metal runners (`nav_gpu_vulkan.cpp`, `nav_gpu_gles.cpp`,
  `nav_gpu_metal.mm`) all include that fixture.
- Not edited (integrator): docs/nav.md, docs/devlog/systems.json, docs/features/*.json.

## API (namespace aiverse::nav)
- `SparseVolumeFlowField::build(vol, goals, region = {}, links = {})` -> bool. Integration field value(v) = cheapest
  walk v -> any goal voxel (goals 0, unreached `kSparseFlowInfinity`), one reverse `integerDijkstra`
  (BestFirstSearch.h). Steps: the 26 neighbours with VolumeNavigation's costs 10/14/17 and no-corner-cutting rule,
  evaluated forward from the moving voxel (that rule is not symmetric for corner steps, so the reverse search tests the
  step from the predecessor). Returns false on bad input (link table) or overflow (`overflow()`).
- `update(newVol, changedBricks, changedLinks = {})` -> bool (see guarantees).
- Queries: `value(v)`, `direction(v)` (code), `next(v)`, `sample(Vec3 p)` -> `SparseFlowSample {valid, atGoal,
  voxel, next, value, code, linkEdge, target (next voxel centre), direction (unit Fixed vector, zero at goals)}`,
  `center(v)`, `brickKeys()`, `brickValues(b)`, `brickDirections(b)`, `bytes()`, `lastSettled()` (Dijkstra
  expansions of the last build/update).
- `SparseFlowRegion {useCorridor, corridor (sorted brick keys), brickRadius (Chebyshev bricks from a goal brick,
  -1 none), maxBricks (default 65536, <= kSparseFlowMaxBricks = 2^22)}`. Outside the region is a wall (steps and
  corner tests). Unbounded regions are allowed on the CPU (limited by the volume and maxBricks; a rock volume with a
  tunnel needs none).
- `sparseFlowCorridor(route voxels, widen)`: bricks along consecutive route points (brick-space line), Chebyshev
  widened, sorted (e.g. from a coarse route of 3a or findVolumePath cells).
- `sparseFlowCandidateBricks(vol, goals, region)`: every allowed, not entirely solid brick (the GPU slots); nullopt
  for unbounded regions or > maxBricks.
- GPU: `GpuSparseVolumeFlowField` (`initialize`, `encodeInit`, `encodeSweeps(n)`, `encodeDirections`), host helpers
  `gpuSparseFlowWords(vol, slots, links)`, `gpuSparseFlowGoals`, `gpuSparseFlowParams`, `gpuSparseFlowIndex`.

## Id schemes
- Stored field: bricks sorted by key, local index lx + 8 (ly + 8 lz) (SparseNavVolume convention).
- Direction codes: k in 0..25 = `kSparseFlowSteps` (loop order dz, dy, dx each -1..1, centre skipped);
  `kSparseFlowLink (26) + e` = GridLinks edge e; `kSparseFlowNone` = goal / solid / unreached. Best value(next) + cost,
  steps first then the node's out-links in edge order, strict < (first wins ties) — mirrors gridFlowDirectionsLinked.
- Off-mesh links: `SparseFlowLinks {voxels, links}`: link node id i <-> voxels[i] (distinct voxels, GridLinks built
  over voxels.size() nodes). Works for any volume size (no dense voxel numbering needed). The GridLinks object must
  outlive the field; switch with `setEnabled` and report the link ids to `update`.
- GPU global voxel index: slot * 512 + local, slot = index in the sorted candidate list. Words layout: see the
  header comment of GpuSparseVolumeFlowField.h (masks, 27-entry neighbour-slot table per slot, link edges in edge
  order, out-list sorted by (voxel, edge)).

## Guarantees
- Values equal a brute-force Dijkstra on the dense equivalent; directions descend exactly (value = value(next) +
  cost), so following them from any reached voxel reaches a goal with total cost == value.
- Only bricks holding a reached voxel are stored (512 values + 512 codes + 16 mask words + 27 neighbour slots).
- update: voxels in changed bricks and every voxel whose descent chain enters a changed brick (or whose step touches
  one) are reset; untouched voxels within one voxel of them, and link ends of reset sources, reseed a Dijkstra that
  also lowers values where the change opened a shorter way; directions are recomputed in dirty bricks + their 26
  neighbour bricks + every link source. Result == fresh build on the new volume (keys, values, codes), provided all
  changed bricks and switched links are reported. Bounds/origin/cell must stay the same (else false: rebuild).
  Dijkstra work is limited to the affected voxels; the taint scan is O(n log n) in the stored field.
- GPU: in-place Bellman-Ford over the slots (voxel threads pull over the 26 forward steps, one thread per link edge)
  to the fixed point = the CPU Dijkstra distances, then the direction pass; bit-identical (tested). Reads of values
  written in the same dispatch are atomic (`atomicAdd(x, 0)` in GLSL — Adreno stale-load note), sweeps are encoded in
  batches of 8 per submit in the fixture.

## Evidence (Linux x64, GCC, this container, commit bd901df8 content)
CPU (`g++ -std=c++20 -O2 -Wall -Wextra -I. tests/libraries/nav_sparse_flow.cpp engine/core/Fixed.cpp
engine/core/FixedMath.cpp -o <tmp>/nav3b && <tmp>/nav3b`, no warnings), real output:
```
dense parity: 30 scenes, 30995 reached voxels, 486 walks, 12 link moves
update == rebuild: 48 updates (Dijkstra expansions: update 94620, full rebuild 359136)
4096^3 open, radius 4: 729 bricks, 308.8 ms, 3.03 MiB, 373080 expansions
4096^3 open, corridor (4374 bricks listed): 4374 bricks, 1753.6 ms, 18.42 MiB, value 38400
4096^3 rock tunnel: 512 bricks, 191.0 ms, 2.11 MiB, 261760 expansions
tunnel pocket update: 37.0 ms, 593 expansions (rebuild 262272)
nav_sparse_flow: PASS
```
(whole test 3.9 s wall.) The unbounded open-air build with maxBricks 2000 fails with overflow() as intended.
GPU (NAV GPU runner built against the shared engine build with this worktree's headers; whole fixture suite):
- Vulkan (lavapipe): all fixtures PASS, including
  `NAV GPU sparse flow parity PASS (22 fields, 226304 voxels, 140423 reached, 11 link codes, up to 152 sweeps; bit-identical)`.
- GLES (llvmpipe, surfaceless EGL): all fixtures PASS, same sparse flow line, exit 0.
Covered on GPU: 5 random scenes x (covering radius, radius 1, corridor), links, a CPU-updated field after brick
changes + a link switch, a 4096^3 open volume (radius 2) and a 4096^3 rock tunnel with a corridor and a link.
Genre check: `python3 tools/genre/check_engine_genre_free.py` -> exit 0 (pre-existing debt only).

### Not run
- Metal (`aiverse_nav_gpu_metal`), Android/Adreno, Mac quick gate: Mac thread.
- ctest through a CMake build of `aiverse_nav_sparse_flow_tests` (the target was compiled directly with the same
  sources and flags as above, not through CMake).

## Limits
- GPU: slots * 512 + link edges <= kMaxGpuQueryEntries (about 8191 bricks per field); the region must be bounded;
  sweeps ~ longest shortest path in voxels (152 here), so long corridors cost many sweeps — chunk long routes into
  corridor segments or use the CPU field. Values must stay < 2^31.
- CPU speed ~0.8 us per expansion (2.2 M voxels in 1.75 s for a 4374-brick corridor); maxBricks guards memory
  (about 4.3 KiB per stored brick).
- No per-voxel cost multipliers (uniform 10/14/17 like VolumeNavigation). No hierarchical (lazy per-brick) field:
  the whole region is integrated at once.

## Next steps
- 3d integration: docs/nav.md section, skill/MCP/Studio exposure, captures; groups (Flocking/Formations) can use
  `sample(p).direction` as the desired heading of each member.
- Optional: corridor from 3a's hierarchical route; lazy per-brick fields seeded from brick-face distances (as
  CellFlowField's hierarchical mode does in 2D); GPU dispatch chunking past 8191 bricks.
