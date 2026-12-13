# modeling-library — Stage M8 handoff (Box3D collisions, pre-fractured pieces)

Owner: studio. Branch `claude/project-thread-c1zkqs`. Stage commit `9256508757d471d9d4648485e7e6609635cfadd7`. Target 4.1.0; landing held until
4.0.0 is tagged. With M8 all planned stages M0–M8 are implemented on the branch.

## What changed

- `libraries/modeling/Collision.cpp`: `collisionShapes(model, {mode})` — per node the smallest of box (node frame,
  scale removed, mirrored frames fixed), sphere (centre of the box), capsule (longest axis, minimal half height);
  `whole` in world axes; `mode:"mesh"` welded world mesh (≤ 65536 vertices / 131072 triangles). `physicsBodies`
  writes physics scene bodies (axis/angle rotation): static = per part or one mesh body, dynamic/kinematic = `whole`.
- `libraries/modeling/Fracture.cpp`: `fractureDocument(doc, node, 2..32, seed)` — Pcg32 sites in the node's local
  bounds, cells = padded box clipped by bisector planes (double precision), each cell a construction mesh node, each
  piece `boolean intersect [node, cell]` parented to the (now construction) node; empty pieces dropped after a build;
  bonds from shared cell faces with area.
- MCP `modeling_collision`, `modeling_fracture` (allowlisted in the Studio modeling panel).
- No engine changes: the physics wrapper still has one shape per body and no hull shape; dynamic objects therefore
  use the `whole` primitive. Hull/compound bodies would be a physics-owner change (not done).
- Docs `docs/modeling.md` "Collisions and pre-fractured pieces", skill, manifest (+ M7 evidence).

## Tests (real, Linux GCC Release, container; build tree configured with AIVERSE_ENABLE_PHYSICS=ON)

Record `docs/evidence/modeling-library-m8-92565087.json`: ctest `modeling|model_inspector|surface_proxy|
compute_twin_catalog` 15/15 PASS, including new `modeling_physics` (48 checks: exact rotated box, sphere and capsule
fits, welded mesh, body formats, errors; real Box3D: ball rests on the example table top at 0.80 m and falls to the
floor under it, rests on a static mesh body, dynamic sphere settles at its radius; fracture: piece volumes add up to
the wall and to a sphere, bonds join existing pieces, same seed = same document, other seed differs, material kept,
pieces in place) and `modeling_authoring` (642 checks, MCP collision + fracture).
Without AIVERSE_ENABLE_PHYSICS the Box3D drop checks are skipped (printed note). Known limit found: the BSP CSG
recursion budget (depth 256) rejects convex operands with more than ~250 faces (a 24×12 sphere); test uses 16×8.
NOT RUN: Mac/Windows/Android, full suite, Studio host build.

## Next

Landing (after the 4.0 tag, on the coordinator's signal): merge origin/main into the branch, rerun modeling +
GPU fixtures, squash into main, devlog entry + roadmap `studio/modeling-library` done + feed + site publish,
Mac quick gate (compute_gpu_metal for the M1/M2 twins) via the coordinator.
