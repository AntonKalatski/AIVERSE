# studio-panel-input — Stage 2: Command chord, Undo and Redo

Base: Stage 1 b6c26bcf8 on `feature/hospital-engine-dec05`.

- `apps/studio-native/StudioPanelInput.h`: Boolean action `Command` (LeftCtrl, RightCtrl, LeftSuper, RightSuper;
  mapping IDs 12–15). `Undo` (Z, chord Command, not Shift; ID 105) and `Redo` (Command+Shift+Z ID 106,
  Command+Y ID 107) emit `undo`/`redo` outside a drag. Rotate and Delete now require not-Command, so
  Command+R and Command+Backspace stay with the host. Undo/Redo mappings are not in the rebindable set yet.
- `apps/studio-native/StudioPanelInputHost.h`: DOM codes ControlLeft/Right and MetaLeft/Right.
- `apps/studio-web/src/ui/panelInput.ts`, `apps/studio-web/src/types.ts`: event kinds `undo`, `redo`; the focused
  panel element prevents the browser default for captured keydowns (except Tab and text fields).
- `apps/studio-native/tests/StudioPanelInputTests.cpp`: Command+Z, Command+Shift+Z, Ctrl+Y, plain Z and
  Command+R cases.

Checks: syntax-only C++ compile of the test and strict `tsc` of the transport (Linux container). CTest and
Studio build NOT RUN (Mac job 46 builds the branch tip it fetches).
Next: Mac result; Hospital SDK editor migration consumes these events.
