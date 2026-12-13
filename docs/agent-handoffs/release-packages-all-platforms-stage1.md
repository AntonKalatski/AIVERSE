# Release packages for all platforms: stage 1

Branch `claude/project-thread-a5q88r`, code commit `66b55e79` (on main `06ba516f`). Roadmap `build/release-packages-all-platforms`
(target 4.1.0, in-progress), manifest `docs/features/release-packages-all-platforms.json`.

## Why

- The 4.0.0 macOS package is x86_64 only: the Mac's cmake is an x86_64 build under Rosetta and nothing set
  `CMAKE_OSX_ARCHITECTURES`, so M-chip Macs run Studio through Rosetta.
- A release shipped only the Windows and macOS engine zips, made by hand.
- `release.yml` was the GAME release template (skirmish packaged per platform). Its v3.0.0 run failed
  (MSVC string limits, iOS link, web smoke timeout) and the workflow was then disabled by hand
  (`disabled_manually` in the Actions API), so no tag has run it since.

## What changed

- `.github/workflows/release.yml` is now the ENGINE release. Tag `v<x.y.z>` (must equal `project(AIVERSE VERSION)`):
  - `engine-windows` (windows-2022, MSVC, the package-engine.yml recipe), `engine-macos`
    (`tools/release/build_engine_mac.sh --arch universal`; own runner `aiverse-mac` when `AIVERSE_MAC_RUNNER=1`,
    else hosted macos-15), `engine-linux` (tools without Studio);
  - sample game = skirmish template: `android` (APK + AAB), `ios` (Simulator .app, Xcode build without signing,
    ad-hoc signed, path-scanned on the own Mac), `web` (zip + Chromium smoke);
  - `publish`: release notes from `docs/devlog/releases.json` (`release_assets.py notes`), `gh release create`
    (or only uploads when the release was made by hand), `gh release upload --clobber`, then
    `publish_builds.py --release <tag>` with the engine zips. A failed platform fails `publish` after the rest is
    uploaded; re-run failed jobs to add its files.
  - Manual run: input `ref` (default main), `publish` off = dry run of every package.
- `.github/workflows/game-release.yml`: the previous file, now manual only in this repo (a game repo adds the tag
  trigger); overview docs in 9 languages point to it.
- `tools/release/package_engine.py`: `--mac-arch universal|arm64` (default universal); every Mach-O under bin must
  hold arm64 (+ x86_64 for universal), x86_64-only is refused.
- `tools/release/build_engine_mac.sh`: Studio frontend, universal configure with `AIVERSE_PORTABLE_PATHS=ON`,
  Homebrew prefixes ignored, build, ad-hoc codesign of the bundles (`AIVERSE_CODESIGN_IDENTITY` for Developer ID),
  package. Build tree: CI checkout or `$BUILD_ROOT/release-macos-<arch>`; no internal-storage fallback.
- `tools/aiversebuild/main.cpp`: `--portable-paths` / env `AIVERSE_PORTABLE_PATHS=ON` → `-DAIVERSE_PORTABLE_PATHS`
  (always explicit ON/OFF so a reused cache follows).
- `tools/release/release_assets.py`: `version [--tag]`, `notes`, `scan-paths`.
- `docs/agents/contracts/release-site.md` §8: tag release, Mac script, arch check.

## Evidence

- `python3 tools/release/test_release.py` at `66b55e79`: pass
  (`docs/evidence/release-packages-test-release-66b55e79.json`).
- aiversebuild built on Linux (GCC, Release) at `66b55e79`; with a cmake shim the configure line carries
  `AIVERSE_PORTABLE_PATHS=ON` for `--portable-paths`, `OFF` by default, `ON` for env `AIVERSE_PORTABLE_PATHS=ON`.
- `actionlint` 1.7.7 on release.yml and game-release.yml: clean. `shellcheck` on build_engine_mac.sh: only SC1091 (info).
- NOT RUN: the workflow itself (dispatch needs the Release workflow enabled), the universal Mac build, iOS
  Simulator build, Android/web sample builds in this workflow.

## Next

1. Enable the Release workflow (`PUT /actions/workflows/release.yml/enable`), dispatch it on this branch with
   publish off, fix what fails, record the run.
2. Before tagging 4.1.0: bump `project(AIVERSE VERSION 4.1.0)` and write the `releases.json` entry, or the tag job
   refuses the tag / the notes fall back to `next.summaryEn`.
3. For the 4.1.0 notes: macOS package is universal; releases carry Android, iOS Simulator and web samples;
  `release.yml` (game template) is now `game-release.yml`.
