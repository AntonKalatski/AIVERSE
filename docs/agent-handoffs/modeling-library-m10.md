# Modeling library M10: edges, symmetry, snapping and placement (4.1.0)

- Code commit ae3e82b4 on `claude/project-thread-c1zkqs`, merged with main (generators) in 3ee1776b.
- New `libraries/modeling/Edges.cpp`:
  - `bevelEdges` / `fillet` modifiers: weld, sharp edges by dihedral angle (+ convex/concave/region filters), per
    vertex "wedges" of faces between sharp edges pull back by `amount` (two offset lines meet), one strip per edge
    following a rational quadratic Bezier (circle arc for equal offsets), corner patches for vertices with 2+ wedges
    (loop of the profiles at the vertex, run backwards against the strip winding). Amount clamped to 45% of the
    narrowest adjacent triangle height. Degenerate checks use exact coincident corners first (FMA-safe).
  - `symmetrize` (cut, keep a side, mirror, seam snap and in-plane seam normals), `reflect` (in place, winding flip).
  - `snapPoint` (vertex / edge / face closest points, grid), `placeOnSurface` (ray or nearest point, align +Y to the
    normal, forward, spin, offset), `mirrorNode` (reflected translation/rotation + reflect modifier), `basisRotation`.
- `Viewport.cpp`: `gizmoEdit` overload with `snap {move, angle, scale}`. `Parts.cpp`: pattern kind `curve` (equal
  arclength, tangent alignment). `Curves.cpp`: curve `offset` (mitred, 2D x/y or 3D x/z). `Script.cpp`: Lua `mirror`,
  `place` (GeometryCache in the script state) and a rotation prelude (`euler`, `axisAngle`, `qmul`, `lookAt`, `qrotate`).
- MCP `modeling_snap`, `modeling_place`, `modeling_mirror`; `modeling_gizmo` takes `snap`. Studio web workbench
  section "Snap and edges" (move/turn steps, Chamfer edges, Round edges, Symmetrize X, Mirrored copy).
- Catalog row `modeling.edges` Exempt (reason in docs/modeling.md "Edges, symmetry and snapping").
- Example `examples/modeling/scripts/desk.lua`; devlog `2026-12-13-modeling-edges` (frames from `aiverse_cpu_capture`);
  roadmap `modeling-edges` done.
- Tests: `tests/modeling/edges.cpp` (76 checks: closed + outward after chamfer/fillet incl. L-shaped concave edges,
  arc error < 1e-3, symmetrize/reflect/mirror, curve offset, curve pattern, snap kinds, gizmo snap, placement, Lua),
  MCP checks in `tests/modeling/modeling.cpp`. 22/22 modeling ctests on Linux x86; edges test also passes with
  Edges/Curves/Parts compiled `-mfma -ffp-contract=fast`. Evidence `docs/evidence/modeling-library-m10-3ee1776b.json`.
- Known limits: a selected edge whose ends meet only unselected edges tapers to zero (no slide along unselected
  edges); mirrored copies do not copy children; Studio host not built here (web panel type-checked only).
- Not run: Metal/Windows/Android/arm64 runners (no GPU code).
- Next: M11 joints/axes for animation and physics.
