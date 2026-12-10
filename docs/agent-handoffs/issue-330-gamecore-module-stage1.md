# Issue #330 — stage 1: optional progression module

Base 466bbd7bf0fe588d9d35eb63d0cc07d2167d19e2. User requested completing all remaining issues. Start with a bounded independent GameCore system before larger Actor/ComputerPlayer/scripting gates: the latter have save/controller/standard Lua dependencies that need separation, not a blanket no-op.

Reuse existing aiverse_game_module CMake policy; full progression is the default, packaged OFF compiles an inactive adapter. Preserve command consumption, no-op stat/damage hooks, inactive queries, exact Lua table keys and view/sim action restrictions; reject progression rules when module absent. Packager recognizes progression in composed rules and map overrides; malformed non-null blocks conservatively keep the real parser. Missing engineModules resets optional simulation CMake flags to historical ON in reused build trees. No genre-based code split. No change to full progression implementation.

Add focused data evidence and stub compilation plus actual Emscripten full-client link and smoke in OFF mode. Tests not yet executed here. Still needed: inactive native/full parity of simulation hashes and Lua behavior, real WASM size comparison, additional optional systems and integrated CI. Do not close #330 at this stage.
