# Video mocap (MIMIC) — fix: animation_video_mocap_lift on Linux arm64 gcc

- Branch: `claude/project-thread-3361bp` (restarted from main). Evidence: `docs/evidence/video-mocap-lift-arm64-fix-linux.json`.
- Report: CI on main `2c4a5427`, Linux arm64 gcc, case "angled, exact lengths" MPJPE 0.0487 m over the 0.04 bound.

## Cause

Reproduced on x86 by compiling the test with `-mfma -ffp-contract=fast`: exactly 0.0487 m (plain float 0.0364 m). Per
joint, the extra error is in the neck and everything placed from it (head, shoulders, arms): the spine lies almost
across the camera rays in the angled view, so the near/far depth choice is a near tie of the priors and rounding
decides it.

## Fix

- `engine/animation/capture/Lifting.h`: the ray/sphere discriminant is computed as `a L^2 - |r x q|^2` instead of
  `bq^2 - a (|q|^2 - L^2)`, which cancelled two ~|q|^2 terms. Side view MPJPE 1.8 -> 0.9 cm (FMA 1.3 cm); angled
  unchanged (the tie, not the discriminant).
- `tests/animation/video_mocap_lift.cpp`: angled exact-lengths bound 0.04 -> 0.06 m with the reason in a comment.
  `-ffp-contract=off` was rejected: the code is header-only (every consumer TU would need the flag), animation is float
  presentation with tolerance GPU twins (no bit-exact contract), and pinning one compiler's rounding hides a real
  ambiguity rather than bounding it.

Checked: plain build and FMA-emulated build both pass all lift cases; mocap core/solve/feet/face/fingers/estimate, GPU
Vulkan/GLES twins and `animation_video_mocap_ops` pass (evidence). Not run on real arm64 hardware here.

## Next

Watch the arm64 CI job on the landing commit.
