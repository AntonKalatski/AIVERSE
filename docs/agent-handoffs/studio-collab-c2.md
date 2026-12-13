# studio-collab — C2 handoff (transport)

Branch: claude/project-thread-67xo7i. Code commit: ec35395aa76ea8caffaf83c3fe1d54230daa5e42.

What: `engine/collab/Link.h/.cpp` (target `aiverse_collab`, now linked to `aiverse_net`).
- `Invite` — `aiverse-collab:1:<address>#<64 hex key>`; `Invite::create` makes a random 32-byte key.
- Frames — nonce(24) || XChaCha20-Poly1305(key, ad, 'M'|'E' + part); lines over 1 MiB split into frames,
  at most 256 MiB per line (whole-document welcome). ad = direction + per-connection challenge, so frames
  recorded on one connection or in the other direction do not open.
- `HostServer` — `Host` + `net::WsListener` (native) or any `net::Conn` (`addConn`); sends a challenge first,
  closes links that fail to open a frame (`refused()`), relays disconnects to the session.
- `ParticipantLink` — `Client` + `net::Conn` (`net::connectTo` by default), answers the challenge with a sealed
  hello, reconnects with backoff 250 ms .. 5 s; pending changes are resent by `Client` after the welcome.
- Default port 47390.

Tests (real, Linux x86_64 GCC Release): docs/evidence/studio-collab-c2-linux.json (aiverse_collab_link_tests) and
docs/evidence/studio-collab-c2-core-linux.json (aiverse_collab_tests), both exit 0.
Not run: Mac quick gate, Windows, ASan for the link test.

Next: C3 — Studio scene as a collab document: MapData <-> document mapping (entities by id, grid layers as
32x32 tiles), StudioSession::dispatch sends diffs, remote changes applied to MapDoc outside its snapshot history,
own undo in collab mode; studio.collab* bridge methods.
