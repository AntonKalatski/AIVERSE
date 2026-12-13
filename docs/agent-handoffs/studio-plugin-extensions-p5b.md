# studio-plugin-extensions — P5b Dev mode, SDK helper, example

Branch: claude/project-thread-yjy40b
Tested SHA: 88822995984bbd0c471e9ca3dbaf10dcebf9e2b8

## What changed
- tools/studio-plugins/manager.py: actions devmode_on/devmode_off/install_local/reload_local; state.json `devMode`
  and `local` {id: folder}; install_local stages plugin.json plus listed files, checks digests and dependencies, then
  places the package (sandboxed or trusted); devmode_off disables folder plugins and their dependents; enabling a
  folder plugin needs Dev mode; status has per-plugin `local` and top-level `devMode`; no catalog update for folder installs.
- tools/studio-plugins/sdk.py: digest / check / pack.
- examples/studio-plugins/hello-studio: sandboxed example (menu item, status bar slot, op hello_studio_count).
- apps/editor/core/StudioPlugin.cpp/.h, apps/studio-native/StudioHost.cpp: new actions; install_local passes `path`.
- apps/editor/core/PackageOps.cpp: MCP op studio_plugin_dev {install path | reload id}, only while Dev mode is on.
- apps/studio-web: Plugin Manager Dev mode toggle with warning, folder field + Install from folder, Local badge,
  Reload from folder; types and ru strings.
- Docs: plugin-extensions.md P5b section, editor-extension skill note, devlog entry with a capture, roadmap
  studio-plugin-extensions → done.

## Tests (Linux container)
Evidence docs/evidence/studio-plugin-extensions-p5b.json: manager test (with Dev mode block), standalone loader /
frame policy / op calls, sdk.py check of the example, tsc, test:dock 93/93. Capture: Playwright driving
PluginManagerPanel against the real manager.py (offline catalog). Syntax check of the changed native files.
NOT RUN: CMake build of Studio/aiversemcp, MCP call of studio_plugin_dev, Mac.

## Next
Mac check of Dev mode (install hello-studio from a folder, reload, Dev mode off) via the Mac thread. Add the author
key to verified-authors.json once plugins/*/signatures.json are on the catalog main.
