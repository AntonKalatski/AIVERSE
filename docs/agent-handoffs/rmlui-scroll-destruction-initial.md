# Destroying a scrolling RmlUi element without undefined behavior

Base: main at f9c6428886. Branch `fix/rmlui-scroll-destruction-order`, commit 789510b4c8 (`third_party/rmlui`): backport of RmlUi 72437a0763 (RmlUi issue #968).

## Problem

`aiverse_ui_viewport_tests` fails under gcc ASan+UBSan on main at UI shutdown:

```
third_party/rmlui/Source/Core/WidgetScroll.cpp:75:27: runtime error: member call on address ... which does not point to an object of type 'Element'
note: object has invalid vptr
```

The stack runs `UiLayer::shutdown` > `Rml::Debugger::Shutdown` > `DebuggerPlugin::ReleaseElements` > `Context::Update` > `ReleaseUnloadedDocuments` > `~ElementLog` > `~Element`. `Element::~Element` clears its children, the scrollbar elements among them, and only then destroys its meta objects. `~WidgetScroll`, which `ElementScroll` owns in the meta, then calls `RemoveEventListener` on a scrollbar element that is already destroyed. Elements live in an RmlUi pool, so ASan sees no use-after-free, but this is undefined behavior. Any element with a visible scrollbar hits it on destruction; in this test it is the debugger log document. The engine shuts RmlUi down in the normal order, so the bug is inside RmlUi. In these runs the clang build does not report it.

## Change

Same change as RmlUi 72437a0763 (released in RmlUi 6.3; the vendored copy is 6.1). It is the sibling of b744eb855b, which #371 already backported.
- `Element::~Element` destroys its meta objects before clearing its children.
- `third_party/rmlui/README-vendor.txt` lists the local change.

The RmlUi unit test of that commit (`Element.ScrollbarDestruction`) is not vendored, because it needs RmlUi's test shell. `aiverse_ui_viewport_tests` under gcc UBSan covers the case.

## Tests

- Red, main f9c6428886, Linux gcc ASan+UBSan, target `aiverse_ui_viewport_tests`, CTest `ui_viewport`: 1 of 1 failed, UBSan vptr at `WidgetScroll.cpp:75` (https://github.com/VirtualMaestro/AIVERSE/actions/runs/49179487458). An earlier full-build red run (49170473424) ran out of runner disk while linking and ran no tests.
- Green, this branch at 789510b4c8, Linux gcc and Linux clang ASan+UBSan, full build, CTest `ui|rml`: 29 of 29 pass on each job, `aiverse_ui_viewport_tests` included, no `runtime error` in the log (https://github.com/VirtualMaestro/AIVERSE/actions/runs/49170638683).

## Not run

macOS, Windows, Android, web.

## Next step

Review, then PR to upstream. Alternative for the author: update the vendored RmlUi to 6.3, which contains both #968 fixes.
