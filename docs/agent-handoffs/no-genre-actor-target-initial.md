# No-genre H4c-1: actor build target and folders

Base: origin/main 0d6a8c0c.

- `aiverse_fps` -> `aiverse_actor` (`AIVERSE::actor`); aliases `aiverse_fps`, `AIVERSE::fps` kept for projects that still link them.
- `aiverse_fps_bots` -> `aiverse_combatant_bots` (alias `AIVERSE::fps_bots`); test `library_combatant_bots`.
- Folders `apps/fps`, `tests/fps`, `examples/fps` -> `actor`; executables `aiverse_actor_server`, `aiverse_actor_tests`, `aiverse_actor_transport_tests`, `aiverse_actor_animation_actions_tests`; CTest `actor`, `actor_transport`, `actor_animation_actions`.
- Editor files `ActorOps.cpp`, `EditorActor.cpp`, `ActorWindow.cpp`; `registerActorOps`.
- `engine/assets/fps_audio.json` -> `actor_audio.json`.
- CI workflows, release packaging, skills and current docs updated. Historical handoffs, evidence and feature records keep old names.

Tests (Linux, not Mac): actor, actor_transport, actor_animation_actions, authority_world_persistence, actor_region_* (6), library_combatant_bots, library_navmesh, genre_free_engine, skill_catalog passed; aiverse_tests direct_control 256 / bot 124 checks, 0 failed. Client, editor and Studio not built here (no RmlUi). Mac quick gate not run.

Next H4c-2: apps/battle/RtsBattle, apps/editor/EditorGenreUi.h, StudioFpsLighting*, bot presets fps-*/rts-*, tests/libraries/bots/fps_tests.cpp, tests/view rts_*, docs/fps.md.
