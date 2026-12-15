# lens-screen-camera — initial handoff

Owner: render (LENS)
Branch/SHA: claude/taiga-engine-hooks; code d5f092baec0163aa34b35daf150813555ff7af93.
Why: the third-person view of a character steered by forward / turn was first built as `topDown.camera` options
(heading "behind", orbit, focusHeight) plus a native `kHookCamera`. Per the engine owner, the camera is an ECS entity
with a third-person view component, not options of a mode camera; that first version is removed here.
Architecture/API: game.json `"lens": {"screen": true}` makes the game client load `cameras.json` into a presentation
ECS world (`ClientViewCamera.cpp`) and drive `cam_` from the highest-priority enabled screen camera through
`CameraRigEvaluator`. A rig without a target follows the local hero / possessed unit of the simulation world via
`CameraRigEvaluator::targetResolver` (scene interpolated position and facing, Transform height). Third-person view =
rig mode Shoulder + `CameraShoulderComponent` (cameras.json `"shoulder"`): heading follow, orbit (`CameraOrbit`,
`CameraTilt` while `CameraOrbitHold`, appended to `Units.DirectControl`), return after `recenterAfter` (optionally
only while steering), pitch range, boom settings. The shared boom (`engine/gameplay/ThirdPersonCamera.h`) gains the
heading-follow mode; with `headingResponse` 0 it is the unchanged free-look boom of the actor host.
Removed: `topDown.camera` heading / headingSmoothing / orbit / focusHeight / focusLift, DirectControls::setHeading /
addOrbit, InputFlow TopDownOrbit(Hold) (renamed CameraOrbit(Hold)), `kHookCamera` / `NativeModule::camera`.
Obstacles: `CameraRigEvaluator::shoulderSweep` is not set by the game client yet; it should query the engine's
SpatialWorld once the consumer's forest objects are collider entities.
Tests: `$BUILD_ROOT/aiverse_camera_behavior_tests` on Linux at d5f092ba: exit 0, `camera_behavior: OK`
(docs/evidence/lens-screen-camera-2026-12-14.json). Web (Emscripten 6.0.13, WebGL2) in the consumer project
chromealex/AIVERSE-Demo-Bear with `taiga/cameras.json`: platform/web/smoke.mjs passed; driving W / W+A / Shift kept the
camera behind the bear and right-drag orbited it.
Mac quick gate: NOT RUN.
Next: shoulderSweep against SpatialWorld; Studio fields for CameraShoulderComponent.
