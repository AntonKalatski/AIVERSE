# ECS-only migration E4.1: each native module tick is a declared system (2026-12-16)

Branch `claude/project-thread-pmoarn`, stage commit `e9e63bac`. Plan: `ecs-only-migration-e4-plan.md`.

## What changed
- `engine/game/Native.cpp` `NativeModules::load`: one system `native.<id>` per module, in rules.json order, instead
  of the single undeclared `nativeModules` (`NativeModules::tick` removed). `Simulation::step` flushes the world
  after each system, so the order of work and the flushes between modules are unchanged.
- `engine/game/Native.h`: `NativeModule::tickAccess()` returns the protected member `tickAccess_`
  (`std::optional<SystemAccess>`) that a module sets in its constructor. Not a virtual: the `virtual_sim` ratchet
  must not grow. The host adds the `NativeStore` write, ordered effects and the name. No declaration =
  `nativeOpsAccess(NativeOps::All)` (widest access; the system is serialized with everything).
- `NativeOps` (`None`, `Match`, `Economy`, `Units`, `World`, `All`) and `nativeOpsAccess(NativeOps)` (Native.cpp):
  `Match` = PlayerInfo write, PlayerRoster read, GameState write; `Economy` = PlayerEconomy write, SideRoster read;
  `Units` = Unit/Owner/Transform read; `World` = union of `coreSystemAccess` of orders, scripts, triggers, weapons,
  projectiles and death. Sets measured with `AIVERSE_ECS_ACCESS_DISCOVERY` over aiverse_tests + CTest
  (`tools/ecs/declare_access.py ... --system native.<id>`).
- `engine/sim/SystemAccess.h`: `SystemAccess::include(other)` merges declarations.
- `engine/game/NativeLua.cpp`: the Lua twin copies the C++ module's declaration in its constructor.
- Declarations: genre samples (8, and the generator `tools/genres/create_samples.py`), demos (order-upgrade,
  campaign-encounter, fog-memory), examples (income, libraries), test modules (region lifecycle, ECS persistence,
  script-command probe, modes hook probe). LivePatch-generated modules (`tools/agent_bridge/native_module.py`,
  tests/livepatch/generated) stay undeclared: their tick is agent-written, so they run with `NativeOps::All`.
- `tests/lua_port_parity_test.cpp`: every ported genre/demo project and seed runs with `setAccessAudit(true)`; any
  undeclared write (GameCore system or module) fails the test.
- `tools/ecs/ecs_debt.json` lowered: Native.cpp undeclared system gone (322 -> 321).
- Docs: `docs/native-modules.md` (API and execution order), `docs/agents/ecs.md`, `docs/agents/ecs-only-audit.md`.

## Evidence (Linux container, build-rel, full rebuild 1190 steps, build_rc=0)
- `aiverse_lua_port_parity_test --expect tests/lua_port/baseline.txt`: PASS, 33 outcomes, no access violations.
- CTest (`-E "vulkan|gles|metal|net_tests"`): 958/959; the one failure is `skill_audit` (main's genesis skill names
  a missing path `plugins/genesis/src/*.cpp`, not this work).
- aiverse_tests with the declarations: 280061 checks, 0 failed (also 280061/0 in the discovery run before them).
- aiverse_studio built from the squash tree (see landing commit).

## Next
- E4.1b typed module state: waiting for the user's choice (NativeState as the module's world resource vs typed
  components with reflection).
- E4.2 hooks -> data and events (plan file).
