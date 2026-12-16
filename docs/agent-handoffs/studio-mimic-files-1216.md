# MIMIC file acceptance on ARM64 Studio, 2026-12-16

Tested 6131a61588c0fa991cf1856c291e029bcf4e4869 on claude/project-thread-fqlwc9.
Report commit c639238b889fb0a52df84171d2f6e6fd366b06d6.
See docs/evidence/studio-mimic-files-1216.json for the complete invocation
and docs/evidence/studio-mimic-files-1216.log.txt for the recorded output.
Only acceptance records changed. No animation, ECS or Lua code changes.
The isolated native test package is described in studio-compat-1216.md.
ARM points to the focused binaries, W to the identical staged Studio web
sources with dependencies, X to the isolated log folder. MCP and STUDIO
select the two executables in the test package. The project and profile
are disposable. No capture devices, private files or remote services.

The aiverse_modeling_cli, aiverse_video_core_test and
aiverse_video_mocap_estimate_tests targets reused the ARM64 objects.
tests/animation/video_mocap_ops.py --files-only exercised 90 generated
frames with a dropout, cleanup, lift, lock, solve, a rotated trim and the
procedural demos/video-screen/videos/reel-demo.mov. Jitter fell from
0.0158 to 0.0048 and foot slide from 0.4367 to 0.0033 m/s on this fixture.
Chest and both toe roles are allowed missing on the test skeleton.
Ran apps/studio-web/tests/videoMocap.test.mjs and motionDirector.test.mjs,
20 tests passed with no skips.

The inline reviewer uses the temporary plugin pattern of
tests/studio_plugins/project_compatibility.py. It creates two 15-frame
MOVs (96 by 64 with a 90 degree rotation and 128 by 80 without rotation)
and the test SimCC graph. The linked Studio estimates, saves and reads
three samples per clip starting at 0.081 s with stride 2. Open the first
take, switch to the second, return to the first. Each time the reviewer
sets the range widget to 1, 2, 1, 3, checks the visible skeleton points,
caption and exact SVG image data against mocap_frame at the stored time.
Rewind and Play also stops on frame 3/3 at 0.13 s, source 0.233333 s.
This checks the widget and decoded data, without physical key simulation.

| Subsystem | Status | Remaining work |
|---|---|---|
| File pipeline and sample selection | implemented in source | Repeat in integrated Windows and Linux builds. |
| Native Studio overlay and playback | implemented in source | Verify platform WebViews and physical input separately. |
| Estimation quality | partial | Synthetic graph only. No real-person accuracy claim. |
| Devices | not tested | Outside this file-only scope. |
| Release | partial | Integrator owns the merged-tree Mac gate and platform checks. |
