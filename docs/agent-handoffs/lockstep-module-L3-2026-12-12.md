# lockstep-module L3 — client recording, replay seeking, in-client desync reports

Owner: network. Branch: claude/project-thread-pe2gdo. Stage commit: 6871f67c42ff2d63bdcee230443aa436e360d05e.

## What changed
- `RollbackSession::confirmedChecksums()`: checksums of final states in tick order, as sent to the server.
- `engine/net/lockstep/MatchRecord.{h,cpp}`: `ReplaySource`, `recordMatch()` — the confirmed part of a client's match (stops at the newest sent checksum; commands before it; the sent checksums), verifiable bit for bit.
- `engine/sim/ReplayKeyframes.{h,cpp}` (aiverse_engine): bounded `SimSnapshot` keyframes at least `interval` ticks apart (observe() may run once per frame), thinning by doubling the interval; `seek()` back from the nearest keyframe, forward by stepping. Reuses `Simulation::saveState/loadState`; ScenarioTimeline (Branch) stays the archive/fork tool, this is the in-place seek for a sim the view is bound to. GPU-TWIN: exempt — control.
- Game client (`apps/client`): `netMatchData()` factored out of `startNetMatch()`; on `NetEvent::Desync` `saveDesyncDiagnosis(tick)` writes `desync/tick<T>-slot<S>.rpl` and `.desync` (detail 2) into the game's save folder (one per match; synchronous replay from tick 0 on the desync only). Replay playback keeps keyframes; Lua `match_files.seek(tick)` (docs/ui-scripting.md).

## Tests (Linux x64 clang Release, deterministic, tested SHA 6871f67c42ff2d63bdcee230443aa436e360d05e)
- `aiverse_net_tests net_room_match_with_rollback_and_spectator`: both players (51 and 28 rollbacks) produce client recordings "1740 ticks, 113 commands, 87 checkpoints" that verify every checkpoint, and keyframe seeks back to the middle, back to tick 40 and forward near the end reproduce the recorded checksums; 11 keyframes (every 160) within the 16 cap.
- `aiverse_net_tests net_desync_is_detected`: 6/6; A's recording replayed to the server-reported desync tick reproduces exactly the checksum A sent for it.
- Client objects `Lobby.cpp`, `GameClientMatch.cpp`, `GameClient.cpp`, `ClientScript.cpp` (aiverse_client) compile. NOT RUN: AiverseGame link and an interactive client session (no display here), Mac quick gate.

## Limits
- The in-client report replays the whole match synchronously once; long matches hitch on that frame (desync only).
- In-client playback of a network match from the replay slots is not wired (the saved .rpl verifies with aiverse_headless).

## Next
L4: `engine/net/lockstep/Lockstep.h` facade, CMake `aiverse_lockstep`, game.json `multiplayer.mode` with explicit `simulation.numericMode` validation.
