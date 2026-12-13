---
name: aiverse-ecs-weapon-launch
description: Assemble genre-independent ECS weapon launch, deferred projectile spawn, flight, collision, damage and effects for FPS, RTS, vehicles, RPGs and native projects.
---

# Universal ECS weapon launch pipeline

Read `AGENTS.md`, `docs/ecs-mechanic-composition.md`,
`skills/gameplay/aiverse-ecs-projectile-systems/SKILL.md`, and
`skills/gameplay/aiverse-ecs-impact-damage/SKILL.md`.

1. Include `"engine/mechanics/EcsWeaponLaunchSystems.h"`.
   Components: `WeaponParametersComponent` (Fixed muzzle speed, gravity,
   radius, shot lifetime, interval, damage), `WeaponStateComponent` (ammo,
   cooldown), `FireIntentComponent` (one-tick fire request, origin, direction)
   and singleton `ProjectileSpawnQueue`.
2. **Do not put shooting inside a genre module.** Use
   `addWeaponLaunchSystem` and `addProjectileSpawnSystem` for all weapon
   owners: players, structures, vehicles, turrets, drones, monsters or spells.
   Configure different projectile trajectories/health effects through data.
3. Register system barriers in the correct order:
   `WeaponLaunch -> ProjectileSpawn -> ProjectileFlight -> DamageResolution`.
   The launch stage collects spawn commands while iterating the weapon pool;
   actual Entity creation happens in the next dedicated system.
   Flight processes hits in canonical dense order and queues damage;
   damage resolves in its own ordered stage.
4. The native game should map input, AI decisions or triggers to
   `FireIntentComponent.requested` and set its origin/direction.
   A request is consumed once. With a positive `WeaponParametersComponent.firePeriod`
   (seconds), it authorizes up to 32 accepted shots in this tick as allowed by
   fractional cooldown and ammo. Reissue intent every tick for held fire.
   Zero period keeps the integer `fireInterval` contract. Keep configuration
   immutable during a match; save/hash `WeaponStateComponent.remainingCooldown`
   for fractional weapons, and keep `nextFireTick` for integer weapons.
   Add magazine/reload, aim, team/friendly-fire
   filtering, spread and guided missiles as **optional components/systems**,
   not hardcoded `if (genre == FPS)` branches.
5. Keep all gameplay state in ECS and serialize it, including the spawn
   sequence counter and pending command queues. Consume RNG only at
   canonical commit stages, never from worker scheduling order.
6. Public link target: `AIVERSE::lib_ecs_weapon_launch` from the native
   project. This depends on `AIVERSE::lib_ecs_impact_damage`, the shared
   projectile flight policy and collision-world APIs.
7. Verification: `ecs_cross_host_weapon_pipeline_test` must pass for
   shooter/artillery hosts with identical checksum, ammo, spawn ID, impact,
   hitpoints, COW snapshot and replay. Also run the individual projectile
   flight/damage tests and relevant legacy RTS/FPS tests.
8. Existing RTS/FPS combat modules **do not automatically use** these
   systems. Move only one behavior at a time, compare authoritative
   simulation/replay and published save/network formats, and retain legacy
   adapters until parity is proved. Document every migration commit.

Fitted arc: the existing `engine/sim/ProjectileProgram.h` exposes
`fitTargetArc`, `arcOffset`, and `targetArcStep`. In targeted GameCore
author `flight.arc`, `arcHeight` / `arcHeightPerDistance` and optional
`homing`. Reuse the existing swept impact pipeline and local surface frame.
Do not claim direction-only ActorModule or generic launch integration for
target-fitted arcs; they use their existing ballistic policy.

Multishot: `engine/mechanics/MultiTargetSelection.h` exposes bounded,
deterministic nearest-distinct candidate selection. The targeted GameCore
adapter accepts `extraTargets` (0–16), `extraTargetTags` and
`extraIgnoreTags`, then uses the existing shot/impact pipeline for each
secondary. One accepted attack spends cooldown once. Do not duplicate
damage or launch ownership; use the selection helper with your host's
eligibility policy. Native ECS/free-fire adapters still need integration.

Attack timing: `engine/mechanics/AttackTiming.h` provides the shared per-slot
`AttackTimingState` and pure begin/advance/cancel/release policy. The targeted
GameCore adapter supports weapon `windup` and `backswing`, and emits
`attack_start`, `attack` (release), `attack_cancelled` and
`attack_recovery_end`. The generic ECS launch adapter still needs explicit
integration; do not advertise phased firing there yet. Persist/hash phase state
in the owning host. See docs/game-format.md.

For each new mechanic repeat:
**ECS components + independent configurable systems + reusable policies +
canonical events + native-project API + cross-genre rollback tests.**
