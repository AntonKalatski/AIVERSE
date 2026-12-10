# MARKUP Stage 12I-C3A — independent archived visual recheck

Branch feature/markup-completion, PR #342, owner Studio.
Base 5b7bb797c6abab72a82773b90ba5c6595783ce46.
Planning 5681645343961312559de4774830053481f55cc7.
Implementation fced8e123321fe0fab8a02f8fd0840361edd3cbd.

Existing Game/Scene MARKUP capture and reviewed archive are reused. After a recorded process exit (any code), the user manually saves a separate reviewed single-image capture and selects it against the original in History. Native reopens both immutable content-addressed records, requires distinct IDs and same surface, checks exact run scope and Exited state. Typed historyRecheckPreview returns candidate PNG/text with one-use review ID bound to sender view, project, original ID, run ID and candidate ID. historyRecheckSave requires valid verdict (pass/fail/unresolved), matching token and native explicit confirmation; project, token, archive and run rechecked before staged publication. The view retirement path retires the separate review. User-controlled verdict, not inferred from exit code, GitHub association, agent text or pixel heuristic. Browser shows comparison with source annotation and candidate, plus saved verdicts/IDs, using the existing Studio UI primitives and generation guards.

Existing journal owns storage. AIVMARKRUN3 carries up to eight append-only distinct recheck capture IDs with explicit user-confirmed archive provenance and verdict; v1/v2 read compatibility, unchanged encodings when no recheck. Same verdict is idempotent, conflicting verdict for same capture is refused; references and exit code preserved. No new image storage, runner or simulation authority.

Changed implementation: apps/studio-native/StudioMarkupAgentJournal.h, apps/studio-native/StudioHost.cpp, apps/studio-native/StudioHost.h, apps/studio-web/src/types.ts, apps/studio-web/src/panels/MarkupHistoryPanel.tsx, tests/markup/markup_agent_journal.cpp, docs/features/aiverse-markup.json, docs/markup.md. Planning also changed docs/devlog/systems.json. Existing journal CTest target retained. Existing markup and Studio skills reused; no new catalog entry.

Actual verification: 94/94 default and optimized -DNDEBUG -O2, GCC 14.2.0 -Wall -Wextra -Werror from four exact matching Git blobs; see docs/evidence/markup/stage12ic3a-visual-recheck.log. Full checkout DNS failure; integrated native/HTML/TS build, native modal lifecycle, end-to-end capture/recheck, CTest, catalog, strict feature gate, Mac quick gate and screenshot/GPU acceptance NOT RUN. Main unchanged.

Limits: manual archive selection, not proof of post-exit capture chronology, same scene/build/tick/camera or reproduced scenario; the user supplies that judgment. No auto capture, closure, issue mutation or automatic acceptance. Older binaries cannot load v3. Deletion of evidence may leave an orphaned ID; UI warns if not in current archive list. Existing cross-process concurrency, local file authenticity and directory durability limitations remain. Native modal and browser integration unverified.

Next C3B: bind explicit recheck intent to a fresh native Game/Scene capture after recorded process exit, trusted frame identity and reviewed save receipt; distinguish manual archived verdict from native fresh-capture provenance without breaking v1/v2/v3. Then retention/removal controls and integrated acceptance backlog before main.
