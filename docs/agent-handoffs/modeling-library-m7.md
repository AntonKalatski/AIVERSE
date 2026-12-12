# modeling-library — Stage M7 handoff (models from a description)

Owner: studio. Branch `claude/project-thread-c1zkqs`. Stage commit `15019f3770a9cdf161578f6672876eef2e5e2c46`. Target 4.1.0; landing held until
4.0.0 is tagged.

## What changed

- `libraries/modeling/Describe.cpp`: `describeModel(model)` — overall and per-node world bounds (bind pose),
  material, triangles; `floating` = parts not reachable from ground-touching parts through touching bounds
  (eps = max(1 mm, 0.5 % of model size)); warnings for floating, tiny (< 0.2 %) parts and bottom off y = 0.
- MCP `modeling_describe {name | document, parameters?}` (allowlisted in the Studio modeling panel).
- Skill reference `skills/visuals/aiverse-modeling/references/text-to-model.md`: sizes table, conventions
  (centred primitives, lathe/extrude/sweep, quaternions, parameters, overlap), check loop, finishing.
- `examples/modeling/scripts/*.lua`: chair, table, lamp, crate, barrel, bookshelf, rocket, mug, cart (built-in parts).
- Test `modeling_examples` (`tests/modeling/examples.cpp`): every script runs twice with identical output, builds and
  has no describe warnings; `AIVERSE_MODELING_DUMP_DIR` optionally dumps world triangles for review.
- `docs/evidence/modeling-library-m7-examples.png`: review contact sheet of the nine examples (two views each). It is
  drawn from those dumps by a throwaway flat-shaded numpy rasterizer, NOT by the engine renderer.

## Tests (real, Linux GCC Release, container)

Record `docs/evidence/modeling-library-m7-15019f37.json`: ctest `modeling|model_inspector|surface_proxy|
compute_twin_catalog` 14/14 PASS incl. new `modeling_examples` (9 scripts) and `modeling_authoring` (640 checks,
describe via MCP). Static: check_feature 0 errors, layers OK, twin catalog OK, contracts 0, skills catalog OK.
NOT RUN: engine-rendered previews of the examples (Studio host not built here), Mac/Windows/Android, full suite.

## Next

M8: collision shapes for physics (Box3D) from model documents, and pre-fractured pieces for FRACTURE.
