---
name: aiverse-action-bots
description: Reuse AIVERSE action bot policies (melee spacing/attack timing/dodge-parry/lock-on, ranged aim/lead/burst/reload/overheat/cover, squad roles with formations, objective choice) whenever a project needs deterministic computer opponents for melee, ranged or team play.
---

# Action bots (package `action-bots`, legacy id)

Use when a project needs bot opponents for melee or ranged mechanics, squad/team roles or objective selection.
Whole-side economy/army decisions are `aiverse-bots-commander`; the command-driven single-agent bot is
`aiverse-bots-combatant`; all three may run in the same project. These policies are genre-independent and compose `combat-actions` and `weapon-policies`.

1. Read `docs/mechanics-packages.md` (action-bots section) and the catalog entry; inspect
   `libraries/include/aiverselib/bots/{MeleeBot,RangedBot,SquadRoles,ObjectivePolicy}.h` for exact behavior.
2. Responsibility: decisions only. `stepMeleeBot` returns `MeleeInput` (move wish, face yaw, attack request,
   dodge + direction, guard held, lock command); `stepRangedBot` returns `RangedInput` (view yaw/pitch, move wish,
   `FeedInput` fire/reload, chosen cover); `stepSquad` returns role orders with formation goals; `chooseObjective`
   returns an objective id + stance. Feed them through the SAME authorization path as player input
   (`stepMelee`/`stepDodge`/`stepGuard`/`stepLockOn`, `stepFeed`/`stepRecoil`, navigation, commands). Never let a bot
   write health, positions, ammo or cooldowns. Difficulty never changes stats.
3. Perception is owner-supplied: fill `PerceivedTarget` (position, velocity, guarding, vulnerable, `meleeThreat`
   from the visible attack phase) only from visibility-authorized senses; mark unseen targets `visible=false` or
   omit them. Cover candidates (`protectionMilli`, `reachable`) and `ObjectiveInfo` (owner, progress, allies/enemies)
   come from the owner's LOS/navigation/match state.
4. Determinism: Fixed math, integer ticks, one call per bot per tick (repeated/backwards ticks return nullopt
   without touching state). RNG only through the passed `Random&` (use `sim.rng()` or an RNG saved with the sim);
   draws happen only for aim error, misreads, dodge-vs-guard and openings with chances strictly inside (0,1000).
5. Data: optional `actionBots` section of `libraries/spec/gameplay.json` (lead uses `aimSolver`). Load with
   `readGameplaySettings`, then `bots/ActionBotConfig.h`: `meleeBotConfig`, `shooterBotConfig`, `squadConfig`,
   `objectiveWeights`, `botDifficulty`; check `actionBotSettingsErrors`. Presets: `difficultyPreset(0|1|2)`.
   Example: `examples/libraries/mechanics/bot-settings.json`. Edit the spec and run
   `python3 tools/libraries/generate_gameplay.py`; never hand-edit generated files.
6. Persist `MeleeBotState`, `RangedBotState`, `SquadState` with `genre::save/load` (record kinds 56..58, 59..63
   reserved) via `storeBytes/loadBytes` in their own NativeState keys; fold `actionBotHash` into the simulation
   checksum. Bind configs/attack sets/weapon definitions in the save envelope.
7. Example: `examples/native/libraries/ActionBotsConsumer.cpp` (`actionBotConsumerExample`). Tests:
   `tests/libraries/action_bots_tests.cpp` (`actionBots`: melee and hitscan bot-vs-bot duels with rerun hashes,
   mid-fight save/restore and difficulty outcomes). Run `python3 tools/libraries/catalog.py check`,
   `generate_gameplay.py --check`, `tests/libraries/run.py`, `native_consumer.py`.
   Not implied: navigation/pathing (feed role goals to navmesh or RTS move commands), match/objective rules,
   senses/LOS, sports/racing/card/turn bots, learning or Elo-rated strength.

Build selection: `AIVERSE::lib_action_bots` (depends on `AIVERSE::lib_combat_actions`, `AIVERSE::lib_weapon_policies`,
`AIVERSE::lib_configuration`, `AIVERSE::lib_stealth_senses`, `AIVERSE::lib_character_locomotion`,
`AIVERSE::lib_match_rules`, `AIVERSE::lib_narrative_graphs` (shared genre save records), `aiverse_engine`, `aiverse_world`); native OBJECT modules call
`aiverse_native_use_libraries(target action-bots)`. Only this header library and its declared dependencies are selected.
