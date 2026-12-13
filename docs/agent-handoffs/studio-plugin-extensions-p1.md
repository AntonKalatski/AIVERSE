# studio-plugin-extensions — P1 package format, enable/disable, generic native loader

Branch: claude/project-thread-yjy40b
Tested SHA: 037d7f039f6ae1fb85e6b227583588152723e91e

## What changed
- tools/studio-plugins/manager.py: aiverse-studio-plugin-1 manifests (trust, permissions, entry, contributes, files),
  portable target `aiverse-studio-plugin-1`, actions enable/disable with requirement checks, per-user state.json
  (disabled ids, permissions accepted at installation), status fields enabled/trust/permissions.
- apps/editor/core/StudioPlugin.cpp/.h: generic loader for every plugin.json package in dependency order, version
  ranges, disabled state, digest checks, op naming, no plugin ids; studioPluginExtension(panel) replaces
  studioPluginScript/Style; status adds extends and loadError. StudioSession uses studioPluginExtension.
- Plugin Manager: Enable/Disable, access and permissions, load errors, confirmation before full-access installs;
  medical-specific CONTRIBUTES map removed (extends comes from the loader).
- Tests: tests/studio_plugin_manager.py extended; CTest studio_plugin_loader (tests/studio_plugins/) with fake legacy
  and current modules; tests/studio_plugins/run_standalone.sh builds it without CMake.
- Docs: docs/handoff/studio-html5/plugin-extensions.md (P1 section), plugin-windows.md, editor-extension skill.

## Tests (Linux container)
`python3 tools/agents/evidence.py --id studio-plugin-extensions-p1-linux -- bash -c "python3 tests/studio_plugin_manager.py && tests/studio_plugins/run_standalone.sh && cd apps/studio-web && npx tsc --noEmit && npm run test:dock"`
→ exit 0: manager PASS, loader PASS, 49/49 web tests. The loader test also passed with ASan/UBSan. `vite build` passed.
g++ -fsyntax-only on StudioSession.cpp passed. NOT RUN: CMake/CTest build, aiversemcp audit, Mac WKWebView,
real Medical SDK 1.5.3 / Hospital SDK 0.2.0 packages on Mac (published plugin.json files were checked by hand:
legacy ABIs, Hospital requires medical-sdk baseline 1.5.3).

## Behaviour changes to check on Mac
- Hospital SDK window title comes from plugin.json title or the id ("Hospital SDK").
- Hospital's Medical SDK version check now comes from its `baseline` (>=1.5.3).
- A plugin op that duplicates an existing op is skipped with a log line.

## Next
P2: trusted runtime `activate(studio)` on the P0 registry, hot reload of UI plugins, safe mode.
