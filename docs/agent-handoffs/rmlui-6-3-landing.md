# RmlUi 6.3 (PR #610) — landing into main

- Source: PR #610 head cf2ffb8672 (VirtualMaestro, branch feature/rmlui-6.3), squashed onto main 4688a4fa80.
- Squash content: the PR as is; generated docs/devlog/live/site.json taken from main and regenerated with
  `python3 tools/site/build.py feed`; roadmap ui/rmlui-6-3 done (target 5.0.0, landed after the v4.2.0 tag),
  ui/rmlui-scroll-destruction done (6.3 contains RmlUi 72437a0763; author's ASan + UBSan runs are clean);
  devlog entry docs/devlog/entries/2026-12-15-rmlui-6-3.json.
- Tested commit 6f95db6e9c (recorded: docs/evidence/rmlui-6-3-linux-merged.json).
- Tests on the merged tree (Linux x86_64, clang, Release, fresh build tree, targets aiverse_ui_viewport_tests and
  aiverse_ui_sprite_tests): aiverse_ui_viewport_tests exit 0 (screen reader 0 failures, touch scroll 0 failures,
  embedded UI 0 failures); aiverse_ui_sprite_tests exit 0; tests/notices/notices_test.py: 5 tests OK.
  `python3 tools/site/build.py check`: 289 entries, 0 errors.
- Not run here: full CTest, macOS / iOS / Android (Mac quick gate after landing, through the coordinator),
  frame-time measurements.
- Next: Mac quick gate on the landing SHA (ui_* and aiverse_ui_viewport_tests on Metal builds, iOS build);
  then platforms in docs/features/rmlui-6-3.json -> pass.

## Platforms after landing (reported by the Mac thread)
- Mac quick gate r455 on main d9ffc3519f: ui_sprites, ui_sprites_mcp, aiverse_ui_viewport_tests PASS; ctest 986/988,
  the two failures are load flakes that pass alone.
- iOS: simulator build of skirmish, `aiversebuild --target ios`, main f74dfd5916: exit 0, app produced; not launched.
- Android: not run.
