# Haptic feedback

Vibration driven by physics and gameplay events, on gamepads (desktop and mobile), phones and the web.
Presentation only: haptics read copies that the existing owners already hand to presentation (physics
contact events, vehicle step telemetry, PHYSIS quake events, sim events, local player counters) and never
write simulation state, commands or checksums.

| Piece | Where |
|---|---|
| Effects, envelopes, motor mapping, waveforms, rules, settings, mixer (header-only, device-free) | `engine/platform/HapticsData.h` |
| Device system (`platform::haptics::system()`) and backend interface | `engine/platform/Haptics.h`, `engine/platform/haptics/HapticsCommon.cpp` |
| Event sources (physics contacts, vehicle telemetry, quake, player damage / shots) | `engine/platform/HapticSources.h` |
| Player preference in the InputFlow user profile | `engine/platform/EnhancedInputConfig.h` (`Profile::haptics`), `EnhancedInputUserProfiles.h` (`setHaptics`, `hapticSettings`) |
| Game data | `game.json` `"haptics"` |
| MCP / Studio | `haptics_get`, `haptics_validate`, `haptics_set`, `haptics_preview` (`apps/editor/core/HapticsOps.cpp`); Studio panel **Haptics** (Gameplay group) |
| Skill | `skills/ui/aiverse-haptics/SKILL.md` |

## Backends

| Platform | Gamepads | Phone |
|---|---|---|
| Windows | XInput `XInputSetState` (two motors), loaded at run time | — |
| Linux | evdev `FF_RUMBLE` on the event node beside `/dev/input/jsN` (needs write access; otherwise no device) | — |
| macOS | GameController `GCController.haptics` + Core Haptics, left / right handle engines as low / high motor (one engine when the pad has no handle localities) | — |
| iOS | same as macOS | Core Haptics on the Taptic Engine: continuous events with intensity and sharpness |
| Android | `InputDevice.getVibrator()` of the pad (one motor) | `Vibrator` + `VibrationEffect.createWaveform` (amplitude when the device supports it); `android.permission.VIBRATE` in the template manifest |
| Web | Gamepad `vibrationActuator.playEffect('dual-rumble')` (Chromium, Firefox) | `navigator.vibrate` on touch devices, on/off only: amplitude becomes pulse width |
| others / headless | no devices, every call is a no-op | |

Gamepad device indices are the `platform::gamepad()` slots 0..3; the phone is `kPhoneDevice` (4).
`Target::Auto` sends to the gamepads when one is connected, otherwise to the phone.

## Effects

An effect is a duration and an envelope of intensity (0..1) and sharpness (0 heavy / low motor .. 1 crisp /
high motor). Sharpness 0 drives only the low motor, 1 only the high motor, 0.5 both at full intensity.
Phones receive the whole envelope at once as a waveform (10 ms steps, equal steps merged); gamepads are
streamed: the mixer takes the strongest value per motor over all voices (up to 16, by priority) and
continuous channels, and the system sends a motor pair when it changes and every 0.1 s while it holds
(web and Linux effects time out after 250 ms, so a stopped game never leaves a pad buzzing).

Built-in library (usable by name without authoring): `tap`, `click`, `impact`, `heavy`, `explosion`,
`damage`, `fire`, `kerb`, `landing`, and flat shapes for continuous channels `road`, `skid`, `rumble`.

## game.json "haptics"

```json
"haptics": {
  "effects": {
    "thud": {"duration": 0.2, "keys": [[0, 1, 0.1], [0.05, 0.6], [0.2, 0]]},
    "buzz": {"duration": 0.1, "intensity": 0.6, "sharpness": 0.9}
  },
  "rules": [
    {"event": "hit", "effect": "thud", "who": "target", "magnitude": "fixed", "min": 0, "max": 40, "cooldown": 0.1},
    {"event": "physics.contact", "effect": "impact", "min": 1, "max": 12, "curve": 1.5, "cooldown": 0.06},
    {"event": "vehicle.road", "effect": "road", "min": 0.05, "max": 1.5, "continuous": true}
  ]
}
```

- `effects`: id -> `duration` (0.005..10 s) and either flat `intensity` / `sharpness` or `keys`
  `[time, intensity, sharpness?]` sorted by time inside the duration. Ids not listed come from the
  built-in library.
- `rules` (replaces the default rules when present): `event`, `effect`, magnitude range `min` / `max`
  -> 0..1, `curve` (exponent), `gain` (0..2), `threshold`, `cooldown` (s), `continuous` (the level of a
  channel held while the event keeps coming, instead of a one-shot), `target` (`auto`, `gamepad`, `phone`,
  `all`), `priority` (-100..100). For game sim events: `who` (`self`: the viewer's own action, `target`:
  the viewer's unit is the subject `a`, `any`: visible to the viewer) and `magnitude` (`one`, `value`,
  `fixed` = value / 65536, e.g. the damage of `hit`).
- Errors name the path (`haptics.rules[0].effect: unknown effect 'nope'`); a client with an invalid block
  logs it and uses the defaults.

### Events

| Event | Magnitude | Source |
|---|---|---|
| `physics.contact` | closing speed along the normal, m/s | `physicsContacts(scene, focus, out)` over `physics::Scene::contactBegins()` |
| `vehicle.road` (continuous) | mean spring compression rate of grounded wheels, m/s | `VehicleTracker::update(VehicleTelemetry, dt, out)` |
| `vehicle.kerb` | the strongest wheel's compression rate above `kerbRate` (0.4 m/s) | same |
| `vehicle.landing` | heave rate at touch-down after all wheels were airborne, m/s | same |
| `vehicle.surface` | speed when a grounded wheel changes surface id, m/s | same |
| `vehicle.skid` (continuous) | share of slipping / locked wheels x min(1, speed / 10 m/s) | same |
| `quake` (continuous) | `QuakeEvent` magnitude x linear falloff to the radius at the listener | `quakeMagnitude(q, tick, x, z, cellSize)` |
| `damage`, `weapon.fire` | health lost, shots fired by the local character | `PlayerTracker::update(health, shots, life, out)` |
| `explosion` | 0..1 | hosts |
| any sim event name (`hit`, `died`, `attack`, ...) | `magnitude` rule field | game client (`GameClient::hapticSimEvent`) |

Default rules cover the engine sources above (`physics.contact`, `vehicle.*`, `quake`, `damage`,
`weapon.fire`, `explosion`); sim events have no default rules, a game opts in.

## Native API

```cpp
#include "engine/platform/Haptics.h"
#include "engine/platform/HapticSources.h"
namespace hp = aiverse::platform::haptics;

hp::Config config;  std::string error;
if (!hp::parseConfig(manifest["haptics"], config, &error)) config = hp::defaultConfig();
hp::system().configure(config);
hp::system().setSettings(userProfiles.hapticSettings(0));        // InputFlow profile preference

std::vector<hp::SourceEvent> events;                              // every frame
hp::physicsContacts(scene, [&](physics::BodyHandle h) { return h == playerBody; }, events);
vehicleTracker.update(telemetry, dtSinceLastTick, events);        // when the tick advanced
for (auto& e : events) hp::system().trigger(e.event, e.magnitude);
hp::system().play("explosion", 0.8f);                             // direct one-shot
hp::system().update(dt);                                          // mix and drive the devices
```

Games built on `lib_feedback` (`libraries/include/aiverselib/gameplay/Feedback.h`) can route a
`FeedbackKind::Haptic` action to `system().play(effectId, magnitude / 1000.f)`.

Tests and tools replace the backend with `hp::detail::setBackend(&fake)`.

## Player setting

The preference (`enabled`, `strength` 0..2, `gamepad`, `phone`) is part of the InputFlow user profile
(`"haptics"` in the profile JSON; absent = defaults, files without it load and are written back without
it). `UserProfiles::setHaptics(user, settings)` saves it; a bindings reset keeps it. The FPS / actor client
shows it in the InputFlow settings window (F10). The RTS game client reads `<userData>/haptics.cfg` (the same
JSON object).

## Hosts wired in

- Game client (`apps/client/GameClient.cpp`): loads `game.json` `haptics` and `haptics.cfg`, routes sim
  events by name through the rules, updates every frame, stops on leaving a match.
- Actor / FPS client (`apps/actor/client.cpp`): local character damage and shots, the driven vehicle's
  telemetry with a local authority (a remote client has no telemetry), settings in the InputFlow window.

## Device acceptance probe

`AIVERSE_HAPTICS_PROBE=1` (Android: `adb shell setprop debug.aiverse.env0 AIVERSE_HAPTICS_PROBE=1` before
launch) makes the game client log the backend and the devices it sees (`haptics: probe ...`,
`haptics: device ...`) and play the built-in `explosion` on all of them once. Check the phone side with
`adb shell dumpsys vibrator_manager` (recent vibrations list the package).

## Tests

`haptics` (`tests/haptics_tests.cpp`: envelopes, motor mapping, waveforms, config / settings validation,
cooldowns, mixer, the device system against a fake backend, sources over the real `VehicleTelemetry` and
`QuakeEvent`), `library_enhanced_input_config` (profile round trip), `haptics_mcp`
(`tests/haptics_mcp.py`: the four ops through the built `aiversemcp`).
