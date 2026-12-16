# AIVERSE 4.2.0

User go-ahead 2026-12-15 12:43 UTC (decision card in the release thread): the tag waits only for SHATTER D10,
FUR #575, the gcc -Werror fix #611, the TSan fix #609, the Studio build and the merged-tree Mac gate. Hardware checks
without hardware (XR headset, ARCore Depth, WebGPU in Firefox / Android Chrome, live mocap camera, REEL on Windows and
Android) and the leftovers (splats G7, RmlUi 6.3 #610) are deferred and listed in the notes as known limitations.
Blocker list: project file release-4.2.0/tag-blockers.md.

Release commit (branch claude/project-thread-y726n4, squashed into main): CMakeLists.txt declares 4.2.0 (this also
turns AIVERSE_VIDEO_MOCAP on by default); releases.json entry 4.2.0 (ru + en, `commit` = main 545f42b40, the SHATTER
D10 squash), `next` = 5.0.0 (moved from `later`); README badges in all 9 languages, AGENTS.md, release-site.md and
contracts index lines; roadmap build/engine-release-420 done; manifest docs/features/engine-release-420.json.
Notes draft kept in project file release-4.2.0/releases-entry-4.2.0.json.

Before this commit: main bba57e94 restored roadmap items lost in the #583 / #584 metadata merges (cloud-build and
release-packages-all-platforms back to done, four 5.0.0 items and android-bench-python back).

Roadmap items with target 4.2.0 still in-progress at the tag (their owners keep them open for device runs):
xr-ar, video-mocap, reel-video-playback, reel-clip-recording, gaussian-splat-scenes, terrain-season-cover,
rmlui-scroll-destruction, webgpu-tools-relative-dir.

Next: full Mac gate on this commit (quick gate + destruction_* + aiverse_compute_gpu_metal + aiverse_studio with
-DAIVERSE_BUILD_STUDIO_HTML5=ON), user confirmation, tag `v4.2.0` from the Mac (the cloud container cannot push
tags), release.yml, upload any missing assets, devlog entry, `tools/site/build.py feed`, Site check.
