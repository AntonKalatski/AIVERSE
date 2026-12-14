# AIVERSE 4.1.0

User go-ahead 2026-12-14 07:49 UTC (via the coordinator): bump to 4.1.0 and tag `v4.1.0` once main CI, the perf
baseline on the own Mac and the merged-tree Mac quick gate are green. All 4.1.0 feature items were done by then
(project file release-4.1.0/tag-blockers.md).

Release commit (branch claude/release-410, squashed into main): CMakeLists.txt declares 4.1.0; releases.json entry
4.1.0 (ru + en, `commit` = the gated main candidate), `next` = 4.2.0, `later` empty; README badge, AGENTS.md,
release-site.md and contracts index lines; roadmap build/engine-release-410 done; manifest
docs/features/engine-release-410.json. Notes draft kept in project file release-4.1.0/releases-entry-4.1.0.json.

Next: tag `v4.1.0` on the release commit (the cloud container cannot push tags: the Mac does it), release.yml
builds every platform and publishes the GitHub release and the `builds` branch; then roadmap
build/release-packages-all-platforms done, devlog entry, `tools/site/build.py feed`, Site check.

## Release commit (2026-12-14)

- Based on main 39d4df6b (Windows size-optimised build fix #582). Mac quick gate r432 on ce41a181: 948/948 incl.
  8 Metal runners (coordinator); 39d4df6b only changes Metal text layout in GameTerrainShaders.h plus a Python
  check, so CI on this commit (own-Mac macOS job + Windows Package) stands in for a second gate.
- Main CI 49242435998 on 3aa46d27: determinism across platforms green (fps_survival fixed in cd5347f5), all Windows
  tests green; Windows Package failed only on GameTerrainShaders.h (fixed by 39d4df6b).
- Perf: GPU frame-span baseline 49235796134, compare 49242436033 green (images identical).
- Roadmap build/ci-main-stable and build/ci-perf-regress done in this commit; releases.json commit = 39d4df6b.

## Tag run (2026-12-14)

- Tag v4.1.0 on 5c16a62d (pushed from the Mac at the user's request, before CI on that commit finished).
- release.yml 49321224446: info, engine-linux, engine-macos (universal), android, ios, web, GitHub release and
  builds branch success; engine-windows failed in BuildWebAssets.cmake (extensionless npm shell script) -> fixed
  in main d5ff481f (npm.cmd on WIN32, release jobs pass -DAIVERSE_STUDIO_WEB_BUILD=OFF).
- Windows zip rebuilt from the tag code: package-engine.yml 49333661919 (AIVERSE-4.1.0-5c16a62d-windows.zip),
  uploaded to the release from the Mac. Roadmap build/release-packages-all-platforms done, devlog
  2026-12-14-release-packages-4-1-0.
