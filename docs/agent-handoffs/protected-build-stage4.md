# Protected build — Stage 4: online key from a key server + Studio Protection card

Owner: pack / build / Studio. Manifest `docs/features/protected-build.json`; roadmap build / `protected-build`.
Feature doc: `docs/protected-build.md` (settings, modes, split-key scheme, key server protocol). Builds on
Stage 3 (`protected-build-stage3.md`, landed to main `847280ca`).

## What Stage 4 does

- **Online key, split key.** `keySource: "server"`: the binary carries only a scrambled build secret S, a build
  id, an 8-byte key check and the key server URL; the server holds the grant `{nonce, wrapped = K xor pad(S,
  build, nonce)}`. Neither alone opens the pack. `engine/pack/ProtectedKey.{h,cpp}`: `wrapServerKey`,
  `keyCheck`, `grantJson` / `parseGrant`, `unlockGrant`, `validKeyServerUrl`, `protectedServerConfig()` and a
  blocking `fetchServerGrant()` over `engine/pack/http` (native; web refuses).
- **Runtime.** `engine/platform/ProtectedContent.h` `protectedContentKey()` (thread-safe, once per process): cached
  grant under `userDataDir()/protected/`, else the key server; used by the pack mount, then published as
  `pack::activatedContentKey()` for `ContentReader` (aiverse_content_reader does not link the platform runtime).
  `platform::protectionStatus()` (Platform.h); `GameClient` shows its error instead of "game.json not found".
- **Build tool.** keySource `server` + `keyServer`; grant file `<out>/protected-keys/…json` (not for estimates);
  CMake `AIVERSE_PROTECT_SERVER_URL/_BUILD_ID/_KCV/_CACHE`; Web refuses server keys; `protection.stripSymbols`;
  Debug of a protected project builds unprotected (explicit `--protect` + Debug still fails).
- **Reference key server** `tools/protected_build/key_server.py` (grants folder, `--revoke`).
- **Studio** Build panel → Protection card (`BuildProtection.tsx`, pure logic `buildProtectionLogic.ts`): mode
  Off / Basic / Strengthened with what it does, result and cost; strip checkbox; key server; offline start;
  Debug / Web / missing-server warnings. Native `studio.buildProtection` (StudioSession.cpp, revision-checked,
  validated, `set_manifest` path `protection`); `studio.buildInfo` returns `protection` + `protectionRevision`.
- **MCP** `build_start {protect: true}` (Release only). **Skill** `aiverse-release-build` step 3c rewritten.

## Verification (Linux x86_64, this branch)

- `TEST(protected_server_grant)` body run standalone: ALL PASS (round trip, wrong secret, tampered grant, other
  build, malformed / foreign replies, hex).
- End-to-end: real `aiversebuild --target linux` of a copy of `demos/material-techniques` with
  `keySource: "server"` (stopped after the native CMake configure). Its CMakeCache had the server URL, build id,
  kcv, scrambled secret and `AIVERSE_PROTECT_STRIP=ON`; the grant file was written outside the target folder.
  A harness compiled with exactly those defines against the reference server: grant fetched, key check passed,
  the build's encrypted `content.rpak` opened and `game.json` read; without activation it does not read. Server
  down → "no connection to the key server"; `--revoke` → "refused activation (HTTP 410)". No key compiled in.
- Build tool rules: Debug estimate skips protection with a note; `--protect` + Debug fails; web + server key
  fails; `http://example.com` and `http://localhost.evil.com` rejected; estimates write no grant file.
- Studio web: `npm run typecheck` PASS, `npm run build` PASS, `npm run test:shell` 68/68 (incl. new
  `tests/buildProtection.test.mjs`, 5 tests). Real captures of the card (Off, Basic, Strengthened, Web+Debug
  warnings, 260 px) rendered from the real component and theme in Vite + Chromium; no console errors.
- `g++ -fsyntax-only`: StudioSession.cpp, Workspace.cpp, PlatformCommon.cpp, ContentReader.cpp, aiversebuild.

## Mac gate fix (after dda5638b)

First Mac quick gate was RED at link: `aiverse_content_reader` referenced `platform::protectedContentKey()` from
the platform runtime, which 21 targets (aiverse_tests, headless, modeling, …) do not link. Fixed: ContentReader
uses `pack::protectedBuildKey()` or `pack::activatedContentKey()` (aiverse_pack); the platform layer publishes the
key after activation. Verified on Linux: a program linking only content_reader + pack + crypto + zstd links and runs.

## NOT RUN here

- **Mac quick gate on the merged tree** (full `aiverse_tests` incl. `protected_server_grant`, Studio native build).
- A full protected client build that activates on a device (Android/iOS/desktop) against a key server; the macOS
  WKWebView Build panel with the card; Windows WinHTTP path. `GameClient.cpp` change only syntax-reviewed (its
  standalone check needs RmlUi headers).

## Next

Web online key (activate in the loader), TOC encryption, executable self-check + signature, anti-debug,
LLVM obfuscation of marked native modules.
