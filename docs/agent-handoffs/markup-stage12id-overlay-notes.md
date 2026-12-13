# MARKUP Stage 12I-D — overlay redesign (variant B) and per-mark notes

Branch claude/markup-visual-b, based on main after #415. User picked variant B (minimal) from three mockups and asked for a phone version and a text field on every mark.

Changed: apps/client/MarkupDebugHost.h (draw(), stroke(), helpers), apps/client/MarkupDrawingInput.h (occluders), engine/markup/MarkupSession.h (Stroke::note, Session::setNote, validNote/hasInstruction, export), tests/markup/markup_session.cpp, tests/markup/markup_drawing_input.cpp, docs/markup.md.

Evidence (Linux x64, GCC 13, Debug): 23 portable markup tests pass under ASan/UBSan (markup_studio_capture passes without -Werror; GCC ASan false positive known), markup_session gains note checks, markup_drawing_input 54 checks incl. occluders. AiverseGame Debug built and driven under Xvfb with software Vulkan at 1280x760, 430x900 and 900x420 (touch emulation); saved bundle task.txt contains the three notes under their regions.

Not run: Mac quick gate, Metal, iOS/Android devices, Studio native/HTML (notes not exposed there), bridge-enabled build (Agent panel compiles only with AIVERSE_BRIDGE_ORIGIN; not built here).
Next: Mac quick gate on merged main; bridge-enabled build check; Studio note fields.
