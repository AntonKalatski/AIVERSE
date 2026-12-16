# MIMIC file acceptance with real weights

Continue studio-mimic-files-1216 on 3233c41d95e69b237b173cc3ac022a84ba5750d0.
Extend the existing file fixture to reopen saved Studio take files, lift,
solve and read back Motion Director references. Require graph support in
this focused run. No device input or personal media. Keep the fixture
files and the model out of the repository.

## 5f00abda068b9eaf641cab3c1a61106b69ae3e45

tests/animation/video_mocap_ops.py now takes --files-only
--require-motion-director --studio-takes "$R". The binary for this
focused check is the ARM64 modeling CLI from studio-mimic-files-1216.md.
No source differences since 6131a61588 in engine/animation/capture,
apps/editor/core/MocapOps.cpp or the Studio VideoMocapPanel. R holds
the two named test takes, the external ONNX and the two private working
copies of the public reports. No camera, microphone, mobile device or
personal files. The first run had a name collision with the rotated cut
fixture. The final run uses separate review_cut and review_wide names.

Source links in docs/devlog/entries/2026-12-16-mimic-video-review.json.
Mixkit 4855 and 32743, 720p source, seek to 1 s, discard audio, 18 frames
at 30 fps, 768 by 432 Motion JPEG. OpenMMLab RTMPose-m SimCC body7
Halpe26, 256 by 192. Model archive
https://download.openmmlab.com/mmpose/v1/projects/rtmposev1/onnx_sdk/rtmpose-m_simcc-body7_pt-body7-halpe26_700e-256x192-4d3e73dd_20230605.zip
with extracted ONNX SHA-256
26f3a19e61304a600dfb82d1001d41d24343b89fc70a33ffc84657e0b0bf2ecf.

Two independent measurements:
- tools/mocap/rtmpose_footage_check.py with --model and --preset
  rtmpose-halpe26 estimated all 18 pictures per clip, then processed the
  poses. See docs/evidence/studio-mimic-real-1216/mixkit-{4855,32743}.json.
  Jitter 3.598193 to 1.539504 and 2.303915 to 0.651488. Zero foot
  contacts on the first excerpt, eight frames per foot on the second.
  Detection counts do not measure keypoint accuracy.
- Native Studio, earlier package, range 0.081 to 0.3 s, stride 2,
  limit 3, 3/3 detections per clip. The two whole MCP requests took
  20.101 and 19.893 seconds under concurrent compilation. No benchmark
  comparison. Reopen, switch back and forth, scrub 1/2/1/3 and play
  to the last frame. The reviewer compared every image byte via 8192
  character segments to mocap_frame at each saved timestamp. Native
  captures in docs/devlog/media/2026-12-16-mimic-video-review/.

The recorded run in docs/evidence/studio-mimic-real-1216.json checks
the model hash and reports, then reopens both saved files, lifts and
solves them and reads the Motion Director scene back. Inference was
performed separately before recording. The same run passed 20 web
tests and the original 90-frame synthetic pipeline. No raw clip or
weights in Git. Local site validation passed on 300 entries.

| Subsystem | Status | Remaining work |
|---|---|---|
| RTMPose and file processing | implemented in source | Compare accuracy on longer labeled sequences. |
| Native overlay and final frame | implemented in source | Windows and Linux platform checks. |
| Motion Director references | implemented in source | Integration gate on the combined tree. |
| Performance | partial | Controlled real-weight baseline and repeat measurements. |
| Devices | not tested | Outside this file-only scope. |
| Release | partial | Main gate and publication remain with the integrator. |
