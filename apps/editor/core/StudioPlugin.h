#pragma once
#include <string>
#include "engine/data/Json.h"

namespace aiverse::editor {
class Workspace;
// Versioned, synchronous UTF-8 JSON boundary. No C++ objects or allocators
// cross the module boundary. The receiver copies the reply before return.
using PluginReply = void (*)(void*, int, const char*);
using PluginRequest = void (*)(const char*, const char*, const char*, void*, PluginReply);
// Catalog actions: status, refresh, install, update, remove, enable, disable. `id` names a plugin for the last five.
// Dev mode: devmode_on, devmode_off, install_local (`id` is the plugin folder, an absolute path), reload_local (id).
// `progress` reads the running install's download state ({active, id, phase, received, total}) without the manager.
Json manageStudioPlugins(const std::string& engineDir, const std::string& action, const std::string& id = {});
// Windows that installed plugins add to the Window menu:
// [{panel:"plugin:<id>/<window>", plugin, window, title, titles:{lang:title}, kind:"html"|"extension"|"plugin", ready, reason}].
// kind "plugin": a trusted UI plugin's window, drawn by what its activate(studio) registered.
Json studioPluginWindows();
// One HTML window of an installed aiverse-panel-1 package, verified against its manifest: {html}.
Json studioPluginWindow(const std::string& plugin, const std::string& window);
// Installed native packages (plugin.json) load once at start through one generic loader, in dependency order,
// skipping plugins disabled in Plugin Manager. The package ABI selects the entry points; see
// docs/handoff/studio-html5/plugin-extensions.md.
// True when `op` belongs to a loaded plugin whose operations need the open project (expectedProject).
bool dependentStudioOp(const std::string&);
// {script, style} of a loaded plugin that has its own windows.
Json dependentStudioPanel(const std::string&);
// {script, style} of a loaded plugin that extends a built-in tool panel (modeling, simulation_profiler), or null.
Json studioPluginExtension(const std::string& panel);
// Registers native plugin operations and, as studioLinkOnly entries, the JS operations UI plugins declare in
// contributes.ops (an agent call of one reaches the plugin's Studio page through the agent link; anywhere else it
// returns an error).
void registerStudioPlugins(Workspace&);
// The id of the ready UI plugin that declares JS operation `name`, read from disk; empty when none does.
std::string studioPluginUiOp(const std::string& name);
// True when registerStudioPlugins registered `name` as a JS plugin operation.
bool studioPluginUiOpRegistered(const std::string& name);
// UI plugins for the page's plugin runtime, read from disk on every call so changes apply without a restart:
// {safeMode, plugins:[{id, version, title, ready, reason, native, trust, permissions, ops}]} (ops: JS operation names). Trusted plugins run in the
// page (P2), sandboxed ones in an isolated frame with the permissions accepted at installation (P3).
// Disabled plugins are left out.
// AIVERSE_STUDIO_SAFE_MODE=1 turns every plugin off for the session (safeMode true, none ready, no native loading).
Json studioPluginRuntime();
// What the Studio page's plugin runtime reports ([{id, version, state, error}]): running, failed, skipped or off.
// studioPluginRuntime adds it per plugin as "page" in the process that hosts Studio (agent link calls run there).
void setStudioPluginPageStates(const Json& plugins);
// The UI module of one ready UI plugin, verified against its manifest: {version, script, style}.
Json studioPluginModule(const std::string& id);
}
