# Inspector · edit Gaussian scan placement

2026-12-16 · claude/project-thread-gn64qd
Code ae31e2706b1ceb2d33b456d1b81f4486dc7d7e54.
Report docs/evidence/gaussian-splat-scenes-g6f.json.
Details docs/agent-handoffs/gaussian-splat-scenes-g6f.md.

apps/studio-native/StudioSession.cpp supplies the existing Inspector with
document-scoped numeric and boolean fields. The path is read-only. The
WebView reuses its ordinary property widgets and bridge. No separate input
mapping or browser file writes. apps/studio-native/tests/StudioSessionTests.cpp
exercises single-step Undo and Redo, stale requests, save and reload of
the synthetic garden. Web tests, typecheck, Vite and the native document
test passed. A visual check of the new controls in native Studio is pending.

Next, open a copy of demos/splat-scene. Select the scan, set Offset Y to
0.25 m, undo, redo and save. Reopen and check the offset, unchanged scan
path and soldier. Before exporting a proxy, refresh visible placements.
