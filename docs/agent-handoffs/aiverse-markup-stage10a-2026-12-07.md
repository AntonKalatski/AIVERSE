# MARKUP Stage 10A — LiveEdit current values

Branch feature/markup-completion. Source through 00469e6af7e56282d9552a8295c1c4bf83a8aac0; manifest 14c78df616a6881c63dc338a460b6f53bc8e163c. Base 27dae8195f409c3747f4b013b44a7ebf23071472.

Changed: engine/markup/MarkupEdits.h, apps/client/MarkupDebugHost.h, apps/client/main.cpp, tests/markup/markup_edits.cpp, docs/markup.md, docs/features/aiverse-markup.json. Roadmap and delivery plan committed before implementation.

The selected packed generational entity is checked against the current simulation, and existing LiveEdit readers fill the form once, read-only. Missing/invalid/unrepresentable values stay explicitly unavailable; no write is automatically selected. Spawn does not query entity readers. Stale selection clears the old target/form. A portable fixture covers zero, vector, arity, integer, non-finite and out-of-range values. Existing write authority and paused transaction unchanged.

Verification: source updates and manifest parsed via connector, no C++ compilation, CTest, real UI or Mac quick gate run. The available environment cannot resolve GitHub for a local checkout; Mac/device acceptance remains outstanding. The earlier Stage 9A results are not Stage 10A evidence.

Next: add read-only per-patch bridge history/status/options/parity UI, then remaining completion plan. Do not merge until strict feature and Mac merged-tree gates pass.
