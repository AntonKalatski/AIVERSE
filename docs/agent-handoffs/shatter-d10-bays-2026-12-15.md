# SHATTER D10 — a lost column drops only its bay (2026-12-15)

Branch `claude/project-thread-d75g8s` (on top of the D9 squash in main 794123bdf and the merge of main 302bc856d).

User (2026-12-15, on the v3 video): "Где вороной? Почему снова здание все падает кубами? Почему из-за одной колонны
падает все здание?"

## Causes (static replay: `AIVERSE_SHATTER_ANALYZE=col6.f0 aiverse_shatter_building_demo --layout layout.json ...`)
1. A slab cell that lost a column stood on the far column as a cantilever: supports were topological, no moment.
2. The columns of the next storey "stood" on infill panels with the same bottom (`<=` heights), so a lost bay hung on
   the walls of the neighbouring bays and dragged them down.
3. All overloaded bonds of a tick were cut at once: the load a failing slab passed on reached the next columns first.
4. A shot column split into pieces; its top stub sat in the slab's breadth-first layer and was not a support.
5. Demo crush rule: falling debris hit neighbouring columns with area damage (radius up to 2.5 m).
6. Detached slab cells rested on the 0.3 m ledge of the next column and stayed in the air.

## Done
- `Load.h`: supports strictly from below; with heights levels are the longest support chains and every supported
  neighbour below supports (`supports()`); `bendingStress` (load centre vs hull of the support patches, 16 plan
  directions, M / (k h) per support bond). `Settings::bendingLoad` (+ JSON / MCP / skill).
- `Destruction.h` `loadStage`: up to 64 sever-and-solve rounds per tick, worst overloaded joints first (ratio >= half
  the worst), bending added to every support bond.
- `Debris.h` + twin: overhang contact slides the body off and tips it instead of resting.
- `FractureEcs.h`: `kMaxMembers` 16384, `kMaxBonds` 65536.
- GPU twin `GpuDestructionLoad.h`: `Bfs` longest chains, new `Parent` and `Bend` passes (64-bit emulated in 32-bit
  words), `AccumulateShared` with the new support rule.
- Demo: `shootColumns`, burst 8, 6 pieces, crush only the chunk under the body's centre (frame), debug replay.
  `tools/renderbench/shatter_street.py --shoot 3`.

## Evidence (Linux)
- `ctest -R "destruction|fracture"` 13/13 (before the modeling CLI rebuild for the MCP test; see the commit message
  for the final run).
- `aiverse_compute_gpu_vulkan` (lavapipe) and `aiverse_compute_gpu_gles` (llvmpipe, EGL_PLATFORM=surfaceless):
  "SHATTER GPU destruction twins parity PASS", incl. the new Bend pass (non-zero bending required).
- Demo, frame layout, `shootColumns [3]`: the bay over that column (column chain, infill both sides, two slab cells
  per storey) falls at tick 47 and breaks into ~2600 pieces, the rest stands; `[2,3,4]`: 424 of 618 regions stand;
  all seven front columns: 369 stand (front bays peel off, the back half stands on the interior columns).
- Stills (engine renderer, lavapipe) are in the project files, folder `shatter/v4`.

## Next
- Mac quick gate for the Metal twins (Bfs/Parent/Bend, debris overhang); Mac video after the user approves stills.
- WebGPU twin run (tests/webgpu) not run here.
