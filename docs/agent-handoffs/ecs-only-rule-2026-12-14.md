# Handoff: ECS-only agent rule (2026-12-14)

- Owner request: write a strict rule that every system is written for ECS, everything on components, never objects.
- Stage commit: `c4bc9b0931c917244a3bf3613cf132b391b4e214` on `claude/project-thread-03ugjs`.
- Paths: `AGENTS.md` (universal bullet "ECS only — no objects, ever"), `docs/agents/contracts/architecture-common.md`
  (section "ECS only — no object model, ever", after the GPU twin rule), `docs/agents/contracts/index.json` (baseline
  section, so `tools/agents/check_contracts.py` fails if it is removed), `skills/workflow/aiverse-new-feature/SKILL.md`,
  `skills/workflow/aiverse-new-mechanic/SKILL.md`, `docs/agents/using-aiverse.md`.
- Scope: rule for new work only; existing object-style code is debt, not refactored by this change.
- Docs only; no code touched. Not a feature: no roadmap entry, manifest or site entry (agent rules are internal).
- Evidence (real runs): `python3 tools/agents/check_contracts.py` → 0 errors; `python3 tools/skills/catalog.py check`
  → 335 skills validated. Mac quick gate not applicable (docs only).
- Next: optional ratchet guard (like `tools/genre`) listing classes with virtual Update/Tick or vectors of world
  objects outside ECS in engine/libraries/games. Not built.
