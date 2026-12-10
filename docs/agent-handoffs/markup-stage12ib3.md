# MARKUP Stage 12I-B3 — standalone local history and reviewed feedback export

Branch feature/markup-completion, PR #342.
Base 177550e2ce044c0a9d6703c72c01ff48ff6c1399.
Implementation b2ddc4a8c59d6c1b0a98ab2e78c5fbc77d4c34fd.

Registered MARKUP History as an independent dockable panel in the Scene workspace and runtime window group. It does not start Game, request capture, pause simulation or need a MARKUP lease. The native studio.markupHistory route is bound to the current project; package views cannot use the trusted shell route. List/open reads the existing bounded archive. Explicit focused-view deletion has native confirmation and project recheck. Copy text uses the existing local clipboard. Export feedback bundle opens a native destination dialog, reloads the immutable content ID after checking the project, and creates a new JSON file exclusively using durable file write (existing file refused). Bundle fields: schema, kind, recordId, surface, reviewed text, first PNG base64 and optional verified final PNG base64. No path, session nonce, raw frame, remote approval, replay or automatic send. The file write is not guaranteed atomic against power loss; existing archive is unchanged.

Panel supports summary/ID search, Game/Scene/comparison/damaged filters, refresh, open, delete, copy, export, and read-only side-by-side images. Search does not scan full archived text. Late results across project changes are discarded in the panel. Comparison metadata is derived from the archive format, not a parsed status string; quotas and legacy IDs remain unchanged. Browser mock explicitly refuses native archive operations.

Changed paths: apps/studio-native/StudioHost.cpp, StudioMarkupHistory.h; apps/studio-web/src/types.ts, bridge.ts, mock.ts, nestedDock.ts, windowGroups.ts, workspaces.ts, panels/StudioPanelRenderer.tsx, panels/MarkupHistoryPanel.tsx/.css, panels/markupHistoryFilter.ts; apps/studio-web/package.json, tests/markupHistoryFilter.test.mjs, tests/nested-dock.mjs, tests/workspaces.test.mjs; tests/markup/markup_history.cpp; docs/features/aiverse-markup.json, docs/devlog/systems.json, docs/markup.md.

Actual isolated verification: 4/4 Node v22.16.0 filter tests and strict standalone TypeScript 5.8.3 type check, two matching Git blob hashes. See docs/evidence/markup/stage12ib3-standalone-history.log. Full checkout failed DNS; full native/HTML/TS builds, C++ archive listing checks, dock/workspace suites, real native export/reopen/clipboard/delete, GPU/Metal, catalog and strict gate NOT RUN. No runtime patch publication or agent task assignment attempted.

Next: connect local feedback record IDs to the existing agent task workflow, with explicit reviewed submission and read-only task/PR status, then verify the entire Studio and native acceptance backlog. No new task authority or automatic execution. Main unchanged.
