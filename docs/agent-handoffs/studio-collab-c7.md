# studio-collab — C7 handoff (host journal, crash recovery, history with authors)

Branch: claude/project-thread-67xo7i. Code commit: 5265e3ce.

What:
- `apps/editor/core/MapCollabJournal.h/.cpp` — `CollabJournal`: `<project>/.aiverse-cache/collab-journal.jsonl`,
  header {type, v, map (project-relative), started, written, doc} + one flushed line per accepted change
  {seq, t, name, change}; compaction every 2000 changes (atomic header rewrite); `read()` ignores a torn last
  line and refuses other damage; in-memory history (1000). The session key is never written.
- `MapCollabSession`: opens the journal on host (Host::onAccepted with the author's name), deletes it on a clean
  leave; `recovery()`, `hostRecovered()` (same map required; restores shared files with backups, then hosts),
  `discardRecovery()`, `history()` (host: journal; participant: client recent with names).
- `StudioSession`: `studio.collabStatus.recovery` when not in a session, `studio.collabHost {recover:true}`,
  `studio.collabDiscardRecovery`, `studio.collabHistory {limit}`.
- Collaboration panel: "Unfinished session" prompt (Restore and host / Discard) and "Show full history".

Tests (real, Linux x86_64, exit 0, recorded on 5265e3ce): docs/evidence/studio-collab-c7-{studio,web,typecheck}-linux.json
(host + guest edit over a real WebSocket, history names on both sides, host destroyed without leave, torn line
appended, recovery info, wrong map refused, restore reproduces grids/entities and a deleted shared file, clean
leave removes the journal, damaged journal refused).
StudioSession.cpp passes a Linux -fsyntax-only compile with the editor-core flags.
Not run: native Studio app, Mac quick gate. Not done: MCP tool for history/recovery (agents read collab_status),
restore keeps the old invite (a new one is issued by design).

Next: C8 internet relay + web Studio participant, C9 docs/example/devlog/site.
