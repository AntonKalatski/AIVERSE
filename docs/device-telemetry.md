# Device telemetry

Frame pacing, memory, crashes with stacks, heat and throttling from players' real phones and computers, so a team sees
where the game is slow or falls over on hardware it never tested. Opt-in only, no personal data, no file system paths.

| Part | Where |
|---|---|
| Data model, report JSON (schema 1), path scrubber | `engine/services/TelemetryReport.h` |
| Consent, config, session, upload queue | `engine/services/Telemetry.h` |
| Memory, thermal state, device class per platform | `engine/platform/DeviceVitals.h` |
| Crash capture (signals, Windows exceptions, `std::terminate`) | `engine/platform/CrashCapture.h` |
| Game client host | `apps/client/ClientTelemetry.h` |
| UI Lua | `telemetry.available() / optedIn() / asked() / optIn(bool)` (`engine/services/ServicesLua.h`) |
| Reference collection server | `tools/telemetry/telemetry_server.py` |
| Stack symbolization | `tools/telemetry/symbolize.py` |
| Studio window and MCP | **Device Telemetry** window, `studio.deviceTelemetry`, `studio_device_telemetry` |
| Skill | `skills/core/aiverse-device-telemetry/SKILL.md` |

## Turning it on

```jsonc
// game.json
"telemetry": {
  "endpoint": "https://telemetry.example.com/v1/report",  // https only; http:// is accepted for localhost / 127.0.0.1
  "key": "public-ingest-key",                             // identifies the game to the server, not a secret
  "intervalSec": 300,                                     // one interval report per 5 minutes of play (30 .. 3600)
  "dashboard": "https://telemetry.example.com"            // optional: where Studio reads (default: endpoint without /v1/report)
}
```

Without `telemetry.endpoint` nothing is compiled out but nothing runs either. The game then asks the player in its own
UI and keeps a toggle in its settings:

```lua
if telemetry.available() and not telemetry.asked() then
  show_dialog("Help us improve the game? Send anonymous performance and crash reports.",
              function(yes) telemetry.optIn(yes) end)
end
-- settings toggle
telemetry.optIn(false)   -- also deletes every report not sent yet and a pending crash record
```

The answer is stored in `userDataDir()/telemetry/<game id>/consent.json` (one folder per game: desktop platforms share `userDataDir()`). For a test on a device without changing game.json:
`AIVERSE_TELEMETRY_ENDPOINT=http://127.0.0.1:8791/v1/report AIVERSE_TELEMETRY_INTERVAL=30`.

## What is collected

Only after `optIn(true)`, and never in Studio's embedded game (editor play is not player data).

- **Frames**: the wall time between presented frames in a fixed-bucket histogram (0.25 ms steps to 50 ms, 2 ms to
  250 ms; recording allocates nothing). Each interval reports count, mean, p50, p95, p99, max and frames slower than
  33 ms and 50 ms. After the app was in the background the first gap is not counted.
- **Memory**: resident memory of the process (iOS: `phys_footprint`, what the system limit counts), its peak in the
  interval, and the lowest available system memory, sampled once a second.
- **Heat**: seconds in each platform thermal state: nominal, fair, serious, critical (Apple `NSProcessInfo.thermalState`,
  Android `AThermal` from API 30). Linux desktop, Windows and the web have no portable source and report `known: false`.
- **Throttling**: seconds where the OS reported serious or critical heat, or "fair" while the last 10-second window ran
  30% slower than the session's best window. Without a thermal signal nothing is called throttling.
- **Crashes**: fatal signals (SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT, SIGTRAP), unhandled Windows exceptions and
  `std::terminate` with the uncaught exception's message. Up to 64 frames as `module+0xoffset [exported symbol]`. The
  record is written by the handler and sent on the next launch; the process still dies as it would have. Web builds
  report no crashes (the browser gives wasm traps to the page).
- **Device class**: platform, OS version, hardware model (`SM-A055F`, `iPhone15,2`), GPU renderer string, graphics
  backend, CPU cores, RAM. **Game**: id, version, engine version, content pack hash.
- **Session id**: 16 random hex digits per launch, never stored, so intervals and the crash of one run can be joined.

Not collected: account, name, advertising or install ids, IP address (the reference server does not store it), locale,
location, network, installed apps, file system paths. Every outgoing string passes `telemetry::scrubPaths`, which
reduces anything that looks like a path (`/x/y`, `~/x`, `C:\x`, `\\server\x`, `file://`) to its last component; crash
frames carry module file names only. The server rejects any report that still contains a path.

## Sending

Reports are JSON files in `userDataDir()/telemetry/<game id>/queue`, sent one at a time with the platform HTTP stack
(`pack::httpRequest`: libcurl, NSURLSession, HttpURLConnection, WinHTTP, fetch). 2xx removes the file; 4xx (other than
408 / 429) drops it as malformed; no answer or 5xx keeps it and backs off from 5 s to 10 minutes. At most 32 files are
kept while offline (oldest dropped). The client flushes when the window loses focus or the app goes to the background
and when it quits. On the web the queue lives in IndexedDB (`syncUserData`).

The client also passes the throttling state to the compute policy (`ComputeRuntime::frame(..., thermalThrottled)`), so
GPU twins are weighed up when the device is hot. Without consent it still reads the live thermal state for that (polled
every 2 s) but records nothing.

## Report schema 1

```jsonc
{"schema":1,"kind":"interval","session":"9f2c...","game":"org.example.game","version":"1.2","engine":"4.1.0",
 "build":"<content pack hash>","device":{"platform":"android","os":"14","model":"SM-A055F","gpu":"Mali-G52",
 "backend":"vulkan","cores":8,"ramMiB":3712},"seq":3,"durationSec":300.0,
 "frames":{"count":17012,"meanMs":17.6,"p50Ms":16.75,"p95Ms":24.5,"p99Ms":41.0,"maxMs":180.2,"over33":210,"over50":31},
 "memory":{"known":true,"rssMiB":612.4,"peakMiB":655.0,"availMiB":420.3},
 "thermal":{"known":true,"nominalSec":120.0,"fairSec":110.0,"seriousSec":70.0,"criticalSec":0.0,"worst":"serious"},
 "throttled":true,"throttleSec":92.0}

{"schema":1,"kind":"crash", ...same header...,
 "crash":{"type":"signal","name":"SIGSEGV","message":"","frames":["libgame.so+0x1a2b3c _ZN4game4tickEv", "..."],"uptimeSec":812.4}}
```

Crash groups use `telemetry::crashSignature`: FNV-1a 64 over type, name and the module+offset of the first six
frames. The server computes the same value itself.

## Reference server

```sh
python3 tools/telemetry/telemetry_server.py --db telemetry.sqlite --port 8791 --ingest-key KEY --read-token TOKEN
```

Standard library only (SQLite). `POST /v1/report` (204, 400 malformed or carrying a path, 401 wrong key, 413 over
64 KiB), `GET /v1/summary?game=&version=&platform=&days=` (needs the read token when one is set), `GET /v1/crash/<sig>`,
`GET /v1/health`. Interval reports resent after a lost reply are stored once (`session`, `seq`). `--retain-days`
(default 90) deletes old rows. For production put HTTPS termination and rate limiting in front of it, or implement the
same schema in your backend; the server's docstring is the protocol reference.

The summary ranks devices by frame p95 (median over intervals of each interval's p95, weighted by frames), then
crashes, and lists frames over 33 ms, memory peak, share of time hot (serious or worse), share of time throttled,
crash-free sessions, crash groups with the latest stack and versions.

## Studio and agents

Window **Device Telemetry** (Runtime group, opens on demand): totals, devices slowest first, crash groups with the
stack of the latest crash of each group, versions. The server is game.json `telemetry.dashboard`, else the endpoint
without `/v1/report`, else `$AIVERSE_TELEMETRY_SERVER`; the read token comes from `$AIVERSE_TELEMETRY_READ_TOKEN` or
the window's "Server…" form, which keeps URL and token in memory for the session and never writes them to the project.

MCP (connected Studio): `studio_device_telemetry {expectedProject, action}` with `refresh` (optional `days`, `version`,
`platform`), `crash` (`signature`), `status` and `connect` (`server`, `token`). Requests run in the background: after
`refresh` call `status` until `fetching` is false.

Symbolize a group with the unstripped binaries of the same build:

```sh
python3 tools/telemetry/symbolize.py --symbols <folder with unstripped binaries> --server http://127.0.0.1:8791 --signature 380c46fe185a03ca
```

## Tests

- `aiverse_device_telemetry_test` (CTest `device_telemetry`): histogram, scrubbing, endpoint rules, consent gate and its
  persistence, interval and crash JSON, offline queue / retry / rejection / cap, opt-out deletion, vitals on the host,
  a real SIGSEGV and an uncaught exception in child processes.
- `aiverse_studio_telemetry_test` (CTest `studio_telemetry`): server resolution, query validation, background states,
  stale replies, connect.
- `tests/telemetry_server_test.py` (CTest `telemetry_server`): ingest key, schema and path rejection, dedupe, ranking,
  crash grouping with the engine's signature, read token, no client address stored.

## Limits

- Thermal state on Linux desktop, Windows and the web is unknown; Android needs API 30 for it.
- Web builds report frames and wasm heap size, no crashes and no available memory.
- Frames are symbolized offline (`symbolize.py`); the server does not hold symbols.
- One HTTP request in flight; a very long offline period keeps the 32 most recent reports.
