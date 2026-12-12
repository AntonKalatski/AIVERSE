# studio-collab — C1 handoff (engine/collab core)

Branch: claude/project-thread-67xo7i. Code commit: 350cc1311cc0a13a4e94091af0d0343bb307cdee.

What: `engine/collab` (target `aiverse_collab` / `AIVERSE::collab`), genre-free and transport-agnostic.
- `Document.h/.cpp`: paths with id segments (`/entities/#e1/x`), ops Set/Erase/Insert/Remove/Move, deterministic
  `apply`, `inverse`, `effectHolds`, keyed-array `diff`, order-insensitive `equivalent`, hostile-safe op codec.
- `Session.h/.cpp`: `Host` (orders changes, per-actor dedupe by client seq, resume tokens, presence relay,
  `onAccepted` hook for the C7 journal), `Client` (confirmed + pending replica with rebase, per-author undo/redo
  that skips paths others changed, offline edits resent after welcome, presence), JSON line protocol v1.
- GPU-TWIN: exempt — control and I/O (comment in each file, reason in docs/collab.md).

Tests (real): `aiverse_collab_tests` on Linux x86_64 GCC Release, evidence
docs/evidence/studio-collab-c1-linux.json (exit 0): paths, apply/inverse, diff + codec round trip, merge
(different fields, same field LWW without flicker, delete beats edit, concurrent inserts), per-author undo
(skip + report overwritten path, undo of delete restores in place), reconnect (lost echo, lost upload, offline
edit, resumed actor id, no double apply), hostile host input, presence (sanitize, late joiner, leave, size cap),
randomized convergence 40 seeds x 1500 steps, 4 participants with drops/reconnects. ASan/UBSan build: 10 seeds passed.
Not run: Mac quick gate (to be requested through the coordinator), Windows.

Next: C2 — transport over `net::Conn` (WebSocket natively, loopback in tests) with an AEAD layer keyed by the
invite code, reconnect with backoff; host/participant pollers.
