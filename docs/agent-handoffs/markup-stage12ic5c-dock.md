# MARKUP Stage 12I-C5C — reconcile AI Graph docking fixture

Base e685f95b06fe6598d2716985b60df217c4dfd92e; branch feature/markup-completion; PR #342.

User macOS acceptance reached full TypeScript typecheck (PASS), then test:dock (40 passed, 2 failed). The exact diffs show ai_graph absent from actual default and restored tabs. The AI integration commit 983f830af2b7e0aefd45a367b7ccb8bdd2271f30 registered AI Graph and its dock-center home without adding it to the factory default tabs. Preserve that existing on-demand behavior; add ai_graph to the independent on-demand allowlist in tests/nested-dock.mjs. The existing assertions now also exercise AI Graph reopening twice, placement, active selection, uniqueness and complete registry coverage. Update the source comment only; no runtime behavior change or skipped tests.

Verification in this turn: fetched exact source and fixture; static comparison of registered panels, all four default stack tab lists and the explicit on-demand list matched (71 registered, 65 default, 6 on-demand). Actual corrected Node tests, full web build, CMake/CTest, Metal, catalog and strict feature gate NOT RUN here. Next: pull and rerun acceptance. Main unchanged.
