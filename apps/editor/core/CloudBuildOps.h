// Cloud build of the open game on GitHub Actions in the game's own repository (docs/cloud-build.md):
// the build runs on that repository's minutes or its own runners; AIVERSE runs no servers.
// Native API over tools/cloudbuild/cloud_build.py (GitHub CLI + git), shared by MCP and the Studio Build panel:
//   cloud_build_check / setup / push / start / runs / status / cancel / download / secrets / secret_set /
//   android_keystore / login / install_gh
// Long steps (download, browser sign-in, GitHub CLI install) stream into the build log; poll build_status.
#pragma once
#include "Workspace.h"
#include <string>
#include <vector>

namespace aiverse::editor {

// cloud_build.py --json <args> (blocking); its "result" or std::runtime_error with its "error".
Json cloudBuildTool(const std::string& engineDir, const std::vector<std::string>& args);
// Normalized platform list ("all" or names, comma/space separated, or a JSON array) as cloud_build.py takes it.
std::string cloudBuildPlatforms(const Json& value);
void registerCloudBuildOps(Workspace& ws);

} // namespace aiverse::editor
