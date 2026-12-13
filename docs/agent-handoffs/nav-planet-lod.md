# NAV planet polish (4.1.0): levels of detail, corridor flow fields, incremental sphere HPA*

Branch `nav-plod`. Code commit tested: `3d8308c8` (this handoff is a separate commit on top). Not pushed, not merged.
The integrator squashes into `main` and updates `docs/nav.md`, `docs/devlog/systems.json` and `docs/features/*.json`
(not touched here). A sibling branch works on route smoothing in `SphereNavigation.h` in parallel (see the line
list below for the merge).

## Files

- `engine/nav/SphereNavigationLod.h` (new, header-only): `SphereNavigationLod`, `SphereCorridor`, `SphereLodQuery`,
  `SphereLodStats`.
- `engine/nav/GpuSphereNavigationLod.h` (new): GPU twins, kernel set `GpuSphereLod` (Aggregate, Dilate, Mask) plus
  `packGpuSphereCsr`, `packGpuSphereMembers`, `packGpuSphereNeighbours`; searches reuse `GpuCellSearch`, parent maps
  reuse SPATIUM's `GpuCubeSphere` / `GpuGeodesicSphere` (unchanged).
- `engine/nav/SphereNavigation.h`: incremental HPA* refresh (HPA*, costs and dirty tracking only).
- `tests/libraries/nav_sphere_lod.cpp` (new) + `CMakeLists.txt` target `aiverse_nav_sphere_lod_tests` (sources
  include `engine/spatial/CubeSphere.cpp`), ctest `nav_sphere_lod`, LABELS `NAV`, right after `nav_sphere`.
- `tests/render/nav_gpu_sphere_lod_fixture.h` (new); `tests/render/nav_gpu_fixture.h`: one `#include`, one
  `runSphereLod(d);` after `runSphere(d);`.
- `engine/spatial/*`: unchanged.

### `SphereNavigation.h` lines changed (line numbers of `3d8308c8`)

- 33-38: header comment, paragraph on the incremental refresh (inside the HPA* bullet).
- 118-121: new `struct SphereHpaRefresh`.
- 183: `setCellCost` records the cell for the HPA* refresh (more than cells/8 pending edits: full rebuild).
- 187, 191-196: `setCellCosts` / `setLinks` force a full rebuild; `setLinkEnabled` returns early when the state does
  not change and records the link.
- 416-418: public `invalidateHpa()`, `lastHpaRefresh()`.
- 607-612: private members `hpaFull_`, `hpaCells_`, `hpaLinks_`, `inflFirst_`, `infl_`, `clusterLinks_`, `hpaRefresh_`.
- 646: `finishHpaTopology` sets `hpaFull_`.
- 661-780: `refreshHpa` rewritten (full path unchanged in result, split into `clusterPairs` / `clusterNodes`) plus the
  incremental path and `buildInfluence`.
- Not touched: `lineSamples`, `lineSample`, `lineWalk`, `shortcutVisible`, `pathPrefix`, `smoothPath`,
  `routeFromKept`, `routeTurns`, `sampleRoute`, `findPath`, flow fields, constructor.

## API (namespace `aiverse::nav`)

`SphereNavigationLod lod(fineNav, maxLevels = 3)` (fineNav must outlive it):
- `levelCount()`, `level(l)` (a `SphereNavigation`; level 0 is the fine one), `parentMap(l)` (level l -> l + 1),
  `fineToLevel(l)`, `ancestor(fineCell, l)`, `members(l, first, cells)` (CSR), `aggregateClass(M, O, S)`.
- Edits: `setCellCost(cell, c)`, `setLinkEnabled(link, on)` (fine + every level, O(levels)); `sync()` after editing
  the fine navigation directly (O(fine cells); unchanged coarse cells / links untouched).
- `pickLevel(start, goal, nearSteps = 32)`, `corridor(level, start, goal, margin)` -> `SphereCorridor {level, valid,
  route, coarse, coarseSettled, coarseCells}`, `dilate(level, cells, margin)`, `inside(corridor, fineCell)`,
  `maskedTable(corridor, table)`.
- `findPathInCorridor(corridor, start, goal, maxSettled)`; `findPathLod(start, goal, SphereLodQuery {level = -1,
  margin = 1, nearSteps = 32, maxSettled}, &SphereLodStats)` -> `SpherePath` (settled = all searches).
- `flowFieldInCorridor(corridor, goals)`, `flowStepInCorridor(corridor, field, cell)` (index into the fine
  `stepTable().steps`).
- `SphereNavigation`: `lastHpaRefresh()` -> `SphereHpaRefresh {full, dirtyClusters, borders, costClusters}`,
  `invalidateHpa()`.
- GPU: `GpuSphereLod::encodeAggregate / encodeDilate / encodeMask`, `GpuSphereLodParams`, `packGpuSphereMembers`,
  `packGpuSphereNeighbours`, `packGpuSphereCsr`.

## Rules and guarantees

- **Levels.** Level l >= 1: `CubeSphereTopology(N >> l)` / `GeodesicSphere(n >> l)` while >= 2, at most `maxLevels`.
  Other topologies: no coarse level (findPathLod = findPath).
- **Fine -> coarse map.** `parent_l(c) = level(l + 1).topology().cellFromDir(level(l).cellDir(c))` (SPATIUM's exact
  cellFromDir); `fineToLevel(l)` composes the parent maps, so the hierarchy is nested by construction. Measured: on
  the cube-sphere this equals the index parent (face, x / 2, y / 2) for all 4608 tested cells (informational, not
  relied on). A coarse cell with no fine member would be blocked.
- **Coarse cost.** M members, O open, S = sum of open classes: `O == 0 ? 0 : min(255, ceil(ceil(S / O) * M / O))`.
  Guaranteed: coarse cell open iff some fine member is open. Not guaranteed: coarse connectivity == fine connectivity
  (either direction), hence the fallback. Links: fine link i -> coarse link (ancestors of both ends, same cost,
  direction, enabled flag, ticks) on each level where the ends differ; dropped where they share a coarse cell.
- **Corridor search.** Coarse A* (that level's `findPath`, its links) between the ancestors of start and goal ->
  route cells dilated by `margin` rings of the level's topology neighbours (blocked cells included) -> fine A* that
  accepts a step (surface or link) only when both cells are inside, with the fine heuristic and keys -> if the coarse
  route or the corridor search misses, full fine `findPath`. Guarantees (tested): legal path; reached == `findPath`
  reached; cost >= optimal; corridor cost == Dijkstra restricted to the corridor. `maxSettled` applies per fine search.
- **Level pick.** d = floor(chord) / fine minStepChord; level 0 if d < nearSteps, else the largest l with
  d >= nearSteps * 2^(l-1) (capped at the coarsest level). Default nearSteps = 32 (level 4 corridors on 55k-64k cells
  are too wide; see numbers).
- **Masked table (GPU semantics).** Same CSR layout and costs as the fine table; a step with an end outside becomes
  the self step u -> u, which never improves g (CPU `CellAStarQuery` and the GPU Search kernel both skip it), so A*
  over `maskedTable` == `findPathInCorridor` bit for bit (also tested on the CPU).
- **Corridor flow fields.** Reverse multi-goal Dijkstra over the masked reverse table (outside the corridor:
  unreachable except goals); descent over the masked step table, cellFlowDescent rule; descents stay inside.
- **Incremental HPA\*.** `setCellCost(x)` dirties the clusters of every cell whose outgoing surface steps depend on x
  (x, cells stepping into x, cube-sphere diagonals with x as a side cell: a precomputed influence CSR) and of the end
  cells of links touching x; `setLinkEnabled` dirties both end clusters. Refresh: entrances of every border touching
  a dirty cluster; node lists of the clusters on both sides; intra costs of dirty clusters and of clusters whose node
  list changed (a clean cluster's inner steps did not change). Equal to a full rebuild (tested: entrances, nodes,
  partners, intra costs and query results, 160 refresh rounds on both topologies, with links). More than cells/8
  pending edits, `setCellCosts`, `setLinks`, `buildHpa*`: full rebuild.
- **Determinism.** Integers only (no Fixed representation access); fixed orders and tie breaks; GPU equality bit for bit.

## Tests run (at `3d8308c8`, from the worktree root)

CPU (`$TMPDIR` is a scratch directory):

```
g++ -std=c++20 -O2 -Wall -Wextra -I. tests/libraries/nav_sphere_lod.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp engine/spatial/CubeSphere.cpp -o $TMPDIR/lod && $TMPDIR/lod
LOD hierarchy: 18 levels, 16146 parent cells == cellFromDir, nested, aggregate rule holds; cube parents == index parent 4608 / 4608
LOD corridor: 288 searches legal, reachability == A* (6 unreachable), 251 corridor hits, 37 fallbacks (1 coarse misses, 31 reached the goal only through the fallback), 190 optimal, mean cost x1.054, 82 link steps; corridor cost == restricted Dijkstra, masked-table A* identical
corridor flow: 18 fields == restricted Dijkstra, 11977 descents reach a goal inside the corridor (831 ms)
incremental HPA*: 160 refreshes == full rebuild (graph and queries), 0 fell back to full, intra costs recomputed for 392 of 17280 cluster visits
big cube(96): 55296 cells, 5 LOD levels (cells 55296 13824 3456 864 216), LOD build 28.5 ms; 24 reached queries (22 auto-picked a coarse level)
  A*                            1.64 ms     5871 settled  cost x1.000  fallbacks 0
  HPA* (span 16)                1.09 ms      719 settled  cost x1.056  fallbacks 0
  LOD level 1, margin 1         0.97 ms     3321 settled  cost x1.036  fallbacks 0
  LOD level 2, margin 1         0.55 ms     2379 settled  cost x1.013  fallbacks 0
  LOD level 3, margin 1         0.59 ms     2322 settled  cost x1.005  fallbacks 0
  LOD level 4, margin 1         0.92 ms     3595 settled  cost x1.002  fallbacks 0
  LOD level 2, margin 2         0.83 ms     3162 settled  cost x1.007  fallbacks 0
  LOD auto level, margin 1      0.55 ms     2267 settled  cost x1.006  fallbacks 0
  HPA* graph: build 82.7 ms, full rebuild 80.6 ms, incremental refresh after one blocked cell 0.62 ms (1.4 of 216 clusters recomputed)
big geodesic(80): 64002 cells, 5 LOD levels (cells 64002 16002 4002 1002 252), LOD build 45.9 ms; 24 reached queries (24 auto-picked a coarse level)
  A*                            2.18 ms     9593 settled  cost x1.000  fallbacks 0
  HPA* (span 16)                1.94 ms     1372 settled  cost x1.030  fallbacks 0
  LOD level 1, margin 1         1.07 ms     4737 settled  cost x1.039  fallbacks 0
  LOD level 2, margin 1         0.53 ms     2823 settled  cost x1.020  fallbacks 0
  LOD level 3, margin 1         0.56 ms     2600 settled  cost x1.008  fallbacks 0
  LOD level 4, margin 1         0.86 ms     4109 settled  cost x1.010  fallbacks 0
  LOD level 2, margin 2         0.74 ms     3547 settled  cost x1.009  fallbacks 0
  LOD auto level, margin 1      0.51 ms     2559 settled  cost x1.009  fallbacks 0
  HPA* graph: build 149.2 ms, full rebuild 129.6 ms, incremental refresh after one blocked cell 0.64 ms (1.1 of 252 clusters recomputed)
nav_sphere_lod: PASS
```

(Small-planet passes use margins 0, 1, 2; margin 0 provokes the corridor misses that the fallback recovers.) Big
planets: 40 blocked caps + 10 % noise; "settled" for LOD = coarse + corridor + fallback searches; cost relative to A*.

Also: the same test PASS with `clang++ -O2 -Wall -Wextra -Werror` and with GCC `-O1 -fsanitize=address,undefined
-fno-sanitize-recover=undefined`. `tests/libraries/nav_sphere.cpp` (stage 3e test) re-run with the edited
`SphereNavigation.h`: PASS, identical counts to the stage 3e handoff (GCC and clang -Werror).
`python3 tools/numeric/check_numeric_mode.py`: `numeric mode debt: ok`. `python3 tools/genre/check_engine_genre_free.py`:
exit 0 (only the pre-existing recorded debt).

GPU (NAV GPU runner built from this worktree's headers against the prebuilt engine libraries, whole NAV fixture
suite, 23 PASS lines and exit 0 on both):

```
Vulkan (lavapipe): NAV GPU sphere LOD PASS: parent maps 5768 cells, coarse classes 1448, coarse routes 32, dilation rings 48, masked tables 32, corridor A* 32, corridor flow fields 8 (9224 descents), refreshed HPA* cost rows 323 identical
GLES (llvmpipe):   NAV GPU sphere LOD PASS: parent maps 5768 cells, coarse classes 1448, coarse routes 32, dilation rings 48, masked tables 32, corridor A* 32, corridor flow fields 8 (9224 descents), refreshed HPA* cost rows 323 identical
```

The stage 3e line (`NAV GPU sphere PASS: A* 80 (9 partial), ... smoothing 24 identical`) is unchanged on both.

## Not run / limits

- Metal runner, Mac quick gate, full engine build / ctest.
- Single jump coarse level -> fine; no cascade through the intermediate levels (coarse -> mid corridor -> fine), which
  would tighten corridors at level 4. Level 1 corridors with margin 1 are the least accurate (x1.04).
- `prepare()` still re-bakes the fine step tables in full after any edit (O(cells + steps), ~25-50 ms on 55k-64k
  cells); only the HPA* graph is incremental. Incremental step-table patching would need fixed-capacity rows.
- Corridor masks are per query (O(coarse cells) dilation, O(fine table) for the GPU masked table); the CPU search
  tests membership inline and never materialises the fine mask.
- No MCP / Studio / skill exposure in this branch (docs/nav.md and features are integrator-owned here).

## Requests

- None for SPATIUM (all needed APIs exist: `cellFromDir`, cube `faceSize`, geodesic `frequency`, shader cellFromDir
  kernels).

## Next

- Cascade refinement through intermediate levels; LOD-aware HPA* (coarse level as the abstract graph).
- MCP / Studio / skill bullet once `docs/nav.md` is updated by the integrator.
