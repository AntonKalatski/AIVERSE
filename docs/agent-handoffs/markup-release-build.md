# MARKUP in a Release build (handoff)

Branch: `claude/project-thread-c97vtr`. User rule (2026-12-12): a "MARKUP in Release build" checkbox with a red sign;
also in the build skill. Coordinator: think how it combines with the protected build. Decision: refused together.

## What changed
- CMake `AIVERSE_MARKUP_RELEASE` (OFF): global `AIVERSE_MARKUP_RELEASE=1`; FATAL_ERROR with any `AIVERSE_PROTECT*`;
  bridge identity and `aiverse_meta_codec` also in Release when on.
- Every MARKUP guard in engine/, apps/client/, platform/ (86 + DeviceClient.h) is now
  `!defined(NDEBUG) || defined(AIVERSE_MARKUP_RELEASE)`: identical when the option is off. Studio (apps/studio-native,
  apps/editor) guards untouched. All guarded blocks were checked to be MARKUP/LivePatch/bridge code.
- aiversebuild: `--markup-release` and game.json `markup.release`; red console warning; `--markup` and the bridge allowed
  in Release then; Android release variant trusts the bridge CA (base-config) when `--bridge-ca`; protection refused.
- Studio: card "MARKUP in Release" (BuildMarkup.tsx, buildMarkupLogic.ts), native `studio.buildMarkup`
  (game.json `markup`), protection apply refused while it is on and vice versa. MCP `build_start {markupRelease}`.
- Docs: docs/markup.md "MARKUP in a Release build", docs/protected-build.md, skill aiverse-release-build step 3b (c).

## Evidence (Linux)
- CMake configure with `-DAIVERSE_MARKUP_RELEASE=ON -DAIVERSE_PROTECT_STRIP=ON`: stops with the refusal message.
- Syntax check of the 13 touched Linux TUs with `-DNDEBUG -DAIVERSE_MARKUP_RELEASE=1`: 0 errors; aiversebuild main.cpp,
  Workspace.cpp, StudioSession.cpp syntax checks: 0 errors.
- Studio: `tests/buildMarkup.test.mjs` + `tests/buildProtection.test.mjs` 7/7, `tsc --noEmit` clean; card capture.
- Release build (CMAKE_BUILD_TYPE=Release, NDEBUG) of AiverseGame with the option and the bridge identity: 1030/1030, 0 errors. Run under Xvfb (Vulkan/lavapipe) with the MARKUP E2E driver: pause, mark, pair, Send to Agent, agent Kind Object spawn proposal, preview verified, Accept, receipt recorded (step 11).

## Not run
Mac quick gate, Windows, Android release APK with the bridge CA, iOS, web.
