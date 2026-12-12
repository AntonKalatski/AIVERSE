# modeling-library — Stage M3 handoff (parts, instances, geometry graph, selection edits)

Owner: studio. Branch `claude/project-thread-c1zkqs`. Stage commit `79b0d560f79d781df15abd1c79dbffbfd303f2c6`. Target 4.1.0; landing held until 4.0.0
is tagged.

## What changed

- `libraries/modeling/Parts.cpp` (new): built-in parts `panel`, `pipe`, `bolt`, `wheel`, `column`, `stairs`
  (`builtinParts()`), document parts (`parts` collection, shadow built-ins), `expandParts()` run by `build` before
  parameter resolution: instance overrides (numbers or document parameter references, scale/offset composed), material,
  linear/radial patterns, nested instances (8 levels, 512 nodes, self-instancing rejected), part-local references
  renamed. `parts` is removed from the evaluated document.
- `Document.cpp`: geometry `ref`, boolean `operands` (2–32, folded), catalog lists parts / selection / instance /
  pattern keys and the `ref` kind; `edit` accepts the `parts` collection.
- `MeshOps.cpp`: `extrude` modifier with `select` (normal cone, centroid box): per connected region move along mean
  normal or `direction`, scale about centroid, walls on the border; inset (distance 0, scale < 1), pocket (negative),
  taper. Topology construction, covered by the file's `GPU-TWIN: exempt` note.
- Document format stays version 1: the additions are optional keys (older builds reject unknown kinds explicitly).
  This replaces the proposal's separate "document v2" (no migration needed).
- Docs: `docs/modeling.md` "Parts and instances", modifier table; skill `aiverse-modeling`.

## Tests (real, Linux GCC Release, container, CPU)

Record `docs/evidence/modeling-library-m3-79b0d560.json`: ctest `modeling|model_inspector|surface_proxy|
compute_twin_catalog` 10/10 PASS, including new `modeling_parts` (56 checks: every built-in part builds; document
parameter scales an instance; overrides; instance material; linear and radial pattern positions; nested document part
with its own boolean; errors for unknown part / parameter, self-instancing, pattern > 256, > 512 nodes, instance +
geometry, forward ref; ref with modifiers; three-operand union volume; extrude top (volume 1.5, closed), inset +
pocket (0.95, closed), taper frustum; empty / no-op extrude rejected; catalog; parts through `edit`).
GPU code unchanged since M2 (GPU fixtures last run at 4c0bc0f2). NOT RUN: Mac/Windows/Android, full suite.

## Next

M4: UVs and materials (seam-aware unwrap via xatlas, per-part material slots, triplanar defaults), LOD chain for
modeling output.
