# MARKUP Stage 12I-F handoff: live camera inside MARKUP

Branch: `claude/markup-live-camera` (based on main `a31cab5b`).

## Changed
- `apps/client/MarkupDebugHost.h`: camera mode (Camera action, live paused frames, bar with Capture frame / Back / Resume), recapture through `PauseGate::requestRefresh` with retirement of the previous frame textures, camera home restored in `leave()` before resume, `Icon::Camera`, smaller frame actions on narrow screens.
- `apps/client/GameClient.h`, `GameClientInput.cpp`: `markupCameraAvailable`, `markupCameraSnapshot` (restorer), `markupCameraNavigate` (ground-anchored pan, distance zoom), presentation only.
- `apps/client/main.cpp`: binds the three camera callbacks.
- `docs/markup.md`: Stage 12I-F.

## Evidence (Linux x86_64, GCC 13, this session)
- `AiverseGame` Debug built; Xvfb + `--gfx vulkan`: desktop 1280x760 camera drag and wheel zoom with the tick unchanged (610), Capture frame then a mark on the new frame, Close & resume restored the original camera (screens compared); Back kept the old frame and its mark; phone portrait 430x900 with `AIVERSE_TOUCH_EMULATE=1` one-finger drag and capture.
- Bridge-enabled `apps/client/main.cpp` `-fsyntax-only` with synthetic `AIVERSE_BRIDGE_*` defines: exit 0.
- Input routing reuses `MarkupDrawingInput` (portable test unchanged and passing from Stage 12I-E).

## Not run
Real-device pinch, Android/Vulkan device, Mac quick gate and Metal, bridge build link and LivePatch interaction with camera mode (camera is disabled while a patch session or local proposal exists).

## Next
Mac quick gate on the merged tree; device check of pinch and two-finger pan in camera mode.
