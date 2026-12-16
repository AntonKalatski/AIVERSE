# 5.0 local integration notes · 2026-12-16

Branch claude/project-thread-gn64qd. Fetched main at
67f600ec70bdb2fa0ddcb474bcec596bf4272d1b, merged into the branch in
5acb881b1ba7e629578ebc463cccf97e4faf31be. No CI, publication or push.
Do not replace unrelated roadmap entries. After combining records,
regenerate docs/devlog/live with python3 tools/site/build.py feed.

| Local scope | Commit | Record |
| --- | --- | --- |
| RU and EN cards, seven frames, generated feed | 844f5ed377e5f1cd2fa5989be361c3d19be4ed81 | docs/devlog/entries/2026-12-16-{splats-scans-studio,xr-recording-ray,reel-metal-recording}.json |
| Scans, saved map, Inspector, undo and redo | df93008cba3b92a49869e6c48a80b6088d101bf7 | docs/agent-handoffs/gaussian-splat-scenes-g6h.md |
| XR invalid input rejection | 6f878b6cd06b07964df79d17b615cfdfa4a58752 | apps/editor/core/XrOps.cpp and tests/xr/mcp_recording.py |
| XR numeric modes and binding tables | a8d92a095249437038458a06e185a3842ae5c446 | docs/agent-handoffs/xr-5-native.md |
| H.264, HEVC and audio timing | 8e456d69a742a6ea33c8ca394681f842565e9e73 | docs/evidence/reel-5-interop.json |
| Private arm64 Metal client and Windows link check | 8d51b0c54af365cf50aa8016ed66a46e1050e40d | docs/agent-handoffs/reel-android-sync.md |

These are independently repeatable parts of larger manifests. Full
readiness is open. Scans UI and exported lighting data do not establish
mesh shadows, in-game ambient appearance, streaming performance or
mobile and web coverage. XR needs a live hosted session and actual
device and performance checks. REEL needs Windows platform execution,
device coverage, the remaining inspector, graph and performance work
and full feature review. No phone, camera or microphone was used.
No engine computation was introduced in this verification pass.
Recheck the merged Mac tree and publication centrally.
