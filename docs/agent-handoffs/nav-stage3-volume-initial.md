# nav-stage3-volume — initial handoff

Owner: ecs (NAV library, engine/nav). engine/spatial is owned by the SPATIUM thread and is read-only here.
Branch: claude/project-thread-c2bfou
Architecture/API: engine/nav/SparseNavVolume.h is the shared walkability source for all sparse 3D searches:
8x8x8 bricks (the spatial::SparseBrickVolume brick), each Free / Solid / Mixed with a 512-bit solid mask,
absent bricks read as the background, sorted keys, one flat GPU buffer (gpuWords). Builders: from a
SparseBrickVolume (only stored bricks are visited) and from a dense VolumeGrid (for dense/sparse cross checks).
Plan (stages run in parallel on the foundation):
- 3a SVO adapter + hierarchical volume search (brick clusters, face entrances, abstract graph, incremental brick
  update), GPU twin.
- 3b 3D flow fields for groups over the sparse volume (per-brick integration and direction storage), GPU twin.
- 3c volume Theta* / lazy Theta* with sparse line of sight (empty bricks skipped), GPU twin.
- 3d integration: docs/nav.md, skill aiverse-nav, MCP, Studio, captures.
Changed paths: engine/nav/SparseNavVolume.h, docs/devlog/systems.json (roadmap: nav-sparse-volume in progress,
nav-planet planned), docs/features/nav-stage3-volume.json.
Tests: NOT RUN in a registered test yet (local smoke: brick and grid builders match solid() voxel by voxel).
Risks: SVO occupancy semantics (occupied = solid) must be chosen by the caller; planet part waits for CubeSphere
(SPATIUM stage 48) in main.
Next: stages 3a-3c in parallel.
