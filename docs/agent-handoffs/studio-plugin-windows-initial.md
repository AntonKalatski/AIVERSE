# Studio plugin windows, whole catalog and UI language — initial stage

Branch: `claude/studio-plugins-catalog-locale`. Code commit: `6ce8b7a707c7b05351aa7d0e6a9cbf6bdabf3ae2`.

## What changed

- `tools/studio-plugins/manager.py` replaces `tools/medical-sdk/manager.py`. It lists every plugin of the package
  catalog (AIVERSE-PACKAGES `index.json`, the same list as the site; bundled snapshot in
  `tools/studio-plugins/catalog.json`) and installs, updates and removes any of them. Builds: `aiverse-panel-1`
  (HTML, portable) or native for the host target. Requirements install first; removal is refused while a dependent
  is installed. Only manifest-listed files are extracted after size and SHA-256 checks; updates keep `<id>.previous`.
- `apps/editor/core/StudioPlugin.*`: `manageStudioPlugins(engineDir, action, id)`, `studioPluginWindows()`,
  `studioPluginWindow(plugin, window)`. Native ABIs (Medical, Hospital) and their loader are unchanged.
- `StudioHost.cpp`: `studio.pluginWindows`, `studio.pluginWindow` on the background worker.
- Web: plugin windows are dock panels `plugin:<id>/<window>` (`nestedDock.ts`), listed under Window → Plugins and
  in Find Window. `PluginWindowPanel.tsx` renders HTML windows in a sandboxed opaque-origin frame and Hospital SDK
  through the existing extension mount. Plugin Manager no longer opens plugins.
- Language: `src/locale.ts`, Window → Language and Editor settings → Language (EN/RU). Menus, Editor settings and
  Plugin Manager are translated. Plugin locale protocol: docs/handoff/studio-html5/plugin-windows.md.

## Tests actually run (Linux container, this commit)

- `python3 -B tests/studio_plugin_manager.py` — PASS (offline lifecycle). Recorded:
  docs/evidence/studio-plugin-windows-linux.json.
- Live catalog: refresh + install vision-sdk 0.7.38 into a temporary plugin home — PASS (panel.json, panel.html).
- `g++ -std=c++20 -fsyntax-only -Wall -Wextra -Werror` on `apps/editor/core/StudioPlugin.cpp` — PASS.
- `npm run typecheck`, `npm run build`, `npm run test:web` (incl. new tests/pluginWindows.test.mjs) — PASS.
- `python3 -m unittest discover -s tools/studio` — 3 failures, identical on the base commit (scene tests, unrelated).

## Not run

Mac quick gate, AppleClang build of Studio/aiversemcp, `tools/mcp/audit_registry.py`, WKWebView flow
(`apps/studio-web/tests/pluginManager.tsx` phases with vision-sdk and medical-sdk), Windows, screenshots.

## Limits and next steps

- Other Studio windows are still English; translate them window by window with `tr()`.
- Native packages other than Medical/Hospital have no loader; a generic native window declaration needs an ABI.
- Vision SDK must implement the panel side of the locale protocol (separate thread/PR in AIVERSE-Vision-SDK).
