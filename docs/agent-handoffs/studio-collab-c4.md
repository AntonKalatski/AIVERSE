# studio-collab — C4 handoff (project files in the session)

Branch: claude/project-thread-67xo7i. Code commit: 0748e547.

What:
- `apps/editor/core/MapCollabFiles.h/.cpp` — `CollabProjectFiles`: shares `content/**/*.json` (≤1 MiB each,
  ≤16 MiB / 2000 files); stat-based change detection; atomic writes (temp + renameProjectFilePath); first-join
  replace and remote delete keep the local copy in `.aiverse-cache/collab-backup/<time>/`; hidden segments,
  symlinks, backslashes, colons and paths outside content/ are refused both ways; an unreadable shared file keeps
  its shared value (a save in progress is not a deletion).
- `MapCollabSession`: session document gains `files`; map and files diff separately against the shared doc;
  when remote changes arrive the disk is checked first (interval 0) so an unsent local save merges instead of
  being overwritten; `status().files {shared, written, backedUp, backupFolder?, error?}`; `filesRevision()`.
- `StudioSession` passes the project dir on host/join; `StudioHost` emits `workspace.changed`,
  `ui.assetsChanged`, `collab.changed` when files from others are written.
- Collaboration panel: project files section (summary, backups, errors) and peers' leases; skill rule 6.

Tests (real, Linux x86_64, exit 0, recorded on 0748e547): docs/evidence/studio-collab-c4-{studio,web,typecheck}-linux.json
(unit: path rules, scan, invalid-file guard, apply/backup/delete, symlink refusal; two Studios over a real WebSocket:
join replaces + backs up, guest-only file joins, per-field merge of one material edited on both sides, delete moves
the other copy to backup, map still syncs). Studio map test run 8 times in a row without failure.
StudioSession.cpp / StudioHost.cpp pass a Linux -fsyntax-only compile with the editor-core flags.
Not run: native Studio app, Mac quick gate. Known limits: binary assets are not transferred (lease only);
rules.json, other maps and project settings are not shared; a local save landing in the microseconds between the
disk check and a remote write can still be overwritten (it stays recoverable only if it was the first-join case).

Next: C7 host journal + crash recovery + History with authors, C8 relay + web participant, C9 docs/devlog/site.
