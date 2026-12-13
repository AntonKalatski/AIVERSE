# time-travel-debugger — Studio time-travel debugger for replays (4.1.0)

Owner: network. Branch: claude/project-thread-3u0hvv. Stage commits: 5fed8b02 (core, ops, panel, skill, docs), 6c3b07ab (panel polish),
159fc95f (merge origin/main), a174cfbb (devlog + roadmap), a5b90349 (MCP audit family); evidence commits after them.

## What already existed (reused, not rewritten)
Replay v2 (`engine/sim/Replay.h`), `ReplayKeyframes` (seek), `Hasher::section` + `Simulation::checksumSections` and the desync
report/diff (`engine/net/lockstep/Desync.h`), MCP `lockstep_*`, Studio Lockstep tool panel, `tools/determinism/diff.py`,
`aiverse_headless --verify-restore-at`.

## What changed
- `engine/core/Hash.h`: `HashSections::captureValues` records every hashed primitive per section (kind, bits, number) with the
  component named by the new `Hasher::label()`; entries carry the mark level. Normal checksums unchanged (aiverse_tests,
  replay checkpoints in net tests). `fx(Fixed)` hashes `bits()` (same bytes as `.raw`).
- `engine/game/GameCore.cpp`: component labels in the per-unit hash (Unit, Owner, Transform, Orders, Combat, Mobile, Garrison,
  Production, ResourceStock, Cargo, Hero, Capture, Mechanics). No hash change.
- `engine/sim/Simulation.{h,cpp}`: `checksumSections(detail, captureValues = false)`.
- `engine/net/lockstep/Desync.{h,cpp}`: report v2 (levels, values; v1 decodes), `captureDesync(..., withValues)`, per-section first
  differing value + component in `diffDesync` / `formatDesyncDiff`, `formatHashValue`.
- New `engine/net/lockstep/TimeTravel.{h,cpp}`: `ReplaySession`, `findFirstDivergence`, `ChecksumTrace`/`traceReplay`/`compareTrace`,
  `checkRestore`. GPU-TWIN: exempt (control/IO).
- New `apps/editor/core/TimeTravelOps.cpp` (10 `timetravel_*` ops) and `ReplayProject.h` (shares `inProject`/`replaySim` with
  LockstepOps.cpp, which now exports them). Registered in Workspace.cpp; CMake lines next to Lockstep.
- Studio: `apps/studio-web/src/panels/generated/TimeTravelPanel.{tsx,css}`, panel id `time_travel` (on demand, dock-bottom,
  runtime group); native allowlist group + read-only rule in `apps/studio-native/StudioTools.h`.
- Skill `skills/network/aiverse-time-travel`, guide `docs/time-travel.md`, catalog entry, MCP audit family `timetravel`,
  CTest `timetravel_mcp`, roadmap `network/time-travel-debugger` (target 4.1.0, done), devlog entry with 3 frames.

## Tests (Linux x64 GCC Release, deterministic, tree merged with main 6256865a; evidence in docs/evidence/time-travel-*-2026-12-12)
- aiverse_tests: 279743 checks, 0 failed.
- aiverse_net_tests: time_travel_* (3 new), desync, replay: pass. Full run: only transport_udp_survives_packet_loss fails
  (no IPv6 loopback in the container; pre-existing).
- timetravel_mcp: 2400-tick replay; input dropped at tick 109 → first divergence tick 110, `game.unit #a Transform value 5`.
- lockstep_mcp still passes (desync report v2). audit_registry: timetravel PASS, tools/list == mcp_registry.
- Studio web: tsc, test:dock, test:shell pass. Captures: Studio web shell (floating-window mode) with a stub native bridge that
  forwards studio.op to a real aiversemcp on a copied skirmish project — real engine data, not native Studio.
- Guards: check_layers OK, numeric_mode_debt ok, skill catalog check, check_contracts 0 errors, site check 0 errors.
- NOT RUN: native Studio on macOS, Mac quick gate, Windows, Android, iOS, web, float build.

## Limits
- Values are what `hashState` hashes; unlabelled modules show values without component names; no field names (no reflection).
- Ops re-simulate synchronously in the editor process; module `game` only (as lockstep ops).
- Game client replay player still seeks with `match_files.seek` only.

## Next
Mac quick gate on main + a native Studio capture of the Time Travel panel (via coordinator). Optional: labels in other modules'
hashState, async ops for long replays.
