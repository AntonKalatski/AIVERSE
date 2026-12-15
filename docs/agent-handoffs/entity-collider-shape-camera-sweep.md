# entity-collider-shape — camera sweep handoff

Owner: gameplay ECS (LENS client camera adapter)
Branch/SHA: claude/taiga-engine-hooks; code d90ace0c123aa2b4a82dee9dd4d0f2180870ac16.
What: `sweepColliders(world, hash, origin, dir, maxDistance, radius, maxExtent, layers, ground)` and `maxColliderReach(world)`
in `engine/game/ColliderShape.h`. A presentation sphere march (step radius * 3/8) against ColliderShape entities found through
`GameState::hash`, with an optional ground height; a shape the probe starts in is skipped. `apps/client/ClientViewCamera.cpp`
sets it as `CameraRigEvaluator::shoulderSweep` for the frame, so a LENS Shoulder boom (`lens.screen` + CameraShoulderComponent)
pulls in at trunks, rocks and logs instead of looking through them.
Not done: the client passes no ground function (terrain crests are not part of the boom yet); no GPU twin (exempt: one probe per frame).
Tests: `$BUILD_ROOT/aiverse_collider_shape_tests` on Linux: exit 0, `collider_shape: 20 checks, 0 failed`
(docs/evidence/entity-collider-shape-camera-sweep-2026-12-14.json). aiverse_client object compiles on Linux.
Web: consumer chromealex/AIVERSE-Demo-Bear built against this SHA; headless SwiftShader drive frames show the camera kept clear of trunks.
Mac quick gate: NOT RUN.
Next: a ground / crest lift for the Shoulder boom if a project needs it.
