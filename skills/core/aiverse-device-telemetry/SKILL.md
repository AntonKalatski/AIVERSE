---
name: aiverse-device-telemetry
description: Collect frame pacing p50/p95, memory, crashes with stacks, heat and throttling from players' real devices with their opt-in consent; run the reference collection server; read devices and crash groups in Studio or through MCP. Not for in-editor profiling of a local match.
---

# Device telemetry

Read `docs/device-telemetry.md` first. Local profiling of a match is the Compute Profiler / Simulation Profiler; the
web walk overlay is `?stats`. This skill is about reports from players' devices.

## Turn it on in a game

1. game.json: `"telemetry": {"endpoint": "https://<server>/v1/report", "key": "<public ingest key>", "intervalSec": 300}`.
   Plain `http://` is accepted for `localhost` / `127.0.0.1` only.
2. Ask the player once in the game's own UI (Lua): `if telemetry.available() and not telemetry.asked() then ... end`,
   then `telemetry.optIn(true|false)`. Offer a settings toggle that calls `telemetry.optIn(false)`: it deletes
   everything queued. Nothing is measured, stored or sent before `optIn(true)`.
3. Nothing else: the client (`apps/client/ClientTelemetry.cpp`) records frames, samples memory and thermal state,
   installs crash capture while opted in, sends the previous run's crash, and flushes on background / quit. Editor
   play inside Studio never reports.

Never call telemetry from simulation code. Never add personal data, ids, locale or file paths to reports: every
string passes `telemetry::scrubPaths`, and the server rejects reports that still contain a path.

## Collect

- Local / small projects: `python3 tools/telemetry/telemetry_server.py --db telemetry.sqlite --port 8791
  --ingest-key KEY --read-token TOKEN`. Production: put HTTPS and rate limiting in front, or implement the same
  schema (`engine/services/TelemetryReport.h`, endpoints in the server's docstring).
- Testing on a device without editing game.json: `AIVERSE_TELEMETRY_ENDPOINT`, `AIVERSE_TELEMETRY_INTERVAL` (seconds).

## Read

- Studio: window **Device Telemetry** (Runtime group): totals, devices slowest first (p50/p95, frames over 33 ms,
  memory peak, heat, throttling, crashes), crash groups with the stack of the latest crash, versions. Server: game.json
  `telemetry.dashboard` or the endpoint without `/v1/report`; "Server…" sets URL and read token for the session only.
- MCP: `studio_device_telemetry {expectedProject, action:"refresh", days?, version?, platform?}`, then
  `action:"status"` until `fetching` is false; `action:"crash", signature` for one group; `action:"connect"`.
- Symbolize frames (`module+0xoffset`) with your unstripped build: `tools/telemetry/symbolize.py`.

## Act on it

Rank by `p95Ms` and `crashes`; for a slow device check `hotShare`/`throttledShare` (heat: lower quality on that class,
see `render::QualityGovernor`) and `peakMiB` against `ramMiB` (memory: texture budget). Fix the top crash group first;
verify by the next version's `crashFreeSessions`.
