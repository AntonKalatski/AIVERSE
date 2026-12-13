# studio-plugin-extensions — P2 trusted plugin runtime

Branch: claude/project-thread-yjy40b
Tested SHA: 5307727fbfcab3eb00d08388e265277cb573df45

## What changed
- apps/editor/core/StudioPlugin.cpp/.h: studioPluginRuntime() and studioPluginModule(id) read trusted UI plugins
  from disk on every call (enabled, requirements, native load state, safe mode, digests); plugin windows of these
  packages get kind "plugin"; manager status no longer asks for a restart for UI-only plugin changes;
  AIVERSE_STUDIO_SAFE_MODE=1 skips native and UI plugin code. StudioHost: studio.pluginRuntime, studio.pluginModule.
- apps/studio-web: pluginRuntime.ts (activate/deactivate, disposal, 10 s timeout, stale-start skip, safe mode,
  serialized sync), pluginHost.ts (studio API v1, Blob module loading, style injection, window registry, cross-window
  sync), App.tsx starts it, PluginWindowPanel renders kind "plugin" windows in an error boundary, Plugin Manager
  shows runtime state with Reload / Try again and a Safe mode toggle and syncs after each action.
- Catalog page parts moved to panels/catalog/CatalogParts.tsx/.css for reuse by the asset-pack catalog thread.
- Docs: plugin-extensions.md P2 section; editor-extension skill.

## Tests (Linux container)
Evidence studio-plugin-extensions-p2-linux: manager test, loader test (runtime list, module, tamper, disabled,
safe mode, kind plugin), tsc, test:dock 60/60 (pluginRuntime.test.mjs). Also vite build, StudioHost.cpp syntax check,
and a Chromium run with a fake bridge: a Blob-loaded trusted module added a Window menu item and a window rendered with
Studio's React and its injected style; Safe mode stopped it, removed the item and the style and called its cleanup.
NOT RUN: Mac WKWebView (Blob module import), real package install with hot reload, CMake/CTest.

## Next
Mac: install a trusted UI test plugin, check hot reload on enable/disable/update and Safe mode. Then P3 sandboxed RPC.
