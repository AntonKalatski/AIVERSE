# ecs-only-migration — stage E0 handoff (declared access, access audit, debt guard)

Owner: ecs
Branch: `claude/project-thread-pmoarn` (from main f4b137fc)
Audit: [docs/agents/ecs-only-audit.md](../agents/ecs-only-audit.md) (32 findings, stages E0-E9). The user chose the whole
plan E0-E9 on 2026-12-14 and accepted that save files may break in later stages. SDKs are in scope.

## Commit

| Stage | SHA | What |
|---|---|---|
| E0 | 7d0d74d3 | Declared system access and the `ecs_only_engine` debt guard. |

## What changed

- `engine/sim/SystemAccess.h` (new): `SystemAccess` (name, component reads/writes, resource reads/writes, `structural`,
  `orderedSideEffects`, stage name) with builders `named/read/write/readResource/writeResource/changesStructure/
  hasOrderedEffects/stage`, plus `accessIntersects` / `accessConflicts` and `SystemAccessViolation`.
  `engine/experiments/EcsDependencyPlan.h` now aliases these types instead of keeping its own copy.
- `engine/core/ECS.h`: optional `WorldAccessAudit` on a World (`setAccessAudit`). When it is set, component changes
  (`recordComponentChange`) and resource access (`resource<T>()`) are noted. No cost when unset; not copied with the World.
- `engine/sim/Simulation.{h,cpp}`: `addSystem(SystemAccess, fn)` and `insertSystem(at, SystemAccess, fn)`. The old
  name-only overloads stay and are counted as debt. `systemDeclared`, `systemAccess`, `declaredSystemCount`,
  `dependencyWaves`. `setAccessAudit(true)` checks every declared system each tick and records writes it did not declare
  (`accessViolations()`, capped at 4096). Order and results of systems do not change.
- `engine/mechanics/EcsTimedMechanics.h`: the five timed mechanics systems (reload, fire gate, health regen, energy regen,
  TTL) declare their access; they are the reference for new systems.
- `tools/ecs/check_ecs.py` + `tools/ecs/ecs_debt.json` (CTest `ecs_only_engine`): ratchet over undeclared systems,
  components holding objects, per-entity vectors in stores, per-entity maps, virtual simulation hooks. Baseline 392 hits in
  151 files. New hits fail; `--lower` takes the limits down after a cleanup; `--report` prints the table.
- Studio: `studio.gameProfile` rows carry `declared`, `stage`, `reads`, `writes`, `structural`; the result has
  `declaredSystems`. The web Simulation profiler shows an "undeclared access" badge and the stage.
- Docs: architecture-common.md ("Declared access and the debt guard"), docs/agents/ecs.md (E0 note), new-mechanic skill
  step 4, feature manifest `docs/features/ecs-only-migration.json`, roadmap item `ecs/ecs-only-migration` (in progress,
  4.2.0).

## Tests (Linux x86_64 GCC Release)

- New `ecs_system_access` and the timed mechanics test with the audit on (5 declared systems, no violations): pass.
- `ecs_simulation_bridge`, `guarded_world`, `wave_executor`, `guarded_parallel`, `cow_parallel`,
  `ecs_fixed_regeneration_policy`: pass.
- CTest `-R "ecs_|world_processes|gamecore|game_|headless|timed|persistence|replay|rollback|checksum|save"`:
  88/92 pass. Not built in this container (no EGL/GLES headers): `game_orca_gpu_vulkan`,
  `game_orca_gpu_gles`, `liqua_game_view`, and `world_persistence_mcp_stdio` (needs `aiversemcp`, which links the GL runtime).
- `tools/ecs/check_ecs.py`: pass (392 known). Genre guard, layers, skill catalog, contracts: pass.
- Not from this change (same on main): `skills/audit.py --strict` (online-backend skill `match_files`), `runtime_flags`
  (2 problems).
- studio-web `tsc --noEmit`: clean. Not run: Mac, Windows, Android, iOS, HTML5.

## Risks

- `resource<T>()` is noted whether the caller reads or writes, so for resources the audit only reports a system that
  declared neither a read nor a write of it. Component writes are checked exactly.
- Systems added with the old overload are not checked by the audit; they are counted by the guard.

## Next

E1: players as entities (`Simulation::players_` and `GameState` per-slot vectors move to player entities and a roster
resource). Mac quick gate on the merged tree via the coordinator.
