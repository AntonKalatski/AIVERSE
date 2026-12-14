# iOS content in the .app — handoff

Owner: build. Branch `claude/project-thread-6whn87-ios`, commit `8f942da62` on main 495dbfe4.

## Problem (Mac check of main 495dbfe4, mushrooms, iOS Simulator Release)

The .app had no `content/content.rpak`: the POST_BUILD copy used `$<TARGET_BUNDLE_DIR>`, which for an Xcode
iOS target contains `${EFFECTIVE_PLATFORM_NAME}`; inside a VERBATIM custom command Xcode does not expand it,
so content landed in `ios/xcode/Release${EFFECTIVE_PLATFORM_NAME}/<Game>.app/content/` and the menu said
"game.json not found in content". Older than the build-size work (Debug device builds had the same folder).

## Fix

- `platform/ios/BundleContent.cmake`: runs as the POST_BUILD step of Xcode iOS clients, takes the bundle from
  `TARGET_BUILD_DIR`/`UNLOCALIZED_RESOURCES_FOLDER_PATH`, copies the pack (removing earlier loose files) or
  the loose content + engine assets (dropping Builds, logs and project files).
- `CMakeLists.txt`: Xcode iOS uses that script for both pack and loose content; macOS and the iOS renderbench
  museum path are unchanged.
- `tools/aiversebuild` iOS step: after the simulator build, fails if no `.app` in
  `<config>-iphonesimulator` holds `content/content.rpak` (or `content/game.json` with --no-pack).

## Tests

- Script run with a simulated Xcode environment on Linux: pack mode and loose mode put the files inside the .app,
  project files and Builds dropped; without Xcode's environment it fails with a clear message.
- CMake reconfigure of a Linux tree (file parses); aiversebuild rebuilt without warnings.
- NOT RUN: real Xcode iOS build (needs the Mac, asked via coordinator after landing).
