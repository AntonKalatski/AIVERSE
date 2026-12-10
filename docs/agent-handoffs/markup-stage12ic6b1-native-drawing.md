# MARKUP Stage 12I-C6B1 — native annotation gesture owner

Owner Studio/client; branch feature/markup-completion; PR #342.
Review base b554689e6221de7e80f0f3ce9a689837ffc9d78b.
Plan f1ce57c272359fc4789096679c90e33a1931c5a0.
Implementation c01acbfcd4e1e88be8e91bb9c09018c0f3ba776f.

Standalone Debug drawing uses the canonical InputFlow platform adapter with a separate Markup.Drawing context. Pressed begins a stroke only inside the actual frozen image layout; motion extends the admitted mouse/touch gesture; Completed finishes it, Canceled discards it. Frame or layout changes, preview/refresh, focus loss, resize, keyboard layout change and touch interruption invalidate the gesture. Retain physical held levels across context replacement and isolate the first admitted touch. ImGui only supplies visible image geometry/rendering and ordinary widgets; raw image button activation/IsMouseDown no longer decides annotation. Existing Session, Redactions, PauseGate and LivePatch owners remain unchanged. Mouse/touch drawing uses default canonical mapping IDs; customizable pointer mapping UI is not included.

Changed: apps/client/MarkupDrawingInput.h, apps/client/MarkupDebugHost.h, tests/markup/markup_drawing_input.cpp, CMakeLists.txt, tools/markup-stage12-mac.sh, docs/markup.md, docs/features/aiverse-markup.json; planning also changed docs/devlog/systems.json.

Verification: inspected exact published sources. Static check confirmed no old image InvisibleButton/IsMouseDown drawing admission in host, all 26 runner CTest names match registered CMake targets. New fixture authored for held-before-entry, outside-image press, secondary button, normalized geometry, frame change, focus, resize, touch cancellation and competing pointer samples. C++ compilation and test execution NOT RUN. Full native/HTML, actual pointer and focus/remapping, GPU/Metal, catalog and strict feature gate remain NOT RUN on this changed tree. Existing formal report remains historical. Architecture remains FAIL until the HTML5 gesture migration and actual native/Studio verification complete. Main unchanged.

Next: HTML5 Game/Scene semantic drawing via the existing shared PanelInput and native frame/lease/view-bound owner; maintain cancellation on async response, focus and capture loss. Then integrated Mac verification with updated target set and packaged Debug client.
