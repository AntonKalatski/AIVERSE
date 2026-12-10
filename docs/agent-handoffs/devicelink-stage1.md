# DeviceLink · stage 1 · library · 2026-12-05

Owner: libraries. Branch `feature/devicelink-dec05` from main cb46ecf7. Roadmap `network/devicelink` in-progress,
feature policy entry, manifest `docs/features/devicelink.json`.

## Why

Owner request (Hospital SDK): connect any wristband, tag, sensor or gateway, Minew being one vendor among others.
The reusable part (decoding, profiles, zones) belongs in the engine libraries; device registries, people binding
and authority stay in the consuming project (Hospital SDK). Search before implementing: no BLE/iBeacon/MQTT/
gateway decoder exists in engine, libraries or tools.

## Architecture / API

`libraries/include/aiverselib/devices/` (namespace `aiverse::lib::devices`, target `AIVERSE::lib_devicelink`):
- `Frames.h`: AD structure parser, iBeacon, Eddystone UID/TLM, BTHome v2 (unencrypted, known object IDs, stops
  at unknown), GATT Heart Rate Measurement, `Kind` with fixed units.
- `Profiles.h`: JSON frame profiles (manufacturer/service match, prefix, identity bytes, fields with
  offset/size/endian/sign/mask/shift/scale/divisor/bias) and envelope profiles (paths to items, address, rssi,
  advertisement, time ms|s|iso, receiver per entry or per batch, address-keyed maps, quoted numbers, type filter).
  Unknown keys rejected.
- `Zones.h`: `ZoneTracker` — integer EMA per receiver, hysteresis, dwell, stale → lost; replay-identical.
- `DeviceLink.h`: `ProfileSet` (load, decode, ingest) and `Reading`.
- Profiles `libraries/devices/profiles/`: generic bridge, Ruuvi Gateway HTTP and RuuviTag RAWv2 (vendor
  documentation), Minew gateway JSON **draft** (field names unconfirmed — needs a captured upload).

## Tests (real)

Linux container, this branch: `g++` and `clang++` with `-Wall -Wextra -Werror -pedantic`, plus ASan/UBSan build:
`devicelink_tests libraries/devices/profiles` passed. Standalone `tests/libraries` CMake project: `ctest -R
library_devicelink` 1/1 passed. `tools/libraries/catalog.py check` (164 entries) and `tools/skills/catalog.py
check` (312 skills) passed. Not run: root CMake configure, macOS/Windows/Android/HTML5, Mac quick gate.

## Risks

Minew envelope is a draft until a capture exists. Address-rotating devices (phones) need an identity frame or a
bridge. Room-level zones only. Allocation per reading; no benchmark yet.

## Next

Stage 2: MCP `devicelink_profile_check` / `devicelink_decode` and Studio profile tester; Hospital SDK consumer
(device registry, bridge, zones → `rtls.zone`); hardware captures on the H08 bench; Mac job.
