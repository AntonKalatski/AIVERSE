# video-mocap — C0 handoff (plan, roadmap, manifest)

Owner: motionweave (docs/agents/motionweave.md, section "Video mocap (MIMIC)").
Branch: claude/project-thread-3361bp, based on main 6256865a.
Changed paths: docs/devlog/systems.json (roadmap motionweave/video-mocap, in-progress, target 4.2.0),
docs/agents/feature-policy.json, docs/agents/motionweave.md, docs/features/video-mocap.json, this handoff.
Architecture/API: none yet; planned headers under engine/animation/capture/ (see area doc).
Tests: docs/site only — `python3 tools/site/build.py feed` and `check` (see commit). No code tests: NOT RUN.
Risks: monocular depth/yaw errors; model licences (Apache 2.0 only); depends on the 4.2 neural runtime and video
decoder threads for the `neural` backend and in-engine frames.
Next: C1 — landmark sets, LandmarkTrack, JSON import, cleanup + One Euro, bone lengths, synthetic round-trip test.
