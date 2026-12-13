# Plugin Manager

Open Window → Plugin Manager in a desktop project. It lists every plugin of the package catalog and installs, updates or removes any of them; plugin windows then open from Window → Plugins (see plugin-windows.md). The on-demand panel docks on the right. Use Find Window to focus it after detaching. The panel calls studio.pluginManager on a background worker. Only fixed actions are accepted. No paths, shell arguments, archive code or URLs come from React or a project. The MCP operation studio_plugins_status reads local state only.

For a disposable test profile set AIVERSE_STUDIO_PLUGIN_HOME to an empty absolute directory. Run exerciseManager in apps/studio-web/tests/pluginManager.tsx with a catalog plugin id (vision-sdk for an HTML window, medical-sdk for a native package) in separate processes with phases install, update, remove and clean. For update, point AIVERSE_STUDIO_PLUGIN_CATALOG to a local catalog containing a higher test version, keep it in the remaining phases. Never run this test against a personal installation. Verify button wrapping at 260 px. Check removal cancellation and the pending restart notice.

The panel uses native installation state. The web-only preview explains desktop availability. See https://github.com/chromealex/AIVERSE-SDK-Medical/blob/main/docs/medical-sdk-plugin.md for distribution and recovery.

## Browse, plugin page and download progress

The panel has a search field (all words must match title, id, summary or description; title matches first), filter
tabs (All, Installed, Updates, Not installed, with counts) and a list. Clicking an item opens the plugin page beside the
list when the panel is wider than 620 px, or in place of it with a back button when narrower. The page shows the logo
for the current theme, badges, Website and Release notes links, the actions, a gallery of images and videos, the full
description, and cards for the version (installed, available, download size, platform, license) and dependencies
(requires with ready/disabled/missing state, required by; each is clickable), plus the plugin's windows.

Page data comes from the catalog entry: `description` (text or `{en, ru}`; blank-line paragraphs, `- ` lines form a
list), `media` (`[{type: image|video, url, poster?, caption?}]`, https only, at most 16) and `license`. The live
AIVERSE-PACKAGES index does not carry these yet, so `tools/studio-plugins/catalog.json` supplies them for the same id.

While install or update runs, the manager writes `<plugin home>/.downloads/progress.json` (phase, received, total)
at most every 0.15 s and removes it at the end. `studio.pluginProgress` reads it (ignored when older than 30 s) and the
panel polls it every 250 ms to draw a progress bar on the button's page and in the list.

## Verified author

Each catalog plugin shows its author: the GitHub account that owns its `repository` URL (a catalog field named
`author` or `verified` is ignored). `tools/studio-plugins/verified-authors.json` ships with Studio and lists verified
accounts; it holds `chromealex` (AIVERSE), so every AIVERSE plugin is verified by default. A plugin is verified when
its author is listed and this machine's build downloads from that account on GitHub or from the AIVERSE-PACKAGES
repository; a plugin from a local catalog or a foreign download host is not. The list and the plugin page show a check
after the title, the page names the author, and search matches it. The confirmation for a full-access plugin names
a verified author or says the author is not verified. Verification does not change trust tiers: full access still
needs the AIVERSE-PACKAGES catalog (or Dev mode, P5) and the user's confirmation.

Since P6 an author can publish Ed25519 keys in `verified-authors.json`; then only a valid build signature by one of
those keys makes the plugin verified, wherever it is hosted, and the hosting rule above applies only to authors
without keys. Once keys are listed, full-access installs also need that author signature (P6b); signatures live
next to each plugin in the catalog repository. See [plugin-extensions.md](plugin-extensions.md#signed-builds-and-verified-authors-p6-p6b).

## Removal, disabling and progress details

Remove is disabled while an installed plugin requires this one, and Disable while an enabled one does; the page
says which plugin to remove or disable first. Leaving a plugin page clears its error and pending confirmations.
Removing a plugin drops its disabled flag and permissions from `state.json`, also when its files were already gone;
installing prunes entries of plugins that are no longer installed. The progress file has a `connect` phase until
the server answers; the download is read in pieces of at most 64 KB and reported every 0.1 s.

Logos: Check for updates (and the refresh after opening the panel) saves missing catalog logos (https, `.svg` or `.png`,
at most 64 KB) to `<plugin home>/.downloads/logos/`; status then returns them as data URLs, so the list shows them in
its first frame on the next start. A logo that is not saved yet stays its https URL.
