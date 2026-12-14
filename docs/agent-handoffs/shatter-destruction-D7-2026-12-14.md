# SHATTER D7 handoff — adapters (2026-12-14)

Branch `claude/project-thread-d75g8s`. Stage commit `e9c516b875f4d675a860443c62f8e3d399939543` (code). Main is frozen
until the v4.1.0 tag; D5+ stays on the branch. D6 (interior faces) waits for PR #565's `engine/geometry/fracture`, so
D7 went first. Area contract: `docs/agents/destruction.md`.

## What landed on the branch

- `engine/destruction/Adapters.h`: `allocateDamageKey`, `deliverPhysisFractures` (PHYSIS outbox -> SHATTER break
  damage, acknowledges only SHATTER entities' events), `importStructure` (StructureState -> destructible, bonds between
  face-touching pieces, fracture grids as dormant children with pending bonds), `applyStructureDamage`.
- `libraries/include/aiverselib/mechanics/BreakablesShatter.h`: breakables on SHATTER (one chunk, cosmetic debris,
  per-type scale and threshold, stage from health).
- Catalog rows `destruction.adapters`, `destruction.breakables_adapter` (Exempt, glue).
- Test `tests/destruction_adapters_test.cpp` (ctest `destruction_adapters`, links `AIVERSE::mechanics`).

## Evidence (real runs, Linux, commit e9c516b8)

- `docs/evidence/shatter-destruction-d7-tests-2026-12-14.json`: all six destruction tests, FRACTURE structure test,
  layers, numeric and genre guards — exit 0.

## Not run / known

- Metal, Windows, Mac quick gate (owed for D0–D4 in main and D5+ on the branch), float build, full `aiverse_tests`.
- Behaviour differences vs the legacy paths (documented in `Adapters.h`): SHATTER area falloff is quadratic to the
  box; imported fracture grids split when the piece breaks, not on the first heavy hit.
- Legacy `stepStructure`, `stepBreakables` and BuildingDestruction stay unchanged; migrating their callers or
  deprecating them in 4.3 is an open user decision.

## Next

D8: Studio window, MCP ops (inspect, damage, settings incl. RuntimeFracture, asset field) and network (replication of
events/dirty region). D6 after #565 merges.
