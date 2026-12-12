---
name: aiverse-time-travel
description: Debug a replay with the AIVERSE time-travel debugger; rewind and step any tick, read the ECS state there with component values, find the first tick and component where two runs or two machines diverge, check that snapshot restores and saves reproduce the run.
---

# Time-travel debugger

References: `docs/time-travel.md` (guide), `engine/net/lockstep/TimeTravel.h` (native API), `docs/lockstep.md` (replays, desync reports), `skills/network/aiverse-lockstep`.

1. Get a replay inside the project: `aiverse_headless --project P --seed N --record replays/m.rpl`, a lockstep server replay (`aiverse_server --replays DIR`, `-desync` suffix on a desync), a client recording (`lockstep::recordMatch`) or the `desync/tick<T>-slot<S>.rpl` a game client saves on a desync. Paths in ops are project-relative.
2. Open and move: `timetravel_open {replay}` (tick 0, timeline with recorded checkpoints and input ticks), `timetravel_seek {tick}` or `{delta}`. Back restores the nearest keyframe and re-runs; `matchesRecording` tells whether this machine reproduces the recording's checksum at a checkpoint tick. Studio: Time Travel panel (runtime group) does the same with a scrubber.
3. Read the state: `timetravel_state {detail: 2, filter: "game.unit"}` lists the checksum sections (one per entity at detail 2) with every hashed value and its component (Unit, Owner, Transform, Combat, ... ; native ECS types appear as `ecs.persistent.<id>`). `timetravel_commands {from, to}` lists the recorded inputs.
4. Two runs of one match (same data and seed): `timetravel_open {replay: A, compare: B}` then `timetravel_find_divergence {stride}` gives the exact first divergent tick, the last equal tick and per section the component and the first differing value. Both replays stay at that tick for `timetravel_state {replay: "a" | "b"}`.
5. Two machines, one replay: machine 1 `timetravel_trace_write {out}`; machine 2 `timetravel_trace_compare {trace, reportOut}` gives the exact tick (not just the checkpoint interval) and writes a report with values there; write the same report on machine 1 at that tick (`lockstep_desync_report {replay, tick, out}` or `timetravel_seek` + capture) and diff them with `lockstep_desync_diff`.
6. Hidden state: `timetravel_restore_check {replay, kind: "snapshot" | "save", every, window}`. A divergence after a restore means state kept outside the World / save (module members changed after setup, static caches, unordered containers). Fix it, do not widen the check.
7. To make a new module's state readable, mark it in `hashState`: `h.section("name")`, per entity `h.section("name", e.packed(), 2)`, and `h.label("Component")` before each component's fields. Marks and labels never change checksums. Hash values with `value.bits()`, never `.raw`.

Exempt from a GPU twin (control/IO). Diagnosis only: never feed debugger state back into a match. Tests: `aiverse_net_tests` (time_travel_*), CTest `timetravel_mcp`. Report what ran where (Linux, Mac, devices) and what did not.
