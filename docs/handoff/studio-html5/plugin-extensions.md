# Studio plugin extensions

Goal: plugins install into Studio and can change any registered part of it: add windows, menu items, commands
and slot content, and change or hide built-in items. Design (approved 2026-12-11):
one package format `aiverse-studio-plugin-1`, one contribution registry that built-in Studio UI and plugins share,
and two trust levels.

| Trust | Runs as | Can install from |
| --- | --- | --- |
| `sandboxed` | Opaque-origin iframe, RPC with permission checks | Catalog or local package |
| `trusted` | JS module in the Studio origin, optional native module | AIVERSE-PACKAGES catalog only, or Dev mode (explicit, with a warning) |

Stages, one PR each: P0 registry · P1 manifest v1, enable/disable state, permissions, generic native loader
(replaces the medical/hospital contracts in `StudioPlugin.cpp`) · P2 trusted runtime `activate(studio)` ·
P3 sandboxed RPC · P4 slots and wrap/replace/hide in built-in windows · P5 Dev mode, API types package, example,
skill, MCP · P6 signed catalog.

## Contribution registry (P0)

`apps/studio-web/src/contributions.ts`. Every contribution has an owner, `studio` or a plugin id, and a local id;
the registered id is `<owner>:<id>`. Each call returns a `Disposable`; `disposeOwner(owner)` removes everything an
owner added, so a plugin is disabled or reloaded without a restart.

- `contributeMenuItem(owner, menu, item)`: adds to a top menu (`file`, `edit`, `window`) or a submenu by path
  (`window/appearance`). `before`/`after` name a sibling id.
- `overrideMenuItem(owner, path, {label, hidden, disabled})`: changes a built-in or contributed item by its stable path
  (`edit/dup`, `window/appearance/dark`). `disabled` can only disable; Studio state still disables items.
  A hidden item also leaves the command palette.
- `contributeSlot(owner, slot, {id, order, render})` with `<ExtensionSlot slot props/>`
  (`components/ExtensionSlot.tsx`) at the place in a window. Each contribution renders inside its own error boundary.
- `App.tsx` applies the registry to the menu bar, so the palette sees contributed items as well.

P0 adds no slot to a built-in window yet (P4) and nothing calls the registry outside tests: Studio behaves as before.
Built-in menu item ids are the `id` fields in `App.tsx` and are part of the plugin API from now on; renaming one is a
breaking change.

Tests: `npm run test:dock` (includes `tests/contributions.test.mjs`).

## Package format, state and the native loader (P1)

### `aiverse-studio-plugin-1`

`<id>/plugin.json` in the release zip; every file it names is listed in `files` with its SHA-256 and is the only thing
extracted.

```json
{
  "abi": "aiverse-studio-plugin-1", "id": "outline-pro", "version": "1.0.0", "title": "Outline Pro",
  "studio": ">=4.0.0 <5.0.0",
  "trust": "trusted",
  "permissions": ["project.read", "ops:outline_pro_*"],
  "requires": {"outline": ">=1.0.0"},
  "entry": {"ui": "main.js", "style": "main.css", "native": {"darwin-arm64": "plugin.dylib"}},
  "contributes": {"windows": [{"id": "tools", "title": "Outline Tools", "titles": {"ru": "Инструменты"}}]},
  "files": {"main.js": "<sha256>", "main.css": "<sha256>", "plugin.dylib": "<sha256>"}
}
```

- `studio`: Studio application versions expressed as a semver range. The manager checks its syntax.
- `minApiVersion`: optional shared API requirement (for example `"5.0"`). The native loader
  requires the same major and a host minor at least as high as requested before loading any code.
  This declaration participates in the Dev mode revision so an API-only edit restarts the UI plugin.
  See docs/api-versioning.md for legacy behavior and compatibility examples.
- `trust`: `sandboxed` or `trusted`. A native module needs `trusted`. Trusted plugins install only from the
  AIVERSE-PACKAGES catalog (or a folder in Dev mode, P5b); Plugin Manager asks for confirmation before installing one.
- `permissions`: recorded at installation in `state.json`, shown in Plugin Manager. Enforced by the sandboxed runtime (P3).
- `requires`: `{id: range}`; ranges are `>=`, `>`, `<=`, `<`, `=` joined by spaces. Legacy
  `[{"id": ..., "baseline": "1.5.3"}]` means `>=1.5.3`.
- Catalog builds: `target` is `aiverse-studio-plugin-1` for a portable package or a host target (`darwin-arm64`) for one
  with a native module.
- Native module: export `aiverseStudioPluginV1` (the same request signature as before) and, with a native requirement,
  `aiverseBindV1`, which receives the first required plugin that has a module. Operation names must start with the
  plugin id with `-` replaced by `_` (`outline_pro_count`). An operation that already exists is not replaced.

### Enable / disable

Plugin Manager → Disable keeps the files and records the id in `<plugin home>/state.json`
(`{"schema":1,"disabled":[...],"permissions":{...}}`). Disabling is refused while an enabled plugin requires it;
enabling is refused while a requirement is missing or disabled. Disabled HTML windows disappear at once; native
plugins load and unload at the next start (`restart` in status). Removing a plugin drops its state entry. A damaged
state file reads as empty.

### Generic native loader

`apps/editor/core/StudioPlugin.cpp` loads every enabled package with `plugin.json` at start, in dependency order, and
knows no plugin id. The ABI selects the entry points:

| ABI | Module | Symbol | Windows | Ops |
| --- | --- | --- | --- | --- |
| `aiverse-studio-plugin-1` | `entry.native[target]` (optional) | `aiverseStudioPluginV1` | `contributes.windows` | Prefixed, need the open project |
| `aiverse-studio-1` (legacy) | `plugin.module` | `aiverseStudioV1` + `aiverseBindV1` | `main` | Need the open project |
| `aiverse-medical-1` (legacy) | `medical.module` | `aiverseMedicalV1` | none; extends Modeling and Simulation Profiler | Modeling tool group |

A plugin that fails to load (damaged file, missing or out-of-range requirement, invalid operation, sandboxed native
code, circular requirement) keeps its windows in the menu, disabled, with the reason; status reports it as `loadError`.
The two legacy ABIs stay for the 4.x line so the published Medical SDK 1.5.3 and Hospital SDK 0.2.0 packages keep working.

Tests: `python3 tests/studio_plugin_manager.py`; CTest `studio_plugin_loader` (`tests/studio_plugins/`, fake legacy and
current modules).

## Trusted plugin runtime (P2)

A trusted `aiverse-studio-plugin-1` package with `entry.ui` is an ES module that runs in each Studio page:

```js
export function activate(studio) {
  const h = studio.React.createElement;
  studio.menus.add('window', { id: 'outline', label: 'Outline tools', run: () => {} });
  studio.menus.override('edit/dup', { hidden: true });
  studio.windows.register('tools', ({ projectPath }) => h(studio.ui.StudioPanel, { title: 'Outline' }, projectPath));
  return () => { /* optional cleanup */ };
}
export function deactivate() {}
```

`studio` (`apps/studio-web/src/pluginHost.ts`, apiVersion 1 for undeclared packages or the shared API string): `plugin` {id, version, title}; `React` and `ui` (Studio's
own React and UI library; plugins must not bundle React); `menus.add/override` and `slots.add` (the P0 registry with
the plugin as owner); `windows.register(window, render)` for the windows in `contributes.windows`; `invoke` (the full
bridge); `nativeConnected()`; `events.on`; `locale()`; `storage` (per-plugin keys); `onStop(disposable)`; `log`;
`components` (Studio components that own shared page state, so a plugin uses them instead of bundling a copy:
`NativeViewport`, the native GPU surface host that follows dock drags and HTML overlays, and `AssetReferencePicker`).
Everything it adds is removed when it stops (`disposeOwner`), and its `entry.style` is injected while it runs.

Native side (`StudioPlugin.cpp`): `studioPluginRuntime()` lists enabled trusted UI plugins with `ready`/`reason`, and
`studioPluginModule(id)` returns the verified script and style. Both read the plugin folder on every call, so install,
update, enable, disable and remove apply without a restart; Plugin Manager calls the runtime's `sync()` after each
action and other Studio windows follow through the plugin-windows storage event. Plugin windows of these packages
have kind `plugin` and render what `windows.register` supplied, inside an error boundary. Native code in the same
package still loads only at start: until a restart the plugin stays off with "Restart Studio to load this plugin's
native code.", and a native load failure is shown as the reason.

Failure handling (`apps/studio-web/src/pluginRuntime.ts`): an `activate` that throws, has no `activate` export or does
not finish in 10 s is reported as "did not start" and everything it added is removed. Each start is stamped in
local storage; a stamp older than 30 s means a page died or froze while starting that version, so it is skipped
until "Try again". Safe mode: Plugin Manager's Safe mode button (per user, persists) or
`AIVERSE_STUDIO_SAFE_MODE=1` for the process (also skips native modules). Plugin Manager shows Running, Reload plugin,
did not start, skipped and off states on the plugin page.

Tests: `npm run test:dock` (`tests/pluginRuntime.test.mjs`), `tests/studio_plugins/run_standalone.sh` (runtime list,
module digests, disabled, safe mode, window kind).

## Sandboxed plugins (P3)

A sandboxed `aiverse-studio-plugin-1` package (`trust: sandboxed`, `entry.ui`, no native code) runs in an
opaque-origin frame (`sandbox="allow-scripts"`): it cannot reach Studio's page, storage or the native bridge, and it
installs from the catalog or a local package without the full-access confirmation. It talks to Studio only by
postMessage RPC (`apps/studio-web/src/pluginSandbox.ts`), and each bridge call is checked against the permissions the
user accepted at installation (`state.json`, intersected with what the package still declares):

```js
export async function activate(studio) {            // hidden background frame
  studio.menus.add('window', { id: 'count', label: 'Count entities', async run() {
    const snap = await studio.invoke('studio.snapshot', {});   // needs project.read
    await studio.storage.set('last', String(snap.entities.length));
  } });
  studio.windows.register('main');                  // a window from contributes.windows
}
export async function mount(window, element, studio) {  // one visible frame per open window
  element.textContent = 'Window ' + window;
}
```

Frame API (promises): `plugin`, `locale()`, `theme()` and `onTheme(listener)` (`'dark'` or `'light'`, following
Studio), `invoke(method, params)`, `menus.add/override` and `windows.register` (background frame only),
`storage.get/set/remove`, `log`. The frame document gets `data-theme` and CSS variables `--aiverse-text`,
`--aiverse-muted`, `--aiverse-accent`, `--aiverse-surface`, `--aiverse-border`; its background stays transparent
(the frame's `color-scheme` follows Studio, otherwise WebKit paints it white). Menu items keep only plain fields; their `run` executes in
the frame. Permissions (`apps/studio-web/src/pluginPermissions.ts`, mirrored in the manager's install check):

| Permission | Allows |
| --- | --- |
| `project.read` | `studio.project`, `snapshot`, `inspect`, `propertiesFor`, `assets`, `assetByGuid`, `hierarchyGroups`, `entityCatalog`, `componentCatalog`, `history` |
| `project.write` | `studio.select`, `setProperty`, `setProperties`, `entityCreate`, `entityDelete`, `entityDuplicate`, `undo`, `redo` |
| `ops:<name>` / `ops:<prefix>*` | `studio.op` for that operation or prefix |

Anything else is refused ("Permission denied"), and the manager refuses packages that declare unknown permissions.
Sandboxed plugins share the P2 runtime: hot reload, error reporting, stale-start skip and safe mode work the same,
and everything a frame added is removed when the plugin stops. Their windows have kind `plugin` and are ready without
a restart.

Tests: `npm run test:dock` (`tests/pluginSandbox.test.mjs`: permission table, RPC checks, plain menu fields, handles,
window-frame limits), loader test (sandboxed runtime entries, accepted permissions), manager test (unknown permissions).

## Slots and parts in built-in windows (P4)

Built-in windows now have named places that plugins extend. The catalogue is `apps/studio-web/src/studioSurfaces.ts`;
its ids and props are plugin API (renaming one is a breaking change), and a test checks that each one is placed.
Props are plain data, so trusted and sandboxed plugins see the same values.

| Slot | Where | Props | Sandboxed frame |
| --- | --- | --- | --- |
| `inspector.header` | under the entity name | `{entityId, kind, name, components}` | yes |
| `inspector.sections` | after the component cards | same | yes |
| `hierarchy.toolbar` | after Create entity | `{projectPath, selectedIds}` | no |
| `hierarchy.row` | each row, before the flags | `{entityId, name, kind}` | no |
| `assets.toolbar` | before Reload | `{projectPath, folder}` | no |
| `scene.toolbar` | after Scene actions | `{projectPath, selectedId}` | no |
| `statusbar.left` / `statusbar.right` | status bar | `{projectPath, selectedId, playing}` | yes |

Parts are built-in content a plugin may wrap, replace or hide (`overridePart` in `contributions.ts`, rendered by
`<StudioPart>` in `components/ExtensionSlot.tsx`): `window.<kind>` (any whole built-in window, props `{panel,
projectPath}`), `inspector.component` (`{entityId, component, title}`), `inspector.addComponent`, `hierarchy.toolbar`,
`statusbar`. Rules: one override sets exactly one of `hidden`, `replace`, `wrap`; any `hidden` hides the part; the last
registered `replace` wins and receives the original content; wraps compose with lower `order` inside. Each replace
and wrap runs inside an error boundary that falls back to the content it changed. `window.plugin_manager` is
protected so the user can always reach Plugin Manager.

```js
export function activate(studio) {              // trusted
  const h = studio.React.createElement;
  studio.slots.add('inspector.sections', { id: 'notes', render: p => h(studio.ui.StudioSection, { title: 'Notes' }, p.name) });
  studio.parts.wrap('inspector.component', 'badge', (p, inner) => h('div', { 'data-component': p.component }, inner));
  studio.parts.replace('window.console', 'console', (p, original) => h('div', null, 'My console', original));
  studio.parts.hide('inspector.addComponent');
}
```

Sandboxed plugins (from `activate` only): `studio.slots.add(slot, {id, order, height})` in slots marked "yes" above
(height 16–480 px, default 32) and `studio.parts.hide(part)`. Each slot place opens one frame that calls the module's
`mountSlot(slot, element, studio, props)`; new props arrive through `studio.slot.onProps(listener)`. A slot frame has
the same invoke permissions as the plugin and cannot add contributions. Sandboxed plugins cannot wrap or replace
parts (that needs Studio's React).

Marker: a dock tab shows a puzzle mark when its window is a plugin window or a built-in window a plugin replaced or
wrapped (`window.<panel>`); its tooltip names the plugin and version. Plugin Manager's Windows card lists the
built-in windows a running plugin replaces or extends. Activation is logged to the console as
`[plugins] Plugin <title> <version> active`.

Tests: `npm run test:dock` (`tests/contributions.test.mjs`: part plan order, replace/hide rules, protected and unknown
parts, every catalogued id placed, part changes by owner and owner labels; `tests/pluginSandbox.test.mjs`: slot RPC limits, height bounds, part hide, slot
frames add nothing, plain props).

## Signed builds and verified authors (P6, P6b)

Studio checks Ed25519 signatures with `tools/pkg/aiverse_signing.py` (pure Python, RFC 8032; ships with Studio next
to `aiverse_pkg.py`). Public keys live in `tools/studio-plugins/verified-authors.json` (schema 3), which ships with
Studio and cannot be extended by a catalog:

```json
{"schema": 3, "authors": [{"github": "chromealex", "name": "AIVERSE", "keys": ["<base64 public key>"]}]}
```

- A build's `signature` signs `aiverse-build-1\n<id>\n<version>\n<target>\n<sha256>\n<size>`. The digest covers the
  archive, so the plugin.json inside it (trust, permissions, code digests) is signed as well.
- Verified author: for an author with keys, a valid signature by one of them, wherever the build is hosted. For an
  author without keys the earlier rule stays (the build downloads from the author's GitHub or the catalog repository).
- Full access: once any author key is listed, a package that needs full access (trusted or native) installs only when
  this machine's build is signed by its verified author. Sandboxed plugins need no signature. Without keys (the
  shipped state) nothing is enforced; the switch is adding public keys to `verified-authors.json`.
- Consent: the catalog entry must list every permission the archive asks for; otherwise the install is refused.
- Status reports `signing` (keys listed) and per plugin `signed`; the plugin page and the full-access consent show it.

P6b (2026-12-12, user's decision) replaced the whole-index signature (`index.json.sig`, catalog keys): the catalog
index is generated by CI, which broke a signature over its bytes. Signatures now live in the catalog repository next
to each plugin and survive any regeneration. What a per-build signature cannot detect: a catalog that hides a plugin
or a newer version. Studio already refuses downgrades, so a replayed older signed build is never installed over a
newer one.

Publisher (`tools/studio-plugins/sign.py`):

```sh
python3 tools/studio-plugins/sign.py keygen KEY_FILE          # once; prints the public key; never commit the file
python3 tools/studio-plugins/sign.py builds INDEX AUTHOR --into CATALOG_DIR --key KEY_FILE
# writes CATALOG_DIR/<id>/signatures.json for every build of AUTHOR's plugins listed in INDEX; commit those files
python3 tools/studio-plugins/sign.py apply INDEX CATALOG_DIR  # catalog CI, right after generating INDEX
```

`apply` copies a signature only while version, target, sha256 and size still match, so a rebuilt archive needs a new
signature. Without `--into`, `builds` writes signatures straight into INDEX. In CI the private key may come from the
`AIVERSE_SIGNING_KEY` secret. `AIVERSE_STUDIO_TRUST_FILE` (absolute path) replaces the shipped trust file for hosts
and tests.

Tests: `tools/pkg/test_aiverse_signing.py` (RFC 8032 vectors), `tests/studio_plugin_manager.py` (no keys: nothing
enforced; unsigned and foreign-key builds refused for full access; per-plugin signatures survive index regeneration;
stale signatures not applied; hidden permissions refused; key file permissions).

Since 2026-12-13 Studio ships the chromealex author key (`25o7Y+je…QE8=`) in `verified-authors.json`, so signing is
enforced: every full-access install from the catalog needs a valid author signature. All catalog builds are signed
(`plugins/*/signatures.json`, AIVERSE-PACKAGES 914d683); the bundled `catalog.json` carries the signatures of its builds
(`sign.py apply`). A new release must be signed (`sign.py builds index.json chromealex --into plugins`) before it can
install with full access.

## JS operations of UI plugins (P5a)

A UI plugin (trusted or sandboxed) may declare operations it implements in JS; agents call them as MCP tools while
the plugin runs in Studio.

```json
"contributes": {"ops": [{"name": "simulation_sdk_run", "description": "Run a simulation", "schema": {"type": "object"}}]}
```

Names are lower-case, at most 64 characters and start with the plugin id with `-` as `_` plus `_` (the rule native
plugin operations already follow); at most 32 per plugin; `schema` defaults to `{"type":"object"}`. The manager and
the native loader refuse anything else (the plugin shows "Invalid plugin operation").

```js
export function activate(studio) {           // trusted; a sandboxed activate uses the same call
  studio.ops.register('simulation_sdk_run', async args => ({ steps: args.steps ?? 1 }));
}
```

- Every Workspace (Studio, aiversemcp) registers the declared names at start as `studioLinkOnly` tools, so they are
  in `tools/list`; outside a linked Studio a call returns "runs in the <plugin> plugin inside Studio".
- Through the Studio agent link (`StudioSession::pollAgentLink`) a call becomes a ticket (`StudioPluginOpCalls.h`,
  at most 16 pending, 60 s deadline). The host sends `plugin.op` {ticket, plugin, op, args} to every Studio page;
  a page whose runtime has that plugin's handler claims it (`studio.pluginOpClaim`, first claim wins), runs it
  (55 s limit, `pluginOps.ts`) and answers with `studio.pluginOpReply` {ticket, result | error}. Results must be JSON.
- `studio.op` for such a name from a Studio page (another plugin, or the plugin itself) runs locally without the
  native round trip. Sandboxed handlers run in the plugin's background frame, and their own `invoke` calls keep the
  plugin's permissions; registering is allowed only from `activate`.
- A plugin installed or enabled after Studio or aiversemcp started becomes callable at once through Studio, but appears
  in `tools/list` after a restart of the MCP server. aiversemcp lists the ops of the plugins in its own plugin folder:
  it must see the same `AIVERSE_STUDIO_PLUGIN_HOME` as Studio (both default to the same per-user folder).
- `studio_plugin_runtime` (MCP) lists the runtime view: ready/reason (the package can load), trust, accepted
  permissions and declared ops. Through the Studio agent link each plugin also has `page` {state: running, failed,
  skipped or off, error}: what `activate(studio)` did in the Studio page, which reports it with
  `studio.pluginRuntimeReport` after every change (kept only for the same version).

Tests: loader test (declared ops in the runtime, prefix rule, lookup by name), `tests/studio_plugins/op_calls_test.cpp`
(CTest `studio_plugin_op_calls`: tickets, single claim, replies, expiry, dropped clients), `tests/pluginOps.test.mjs`
(declared names, timeout, claim/answer flow), `tests/pluginSandbox.test.mjs` (frame-run operations), manager test
(invalid declarations).

## Dev mode, SDK helper and example (P5b)

Dev mode is the second source of full-access plugins next to the catalog. It is per user (`devMode` in the plugin
folder's `state.json`) and only the user turns it on, in Plugin Manager (toolbar **Dev mode**, after a warning that
folder plugins skip the catalog, signatures and review). Agents cannot switch it.

- **Install from folder** takes the full path of a folder with an `aiverse-studio-plugin-1` `plugin.json`. The
  manager (`install_local`) copies `plugin.json` and exactly the files it lists into a stage, checks every digest,
  requires already-installed dependencies, and places the package like a catalog install (sandboxed or trusted).
  The folder is remembered in `state.json` `local` {id: folder}; the plugin shows a **Local** badge and
  **Reload from folder** (`reload_local`). Catalog updates are not offered for a folder install.
- `studio_plugin_runtime` / `studio.pluginRuntime` give each plugin a `revision` (digests of its UI module and
  style); a page restarts a running plugin when it changes, so Reload from folder runs the new code even when the
  version stayed the same.
- Digests are over exact bytes: `.gitattributes` keeps `examples/studio-plugins/**` LF on checkout, and a mismatch on
  a file with CRLF line endings says so.
- Turning Dev mode off disables every folder plugin and the plugins that require one; they stay installed, and
  enabling them needs Dev mode on again. Removing a plugin drops its folder record.
- `tools/studio-plugins/sdk.py`: `digest FOLDER` fills `files` with the sha256 of the listed and entry files (run it
  after each edit, then reload), `check FOLDER` validates the folder exactly as Dev mode does, `pack FOLDER OUT.zip`
  writes the catalog archive `<id>/plugin.json + files` and prints size and sha256 for the catalog listing.
- MCP `studio_plugin_dev` {action: install, path | action: reload, id}: the same loop for an agent writing a plugin,
  refused while Dev mode is off. Studio pages pick the change up through `runtime.sync()` after the Plugin Manager
  action; after an MCP install, reopen Plugin Manager or the plugin's window.
- Example: `examples/studio-plugins/hello-studio` (sandboxed, `project.read`): a Window menu item, a status bar slot
  and the op `hello_studio_count`.

Tests: manager test (Dev mode off refuses, relative/missing folder, install of the example and of a trusted folder
plugin, stale digest message, reload after `sdk.py digest`, missing dependency, `pack` layout, Dev mode off disables,
removal prunes), `sdk.py check examples/studio-plugins/hello-studio`, studio-web `tsc` and `test:dock`.
