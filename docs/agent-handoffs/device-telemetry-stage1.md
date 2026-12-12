# device-telemetry — stage 1 handoff (2026-12-12)

Owner: build. Branch `claude/project-thread-td59n9`, stage commit `91bdf461668ca2dadf22f9f74106107045ef28a5`. Roadmap `build/device-telemetry` (target 4.1.0).

## What exists now
- Engine: `engine/services/TelemetryReport.h` (fixed-bucket frame histogram, report schema 1, `scrubPaths`, crash
  signature), `engine/services/Telemetry.h/.cpp` (Config from game.json `telemetry`, opt-in consent stored per game,
  Session with throttling heuristic and an on-disk upload queue), `engine/platform/DeviceVitals` (memory, thermal,
  device class per platform), `engine/platform/CrashCapture` (signals + sigaltstack, Windows exception filter,
  std::terminate; record written by the handler, sent next launch). All compiled into `aiverse_plugins`.
- Client: `apps/client/ClientTelemetry` owns the Session (off in Studio-hosted play), flushes on focus loss / shutdown,
  passes throttling to `ComputeRuntime::frame`. UI Lua `telemetry.available/optedIn/asked/optIn`.
- Server: `tools/telemetry/telemetry_server.py` (SQLite, ingest key, read token, path rejection, dedupe, summary,
  crash groups), `tools/telemetry/symbolize.py`.
- Studio: `apps/studio-native/StudioTelemetry` (background fetch, connect = memory-only URL/token),
  `studio.deviceTelemetry` in StudioHost, MCP `studio_device_telemetry`, window `device_telemetry` (Runtime group).

## Tests run (Linux x64, this commit)
- `aiverse_device_telemetry_test` + `aiverse_studio_telemetry_test`: PASS (docs/evidence/device-telemetry-native-linux.json).
- `tests/telemetry_server_test.py`: PASS (docs/evidence/device-telemetry-server.json).
- studio-web `tsc --noEmit` + `test:dock` 80/80: PASS (docs/evidence/device-telemetry-studio-web.json); `vite build` OK.
- `tools/layers/check_layers.py`: OK. `tools/skills/catalog.py check`: OK.
- End to end: AiverseGame (Vulkan, lavapipe) with `AIVERSE_TELEMETRY_ENDPOINT` sent interval and crash reports;
  see docs/evidence/device-telemetry/README.md.
- `tools/studio` unittest: 3 failures, identical on origin/main without this change (pre-existing).

## Found on the way
- `demos/client-command-controls --map 0` segfaults on Linux (Vulkan and GL) in `Renderer3D::drawModelImpl`
  (`mat4::operator*`), also with the client hooks reverted: pre-existing, not fixed here.

## Not run / gaps
- No Android, iOS, macOS, Windows or web build of the new platform code; native Studio window and live
  `aiversemcp` audit not run (no WebKitGTK on Linux). Mac quick gate pending via the coordinator.

## Next
Squash into main after the user's card, devlog entry with the captures, roadmap done, feed, publish; device gates.
