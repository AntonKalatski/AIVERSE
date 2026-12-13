# Protected build — Stage 2: offline key derivation and the `--protect` build switch

Owner: pack. Feature manifest: `docs/features/protected-build.json`. Roadmap: build / `protected-build` (in-progress).
Builds on Stage 1 (`docs/agent-handoffs/protected-build-stage1.md`, encrypted RPAK payload codec, squash-merged to
main `c627f572`).

## What Stage 2 does

Wires the Stage 1 codec into the build tool and the runtime so an opt-in protected build actually ships an encrypted
`content.rpak` and the shipped binary can open it — while unprotected builds are byte-for-byte unchanged.

- **Offline "derived" key.** `aiversebuild --protect` (or `protection.enabled` in `game.json`) generates a random
  per-build 32-byte key, seals the pack with it (Stage 1 `WriteOptions{encrypt,key}`), and compiles a **scrambled**
  copy of the key into the project binary via the CMake cache var `AIVERSE_PROTECTED_KEY`. The key is never stored
  beside the data and never written to the pack.
- `engine/pack/ProtectedKey.{h,cpp}` — `scrambleKey()` XORs the key with a BLAKE2b keystream of a fixed in-code
  secret (symmetric), and `protectedBuildKey()` returns the reconstructed key when `AIVERSE_PROTECTED_KEY` is
  defined, else `nullptr`. Honest limitation: a determined reverse-engineer can recover the key from the binary;
  this defeats a *generic* auto-unpacker and a bare asset copy, not a targeted attacker. `server` keySource (online
  activation, key never in the binary) is a later stage.
- `engine/pack/PackCrypto` gains `randomKey()` using OS entropy (`BCryptGenRandom` / `arc4random` / `getrandom` /
  `/dev/urandom`; aborts if none).
- Runtime mount wired to the key: `engine/platform/PlatformCommon.cpp` (`mountSource`) and
  `engine/platform/ContentReader.cpp` now pass `pack::protectedBuildKey()` to `Pack::open` / `Pack::openFile`.
  Android goes through the shared `mountSource`, so it is covered.
- `tools/aiversebuild/main.cpp`: `--protect` flag and `protection` block in `game.json`; dies on a Debug protected
  build and on `keySource != "derived"` (server not implemented yet); injects the scrambled key into `cmakeVars`.
- CMake: `aiverse_crypto` also compiles `ProtectedKey.cpp`; new `AIVERSE_PROTECTED_KEY` cache var →
  `target_compile_definitions(aiverse_pack …)` only when non-empty. Default behaviour unchanged.

## Changed paths

engine/pack/ProtectedKey.h, engine/pack/ProtectedKey.cpp, engine/pack/PackCrypto.h, engine/pack/PackCrypto.cpp,
engine/platform/PlatformCommon.cpp, engine/platform/ContentReader.cpp, tools/aiversebuild/main.cpp,
tests/tests_content.cpp, CMakeLists.txt, docs/features/protected-build.json.

## Verification (Linux x86_64, gcc 13, this branch)

- Focused builds: `aiverse_crypto`, `aiverse_pack` (now with ProtectedKey.cpp), `aiverse_net`, and the
  `aiversebuild` + `assetpipe` tools all build and link.
- Standalone key checks: `scrambleKey` symmetric and non-identity (incl. an all-zero key); `protectedBuildKey()`
  is `nullptr` without the define; with `-DAIVERSE_PROTECTED_KEY=<scrambled bytes>` it reconstructs the key and
  opens an encrypted pack. PASS.
- **End-to-end via the build tool:** `aiversebuild --project demos/material-techniques --engine . --target linux
  --protect` printed "защищённая сборка включена (keySource: derived)" and produced an encrypted `content.rpak`.
  Inspection: protected pack → `encrypted=1`, read without key fails, plaintext marker absent; the same project
  built without `--protect` → `encrypted=0`, reads normally, plaintext still absent. Confirmed on Linux.
- Registered test `TEST(protected_key_scramble)` added to `tests/tests_content.cpp` (built into `aiverse_tests`).

## NOT RUN here (hand to the Mac thread)

- **Mac quick gate on the merged tree is mandatory before main** — not run on Linux. Full `aiverse_tests` (incl.
  `pack_encrypted_round_trip` and `protected_key_scramble`) must build and pass on Mac.
- A real protected project build on Android/iOS (reader opening the encrypted pack on device) not exercised yet.
- `tools/agents/evidence.py` report for the C++ tests not recorded yet; manifest `tests` dimension stays not_run.

## Next stages

- Stage 3: symbol stripping / hidden visibility per native target; `wasm-opt` strip for web (gated under protection).
- Later: `server` keySource (online activation), TOC encryption, integrity self-check (contentHash) + build
  signature, Studio BuildWindow UI (protection + obfuscation toggles with mode descriptions and outcomes),
  native-module LLVM obfuscation.
