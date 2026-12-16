# Studio COLLAB file polling test

Build verification on integration/tuning_compute_516 at c86cf50a3a5cef8fe6547868633b19adcc4caf9d, 2026-12-16.
See docs/agent-handoffs/tuning-compute-quick-mac.md for the failing gate and delayed reproduction.
The file polling case in tests/collab/collab_studio_map_tests.cpp must test both same-size edits against the same timestamp even if an earlier unrelated poll ran slowly. Preserve detection of own writes and the original three-second window in production. No runtime, public API, editor operation, UI, shader, data format or dependency changes. Verify the fixture on the designated build volume, then repeat the full quick gate.
