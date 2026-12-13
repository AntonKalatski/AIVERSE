# studio-plugin-extensions — Plugin Manager search, plugin page, download progress

Branch: claude/project-thread-yjy40b
Tested SHA: 10a8ed0a2ff7ac0898222d2adaa8d08c5811d460

## What changed
- tools/studio-plugins/manager.py: streamed download with size/sha checks and a throttled progress file
  (`.downloads/progress.json`); status carries description, media, logos, license, release and requiredBy; media and
  text are sanitized (https only, no credentials, limits); bundled catalog fills page data missing from the live index.
- tools/studio-plugins/catalog.json: descriptions (en/ru), screenshots and licenses for Medical, Hospital and Vision.
- apps/editor/core/StudioPlugin.cpp: action `progress`; apps/studio-native/StudioHost.cpp: `studio.pluginProgress`.
- apps/studio-web: PluginManagerPanel rewritten as search + filter tabs + list + plugin page (gallery, description,
  version/dependency/window cards, progress); pure helpers in src/panels/pluginCatalog.ts; RU strings; types.
- Tests: tests/pluginCatalog.test.mjs (test:dock); manager and loader tests cover progress and page data;
  tests/pluginManager.tsx opens the page from the list.

## Tests (Linux container)
Evidence command: `python3 tests/studio_plugin_manager.py && tests/studio_plugins/run_standalone.sh && cd apps/studio-web && npx tsc --noEmit && npm run test:dock`.
Also: `vite build` passed; g++ -fsyntax-only on StudioHost.cpp passed. Visual check in Chromium with a fake bridge
at 1100 px and 460 px (list, Medical page with gallery, Vision install with progress).
NOT RUN: CMake/CTest build, Mac WKWebView, real installs with progress on Mac.

## Next
Mac visual check of the panel and a real install with progress. Then P2 (trusted runtime activate(studio)).
