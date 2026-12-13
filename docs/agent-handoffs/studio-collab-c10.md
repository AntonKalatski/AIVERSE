# studio-collab — C10 handoff (browser Studio as a session participant)

Branch: claude/project-thread-67xo7i. Code commit: a2b6c5f7. User decision 2026-12-13: "Делать сейчас".

What:
- `apps/studio-web/src/collab/xchacha.ts`: XChaCha20-Poly1305 (HChaCha20, ChaCha20 DJB layout, Poly1305 in BigInt),
  same bytes as Monocypher `crypto_aead_lock`.
- `doc.ts`: port of `engine/collab/Document` (paths with `#id`, apply / inverse / effectHolds / diff / equivalent,
  encodeOp / decodeOp validating hostile input).
- `client.ts`: port of `collab::Client` (hello, welcome with resume and acked, op / reject / presence / leave,
  pending rebase, per-author undo skipping overwritten steps, presence sanitizer, change codec).
- `link.ts`: invite parse, sealed frames ('M'/'E', 1 MiB parts, 256 MiB line cap), challenge and direction ads,
  relay join hello, reconnect 250 ms .. 5 s; addresses ws://, wss://, relay+ws://host:port/<room>,
  relay+wss://host[/path]/<room>.
- `mapView.ts` (Hierarchy rows, Inspector fields, field/move/remove ops), `webSession.ts` (the browser session),
  `webCollabMock.ts` (mockInvoke routes studio.collab* always and scene methods while active), `webAddress.ts`.
- `src/mock.ts`: asks webCollabInvoke first; old "requires native" collab stubs removed.
- `CollabPanel.tsx`: in a browser shows a join-only form with optional Address; hosting, recovery, View/Follow
  and files stay desktop-only. `types.ts`: `studio.collabJoin {address?}` (browser only).
- `tests/collab/collab_web_host.cpp` -> `aiverse_collab_web_host` (native host + native participant + optional
  in-process relay, line commands); CTest `collab_web_interop` runs the Node test against it when node exists.
- docs/collab.md "Browser participant (C10)", stages table; skill rule 7; manifest paths.

Tests (real, Linux x86_64, recorded on a2b6c5f7, exit 0):
- docs/evidence/studio-collab-c10-interop-linux.json: 7/7 (frames, addresses, crypto equal to Monocypher over 10
  size cases, browser joins native session directly and through the relay with edits both ways, insert/remove/undo,
  presence, convergence of host + native + browser replicas, wrong key never joins, Studio mock routing).
- docs/evidence/studio-collab-c10-mapview-linux.json: 7/7 (pure map view, ops, presence, client rebase/undo, addresses).
- docs/evidence/studio-collab-c10-typecheck-linux.json: tsc -p apps/studio-web --noEmit.
- Also run, not recorded: npm run test:shell 98/98, test:dock 86/86, vite build OK; CTest collab_web_interop PASS;
  real Chromium (Playwright) on `npm run dev`: joined a native host, Hierarchy showed the shared entities with the
  native participant's rename, the browser selection reached the host as presence.
Not run: Mac quick gate; a browser on an HTTPS page through a TLS proxy (only the address mapping is tested);
desktop Studio drawing the browser participant's selection (native presence path unchanged).

Next: C9 devlog with frames (the browser frame can be captured on Linux), roadmap done, site.
