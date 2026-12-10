# MARKUP Stage 12I-B2 — reviewed before/final comparison archive

Branch feature/markup-completion, PR #342.
Base 59570268ae8865b42e2654aacc8e3d00bfee5838.
Implementation 3b988bf1ba2866a3d9c1c966c14a16a7d8a7a3c0.

Extended the existing bounded local archive, not simulation/replay state. AIVMARK1 encoding and IDs remain unchanged; AIVMARK2 adds independently bounded final PNG. Both formats share the original 32 records / 64 MiB total quota and 8 MiB per-image cap. No auto eviction. The native host checks the active lease, project, view, verified terminal frame key/tick and frame-delivery receipt, validates up to 32 fresh redaction rectangles, renders a native final PNG and returns a review ID. The explicit comparison save requires that cached review and unchanged terminal frame. Before-only saving remains available with a separate explicit mode. The before image is the previously reviewed redacted annotation, not a raw capture; final masks are not inherited automatically. History opens both images side by side, read-only. No upload, automatic archive or new authority changes.

Changed: apps/studio-native/StudioMarkupHistory.h, tests/markup/markup_history.cpp, apps/studio-native/StudioHost.cpp/.h, apps/studio-web/src/types.ts, apps/studio-web/src/panels/GameMarkup.tsx, docs/features/aiverse-markup.json, docs/devlog/systems.json, docs/markup.md.

Actual isolated verification: 38/38 in both ordinary and -DNDEBUG -O2 builds with GCC 14.2.0 -Wall -Wextra -Werror; five exact source hashes. See docs/evidence/markup/stage12ib2-comparison.log. Native Studio/HTML, TypeScript, actual GPU readback/redaction and transaction flow, CTest, catalog, strict feature gate and Metal not run. Earlier acceptance backlog remains. No standalone history view or external agent export yet.

Next 12I-B3: project-scoped standalone history browsing without starting a game/capture, then explicit reviewed export for agents. Validate final review privacy, stale-frame rejection and paired archive reopening in real Studio before declaring integration ready. Main unchanged.
