# video-mocap — C3 handoff (ground, foot contacts, root trajectory, foot lock)

Owner: motionweave. Branch claude/project-thread-3361bp (restarted from main e8a23d94 after C1-C2 landed).
Code commit acc71ea4 (tested SHA in docs/evidence/video-mocap-c3-linux.json).

Added engine/animation/capture/FootContacts.h:
- fitGround: least-squares plane through the lowest foot point per frame (heel/toe, else ankle − ankleHeight),
  four passes dropping points > 3 cm above; slopes lightly regularised. alignToGround: ground → Y = 0, +Y up.
- detectContacts: height < 5 cm and horizontal speed < 0.35 m/s on, off above 8 cm / 0.7 m/s, runs < 3 frames removed.
- detectContactsHipCentred: for estimators that report joints relative to the pelvis (MediaPipe world landmarks,
  RTMW3D): the lower foot is planted when near the ground, the other too when low and moving with it.
- reconstructRoot: integrates the body offset so planted feet stay still; flight keeps the last velocity.
- lockFeet: contact-mean pins with smoothstep ease (0.08 s), capture-space two-bone IK (keeps thigh/shin), ground clamp.
- processFeet: ground → contacts → (root) → contacts → lock; report with slide/penetration metrics.
- Test tests/animation/video_mocap_feet.cpp (CTest animation_video_mocap_feet).

Results (Linux, Release): tilted (12°) raised camera + 1 cm noise: ground normal error 1.22°, contacts agree 98.4 %,
slide 0.217 → 0.000 m/s, penetration 0, thigh length kept (< 1 mm). Hip-centred, pitched 10°: root travelled
3.578 m vs 3.600 m, direction error 0.44°.
Guards: layers OK, genre unchanged; numeric_mode_debt fails on main itself (localization files, other thread).
Mac/Android: NOT RUN (header-only CPU code).

Limits: flat ground only (one plane); stairs/slopes need per-contact heights (later). Running flight extrapolates.
Next: C4 — lifting 2D image tracks to 3D.
