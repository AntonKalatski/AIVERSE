# video-mocap — C5 handoff (face channels, fingers)

Owner: motionweave. Branch claude/project-thread-3361bp. Tested commit 15253e83d (merged with main; evidence
docs/evidence/video-mocap-c5-merged-linux.json: six mocap tests, layers, numeric-mode, twin catalog, genre, site).

Added:
- engine/animation/capture/FaceCapture.h — FaceTrack of 52 channels in vivid::Channel order (feeds the VIVID
  FaceController Tracking layer directly; LipSync keeps using its Speech layer, so no second mixer). 68-point
  (iBUG) fallback: eye aspect ratio, inner lip gap, mouth width, inner brow height, all relative to the eye distance,
  calibrated on the clip (open-eye 60th percentile, lip gap 10th, width/brow medians). smoothFace (triangular,
  ±50 ms, confidence weighted), faceParameters (FacialControlRig names), sampleFace.
- engine/animation/capture/FaceJson.h — MediaPipe FaceLandmarker blendshapes (list or map), native aiverse.face.
  GPU-TWIN: exempt (I/O) with a row in engine/compute/ComputeTwinCatalog.h (animation.face_json).
- engine/animation/capture/FingerSolver.h — HandPose (21 points), handsFromWholeBody (91-132), FingerChains +
  suggestFingerChains (names or node order), solveFingers: swing each finger bone onto its captured segment,
  expressed in the rig hand frame (wrist→middle base, index→pinky base).
- Tests tests/animation/video_mocap_face.cpp, tests/animation/video_mocap_fingers.cpp.

Results: face fallback errors 0.002-0.021 (synthetic face with roll/scale/translation), blink peak 1.0, wink kept;
fingers ≤ 0.04°. Mac/Android: NOT RUN (header-only CPU code).
Limits: the fallback covers blink, eye wide, jaw, smile, pucker, brows only (blendshape estimators give all 52);
finger twist comes from the bind pose; solveFingers recomputes world matrices per bone (C6 makes it incremental).
Next: C6 — GPU twins (cleanup LOESS, lifting, solver, contacts, face, fingers) + twin catalog rows.
