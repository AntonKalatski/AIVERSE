# studio-collab — C3 handoff (Studio map as a collaborative document)

Branch: claude/project-thread-67xo7i. Code commit: d894e194.

What:
- `apps/editor/core/MapCollab.h/.cpp` — `MapCollabCodec`: `{"map": MapDoc::toJson(false), "grid": tiles}`; grid layers
  (cells, levels, heights, regions, fieldRes/fieldAmt + fieldResources, corners, detail + splat) as 32x32 base64 tiles,
  fill tiles omitted, unchanged tiles reused; planet / world-space maps carried whole in "map". `assignMissingEntityIds`.
- `MapDoc`: `parseJson` (static, split out of `loadJson`), `replaceData` (remote edit: no snapshot, history kept),
  `toJson(bool withGrids)`.
- `apps/editor/core/MapCollabSession.h/.cpp` — host (HostServer + own participant over loopback), join, `sync()`
  (diff local revision against the shared doc, send; apply remote via replaceData), per-author undo/redo, presence,
  `status()`; `primaryLanAddress()` for the invite.
- `StudioSession`: `studio.collabHost/Join/Leave/Status/Presence`; in a session `studio.undo/redo` go to the session,
  `studio.historyJump` and map/project switching are refused; `sync` after each request; `pollCollab()` per frame
  (StudioHost emits document.changed + collab.changed).

Tests (real, Linux x86_64 GCC Release, exit 0): docs/evidence/studio-collab-c3-{core,link,studio}-linux.json.
StudioSession.cpp and StudioHost.cpp pass a Linux -fsyntax-only compile with the editor-core flags.
Not run: Studio app on Mac/Windows (needs the HTML5 bundle), Mac quick gate.

Next: C5 presence UI (Collab panel: host/join/invite, avatars, Scene cursors/selections), C6 agents + MCP collab_*,
C4 project files.
