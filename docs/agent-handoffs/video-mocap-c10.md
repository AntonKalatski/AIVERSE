# Video mocap (MIMIC) — stage C10 handoff: real footage, docs, devlog

- Branch: `claude/project-thread-3361bp`, stage commit + main merge `1e8cbadd`. Evidence:
  `docs/evidence/video-mocap-c10-merged-linux.json`.
- Area rules: [docs/agents/motionweave.md](../agents/motionweave.md) section "Video mocap (MIMIC)".

## What changed

- User guide `docs/video-mocap.md` (pipeline, Studio window, MCP table, MediaPipe sidecar, footage advice, limits).
- `FootContacts.h processFeet`: foot locking is reverted when it raises the slide metric (camera following the
  subject made lock worse on real footage); `FootReport::lockReverted`, `mocap_process` feet report `lockKept`.
- `MocapOps.cpp`: lifted tracks (meta steps contain "lift") are never treated as hip-centred, in `mocap_process` and in
  `mocap_get contacts`; test asserts `hipCentred is False` for the lifted capture.
- Studio panel: the world (camera) view fits the largest per-frame body extent and centres on the current frame, so a
  subject walking several metres stays visible; caption "camera view (metres)"; node test for a subject crossing metres.
- Devlog entry `docs/devlog/entries/2026-12-13-video-mocap.json` with three panel frames in
  `docs/devlog/media/2026-12-13-video-mocap/`; `build.py feed` regenerated. Roadmap item stays `in-progress` until the
  flag goes ON at the 4.2.0 release.

## Real footage check (Linux container)

Two Mixkit clips (Mixkit Stock Video Free License, credited in the devlog entry; the clips are not committed):
4855 man walking side-on (camera pans), 32743 woman walking three-quarter. MediaPipe sidecar found the person on
356/356 and 386/386 frames (world and image landmarks). World tracks: man 24 contacts, lock reverted (slide would rise),
solve dry run 5696 keys onto the test rig; woman 9 contacts, slide 0.099 -> 0.0016 m/s. Lifted image tracks: man depth
2.25 m (only 2 contacts, panning camera), woman depth 2.46 m, 14 contacts, slide 0.244 -> 0 m/s.

Not run: Mac / Metal / Android / iOS, native Studio WebView, a real webcam, real RTMPose weights (huggingface is blocked).

## Next

At the 4.2.0 release: flag `AIVERSE_VIDEO_MOCAP` ON by default, roadmap item `video-mocap` -> done, Mac gate via the
coordinator. Later: live webcam once REEL camera capture (V3) lands; real RTMPose weights test on a device.
