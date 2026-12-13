# studio-plugin-extensions — P3 sandboxed plugins

Branch: claude/project-thread-yjy40b
Tested SHA: cb309642838a921d4d21401c08d1fa4e81be74da

## What changed
- apps/editor/core/StudioPlugin.cpp/.h: the runtime list now includes sandboxed UI plugins with `trust` and the
  permissions accepted at installation (state.json ∩ declared); UI files are digest-checked when listing; sandboxed
  windows are kind "plugin" and ready without a restart; requirement messages use plugin titles.
- apps/studio-web: pluginSandbox.ts (frame bootstrap, RPC handler, frame wiring, SandboxWindow), pluginPermissions.ts
  (permission → method table, ops patterns), pluginHost.ts runs sandboxed plugins as frame-backed runtime modules,
  pluginRuntime.ts passes plugin info to load; PluginWindowPanel waits for the window list before choosing a renderer.
- tools/studio-plugins/manager.py refuses unknown permissions.
- Docs: plugin-extensions.md P3 section; devlog entry and roadmap item studio-plugin-sandbox.

## Tests (Linux container)
Evidence studio-plugin-extensions-p3-linux: manager test, loader test (sandboxed entries, accepted permissions),
tsc, test:dock 64/64 (pluginSandbox.test.mjs). Also vite build and a Chromium run with a fake bridge: a sandboxed
frame added a menu item whose run read the snapshot (project.read) and stored the count, was refused entityDelete,
could not read parent.document, registered a window whose mount frame rendered "Window main: 3 entities", and safe
mode removed the item and both frames. `site build.py check` 0 errors.
NOT RUN: Mac WKWebView (opaque-origin frame, Blob import inside it), CMake/CTest.

## Next
Mac check of a sandboxed test plugin. Then P4 slots and wrap/replace/hide in built-in windows.
