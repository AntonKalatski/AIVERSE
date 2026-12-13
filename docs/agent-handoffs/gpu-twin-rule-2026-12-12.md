# Handoff: GPU twin agent rule (2026-12-12)

- Stage commit: `d8184ea05170a7f0cf4703f7c3c0279923e4db9c` on `claude/project-thread-xx1z5o`.
- Paths: `AGENTS.md` (universal rule bullet), `docs/agents/contracts/architecture-common.md` (section
  "GPU twin for every computational algorithm"), `docs/agents/contracts/index.json` (baseline section, so
  `tools/agents/check_contracts.py` fails if it is removed), `skills/workflow/aiverse-new-feature/SKILL.md`.
- Docs only; no code, no algorithm touched. Not a feature: no roadmap entry or feature manifest.
- Evidence (real runs): `python3 tools/agents/check_contracts.py` → 0 errors;
  `python3 tools/skills/catalog.py check` → 317 skills validated. Mac quick gate not applicable (docs only).
- Next: optional lightweight guard — a script that lists engine algorithm headers without a `Gpu*` twin or a
  `GPU-TWIN: exempt` marker, as a ratchet like `tools/genre/engine_genre_debt.json`. Not built.

## Addition: tolerance class (stage commit `c68b123589d0ba38008f49b60ef24ec72defac29`)

- Owner: if a result does not affect the simulation, no fixed point. Bit-for-bit parity only for results that feed
  simulation state (replays, lockstep, checksums); baked data, rendering and VFX stay float and their GPU twin is
  compared by a stated tolerance (max abs/rel error or PSNR) written in the fixture and area doc.
- Paths: `AGENTS.md`, `docs/agents/contracts/architecture-common.md`, `skills/workflow/aiverse-new-feature/SKILL.md`.
- Evidence: `check_contracts.py` 0 errors; `catalog.py check` 317 skills validated. Docs only.

## Addition: fixed point optional, numeric modes (stage commit `a835624186c82dda3e3b4cf112602017fbbd7db9` on `claude/project-thread-89lirq`)

- Owner: fixed point only makes sense for lockstep MP; single-player and authoritative-server MP do not need it.
  Rule now: two numeric modes per project. Deterministic (Fixed, bit-for-bit twins) for lockstep, rollback over
  inputs, input replays/checksums across machines, server re-simulation, seed-only content re-run on other devices.
  Float (default) for everything else, twins by stated tolerance. Shared algorithms must not hard-wire fixed point;
  existing Fixed code counts as deterministic mode until the switch lands; no mass conversion outside the plan.
- Paths: `AGENTS.md`, `docs/agents/contracts/architecture-common.md` (GPU twin section + section 3 determinism
  preamble), `skills/workflow/aiverse-new-feature/SKILL.md`.
- Evidence: `check_contracts.py` 0 errors; `catalog.py check` passed. Docs only, Mac quick gate not applicable.
- Next: numeric-mode switch (audit + plan in thread "Сделать fixed point опциональным"), awaiting owner decision.

## Addition: numeric mode in the build skill (stage commit `c30792309e9cef527d0e53cd789a8bf78bbfb674`)

- Owner chose: build-time numeric mode per project, float by default. Owner asked to put the mode into the build
  skill: `skills/workflow/aiverse-release-build/SKILL.md` step 3e (question, modes, `game.json`
  `simulation.numericMode`, honest status: builds are still deterministic until `AIVERSE_NUMERIC_MODE` lands).
- Evidence: `catalog.py check` passed. Docs only.
- Next: Stage 1 core scalar + CMake option + aiversebuild plumbing; then update step 3e status.
