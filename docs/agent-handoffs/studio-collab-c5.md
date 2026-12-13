# studio-collab — C5 handoff (presence in Studio)

Branch: claude/project-thread-67xo7i. Code commit: 9a4ccd3e.

What:
- `MapCollabSession::mergePresence(patch)` (null removes a key, unchanged patch sends nothing);
  `studio.collabPresence` and MCP `collab_presence` now merge instead of replacing (agent selection is no longer
  taken from `collab_presence`: Studio publishes its own selection).
- `apps/editor/core/MapCollabPresence.h/.cpp` (editor_core): `collabPeerMarks(status)`, `parseCollabColor`,
  `collabOrbitFromEye` (inverse of render::Camera::eye), `collabViewPresence` (camera rounded to cm + selection).
- `StudioScene::setCollabMarks` draws participants' selections (boxes in their colour, inflated per participant)
  and cameras (frustum + line to target); `lookFromCollab` tweens the Scene camera; `cameraEye()`.
- `StudioHost::pumpCollabPresence` (every 120 ms in a session): publishes the view, rebuilds marks and emits
  `collab.changed` when peers' presence changes, keeps following; `studio.collabFollow {actor, mode}`.
- studio-web: Collaboration panel (`panels/generated/CollabPanel.tsx`, on demand, Scene window group), pure
  `panels/collabLogic.ts`, `useCollabSelection` + Hierarchy dots, typed `studio.collab*` methods, mock refusal.

Tests (real, Linux x86_64, exit 0, recorded on 9a4ccd3e): docs/evidence/studio-collab-c5-{studio,core,web,typecheck}-linux.json.
Also run: `vite build` OK; `npm run test:shell` 79/79, `test:dock` 80/80. `test:mock` fails on main too (import of
`./mockCloudBuild` without extension, not this stage). `tools/studio` unittest: 3 failures identical on main
without this change (reference pin zoom x2, scene tools capture lifecycle).
StudioSession.cpp, StudioHost.cpp, StudioScene.cpp pass a Linux -fsyntax-only compile with the editor-core flags.
Not run: native Studio app (Mac/Windows), visual check of the Scene marks, two real Studios, Mac quick gate.

Next: C4 project files, C7 host journal + History with authors, C8 relay + web participant, C9 docs/devlog/site.
