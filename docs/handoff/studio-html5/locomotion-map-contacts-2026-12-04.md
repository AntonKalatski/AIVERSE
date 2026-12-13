

## 2026-12-04 — Character map contacts

Implementation 4c93fb123cb8acb43e3bcccf744fe0123f601e2e. [Changed paths, verification, compatibility and next step](../../agent-handoffs/locomotion-map-contacts-2026-12-04.md). Movement sanitizer tests passed. Studio and MCP acceptance pending.

## 2026-12-04 • Runtime and authoring acceptance

Roadmap update f82b75b4735942141728f52372c230ff10113bf1 in docs/devlog/systems.json on codex/locomotion-map-contacts-dec04. Runtime and editor files unchanged since 4c93fb123cb8acb43e3bcccf744fe0123f601e2e. No save, map default or protocol changes in this stage.

- Debug ASan and UBSan CTest 7/7 passed: fps, authority_world_persistence, library_action_bots, ecs_nereid_river_grade_test, ecs_nereid_water_test, ecs_cross_host_locomotion_test and locomotion_map_mcp. An initial direct library test invocation missed its required root argument. Reran with the correct CTest command successfully.
- Real tools/list and mcp_registry audit matched all 502 tools in 20 required families. actor_get and actor_set tested with rollback on invalid input, Undo/Redo, save and reopen. Native aiverse_studio_session_tests --scene-contacts passed. Both tests/libraries/run.py and tests/libraries/native_consumer.py passed.
- Built aiverse_studio. In the real macOS WebView and Metal scene (1440 × 900), Hierarchy selection showed Allow ledge grab off for the ground and on for the marked box. Unchecked it, observed unsaved state, pressed Cmd-Z, reselected, verified checked, Cmd-S saved with zero errors. Verified true on disk. Narrow dock and other operating systems not exercised.

Next run the merged-tree quick gate, regenerate portable evidence and publish only on success.
