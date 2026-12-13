# studio-plugin-extensions — P4 slots and parts in built-in windows

Branch: claude/project-thread-yjy40b
Tested SHA: fde55a9b59856220eb7249abcb65c8a2c5f237fe

## What changed
- apps/studio-web/src/studioSurfaces.ts: catalogue of slots (inspector.header/sections, hierarchy.toolbar/row,
  assets.toolbar, scene.toolbar, statusbar.left/right; which allow sandboxed frames) and parts (window.<kind>,
  inspector.component, inspector.addComponent, hierarchy.toolbar, statusbar); window.plugin_manager is protected.
- contributions.ts: overridePart (hidden | replace | wrap, order) and partPlan; disposeOwner removes part overrides.
- components/ExtensionSlot.tsx: StudioPart (hide, last replace, wraps inner-first) with boundaries that fall back to
  the original content; slot and part renders now run inside their boundary (a throwing render no longer escapes).
- Placed in InspectorPanel, HierarchyPanel, AssetsPanel, StudioStatusBar and StudioPanelRenderer (every built-in
  window wrapped as window.<kind>; scene.toolbar slot).
- pluginHost.ts: studio.parts.override/hide/wrap/replace for trusted plugins; sandboxed plugins get slots.add (frame
  slots only, height 16–480) and parts.hide via RPC; pluginSandbox.ts adds slot frames (mountSlot, slot.onProps,
  SandboxSlot, plainProps).
- Docs: plugin-extensions.md P4 section, editor-extension skill note, devlog entry and roadmap item studio-plugin-slots.

## Tests (Linux container)
Evidence studio-plugin-extensions-p4-linux: manager test, loader test, tsc, test:dock 69/69 (part plan, protected and
unknown parts, catalogue placement guard, sandbox slot RPC limits, plain props). Also vite build and a Chromium run of
the browser preview: a trusted slot and a sandboxed frame ("Sandboxed: statusbar.right playing=false") in the status
bar, a throwing slot hidden, status bar wrapped then hidden and back, Hierarchy window replaced with the original
inside, a throwing wrap of window.hierarchy fell back to the window, plugin_manager override refused, disposeOwner
removed everything including frames. `site build.py check` 0 errors.
NOT RUN: Mac WKWebView, CMake/CTest (no native change).

## Next
Mac check of P3 and P4 test plugins. Then P6 signed catalog (verified author from the signature).
