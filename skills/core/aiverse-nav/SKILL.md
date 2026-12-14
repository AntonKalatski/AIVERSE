---
name: aiverse-nav
description: Use the AIVERSE NAV library (engine/nav) for path search, grid/graph/navmesh pathfinding, off-mesh links (jumps, ladders, doors, teleports) in every search, navmesh generation from triangles with tiled rebuild for dynamic obstacles, path corridor following with steering and smoothing, shortest paths among circular obstacles (circles algorithm, tangent graph), a composite planner with a different algorithm per map region, formations, flocking, multi-agent paths (cooperative A*, CBS), a path request scheduler with priorities, budget and cache, flow fields, JPS, Theta*, LPA*/D* Lite and ORCA avoidance, with GPU twins.
---
# NAV — pathfinding and navigation

NAV is the engine's one pathfinding and navigation library: `engine/nav`, namespace `aiverse::nav`. It builds on
SPATIUM (`engine/spatial`, spatial structures and queries only) and is deterministic integer / Q47.16 fixed-point code.
Read `docs/nav.md` (algorithms, navigation mesh, the game map grid and caves); the `aiverse-pathfinding` skill covers
game rules (`movement.pathfinding`).

## Rules
- Never write a private priority-queue search loop, flow field, funnel or avoidance solver. Keep your cost model,
  heuristic and labels and call NAV. If an operation is missing, add it here with a GPU twin.
- Every algorithm has a CPU reference and a GPU twin (Vulkan, GLES and Metal from one shader body via
  `engine/spatial/GpuComputeKernel.h`), checked bit for bit in `aiverse_nav_gpu_vulkan` / `aiverse_nav_gpu_gles` /
  `aiverse_nav_gpu_metal`.
- Moving code into NAV keeps results bit-identical: prove it with a legacy comparison or golden hash.
- Pop order is part of the contract: `SearchFrontier` keeps std::priority_queue order; GPU heaps use a strict total
  order (key, then cell) so the order does not depend on the heap implementation.
- Do not draw two RNG values inside one call's arguments in tests or goldens (argument order differs between
  GCC and Clang).

## API
- Search core: `BestFirstSearch.h` (`SearchFrontier`, `runBestFirstSearch`, `runBestFirstSearchWhile` with
  Skip/Expand/Stop visits, `integerDijkstra`). Used by MapGrid A*/HPA* (flat and planet), flow fields, AI terrain
  routes, road graphs, map generator repairs, Lua `game.grid_path`, `core/Graphs.h`, traffic, tactics, volume and voxel
  navigation.
- Graphs: `GraphSearch.h`, `GraphHierarchy.h`, `GraphRegionCache.h`; GPU `GpuGraphSearch.h` (distance + next, equal
  to `buildGraphFlow`).
- Navigation mesh: `NavMesh.h` (`nav::Mesh`, funnel via `funnelCorners(gates, corners)`); GPU `GpuNavFunnel.h`.
- Grids: `GridPathfinding.h` (`NavGrid`, `gridAStar`, `gridIntegrationField`, `gridFlowDirections`, `GridHpa`);
  GPU `GpuGridNavigation.h` (fields, flow directions, HPA* intra-cluster tables).
- Any-angle and fast grid search: `GridLineOfSight.h` (`gridLineWalk`, `stringPullIndices`, used by MapGrid string
  pulling), `GridAnyAngle.h` (`gridLineOfSight`, `gridThetaStar`, `gridStringPull`), `GridJumpPoint.h`
  (`gridJumpPointSearch`, uniform costs, same cost as A*), `BidirectionalSearch.h` (`bidirectionalAStar`,
  `gridBidirectionalAStar`).
- Replanning: `IncrementalPath.h` (`GridLpaStar`, `GridDStarLite`; repair after edge changes, same cost as A*).
- Local avoidance: `Orca.h` (fixed-point ORCA lines and linear programs 1-3, used by `engine/game/Avoidance.cpp`);
  GPU `GpuOrca.h`.
- Off-mesh links (`GridLinks.h`): `GridLinks` (directed edges, on/off), `LinkHeuristic` (admissible bound with
  teleports), `withLinks(graph, links)` for graph searches. Every grid search takes `const GridLinks*` (A*,
  `GridAStarQuery`, flow fields + `gridFlowDirectionsLinked`, `GridHpa::build`, Theta*, JPS, bidirectional A*,
  LPA*/D* Lite + `setLinkEnabled`); paths report `viaLink`. Mesh: `Mesh::setLinks`, `Mesh::findRoute` (walk and link
  legs), `Query::areaMask`. Point-to-point planner and tick traversal: `OffMeshLinks.h` (moved from nav-links).
- Generation (`NavMeshGeneration.h`): `GenConfig` (cell, voxel, agent height/climb/radius, slope, tile),
  `NavMeshBuilder::build(config, triangles, areaBoxes)`, obstacles (`addObstacle`/`moveObstacle`/`removeObstacle`),
  `setTriangles`, `update()` (tiled rebuild), `mesh()`, `contours()`, `digest()`. GPU twin `GpuNavGeneration.h`.
- Following (`PathCorridor.h`): `PathCorridor::plan/corners/movePosition/optimizeVisibility/linkReady/completeLink`,
  `MeshLinkTravel`, `smoothPath`; steering `Steering.h` (`steerDesired`, `steerSeparation`, `steerIntegrate`,
  `steerAgents`). GPU twin `GpuNavCorridor.h`.
- Circles (`CircleNavigation.h`): `CircleNavigation::build(circles, {agentRadius}, links)`, `findPath(start, goal)` ->
  straight / arc (`circle`, `ccw`) / link steps, `setLinkEnabled`, `route(tables)`. GPU twin `GpuCircleNavigation.h`
  (tables bit-identical; search on read-back tables or `GpuGraphSearch` over `withLinks`).
- Composite planner (`CompositePlanner.h`, `CompositeRegions.h`): regions with their own algorithm (grid A* / JPS /
  Theta*, navmesh, circles, any callback), `compositeGridTransitions`, links, `markDirty(region)`, `findPath`; GPU via
  `prepare()` + `GpuGraphSearch`.
- Groups: `Formations.h` (`formationOffsets` line / box / wedge / loose, `formationMarchFrame`, `formationSlot`,
  `formationSlot3D`; moved from the map grid's group orders and the bots library), `Flocking.h` (`flockSteer`,
  `flockSteerAll`; moved from the bots library), `MultiAgentPaths.h` (`cooperativeAStar`, `conflictBasedSearch`,
  `mapfSpaceTimeAStar`, `mapfFirstConflict` on `NavGrid` with `GridLinks`, links take `GridLink::ticks`). GPU twin
  `GpuNavGroups.h` (flock, slots, pair conflicts).
- Volume (free 3D space): `VolumeNavigation.h` (`VolumeGrid`, `buildVolumeGrid`, `volumeLineClear`,
  `findVolumePath(grid, start, goal, maxExpanded, smooth, links)`; moved from the bots library, links over cell
  indices). GPU twin `GpuVolumeNavigation.h`.
- Sparse 3D source: `SparseNavVolume.h` (8x8x8 bricks free / solid / mixed, background for absent bricks;
  `sparseNavFromBricks`, `sparseNavFromOctree`, `sparseNavFromGrid`, `sparseNavChangedBricks`, `gpuWords`).
- Sparse volume hierarchy: `SparseVolumeHierarchy.h` (bricks as clusters, closed-form free bricks, `build`,
  `update(next, changedBricks)` == rebuild, `findPath(s, g, links, maxExpanded, inflateShift)`; link ids = anchor
  ids). GPU twin `GpuSparseVolumeHierarchy.h` (Costs per cluster, Query per query).
- Sparse 3D flow fields: `SparseVolumeFlowField.h` (`build(vol, goals, SparseFlowRegion, SparseFlowLinks)`,
  `sample(p)` direction for an agent, `update` == rebuild). GPU twin `GpuSparseVolumeFlowField.h` (relaxation
  sweeps + directions; bounded region, about 8191 bricks).
- Sparse volume any-angle (large sparse 3D space on `SparseNavVolume.h`): `SparseVolumeAnyAngle.h`
  (`sparseLineWalk` / `sparseLineOfSight`: exact integer DDA with the 26-neighbour no-corner-cutting rule, skips
  free bricks in closed form; `sparseThetaStar`, `sparseLazyThetaStar`, `sparseAnyAngleSearch` with budget and
  partial path; links via `makeSparseVolumeLinks` (GridLinks over endpoint voxels, never shortcut);
  `sparseStringPull`). GPU twin `GpuSparseVolumeAnyAngle.h` (line walks and searches, one thread each).
- Planets (sphere cell topologies, no map grid): `SphereNavigation.h` over `spatial::CubeSphereTopology` or
  `spatial::GeodesicSphere` (`setCellCosts` 0 blocked / 1..255, `setLinks` over cell ids, `findPath` A* with an
  admissible chord heuristic, `buildHpa` + `findPathHpa` (face tiles / coarse geodesic patches / caller clusters),
  `flowField` + `flowStep` / `flowFollow`, `lineWalk` great-circle line of sight, `smoothPath`, `sampleRoute`). GPU
  twin `GpuSphereNavigation.h`: searches are `GpuCellSearch` over the baked tables, `GpuSphereLines` line walks
  (one kernel per topology, `encodeCube` / `encodeGeodesic`, SPATIUM's shader cellFromDir inline).
- Planet LOD and routes: `SphereNavigationLod.h` (`findPathLod` coarse route + fine corridor A*, fallback keeps
  reachability; `flowFieldInCorridor`), incremental HPA* refresh after `setCellCost` / `setLinkEnabled`;
  `SphereRoute.h` (`smoothRouteTurns` fillets, `sampleSmoothRoute`, `followSphereRoute`). GPU twins
  `GpuSphereNavigationLod.h`, `GpuSphereRoute.h`.
- Scheduling: `PathScheduler.h` (`GridPathScheduler` submit / cancel / setPriority / tick, budget per tick, aging,
  `GridPathCache` Exact / Cost / Off, `gridChanged`, `linkChanged`, `takeBatch` / `finishBatch` for the GPU AStar
  batch backend). Asynchronous requests of any caller: `PathRequestQueue.h` (`tick` for whole searches,
  `tickJobs` for resumable ones, `status` / `cancel` / `setPriority`, versioned cache); resumable cell A*
  `CellAStarQuery`. The map grid's `requestPath` / `servePathRequests` split `findPath` (`beginPath` / `stepPath`)
  over ticks; GPU batch via `pathStepTable` + `GpuCellSearch` + `finishPathCells`.
- Game unit paths on the scheduler: rules `movement.pathRequests: "async"` (`pathBudget` searches per tick, `pathAging`).
- ORCA on the GPU in the web game: rules `movement.avoidanceTiming: "pipelined"` (velocities one tick later, solved between ticks by the async GPU twin; CPU when it is late; docs/webgpu.md W6d).
  Waiting requests live on the unit (`Mobile::pathWait`), `GameCore::servePathWaits` runs them through a fresh
  `PathRequestQueue` each tick, so saves / replays stay exact; default `"sync"` is unchanged. Test `async_unit_paths`.
- Map grid searches with caller step rules: `CellGridSearch.h`, `CellHpa.h`, `CellClusterHpa.h`, `CellFlowField.h`
  (moved from `engine/game`). GPU twin `GpuCellSearch.h`: bake the rules once (`bakeCellSteps`, `bakeCellMask`,
  `bakeClusterSteps`, `bakeFlowSteps`, `bakeFlowEntrances`, `bakeFlowDescent`, `bakeCellHpaRoute`,
  `bakeClusterHpaRoute`, in `CellRouteGraph.h`), then one `Search` thread per query.
- Sliced A*: `GridAStarQuery::step(budget)` (same pops and path as `gridAStar`).
- GPU path queries: `GpuGridPathQueries.h` (Theta*, JPS, bidirectional A*, string pulls and LPA*/D* Lite planners,
  one thread per query, bit-identical expansions).

## Verify
- `aiverse_nav_corridor_tests` (corridor following, links, raycasts, smoothing, steering).
- `aiverse_nav_circles_tests` (circles: analytic cases, A* = Dijkstra, feasibility, links).
- `aiverse_nav_composite_tests` (composite planner: four algorithms, circles, links, dirty regions).
- `aiverse_nav_generation_tests` (navmesh generation, tiled rebuild == fresh build).
- `aiverse_nav_links_tests` (links in every search vs brute-force Dijkstra; moved nav-links planner vs legacy copy).
- `aiverse_nav_search_tests` (CPU algorithms vs legacy and A*), `aiverse_nav_path_migration_tests` (header searches
  equal the pre-migration code), `aiverse_tests nav_path_search_migration_golden` (game searches, golden hashes).
- GPU: `aiverse_nav_gpu_vulkan`, `aiverse_nav_gpu_gles` (`EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1` on
  software Mesa), `aiverse_nav_gpu_metal` on Mac.
- `python3 tools/layers/check_layers.py`: engine never includes libraries.
