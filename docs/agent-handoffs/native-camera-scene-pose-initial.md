# native-camera-scene-pose — initial handoff

Owner: game
Branch/SHA: claude/taiga-engine-hooks; SHA in the commit that adds this file.
Architecture/API: `NativeModule::Body` (kHookScene) gains `posed`, `hasY`, `rotX`, `rotZ`, `scale[3]`, mapped to the
same SceneObject pose fields as AuthoredPose. New hook bit `kHookCamera` (1024): `NativeModule::camera(GameCore&,
Simulation&, const NativeState&, CameraView&)` gets target, eye and distance of the local follow camera after the
follow body ran; a lower distance is applied for this frame only (the client restores the player's distance before the
next follow update so wheel zoom is unaffected).
Changed paths: engine/game/Native.{h,cpp}, engine/game/NativeLua.cpp, engine/view/game/GameView.cpp,
apps/client/ClientDirectControl.cpp, apps/client/GameClient.h, docs/native-modules.md.
Tests: web build of aiverse_client with AIVERSE-Demo-Bear (taiga_core uses both): headless Chrome smoke passed;
frames show trees / rocks / logs at their own size and slope and the camera kept in front of trunks. No unit test.
Mac quick gate: NOT RUN.
Risks: none for modules that do not declare the new bit or the pose fields (defaults keep the old drawing).
Next: unit test for the hook dispatch; then project actions delivered to native modules, HUD switch.
