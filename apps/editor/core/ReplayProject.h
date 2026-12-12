// Replays inside the open project, for the lockstep_* and timetravel_* ops: project-relative path confinement and the
// simulation a replay of the project's game module is re-run on.
#pragma once
#include <filesystem>
#include <memory>
#include <string>

namespace aiverse {
class Simulation;
struct Replay;
}

namespace aiverse::editor {
class Workspace;

// A project-relative path inside the open project; throws for absolute paths or paths that leave it.
std::filesystem::path inProject(const Workspace& ws, const std::string& relative);
// The game-module simulation set up from the replay's rules, map and seed; throws when the project's data changed.
std::unique_ptr<Simulation> replaySim(const Workspace& ws, const Replay& rep);

} // namespace aiverse::editor
