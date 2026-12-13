# Protected build — Stage 6 (4.1.0): sealed TOC, online key for Web, native code obfuscation

Owner: pack / build / platform web / Studio. Manifest `docs/features/protected-build.json`; feature doc
`docs/protected-build.md` (Stage 6 sections). Builds on Stage 5 (`protected-build-stage5.md`, main `09df5b44`).
User decision 2026-12-12: the remaining protection items go into 4.1.0.

## Commits (branch claude/project-thread-jrjsg0, on main 9803bfd4)

- `d638454c` sealed table of contents (kFlagTocEncrypted, tocNonce, WriteOptions::encryptToc), tests.
- `bf567e4f` Web online key (platform/web/protect-activate.js, EM_JS grant hand-off, key_server.py CORS),
  engine/core/Obfuscate.h + per-build seed + lld code-layout shuffle, Studio obfuscateCode.
- `acec6cc6` merge (strategy ours) of the landed Stage 4/5 branch history, no content change.
- `75142987` docs, release-build skill, Studio wording. `e8cefc50` Web page shows the protection error.

## What it does

- **Sealed TOC.** New protected packs AEAD-seal the stored TOC with the build key (own nonce domain). Without the
  key `Pack::open` fails and no file name, size or chunk is visible. Old protected packs (open TOC) still open.
  aiversebuild opens the built pack with the key for the content digest.
- **Web online key.** `keySource: "server"` works for Web: aiversebuild writes `gen/protect-activate.js`
  (URL, build id, game id, cache flag) and links it with `--pre-js` (`AIVERSE_WEB_PRE_JS`). The page activates in
  `preRun` (run dependency), stores the grant in localStorage when `offlineAfterActivation`; the module reads
  `Module.aiverseGrant` in `fetchServerGrant` and unwraps it as on native; a grant that does not unlock is
  forgotten. `key_server.py --allow-origin` answers CORS + preflight. Failures reach the page
  (`Module.aiverseFatal`, shell.html).
- **Native code obfuscation** (`obfuscateCode`, default on while protected). `AIVERSE_PROTECT_OBF_SEED` →
  `AIVERSE_OBFUSCATE` + `AIVERSE_OBF_SEED` for aiverse_pack and every project native module;
  `AIVERSE_OBF(...)`, `AIVERSE_OBF_U32/U64` hide literals / constants (compile-time XOR, volatile key read).
  The protection code's domain strings and scramble secret use it. With lld (Android; Linux if `-fuse-ld=lld`
  links): `-ffunction-sections` + `--shuffle-sections=.text.*=<seed>`. No control-flow flattening (needs an LLVM
  pass plugin; Apple clang cannot load one) — documented.

## Verification (Linux x86_64 + Emscripten 3.1.70, real runs)

- Standalone run of `pack_encrypted_round_trip` (sealed TOC: no names in bytes, no key / wrong key / flipped TOC
  byte refused, open-TOC variant still readable), `protected_key_scramble`, `protected_key_layout_and_binding`,
  `protected_server_grant`: ALL PASS.
- Offline e2e: real `aiversebuild --target linux` (derived key; stopped after configure; CMake log shows
  "per-build code layout on", OBF seed set, lld found). Harness with the build's defines and the pack objects
  compiled with AIVERSE_OBFUSCATE: own pack accepted and read, tampered / unencrypted / foreign packs refused,
  no file names in the pack, no "aiverse-protect" strings and no scramble-secret word in the objects: ALL PASS.
  Two links with different shuffle seeds differ in ~1 MB of bytes and both run.
- Web e2e: full `aiversebuild --target web --config Release` of a copy of `demos/material-techniques` with
  `keySource: "server"` (Emscripten 3.1.70), served locally, Chromium + SwiftShader, reference key server with
  `--allow-origin`: (A) first visit activates (OPTIONS 204, POST 200), pack mounts, the game menu shows the
  game's name from the sealed pack; (B) same browser, server down: starts from the localStorage grant;
  (C) new browser, server down: "Activation failed: no connection to the key server…" shown on the page;
  (D) build revoked: "key server refused activation (HTTP 410)". No file names in index.data, no
  "aiverse-protect" strings in index.wasm. Captures: project files `protected-build/web-online-key-*.png`.
- Pre-js in isolation (Chromium): no CORS → refused, CORS → grant, revoked → 410, server down → no connection.
- Studio web: typecheck PASS, build PASS, test:shell 68/68; card captured (`basic-obfuscate.png`,
  `strengthened-web.png`), no console errors.
- Not run here: full aiverse_tests, macOS/iOS/Windows/Android compiles of the new code (Obfuscate.h with Apple
  clang / MSVC, Android lld shuffle flag), device runs. Merged-tree Mac quick gate required.

## Next

- Mac quick gate (+ Android build with the shuffle flag), squash to main, site devlog + roadmap.
- Later: desktop executable self-hash; control-flow flattening only if a toolchain-portable route appears.
