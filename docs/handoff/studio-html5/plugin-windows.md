# Plugin windows and the Studio language

## Catalog and installation

Window → Plugin Manager lists every plugin of the package catalog, the `plugins` array of
AIVERSE-PACKAGES `index.json` that the site also renders. Studio ships a snapshot in
`tools/studio-plugins/catalog.json` and reads the live index when the manager opens or on Check for updates.
`tools/studio-plugins/manager.py` picks the build for this machine: a portable `aiverse-panel-1` build, or a native
build whose `target` is the host (`darwin-arm64`, ...). Install resolves `requires` first. Remove is refused while
another installed plugin requires the package. Only fixed actions and a catalog plugin id come from the UI.

Packages install into `~/.aiverse/StudioPlugins/<id>` (`%LOCALAPPDATA%\AIVERSE\StudioPlugins` on Windows,
`AIVERSE_STUDIO_PLUGIN_HOME` for a disposable profile). Only the manifest and the files it lists are extracted, each
checked against its SHA-256. Updates keep `<id>.previous` until the new folder is in place and recover after an
interruption. Removal deletes only the package's own files.

## Window menu

The manager never opens a plugin. Each window of an installed plugin appears under Window → Plugins and in Find
Window as the dock panel `plugin:<id>/<window>`. `studio.pluginWindows` lists them; `studio.pluginWindow` returns
the verified HTML of one window.

- `aiverse-panel-1`: `panel.json` + `panel.html`. Without `windows` the package has one window, `main`, titled with
  `title` (optional `titles: {ru: ...}`). A package can declare more:
  `"windows": [{"id": "review", "title": "Review", "titles": {"ru": "Проверка"}, "file": "review.html", "sha256": "…"}]`.
  The window appears as soon as installation finishes. It runs in a sandboxed frame with an opaque origin: no access
  to Studio, its storage, the project or the native bridge.
- Native packages load at start through the generic loader (see plugin-extensions.md). An `aiverse-studio-1` package
  such as Hospital SDK adds the window `plugin:<id>/main` (needs an open project); an `aiverse-medical-1` package such as
  Medical SDK extends the built-in Modeling and Simulation Profiler windows; an `aiverse-studio-plugin-1` package adds
  `contributes.windows`. After installing or enabling a native package the menu entry is disabled with the reason
  until Studio restarts. Disabled plugins add no windows.

## Language

Window → Language and Editor settings → Language switch Studio between English and Russian. The setting is stored
per user (`aiverse.studio.locale`) and reaches floating windows at once. Menus, Editor settings and Plugin Manager are
translated; other windows are still English.

Locale protocol for plugin windows:

1. The panel posts `{type: 'aiverse:get-locale'}` to `parent`.
2. Studio answers `{type: 'aiverse:locale', locale: 'en' | 'ru'}` to that frame only, and sends the same message
   after the frame loads and on every change.
3. A panel that gets no answer (opened outside Studio) uses `'en'`.

Studio posts with target origin `*` because the sandboxed frame has an opaque origin; the message carries only the
language code.
