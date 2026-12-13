# video-mocap — C1 handoff (capture joints, keypoint formats, JSON import, cleanup)

Owner: motionweave. Branch claude/project-thread-3361bp. Code commit 3c3d2083 (tested SHA, see
docs/evidence/video-mocap-c1-linux.json).

Added (header-only, namespace aiverse::animation::capture):
- engine/animation/capture/CaptureSkeleton.h — CaptureJoint (26 canonical joints, parents), CaptureFrame/Track, space.
- engine/animation/capture/LandmarkSets.h — BlazePose 33, COCO 17, Halpe 26, COCO-WholeBody/RTMW 133, OpenPose
  BODY_25 → canonical (averages up to 4 points), LandmarkBasis (Y/Z flip, mm scale), toCaptureFrame.
- engine/animation/capture/LandmarkJson.h — parseLandmarkJson (native aiverse.landmarks, raw "landmarks" sets,
  MediaPipe dumps incl. worldLandmarks, OpenPose people[0]), toJson. GPU-TWIN: exempt — I/O.
- engine/animation/capture/TrackCleanup.h — outlier rejection (median residual), gap fill (≤ maxGapFrames),
  smoothing: offline LOESS quadratic (tricube × confidence, zero lag) or live One Euro (causal), median bone
  lengths + normalisation (world tracks), jitter metric, cleanTrack report.
- tests/animation/video_mocap_core.cpp, CTest animation_video_mocap_core (always built with tests).

Finding: zero-phase One Euro (forward+backward) flattens walk-speed limb motion (lag/attenuation, RMS worse than
raw); offline smoothing therefore uses LOESS, One Euro stays for live capture.

Tests (Linux container, Release, Ninja): animation_video_mocap_core PASS; check_layers OK; numeric-mode debt ok;
genre guard unchanged (pre-existing debt only). Mac/Android: NOT RUN (header-only CPU code, no platform code yet).

Next: C2 — rotation solver (torso/pelvis frames, swing-twist limbs, head), canonical clip bake, retarget hook.
