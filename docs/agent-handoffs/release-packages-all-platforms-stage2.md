# Release packages for all platforms: stage 2 (dry runs)

- Branch: `claude/project-thread-a5q88r`, PR #493. Tested heads: 2dc066e3 (dry run 2), 3aeb158d (dry run 3); landing head 12acb96e + this handoff.
- Roadmap: `build/release-packages-all-platforms` (target 4.1.0). Manifest: `docs/features/release-packages-all-platforms.json`.

## What changed since stage 1

- 158e39ac: engine jobs fetch template packages (`tools/pkg/fetch_templates.py`) before packaging the client.
- d34d5466: Android Gradle project is `dist/.temp/build/android/<exe>` (also fixed in `game-release.yml`).
- d8f043d7: `platform/web/smoke.mjs` ignores tagged engine log lines printed through `console.error` unless they carry a failure word.
- 3aeb158d: the iOS Simulator `.app` is found under `dist/ios/xcode/<config>-iphonesimulator` (CMake Xcode tree).
- The Release workflow was disabled by hand after v3.0.0; it was re-enabled through the API.

## Evidence (workflow_dispatch, publish=false)

- Dry run 2, run 49035413313 at 2dc066e3: info, engine-windows, engine-macos, engine-linux, android, web succeeded; ios failed on the app lookup (fixed in 3aeb158d). engine-macos ran on the own Mac runner: cmake is x86_64 under Rosetta, architectures set explicitly, `package_engine.py --mac-arch universal` reported 9 Mach-O files, all universal.
- Dry run 3, run 49056894320 at 3aeb158d: info, engine-linux, engine-macos, android (APK 107 MB, AAB 94 MB), ios (Simulator app zip 34 MB, path scan clean), web succeeded. engine-windows failed in main code (`apps/editor/core/ModelingOps.cpp` std::min vs the windows.h macro, MSVC C2589), not in this workflow; the same job passed in dry run 2. publish failed by design because a platform job failed.
- `python3 tools/release/test_release.py` at 12acb96e: exit 0 (`docs/evidence/release-packages-test-release-12acb96e.json`).

## Next

- Before tagging 4.1.0 bump `project(AIVERSE VERSION)`: the info job refuses a tag that differs from CMake (dry-run zips are named 4.0.0 for that reason).
- First real tag run creates the release; roadmap item flips to done after it.
- Privacy follow-up: public logs from the own Mac runner show the runner's location; move the runner into a neutrally named folder (asked the user).
