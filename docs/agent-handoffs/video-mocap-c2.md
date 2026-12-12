# video-mocap — C2 handoff (rotation solver onto any humanoid rig)

Owner: motionweave. Branch claude/project-thread-3361bp. Code commit a93eed58 (tested SHA in
docs/evidence/video-mocap-c2-linux.json).

Added engine/animation/capture/PoseSolver.h:
- bindRig(model, roles) → RigBinding (role nodes by HumanoidProfile names, bind pose/world, topological order,
  bind pelvis/chest frames, leg length). Required roles: Hips, Left/RightUpperLeg, Left/RightUpperArm.
- solveFrame: absolute world rotation per role = captured frame × bind frameᵀ × bind world rotation. Pelvis (hip line
  + pelvis→neck), chest (shoulder line), head (ear line + nose); spine/chest/neck slerped. Limbs: bone direction +
  hinge normal; straight limbs use the convention n = dUpper × forward (arms) / × −forward (legs), blended by bend.
  Hands/feet from wrist→hand / ankle→toe when present; otherwise bind local. Root motion Full/InPlace/None.
- solveTrack: automatic scale (rig leg / captured leg), bake via director::posesToClip; suggestRoles hook.
- Test tests/animation/video_mocap_solve.cpp (CTest animation_video_mocap_solve).

Results (Linux container, Release): Walk/TurnLeft on the source rig max joint error 0.0099 m (residual from the
clavicle/spine split the solver approximates); variant rig (×1.2, T-pose arms, random bone axes) limb directions
≤ 0.04°, knee planes ≤ 0.034°; noisy (1 cm) + dropouts → cleanTrack → solve: mean hand/foot error 1.8 cm.
Mac/Android: NOT RUN (header-only CPU code).

Limits: clavicles stay at bind local; fingers not solved (C5); image tracks rejected until C4 lifting.
Next: C3 — foot contacts, ground plane, root path, foot lock (two-bone IK).

Merged tree (with main 952126bf): tests, layers, genre and site check pass (docs/evidence/video-mocap-c2-merged2-linux.json). The numeric_mode_debt guard fails on main itself (new Fixed::raw uses in localization files from another thread), not in capture code; the branch-only run (video-mocap-c2-linux) passed it.
