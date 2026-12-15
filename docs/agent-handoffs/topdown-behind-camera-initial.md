# topdown-behind-camera — initial handoff

Owner: game
Branch/SHA: claude/taiga-engine-hooks (from main 5c16a62); SHA in the commit that adds this file.
Architecture/API: presentation only. `topDown.camera` gains `heading` ("fixed" | "behind"), `headingSmoothing`,
`orbit` {sensitivity, returnDelay, returnSmoothing}, `focusHeight`, `focusLift`; `topDown.stick` ("world" |
"screen"). InputFlow actions `TopDownOrbitHold` (middle mouse by default) and `TopDownOrbit` (mouse x, chord) are
appended to `Units.DirectControl`, so existing mapping ids are unchanged. The client passes the hero's presentation
facing every frame and takes orbit deltas per input event (InputFlow clears deltas on each per-event update).
Changed paths: engine/render/CameraBehavior.h, engine/view/game/DirectControls.{h,cpp},
engine/platform/EnhancedInputPresets.h, apps/client/ClientDirectControl.cpp, apps/client/GameClientInput.cpp,
tests/render/camera_behavior.cpp, docs/direct-control.md.
Tests: web build of aiverse_client (Emscripten 6.0.13) with the consumer project AIVERSE-Demo-Bear: headless Chrome
smoke passed; frames show the camera behind the hero while walking, climbing a log and running, and swung to the
side after a right-drag (project binds TopDownOrbitHold to the right button). camera_behavior unit test extended:
linux-release host build prints `camera_behavior: OK`. Mac quick gate: NOT RUN.
Risks: games with a fixed camera are unchanged (all new keys default off). Middle-button default for orbit hold
could clash with a project's own middle-button binding.
Next: Studio game.json editor fields; then integration.
