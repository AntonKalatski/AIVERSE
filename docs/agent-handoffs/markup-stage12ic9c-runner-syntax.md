# MARKUP Stage 12I-C9C — acceptance runner syntax repair

Base 0718764e598909c12910dea818f2dd32ad3f6495; branch feature/markup-completion; PR #342.

User-reported Debug acceptance after C9B: 28/28 CTest, zero failures, 9.75 seconds total. markup_perf 0.16 s, markup_clip 0.20 s, markup_opaque_metal 3.78 s, studio_panel_input 0.30 s, studio_scene_capture_generation 0.17 s. Required JUnit gate confirmed 28 tests. Exact tested source SHA was not in the excerpt. Release was not run: Bash reported unexpected token '(' at line 97.

Cause: corrupted quoted Release CTest regex, with a duplicated finalization block inserted before its closing quote. Restore exact anchored regex, remove duplicated finalization, and run bash -n at startup before expensive work. No test selection or assertions weakened; Debug and Release remain independently checked. Source change limited to runner and documentation. No fresh native run or Release/catalog acceptance claimed. Main unchanged.

Next: validate exact script syntax and run clean checkout with --automated-only --with-release, then collect privacy-reviewed formal evidence and remaining interactive/platform gates.
