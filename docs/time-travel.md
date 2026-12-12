# Time-travel debugger

Open a replay at any tick, step back and forth, read the simulation state there, and find the first tick where two
runs part, down to the component and the value. Works for every `Replay` (lockstep server replays, client recordings,
desync replays, `aiverse_headless --record` files) in both numeric modes (a float replay plays only on the build that
recorded it, `Replay::playableHere`).

Native API: `engine/net/lockstep/TimeTravel.h` (part of `AIVERSE::lockstep`). Studio: **Time Travel** panel (runtime
group, Window menu). MCP: `timetravel_*`. Skill: `skills/network/aiverse-time-travel`.

## What it reuses

| Piece | Owner |
|---|---|
| Replay format, playability (numeric mode, build id) | `engine/sim/Replay.h` |
| Seeking: keyframes back, stepping forward, bounded memory | `engine/sim/ReplayKeyframes.h` |
| State sections of the checksum pass | `Hasher::section`, `Simulation::checksumSections` (lockstep module L2) |
| Reports and section diff | `engine/net/lockstep/Desync.h` (report v2 adds values) |
| Snapshot / save restore | `Simulation::saveState/loadState`, `serialize/deserialize` |

New: value capture in the checksum pass, component labels, `ReplaySession`, `findFirstDivergence`, `ChecksumTrace`,
`checkRestore`, the ops and the panel. `tools/determinism/diff.py` (two bot runs, checksum logs every interval) and
`aiverse_headless --verify-restore-at` (bot match) stay; the debugger works on recorded replays, per tick.

## State at a tick

`Simulation::checksumSections(detail, captureValues)` runs the normal checksum pass split into named sections. With
`captureValues` every primitive the module hashes is recorded with its kind (`u` unsigned, `i` signed, `x` fixed point,
`d` float mode, `s` string hash, `b` bytes hash) and the component named by the last `Hasher::label()`. Labels and
values never change a hash; a normal checksum pays one predictable branch per primitive. So the "ECS state" shown is
exactly what the simulation checks for determinism, nothing more and nothing less:

- `sim.tick`, `sim.rng`, `sim.players`, `sim.controllers`, `sim.liveData`: the simulation header
- `game.*`: the game module's systems; at detail 2 one `game.unit #<entity>` per unit, with values labelled `Unit`,
  `Owner`, `Transform`, `Orders`, `Combat`, `Mobile`, `Garrison`, `Production`, `ResourceStock`, `Cargo`, `Hero`,
  `Capture`, `Mechanics`
- `ecs.persistent.<id>`: each registered native ECS component or resource

Field names are not recorded (there is no reflection): a value is identified by section, entity, component and its
index in hashing order. To make a module readable, add `h.section(...)` marks and `h.label("Component")` before each
component's fields in its `hashState`.

## Finding where runs part

| Case | How | Result |
|---|---|---|
| Two replays of one match (client vs server, two clients, two builds of a deterministic replay, a replay with a lost input) | `findFirstDivergence(a, b, from, to, stride)`; MCP `timetravel_open {replay, compare}` + `timetravel_find_divergence` | exact first tick, last equal tick, sections / entities / components / first differing value |
| One replay on two machines | machine 1 `traceReplay` → `.trace` (`timetravel_trace_write`); machine 2 `compareTrace` (`timetravel_trace_compare {trace, reportOut}`) | exact first tick (not only the replay's checkpoint interval); a report with values at that tick on each machine, diffed with `lockstep_desync_diff` |
| This machine vs the recording | `timetravel_seek` to a checkpoint tick, `matchesRecording`; whole replay: `lockstep_replay_verify` | first checkpoint that does not reproduce |
| Restore does not reproduce the run | `checkRestore(rep, make, Snapshot | Save, every, window)`; `timetravel_restore_check` | the restore tick, the first divergent tick after it and what differs (state outside the World / save) |

`findFirstDivergence` compares checksums every `stride` ticks and narrows back through the keyframes, so a long
replay costs about `end / stride` checksums plus one keyframe interval of stepping. A trace is 8 bytes per tick.

## Studio panel

Replay path (project-relative) and an optional second replay of the same match; timeline with recorded checkpoints,
input ticks, the first divergence and the cursor (click to jump), a scrubber, Start / −100 / −10 / −1 / +1 / +10 /
+100 / End and Go to tick. Tabs: **State** (sections with values grouped by component, filter, paging),
**Inputs** (recorded commands around the tick, click to jump), **Divergence** (two replays, or this machine's trace
against another machine's), **Restore check**. Every action is a `timetravel_*` op through `studio.op`; nothing changes
the project or the map (the ops are read-only for undo).

## MCP

| Op | What |
|---|---|
| `timetravel_open {replay, compare?, keyframeInterval?}` | open at tick 0; status + timeline |
| `timetravel_status {timeline?}` | tick, end, checksum, recorded checksum at a checkpoint, compared replay |
| `timetravel_seek {tick | delta}` | move both replays |
| `timetravel_state {detail, filter, offset, limit, maxValues, replay: a|b}` | sections with values and components |
| `timetravel_commands {from, to, limit}` | recorded inputs |
| `timetravel_find_divergence {from, to, stride, detail}` | first divergent tick and what differs |
| `timetravel_trace_write {out, from, to}` / `timetravel_trace_compare {trace, reportOut}` | across machines |
| `timetravel_restore_check {replay, kind, every, window, to}` | snapshot / save restore check |
| `timetravel_close` | free the keyframes |

Replays are re-simulated in the editor process with the project's game module (module `game`); other modules'
replays are verified by their host (`aiverse_headless --replay`).

## GPU twin

Exempt (control / IO): snapshot bookkeeping, checksum comparison and report building
(`GPU-TWIN: exempt` in `TimeTravel.h`). The stepping it drives is the normal simulation with its own twins.

## Limits

- Values are what `hashState` hashes; state a module does not hash is invisible here (and also to desync detection).
- Field names are positions, not names, until a module labels finer parts.
- The ops re-simulate synchronously; a long replay with a small stride blocks the editor for the duration.
- Not wired into the game client's replay player (it seeks with `match_files.seek`); the debugger runs in Studio,
  MCP and native code.
