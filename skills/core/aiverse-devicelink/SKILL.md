---
name: aiverse-devicelink
description: Connect any wireless device (BLE beacons, tags, wristbands, sensors, gateways) to an AIVERSE project through one vendor-neutral abstraction with data-driven profiles and deterministic room-level zones.
---
Use `aiverselib/devices/DeviceLink.h` (link `AIVERSE::lib_devicelink`; outside CMake compile `engine/data/Json.cpp` and `engine/core/Fixed.cpp`). The library has no I/O, clock or global state: the caller's transport (HTTP route, MQTT subscription, serial port, phone bridge) passes the upload body, the receiver ID and the transport time; the project owns the device registry, authority and persistence.

Pipeline: `ProfileSet::ingest(envelopeId, body, receiver, timeMs)` → envelope profile → `Sighting {address, receiver, rssi, timeMs, advertisement}` → vendor frame profiles, then built-in decoders (iBeacon, Eddystone UID/TLM, BTHome v2 unencrypted) → `Reading {device, address, receiver, format, profile, rssi, timeMs, values}`. Unknown advertisements still give a `presence` reading keyed `mac:<address>` so new devices can be discovered and registered. `heartRateMeasurement(bytes)` decodes the GATT 0x2A37 characteristic delivered by a phone or hub bridge.

Connect a new device without code: write a JSON profile.
- Envelope (`"kind":"envelope"`): paths to `items` (array, single object or `itemsKeyedByAddress` map), `address`, `rssi`, `advertisement` (hex), optional `time` with `timeUnit` ms | s | iso, `receiver` per entry or `batchReceiver` for the upload, `type` with `skipTypes`. Quoted numbers are accepted. Readings mode for apps and clouds (Apple Watch companion app, Wear OS): `device` path and `values` {kind: path} instead of address/advertisement; IDs become `<profile>:<id>`, no presence implied.
- Frame (`"kind":"frame"`): `match` manufacturer company ID or 16-bit service UUID plus optional hex `prefix`; optional hex `identity` bytes; `fields` with `kind` (presence, button, batteryPercent, batteryMillivolts, temperatureCenti, humidityCenti, heartRate, motion, fall, counter), `offset`, `size` 1..4, `endian`, `signed`, `mask`, `shift`, `scale`, `divisor`, `bias`, `skipZero`. Value = (raw >> shift & mask) * scale / divisor + bias.
Unknown keys are rejected. Shipped profiles live in `libraries/devices/profiles/` (generic bridge, app readings, Ruuvi Gateway and RuuviTag RAWv2 from the vendor documentation, a Minew gateway JSON draft whose field names must be confirmed against a captured upload before use).

Zones: `ZoneTracker` maps receivers to zones and switches a device's zone to the strongest smoothed receiver zone only after it leads by `hysteresisDb` for `dwellMs`; the first zone is taken at once; `expire(device, now)` reports a lost device after `staleMs`. Integer math: the same ordered input replays the same transitions; `snapshot()`/`restore()` let a stateless host persist the tracker between uploads. Room-level presence, not trilateration.

Rules: feed authoritative simulation only through the project's own command or event path (never raw sightings into ECS); keep vendor profiles as data; do not add a second BLE decoder elsewhere. Verify a vendor profile with a recorded capture before claiming support. Test: CTest `library_devicelink` (binary aiverse_library_devicelink_tests).

MCP: `devicelink_profile_check` (validate profiles, list IDs) and `devicelink_decode` (decode a captured upload with an envelope profile) — finish a vendor profile from a real capture before claiming support.
