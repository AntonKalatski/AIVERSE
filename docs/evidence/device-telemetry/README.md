# Device telemetry evidence (Linux x64, lavapipe)

- `linux-e2e-summary.json`, `linux-e2e-crash.json`: answers of the reference server
  (`tools/telemetry/telemetry_server.py`) after real `AiverseGame` runs of `demos/client-command-controls` with
  `AIVERSE_TELEMETRY_ENDPOINT` (localhost), `AIVERSE_TELEMETRY_INTERVAL=5` and a stored opt-in: two menu runs sent
  interval reports, and two runs of map 0 crashed (SIGSEGV in `Renderer3D::drawModelImpl`, reproduced on `main`
  without the telemetry hooks, so not caused by this feature). Crash capture wrote the record, the next launch sent it,
  the server grouped both crashes under one signature. `symbolize.py` against the unstripped build resolves the top
  frame to `render::mat4::operator*` called from `Renderer3D::drawModelImpl` (engine/render/Renderer3DModels.cpp).
  Software Vulkan: frame times are not performance evidence. Thermal state: no source on Linux desktop (`known: false`).
- `studio-*.png`: the Device Telemetry window (React, Studio UI v1) rendered by Chromium at 860 and 320 px with those
  server answers as the `studio.deviceTelemetry` result (native bridge stub in a scratch harness, not committed). Not a
  capture of native Studio: the Linux tree has no WebKitGTK build.
