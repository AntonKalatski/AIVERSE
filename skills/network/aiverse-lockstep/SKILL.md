---
name: aiverse-lockstep
description: Use the AIVERSE lockstep multiplayer module (deterministic input lockstep with rollback, replays, checksums and desync diagnosis); set the project mode, record and verify replays, find which part of the world diverged.
---

# Lockstep multiplayer

References: `docs/lockstep.md` (module guide), `engine/net/lockstep/Lockstep.h` (one include), `docs/numeric-mode.md`, `docs/battle-net.md` (hosted battles on the same stack).

1. Choose the mode. Lockstep is for games where every machine re-runs the same simulation from inputs (many units, RTS-like scale, input replays, cross-machine checksums). It needs the deterministic numeric mode, named explicitly: `lockstep_project_set {mode: "lockstep", setDeterministic: true}` writes `game.json` `multiplayer.mode` and `simulation.numericMode`. Without the explicit mode the call, `aiversebuild` and `checkProjectMultiplayer` refuse. Server-authoritative games use `mode: "authoritative"` and may stay float. A float build refuses lockstep at runtime (`LockstepModeError`, `net.error.numeric_mode`, server `ErrorCode::NumericMode`).
2. Native code: link `AIVERSE::lockstep`, include `engine/net/lockstep/Lockstep.h`. `NetClient::attach(sim)` builds the `RollbackSession`; the room server (`engine/net/server`) confirms input, compares checksums, re-simulates disputed results and writes `.rpl` replays. Never write a second session, checksum or replay format.
3. Simulation rules for lockstep: all gameplay state in the World or module state hashed by `hashState`; no wall clock, no unordered iteration, no float in simulation state; hash with `value.bits()`, never `.raw`. Mark large parts of `hashState` with `h.section("name")` (and `h.section("name", entity.packed(), 2)` per entity) so desync reports can name them; marks cost nothing in normal checksums.
4. Replays: the server writes them; a client records its confirmed part with `lockstep::recordMatch`. Verify with `lockstep_replay_verify {path}` or `aiverse_headless --replay F`. Replay v2 carries the numeric mode and build id; float replays play only on the same build. Seek with `ReplayKeyframes` (game client: Lua `match_files.seek(tick)`).
5. Desync: the game client saves `desync/tick<T>-slot<S>.rpl` and `.desync` in its save folder when the server reports a desync. Compare two players' reports with `lockstep_desync_diff {a, b}` or `aiverse_headless --desync-diff A B`; write a report from any replay with `lockstep_desync_report {replay, tick, out}`. The differing sections (detail 2: entity ids) are where to look; then follow `skills/verification/aiverse-determinism-triage`.
6. Tune network settings with `battle_net_simulate` (loss, RTT, jitter) before deploying; report what ran on real devices versus the simulator.

Runtime: `AIVERSE::lockstep` (aiverse_net + aiverse_net_server). Studio: Lockstep panel (gameplay group). Tests: `aiverse_net_tests`, CTest `lockstep_mcp`.
