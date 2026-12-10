# DeviceLink · connect any wireless device

DeviceLink is a header-only library (`AIVERSE::lib_devicelink`, `aiverselib/devices/DeviceLink.h`) that turns
uploads from Bluetooth LE gateways, scanners and phone bridges into normalized readings, and readings into
room-level zones. It is vendor-neutral: standard formats are built in, every vendor-specific format is a JSON
profile. It has no I/O, clock or global state; projects own transport, registry, authority and storage.

```
transport (HTTP / MQTT / serial / phone)  ->  envelope profile  ->  Sighting{address, receiver, rssi, time, advertisement}
advertisement -> vendor frame profiles -> iBeacon | Eddystone UID/TLM | BTHome v2 -> Reading{device, values}
Reading (presence) -> ZoneTracker (receiver -> zone, hysteresis, dwell, stale) -> ZoneChange
```

## Readings

`Kind`: presence, button, batteryPercent, batteryMillivolts, temperatureCenti, humidityCenti, heartRate, motion,
fall, counter. Units are fixed so drivers agree. A frame with an identity (iBeacon UUID/major/minor, Eddystone
namespace/instance, profile identity bytes) gives a stable device ID; otherwise the device is `mac:<address>`.
Phones and some tags rotate their address; give such devices an identity frame or pair them through a bridge.

## Profiles

See [the skill](../skills/core/aiverse-devicelink/SKILL.md) for every key. Shipped in `libraries/devices/profiles/`:

| Profile | Kind | Source |
|---|---|---|
| `generic-json` | envelope | AIVERSE bridge format: array of `mac`, `rssi`, `rawData`, `timestamp` (ms), `gateway` |
| `ruuvi-gateway-http` | envelope | Ruuvi Gateway firmware documentation (time-stamped HTTP/MQTT format) |
| `ruuvi-rawv2` | frame | RuuviTag data format 5; test vector from the Ruuvi documentation |
| `app` | envelope (readings) | Watch or phone app and vendor clouds: stable `device` ID and measured values, e.g. Apple Watch through a companion app |
| `minew-gateway-json` | envelope | **Draft.** Field names not confirmed; capture one upload from the gateway and adjust before use |

To add a device: record one real upload, write the envelope profile (where the address, signal, advertisement
and time are), then a frame profile for any vendor data (offsets, sizes, scale), and add the capture as a test
vector. No code change is needed unless the gateway uses a binary upload format.

## Ready readings

Devices a gateway cannot hear (Apple Watch through a companion app, Wear OS, vendor clouds) post already
measured values. An envelope in readings mode names `device` (stable ID, becomes `<profile>:<id>`) and `values`
(kind → path) instead of address and advertisement. No presence is implied; room presence comes from a tag or the
phone's own beacon ranging.

## Zones

`ZoneTracker` maps receivers to zones. The first zone of a device is taken at once; a switch needs the new zone to
lead by `hysteresisDb` for `dwellMs`; a device heard by no fresh receiver for `staleMs` is lost. Integer math, so
replaying the same ordered sightings reproduces the same transitions. This is "which room", not trilateration.

## MCP

`devicelink_profile_check {profiles?, shipped?}` validates profiles and lists their IDs; `devicelink_decode {envelope,
body, receiver?, timeMs?, profiles?}` decodes one captured upload. Use them to finish a vendor profile from a capture.

## Status

Stage 1: library and Linux unit tests (`library_devicelink`). Not yet: Mac/Windows runs, MCP and Studio profile
tester, consumer integration (Hospital SDK device registry), hardware captures.
