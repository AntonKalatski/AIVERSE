# SHATTER D0 — audit and contract (2026-12-13)

Branch `claude/project-thread-d75g8s`, stage commit `576dae62` (on main `60de799f`).

## What was checked
- FRACTURE in main (`engine/world/FractureEcs.h`) builds and passes on Linux x64 gcc, preset `linux-release`:
  `ctest -R "ecs_fracture_structure_test|physis_fracture_outbox"` → 2/2 passed. The skill's "stages 11+ not verified"
  note concerns the World Processes adapters, not the support core used by SHATTER.
- Existing destruction code: `engine/mechanics/StructureDestruction.h`, `aiverselib/mechanics/Breakables.h`,
  `engine/buildings/BuildingDestruction*.h`, PHYSIS fracture outbox, modeling `Fracture.cpp`. Decision: they stay as
  adapters with their current API (user did not ask to remove them; proposal default).

## Paths
`docs/agents/destruction.md`, `AGENTS.md` (area row), `docs/features/shatter-destruction.json`,
`docs/agents/feature-policy.json`, `docs/devlog/systems.json` (in-progress), `docs/devlog/live/site.json`.

## Next
D1: `engine/destruction/Destruction.h` core ECS on top of FRACTURE.
