# Modeling library M9: curves, sweep, loft, lathe (4.1.0)

- Code commit 5b699abc on `claude/project-thread-c1zkqs`.
- New `libraries/modeling/Curves.cpp`: `sampleCurve` (polyline + `round`, centripetal `catmullRom`, `bezier`,
  `circle`/arc, `rect` with radius, `resample`), `curveJson`, `sweepGeometry` (transport or `up` frames, central
  tangents, closed-path holonomy spread, `twist`, `scale`, open-profile ribbons, caps), `loftGeometry` (sections
  `at`/`rotate`/`scale`, arclength resample aligned near +X, Catmull-Rom between sections, orientation from section
  normal), `latheGeometry` (`angle` with capped cuts, closed profiles reoriented CCW, shared seam). Grid builder with
  arclength UVs and optional smooth normals. `extrude`/`sweep`/`lathe` kinds route here; `loft` new; catalog lists
  `loft` and `curve` types. Geometry.cpp's old profile/triangulate removed.
- MCP `modeling_curve` (apps/editor/core/ModelingOps.cpp, Studio allowlist). Examples vase/bottle/hook.lua.
- GPU twin: exempt (catalog `modeling.curves`, comment in Curves.cpp, reason in docs/modeling.md "Curves").
- Behaviour change: sweep tangents are central differences (old: forward), lathe seam shares the first ring.
- Tests: `tests/modeling/curves.cpp` (94 checks), MCP check in `tests/modeling/modeling.cpp`. Evidence
  `docs/evidence/modeling-library-m9-5b699abc.json` (15/15).
- Not run: Metal/Windows/Android (no GPU code in M9), Studio host build. No mouse curve editing in Studio yet.
- Next: M10 bevel/fillet on edges, symmetry, snapping.
