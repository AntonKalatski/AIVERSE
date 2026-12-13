# Studio: closing while a build is running — issue #372

Owner: studio. Branch `claude/project-thread-mm3bcr`.

## Change

- `StudioHost::confirmWindowClose()` (window close and app quit on all three platforms): when `Workspace::building()`,
  a dialog "A build is running" offers **Wait and Close** (window stays open with build progress; `tick()` calls
  `platform_.requestClose()` once the build ends), **Stop Build and Close** (`Workspace::cancelBuild()`, the Build
  panel's path) and **Cancel**. Then the existing unsaved-changes prompt (`confirmClose()`).
- `StudioPlatform::chooseAction(title, message, actions)` (default: first action through `confirmDiscardChanges`)
  and `StudioPlatform::requestClose()` (default no-op). Implemented: macOS NSAlert / `performClose:`; Windows
  MessageBox Yes/No/Cancel / `WM_CLOSE`; Linux GTK message dialog / `gtk_window_close`.
- `~Workspace()` unchanged: headless owners (`aiversemcp --no-editor`, `aiverse_modeling`) still wait for their build.
- Windows end-session (`WM_QUERYENDSESSION`) and project switching keep `confirmClose()` only.

## Tests

- `g++ -std=c++20 -fsyntax-only apps/studio-native/StudioHost.cpp`: clean.
- NOT RUN: macOS / Windows / GTK compile and a manual close during a build (no toolchains here).
