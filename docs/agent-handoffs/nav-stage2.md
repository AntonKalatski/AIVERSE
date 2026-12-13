# Handoff — NAV stage 2 (off-mesh links, generation, following, crowds, scheduling)

User request (2026-12-10): implement all five groups proposed for NAV (tiled navmesh generation from geometry with
dynamic tile rebuild; off-mesh links, area costs, agent sizes; path corridor, steering, smoothing; formations,
flocking, multi-agent search; asynchronous requests with a per-frame budget, cache and priorities). Follow-up: off-mesh
links must work in ALL NAV algorithms, including their GPU twins. Rules: move existing engine code into NAV with
bit-identical results; every algorithm gets a GPU twin checked bit for bit; NAV builds on SPATIUM, SPATIUM stays
spatial-only. Stages land in main one at a time (squash), tests then run on main.

## Stage 2a — off-mesh links in every search (this landing)

- `engine/nav/GridLinks.h`: `GridLink`, `GridLinks` (directed edges, sorted out/in lists, on/off, GPU section),
  `LinkHeuristic` (exact relaxed distance "free movement + all links": admissible and consistent for every on/off
  state), `GraphWithLinks` / `withLinks` for the graph contract.
- Grid searches take `const GridLinks*` (default none = old code path, results unchanged): `gridAStar` and the new
  resumable `GridAStarQuery` (same pops as gridAStar; budget = live pops), `gridIntegrationField`,
  `gridFlowDirectionsLinked`, `GridHpa::build` (link ends become abstract nodes), `gridThetaStar`,
  `gridJumpPointSearch` (link starts are jump points), `gridBidirectionalAStar`, `GridLpaStar` / `GridDStarLite`
  (`setLinkEnabled`). Paths carry `viaLink`.
- `engine/nav/NavMesh.h`: `MeshLink`, `Mesh::setLinks`, `Mesh::findRoute` (walk legs funnelled, link legs),
  `Query::areaMask`. `findPath` unchanged apart from the mask (default: all areas).
- Moved: `planWithLinks`, `beginLink`, `stepLinkTraversal`, `LinkTraversal` io from
  `libraries/include/aiverselib/bots/NavLinks.h` to `engine/nav/OffMeshLinks.h` (verbatim; the library header
  forwards; cover generation stays in the library). Oracle: `tests/libraries/nav_links_legacy.h`.
- GPU: `GpuGridPathQueries.h` (new `AStar` kernel; Theta*, JPS, bidirectional, planners with links; planner stride now
  `gpuPlannerStride(N, links, edges)` = 8 + 5N + 2 + L + 2E), `GpuGridNavigation.h` (sweeps and directions with links;
  HPA* tables unchanged). Fixture `tests/render/nav_gpu_links_fixture.h`.
- Not moved: `engine/buildings/BuildingNavMeshBridge.h` keeps its room-graph policy (lifts, stair movers); it can use
  `Mesh::findRoute` later.

### Evidence (Linux x64, GCC Release, this container)
- `aiverse_nav_links_tests`: PASS — 288 grid queries (A*, sliced A*, bidirectional, JPS, Theta*, graph, HPA*, flow)
  equal a brute-force Dijkstra, 147 link steps; LPA*/D* Lite 120 checks with cell changes and link switches; mesh routes;
  moved planner = legacy on 200 cases.
- `aiverse_nav_search_tests`, `aiverse_nav_path_migration_tests`, `aiverse_library_policy_mechanics_tests`,
  `aiverse_library_navmesh_tests`: PASS (no-link behaviour unchanged).
- `aiverse_nav_gpu_vulkan` (lavapipe) and `aiverse_nav_gpu_gles` (llvmpipe): all fixtures PASS, including
  "off-mesh link queries" (A* 288, Theta* 144, JPS 144, bidirectional 144; 125437 expansions), "off-mesh link
  LPA*/D* Lite" (24 planners, 32 link switches, 8668 pops), "off-mesh link fields" (15063 cells, 117 HPA* tables),
  "off-mesh link graph" (11700 nodes).

### Not run
- Metal (`aiverse_nav_gpu_metal`), Mac quick gate, Android: Mac thread (ask the coordinator).

## Next stages
- 2b generation (Recast-like voxelisation, filters, clearance, regions, contours, tiles, dynamic obstacles, agent classes).
- 2c corridor following, steering, smoothing. 2d formations, flocking, CA*/CBS. 2e scheduler, cache, priorities.

## Stage 2b — navigation-mesh generation and tiled rebuild

- `engine/nav/NavMeshGeneration.h`: `GenConfig`, `AgentClass`/`withAgent`, `snapGeometry` (exact lattice, integer
  slope test), `GenField` (raster, filters, open spans + area boxes, connections, erosion, regions, contours over
  one word vector, layout `GenLayout`), `genWindows` (stage windows for a change), `GenSource` (nav::Source),
  `NavMeshBuilder` (build, obstacles, `setTriangles`, `update`, `digest`, `contours`, `lastWindows`).
- No existing triangle-to-navmesh generator in the engine to move: `engine/bots/NavMesh.h` samples AABB colliders
  (kept, it already feeds nav::Mesh), `engine/spatial/ConvexDecomposition.h` voxelizes solids by parity (different
  problem). Generation reuses nav::Mesh for rectangles, portals and search.
- GPU twin `engine/nav/GpuNavGeneration.h` (13 kernels, buffers geo / hf / ctr, `gpuNavGenerate`). Fixture
  `tests/render/nav_gpu_generation_fixture.h` compares every published word.
- Evidence (Linux x64 GCC, this container): `aiverse_nav_generation_tests` PASS (raster bounds 885 triangles,
  courtyard 120 rectangles / 40 contours, 8 fresh comparisons after random obstacle updates, agent classes);
  `aiverse_nav_gpu_vulkan` (lavapipe) and `aiverse_nav_gpu_gles` (llvmpipe) PASS including "navmesh generation
  parity PASS (3 agent radii + 4 tiled rebuilds, 18681 open spans, 133 contours)". Metal / Android: pending (Mac
  thread). Stage 2a golden `aiverse_tests nav_path_search_migration_golden` PASS on the merged tree.
- Next: stage 2c (path corridor with links, steering, smoothing).

## Stage 2c — corridor following, steering, smoothing

- `engine/nav/PathCorridor.h` (PathCorridor, MeshLinkTravel, smoothPath), `engine/nav/Steering.h`,
  `engine/nav/NavMesh.h` additions (raycast, moveAlongSurface, surfaceY, corridorPoints, reversePortal,
  findPath via, Route::via). No existing generic corridor follower to move: cave route following
  (`CaveEcsRouteFollow.h`) and MapGrid flow steering are domain-specific and unchanged.
- GPU twin `engine/nav/GpuNavCorridor.h`; fixture `tests/render/nav_gpu_corridor_fixture.h`.
- Evidence (Linux x64 GCC): `aiverse_nav_corridor_tests` PASS; `aiverse_nav_gpu_vulkan` and
  `aiverse_nav_gpu_gles` PASS ("corridor parity PASS (1500 rays/moves, 200 smoothed paths, 256 agents x 8
  steering ticks)"); ctest `^nav_|navmesh` 7/7 PASS. Metal / Android pending (Mac thread).
- Adreno note from the Android run: kernels here read only ping-pong or own-slot data (no flags written by other
  invocations in the same dispatch).
- Next: circles algorithm (user request, tangent visibility graph), then 2d crowds, 2e scheduler.

## Circles algorithm — shortest paths among circular obstacles

- User request "Добавь в навигацию алгоритм кругов": tangent visibility graph among circles. No existing engine
  implementation to move (only render code uses circle tangents).
- `engine/nav/CircleNavigation.h`: `CircleTables` (fixed slot per candidate: 4 bitangents per pair, 2 tangents per
  free point and circle, point-point segments, crossing angles per ordered pair, arcs per node),
  `buildCircleTables`, `CircleGraph` (CSR, `neighbors` clears the output like every graph), `CircleNavigation`
  (`build`, `setLinkEnabled`, `tables`, `findPath`, `route(tables)`); route steps merge consecutive arcs.
- GPU twin `engine/nav/GpuCircleNavigation.h` (kernels Nodes, Segs, Blocks, Arcs; CORDIC atan2 port of
  `fxAtan2Turns`); search on the read-back tables or `GpuGraphSearch` over `withLinks`. Fixture
  `tests/render/nav_gpu_circles_fixture.h`.
- Evidence (Linux x64 GCC): `aiverse_nav_circles_tests` PASS (basics: cost 13.0664 vs analytic 13.0576; 172 random
  routes, A* = Dijkstra, all feasible; links). `aiverse_nav_gpu_vulkan` (lavapipe) and `aiverse_nav_gpu_gles`
  (llvmpipe) PASS: "circles parity PASS (8 scenes, 180912 node slots, 21457 clear segments, 127463 free arcs
  bit-identical; 37 routes equal on GPU tables and GPU graph field, 9 link steps)". Metal / Android pending.
- Adreno: every kernel reads only buffers written by earlier dispatches (no same-dispatch flags).
- Next: composite planner (regions with different NAV algorithms, deprecate the old hybrid), then 2d, 2e.

## Composite planner and the map grid's hybrid mode

- User requests: "алгоритм, в который можно подключать несколько любых алгоритмов для разных частей карты" and
  "Нынешний гибрид можешь депрекейтнуть". `engine/nav/CompositePlanner.h` (regions, transitions, links, leg cache,
  abstract A* with LinkHeuristic, string pulling that keeps link ends), `engine/nav/CompositeRegions.h` (grid A* / JPS /
  Theta*, navmesh, circles regions, `compositeGridTransitions`).
- `MapGrid::hybridPath` now builds a composite planner per query (region per HPA* cluster, navmesh or grid A* legs,
  HPA* entrances as transitions) with a persistent leg cache per (layer, clearance) in `MapGrid::hybrid_`; cluster
  refresh drops the cluster's and its neighbours' legs. `movement.pathfinding: "composite"` added, `"hybrid"` accepted
  as the deprecated name. `hpaRoute` stays for the grid's own HPA*. Behaviour changes listed in docs/nav.md.
- Golden `NAV_PATH_GOLD_HYBRID` re-recorded (0xece3d7ce5051b188 -> 0x068b95aaf7e0c9bc); grid / navmesh / sphere hashes
  unchanged. `navmesh` tests in aiverse_tests 875 checks 0 failed (incl. navmesh_rts_hybrid_paths and deterministic
  matches in hybrid mode).
- Evidence: `aiverse_nav_composite_tests` PASS; GPU "composite parity PASS (18 routes over grid A* / JPS / Theta* /
  navmesh regions, 6 through the link)" on lavapipe and llvmpipe. Metal / Android pending.
- engine/nav comments cleaned of genre words for the strict genre check (debt lowered).
- Next: move MapGrid's own A*, HPA* and flow fields into NAV (bit-identical), then 2d, 2e.

## Map grid pathfinding moved into NAV (steps 1-2)

- Step 1 (main b26f4a09): `engine/nav/CellGridSearch.h` (`cellAStar`, `CellSearchScratch`, `cellClusterMask`,
  `cellMaskDijkstra`); `MapGrid::astarCells`, `astarSphere` and the HPA* cluster costs call it.
- Step 2: `engine/nav/CellHpa.h` (`CellHpaGraph`, `cellHpaBorder`, `cellHpaCluster`, `cellHpaRefresh` with a per-cluster
  callback, `cellHpaRoute`): verbatim move of the flat HPA* from `engine/game/MapHpa.cpp`. `game::HpaGraph` is now an
  alias of `nav::CellHpaGraph`; `MapHpa.cpp` only binds the grid's step rules, telemetry and A* refinement. MapGrid
  structure otherwise unchanged (private helpers hpaBorder / hpaCluster / clusterCosts removed).
- Evidence (Linux x64 GCC, aiverse_tests): `nav_path_search_migration_golden` 5 checks 0 failed (hashes unchanged),
  `navmesh` 875/0, `hpa` 191/0, `flow` 54/0. Metal / Android not run.
- Step 3: `engine/nav/CellClusterHpa.h` (`CellClusterTopo` + `cellClusterTopoBorders`, `CellClusterHpaGraph`, border /
  cluster / refresh / route / digest; any rect clusters with a caller neighbourhood) replaces the planet HPA* in
  `MapHpaSphere.cpp` (face tiling and A* refinement stay there); `engine/nav/CellFlowField.h` (`CellFlowField`,
  `cellFlowLocal`, `cellFlowComputeD`, `cellFlowEnsureCluster`, `cellFlowBlock`, `cellFlowDescent` over a model)
  replaces the field algorithms in `FlowField.cpp` (seeds, cache, steering stay; `MapFlowModel` binds the grid,
  declared friend in MapGrid.h). `game::SphereHpaTopo`, `SphereHpaGraph`, `FlowField` are aliases of the NAV types.
- Evidence (aiverse_tests): golden 5/0, `navmesh` 875/0, `hpa` 191/0, `flow` 54/0, `sphere` 55/0, `planet` 538/0.
- Open: these caller-rule searches have no GPU twin yet (GpuGridNavigation.h covers NavGrid). Next: 2d, 2e.

## 2d: formations, flocking, multi-agent paths

- Moved bit-identically: `engine/nav/Formations.h` (formation offsets from `engine/game/MechGroups.cpp` shapeOffsets,
  march frame and slot from its group move order, `formationSlot3D` from bots `VolumeNav.h`); `engine/nav/Flocking.h`
  (`flockSteer` from bots `VolumeNav.h`, + `flockSteerAll`). MechGroups.cpp calls NAV; VolumeNav.h re-exports the
  names. The box width uses an exact integer ceil(sqrt(n)) instead of std::sqrt (checked equal for n < 2e6).
- New: `engine/nav/MultiAgentPaths.h` (`mapfSpaceTimeAStar`, `cooperativeAStar`, `conflictBasedSearch`,
  `mapfPairConflict`, `mapfFirstConflict`) on NavGrid + GridLinks (`GridLink::ticks` in transit).
- GPU twin `engine/nav/GpuNavGroups.h`: kernels Flock, Slots (sin table from fxSinTurns), Conflicts.
- Evidence (Linux x64 GCC): `aiverse_nav_groups_tests` PASS (541800 offsets equal the former code; 40 random scenes,
  CBS solved 40 / cooperative 39, CBS never costlier; links scene). `aiverse_nav_gpu_vulkan` (lavapipe) and
  `aiverse_nav_gpu_gles` (llvmpipe): "groups parity PASS (700 flock agents x 2 configs, 653 at max acceleration; 780
  formation slots incl. 3D; 1173 agent pairs, 76 conflicts, 35 link transit ticks; CBS 10 agents in 14 nodes)".
  `aiverse_tests` formation 6/0, mech 472/0, golden 5/0; `aiverse_library_policy_mechanics_tests` passed. Metal /
  Android not run.
- Candidates not moved yet: bots `VolumeNav.h` 26-neighbour volume A*, role formations in sports / squad libraries
  (role slots, a different concept).
- Next: 2e (request scheduler with priorities, per-frame budget, path cache).

## 2e: path request scheduler and cache

- New `engine/nav/PathScheduler.h`: `GridPathScheduler` (priorities with aging, `budgetPerTick` expansions over
  `maxActive` sliced `GridAStarQuery` searches, cancel / setPriority, `gridChanged` / `linkChanged` restart searches,
  same-pair requests served from the cache when one finishes, `takeBatch` / `finishBatch` batch backend) and
  `GridPathCache` (LRU; Exact / Cost / Off; Cost drops paths through closed cells or their diagonal corners and paths
  using a disabled link, clears on any opening).
- No existing engine scheduler or general path cache to move (CavePathQueryCache stays the caves' own).
- Evidence (Linux x64 GCC): `aiverse_nav_scheduler_tests` PASS; GPU "scheduler parity PASS (240 requests over 6 ticks in
  18 GPU batches, 36 cache hits, 111 link steps)" on lavapipe and llvmpipe; ctest `^nav_` (no Metal) 11/11. Metal /
  Android not run.
- Open: MapGrid does not use the scheduler yet (its paths are computed per order); caller-rule searches (Cell*.h) and
  the volume A* in bots VolumeNav.h have no GPU twin / are not moved.

## Volume navigation moved into NAV

- `engine/nav/VolumeNavigation.h`: VolumeGrid, buildVolumeGrid (any box type), volumeLineClear, findVolumePath, moved
  from bots `VolumeNav.h` bit-identically (golden `aiverse_nav_path_migration_tests` "volume" unchanged); new optional
  `GridLinks` over cell indices (link edges after the 26 steps, LinkHeuristic over octile-3D, smoothing keeps link
  ends); `VolumePath` gained raw `cells` / `viaLink`. Bots header re-exports the names; its buildVolumeGrid keeps the
  coordinate bound check.
- GPU twin `engine/nav/GpuVolumeNavigation.h` (Search, Line).
- Evidence: `aiverse_nav_volume_tests` PASS (232 routes with links equal Dijkstra, 108 link steps); GPU "volume parity
  PASS (160 26-neighbour searches, 16 partial, 13 link steps; 1683 line tests, 283 clear)" on lavapipe and llvmpipe;
  policy mechanics tests passed. Metal / Android not run.

## GPU twins of the caller-rule cell searches

- `engine/nav/GpuCellSearch.h`: the caller's step rules are baked on the CPU into a step table (per node its steps in
  the caller's order); kernel Search (one thread per query: keys (f, h, node), settle budget, closest-cell fallback,
  octile / table / no heuristic, seeds with start costs) twins cellAStar, cellMaskDijkstra / cellClusterCosts,
  cellHpaRoute / cellClusterHpaRoute, cellFlowLocal and the entrance distances D of hierarchical flow fields; kernel
  Descent twins cellFlowDescent. Bake helpers for each. No engine/game change.
- Evidence: `tests/render/nav_gpu_cells_fixture.h` "NAV GPU cell searches parity PASS (144 cell A* paths, 45
  closest-cell; 8006 intra-cluster costs; 42 flat routes, 39 seam routes; 13824 flow values, 345 entrance D, 5659
  descents)" on lavapipe and llvmpipe. Metal / Android not run.
- Next: the map grid on the request scheduler.

## Map grid on the path request queue

- `engine/nav/PathRequestQueue.h`: `PathRequestQueue<Key, Result>`, the GridPathScheduler order (priority with aging,
  submit tick, id) for searches that run whole: budget in caller work units per tick (the first search always runs),
  LRU cache valid for one world version, same-key repeats served in the same tick, uncacheable requests.
- `engine/game/MapGrid.h`: `MapPathKey`, `requestPath`, `servePathRequests` (budget = findPath calls per tick, version =
  grid stamp), `pathRequests()`; `invalidatePathing` drops the cache. findPath and its callers are unchanged (opt-in).
- Evidence: `aiverse_tests map_path_requests` 248/0 (every completion equals a direct findPath at that tick on a small
  and an HPA* map, cache hits, a block mid-stream, priority and aging order); regression hpa 191/0, flow 54/0, sphere
  55/0, golden 12/0, path 719/0. Metal / Android not run.
- Open: no GPU batch backend for the map grid queue (findPath mixes A*, HPA*, composite and string pulling;
  GpuCellSearch covers the searches inside it); gameplay movers still call findPath directly.

## Asynchronous path requests (budget per frame, cache, priorities)

- `engine/nav/CellGridSearch.h`: `CellAStarQuery` (resumable cellAStar, settle budget per step; cellAStar = begin + one
  unbounded step), `CellStepTable` / `bakeCellSteps` moved here from GpuCellSearch.h (CPU side).
- `engine/nav/PathRequestQueue.h`: `tickJobs` for resumable jobs (maxActive in flight, budget on the most urgent job
  first, restart on version change), `status(id)`, cancel / setPriority of running jobs; a copy re-queues jobs in flight.
- `engine/game/MapGrid.*`: findPath split into `beginPath` / `stepPath` (+ `finishPath`), findPath = begin + unbounded
  step; `servePathRequests` runs jobs (default 4096 settled cells per tick, 4 in flight), version = grid stamp + reload
  epoch; GPU batch helpers `pathStepTable` / `finishPathCells`. NAV GPU runners on Linux link aiverse_game and define
  AIVERSE_NAV_GPU_MAP_GRID for the map grid section (Metal runner does not run that section yet).
- Evidence: `aiverse_tests map_path_requests` 228/0 (async completions equal direct findPath at completion tick, searches
  spread over ticks, restart on block, cache, priority / aging order, cancel of a running search); regression hpa
  191/0, flow 54/0, sphere 55/0, golden 12/0, path 699/0, navmesh 875/0, mech 472/0; ctest ^nav_ (no Metal) 12/12;
  GPU "map grid requests: 77 A* stages on the GPU, 3 answered before A*" bit-identical on lavapipe and llvmpipe.
  Metal / Android not run.
