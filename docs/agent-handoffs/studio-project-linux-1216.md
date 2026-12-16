# Studio standalone and catalog acceptance

3bb0fb2667c7b7b2a5b7b06047f8bb4b7acb9226 after
9301fd2c1f7214b340507006934cd6806072588e. Fixed the test literal and
added 4.9 sandbox and 5.1 trusted API refusals alongside 99.0 in
tests/studio_plugins/project_compatibility.py. Tested the compiled
migration and client sources of 7a89f0f5b3063172f4b3677df36cf80ecae229c8.

See docs/evidence/studio-project-linux-1216.json and its log. The Linux
ARM64 test image runs offline in memory. Its src tree is based on
0180edbb87a51e1262c4ef19a7dc5938e8d73de7 with updated engine, tools,
apps and tests. The linked UI is separate. CLI and standalone MCP each
migrated fps_survival, perk_arena, road_race, topdown_arena and boss_arena
on disposable copies. Harbor covers CMake and authored input contexts.
Exact changed files, conflicts, no unreviewed writes, version 5.0 and
idempotence passed. Engine version is still 4.2.0 in this tree.

R contains the focused ARM64 planner and routing binaries, the isolated
mixed-map case and the Windows MinGW-w64 cross-linked binaries. W is the
Studio web source staging directory. No Windows execution. The 94 web
cases include Game, Hierarchy, SpectraFX, video, plugins and migration.
Strict skills and catalog checks passed with 340 skills and 26 intents.
No change to WebGPU or GENESIS. Browser GPU execution was not repeated.

Next verify the packaged Linux and Mac hosts, activation and the controls
in native windows. Windows interaction and physical Vulkan remain open.
The native/Lua component ABI is owned by E4. Retain the ImGui entry point.
