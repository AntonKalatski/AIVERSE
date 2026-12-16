# SHATTER D8a handoff — tools: asset key, preview, MCP (2026-12-14)

Branch `claude/project-thread-d75g8s`. Stage commit `ffe1f83ab032fea69eb91992d9e1c64aa6a2acdd` (code). Main frozen
until v4.1.0; D5+ stays on the branch. Area contract: `docs/agents/destruction.md`.

## What landed on the branch

- `engine/destruction/Asset.h`: optional `runtimeFracture {pieces, grid, maxLevel, minSize, bondPerFace}` (validated,
  written back, applied by `instantiate` as `RuntimeFracture`). Format stays `aiverse.destruction` v1 (additive key).
- `engine/destruction/Preview.h`: `inspectAsset` (counts, levels, anchors, warnings) and `previewAsset` (throwaway
  Simulation with `install`, shots one per tick, report of chunk states/boxes, split pieces, debris, checksum).
- MCP ops in `apps/editor/core/ModelingOps.cpp`: `destruction_inspect {name}`, `destruction_preview {name, shots,
  ticks, debris, runtimeFracture}`; docs `docs/modeling.md`, skill `skills/visuals/aiverse-modeling/SKILL.md`.
- Tests: `tests/destruction_split_test.cpp` (asset key round trip, invalid key, inspect, preview determinism) and
  `tests/destruction_bake.py` (ops through the CLI: inspect, preview twice same checksum, split override, area shot,
  errors).

## Evidence (real runs, Linux, commit ffe1f83a)

- `docs/evidence/shatter-destruction-d8a-tests-2026-12-14.json`: six destruction tests, the CLI ops test, layers and
  numeric guards — exit 0.

## Not run / known

- aiversemcp registry audit (built MCP server) not run; Studio window not built (D8b); network replication (D8b);
  Metal, Windows, Mac quick gate, float build.

## Next

D8b: Studio destruction panel (InputFlow-driven picking of shots on the preview) and network notes/replication of
events and dirty region for the authoritative-server mode. D6 after PR #565 merges.
