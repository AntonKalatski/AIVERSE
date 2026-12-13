---
name: aiverse-lua-gameplay
description: Gameplay in AIVERSE is C++ (project native modules); Lua only for UI logic and LivePatch previews. Port existing simulation Lua to a native module, keep the outcome identical, and audit projects with lua_policy.py.
---

# Gameplay logic: C++, not Lua

Owner rule (2026-12-05): **gameplay logic is C++ through the native API; Lua is allowed only for UI logic.**
Order of preference for a mechanic: data blocks (`rules_schema`, engine and `AIVERSE::libraries` mechanics) ->
project C++ module in `native/` (`docs/native-modules.md`). Never add new simulation Lua (`rules.json` / map
`"scripts"`). Lua stays for `ui/` scripts, view scripts that present events, LivePatch previews that are never
persisted (`docs/livepatch.md`) and Debug-only Lua twins of C++ modules (`native/<module>/<id>.twin.lua`, LivePatch
Stage 39): a duplicate kept equal to the C++ by a per-tick parity check, so paused phones can preview logic edits
through `lua:<id>`. A twin is never loaded by `"scripts"` and never replaces the C++. The rule and its one exemption (`tests/checksums/games/lua_lab`, the fixture of the
Lua API that remains): `docs/lua-coverage.md`.

## New gameplay
1. Module: `native/CMakeLists.txt` with `aiverse_native_module(ID ... VERSION 1 ENTRY ... SOURCES ...)`, listed in
   `rules.json` `"nativeModules"` (`docs/native-modules.md` Quick start; scaffold: `skills/core/aiverse-native-scaffold`).
2. Player commands with a button / hotkey / map click / HUD `send`: rules `"commands"` with `"native": "<module id>"`,
   handled by `NativeModule::scriptCommand` (arguments via `scriptArgIndex`).
3. Actions: `GameCore::unitsOf`, `orderUnits`, `declareVictory`, `setVar`, `addBuff`, `transformUnit`,
   `setUnitOwner`, `postMessage`, `applyCommand`; events from `sim.events()` in `tick`. State only in `NativeState`
   (or registered persistent components): Fixed / integer math, `sim.rng()`, stable order.
4. Build a host with the project's modules (`native_status`, `native_build`, Studio **Build -> Project C++ modules**);
   generic hosts report `missing_native_modules` with `reportMissingNativeModules: true`.

## Porting a project's simulation Lua
1. Baseline first: run the Lua version headless with fixed seeds, bots and scripted commands; record winner, end
   tick and a gameplay digest (harness: `tests/lua_port_parity_test.cpp`).
2. Port each handler; keep the Lua order inside a tick (`every` before events, events in emission order;
   `on_start` = a started flag; `game.after` = a stored tick).
3. Replace `"scripts"` with `"nativeModules"`, add `"native"` to the rules commands, delete the Lua.
4. Rerun the harness: same outcome (the full `Simulation::checksum` differs by design: ScriptStore vs NativeStore).
   Save/restore mid-match must continue identically.
5. `python3 tools/agent_bridge/lua_policy.py <project>`: no errors.

Runtime library: none. Workflow over the native module API, the headless harness and the policy audit.
