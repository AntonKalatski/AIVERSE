# livepatch-lua-logic — Stage 1 handoff (Lua twin runtime and lua:<id>)

Owner: livepatch. Owner decision 2026-12-12: every C++ module may keep a Debug-only Lua twin (full duplicate), kept
equal to the C++ by a per-tick parity check; C++ stays the source of truth.
Branch: claude/project-thread-mbs81z (from main afe606c28; not part of 3.3.0). Stage commit: 30cf49547db26c716b6fb3aecc8700bb076e0c14.

Architecture/API:
- engine/game/NativeLua.{h,cpp}: makeLuaTwin(base, id, source) wraps the active C++ instance; twin hook functions
  replace C++ hooks, everything else delegates to C++. Own script::Vm in Sim mode with the `game` table and the
  state proxy `s` (s.v values, s.a arrays). Top level without world API; frozen globals; per-call budget; runtime
  errors counted (NativeModules::luaTwinErrors) and deterministic.
- engine/game/Native.{h,cpp}: live data target lua:<id> (payload = twin source or "static"), exclusive with code:<id>;
  relink() keeps Entry::instance = twin or active C++ version. Not registered with AIVERSE_GAME_NO_USER_SCRIPTS.
- Bridge: store.py/carry_over.py accept native/<module>/<id>.twin.lua only with a C++ file of the same module folder;
  lua_policy.py reports twins as notes.
- Docs: docs/livepatch.md Stage 39, docs/native-modules.md "Lua twins" and owner rule; skills aiverse-lua-gameplay,
  aiverse-hot-reload. Roadmap item livepatch-lua-twins (in-progress) in docs/devlog/systems.json.

Tests (Linux x86_64, clang, Debug, Ninja; real runs):
- aiverse_livepatch_lua_twin_tests: livepatch_lua_twin: ok (300-tick state parity C++ vs twin; edited twin vs
  rebuilt C++ v2; refusals; rollback; replay; save state; static; frozen globals; deterministic errors).
- aiverse_livepatch_native_tests ok, aiverse_livepatch_relaunch_tests all checks passed, aiverse_livepatch_logic_tests ok.
- python3 -m pytest tests/agent_bridge: 42 passed.
- NOT RUN: Mac quick gate, livepatch_hot, device runs, full ctest.

Risks: twin upvalue (file-local) mutation is not detected (globals are); twin must declare only hooks the C++
declares; Lua API coverage of GameCore actions limits which modules can be twinned exactly.

Next: Stage 2 — headless project parity runner (every module with a twin, CI), twin skeleton from native_module.py;
Stage 3 — MARKUP "Edit logic in Lua" entry point, task text with twin sources, E2E on Linux, then Android device.

## Stage 2 handoff (project parity runner and generator)

Stage commit: 74a858b1c2b56448bd044fe2765bdfadbc526176.
- engine/livepatch/LuaTwinParity.h; aiverse_headless --lua-twin-parity; native_module.py twin output (--twin-tick);
  twin.resource_name/type_name; examples/native/income/income.twin.lua; twin carry-over at the native/ root.
- Tests (Linux x86_64, clang, Debug; real runs): livepatch_lua_twin ok (now also the runner, findLuaTwins);
  tests/agent_bridge 43 passed; aiverse_headless built with -DAIVERSE_CONTENT_DIR=<skirmish copy + native income>:
  --lua-twin-parity ok for 2400 ticks (seed 3) and 6000 ticks (seeds 1, 7); a twin giving one more gold:
  ok=false, firstDivergence 1.
- NOT RUN: Mac quick gate, CI job per project, device.
- Next: Stage 3 — MARKUP "Edit logic in Lua" entry point and agent task text with twin sources; Linux E2E with
  run_bridge.py and e2e_agent.py --kind Logic --target lua:<id>; then Android (Galaxy A05s) through the Mac job.

## Stage 3 handoff (MARKUP and end-to-end check)

Stage commit: 77cb153f1bde39dc84e22f20f0fac7149411c143.
- MarkupDebugHost task text + Authority::logicContext; GameClient::livePatchLogicContext; lua: proposal label.
- Build: AiverseGame Debug (Linux, clang, Ninja) with AIVERSE_BRIDGE_ORIGIN/BUILD/PROJECT, AIVERSE_CONTENT_DIR = a
  skirmish copy with native income + twin, no AIVERSE_NATIVE_HOT_RELOAD. The game process must run without the
  container's HTTPS proxy variables or the bridge is unreachable.
- E2E (real run): [markup-e2e] steps 1-12 passed (pair, mark, send, proposal Logic / lua:income, preview verified,
  accept, receipt recorded, resume); e2e_agent --target-from-task lua:income found the target in the task text;
  receipt status accepted. After Resume gold 6160 -> 8210 in 41 game seconds (x10 income).
- NOT RUN: Mac quick gate, Android/iOS device, CI job per project.
- Next: Mac quick gate on the merged tree; Android A05s run through the Mac job with the same e2e_agent command;
  CI job building a project with modules and running aiverse_headless --lua-twin-parity --require-twins.
