# lockstep-module L2 — per-section state hashes and desync reports

Owner: network. Branch: claude/project-thread-pe2gdo. Stage commit: c5043c9738ca3c04f775e594b4da8dae324a4358.

## What changed
- `engine/core/Hash.h`: `HashSections`, `Hasher(HashSections&)`, `section(name, id, detail)`, `sectioning()`, `finishSections()`. In a normal pass `section()` returns at once; `bytes/u32/u64/fx` are untouched, so every checksum is bit for bit the same (agreed with the numeric-mode thread, which edits these functions after this lands).
- `Simulation::checksumSections(detail)` (header split into sim.tick / rng / players / controllers / liveData, then `module`, `ecs.persistent`); `checksumHeader` now calls `hashHeader(Hasher&)`.
- Section marks in `GameCore::hashArchivedState` (36: host systems, players, variables, routes, lanes, units with one `game.unit` per entity at detail 2, projectiles, each active subsystem) and per entry in `PersistentEcs::hash` (name built only in a sectioned pass).
- `engine/net/lockstep/Desync.{h,cpp}` (in `aiverse_net`): `DesyncReport` (file format DYSC v1: tick, checksum, data hash, seed, build id, label, sections, optional save state), `captureDesync`, `captureDesyncFromReplay` (replays on this machine to the tick), `diffDesync`, `formatDesyncDiff`. GPU-TWIN: exempt — control/IO, on demand only.
- `aiverse_headless --replay F --desync-report OUT [--at T] [--detail 1|2] [--with-state]` and `--desync-diff A B` (exit 0 same, 1 differ, 2 not comparable). aiverse_headless now links aiverse_net.

## Tests (Linux x64 clang Release, deterministic, tested SHA c5043c9738ca3c04f775e594b4da8dae324a4358)
- `aiverse_net_tests`: 341 checks, 1 failed — the same container-only IPv6 failure as L1 (`transport_udp_survives_packet_loss`, no IPv6 here). New `desync_sections_keep_the_checksum_and_name_the_diverged_entity` passes: checksum unchanged by a sectioned pass; one unit's hp changed on one sim gives exactly one differing section `game.unit` with that entity id (detail 2) / `game.units` (detail 1); report file round trip.
- `aiverse_headless --replay` of a skirmish replay recorded at L1 (before the section marks): "Replay OK: 8271 ticks, 218 commands, 413 checkpoints" — the marks changed no checksum.
- `--desync-report --at 4000` twice + `--desync-diff`: 612 sections, "no difference"; with `--with-state` 198 KB vs 18 KB. Reports at 4000 vs 4020: "not comparable: different ticks".
- numeric_mode_debt ok, genre guard unchanged.
- NOT RUN: aiverse_tests full suite (building), Mac quick gate, other platforms.

## Next
L3: client-side match recording (Replay from NetClient), keyframes for seeking, automatic desync report on NetEvent::Desync.
