# CI on main stable — stage 9 (2026-12-13)

- Stage commit: 846fb093c5fc9b15cfe5721a7eda1d8ffbe61fcb (branch claude/windows-tests-1797190102)
- Scope: test failures of main CI 49139195842 (6f519a77) that the coordinator handed to this thread
  (owner threads closed): Windows MSVC python/C++ tests and Linux lavapipe RT timeouts.
- Fixes: see the stage commit message (telemetry_server, audio_sound_gen_mcp, asset_packs, release_tools,
  cloud_build, tool_playtest, animation_motion_director_ops, webgpu_web_graphics_settings, RT RESOURCE_LOCK).
- Evidence (Linux, this container): telemetry_server_test OK, test_release OK, test_cloud_build OK,
  test_playtest OK, test_asset_packs ok, web_graphics_settings PASS (built with g++). Windows-specific
  paths (gh.cmd wrapper, cmd.exe quoting, binary write, UTF-8 decode) and the RT lock run only in main CI.
- Not run: Windows build/tests, Linux Vulkan RT tests, CMake configure of the whole tree.
- Next: main CI on this commit; video_mocap_lift on arm64 after 15faf360.
