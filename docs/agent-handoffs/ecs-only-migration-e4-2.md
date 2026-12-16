# ECS-only migration E4.2: native gameplay hooks become data and events (2026-12-16)

Branch `claude/project-thread-pmoarn`. Plan: `ecs-only-migration-e4-plan.md`.

## What changed
- `engine/game/Components.h`: `SpeedModifier{add, mul}`, `SendGate{refuseIncoming, refuseOutgoing}`,
  `DamageTaken{mul}`, `DefeatGuard{on}` (on a seat entity), `GarrisonGrowthMod{rate, cap}`,
  `UpgradeModifier{cost, time, replaceType, refuse}`; event `kEvRemoved` (silent removal, Lua name `removed`).
- Readers: `GameCore::stat` (Speed), `canSend` (also covers the send command and hypnosis, whose own hook checks were
  duplicates), `dealDamage` (before mitigation; 0 = no hit), `defeatAllowed` (match modes, Lua `defeat`), garrison
  growth in Economy.cpp (same arithmetic as the hook path when the component is present), upgrade orders in
  GameCore.cpp. The death system emits `kEvRemoved` for silent removals; assaults already emitted `kEvAssault`.
- `NativeModule`: retired `unitSpeed`, `allowSend`, `damage`, `unitDied`, `assault`, `allowDefeat`,
  `garrisonGrowth`, `upgradeOrder` and their `NativeHook` bits; kept `kNativeHookCommand` (`filterCommand`, E4.2b)
  and `kHookScene` (`sceneBodies`, presentation, E7). Lua twins: retired hook functions are refused with the component
  to write instead (`kRetiredFns` in NativeLua.cpp).
- Saves: the six pools are appended to `Save.cpp` kPools; save version 18, written only while one is used
  (`usesGameplayData`, `GameCore::minimumSaveVersion`); older saves load with `kPoolsBefore18`. Hash section
  `game.gameplayData` only when used (other games keep their checksums).
- Lua API (`ScriptApi.cpp`): `game.set_speed_modifier`, `set_send_gate`, `set_damage_taken`, `set_defeat_guard`,
  `set_garrison_growth`, `set_upgrade_modifier` (docs/scripting.md en/ru).
- Studio inspector (`apps/editor/core/WorldInspect.cpp`) describes the six components.
- `GameCoreAccess.cpp`: reads of the new components (measured with discovery, plus by hand where test runs had none
  of that data).
- Tests: `native_gameplay_data_replaces_hooks` (tests_env.inc: every datum, events, determinism, refused twin hook),
  `native_hooks_command_garrison_upgrade_cast` (tests_modes.inc: data written in setup, save/load v18 round trip).
- ECS debt 321 -> 313 (Native.h virtuals). Docs: native-modules.md (Gameplay data), livepatch.md, ecs.md, audit table.

## Evidence (Linux container, build-rel)
- Full build (973 steps) build_rc=0; aiverse_tests 280063 checks, 0 failed (after the inspector / test fixes; the
  first run found 3 failures: the inspector did not describe the new pools, and an assumption about kEvRemoved).
- CTest after the fixes: 958/959; the one failure is skill_audit (main's genesis skill path, not this work).
- lua_port_parity 33/33 with the access audit, baseline digests unchanged.

## Next
- E4.2b: command phase as declared systems (CommandQueue resource, module filter systems, apply system).
- E4.1b typed module state: waiting for the user's choice.
