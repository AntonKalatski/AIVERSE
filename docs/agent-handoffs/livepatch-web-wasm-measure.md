# LivePatch Stage 37 measured — web side modules (2026-12-13)

Branch claude/project-thread-ico1sy, tested at 8d54132d (on main ffce6e20). Owner: LivePatch / Studio.

- Paths: tools/agent_bridge/web_side_module_probe.sh, docs/livepatch.md ("Stage 37 measured"), docs/devlog/systems.json,
  docs/devlog/entries/2026-12-13-livepatch-web-wasm.json, docs/features/aiverse-livepatch.json.
- Real runs (Linux, emsdk 6.0.13, Debug, skirmish): `web_side_module_probe.sh` printed `livepatch_hot: ok` (desktop
  hot reload test linked with -sMAIN_MODULE=1, pulse v2 as -sSIDE_MODULE=1, run in node) and index.wasm sizes
  static 641.6 MB / stripped 60.2 MB, dynamic 689.5 MB / 81.0 MB; index.js 0.40 / 1.15 MB. platform/web/smoke.mjs with
  AIVERSE_SMOKE_REQUIRE_MATCH=1 passed for both builds in headless Chromium.
- Also on Linux Debug: ctest audio_sound_gen_core, livepatch_sound_gen, livepatch_lua_twin passed (3/3).
- Roadmap: sound-generation, livepatch-lua-twins, both forma-modeling items and livepatch-web-wasm done; new
  studio/livepatch-web-code (4.2.0, planned). User chose to close the web item by measurement.
- NOT RUN: Mac quick gate on the merged tree, Windows, real devices.
- Next (4.2.0): opt-in Emscripten flavour of AIVERSE_NATIVE_HOT_RELOAD (link each archive once), loader gate + .wasm in
  offerNativeCodeFolder, bridge download of the module by hash, agent build with emsdk, Chromium E2E.
