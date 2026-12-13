# studio-collab — C8 handoff (sessions over the internet: self-hosted room relay)

Branch: claude/project-thread-67xo7i. Code commit: 0cbcb3df.

What:
- `engine/collab/Relay.h/.cpp` (target aiverse_collab): `RelayServer` (first message = JSON hello with role and
  room; host mux 'O'/'D'/'C'/'R'/'E' + u32 channel; participants raw; limits: 1000 rooms, 32 per room, frame size,
  hello timeout; refuses a second host for a live room and unknown rooms; a refused host gets the reason before
  the close), `RelayHost` (registers the room, reconnects 250 ms..5 s, each participant becomes a HostServer
  connection), `connectViaRelay`, `parseRelayAddress`, `newRoomId` (128-bit). Frames stay sealed with the invite key.
- `tools/collab/relay_main.cpp` -> `aiverse_collab_relay [--port 47391] [--max-rooms N] [--loopback]`.
- `ComputeTwinCatalog.h`: row `collab.relay` (Exempt, control/I/O).
- `MapCollabSession::setRelay`: invite `relay+ws://host:port/<room>`, no LAN listener in that mode,
  `status.relay {url, registered, error?}`; joins with a relay invite dial through `connectViaRelay`.
- `studio.collabHost {relay}`, MCP `collab_host {relay}`; Collaboration panel "Over the internet, through my relay".

Tests (real, Linux x86_64, exit 0, recorded on 0cbcb3df): docs/evidence/studio-collab-c8-{relay,studio,web,typecheck,mcp}-linux.json
(addresses; loopback room: two participants converge, wrong key never joins, unknown room refused, room in use
refused with reason, relay restart -> host re-registers and participants reconnect and edit; real WebSockets on
127.0.0.1; two MapCollabSessions through a relay; bad relay address refused; MCP registry with the new schema).
StudioSession.cpp passes a Linux -fsyntax-only compile. Not run: relay on a real public host, native Studio,
Mac quick gate. Not done: web Studio as a participant (HTML5 Studio has no native session); native wss.

Next: C9 docs, example, devlog with frames, roadmap done, site.
