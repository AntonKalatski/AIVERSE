# Modeling library M9 follow-ups (4.1.0)

- Code commits 56dc8fa0, 55920fbd, 6bfdf326 on `claude/project-thread-c1zkqs` (branch tree repaired by 4d0d3574 after a
  wrong `-s ours` main merge; tree = real merge with main 342da6ba).
- Lua `curve(spec, dims?, closedDefault?)` in `libraries/modeling/Script.cpp`: samples a curve in scripts (points +
  length), so nodes can be placed along it. Test in `tests/modeling/script.cpp`.
- `libraries/modeling/Curves.cpp`: smooth curve surfaces share indexed vertices (seam row/column separate for UVs),
  which keeps detailed models under the geometry budget; lathe `catmullRom` profiles default to `axisEnds` (dome tips
  meet the axis); degenerate triangles are dropped by an exact coincident-corner test before the area test (FMA on
  arm64 made `cross(b - a, c - a)` of a pole triangle ~1e-10; this part also landed alone as main 342da6ba).
- `apps/modelview/HeadlessModelCapture.cpp`: review overrides `AIVERSE_CAPTURE_SIZE`, `AIVERSE_CAPTURE_YAW`,
  `AIVERSE_CAPTURE_PITCH` (headless capture stays CPU Lambert).
- Showcase `examples/modeling/showcase/airship.lua` (222 nodes, curves + volumeCsg gondola + decimate).
- Tests: 20/20 modeling ctests on Linux x86 (`docs/evidence/modeling-library-m9-followups-4d0d3574.json`); the FMA
  failure was reproduced on x86 with `-mfma -ffp-contract=fast` (FAIL after 83 checks) and passes 94/94 with the fix.
- Not run: arm64 runner itself, Metal/Windows/Android (no GPU code changed).
- Next: M10 edge bevel/fillet, symmetry, snapping; surface placement, node patterns along a curve / radial, curve
  offset, Lua rotation helpers.
