# SHATTER D1 — destruction core ECS (2026-12-13)

Branch `claude/project-thread-d75g8s`, code commit `2497d96a`.

## API (`engine/destruction/Destruction.h`, namespace `aiverse::destruction`)
- Components: `Destructible`, `Chunk` (owner, parent, level, dormant, anchored, health, armor, box), `PendingBond`,
  `Breakage` outbox; singletons on the `Root` entity: `DamageInbox`, `DirtyRegion`, `Settings`.
- Authoring: `createDestructible`, `addChunk(world, owner, ChunkSpec)`, `addBond(world, a, b, strength)`.
- Runtime: `applyDamage(world, {key, target, amount})` (keys must grow), `pending`, `acknowledge`, `dirtyRegion`, `stats`.
- `install(sim)`: systems `destruction.apply` → `fracture.support` (FRACTURE, installed here) → `destruction.publish`.
- Dormant children carry no `fracture::Member`, so the support graph does not see them until the parent breaks; then
  they get a Member and pending bonds whose chunks are both active become enabled.
- GPU twin: exempt (control/bookkeeping, comment in the header); bulk work and twins in D3.

## Tests (real)
Linux x64 gcc, preset `linux-release` (deterministic numeric mode), commit `2497d96a`:
`docs/evidence/shatter-destruction-d1-tests-2026-12-13.json` — `aiverse_destruction_core_test`,
`aiverse_ecs_fracture_structure_test`, `aiverse_physis_fracture_outbox_test` all PASS.
Guards: `tools/layers/check_layers.py` OK, `tools/numeric/check_numeric_mode.py` OK, genre guard unchanged (word 5).
NOT RUN: float build, Mac, Windows, full `aiverse_tests`.

## Next
D2: destruction asset format (levels of chunks, bonds, shapes, interior material), export from the modeling library
(M8 `fractureDocument` + `collisionShapes`) as data, engine loader that calls `addChunk`/`addBond`.
