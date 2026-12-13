# Game exports configure again

Code commit `d9000102` (on main `baccb648`). Roadmap `build/export-sources-configure` (done, 4.1.0), manifest
`docs/features/export-sources-configure.json`.

## Problem

`aiversebuild` exports only engine, third_party, platform, libraries, apps/client and tools/metal plus the root
CMakeLists.txt. Recent work added unconditional targets with files outside that set, so every game export failed to
configure: the voxel-sandbox game subdirectory (refactor), `aiverse_collab_relay` (tools/collab),
`aiverse_voice_relay_app` (apps/voicerelay), `aiverse_glsl_webgpu_spv` (tools/webgpu) and
`aiverse_webgpu_smoke_corpus` (tests/webgpu). Desktop actor clients also compile `apps/actor/client.cpp`, which was
never exported.

## Fix

- `CMakeLists.txt`: those targets are guarded with `if(EXISTS ...)`; the engine tree still builds all of them
  (checked: configure with Vulkan lists every target and the voxel-sandbox subdirectory).
- `tools/aiversebuild/main.cpp`: exportSources copies `apps/actor`.
- `tests/build/export_configure_test.py`, CTest `export_configure` (Linux/macOS): parses the export set from
  exportSources, recreates it with symlinks and configures it with aiversebuild's options (Vulkan on non-Apple).
  Rule for agents: a new root target with files outside the export set needs a guard or an exportSources entry.

## Evidence

- Before the fix (main CMakeLists.txt): the test fails naming the voxel-sandbox subdirectory, then (with that guarded)
  the four missing files above.
- After: `docs/evidence/export-configure-d9000102.json` pass; `ctest -R export_configure` pass in a full engine
  configure.
- NOT RUN: a full game build on each target (configure only), Windows (the test uses symlinks).
