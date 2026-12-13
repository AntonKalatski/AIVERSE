---
name: aiverse-ecs-reactive-targets
description: Add ECS reactive targets to any AIVERSE project - hinged plates that knock down, spin or wobble depending on where an instant hit lands, ring scoring, timed reset, a tool picked up at its stand and returned when the holder leaves the zone, gated through the shared hitscan, ammo, reload and cadence components.
---

# Reactive targets and station-held tools

Include `"engine/mechanics/EcsReactiveTargets.h"`; link `AIVERSE::lib_ecs_reactive_targets`
(native projects: `aiverse_native_use_libraries(your_target ecs-reactive-targets)`).
Nothing here is genre code: a training range, a carnival stall, a puzzle of switches or a
tutorial all use the same components.

## Compose

1. `addReactiveRangeSystems(sim, "range")` once in `GameModule::setup`. It registers, in order:
   `range.gate` (station pickup/put-back/auto-return, reload request, trigger gate, ammo and
   cadence through the shared `WeaponStateComponent`, `WeaponReloadComponent`, `stepWeaponReload`
   and `commitAcceptedShot`), `range.candidates`, `range.hitscan` (the shared
   `addHitscanResolutionSystem`) and `range.targets` (plate motion).
2. Targets: one Entity each with `ReactiveTargetComponent{base, width, height, ...}` in a frame
   where plates face -Z. Hits above `knockHeight` knock the plate down (`Falling` -> `Down`, rises
   after `resetTicks`), hits beyond `spinEdge` of the half width spin it on its post, lower hits
   wobble it. Down/falling plates are not hittable: rays pass to whatever is behind.
3. Shooter: `RangeStationInputComponent`, `StationItemComponent{stand, pickupRadius, zoneMin,
   zoneMax}`, `WeaponStateComponent{ammo}`, `WeaponReloadComponent{reserve, magazineCapacity,
   durationTicks}` and optionally `WeaponParametersComponent::fireInterval`.
4. Every tick before `sim.step()` write the input: holder (feet), ray origin/delta, the host's
   obstruction as `maximumFraction` (walls, backstop), and one-shot `use`/`trigger`/`reload`.
   Shots fire only while the tool is held inside its zone (`stationFireAllowed`).
5. After the step read `ReactiveRangeSession::events` (this tick: fired / dry / hit, target,
   point, plate-local hit, score, reaction) for sounds, VFX, hit markers and score boards, and
   the plate angles (`pitch`, `yaw`) for drawing. `reactiveShotSpread(shotId, seed)` gives a
   deterministic spread pair for the host's ray.

## Rules

- Fixed-point only; the host converts rays into the range frame and draws from component state.
- Do not add a second ammo/reload model: reuse the timed-mechanics components.
- Tests: `ecs_reactive_targets_test` (hits by zone, scoring, reset after delay, no fire outside
  the zone or without the tool, dry fire, reload, cadence, obstruction, determinism).
