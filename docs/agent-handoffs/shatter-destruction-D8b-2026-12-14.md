# SHATTER D8b handoff — Studio section and network (2026-12-14)

Branch `claude/project-thread-d75g8s`. Stage commit `49a4eb76685f550864962934595323d36e6d437e` (code). Main frozen
until v4.1.0; D5+ stays on the branch. Area contract: `docs/agents/destruction.md`.

## What landed on the branch

- `apps/studio-web/src/panels/ModelingDestructionPanel.tsx` (mounted in `ModelingWorkbench.tsx`): bake, inspect and
  preview of a destruction asset through the MCP ops `destruction_bake`, `destruction_inspect`, `destruction_preview`.
  Plain form widgets only (chunk, point, radius, amount, ticks); no device-to-action dispatch, so no InputFlow
  context is needed yet. Request building and summary text live in `apps/studio-web/src/destructionPreview.ts`.
- `engine/destruction/Net.h`: lockstep damage as Simulation commands (`damageCommand` args {1, amount},
  `areaDamageCommand` args {2, amount, radius Q8}, centre in `Command::point`; `registerDamageCommands(sim, type)`),
  and authoritative-server snapshots `DestructionView {tick, chunks, debris}` with `makeView` / `diffView` and io.
- Catalog row `destruction.net` (Exempt: command encoding and snapshot copy, no bulk math).

## Evidence (real runs, Linux, commit 49a4eb76)

- `docs/evidence/shatter-destruction-d8b-tests-2026-12-14.json`: ctest destruction_net plus the other destruction
  tests, `npx tsc --noEmit`, web test `destructionPreview.test.mjs` (4/4) — exit 0.

## Not run / known

- Studio captures (web panel not screenshotted), aiversemcp registry audit, Metal, Windows, Mac quick gate, float
  build. Shot picking on the 3D preview through InputFlow is left for D9 with the demo viewport.

## Next

D9: demo scene, frames, devlog entry, roadmap item done, site. D6 (interior faces/UVs on engine/geometry/fracture)
after PR #565 merges. Land D5+ squashed into main after the v4.1.0 unfreeze.
