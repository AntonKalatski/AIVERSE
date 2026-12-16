# ECS-only migration E4: native and Lua API on components and systems — stage plan (2026-12-16)

Audit findings 3.1 (NativeModule: ~25 virtual hooks taking `GameCore&`, module state in the untyped
`NativeState{map<string,int64>, map<string,vector<int64>>}`), 3.2 (Lua per-handler state outside components) and
3.3 (AIController virtual hierarchy). Target release 5.0.0 (API version `engine/core/ApiVersion.h`, owned by the
5.0 release thread). Saves and the native module API may break in 5.0 (user's choice of the full plan, 2026-12-14).

## What exists
- 29 native modules in the repository (examples, demos, genre samples, Bunker Wars AI, voxel sandbox, tests). They use
  `setup`, `tick`, `command`, `scriptCommand`, `liveConfig`, `inspectComponents`, `viewSnapshot`, `openLua`.
  None overrides the 15 gameplay hooks (`damage`, `unitDied`, `unitSpeed`, `allowSend`, `garrisonGrowth`,
  `upgradeOrder`, `assault`, `allowDefeat`, `filterCommand`, `sceneBodies`…); only the Lua twin adapter forwards them.
- Modules can already register persistent components / resources (`Simulation::registerPersistentComponent`) and
  add systems; `aiverse_native_sources_check` (E4.0) compiles every module source in the Linux build.
- Before E4.1: native tick ran as one undeclared system `nativeModules` after GameCore's systems.

## Stages
- E4.1 (done, see ecs-only-migration-e4-1.md) Every module tick is its own declared system `native.<id>`:
  `NativeModule::tickAccess()` (data set in the constructor, no new virtual) with `nativeOpsAccess(NativeOps)` for the
  GameCore operations; undeclared modules get the widest access; the access audit runs in lua_port_parity.
  `GameCore&` stays in the module API: GameCore holds no match data since E3.10, so it is a stateless service
  (rules, operations), allowed by the rule.
- E4.1b Typed module state (open choice put to the user: keep `NativeState` as the module's world resource, or typed
  components with reflection for saves / inspector / Lua twins). Until decided, `NativeStore` stays.
- E4.2 Gameplay hooks become data that module systems write and engine systems read (saved, hashed components;
  written in a module's setup take effect at once, written in its tick from the next tick). Lua twins write the same
  data. Design:
  - kHookSpeed -> `SpeedModifier{add, mul}` on the unit, read by `GameCore::stat` for Speed.
  - kHookSend -> `SendGate{refuseIncoming, refuseOutgoing}` on a structure, read by `canSend` / send command / bots.
  - kHookDamage -> `DamageTaken{mul}` on the target, read by `dealDamage` (0 = immune, no hit).
  - kHookDeath, kHookAssault -> the events already emitted (`kEvDied`; silent removals get their own event;
    `kEvAssault`), read in the module's tick.
  - kHookDefeat -> `DefeatGuard` on the side entity, read by match modes and the Lua `defeat`.
  - kNativeHookGarrison -> `GarrisonGrowthMod{rate, cap}` on the structure (rate replaces the default factor:
    1 owned / 0 neutral; cap >= 0 replaces the maximum).
  - kNativeHookUpgrade -> `UpgradeModifier{cost, time, replaceType, refuse}` on the structure.
  - kNativeHookCommand (filterCommand) -> E4.2b (done): the command phase runs as the declared system `commands`
    (`Simulation::setCommandAccess`); the filter stays a module function called inside that system.
  - kHookScene -> presentation entities with E7.
- E4.3 Lua: per-entity state of handlers moves to `ScriptData` components, timers and "inside area" sets to
  components; scripts change the world only through the script systems (finding 3.2).
  - E4.3a (done): system `scripts.flush` writes `state` and entity tables into ScriptStore / ScriptData every tick.
  - E4.3b: timers -> entities with a timer component, command cooldowns -> seat component; area "inside" sets move
    onto area entities with E5.
- E4.4 AI controllers: `AIController` / `AIControllerConfig` hierarchy → controller kind as data (config resource)
  plus one system per kind (finding 3.3).
- E4.5 Port every module (29) and Bunker Wars; docs/native-modules.md, skills, examples, MCP/Studio surfaces; ratchet
  `virtual_sim` / `component_object` debt down.

Each stage lands as its own squash with Linux full build + CTest + aiverse_studio, then the Mac gate.
