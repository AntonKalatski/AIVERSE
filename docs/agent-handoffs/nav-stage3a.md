# Handoff — NAV stage 3a (hierarchical search over SparseNavVolume, SVO adapter, GPU twin)

Owner: ecs (NAV library, `engine/nav`). Branch `nav-3a` (worktree of the stage 3 foundation `f076c328`).
Feature manifest: `docs/features/nav-stage3-volume.json` (updated by the integrator, not here).
Code commit: `4153162b` (tested exactly at this SHA; this handoff is the following commit).

## What landed

| path | content |
|---|---|
| `engine/nav/SparseVolumeHierarchy.h` | HPA* over `SparseNavVolume`: `SparseVolumeHierarchy` (`build`, `update`, `findPath`, `cluster`, `cached`, `computeCluster`, `digest`), `SparseCluster`, `SparseHierarchyPath`, `sparseNavChangedBricks` |
| `engine/nav/SparseNavVolume.h` | `sparseNavFromOctree` (SPATIUM `SparseVoxelOctree` adapter); header lists the three builders |
| `engine/nav/GpuSparseVolumeHierarchy.h` | GPU twin `GpuSparseVolumeHierarchy` (kernels `Costs`, `Query`), `gpuSparseHierarchyData`, `gpuSparseHierarchyDist`, stride / params helpers |
| `tests/libraries/nav_sparse_hierarchy.cpp` | CPU test, CMake `aiverse_nav_sparse_hierarchy_tests`, ctest `nav_sparse_hierarchy`, label `NAV` |
| `tests/render/nav_gpu_sparse_hierarchy_fixture.h` | GPU fixture `runSparseHierarchy(d)`; one include + one call added to `tests/render/nav_gpu_fixture.h` (the Vulkan, GLES and Metal runners all include that file) |
| `CMakeLists.txt` | the CPU test entry, next to `aiverse_nav_volume_tests` |

## API

```cpp
// SPATIUM octree -> sparse walkability (bounds [0, side)^3; unoccupied voxels = backgroundSolid)
std::optional<SparseNavVolume> sparseNavFromOctree(const spatial::SparseVoxelOctree&, SolidOf solidOf(uint32_t value),
                                                   bool backgroundSolid, Vec3 origin = {}, Fixed cell = 1);
std::vector<NavVoxel> sparseNavChangedBricks(const SparseNavVolume& a, const SparseNavVolume& b);

class SparseVolumeHierarchy {
    bool build(const SparseNavVolume&, std::vector<NavVoxel> anchors = {});        // false: duplicate / outside anchor
    void update(const SparseNavVolume& next, std::span<const NavVoxel> changedBricks); // == build(next) (tested)
    std::optional<SparseHierarchyPath> findPath(NavVoxel s, NavVoxel g, const GridLinks* links = nullptr,
                                                uint32_t maxExpanded = 1 << 20, uint32_t inflateShift = 6) const;
    SparseCluster cluster(NavVoxel brick) const;   // cached copy or closed-form evaluation
    const std::vector<SparseCluster>& clusters() const; uint64_t digest() const;
};
struct SparseHierarchyPath { bool found; uint32_t cost, expanded, touched;
                             std::vector<NavVoxel> abstract, voxels; std::vector<uint32_t> viaLink; };
```
`findPath` returns nullopt when an end is solid / outside or `links->nodes() != anchors().size()`.

## Design and id schemes

- **Clusters = 8x8x8 bricks** (not 2x2x2 groups): the brick is what the volume stores and changes, so an update
  recomputes exactly the bricks within one brick of a change; a Mixed brick's Dijkstra is over 512 voxels (a group
  would be 4096 per entrance with many more entrances); per-cluster GPU scratch stays at 512 words. Open space is not
  paid per brick anyway (closed forms, below).
- **Brick kinds** (bounds included): Empty, FreeBox (every in-bounds voxel free: a convex box), Mixed.
- **Entrances** (abstract nodes are voxels): FreeBox pairs (face) or all-FreeBox 2x2 / 2x2x2 blocks (edge / corner)
  get one closed-form crossing at the centre of the shared range, so the abstract metric over free space is the octile
  metric itself. Otherwise every legal crossing step is grouped per direction into components of 6-adjacent boundary
  voxels, one crossing per component at its most central voxel; face diagonals covered by a straight crossing (same
  6-connected label on the other side) are dropped; each chosen step adds its legal reverse. Completeness argument in
  the header (reachability equals a dense Dijkstra in every test).
- **Cluster data** is a pure function of the 27 bricks around the cluster. Cached: stored bricks, their 26 neighbours,
  anchor bricks (`<= 27 x stored + anchors`). Every other brick is an absent FreeBox with absent neighbours and is
  evaluated on demand in closed form (CPU and GPU), so build cost follows stored data, not bounds.
- **Abstract node ids**: insertion order in the query's node table (same on GPU); heap keys (f, h, id) are unique, so
  pop order is identical on every heap implementation. f = g + h + (h >> inflateShift).
- **Links**: `GridLinks` node ids are **anchor ids**: `build(volume, anchors)`, anchor i = GridLinks node i (unique,
  in bounds). Free anchors are nodes of their brick; link edges leave an anchor node for the target anchor voxel when
  enabled and that voxel is free. Heuristic: `LinkHeuristic` (target mode) over the octile metric with ids
  [anchors..., goal = A, probe = A + 1].
- **Refinement**: FreeBox segment = walk every differing axis at once; Mixed segment = A* inside the brick
  (keys (f, h, local), relax dz, dy, dx); cross steps and link steps are single entries; refined cost == abstract cost.
- **Guarantees**: valid paths (free voxels, VolumeNavigation's step / corner rule, enabled links); cost = abstract
  optimum with `inflateShift = 0`, <= (1 + 2^-k) x abstract optimum with k > 0 (default 6). Not optimal against the
  voxel optimum (HPA*): measured cost / dense optimum mean 1.112, worst 2.42 (short paths, central entrances).

## GPU twin

- `Costs`: one thread per cached cluster, chunked (`info.w` first cluster). Octile in FreeBox, Dijkstra per node in
  Mixed. Output layout = `gpuSparseHierarchyDist`.
- `Query`: one thread per query: start / goal rows, abstract A* with node table + open-addressing hash, closed-form
  clusters of absent bricks, links + LinkHeuristic, refinement; results (found, expanded, length, status), (cost,
  abstract length, touched); path uvec4 (x, y, z, link + 1).
- Entrance selection stays on the CPU (packed once into the data buffer), like the step tables of `GpuCellSearch.h`.
- lavapipe finding: llvmpipe crashed (null binding dereference in JIT code, Vulkan only) when lanes branched around
  buffer accesses that other lanes executed and a block ran with no active lane. Fixed in the kernels: every buffer is
  touched before the first branch, and `Costs` keeps one code path for both kinds. Noted in the header.

## Evidence (Linux x64, GCC, this container, tree at `4153162b`)

- CPU: `g++ -std=c++20 -O2 -I. tests/libraries/nav_sparse_hierarchy.cpp engine/core/Fixed.cpp engine/core/FixedMath.cpp -o $TMP/nav3a && $TMP/nav3a`
  ```
  octree 1024^3, 300 voxels -> 300 bricks in 0.129 ms
  4096^3 open air, 96 stored bricks: 1767 cached clusters, build 1012.3 ms
  query around the slab (~60 voxels): cost 976 (octile bound 780, ratio 1.2513), 842 abstract expansions, 22 abstract nodes, 73 voxels, 3.07 ms
  query through the slab region (~250 voxels): cost 3099 (octile bound 3095), 65 expansions, 251 voxels, 0.42 ms
  query open space (~1000 voxels): cost 14001 (octile bound 14000), 251 expansions, 1001 voxels, 2.75 ms
  query corner to corner (~4090 voxels): cost 69328 (octile bound 69319), 1030 expansions, 4087 voxels, 10.93 ms
    plain A* (inflateShift 0): cost 69328, 24867 expansions, 148.37 ms
  query open air past the obstacles (~500 voxels): cost 7010 (octile bound 7000), 439 expansions, 502 voxels, 2.78 ms
    plain A* (inflateShift 0): cost 7010, 190501 expansions, 945.93 ms
  4096^3 rock, 89 tunnel bricks: build 3.5 ms, query cost 7130, 177 expansions, 702 voxels, 0.35 ms
  dense scenes: 432 routes, 48 unreachable, 72 link steps; weighted (default) / exact abstract cost mean 1.00010
  nav sparse hierarchy PASS (432 routes valid, refined cost = abstract optimum, reachability = dense Dijkstra; 48 unreachable; 72 link steps; cost / optimum mean 1.1124 worst 2.4211)
  ```
  Covered: grid / octree adapters voxel by voxel (open air and rock backgrounds, levels 2, 3, 5, 7, a 1024^3 sparse octree),
  8 dense scenes with unaligned bounds vs brute-force Dijkstra (with and without links, a solid anchor, disabled
  links), refined cost == independent Dijkstra over the cluster data, weighted bound, wall crossed only by a one-way
  link, invalid anchors, 24 incremental edits == full rebuild (digest, cluster data and query paths), big volumes.
- Unchanged neighbour: `tests/libraries/nav_volume.cpp` PASS (232 routes with links equal Dijkstra).
- GPU (NAV GPU runner built against this worktree, whole fixture suite):
  - Vulkan / lavapipe: exit 0, every fixture PASS, incl.
    `NAV GPU sparse hierarchy parity PASS (404 cluster tables, 459776 cost words; 125 queries, 111 found, 10 budget-limited, 2786 path voxels, 19 link steps, 174 closed-form abstract nodes)`
  - GLES / llvmpipe: exit 0, every fixture PASS, same sparse hierarchy line.
- Genre check `python3 tools/genre/check_engine_genre_free.py`: unchanged baseline (1 pre-existing file with debt).

### Not run
- Metal (`aiverse_nav_gpu_metal` includes the same `nav_gpu_fixture.h`), Mac quick gate, Android, MSVC: Mac / Windows
  threads. ctest through CMake was not run (no full build in this stage; the test compiles standalone as above).

## Limits

- Entrance selection runs on the CPU only (the GPU twin covers costs and queries).
- Unreachable goals in a free background explore open space until `maxExpanded` (no closure of infinite free space).
- Build cost is dominated by Mixed bricks with many entrances (random 1/3-solid bricks: ~10 ms per brick incl. its 26
  neighbours); real geometry has far fewer components per face.
- Costs are uint32: spans must keep 17 x span below 2^32.
- GPU query scratch is sized by the caller (`touched` from a CPU run, or a budget); overflow sets status bits.
- SPATIUM API: nothing missing for the adapter (public `levels()`, `side()`, `nodes()`, `values()`, `childRank`).

## Next

- 3d integration (docs/nav.md row "sparse volume hierarchy", skill, MCP, Studio), Metal run on the Mac thread.
- Possible: GPU entrance selection; JPS-like jumps across runs of closed-form clusters; caching closed-form clusters
  per query on the GPU.
