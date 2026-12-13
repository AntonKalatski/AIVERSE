# Collaborative editing in Studio (COLLAB, 4.2.0)

Several people and agents edit one scene and one project at the same time. Everyone sees the
others' cursors, selections and cameras; edits merge by object, field and terrain tile; undo is
per author; a dropped connection loses no work.

Roadmap: `studio` / `studio-collab` (target 4.2.0). Manifest: `docs/features/studio-collab.json`.

## Model

One Studio hosts a session and orders every edit (a sequence number per accepted operation).
Every other participant keeps a replica of the document and sends operations. This is the
"central order + per-field merge" model (as in Figma), not a full CRDT: a host exists anyway,
the result is easy to reason about and every participant converges to the host's state.

- **Document.** A JSON tree. Arrays of objects that carry a stable `id` are addressed by id,
  never by position. Large grids (cells, heights, splat) are split into 32x32 tiles, each tile a
  separate field, so brush strokes in different places never conflict.
- **Operations.** `set` (a value at a path, `null` value removes the key), `insert` (an element
  with an id into an id-keyed array, after an anchor id), `remove` (an element by id), `move`
  (an element after an anchor id). Each operation carries its author and a client sequence number.
- **Conflicts.** Resolved per path in host order: the later write wins. A removed element ignores
  later writes into it. Two inserts into one array both survive (deterministic order by anchor,
  then host order).
- **Replica.** Confirmed state plus the participant's own pending operations, re-applied on top
  of every confirmed remote operation (rebase). The host echoes each accepted operation, so a
  participant knows when its own operation is confirmed.
- **Undo per author.** Each participant keeps a stack of inverse operations for its own edits.
  An undo skips paths that someone else changed after the edit and reports them.
- **Presence.** Name, colour, kind (human / agent), world and 2D cursor, selection, camera,
  focused panel and field, agent status. A separate channel without history, at most 20 Hz.

## Code

- `engine/collab/` (target `AIVERSE::collab`): document operations, host sequencer, replica,
  per-author undo, presence and the wire codec. Genre-free; no Studio or library includes.
  `GPU-TWIN: exempt — control and I/O (operation log, merge of authored documents), no bulk numeric work.`
- Studio integration (`apps/studio-native`): `StudioSession::dispatch` turns the before/after
  snapshot of an edit into operations and sends them to the host; remote operations are applied
  to `MapDoc` without entering the local snapshot history.
- Agents join through the existing agent link (`aiversemcp`) as named participants.
- Input (follow participant, jump to cursor, invite) goes through InputFlow actions.

## Studio scene (C3)

`apps/editor/core/MapCollab.h` turns a map into the session document `{"map": ..., "grid": ...}`: the map
JSON without grid layers (entities stay an id-keyed array, so different objects and different fields merge)
and every flat-map grid layer (cells, levels, heights, corners, detail, detail splat, fields, regions) as
32x32 tiles of base64 bytes; tiles equal to the layer's fill are left out and unchanged tiles are reused
between encodes. Planet bodies and world-space scenes travel whole inside `map` (coarser merge for now).

`apps/editor/core/MapCollabSession.h` binds a `MapDoc` to a session. Hosting first gives ids to entities that
have none (one undoable edit), opens the WebSocket port (47390, or a free one) and returns the invite;
joining replaces the open map with the session map at the first welcome. `sync()` runs after every Studio
request and every frame: a changed map revision is diffed against the last shared document and sent as one
change labelled like the History step; remote changes replace the map data through `MapDoc::replaceData`,
outside the snapshot history. While a Scene stroke owns the map, both directions wait for the release.

Studio bridge (`StudioSession`): `studio.collabHost {address?, port?, loopbackOnly?, name?, color?}`,
`studio.collabJoin {invite, name?, kind?, color?}`, `studio.collabLeave`, `studio.collabStatus`,
`studio.collabPresence {state}`. In a session `studio.undo` / `studio.redo` are per author; History jumps and
opening another map or project are refused until the session is left. The host frame loop calls
`pollCollab()` and emits `document.changed` + `collab.changed` when someone else's edit arrives.

## Project files (C4)

When the session starts, the host's JSON documents under `content/` (materials, shader / effect / AI graphs, data
tables: any `content/**/*.json` up to 1 MiB each, 16 MiB and 2000 files in total) go into the session document as
`{"files": {"content/x.json": <json>}}` next to the map, and merge per JSON field like the map. Each Studio polls
its own copies about once a second (size and mtime, plus a content hash for files whose mtime is less than 3 s old,
so a same-size save inside one coarse timestamp tick is not missed; immediately when someone else's change arrives,
so an unsent save is merged instead of overwritten), sends what changed, and writes what others changed atomically
(`apps/editor/core/MapCollabFiles.h`). Hidden paths, symlinks, backslashes and paths outside `content/` are never
read or written. On joining, local files that differ from the session's are copied to
`.aiverse-cache/collab-backup/<time>/` before they are replaced; a file someone deletes is moved there rather than
deleted. A half-written or invalid file keeps its shared value instead of reading as a deletion. Local files the
session does not have yet are added to it. Binary assets (models, textures, audio) are not sent: participants
announce what they are changing with a presence `lease` (shown in the Collaboration panel; agents set it with
`collab_presence`) and exchange the files through their own version control. Studio reloads panels and asset
caches (`workspace.changed`, `ui.assetsChanged`) when files from others are written. `rules.json`, maps other
than the open one and project settings are not shared.

## Presence in Studio (C5)

Every 120 ms the Studio host publishes its view as presence: the Scene camera (`camera {pos, target}`, rounded to
centimetres so an idle camera sends nothing) and the current selection (Studio object ids). Presence updates merge
keys (`MapCollabSession::mergePresence`), so the panel status line, the agent entry and the view do not overwrite
each other. Other participants appear in Scene in their colour: a box around every object they have selected and
a small camera frustum looking at their target (`StudioScene::setCollabMarks`, built by the pure helpers in
`apps/editor/core/MapCollabPresence.h`). `studio.collabFollow {actor, mode: once|follow|stop}` moves the Scene
camera to a participant's view, once or continuously while their camera moves (a programmatic camera setter,
not a physical input mapping; it stops when they leave). The HTML **Collaboration** panel (Window menu, Scene
group) hosts or joins, shows the invite with its key hidden and copies it, lists participants with their
activity (agent status, status line, selection) and View / Follow buttons, own Undo / Redo, and recent changes
with authors. Hierarchy rows show coloured dots for objects other participants have selected. The host emits
`collab.changed` whenever someone's presence changes.

## Journal, crash recovery and history (C7)

The hosting Studio journals the session in `<project>/.aiverse-cache/collab-journal.jsonl`
(`apps/editor/core/MapCollabJournal.h`): a header with the session document (map + shared files) and the open
map's project-relative path, then one flushed line per accepted change (sequence, time, author name, agent name,
label, operations). Every 2000 changes the header is rewritten from the current document. The session key is never
written. A clean **Leave session** deletes the journal. When the host stops without leaving (crash, power cut, quit),
`studio.collabStatus` reports `recovery {map, changes, startedMs, lastMs}` and the Collaboration panel offers
**Restore and host** (`studio.collabHost {recover: true}`: restores the map and shared files as of the last accepted
change and hosts again with a new invite) or **Discard** (`studio.collabDiscardRecovery`). A torn last line is
ignored; any other damage is reported and nothing is applied. The session must be restored on the same map.
Participants keep their replicas, so a participant can also take over: Leave, then Start session from its copy.
`studio.collabHistory {limit}` returns the session history with authors, newest first (the host: up to 1000
journaled changes; a participant: its recent 64), shown under **Show full history** in the panel.

## Over the internet (C8)

No AIVERSE server is involved. The developer runs the room relay `aiverse_collab_relay` (built with the engine;
`tools/collab/relay_main.cpp`, default port 47391) on any machine the participants can reach: their own VPS, a
home server with a forwarded port. The hosting Studio enters the relay address in the Collaboration panel
("Over the internet, through my relay"; `studio.collabHost {relay}`, MCP `collab_host {relay}`), keeps one
WebSocket to it and registers a random 128-bit room; the invite becomes
`aiverse-collab:1:relay+ws://<relay>:<port>/<room>#<key>`. Participants join with it as usual. The relay only
forwards bytes between the host and each participant (`engine/collab/Relay.h`): every frame is sealed end to end
with the invite key, so the relay can neither read nor change the session, and someone without the key is refused
by the host exactly as on a LAN. The relay refuses a second host for a live room, unknown rooms, more than 32
participants per room and oversized messages; when the relay or the host's link drops, the host registers the room
again and participants reconnect on their own. The native client speaks ws:// only (no TLS), which is safe here
because of the end-to-end sealing; put the relay behind a TLS proxy when browsers on HTTPS pages join (C10).

    aiverse_collab_relay --port 47391          # on your server; open TCP 47391
    # Studio A: Collaboration > Over the internet > relay.example.org:47391 > Start session, send the invite
    # Studio B: Collaboration > Join > paste the invite

## Browser participant (C10)

The HTML5 Studio opened in a browser (no native host) joins a session that a desktop Studio hosts: Collaboration
panel > Join with the invite. It keeps its own replica of the shared map and shows the map's entities in Hierarchy
and their fields (name, position X / Z, owner, other scalar members) in Inspector; edits, reordering and deletion
go out as its changes, Ctrl+Z undoes only its own, its selection is published as presence (the desktop Studios
draw it in Scene and Hierarchy), and the panel lists the participants and recent changes. A browser cannot host
(it cannot accept connections), has no Scene viewport (no camera to share or follow), does not edit terrain tiles
and does not receive project files.

The protocol is the same bytes as the native participant: `apps/studio-web/src/collab/` ports
`engine/collab/Document` (`doc.ts`), `collab::Client` (`client.ts`), the sealed framing and challenge of
`Link.cpp` and the participant half of `Relay.cpp` (`link.ts`), and XChaCha20-Poly1305 (`xchacha.ts`, WebCrypto
has no ChaCha20; checked against Monocypher by the interop test). `mapView.ts` turns Inspector edits into
id-addressed operations; `webSession.ts` is the browser's session and `webCollabMock.ts` routes `studio.collab*`
and the scene methods to it while joined.

Addresses: a page served over plain HTTP (local `npm run dev`, an intranet server) can use the invite as it is
(`ws://` or `relay+ws://`). A page served over HTTPS may only open `wss://`: put the room relay behind a TLS proxy
(Caddy, nginx) and type its address in the panel's optional Address field, e.g.
`relay+wss://relay.example.org/collab/<room>` (the path before the room is passed to the proxy; the relay ignores
it). Frames stay sealed end to end, so the proxy sees only ciphertext.

Tests: `apps/studio-web/tests/collabMapView.test.mjs` (pure) and `tests/collabWebInterop.test.mjs`, which runs the
browser code under Node against the native host helper `aiverse_collab_web_host` (CTest `collab_web_interop`):
crypto equal to Monocypher, join directly and through the relay, edits both ways, insert / remove / undo,
presence, convergence of all replicas, a wrong key never joins, and the Studio routing.

## Agents (C6)

An agent works inside a session through the linked Studio's agent link. Every map tool it calls is synced as
a change by that Studio with author "agent": a separate undo stack (`collab_undo` / `collab_redo`), the agent's
name in the change (`by`, shown in History and in `collab_status.recent`), and an `agent {name, status}` entry in
the Studio's presence. Tools: `collab_status`, `collab_host`, `collab_join`, `collab_leave`, `collab_presence`,
`collab_undo`, `collab_redo` (linked Studio only; skill `skills/editor/aiverse-collab`). Map and project switching
tools are refused while in a session.

## Stages

| Stage | Content |
| --- | --- |
| C0 | Plan, roadmap item, feature manifest |
| C1 | `engine/collab` core: operations, host order, per-field merge, replica with rebase, per-author undo, presence model; randomized convergence test |
| C2 | Protocol and transport: host and participants, invite with key, encryption, reconnect with snapshot |
| C3 | Studio scene: `MapData` as a document, `dispatch` sends operations, remote operations applied to `MapDoc`, own undo in collab mode |
| C4 | Project files: `content/**/*.json` (materials, graphs, data) merged per field, atomic writes, backups on replace/delete; binary assets announced by lease |
| C5 | Presence in Studio: selections and cameras in Scene, follow a participant's camera, Collaboration panel (host/join/invite, participants, own undo, changes with authors), Hierarchy dots |
| C6 | Agents as participants: name, undo, status, area lease; MCP `collab_*` tools; skill |
| C7 | Host journal (`collab-journal.jsonl`), restore after a crash, full session history with authors |
| C8 | Over the internet: self-hosted room relay `aiverse_collab_relay` (end-to-end sealed, reconnects) |
| C10 | Browser participant: the HTML5 Studio joins a session (TypeScript port of the protocol and XChaCha20-Poly1305), Hierarchy / Inspector on the shared map, own undo, presence; relay+wss for HTTPS pages |
| C9 | Documentation, example, devlog with frames, roadmap done |
