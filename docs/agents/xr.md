# Agent rules: XR and phone AR (roadmap `inputflow/xr-ar`, release 4.2.0)

Read completely before touching `engine/xr/`, `engine/platform/input/XrInput.h`, `engine/platform/XrSimulator.h`
or `engine/render/OpenXrStereo.*`. InputFlow rules (`docs/agents/inputflow.md`) also apply to every XR control.

## Owner rules

- XR controllers and hands are InputFlow devices (`Device::XrButton`, `Device::XrAxis`). Runtime hosts (OpenXR,
  WebXR, ARCore/ARKit, the simulator) only sample devices and call `XrInput::submit()`; they never dispatch actions,
  keep their own bindings or call game code. Losing XR focus calls `XrInput::focusLost()`.
- Poses (head, grip, aim, hand joints, AR camera) are presentation tracking. They never become authoritative ECS
  state; interactions send validated Commands. In the deterministic numeric mode, command payloads are quantised to
  `Real` at the command boundary; shared XR code never hard-wires fixed point.
- One table of OpenXR suggested bindings: `engine/xr/OpenXrBindings.h`. Add profiles there, never in a host.
  A profile the runtime rejects is skipped, never fatal. Extension profiles are listed with their extension.
- `engine/` never includes `libraries/`. No genre names: XR code is shared by every kind of game and tool.
- Every XR capability exposes native API, skill, MCP and Studio when it reaches users (stage X10 at the latest).
- Optional SDKs stay behind options that are OFF by default (`AIVERSE_OPENXR`, `AIVERSE_ARCORE`,
  `AIVERSE_ARKIT`); a default build must not grow.

## GPU twin exemptions

| Code | Reason |
| --- | --- |
| `engine/platform/input/XrInput.h` gestures | per frame 2 hands × 26 joints, control code |
| `engine/platform/XrSimulator.h` | ≤ 52 synthetic joints per frame for tests |
| `engine/xr/OpenXrBindings.h` | static data read once per session |
| `engine/xr/OpenXrInput.*` | runtime queries only, no bulk computation |
| `engine/xr/XrRig.h` | one rig per local player, a few commands per tick |
| `engine/xr/XrGrab.h` | ≤ 2 held objects per player, 16-sample velocity fit per hand |
| `engine/xr/XrTeleport.h` | one arc per local player per frame, ≤ 120 ray segments by default |
| `engine/xr/XrWorldUi.h` | a handful of panels × two hands of ray/plane tests per frame |
| `engine/xr/ArSession.h` | tens of planes with ≤ 64-vertex convex outlines (fan triangulation), a few updates per second |
| `engine/xr/WebXrProtocol.h` | decodes one small buffer per frame (I/O) |
| `engine/xr/XrTools.h` | tool-time inspection of small recordings (I/O) |
| `engine/xr/ArNativeMapping.h` | per-frame conversion of one camera pose, a handful of planes and one light estimate |
| `engine/xr/ArNativeBackend.h`, `ArNativeNone.cpp` | backend selection, no computation |
| `engine/xr/ArCoreBackend.cpp`, `ArKitBackend.mm` | SDK glue: a handful of planes and anchors per frame |
| `engine/xr/ArProbe.h` | device diagnostics: one ray against a handful of planes per frame |
| `engine/xr/ArCameraBackground.h` | rendering: the YCbCr→RGB conversion runs in its shader; `arCameraRgb` is the CPU test reference |

AR depth occlusion (not done yet) is a render pass and is compared to reference frames by PSNR.

Every exempt file has a row in `engine/compute/ComputeTwinCatalog.h` (area `xr`). Before each landing run
`python3 tools/compute/check_twin_catalog.py` and `python3 tools/numeric/check_numeric_mode.py`.

## Verification without hardware

- `library_inputflow_xr` (standalone `tests/libraries` CMake): devices, gestures, preset, JSON, simulator.
- `xr_openxr_input` (root CMake, needs the Khronos loader): binding table checks, then a live run against an
  OpenXR runtime with `XR_MND_headless`. On Linux: install `libopenxr-dev libopenxr1-monado monado-service
  mesa-vulkan-drivers`, start `XRT_COMPOSITOR_NULL=true monado-service` with a stdin that stays open (for example a
  FIFO), then run ctest. Monado validates every suggested binding path of the core profiles. Headless sessions stop
  at READY, so the focused `sync()` path and real controllers still need a headset run.

## Stage log

### X1 — InputFlow Stage 69 (2026-12-12, main 9ac1c9e0)
XR devices, gestures, `xrReference()` preset, simulator. Details in `docs/enhanced-input-agent-handoff.md`.

### X2 — OpenXR input (2026-12-12)
- `engine/xr/OpenXrBindings.h`: actions and suggested bindings for khr/simple, oculus/touch, valve/index,
  htc/vive, microsoft/motion, bytedance/pico4 (`XR_BD_controller_interaction`) and ext/hand_interaction_ext
  (`XR_EXT_hand_interaction`).
- `engine/xr/OpenXrInput.{h,cpp}`: action set with per-hand subaction paths, per-profile suggestion, attach,
  grip/aim action spaces, `XR_EXT_hand_tracking` joints, current profile per hand, vibration, focus tracking.
  A hand_interaction profile is reported as a tracked hand, not a controller.
- `engine/render/OpenXrStereo.*`: enables available input extensions, creates `OpenXrInput` after the session
  (stereo keeps working if the runtime refuses it), forwards session state and profile events, `attachInput()`
  submits controllers, hands and the head pose (VIEW in LOCAL) after `xrWaitFrame`; focus loss → `focusLost()`.
- Checks: `xr_openxr_input` PASS on Linux with Monado 21.0.0 (Ubuntu package) headless (all 5 core profiles accepted, lifecycle to
  READY); `OpenXrInput.cpp` GCC and Clang `-Werror -pedantic`; `OpenXrStereo.cpp` MinGW `-fsyntax-only` (only
  pre-existing `WglWindow.h` warnings). NOT RUN: Windows MSVC build with `AIVERSE_OPENXR=ON`, any headset, the
  focused sync path, hand tracking on a real runtime.
- Next: X2b Android OpenXR GLES host (Quest, Pico, Android XR) and haptics through `engine/platform/Haptics.h`;
  X3 XR rig in ECS.

### X3 — XR rig in ECS (2026-12-12)
- `engine/xr/XrRig.h`: simulation component `XrRig` (move speed = server speed limit, snap/smooth turn, turn mode,
  local user) on an entity with `Transform`; `XrRigCommand` (floor displacement, turn) applied by
  `applyXrRigCommands(world, commands, tickSeconds)`: dead/foreign entities ignored, displacement clamped to
  moveSpeed × tick + 5 %, turn clamped, yaw wrapped in turns. `xrReal()` quantises floats at the command boundary
  (same bits for the same input in both numeric modes). Presentation `XrRigDriver`: head-relative move from the
  `Move` action, snap turn with hysteresis or smooth turn from `Turn`, rig-space head/grip/aim poses (hands fall
  back to the palm joint), `recenter()`, `worldPose()`, comfort `vignette()` 0..1 (rises at once, fades out).
- `engine/xr/XrRigPersistence.h`: `io(Archive&, XrRig&)`, `registerXrRigPersistence(sim)` (schema
  `aiverse.xr.rig` v1).
- Checks: `xr_rig` (root CMake) PASS; also built in the float numeric mode (`-DAIVERSE_NUMERIC_FLOAT=1`) and with
  Clang: PASS. NOT RUN: a game using the rig, collision with the world while moving (Character integration comes
  with X5 teleport validation), vignette in PRISMA, Studio/MCP (X10).
- Next: X4 grab and throw.

### X4 — grab and throw (2026-12-12)
- `engine/xr/XrGrab.h`: simulation components `XrGrabbable` (near/remote reach, max hold distance from the rig,
  max throw speed and spin, allowRemote, twoHanded) and `XrHeld` (holding rig, hand bits, target pose).
  `applyXrGrabCommands()` validates Grab (reach from the hand, hand within hold distance of the rig, one owner
  rig, two-handed or hand switch), Hold (clamped target) and Release (returns `XrThrow` with clamped velocities).
  Physics bridge `driveHeldBodies()` / `applyXrThrows()` steer dynamic bodies by linear and angular velocity
  toward the target, templated on the scene (works with `physics::Scene`, b3Quat `{v, s}`).
  Presentation `XrThrowEstimator` (least squares over the last 0.1 s, angular from the orientation change) and
  `XrGrabDriver` (GrabLeft/GrabRight actions, game-supplied near and ray queries, grab offset kept, remote grabs
  pull into the hand, `grabbedThisFrame()` for a vibration pulse, `releaseAll()` on focus loss).
- `engine/xr/XrRigPersistence.h`: adds `aiverse.xr.grabbable` and `aiverse.xr.held` v1.
- Checks: `xr_grab` PASS (GCC, Clang, float numeric mode); bridge instantiated against `physics::Scene` with
  `-fsyntax-only`. NOT RUN: a live Box3D world with held bodies, a headset.
- Next: X5 teleport.

### X5 — teleport (2026-12-12)
- `engine/xr/XrTeleport.h`: `computeTeleportArc()` casts a ballistic arc from an aim pose through a ray callback
  and checks the landing point (walkable flag, max slope, horizontal range, optional navigation snap callback;
  statuses NoHit/Invalid/TooSteep/TooFar/OffNav/Valid). `physicsArcRay()` adapts `physics::Scene::raycast`.
  Navigation stays a callback so NavMesh, VoxelNav, caves or game rules decide where a player may stand.
- Simulation: `XrTeleporter` component (max distance, cooldown) and `applyXrTeleportCommands()` (finite, cooldown,
  range from the current rig position, optional server-side validator, turn clamped to ±0.5; sets
  `prevPos = pos` so the renderer does not interpolate a streak). Results carry a reject reason.
- Presentation: `XrTeleportDriver` (TeleportAim action, Idle → Aiming → FadingOut → jump → FadingIn, head offset
  so the head lands on the target, `arc()` for drawing, `fade()` for the post stack, `cancel()` on focus loss).
- `engine/xr/XrRigPersistence.h`: adds `aiverse.xr.teleporter` v1.
- Checks: `xr_teleport` PASS (GCC -Werror -pedantic in Fixed and float modes, Clang); `physicsArcRay` instantiated
  against `physics::Scene` with `-fsyntax-only`. NOT RUN: a live Box3D level, a headset.
- Next: X6 in-world UI, X2b Android OpenXR host.

### X6 — in-world UI panels, input side (2026-12-12)
- `engine/xr/XrWorldUi.h`: scene component `XrWorldPanel` (size in metres, pitch, pixel size and density of its
  UiLayer target, ray/poke flags, document path); `panelFrame()` / `collectXrPanels()`; `rayPanel()` (front face,
  optional clamp for a captured pointer) and `pokePanel()` (signed fingertip depth).
- `XrWorldUiDriver`: per hand, poke (index fingertip, press on touch, release 12 mm back) wins over the aim ray;
  select comes from UiSelectLeft/UiSelectRight of the XR.UI context, which the driver activates only while a ray
  is on a panel. Output is ordinary `platform::Event` MouseMove/MouseDown/MouseUp in the panel's logical points,
  for the panel's `UiLayer::handleEvent()`: one UI system, no second widget resolver. A pressed pointer stays
  captured by its panel; leaving releases and sends a hover-clearing move; one hand owns a panel at a time;
  `pointing()` lets grab/teleport stand down; `hoverEntered()`/`pressedThisFrame()` for a vibration tick;
  `cancel()` on focus loss.
- `engine/xr/XrRigPersistence.h`: adds `aiverse.xr.panel` v1.
- Checks: `xr_world_ui` PASS (GCC -Werror -pedantic in Fixed and float modes, Clang). NOT RUN: events into a live
  UiLayer, a headset.
- Next: X6b drawing panels in the world (UiLayer into an offscreen target via `setViewport`, textured quad pass
  in the scene, laser and cursor), then X7 AR core.

### X7 — phone AR core (2026-12-12)
- `engine/xr/ArSession.h`: one AR model for every platform. `ArBackend` (ARCore, ARKit and WebXR come in X8/X9),
  `ArSession` (camera pose, tracking state, planes with convex outlines, anchors, light estimate; per-frame
  `ArChanges`; hit tests against plane outlines done by the session itself, so every backend and playback answer
  the same; anchors created from a hit survive plane removal like on ARCore/ARKit), `ArRecorder` and
  `ArRecordedBackend` (JSON format `aiverse-ar-recording` v1, played back by time, optional loop) for desktop and
  CI development without a phone, `ArSceneSync` (planes and anchors as client scene entities with Transform +
  `ArPlane` / `ArAnchor`; entities with `ArAttached` follow their anchor). AR state is device-local presentation,
  never authoritative simulation, and is not persisted (tracking restarts each session).
- Checks: `xr_ar_session` PASS (GCC -Werror -pedantic in Fixed and float modes, Clang). NOT RUN: real phones.
- Next: X8 ARCore/ARKit backends (device checks go through the coordinator), X9 WebXR, X6b panel drawing.

### X9a — WebXR frame protocol (2026-12-12)
- `engine/platform/web/webxr.js`: captures each XRFrame (viewer pose, ≤ 8 input sources with xr-standard gamepad,
  grip/aim poses, select/squeeze state from session events, 25 WebXR hand joints; in immersive-ar the tracking
  state, light estimate and detected planes with stable ids) into one Float32Array. Capture only, no actions.
- `engine/xr/WebXrProtocol.h`: `decodeWebXrFrame()` → `XrFrame` (controllers in xr-standard mapping, gamepad Y
  flipped to +up, hand joints shifted to OpenXR order with a synthesized palm; hand-only sources stay hands so
  XrInput derives pinch/grab) and `ArFrame` (planes with CCW outlines, horizontal up/down from the normal), plus
  gaze/screen/transient pointers for phone AR taps. `WebXrArBackend` feeds `ArSession`; anchors are requested from
  the host with `takeAnchorRequests()` and refined with `pushAnchorPose()`.
- Checks: `xr_webxr_pack` (Node packs mock frames, checks layout, compares with the committed fixture) and
  `xr_webxr_protocol` (C++ decodes that fixture, drives InputFlow and ArSession) PASS; GCC -Werror -pedantic in
  Fixed and float modes, Clang. NOT RUN: an Emscripten build, a real browser XR session, a headset or phone.
- Next: X9b web host (session buttons for immersive-vr/ar, requestAnimationFrame loop, heap buffer, XRAnchor
  creation, WebGL layer), verified by the web build in CI.

### X10a — skill aiverse-xr (2026-12-12)
- `skills/ui/aiverse-xr/SKILL.md`: VR and phone AR recipes over the landed pieces (InputFlow XR, rig, grab,
  teleport, world UI, AR session, WebXR), with do-nots; registered in `tools/skills/catalog.py` and regenerated
  `skills/catalog.json` (`catalog.py check` passes; search "vr headset teleport" ranks it first).
- Next: X10b MCP ops and Studio panels (rig/grabbable/teleporter/panel inspectors, AR recording playback).

### X10b — MCP ops (2026-12-12)
- `engine/xr/XrTools.h`: `arRecordingInfo()`, `arRecordingHit()`, `xrReferenceBindings()` (pure, no device, no files).
- `apps/editor/core/XrOps.{h,cpp}`: `xr_bindings`, `xr_ar_recording_info`, `xr_ar_recording_hit` (read-only; paths
  stay inside the game folder), registered in `Workspace.cpp`, Studio tool group `xr` in
  `apps/studio-native/StudioTools.h`, family `xr` in `tools/mcp/audit_registry.py`.
- Checks: `xr_tools` PASS (GCC -Werror -pedantic in Fixed and float modes); `XrOps.cpp` compiled with
  `-fsyntax-only -Werror`. NOT RUN: a built `aiversemcp` (editor core is not built in the cloud container) and the
  `audit_registry.py` xr family — needs the Mac/CI build.
- Next: Studio inspectors for XrRig / XrGrabbable / XrTeleporter / XrWorldPanel, X9b web host, X8 native AR.

### X9b — WebXR session host (2026-12-12)
- `engine/xr/WebXrHost.{h,cpp}` (moved from engine/platform/web: the host sits in the xr tier above device): opt-in with CMake `AIVERSE_WEB_XR` (default OFF, so other web games keep
  their startup size; aiversebuild should set it when game.json enables XR). `available()/supported(mode)` (async
  isSessionSupported), `start(Vr|Ar)` from a user gesture, `end()`. While a session runs the window loop pauses and the
  session's frame loop runs the platform frame (`platform::detail::runWebFrame()` in PlatformWeb.cpp); inside it
  `views()` (viewport, eye pose, frustum tangents for `CameraXrEye`) and `present(device, targets)` copy one RGBA8
  target per view into the XR layer framebuffer. Input goes to the attached `XrInput`, AR frames to the attached
  `WebXrArBackend`; `decoded().screen` has phone taps. Session end calls `XrInput::focusLost()` and resumes the loop.
- `engine/platform/web/webxr.js`: `createHost(gl, hooks)` (session request with local-floor and optional features per
  mode, makeXRCompatible, XRWebGLLayer, light probe in AR, frame loop) and `packViews()`.
- `engine/gfx/gl/GlExternalBlit.h` + `GLDevice::blitToFramebuffer`: copy a render target into a borrowed framebuffer
  at a viewport (GL / GLES / WebGL2).
- `engine/xr/WebXrProtocol.h`: `webXrTangents()` / `decodeWebXrViews()`.
- Checks: `tests/xr/web/test.sh` PASS — Emscripten 6.0.13 build of the host + headless Chromium with a mocked
  navigator.xr: install, support query, VR session (window loop paused, 2 views, present into the layer framebuffer,
  controller trigger → InputFlow UseRightAmount 0.60), end resumes the loop, AR session (screen pointer, plane).
  `xr_webxr_protocol` covers tangents/views. Web runtime objects (PlatformWeb, GfxGL, WebXrHost) compile in an
  `emcmake` configure with `AIVERSE_WEB_XR=ON`. NOT RUN: a full web game link, a real headset or phone browser.
- Not yet: game client wiring (render two eye views with `makeXrCameraViews` and call `present`) — X11 sample; the
  native OpenXrStereo host is likewise not wired into a game client yet.

### X11 — XR room sample and web client wiring (2026-12-13)
- `demos/xr-room/`: room with a table and three cubes, played with InputFlow `xrReference` + `XrInput`, `XrRigDriver`,
  `XrGrabDriver`, `XrTeleportDriver` (arc + landing marker). In a WebXR session each view is rendered by Renderer3D into
  an RGBA8 + Depth target (depth filter Nearest) and `webxr::present()` copies the targets into the layer. Without a
  session a scripted controller replays reach, grip, lift and teleport aim; the canvas shows the simulated head's view.
- `webxr.js` creates the XRWebGLLayer with `antialias:false, depth:false`: present() is a framebuffer blit and a
  blit into a multisampled framebuffer is invalid in WebGL2 (the same error made the first desktop blit black).
- Gotcha: `SpriteBatch::flush` without lighting raised "uniform buffer that is too small" on every draw in WebGL2;
  the demo does not use it.
- `WebXrHost` moved to `engine/xr/` (PR #529): the device tier must not include xr headers (check_layers).
- Checks: `node demos/xr-room/check.cjs` PASS on the `build.sh` output (headless Chromium, swiftshader): replay
  reaches frames 40/130/170, cube held, captures differ, Enter VR disabled without WebXR. `tests/xr/web/test.sh` PASS.
  NOT RUN: a real headset, a phone browser (AR), the native OpenXrStereo client wiring.
- Next: X6b panel drawing, X10c Studio inspectors, X8 native ARCore/ARKit, X2b Android OpenXR + haptics.

### X6b — drawing in-world panels (2026-12-13)
- `engine/xr/XrPanelView.h`: `panelWorldMatrix()` (unit quad -> panel rectangle), `xrLaser()` (beam to the hit while
  ray-pointing, cursor only while poking, optional idle beam), `laserWorldMatrix()`; `XrPanelView` renders the game's
  `UiLayer` into an RGBA8 + Depth target sized by `XrWorldPanel` (`setViewport` + `setTarget`, own pass) and draws it on
  a quad through Renderer3D (borrowed texture as emissive, v flipped where `renderTargetFlipY`), plus laser/cursor
  boxes (pressed colour while select is held). `deliver()` forwards `XrWorldUiDriver` events of the attached panel.
- RmlUi is process-global (one `Rml::Initialise`). Since X6c a further UiLayer gets its own context and renderer, so
  several live panels work (see X6c below).
- GPU-TWIN: exempt (presentation glue), catalog row `xr.panel_view`.
- Demo: `demos/xr-room` panel with a Reset cubes button; build.sh packs engine/assets/fonts/ui.ttf and
  engine/assets/ui (UiKeyboard loads keyboard.rml at init) under /xr and strips the output path from the loader.
- Checks: `xr_panel_view` PASS (GCC -Werror -pedantic, Fixed and float); root ctest `xr_` 10/10;
  `demos/xr-room/check.cjs` PASS (left laser presses the button once at frame ~176). NOT RUN: real headset,
  Metal (flip path), finger poke on a device.
- Next: X10c Studio inspectors, X8 native ARCore/ARKit, X2b Android OpenXR + haptics.

### X10c — Studio inspector rows (2026-12-13)
- `engine/xr/XrTools.h`: `xrInspectorFields(component)` (id, title, kind) and `xrInspect(XrRig | XrGrabbable | XrHeld |
  XrTeleporter | XrWorldPanel)` -> JSON rows (metres, seconds, turns).
- `apps/editor/core/XrOps.cpp` registers one `WorldInspectorExtension` per component in `registerXrOps`, so the
  entity inspector shows them next to Transform. Read-only: the extension API has no write path; values are edited in
  map entity data / through persistence.
- Checks: `xr_tools` PASS (every listed field present with its kind; Fixed and float); `XrOps.cpp` syntax-checked.
  NOT RUN: a built Studio (no editor build in the cloud container), Studio capture.
- Next: X8 native ARCore/ARKit backends, X2b Android OpenXR (Quest) + haptics: both need devices (coordinator).

### X2b (part 1) — controller haptics (2026-12-13)
- `engine/xr/XrHaptics.h`: `XrHapticsBridge` wraps the current `platform::haptics` backend. While `setControllers(true)`
  both XR controllers are listed as gamepads in free gamepad slots (real pads keep theirs), so every haptics effect and
  rule (game.json "haptics", player settings, mixer, keep-alive) reaches them. Motor levels on those slots become
  controller pulses through the sink (`OpenXrInput::vibrate`): amplitude = max(low, high), frequency lowHz..highHz by
  the light-motor share, pulse length 2.5 × keep-alive; zero levels call the stop callback. `pulse(hand, ...)` is the
  direct per-hand path (grab, UI hover), scaled by the player's settings. One bridge at a time; uninstall restores the
  previous backend.
- Checks: `xr_haptics` PASS (Fixed and float); root ctest `xr_` 11/11. NOT RUN: a real controller.
- Still in X2b: Android OpenXR host for Quest (loader, Android instance/session, Vulkan or GLES swapchain) — needs
  a device; the coordinator is asking the user about a headset.

### X8 — native phone AR backends, behind flags (2026-12-13)
- `engine/xr/ArNativeBackend.h`: `makeNativeArBackend(&why)` returns the phone's ARCore / ARKit backend for
  `ArSession::start`, or nullptr with a reason (not built with AR, AR runtime missing, device unsupported) so a game
  that offers AR still starts. `nativeArSetDisplay(backend, rotation, w, h)` passes Android's Surface rotation and size
  to ARCore (iOS reads the interface orientation itself). `ArNativeNone.cpp` is the stub for every other build.
- `engine/xr/ArNativeMapping.h`: everything the game sees from either SDK, as plain C++ tested on Linux: ARCore raw
  poses, simd column-major transforms, ARKit's sensor-frame camera turned to the interface orientation, plane outlines
  re-centred (ARKit `center`) and normalised to the engine's counter-clockwise winding, ARCore pixel intensity and
  colour correction, ARKit lumens and Kelvin.
- `engine/xr/ArCoreBackend.cpp` (CMake `AIVERSE_ARCORE`, Android): ArSession with plane finding, ambient light,
  optional depth; camera feed bound to an external OES texture the backend creates (needs the GL renderer, Vulkan
  games get no Android AR yet); planes by ArTrackable identity, subsumed planes, anchors on a plane or free.
  Build needs `ARCORE_SDK_DIR` with `include/arcore_c_api.h` and `jni/<abi>/libarcore_sdk_c.so`. The APK also needs
  Gradle `com.google.ar:core`, `android.permission.CAMERA`, `<uses-feature android:name="android.hardware.camera.ar"
  android:required="false"/>` and `<meta-data android:name="com.google.ar.core" android:value="optional"/>` so phones
  without ARCore still install. The game must request the camera permission before `start()`.
- `engine/xr/ArKitBackend.mm` (CMake `AIVERSE_ARKIT`, iOS, ARC): ARWorldTrackingConfiguration, polled
  `currentFrame`; planes keyed by anchor UUID, ceilings as HorizontalDown, iOS 16 `planeExtent`; anchors are ARAnchor.
  Info.plist needs `NSCameraUsageDescription`; do not list `arkit` in UIRequiredDeviceCapabilities.
- Not yet: camera background and depth occlusion (render stage, compared by PSNR), aiversebuild switches for the
  manifest/plist entries above.
- Checks: `xr_ar_native_mapping` PASS (Fixed and float, also the desktop stub); root ctest `xr_` 12/12.
  `ArCoreBackend.cpp` passes `-fsyntax-only -Wall -Wextra -Werror` with clang and GCC against the published
  `arcore_c_api.h` (host JNI/EGL/GLES headers). NOT RUN: an Android NDK build, any ARCore device (the team's
  Galaxy A05s has no ARCore: it checks only that the app starts without AR), the ARKit build and an iPhone (Mac
  syntax build requested through the coordinator).
- Fix after the Mac syntax check (iPhoneOS 26.2 SDK): the constant is `ARFrameSemanticSceneDepth`; no other errors.
- Device checks (coordinator, 2026-12-13): `xcrun --sdk iphoneos clang++ -fsyntax-only -fobjc-arc` of `ArKitBackend.mm`
  clean on main b1d71bbe (exit 0, no warnings). Galaxy A05s regression on main 9c211f6b: Android export (no ARCore)
  installs and starts, menu first frame 4516 ms. Still NOT RUN: an `AIVERSE_ARCORE=ON` APK, ARCore/ARKit devices.

### X8b — AR device probe and build switches (2026-12-13)
- `engine/xr/ArProbe.h`: runs an `ArSession` on any backend, places one anchor where the camera's view ray first hits
  a plane and reports a summary line every 2 s (backend, tracking, planes h/v, anchors, light, camera position).
  `apps/client/ClientArProbe.cpp` starts it from `GameClient::frame` in builds with CMake `AIVERSE_AR_PROBE=ON`;
  lines go to stderr (iOS console) or logcat tag `aiverse-ar` (Android).
- CMake `AIVERSE_ARKIT=ON` adds `NSCameraUsageDescription` to `platform/ios/Info.plist.in` (`AIVERSE_IOS_AR_PLIST`).
- aiversebuild: `--ar` (or game.json `"xr": {"ar": true}`) passes `-DAIVERSE_ARKIT=ON` for iOS; `--ar-probe` also
  passes `-DAIVERSE_AR_PROBE=ON`. Android ARCore: see X8c.
- iPhone check recipe (Mac with Xcode, iPhone on the same network, paired for wireless debugging):
  1. `aiversebuild --project <any game, e.g. a copy of templates/mushrooms> --target ios --config Debug --ar-probe
     --team <AppleTeamID>` (simulator build first checks that it compiles and links).
  2. Since X8e add `--install`: with `--team` aiversebuild then builds the signed device app and installs and starts it
     on the paired iPhone through `xcrun devicectl` (before X8e step 1 built only the simulator; then open the Xcode
     project, choose the iPhone, run). Allow camera access.
  3. Point the phone at the floor and a wall for ~20 s. Expected console lines: `AR probe: backend=arkit started`,
     `AR probe: tracking tracking`, `planes=N (h=… v=…)` growing, `AR probe: anchor 1 on plane …`, `light=…`.
     Since X8d the camera picture is drawn behind the scene (check by eye).
- Checks: `xr_ar_probe` PASS (Fixed and float, recorded session + no-backend report); root ctest `xr_` 13/13;
  aiversebuild builds on Linux. NOT RUN: iOS build with `--ar-probe`, the iPhone run.

### X8c — Android ARCore from aiversebuild, camera permission (2026-12-14, branch; main frozen until v4.1.0)
- aiversebuild `--ar` / `--ar-probe` (or game.json `"xr": {"ar": true}`) now also builds Android with ARCore: Gradle
  `com.google.ar:core:1.58.0` (version of google-ar hello_ar_c), a task that extracts `jni/**` of the AAR into
  `app/build/arcore-native` before the native build, CMake `-DAIVERSE_ARCORE=ON -DARCORE_INCLUDE_DIR -DARCORE_LIB_DIR`,
  manifest `CAMERA`, `android.hardware.camera.ar` (required=false) and `com.google.ar.core` = optional. The C header
  is not vendored (ARCore Additional Terms): the developer clones google-ar/arcore-android-sdk and sets
  `ARCORE_SDK_DIR`; aiversebuild copies `libraries/include/arcore_c_api.h` into the generated project.
- CMake: `ARCORE_INCLUDE_DIR` / `ARCORE_LIB_DIR` (ARCORE_SDK_DIR fills both for a hand-made layout).
- Camera permission: `AiverseActivity.cameraPermission()/requestCamera()`; `ArCoreBackend::start` asks once and
  fails with "waiting for camera permission" until the player answers. `ArBackend::lastError()` gives the reason
  (ARCore, ARKit), and `ArProbe` retries `start()` once a second for a minute, logging each new reason.
- Checks: `xr_ar_probe` PASS (Fixed and float, now with the retry case); root ctest `xr_` 13/13; ArCoreBackend.cpp
  `-fsyntax-only -Werror` clang and GCC; aiversebuild `--target android --generate-only --ar` writes the Gradle and
  manifest entries and copies the header; without `--ar` the generated files are unchanged (no AR lines); without
  `ARCORE_SDK_DIR` it stops with the hint. The Gradle snippet configures in a stub Gradle project (task order:
  extractArCoreNatives before externalNativeBuild*). NOT RUN: a real Gradle/AGP build (no Android SDK or
  dl.google.com here), an ARCore phone.

### X8d — camera picture behind the scene (2026-12-14, branch; main frozen until v4.1.0)
- `ArBackend::cameraImage(ArCameraImage&)` (`ArSession::cameraImage`): full-range YCbCr 4:2:0 (luma + interleaved
  Cb,Cr, rows packed, row 0 = top) and `viewToImage`, the affine map from the game view to the image for the current
  display orientation and aspect. ARCore: `ArFrame_acquireCameraImage` (YUV_420_888) + `ArFrame_transformCoordinates2d`
  of three view corners; ARKit: `capturedImage` (420f) + inverse of `displayTransformForOrientation:viewportSize:`
  (`nativeArSetDisplay` now also passes the view size on iOS). Recorded and WebXR backends have none (the browser
  composites the camera itself).
- `engine/xr/ArNativeMapping.h`: `arUvTransformFromCorners`, `arUvTransformInverse`, `arPackYuv420` (separate planes
  with pixel stride or interleaved), `arCameraRgb` (BT.601 full range; the shader's CPU reference).
- `engine/xr/ArCameraBackground.h`: luma R8 + chroma RG8 textures, a full-screen triangle at depth 0.9999 without
  depth write queued as the first opaque draw (like the planet sky); GLSL + MSL. The AR probe client
  (`ClientArProbe.cpp`) draws it after `beginScene`, so the iPhone/ARCore check shows the camera behind the game.
- XR room `?ar-preview`: a synthetic camera picture (warm top, white stripe, cool bottom) behind the room through the
  same class; `check.cjs` reads the screenshot and checks camera pixels in the corners and the stripe (±12/255).
- Checks: `xr_ar_native_mapping` PASS (Fixed and float, new transform/packing/colour cases); XR room check PASS in
  headless Chromium (WebGL2 swiftshader): "replay, held cube, panel press, spectator view, AR camera background";
  `ArCoreBackend.cpp` syntax PASS (clang, GCC). NOT RUN: Metal (MSL) path, ARKit/ARCore pictures on phones. The
  CPU copy of the picture each frame (ARKit 1920×1440) is the simple first path; zero-copy (CVMetalTextureCache,
  ARCore OES texture) is the next step if phones show it costs too much.


### X8e — iPhone device build and install from aiversebuild (2026-12-14)

- Mac check of main 7d8b7b3c on an iPhone 15 Pro: ArKitBackend.mm syntax clean for iphoneos; `AR probe: backend=arkit
  started`, tracking limited -> tracking, 2-3 vertical planes, light 0.07-0.18. Camera picture behind the scene not
  captured from the Mac; the user confirmed by eye on the phone 2026-12-15 00:48 MSK that the camera picture is
  visible behind the game (Mushroom Clash).
- Found there: `aiversebuild --target ios --team` built only the simulator, the Mac built the device app by hand.
  Now `--team` + `--install` also runs `xcodebuild -sdk iphoneos -allowProvisioningUpdates DEVELOPMENT_TEAM=<team>`, and
  `--install` picks the first paired reachable iOS device from `xcrun devicectl list devices` and runs
  `devicectl device install app` + `device process launch <game id>`. Without `--install` nothing changes (CI passes
  `--team` with no Apple ID signed in to Xcode).
- Checks: aiversebuild compiles on Linux (gcc, -Wall -Wextra). Device path NOT run here (no Mac): needs the Mac thread.

### X8f — depth occlusion: real objects hide virtual ones (2026-12-15)

- `ArDepthImage` (metres along the view axis, optional confidence, `viewToDepth`) + `ArBackend::depthImage` /
  `ArSession::depthImage`; `ArFov` in `ArFrame` (+ `ArSession::fov()`, optional `"fov"` in recordings).
- ARKit: `smoothedSceneDepth` (else `sceneDepth`) with `confidenceMap`; same view -> image map as `capturedImage`;
  fov from `projectionMatrixForOrientation:viewportSize:zNear:zFar:`. ARCore: `ArFrame_acquireDepthImage16Bits`
  (DEPTH16 mm), view -> depth through `AR_COORDINATES_2D_TEXTURE_NORMALIZED`; fov from `ArCamera_getProjectionMatrix`.
- `ArNativeMapping.h`: `arFovFromProjection`, `arDepthToWindow` (render::mat4 depth rows, GL and zero-to-one),
  `arDepthFromMillimetres`, `arDepthFilter` (confidence), `arDepthAt` / `arOccludes` = CPU reference of the shader.
- `ArCameraBackground`: `uploadDepth` (R32F nearest), `setOcclusion(on, zNear, zFar, zeroToOne)`; a second pipeline
  with depth writes; the shader writes `gl_FragDepth` / Metal `[[depth(any)]]` (unknown = 1, far). `arCameraView`
  sets a render::Camera from the AR pose + fov. GPU-TWIN exempt (rendering), reference functions tested.
- ArProbe asks for depth and logs `fov=(...)` and `depth=WxH known=N% nearest=X m` (`depth=none` without).
- aiversebuild ios `--install --ar-probe` prints the `devicectl ... --console` command for the probe log (Mac
  report: launch without --console shows no AR probe lines).
- Checks: `xr_ar_native_mapping` (fov from mat4::frustum/perspective, window depth vs mat4::perspective both
  conventions, DEPTH16 with row padding, confidence filter, sampling, occlusion, fov recording round trip),
  `xr_ar_probe` (fov + depth summary, depth requested); ArCoreBackend.cpp clang/gcc -fsyntax-only -Werror against
  the real header. XR room `?ar-preview&ar-occlusion` in Chromium (WebGL 2): camera share left half 0.70 -> 1.00,
  right half unchanged 0.82 (demos/xr-room/check.cjs).
- iPhone 15 Pro (Mac, main 23ade9dc, 2026-12-14 23:10 UTC): every probe line `depth=256x192 known=100% nearest=0.33-1.78 m`,
  stable `fov=(-0.71,0.72,-0.33,0.34)`, no `[xr] AR background shader` error (Metal shader with the depth output
  compiles). The probe does not draw occlusion (the game camera is not the AR camera), so occlusion on screen is
  seen only in a game that uses arCameraView. NOT run: ARCore Depth on a phone (A05s has no ARCore).

### X6c — several live in-world panels (2026-12-15)

- `engine/ui/UiLayer.cpp`: the first live UiLayer initialises RmlUi (system, file, font interfaces, "main" context,
  debugger, Lua); a further `init()` creates its own context (`layerN`) with its own `UiRenderer` through
  `Rml::CreateContext(name, size, renderInterface)`, shares fonts and files of the first, keeps on-screen keyboard
  off, and its `shutdown()` removes only that context. When the first layer shuts RmlUi down, further layers still
  alive become inert (context null, shutdown safe). `attachLua` initialises the RmlUi Lua plugin only on the first.
- XR side needed no change: one `XrPanelView` per panel, `deliver()` the driver's events to each.
- Demo: XR room second panel right of the table ("Ping" button + live "Held cubes: N"); the scripted left laser
  presses it at frames 112-122 (`xr_room_pings`, check.cjs).
- Checks: `aiverse_ui_viewport_tests` (second and third layer: own context, sizes, documents through the shared
  files, input isolation, render size; further shutdown leaves the others; first shutdown makes further layers inert;
  texture cleanup; re-init) PASS; ctest `ui|xr_|markup`: only env failures (ui_sprites tool not built).
- ECS-only fix (2026-12-15): `ArBackend::cameraImage` + `depthImage` virtuals became one `images(camera*, depth*)`
  (ArSession.h back to its recorded 9 virtual hits, `ecs_only_engine` PASS); `ArSession::cameraImage/depthImage`
  unchanged for callers. Backends keep non-virtual helpers. Checks: ctest `^xr_|ecs_only` 14/14, ArCoreBackend.cpp
  clang/gcc syntax -Werror; ArKitBackend.mm needs the Mac syntax check.
