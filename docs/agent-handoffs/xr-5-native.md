# XR 5.0 • X10b/X10c and X8f follow-up

Roadmap inputflow/xr-ar remains in progress for 5.0.0. The remaining platform checks are listed in docs/agents/xr.md.
Continued claude/project-thread-0lvhp4 at a70561082c15bcee3486534f02c4948453f058b5 after checking 197 linked worktrees and four open PRs.
The previous commit was in main as #606. Merged main 5e16bb08056b090641b4e183bd44704665a82990 into the branch at 5148d86626af6dd86bac43850ab6bc7db184388a.

Verify the registered tools in a built standalone MCP and native StudioSession using synthetic recordings. Check the five readers on live ECS pools through StudioRuntimeInspect, the InputFlow simulator and the ARKit translation unit after the unified images() change. No camera, microphone, mobile device, or XR runtime is needed for these checks.

Pre-fix regression on the existing Mac aiversemcp binary using a reversed three-frame recording returned trackedSeconds = -3 instead of 2. Use the ordered ArRecordedBackend frames in the summary to align recording playback and tool output. Two XR read operations also lack the Studio read-only flag.

## Stage X10d

Plan d04391f7bbe17c71f19843681077aceb63df57d4. Code 95d10fa988d1592f6132790c22b228f913de2518.
The native runs in docs/evidence/xr-5-native.json were repeated from the clean code commit.
B is the compatible Mac build of the base. M holds isolated test binaries built using those same libraries.

- engine/xr/ArSession.h exposes the stable sequence of recorded frames to engine/xr/XrTools.h. No second parse or sort. Reversed timestamps now give 2 tracked seconds in the same 3-second test recording. tests/xr/xr_tools_tests.cpp passed in fixed and float modes.
- tests/xr/mcp_recording.py and CMakeLists.txt add xr_mcp_recording. The relinked standalone aiversemcp passed the three XR calls, hit before/after detection, invalid recording and zero direction refusal and project containment. CTest 1/1. Registry 718 tools, 35 required families including xr, no mismatch.
- apps/studio-native/StudioTools.h now marks all three reads. apps/studio-native/tests/StudioSessionTests.cpp and StudioXrContract.h check studio.ops and studio.op, no revision or undo change and actual component readers for XrRig, XrGrabbable, XrHeld, XrTeleporter and XrWorldPanel, including removal. Fixed a test constructor error before the run. The native --xr session passed. No WebView or headset UI capture.
- InputFlow XR simulator, rig, grab, teleport, world UI, panel view, fake haptics, AR session, native mapping, recorded AR probe, WebXR protocol and fixture packing all passed. Compute twin and numeric mode checks passed.
- ArKitBackend.mm compiled to an arm64 object with ARC and iPhoneOS SDK 26.2 after the images() change. No device launch. Earlier iPhone tracking, camera and LiDAR findings on other commits remain in docs/agents/xr.md. They do not prove on-screen occlusion on this commit.
- No camera, microphone, phone or headset access. Still open are Android OpenXR hosting, hardware focus/hand/controller checks, ARCore device validation, on-device occlusion and timing, Windows and headset browsers. The Studio tools expose recorded-data queries. No separate AR timeline or ArAttached fields were verified at this stage. No main integration or publication.

## X10e plan

Review of b9b831daef4a3e0b3589244f3e7166017f917d24 found two manifests with runtime disabled despite engine paths. Correct the traits for xr-inspectors and xr-tools. Complete the missing read-only ArAttached fields through the same component inspector. Preserve unsigned anchor IDs as strings for WebView clients, expose metres and turns, and verify removal.

## X10e verification

Plan e43383ad5ad3d2a5f80efc606cebc1b816924f39. Implementation d1efd2fb6333557c0ab403b4e6597d342b7f2f73.
The recorded rerun from this clean commit is docs/evidence/xr-5-attached.json. The earlier X10d report stays in history.

- engine/xr/XrTools.h and apps/editor/core/XrOps.cpp expose the read-only ArAttached client component in the existing inspector. Its opaque anchor ID is text, its offset is in metres and yaw is in turns. No changes to ECS ownership, saves or AR tracking.
- tests/xr/xr_tools_tests.cpp checked all field kinds and an ID above the JavaScript safe integer range in both numeric modes. apps/studio-native/tests/StudioXrContract.h exercised six real component readers, exact anchor ID, position and rotation values, removal, and read-only Studio operations. Rebuilt native StudioSession and aiversemcp with XrOps before repeating the recorded checks. CTest xr_mcp_recording passed.
- A clean partial audit covers four XR manifests after correcting the runtime traits. Hardware, WebView capture, standalone AR timeline and performance checks remain pending at this stage. No physical device or AV input was used.

## X10f · 2026-12-16 · claude/project-thread-gn64qd

Merged 50546cf22678fa64a5ec4dd519b3f412a0e063bb in
a2b7db11bdf60f393a59670a01203f07ba66aa52. The 18 XR paths from X10d/e
merged cleanly, keeping the G6g entry point and all pre-existing checks.
No migration functions touched. No public API, map or CI changes here.

Rebuilt XrOps, StudioSession and the StudioXrContract fixture on Mac arm64.
The first header copy lacked its tests directory. After creating it,
all three read-only ops and all six component readers passed. Runtime panel
displayed a replay of the native inspector responses, including the exact
anchor 9007199254740993. WKWebView called the real three XR ops. No live
device, headset, camera or microphone. tests/xr/mcp_recording.py passed.
tools/mcp/audit_registry.py verified the XR family and registry equality.
The first arm64 MCP lacked eight unrelated balance tools from newer main.
The first ar_native_mapping link omitted ArNativeNone.cpp. Repeat with
its declared source and the fake haptics backends.

Four additional standalone MCP calls incorrectly accepted negative time,
text time, a text origin coordinate and a text direction coordinate.
Next validate the existing schema in the shared XrOps implementation
and test those cases. Full Mac and platform gates NOT RUN.

## X10f · verified ray schema and WebView

Plan 0dff0bcc5f24bcfbda7f903cb0dcd1f783200b79. Code and tested checkout
6f878b6cd06b07964df79d17b615cfdfa4a58752. apps/editor/core/XrOps.cpp
validates time and vector coordinates before opening a recording.
tests/xr/mcp_recording.py covers six malformed cases and omitted time.
Updated docs/devlog/systems.json, generated docs/devlog/live/site.json,
docs/features/xr-tools.json and docs/features/xr-inspectors.json.
No schema or valid-call change. No edits to migration or CI.

See docs/evidence/xr-5-ray-webview.{json,log.txt,png}. Rebuilt the
arm64 StudioSession, XrOps and StudioXrContract against cached Release
libraries as for G6g. The first BalanceOps compile needed the matching
BehaviorAdaptive.h. After including it the audit passed all 36 families
and 726 registrations. The native session fixture exported the result of
inspector.entities with query ref:<entity> and the inspect result before
removal. Only gameEntities and gameInspect in the isolated WebView replayed
those two responses. The XR tools ran over the native host bridge. Verified
the 3-second recording with 2 tracked seconds, timed ray hits and four
malformed requests. Runtime showed six cards. ArAttached retained the
exact anchor 9007199254740993, offset and yaw.

Built tests/xr/{xr_tools,ar_session,ar_native_mapping,ar_probe,webxr_protocol,
xr_rig,xr_grab,xr_teleport,xr_world_ui,xr_panel_view,xr_haptics}_tests.cpp
with clang++ -arch arm64 -std=c++20 -O0 -g0 -DNDEBUG, engine/core/Fixed.cpp
and engine/data/Json.cpp, ArNativeNone for probe and native mapping,
HapticsCommon and HapticsNone for haptics. All eleven passed with
AIVERSE_NUMERIC_FLOAT=0 and again with 1. WebXR packing, numeric mode,
twin catalog, site and standalone XR MCP passed. ARKit arm64 compile
passed, no device launch. No CI, full suite, headset, phone, live
occlusion or controller acceptance. Hand back live hardware and hosted
runtime checks. Next queue item REEL.

## Repeat with REEL and G6g

On 8f46f39ff212fa1e2119d18c2ddde3e95716658e the XR sources and tests,
Studio service and XrOps inputs matched the 6f878b6cd0 run. Reused the
arm64 fixture, MCP and eleven XR binaries per mode. Both modes passed
again, as did WebXR packing, MCP recording and registry checks, numeric
mode, twin catalog, site and compilation of the ARKit backend for iOS.
Commands and output are in docs/evidence/xr-5-combined.{json,log.txt}.
The xr-tools, xr-inspectors, xr-ar-session and xr-native-ar manifests
retain earlier platform results in their evidence lists. The WebView
run remains separate. Live hardware checks are still outstanding.

## Post-SIMD and bilingual site repeat

Site 844f5ed377e5f1cd2fa5989be361c3d19be4ed81 includes
docs/devlog/entries/2026-12-16-xr-recording-ray.json and references
the ArAttached WebView snapshot. Tested df93008cba3b92a49869e6c48a80b6088d101bf7.
docs/evidence/xr-5-site.{json,log.txt} records the standalone MCP,
native Studio fixture, both sets of 11 XR tests, WebXR packing, ARKit
compilation and the host-independent OpenXR binding table assertions
from tests/xr/openxr_input_tests.cpp. Compiled just tableChecks against
OpenXrBindings.h. No OpenXR SDK or runtime, Emscripten command, live
headset or phone session here. The Runtime card replays native test
scene data, as indicated in the Russian and English captions and text.
No platform signoff. Next verify actual headset and AR runtime input
on a supported device, including haptics, tracking and occlusion.

## Runtime snapshot after site work

The ready check detected a stale earlier report after the CMake and
site updates. Repeated the actual recording operations and the two
fixture-backed inspector reads with the integrated ScanPanel test
host on 8d51b0c54af365cf50aa8016ed66a46e1050e40d. See
docs/evidence/xr-5-runtime-repeat.{json,log.txt}. Six component
readers, three native recording and binding operations, four invalid
requests refused, anchor ID preserved. The PNG matches the site image
byte for byte. Original run retained in the evidence list. No live XR.
