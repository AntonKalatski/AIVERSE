# video-mocap — C4 handoff (2D → 3D lifting)

Owner: motionweave. Branch claude/project-thread-3361bp. Tested commit dfbb29d4f (merged with main; evidence
docs/evidence/video-mocap-c4-merged-linux.json: four mocap tests, layers, numeric-mode, twin catalog, genre, site).

Added engine/animation/capture/Lifting.h:
- defaultBoneLengths(height) anthropometric template; calibrateLimbLengths: limb/torso ratios from the clip
  (90th percentile of projected ratio), both sides averaged.
- frameScale: torso-referenced pixels per metre (limbs raise it only beyond 8 % slack), median filtered.
- liftFrame: full perspective — pelvis on its ray at focal/scale, each joint one of two ray points at the bone length
  from its parent. Group costs: midpoint symmetry (hips/shoulders/ears), knee/elbow hinge, toes/nose forward,
  estimator depth hint (sign), continuity, walking direction (from the sign-independent pelvis path), yaw mirror prior.
- liftTrack: two passes (mirror), keeps the one agreeing with travel; output World track in camera space.
- Test tests/animation/video_mocap_lift.cpp (CTest animation_video_mocap_lift).

Findings: weak perspective (sqrt(L²−l²)) was unusable — a 2-3 % scale bias from near limbs turns into 10-20 cm of
depth; the per-ray quadratic fixed it (side MPJPE 0.197 → 0.018 m). A dangling prev pointer (vector growth) was fixed.

Results: side 1.8 cm, angled 3.6 cm with exact lengths; template 8.2 cm clean, 12.0 cm with 1.5 px noise (image
track cleaned first). Mac/Android: NOT RUN (header-only CPU code).
Limits: geometric lifting is the fallback for 2D-only formats; 3D estimators remain preferred. Camera assumed level.
Next: C5 — face (blendshapes → FacialControlRig, LipSync blend) and fingers.
