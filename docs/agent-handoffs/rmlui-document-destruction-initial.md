# Closing an RmlUi document without undefined behavior

Base: main at 466bbd7bf0. Branch `fix/rmlui-document-destruction-ubsan`, commit 47b9220c7e (`third_party/rmlui`): backport of RmlUi b744eb855b (RmlUi issue #968).

## Problem

`aiverse_ui_viewport_tests` fails under clang ASan+UBSan on main (fork CI run https://github.com/VirtualMaestro/AIVERSE/actions/runs/48182318272):
UBSan `vptr` in `third_party/rmlui/Source/Core/Element.cpp:2109`. When an `ElementDocument` is destroyed, `~Element` runs after `~ElementDocument` and calls `owner_document->GetContext()` while `owner_document == this` and the dynamic type is already `Element`. The same happens for the document's descendants. Undefined behavior; harmless in practice today because the getter is not virtual.

## Change

Same change as RmlUi b744eb855b (released in RmlUi 6.3; the vendored copy is 6.1):
- `Element::SetOwnerDocument(document, force_set)`: returns early when nothing changes; a document changes its own owner only when forced.
- `~ElementDocument` calls `SetOwnerDocument(nullptr, true)`, so the document and its descendants are detached before `~Element` runs.
- `third_party/rmlui/README-vendor.txt` lists the local change.

The RmlUi unit test of that commit is not vendored (it needs RmlUi's test shell); `aiverse_ui_viewport_tests` under UBSan covers the case.

## Tests

- Red, main: run 48182318272 above (UBSan vptr in `aiverse_ui_viewport_tests`).
- Green, clang ASan+UBSan, CTest `ui|rml` (16 tests, `aiverse_ui_viewport_tests` included), no `runtime error` in the log: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48254614628
- Windows MSVC Release, local: `aiverse_ui_viewport_tests` builds and passes ("embedded UI: 0 failures").
- Web (Emscripten) + Chromium: https://github.com/VirtualMaestro/AIVERSE/actions/runs/48254620104 (web job success; the gcc job of that run lost its runner, the MinGW job hit the main build error that #352 fixes).
- Linux x64 gcc, all CTest, 697 of 697 pass; MinGW cross build + `aiverse_tests.exe` under Wine, 275846 checks, 0 failed (MinGW with #352 merged in, because main does not build there without it): https://github.com/VirtualMaestro/AIVERSE/actions/runs/48259397324

## Not run

macOS, Android.

## Next step

Review, then PR to upstream. Alternative for the author: update the vendored RmlUi to 6.3, which already contains this fix.
