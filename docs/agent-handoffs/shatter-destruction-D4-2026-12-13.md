# SHATTER D4 handoff — debris (2026-12-13)

Branch `claude/project-thread-d75g8s`. Stage commit `84228a154b829abd1633a0ba3aacbc7f42aceaed` (code), on top of the
merge of main `a7f9be29`. Area contract: `docs/agents/destruction.md`.

## What landed on the branch

- `engine/destruction/Debris.h`: integer debris integrator (CPU reference). Q8 position + 1/65536 m sub-step,
  velocity per tick, gravity, ground plane, bounce/friction (Q8), rest threshold, lifetime, +-2^30 limit.
- `engine/destruction/GpuDestructionDebris.h`: GPU twin (Metal/Vulkan/GLES from one body), catalog
  `destruction.debris` BitExact.
- `engine/destruction/Destruction.h`: `DebrisSettings` (on the root), `DebrisBody` entity per island, `DebrisPiece`
  on chunks, stage `destruction.debris` after publish, `chunkBox`, `debrisBox`, `externalDebris`, `setDebrisPose`,
  stats (bodies, resting, external, gone chunks, dropped islands), persistence ids `destruction.debris_*`.
- `engine/physics/DestructionDebris.h`: float-mode Box3D bridge (`physics::Scene`), catalog
  `destruction.debris_box3d` Exempt (I/O glue).
- Tests: `tests/destruction_debris_test.cpp` (ctest `destruction_debris`), `tests/destruction_box3d_test.cpp`
  (ctest `destruction_box3d`, only with `AIVERSE_ENABLE_PHYSICS=ON`), debris parity in
  `tests/render/compute_gpu_destruction_fixture.h`.

## Evidence (real runs, Linux, commit 84228a15)

- `docs/evidence/shatter-destruction-d4-tests-2026-12-13.json`: destruction core, load, debris, Box3D bridge,
  FRACTURE structure test, layers check — exit 0.
- `docs/evidence/shatter-destruction-d4-gpu-vulkan-2026-12-13.json` (lavapipe) and
  `...-d4-gpu-gles-2026-12-13.json` (llvmpipe, `EGL_PLATFORM=surfaceless`): "SHATTER GPU destruction twins parity
  PASS (area damage, load paths, debris integrator: bit-exact)" — exit 0.
- Merge of main checked before D4: destruction tests, GPU twins (Vulkan, GLES), modeling physics (83 checks),
  `destruction_bake`, FRACTURE ctests pass.

## Not run / known

- Metal, Windows, Mac quick gate, full `aiverse_tests`.
- Float numeric build: the ECS glue of the Box3D bridge (`writeBack`) only compiles there; checked with
  `g++ -fsyntax-only -DAIVERSE_NUMERIC_FLOAT=1` only. The bridge core (bodies, poses, lifecycle) runs in the test.
- `check_twin_catalog.py` and `check_numeric_mode.py` fail on main itself (XR, i18n, collab files from other
  threads), not on destruction files.
- Deterministic debris does not collide body to body or with standing chunks (ground plane only); initial velocity
  is zero (no blast push yet).

## Next

D5: runtime Voronoi split of chunks hit hard (deterministic seeds from the event key) with its GPU twin.
