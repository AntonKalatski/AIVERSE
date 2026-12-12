# studio-plugin-extensions — Mac round 2 follow-ups

Branch: claude/project-thread-yjy40b
Tested SHA: 32753e090490ed64703f78b37d716528f0736ea4

Mac round 2 (Studio at e64fab28) passed P3/P4 sandboxed, disabled tab, Version card, instant Disable and P5a MCP
ops. This change answers its nits and question.

## What changed
- Sandbox frames follow Studio's theme: init carries theme, aiverse-plugin-theme on change, data-theme and
  --aiverse-* CSS variables in the frame, frame color-scheme kept equal to the page (else WebKit paints white);
  studio.theme()/onTheme(listener).
- Disabled plugin tab keeps its window title (pluginWindows.ts remembers titles; rememberPluginPanelTitle).
- studio_plugin_runtime: page {state, error} reported by the page (studio.pluginRuntimeReport ->
  setStudioPluginPageStates), so a failed activate is visible to agents; ready keeps meaning "package loads".
- Plugin window marker: PluginTabMark on dock tabs for plugin:<id>/... windows and built-in windows a plugin
  replaced/wrapped (partChanges, owner labels set from the plugin title/version); Plugin Manager Windows card lists
  replaced/extended windows (ownerPartChanges); activation logged as info.
- Docs: tools/list needs aiversemcp to see the same AIVERSE_STUDIO_PLUGIN_HOME.

## Tests (Linux container)
Evidence studio-plugin-extensions-mac2-fix-linux (exit 0): manager, loader (+page states), frame policy, op calls,
Chromium sandbox frame (ready/error, theme light->dark), syntax of changed native files, tsc, test:dock 80/80.
NOT RUN: Studio build, Mac.

## Mac re-check
Dark theme sandbox frame readable; disabled plugin tab title; studio_plugin_runtime page.state failed for boom-test
via the agent link; puzzle mark on the Human Creator tab with "Human Creator 0.1.0" tooltip; Plugin Manager Windows
card "Replaces: Human Creator".
