# Protected build — Stage 5: hardening around the cipher, shorter plaintext window

Owner: pack / build / Studio (texture loaders touched under the render-resources contract). Manifest
`docs/features/protected-build.json`; feature doc `docs/protected-build.md` ("Hardening around the cipher").
Builds on Stage 4 (`protected-build-stage4.md`). User decision: no custom cipher; land after the 3.3.0
release candidate is cut, after the merged-tree Mac quick gate.

## Commits (branch work)

- `e5fbabd7` per-build key layout, pack binding, masked key and wiped pack buffers, forced verify, no loose
  files in protected builds, anti-debug runtime, aiversebuild + CMake variables, unit test.
- `b307aa61` texture plaintext wipe after upload, Studio anti-debug checkbox, docs, skill.
- This handoff + manifest in a separate commit.

## What Stage 5 does

- **Per-build key layout** (`engine/pack/ProtectedKey`): `KeyLayout{share, perm}`, `randomKeyLayout`,
  `wrapBuildKey` / `unwrapBuildKey`. The offline key or the online build secret is compiled in as
  `stored[perm[i]] = k[i]^share[i]^pad[i]`; `AIVERSE_PROTECT_SHARE/_PERM` are new per build.
  `protectedBuildKey(Key&)` (bool, was `const Key*`); `#error` if the key is defined without the layout.
- **Pack** (`engine/pack/Pack`): key kept XOR-masked between reads, unmasked per read and wiped; decrypt and
  decompress buffers wiped (`wipeBytes`, `wipeString` in PackCrypto); `tocDigest()` = BLAKE2b-256 over header +
  raw TOC of an encrypted pack; `setVerifyReads(true)` forces hash checks.
- **Binding** `acceptProtectedPack(pack, why)`: protected builds refuse unencrypted packs and packs whose digest
  differs from `AIVERSE_PROTECT_CONTENT`; used by `PlatformCommon` mountSource ("Game content rejected: …
  Reinstall the game.") and `ContentReader`. `readContentFile` has no loose-file fallback in protected builds
  (common and Android AAsset paths).
- **Anti-debug** `protection.antiDebug` → `AIVERSE_PROTECT_ANTIDEBUG`; `debuggerAttached()` (Win32, Apple
  `P_TRACED`, Linux/Android `TracerPid`; off on Emscripten). Checked before the key is unwrapped.
- **Textures**: `engine/render/TextureCache.cpp` (2D resolve, atlas pages, atlased originals, stb decode buffer)
  and `engine/render/Model.cpp` (shared texture cache owner copy, model image release after upload) zero the
  plaintext in protected builds. Shared const `sharedRgba` buffers (alpha pick, VT) are not wiped.
- **aiversebuild**: emits SHARE / PERM / ANTIDEBUG (`protectVar`) and the per-target CONTENT digest (`packVar`,
  from the built pack); `--no-pack` and `--precompile-metal` refuse protection.
- **Studio**: "Refuse to run under a debugger" checkbox with its description; native validation accepts
  `antiDebug`. Captures: `protected-build/basic-antidebug.png`, `narrow-260-antidebug.png` (project files).

## Verification (Linux x86_64, real runs)

- Standalone run of `pack_encrypted_round_trip`, `protected_key_scramble`, `protected_key_layout_and_binding`
  (new), `protected_server_grant` against the rebuilt `aiverse_pack`: ALL PASS.
- Offline e2e: real `aiversebuild --target linux` of a copy of `demos/material-techniques` with
  `keySource: "derived", antiDebug: true` (stopped after configure). CMakeCache had KEY, SHARE, PERM, CONTENT,
  ANTIDEBUG=1. A harness compiled with exactly those defines: key unwrapped, own `content.rpak` accepted and
  `game.json` read with forced verify; a byte-flipped pack, an unencrypted pack and a pack sealed with the same
  key but other content were all refused; no plaintext game id in the pack. ALL PASS.
- Debugger: the same binary reports `attached=0` normally and `attached=1` under `strace`.
- Online e2e with the layout-wrapped secret: grant fetched from `key_server.py`, unlocked, pack accepted and
  read; server down → refused. ALL PASS.
- `Model.cpp` and `TextureCache.cpp` objects compile in the configured Linux client tree.
- Studio web: `typecheck` PASS, `build` PASS, `test:shell` 68/68; card captured at 640 and 260 px, no console
  errors.
- Not run here: full `aiverse_tests`, Windows (MinGW/MSVC) and Emscripten compiles of `ProtectedKey.cpp`,
  `StudioSession.cpp` compile, device runs. These go to the merged-tree Mac quick gate (macOS, iOS, Android).

## Follow-up from the Stage 4 Mac gate notes

- Key server URL was plaintext in the binary (`strings` found it): now masked with the build's layout
  (`maskWithLayout`, aiversebuild masks, runtime unmasks). Re-run online e2e with a fresh build: `strings` on
  the harness binary and object finds 0 hits for the URL; grant fetched, pack accepted and read: ALL PASS.
- `[pack] mounted …` now says "locked: no key, reads fail" when an encrypted pack mounts without a key.
- Unit test: mask round trip added to `protected_key_layout_and_binding` (standalone run ALL PASS).

## Next

- Mac quick gate on the merged tree; land with a squash after the 3.3.0 candidate is cut.
- Later: TOC encryption, Web online key, desktop executable self-hash, LLVM obfuscation of marked modules.
