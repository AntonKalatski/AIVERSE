# ECS-only migration E3.4 — arsenal, field operations and raids leave GameCore (2026-12-15)

Branch `claude/project-thread-pmoarn`. Plan: `docs/agents/ecs-only-audit.md` (stage E3: split GameCore).

## What changed
- `engine/game/Arsenal.*`, `FieldOps.*`, `Raid.*` + `RaidQueries.cpp`: classes removed; rules/config are resources
  (`ArsenalRules`, `FieldOpsRules`, `RaidRules`), state stays in the existing store resources and components; methods
  are free functions, private helpers file-static. Functions needing other GameCore subsystems take `GameHost&`.
- Disabled stubs `engine/game/disabled/Arsenal.cpp`, `Raid.cpp` follow (syntax-checked with the aiverse_game flags).
- `GameCore.h/.cpp`, `Save.cpp`, `GameHost.h`, `Combat.cpp`, `Economy.cpp`, `Units.cpp`, `DirectControl.cpp`,
  `ComputerPlayer.cpp`, `Commerce.cpp`, `ServiceCustody.h`, `RaidApi.cpp`, `RaidBot.cpp`, `GameView.cpp`, clients
  (`ClientUi`, `ClientDirectControl`, `ClientCommerce`, `GameClientInput`), headless, editor `RaidOps.cpp`, tests.
- Save layout and state hash unchanged.

## Found, not changed
`commerceAct` / `commerceRefusal` Purchase of a weapon index the arsenal hands by the weapon slot
(`hands[slot].ammo[slot]`, the inner `slot` shadows the player slot): pre-existing, behaviour kept; worth a fix
with a test by the commerce owner.

## Evidence (Linux container, build-rel)
- `aiverse_tests`: 280057 checks, 0 failures (arsenal 63/0, fieldops 65/0, raid 65/0, commerce 88/0).
- `tools/ecs/check_ecs.py --lower`: debt 374 → 371.
- Full build + CTest: see the landing commit message.

## Next
E3.5: Progression (runtime configs → resource), Encounters, Environment, GridFields, Traffic, Driving, DirectControl.
