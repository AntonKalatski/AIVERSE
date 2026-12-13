# NAV stage 3e handoff: planet navigation (sphere cell topologies)

Branch `nav-planet`. Code commit tested: `791f5b07` (this handoff is a separate commit on top). Not merged; the
integrator squashes into `main` and updates `docs/nav.md`, `docs/devlog/systems.json` and `docs/features/*.json`
(not touched here).

## Files

- `engine/nav/SphereNavigation.h` (new, header-only): planet navigation model, A*, HPA*, flow fields, great-circle
  line of sight, smoothing, pose sampling.
- `engine/nav/GpuSphereNavigation.h` (new): GPU twins. Searches reuse `GpuCellSearch` kernels; new `GpuSphereLines`
  (two kernels: Samples, Walk) around SPATIUM's unchanged `GpuCubeSphere` / `GpuGeodesicSphere` cellFromDir.
- `engine/nav/CellRouteGraph.h` (new): `CellRouteGraph`, `bakeCellHpaRoute`, `bakeClusterHpaRoute` moved verbatim out of
  `GpuCellSearch.h` (which now includes it), so CPU code can use them without GPU headers. `bakeClusterHpaRoute`
  gained an overload taking `crossCost(cell, across)`; the old signature delegates with 10, results unchanged.
- `tests/libraries/nav_sphere.cpp` (new) + `CMakeLists.txt` target `aiverse_nav_sphere_tests` (links
  `engine/spatial/CubeSphere.cpp`), ctest `nav_sphere`, LABELS `NAV`, next to `aiverse_nav_sparse_anyangle_tests`.
- `tests/render/nav_gpu_sphere_fixture.h` (new), included and called from `tests/render/nav_gpu_fixture.h` (one
  `#include`, one `runSphere(d);`). The GPU runners already link `CubeSphere.cpp` through `aiverse_engine`.
- `skills/core/aiverse-nav/SKILL.md`: one bullet.
- `engine/spatial/*` and `engine/game/*`: unchanged.

## API (namespace `aiverse::nav`)

`SphereNavigation nav(topology)` (topology must outlive it; `CubeSphereTopology` and `GeodesicSphere` recognised,
any other `SphereCellTopology` works with caller clusters):
- `setCellCosts(vector<uint8_t>)` / `setCellCost(cell, c)`: 0 blocked, 1..255 multiplier; `setLinks(GridLinks)` over cell
  ids, `setLinkEnabled`; `prepare()` bakes `surfaceTable()`, `stepTable()` (surface + links), `reverseTable()`.
- `findPath(start, goal, maxSettled)` -> `SpherePath {cells, viaLink, cost, reached, settled}`; `distancesFrom`,
  `heuristicTable(goal)`, `stepCost(u, v, &viaLink)`.
- `flowField(goals)` -> `SphereFlowField {goals, value}`; `flowStep` (index into `stepTable().steps`), `flowNext`,
  `flowFollow`.
- `buildHpa(span)` / `buildHpaClusters(clusterOfCell)`, `findPathHpa(start, goal, &SphereHpaStats)`, `planHpa`
  -> `SphereHpaPlan {fromS, toT, route, way, settled, found}`, `clusterTable(c, reverse)`, `hpaTopology`, `hpaGraph`.
- `lineSamples(a, b)`, `lineWalk(a, b, &cells)` -> `SphereLine {clear, stop, cost, entered, samples}`;
  `smoothPath(path, window)` -> `SphereRoute {vertices, viaLink, cells, cost}`, `routeFromKept`, `shortcutVisible`,
  `pathPrefix`; `routeTurns(route)`, `sampleRoute(route, turns)` -> `SpherePose {dir, heading, segment, end}`.
- GPU: `gpuSpherePathQuery`, `gpuSphereSeedQuery`, `packGpuSphereCentres`, `gpuSphereLineParams`, `GpuSphereLines`
  (`encodeSamples`, `encodeWalk`), `kGpuSphereSlotOverflow`.

## Rules and guarantees

- **Steps.** The topology's neighbours (from `spatial::bakeSphereSteps`, topology order). u -> v legal when both cells
  are open; on the cube-sphere a diagonal also needs both side cells open (no corner cutting; geodesic neighbours
  share an edge). Cost = (chord + 1) * cost[v], chord = floor of the exact Q16 chord (SPATIUM's CSR cost). Links
  (cost in the same units) follow the surface steps in GridLinks out order.
- **Heuristic.** base(a, b) = floor(|ca - cb|) * minCost; admissible and consistent because every step costs at least
  its exact chord (the + 1), and chords obey the triangle inequality; with links the shared `LinkHeuristic`. Tested:
  `heuristicTable(goal)[v] <= true cost` at every cell, with and without links.
- **A\*.** `CellAStarQuery` over `stepTable()` (keys (f, h, cell)); unreachable / budget: closest cell by heuristic.
- **HPA\*.** Cube-sphere: face tiles span x span (span <= 16), borders by `cellClusterTopoBorders` (the game's planet
  tiling). Geodesic: cluster = `GeodesicSphere(ceil(n / span)).cellFromDir(cell centre)` (spherical Voronoi of the
  coarse grid, deterministic). Other: `buildHpaClusters`. Generic borders: all steps between clusters, a-side cells in
  chain order (consecutive cells adjacent, else a new run; runs split every 16 pairs). Entrances: shared
  `cellClusterHpaBorder` run rule; links between clusters become extra directed entrance pairs. Intra costs:
  Dijkstra inside the cluster with real costs; abstract route: `cellAStar` over `bakeClusterHpaRoute` (cross cost =
  real step cost); refinement A* per intra stretch. Valid paths, reachability == Dijkstra (complete), cost >= optimal.
  The graph is rebuilt whole after any cost / link change (no per-cluster dirty refresh yet).
- **Flow fields.** `integerDijkstra` over `reverseTable()`, multi-goal; descent = least value + step strictly downhill,
  first in step order (cellFlowDescent rule).
- **Great-circle line of sight.** The chord between two centres projects (from the sphere centre) onto the great-circle
  arc, so the walk samples P_i = A (n - i) + B i, n = floor(chord * 4 / minStepChord) + 1 (<= 16383, else not
  visible), maps them with the topology's exact `cellFromDir`, and requires each new cell to be entered by a legal
  surface step; clear when it ends on b. Smoothing keeps a shortcut only when clear and not dearer than the cell path
  it replaces, and never spans a vertex entered over a link. Smoothed walk = legal cell path, cost <= original; chord
  length never increases (tested).
- **Poses.** CPU only (Fixed, uses `sphereArcTurns` / `sphereRotateToward`); heading = normalize(normal(a x b) x dir).
- **Determinism.** Integers everywhere in compared results; GPU equality is bit for bit (paths, settled counts, g,
  flow values, descent steps, cluster costs, routes, refined paths, line walk results and sample counts, smoothing).

## Tests run (at `791f5b07`, from the worktree root)

CPU:

```
g++ -std=c++20 -O2 -Wall -Wextra -I. tests/libraries/nav_sphere.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp engine/spatial/CubeSphere.cpp -o $TMPDIR/nav3e && $TMPDIR/nav3e
searches: 84 pairs (80 reached, 4 unreachable) A* == Dijkstra, heuristic admissible; 40 link steps
HPA*: 80 reached paths legal, reachability == Dijkstra, 80 hierarchical, mean cost x1.122 of optimal
flow: 18 fields == Dijkstra, 702 descents reach a goal at the field cost
smoothing: 80 paths (79 shortened), 639 kept arcs visible, cost and length never increase (364 ms)
cube corners: 24 cells with 7 neighbours, 528 seam paths around corners == Dijkstra
big cube(96): 55296 cells; topology 63.9 ms, bake 282.7 ms, HPA* graph 87.9 ms (216 clusters); per query A* 1.66 ms (6454 settled), HPA* 1.14 ms (855 settled, cost x1.047), smoothing 5.59 ms; flow field 9.0 ms
big geodesic(80): 64002 cells; topology 132.5 ms, bake 135.3 ms, HPA* graph 158.8 ms (252 clusters); per query A* 2.69 ms (9923 settled), HPA* 2.92 ms (1394 settled, cost x1.028), smoothing 14.34 ms; flow field 11.8 ms
nav_sphere: PASS
```

Also PASS with `clang++ -O2 -Wall -Wextra -Werror` and with GCC `-fsanitize=address,undefined`.
`python3 tools/genre/check_engine_genre_free.py`: exit 0 (only the pre-existing recorded debt).

GPU (NAV GPU runner built from this worktree's headers against the prebuilt engine libraries; whole NAV fixture suite,
22 PASS lines, exit 0 on both):

```
Vulkan (lavapipe): NAV GPU sphere PASS: A* 80 (9 partial), flow fields 12 (8472 descents), HPA* 32 (costs, routes, refined paths), line walks 1933 (769 clear), smoothing 24 identical
GLES (llvmpipe):   NAV GPU sphere PASS: A* 80 (9 partial), flow fields 12 (8472 descents), HPA* 32 (costs, routes, refined paths), line walks 1933 (769 clear), smoothing 24 identical
```

## Not run / limits

- Metal runner, Mac quick gate, full engine build / ctest, game golden tests (engine/game untouched; the only
  shared change is the verbatim move of the route bakers, which the cells GPU fixture still exercises and passes).
- Pose sampling has no GPU twin (control-rate, per agent).
- HPA* graph: full rebuild on change; hierarchical (per-cluster lazy) flow fields not provided on spheres (the full
  field is ~9 ms at 55k-64k cells).
- Bake time is dominated by `spatial::bakeSphereSteps` (250 ms for cube(96): `stepChord` recomputes both centres per
  step); a SPATIUM-side centre cache would cut it.

## Findings

- engine/game has no duplicate cube-sphere geometry: `Surface.h` uses `spatial::CubeSphere` (neighbour table and
  directions derived from it). The game's planet A* heuristic (x9 chord in cells) is intentionally not admissible;
  the game keeps its own 10/14 cost model on the shared `CellClusterHpa` / `cellAStar` code.

## SPATIUM requests

- Expose the cellFromDir shader bodies (cube-sphere and geodesic) as GLSL functions so a kernel can map directions
  inline; today the line walk needs a separate cellFromDir dispatch over all samples.
- Cache cell centres in `CubeSphereTopology` (or in `bakeSphereSteps`) to speed up step baking.

## Next

- Per-cluster dirty refresh of the sphere HPA* graph; sphere hierarchical flow fields on the same clusters.
- MCP / Studio exposure and an example once `docs/nav.md` is updated by the integrator.
