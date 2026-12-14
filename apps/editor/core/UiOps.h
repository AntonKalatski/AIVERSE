// MCP / editor operations for the game's own screens (ui_api, ui_screen_*, ui_validate, ui_preview).
#pragma once
#include <filesystem>
#include <string>
#include <utility>
#include <vector>
#include "Workspace.h"

namespace aiverse::editor {
void registerUiOps(Workspace& ws);
// A folder holding only engine/ (the engine assets matching the client `exe`): the client's working
// directory when AIVERSE_CONTENT points at a project (the client reads "engine/..." relative to it).
std::filesystem::path engineAssetsRoot(const Workspace& ws, const std::string& exe);
// ui_preview: run the game client on a screen and return {png_base64, width, height, log}. `textReport`
// (a file path, may be empty) makes the client write the text-overflow report there (i18n_fit_check).
Json runUiPreview(Workspace& ws, const Json& params, const std::string& textReport);
// Runs the game client (ws.gameExe) on the open game with extra environment variables and arguments (each
// argument is quoted for the shell) from the engine assets folder; returns stdout+stderr and the exit code.
// AIVERSE_CONTENT is set to the game; callers add AIVERSE_EXIT_AFTER_FRAMES etc. Needs a display (desktop).
std::string runGameClient(const Workspace& ws, const std::vector<std::pair<std::string, std::string>>& env,
                          const std::vector<std::string>& args, int& rc);
}
