# Protected build — Stage 1: encrypted resource codec in RPAK

Owner: pack. Feature manifest: `docs/features/protected-build.json`. Roadmap: build / `protected-build` (in-progress).
Design proposal (threat model, layers, plan): shared with the user as a document; summary below.

## Threat model (confirmed by the user, 2026-12-11)

Raise the cost of **AI-assisted automatic unpacking of data and copying the game**, not stop cheating. Making
extraction impossible is not achievable (anything on the device is reachable); the goal is to make a generic
auto-unpacker not work and a bare copy not run. Platforms by priority: Android → iOS → PC → web. Offline/online
is per project. Protection is opt-in and off by default; it is a build option, the engine stays neutral.

## What Stage 1 does

An optional encrypted payload codec in the `.rpak` container (`engine/pack`). When a pack is built with encryption,
every entry's stored payload (after the existing Stored/Zstd step) is AEAD-sealed; the reader decrypts lazily, into
memory, on each `read()`. A generic `assetpipe extract` / archive unpacker no longer yields asset bytes without the
key. The TOC stays in the clear in this version (paths visible, bytes not) — TOC encryption is a later stage.

- `engine/pack/PackCrypto.{h,cpp}` — neutral primitive: `sealBytes` / `openBytes` (XChaCha20-Poly1305 via
  Monocypher) and `deriveNonce(contentHash, chunk, offset)`. Host/packaging code only; never the simulation/ECS.
- Nonce is derived from the build's content hash and the blob's location (chunk + offset). Unique per distinct
  blob within a build and shared by de-duplicated blobs, so the single stored ciphertext decodes for every entry
  that shares it, and the same (key, nonce) never seals two different plaintexts as long as the key is bound to the
  build (key derivation is Stage 2). The pack stores **no key and no salt**; output stays byte-reproducible.
- Format: new header flag `kFlagEncrypted` (1<<2). `storedSize` counts the sealed bytes (inner stored + 16-byte
  MAC). Reader validates the inner size and rejects a wrong key / tampered byte via the MAC.
- `Pack::open` / `Pack::openFile` gain a `const Key*` overload (null key still opens; an encrypted pack opened
  without a key reads its TOC but fails every `read()` with a clear message). `WriteOptions{encrypt,key}` seals.
- CMake: new `aiverse_crypto` STATIC library compiles `third_party/monocypher/monocypher.c` **once**; `aiverse_net`
  and `aiverse_pack` both link it (removed the second monocypher.c compile from `aiverse_net`). Prevents a
  duplicate-symbol link when a binary uses both nets and packs.

## Changed paths

engine/pack/PackCrypto.h, engine/pack/PackCrypto.cpp, engine/pack/Pack.h, engine/pack/Pack.cpp,
engine/pack/PackWriter.h, engine/pack/PackWriter.cpp, tests/tests_content.cpp, CMakeLists.txt,
docs/features/protected-build.json, docs/agents/feature-policy.json, docs/devlog/systems.json.

## Verification (Linux x86_64, gcc 13, this branch)

- Focused in-tree build with Ninja, Release: targets `aiverse_crypto`, `aiverse_pack` and `aiverse_net` all
  build and link (confirms the shared-crypto refactor; `aiverse_net` compiles with Monocypher moved out).
- Standalone round-trip of the changed pack code (`engine/pack/{Pack,PackWriter,PackCrypto,Sha256}.cpp` +
  monocypher + zstd): PASS. Covers correct-key round-trip, a Zstd-codec file, a Stored-codec file, a
  de-duplicated blob, no-key (paths visible / read fails), wrong key (AEAD rejects), a flipped ciphertext byte
  (MAC rejects), and that an unencrypted pack still reads. Plaintext markers absent from the sealed bytes;
  two builds with the same key are byte-identical.
- Registered test `TEST(pack_encrypted_round_trip)` added to `tests/tests_content.cpp` (built into
  `aiverse_tests`), same assertions.

## NOT RUN here (hand to the Mac thread)

- **Mac quick gate on the merged tree is mandatory before main** — not run on Linux. The full `aiverse_tests`
  target (incl. `pack_encrypted_round_trip`) must build and pass on Mac. iOS/Android build of the reader path
  not exercised yet.
- `tools/agents/evidence.py` report for the C++ test is not recorded yet (needs a built `aiverse_tests`); the
  manifest `tests` dimension stays not_run until a real report lands.

## Next stages

- Stage 2: key derivation — `keySource: derived` (runtime from several in-code sources) and `server`
  (online activation; a bare copy won't run). `protection` block in `game.json` + `aiversebuild --protect`.
- Stage 3: symbol stripping / hidden visibility per native target; `wasm-opt` strip for web.
- Later: TOC encryption, integrity self-check (contentHash) + build signature, Studio BuildWindow UI
  (protection + obfuscation toggles, mode descriptions), native-module obfuscation.
