# livepatch-web-code — C++ modules in a web Debug build (2026-12-14)

Branch claude/project-thread-ewbez9, stage commit e4045a5fd2 (on main 0b01ff9f). Owner: LivePatch. Roadmap
studio/livepatch-web-code (4.2.0) set to done on the branch; main is frozen until the v4.1.0 tag, so this lands by squash
after the freeze is lifted.

- Paths: CMakeLists.txt (web flavour block, client -sMAIN_MODULE=1), engine/game/native/Build.cmake
  (aiverse_native_hot_library on Emscripten, aiverse_link_archives_once), platform/cmake/link_archives_once.py,
  engine/game/NativeAbi.h (emscripten version in the toolchain id), engine/game/NativeHotReload.{h,cpp}
  (web gate, .wasm, stageNativeCode, nativeCodeFolder), engine/agent_bridge/DeviceClient.h (code sink, /v1/module),
  apps/client/main.cpp, apps/client/MarkupDebugHost.h (sink, WebGL2 paused refresh), apps/client/GameClient.cpp
  (refresh refusal log), apps/client/GameClientLivePatch.cpp, examples/native/income/Income.cpp (ABI export + Real fix),
  tools/agent_bridge/{store,server,device_http,gateway,run_bridge,e2e_agent}.py, tools/agent_bridge/web_code_e2e.mjs,
  tests/agent_bridge/test_web_module.py, tests/livepatch/native_hot.cpp, docs/livepatch.md, docs/agent-bridge.md,
  skills/core/aiverse-hot-reload/SKILL.md, docs/features/livepatch-web-code.json, devlog entry + media.
- Real runs (Linux container, Debug):
  - ctest-equivalent `aiverse_livepatch_hot_tests` -> `livepatch_hot: ok` (with the new staging checks).
  - python3 -m unittest in tests/agent_bridge: test_web_module, test_store, test_relaunch, test_device_http,
    test_gateway, test_asset_patch, test_carry_over, test_logic_patch, test_object_patch OK. test_native_module has
    one failure (test_golden_module_matches_generator) that also fails on main 0b01ff9f without this change.
  - Web dynamic Debug build (emsdk 6.0.13, skirmish + examples/native/income, bridge flags): aiverse_client links
    with -sMAIN_MODULE=1 and the archive launcher (no duplicate symbols), income.wasm 24,565 bytes.
  - node tools/agent_bridge/web_code_e2e.mjs (headless Chromium, WebGL2/SwiftShader, run_bridge.py --web-origin):
    paused tick 979, agent uploaded income.wasm v2 (x10 income, 24,964 bytes), proposal code:income, module fetched by
    hash, preview verified, accepted, receipt accepted, resumed: `WEB CODE E2E: accepted`. Gold 745 at 0:48 -> 1845 at
    1:10 (50/s). Frames: project files livepatch-web-code/, devlog media 2026-12-14-livepatch-web-code/.
  - tools/numeric/check_numeric_mode.py . -> ok. python3 tools/site/build.py check -> 0 errors.
- First E2E run failed at preview: GfxGL::frameSerial() is 0 on the web, MARKUP required a non-zero serial for the
  refreshed paused frame (affected every live kind on WebGL2). Fixed in MarkupDebugHost::afterRefreshFrame.
- NOT RUN: Mac quick gate on the merged tree, Safari/Firefox/phones, WebGPU path, full CTest, normal web Release build
  after the change (its flags are untouched: everything is under AIVERSE_NATIVE_HOT_RELOAD on Emscripten).
- Next: land by squash after the freeze (re-run feed with the main commit), Mac gate via the coordinator. Possible
  follow-up: Studio Build window option for the dynamic web flavour.
